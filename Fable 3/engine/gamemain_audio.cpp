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



//  CCharStringTripleCtor  (0x1474D30)  -- thiscall.  The +0x60 member block of
//  CEngineFader: three 28-byte CCharStrings at base+0x00/+0x20/+0x40, then a
//  zero dword at base+0x60 and a zero byte at base+0x64.
static void *CCharStringTripleCtor(void *base)
{
    char *b = (char *)base;
    CCharStringCtor(b + 0x00, 0x1C);   // 0x14761A0
    CCharStringCtor(b + 0x20, 0x1C);
    CCharStringCtor(b + 0x40, 0x1C);
    *(DWORD *)(b + 0x60) = 0;
    *(BYTE  *)(b + 0x64) = 0;
    return base;
}


//  CMapBaseCtor  (0x150C5A0)  -- thiscall.  The NSupport::Containers::Intrusive
//  CMap base: two 20-byte heap nodes (5 words each) built into a circular
//  2-node list.  node1 = {node1,node1,node1,0,0}; node2 = {node1,node1,node1,0,0};
//  this[0] = node2, this[1] = node1.  [NOT byte-identical] two LHAlloc calls.
extern void *CMapBaseCtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    DWORD *n1 = (DWORD *)LHAlloc(20);
    if (n1) { n1[0] = 0; n1[1] = 0; n1[2] = 0; n1[4] = 0; }
    o[1] = (DWORD)n1;
    n1[2] = (DWORD)n1;
    n1[1] = n1[2];
    n1[0] = n1[1];
    n1[3] = 0;
    n1[4] = 0;
    DWORD *n2 = (DWORD *)LHAlloc(20);
    if (n2) { n2[0] = 0; n2[1] = 0; n2[2] = 0; n2[4] = 0; }
    o[0] = (DWORD)n2;
    n2[1] = (DWORD)n1;
    n2[0] = n2[1];
    n2[2] = n2[0];
    n2[3] = 0;
    n2[4] = 0;
    return obj;
}


//  AudioFloatBlockInit  (0x150E180)  -- thiscall.  Fills the 476-byte (0x1DC,
//  words 0..118) float-parameter block at obj+0x118: words 0..4 = 0, then a run
//  of float pairs alternating {1.0,1.0}/{0,0} from word 5 through word 118
//  (word 1AE4618 = 0x3F800000 = 1.0f is the constant).
static void *AudioFloatBlockInit(void *obj)
{
    DWORD *o = (DWORD *)obj;
    const DWORD one = 0x3F800000;    // 1.0f
    o[0] = o[1] = o[2] = o[3] = o[4] = 0;
    o[5] = one;  o[6] = one;
    o[7] = 0;    o[8] = 0;
    o[9] = one;  o[10] = one;
    o[11] = 0;   o[12] = 0;
    o[13] = one; o[14] = one;
    o[15] = 0;   o[16] = 0;
    o[17] = one; o[18] = one;
    // the original's second loop (its first zero loop over words 19..68 is
    // subsumed by this one, which covers the full 19..118 range):
    for (int j = 0; j < 25; ++j) {
        int base = 22 + j * 4;
        o[base - 1] = one;
        o[base]     = one;
        o[base - 3] = 0;
        o[base - 2] = 0;
    }
    return obj;
}


//  EventObjCtor  (0x18C46E0)  -- thiscall + retn 8.  The 0x84-byte Win32 event
//  wrapper: obj+0x00 (byte) = 0, obj+0x80 = CreateEventA(NULL, manualReset==1,
//  initialState!=0, NULL).  [NOT byte-identical] the CreateEventA IAT slot is
//  called directly rather than at its original high VA.
extern void *EventObjCtor(void *obj, int manualReset, int initialState)
{
    BYTE *o = (BYTE *)obj;
    o[0] = 0;
    *(HANDLE *)(o + 0x80) = CreateEventA(NULL, (manualReset == 1) ? 1 : 0,
                                         (initialState != 0) ? 1 : 0, NULL);
    return obj;
}


//  ResetEventObj  (0x18C4550)  -- thiscall.  ResetEvent on the handle at
//  obj+0x80.  [NOT byte-identical] the ResetEvent IAT slot is called directly.
static BOOL ResetEventObj(void *obj)
{
    return ResetEvent(*(HANDLE *)((char *)obj + 0x80));
}


//  SIMDVectorInit3  (0x147F6B0)  -- stdcall (retn 0x0C).  Writes three 16-byte
//  (float4) vectors: a1 = {0,0,0,0}, a2 = {0,1.0,0,0}, a3 = {0,0,1.0,0}.
static void SIMDVectorInit3(void *a1, void *a2, void *a3)
{
    float *v1 = (float *)a1;
    float *v2 = (float *)a2;
    float *v3 = (float *)a3;
    v1[0] = v1[1] = v1[2] = v1[3] = 0.0f;
    v2[0] = 0.0f; v2[1] = 1.0f; v2[2] = 0.0f; v2[3] = 0.0f;
    v3[0] = 0.0f; v3[1] = 0.0f; v3[2] = 1.0f; v3[3] = 0.0f;
}


//  AudioEngineFaderCtor  (0x14843C0 - 0x14844FD)  -- thiscall.  Constructs the
//  976-byte (0x3D0) CEngineFader: six 32-byte CCharStrings (three 24-byte, then
//  the +0x60 triple of 28-byte strings + 0x1C=0 at +0xC0/+0xC4), the
//  CMap<CEngineFader, CCharString, GetName, 8, CCompareNoCase> at +0xCC (CBase
//  vtable, CMap data, CMap vtable, bucket[8]=0), a 44-byte CCharString at +0xF8,
//  the 476-byte float block at +0x118, the CMap<CDataObjectHolder, GetThis, 0>
//  at +0x2F4, the 1.0f scalar at +0x330, the -1/0 pair at +0x334/+0x338, the
//  0x84-byte event wrapper at +0x33C, the two zero bytes at +0x3C0/+0x3C1, the
//  three float4 vectors at +0x300/+0x310/+0x320, and finally a ResetEvent of the
//  wrapper.  Returns obj.  [NOT byte-identical] nine relative E8 calls plus the
//  high-VA CBase/CMap vftables (0x1B70xxx) and the 1.0f global (dword_1AE4618).
static void *AudioEngineFaderCtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    char *b = (char *)obj;
    CCharStringCtor(b + 0x00, 0x18);              // 0x1488CC0
    CCharStringCtor(b + 0x20, 0x18);
    CCharStringCtor(b + 0x40, 0x18);
    CCharStringTripleCtor(b + 0x60);              // 0x1474D30
    o[0xCC / 4] = 0x1B70958;                         // CBase<CEngineFader> vftable
    CMapBaseCtor(b + 0xD0);                        // 0x150C5A0
    o[0xCC / 4] = 0x1B70AE4;                         // CMap<CEngineFader> vftable
    for (int i = 0xD8 / 4; i <= 0xF4 / 4; ++i) o[i] = 0;   // bucket[8] = 0
    CCharStringCtor(b + 0xF8, 0x2C);              // 0x1489000
    AudioFloatBlockInit(b + 0x118);               // 0x150E180
    o[0x2F4 / 4] = 0x1B70984;                        // CBase<CDataObjectHolder> vftable
    CMapBaseCtor(b + 0x2F8);                       // 0x150C5A0
    *(float *)(b + 0x330) = 1.0f;                  // movss dword_1AE4618
    o[0x2F4 / 4] = 0x1B70BCC;                        // CMap<CDataObjectHolder> vftable
    o[0x334 / 4] = 0xFFFFFFFF;                       // +0x334 = -1
    o[0x338 / 4] = 0;                                 // +0x338 = 0
    EventObjCtor(b + 0x33C, 1, 0);                 // 0x18C46E0
    *(BYTE *)(b + 0x3C0) = 0;
    *(BYTE *)(b + 0x3C1) = 0;
    SIMDVectorInit3(b + 0x300, b + 0x310, b + 0x320);  // 0x147F6B0
    ResetEventObj(b + 0x33C);                      // 0x18C4550
    return obj;
}


//  kCSetListenerSpaceVftable  (0x01B711C0)  -- ??_7CSetListenerSpace@?1??
//  SetListenerSpatialData@NComms@NMixer@NLHAudio@@YAXABVVec3@LHMath@@00M@Z@6B@
//  (the NLHAudio::NMixer::NComms::SetListenerSpatialData(Vec3 const&, Vec3 const&,
//  Vec3 const&, float) local command class's vftable).
static const DWORD kCSetListenerSpaceVftable = 0x01B711C0;


//  SetListenerSpaceCmd  (0x148DB20 - 0x148DBC4)  -- the CSetListenerSpace command-object
//  wrapper (cdecl, 4 args: three LHMath::Vec3 const& + a float).  Stages a slot from the
//  audio-comms command-wrapper allocation cache (g_unk_1DDCCE8, 0x1DDCCE8,
//  VfsAllocCacheAlloc wait = 1); when one is staged, installs the CSetListenerSpace vftable
//  (kCSetListenerSpaceVftable, 0x01B711C0) and fills the 44-byte command payload -- the
//  three vectors' x/y/z components at +0x04/+0x08/+0x0C, +0x10/+0x14/+0x18 and
//  +0x1C/+0x20/+0x24 (each read with movss from the low word of the 16-byte Vec3), then the
//  float at +0x28 -- and finally commits the stage (VfsAllocCacheFinalize, unconditional as
//  in the original).  The original's `jz` skips only the vftable store, so its payload
//  stores would fault on the 0-staged path; guarded here (same null-guard convention as
//  SetProcessedCommitNumber / CommitCommand).  [NOT byte-identical] placement-dependent
//  (relative E8 calls to VfsAllocCacheAlloc / VfsAllocCacheFinalize + the __security_cookie
//  frame) and refs the high-VA global g_unk_1DDCCE8.
static void SetListenerSpaceCmd(const float *a1, const float *a2, const float *a3, float a4)
{
    DWORD *v1 = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDCCE8, 1);
    if (v1 != 0) {
        v1[0] = kCSetListenerSpaceVftable;
        float *p = (float *)v1;
        p[1] = a1[0]; p[2] = a1[1]; p[3] = a1[2];
        p[4] = a2[0]; p[5] = a2[1]; p[6] = a2[2];
        p[7] = a3[0]; p[8] = a3[1]; p[9] = a3[2];
        p[10] = a4;
    }
    VfsAllocCacheFinalize(g_unk_1DDCCE8);
}


//  kCSetListenerEnvironmentalZoneVftable  (0x01B713F0)  -- ??_7CSetListenerEnvironmentalZone@?1??
//  SetListenerEnvironmentalZone@NComms@NMixer@NLHAudio@@YAXI@Z@6B@
//  (the NLHAudio::NMixer::NComms::SetListenerEnvironmentalZone(unsigned) local
//  command class's vftable).
static const DWORD kCSetListenerEnvironmentalZoneVftable = 0x01B713F0;


//  SetListenerEnvironmentalZoneCmd  (sub_1_148E3D0, 0x148E3E0 - 0x148E407)  --
//  the CSetListenerEnvironmentalZone command-object wrapper (cdecl, 1 arg: the
//  zone / emitter handle).  Stages a slot from the audio-comms command-wrapper
//  allocation cache (g_unk_1DDCCE8, 0x1DDCCE8, VfsAllocCacheAlloc wait = 1);
//  when one is staged, installs the CSetListenerEnvironmentalZone vftable
//  (kCSetListenerEnvironmentalZoneVftable, 0x01B713F0) and the handle payload
//  at +4, then commits the stage (VfsAllocCacheFinalize, unconditional as in
//  the original).  The original's `jz` skips only the vftable store, so its
//  payload store would fault on the 0-staged path; guarded here (same
//  null-guard convention as SetListenerSpaceCmd).  Reached from
//  AudioFaderAudioTeardown through the dead AudioCommsRwLockGet (0x1495860) +
//  sub_1_1495840 (0x1495850) thunk frame (the AudioFaderVectorGroupSet
//  precedent -- both dead, not reproduced).  [NOT byte-identical]
//  placement-dependent (relative E8 calls to VfsAllocCacheAlloc /
//  VfsAllocCacheFinalize + the __security_cookie frame) and refs the high-VA
//  global g_unk_1DDCCE8.
static void SetListenerEnvironmentalZoneCmd(int zoneHandle)
{
    DWORD *v1 = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDCCE8, 1);
    if (v1 != 0) {
        v1[0] = kCSetListenerEnvironmentalZoneVftable;
        v1[1] = (DWORD)zoneHandle;
    }
    VfsAllocCacheFinalize(g_unk_1DDCCE8);
}


//  SetListenerEnvironmentalZone  (sub_146DB10, 0x146DB10 - 0x146DB24)  --
//  __stdcall (retn 4, 1 arg: the zone / emitter handle): the
//  NLHAudio::NMixer::NComms::SetListenerEnvironmentalZone(unsigned) command
//  stager -- forwards the handle to SetListenerEnvironmentalZoneCmd.
//  The original's dead wrapper chain is not reproduced: the AudioCommsRwLockGet
//  getter (0x1495860: `mov eax, [g_dword_1DDCD34]` -- the RWLock/commit-counter
//  global) is called into ECX and the SetListenerEnvironmentalZoneThunk
//  (sub_1_1495840, 0x1495850, __stdcall retn 4) immediately re-pushes the
//  argument and forwards it to SetListenerEnvironmentalZoneCmd (cdecl), so the
//  getter result and the thunk frame are both dead (the AudioFaderVectorGroupSet
//  precedent).  The result is unused -- the sole caller
//  AudioFaderAudioTeardown's result is discarded by AudioEngineFaderDtor.
//  [NOT byte-identical] placement-dependent (relative E8 calls to the
//  getter/thunk chain + the high-VA global g_dword_1DDCD34).
static int SetListenerEnvironmentalZone(int zoneHandle)
{
    (void)g_dword_1DDCD34;   // AudioCommsRwLockGet (0x1495860): the RWLock getter -- result discarded
    SetListenerEnvironmentalZoneCmd(zoneHandle);
    return 0;
}


//  AudioFaderVectorGroupSet  (0x146DA70 - 0x146DA96)  -- __stdcall (retn 0x10): the
//  CEngineFader +0x300/+0x310/+0x320 float4-vector group + the +0x330 scalar setter, i.e.
//  it stages the NLHAudio::NMixer::NComms::SetListenerSpatialData(Vec3 const&, Vec3 const&,
//  Vec3 const&, float) command (SetListenerSpaceCmd, 0x148DB20) over the three vectors and
//  the scalar.  The original's dead wrapper chain is not reproduced: the AudioCommsRwLockGet
//  getter (0x1495860: `mov eax, [g_dword_1DDCD74]` -- the concurrency reader-writer-lock
//  object) is called into ECX and the SetListenerSpaceCmdThunk (0x1495700, __stdcall
//  retn 0x10) immediately re-pushes the four arguments and forwards them to
//  SetListenerSpaceCmd (cdecl), so both
//  the getter result and the thunk frame are dead.  The result is unused -- the sole caller
//  (AudioEngineFaderDtor, 0x14833E0) discards it.  [NOT byte-identical] placement-dependent
//  (relative E8 calls to the getter/thunk chain).
static int AudioFaderVectorGroupSet(int a1, int a2, int a3, float a4)
{
    (void)g_dword_1DDCD74;   // AudioCommsRwLockGet (0x1495860): the RWLock getter -- result discarded
    SetListenerSpaceCmd((const float *)a1, (const float *)a2, (const float *)a3, a4);
    return 0;
}


//  0x1DDC8CC (dword_4_1DDC88C) / 0x1DDC8E4 (dword_4_1DDC8A4) -- the file-subsystem
//  zone-map container: the +0x00 tag/cursor word and the +0x18 sorted-list
//  anchor word.  The document-loader family (sub_1_14652E0 / the
//  FileSubsysDocumentOpen_0 reset / sub_1_1465450 -- all unimplemented)
//  fills and resets the map; the anchor's circular node list carries the
//  zone records (node + 0x10 = the zone: {+0x0C/+0x10 the id pair, +0x04/+0x08
//  the width/height extents, +0x14/+0x18 the origin, +0x1C the emitter count,
//  +0x20 the emitter array}).  Modelled zero until the loader lands.
static DWORD g_dword_1DDC8CC = 0;
static DWORD g_dword_1DDC8E4 = 0;


//  AudioZoneContainsPoint  (sub_1_148B160, 0x148B170 - 0x148B1BC)  -- the zone
//  hit-test (thiscall + retn 0Ch: the zone in ECX, the id pair and the point on
//  the stack).  The zone's +0x0C/+0x10 id pair must match (a2, a3), then the
//  point (a4) must lie inside the zone rect: the point's zone-relative offset
//  (point minus the zone's +0x14/+0x18 origin) must be >= 0 and <= the
//  +0x04/+0x08 width/height extents.  Returns 1 / 0.  Called from
//  AudioZoneEmitterFind through the AudioZoneContainsPointFn cast (the
//  ECX-argument convention).
//  [BYTE-IDENTICAL] no E8 call / no E9 jmp / no 0F 8x long conditional / no
//  high-VA globals -- the body is the original's exact instruction sequence
//  (mov / cmp / jnz short / movss / subss / xorps / comiss / ja short /
//  retn 0Ch), emitted as naked asm so it matches the original 76 bytes.
typedef int (__thiscall *AudioZoneContainsPointFn)(int, int, int, const float *);
static __declspec(naked) int AudioZoneContainsPoint(int zone, int id1, int id2, const float *point)
{
    __asm
    {
        mov     eax, [esp+4]
        cmp     eax, [ecx+0Ch]
        jnz     short loc_fail
        mov     edx, [esp+8]
        cmp     edx, [ecx+10h]
        jnz     short loc_fail
        mov     eax, [esp+0Ch]
        movss   xmm0, [eax]
        subss   xmm0, [ecx+14h]
        xorps   xmm2, xmm2
        comiss  xmm2, xmm0
        movss   xmm1, [eax+4]
        subss   xmm1, [ecx+18h]
        ja      short loc_fail
        comiss  xmm2, xmm1
        ja      short loc_fail
        comiss  xmm0, [ecx+4]
        ja      short loc_fail
        comiss  xmm1, [ecx+8]
        ja      short loc_fail
        mov     al, 1
        retn    0Ch
    loc_fail:
        xor     al, al
        retn    0Ch
    }
}


//  AudioEmitterPolygonHit  (sub_1_148A8D0, 0x148A8E0 - 0x148AB31)  -- the emitter
//  polygon hit-test (cdecl: a1 = the emitter record, a2 = the zone-relative
//  point).  The even-odd ray-cast point-in-polygon over the emitter's polygon
//  (+0x20 = the vertex count, +0x24/+0x28 = the vertex {x, y} pairs): every
//  edge straddling the point's y contributes the x-intercept at that y
//  ((py - y1)/(y2 - y1) * (x2 - x1) + x1 -- each edge in the original's exact
//  two-point form) and the point's x is compared against it, flipping the
//  inside flag when px > intercept.  The original unrolls the edge walk
//  four-vertices-at-a-time -- the group-link edge from the previous group's
//  last vertex (the wrap edge vertex0 -> vertex_{n-1} for the first group,
//  selected through the running `off` byte-offset word) then the three
//  in-group edges -- and finishes with a scalar tail loop over the remaining
//  vertices (each edge cur -> prev); transcribed here with the same
//  two-pass shape and per-edge intercept forms.
//  [NOT byte-identical] placement-dependent (the 0F 8x long conditionals and
//  the float-divide ordering).
static int AudioEmitterPolygonHit(int emitter, const float *point)
{
    int count = *(int *)(emitter + 0x20);
    int inside = 0;
    int done = 0;                       // the processed-vertex count
    int prev = count - 1;               // the previous-vertex index
    if (count >= 4)
    {
        float px = point[0];
        float py = point[1];
        int off = 8 * prev;             // the link partner's byte offset
        float *v = (float *)(emitter + 0x30);
        do
        {
            float yA = v[-2], xA = v[-3];                  // vertex 4k
            float yB = *(float *)(off + emitter + 0x28);
            float xB = *(float *)(off + emitter + 0x24);
            if (((py > yA && yB >= py) || (py > yB && yA >= py))
                && px > (py - yA) / (yB - yA) * (xB - xA) + xA)
                inside = !inside;

            float yC = v[0], xC = v[-1];                   // vertex 4k+1
            if (((py > yC && yA >= py) || (py > yA && yC >= py))
                && px > (py - yC) / (yA - yC) * (xA - xC) + xC)
                inside = !inside;

            float yD = v[2], xD = v[1];                    // vertex 4k+2
            if (((py > yD && yC >= py) || (py > yC && yD >= py))
                && px > (py - yD) / (yC - yD) * (xC - xD) + xD)
                inside = !inside;

            float yE = v[4], xE = v[3];                    // vertex 4k+3
            if (((py > yE && yD >= py) || (py > yD && yE >= py))
                && px > (py - yE) / (yD - yE) * (xD - xE) + xE)
                inside = !inside;

            off = (int)v - 24 - emitter;
            prev = done + 3;
            done += 4;
            v += 8;
        } while (done < count - 3);
    }
    if (done < count)
    {
        float px = point[0];
        float py = point[1];
        int off = 8 * prev;
        float *v = (float *)(emitter + 8 * done + 0x28);   // y_done
        int left = count - done;
        do
        {
            float yCur = *v, xCur = v[-1];
            float yPrev = *(float *)(off + emitter + 0x28);
            float xPrev = *(float *)(off + emitter + 0x24);
            if (((py > yCur && yPrev >= py) || (py > yPrev && yCur >= py))
                && px > (py - yCur) / (yPrev - yCur) * (xPrev - xCur) + xCur)
                inside = !inside;
            off = (int)v - 0x28 - emitter;
            v += 2;
            --left;
        } while (left != 0);
    }
    return inside;
}


//  AudioZoneEmitterPick  (sub_1_148B490, 0x148B4A0 - 0x148B573)  -- the zone's
//  emitter picker (cdecl: zone, the id pair, the zone-relative point, the
//  16-byte out).  The zone's +0x0C/+0x10 id pair must match (a2, a3); then
//  the first emitter of the +0x20 array (bounded by the +0x1C count) whose
//  circle -- centre (+0x14/+0x18), radius (+0x1C) -- covers the zone-relative
//  point (sqrt((e.x - dx)^2 + (e.y - dy)^2) <= radius, dx/dy = point minus
//  the zone origin) AND passes AudioEmitterPolygonHit over its polygon wins:
//  out := {e[+4], e[+0], e_f[+8], e_f[+12]} and 1 is returned; 0 on a miss.
//  [NOT byte-identical] placement-dependent (the E8 call to
//  AudioEmitterPolygonHit + the sqrtss / float ordering).
static int AudioZoneEmitterPick(int zone, int id1, int id2, const float *point, int *out)
{
    if (id1 != *(int *)(zone + 0x0C) || id2 != *(int *)(zone + 0x10))
        return 0;
    float dx = point[0] - *(float *)(zone + 0x14);
    float dy = point[1] - *(float *)(zone + 0x18);
    float rel[2];
    rel[0] = dx;
    rel[1] = dy;
    unsigned count = *(unsigned *)(zone + 0x1C);
    if (count == 0)
        return 0;
    int **entries = (int **)*(int *)(zone + 0x20);
    unsigned i = 0;
    int entry = 0;
    for (;;)
    {
        entry = (int)*entries;
        float ex = *(float *)(entry + 0x14) - dx;
        float ey = *(float *)(entry + 0x18) - dy;
        if (sqrtf(ex * ex + ey * ey) <= *(float *)(entry + 0x1C)
            && AudioEmitterPolygonHit(entry, rel))
            break;
        ++i;
        entries = (int **)((char *)entries + 4);
        if (i >= count)
            return 0;
    }
    out[0] = *(int *)(entry + 4);
    out[1] = *(int *)(entry + 0);
    *(float *)(out + 2) = *(float *)(entry + 8);
    *(float *)(out + 3) = *(float *)(entry + 12);
    return 1;
}


//  AudioZoneEmitterFind  (sub_1_1464480, 0x1464490 - 0x146453A)  -- the zone-map
//  emitter query (cdecl: a1 = the zone id word, a2 = the 2-float point, a3 = the
//  16-byte out).  Walks the 0x1DDC8CC zone map's anchor circular list with the
//  FileSubsysZoneTreeIterNext iterator pair ({tag, node} on the stack -- the
//  original's _STL_VERIFY cursor/anchor checks, the F3InvalidParam no-ops,
//  included); for the first zone whose +0x0C/+0x10 id pair matches
//  (a1, GetVfsDesc()[17]) and that contains the point
//  (AudioZoneContainsPoint), picks the emitter (AudioZoneEmitterPick) and
//  returns its result; 0 when the list wraps without a match.  Callers:
//  AudioFaderAudioTeardown (the +0x300 listener position against VfsDesc[14],
//  the result feeding SetListenerEnvironmentalZone, sub_146DB10) and
//  sub_1_14E6330 (the entity position query feeding sub_1_14E6050).
//  [NOT byte-identical] placement-dependent (the E8 calls to GetVfsDesc /
//  AudioZoneContainsPoint / AudioZoneEmitterPick / FileSubsysZoneTreeIterNext
//  / __invalid_parameter_noinfo + the high-VA globals g_dword_1DDC8CC /
//  g_dword_1DDC8E4).
static int AudioZoneEmitterFind(int zoneId, const float *point, int *out)
{
    DWORD *vfs = GetVfsDesc();
    int tag = (int)g_dword_1DDC8CC;
    int anchor = (int)g_dword_1DDC8E4;
    int node = *(int *)anchor;
    for (;;)
    {
        anchor = (int)g_dword_1DDC8E4;
        if (tag == 0 || tag != (int)g_dword_1DDC8CC)
            F3InvalidParam();
        if (node == anchor)
            break;
        if (tag != 0)
            tag = *(int *)tag;
        else
            F3InvalidParam();
        if (node == ((int *)tag)[6])
            F3InvalidParam();
        int zone = node + 0x10;
        if (((AudioZoneContainsPointFn)AudioZoneContainsPoint)(zone, zoneId, vfs[17], point))
            return AudioZoneEmitterPick(zone, zoneId, vfs[17], point, out);
        int it[2];
        it[0] = tag;
        it[1] = node;
        FileSubsysZoneTreeIterNext(it);
        tag = it[0];
        node = it[1];
    }
    return 0;
}


//  AudioFaderAudioTeardown  (sub_147F9C0, 0x147F9C0 - 0x147FA6F)  -- thiscall:
//  the +0x334/-1 audio teardown.  When the +0x334 slot is set (!= -1) it is
//  committed directly; otherwise the zone map is queried for the emitter at
//  the +0x300 listener position (AudioZoneEmitterFind over GetVfsDesc()[14],
//  the 32-byte out block pre-seeded {-1, -1, 0, 0, 0, 0, 0, 0}) and the found
//  handle (out[1]) is committed -- or -1 on a miss.  The commit is
//  SetListenerEnvironmentalZone (the sub_146DB10 -> sub_1_1495840 ->
//  sub_1_148E3D0 chain: the dead AudioCommsRwLockGet getter + the dead thunk
//  frame folded per the AudioFaderVectorGroupSet precedent; the result is
//  unused -- the sole caller AudioEngineFaderDtor discards it).  [NOT
//  byte-identical] placement-dependent (the relative E8 calls).
static int AudioFaderAudioTeardown(void *obj)
{
    DWORD *o = (DWORD *)obj;
    if (o[0x334 / 4] != (DWORD)-1)
    {
        SetListenerEnvironmentalZone((int)o[0x334 / 4]);
        return 0;
    }
    float point[2];
    point[0] = *(float *)((char *)obj + 0x300);
    point[1] = *(float *)((char *)obj + 0x304);
    int out[8];
    out[0] = -1;
    out[1] = -1;
    out[2] = out[3] = out[4] = out[5] = out[6] = out[7] = 0;
    if (AudioZoneEmitterFind((int)GetVfsDesc()[14], point, out))
    {
        SetListenerEnvironmentalZone(out[1]);
        return 0;
    }
    SetListenerEnvironmentalZone(-1);
    return 0;
}


//  AudioFaderObjectChainFree  (sub_14806C0, 0x14806C0 - 0x14806F1, 49 B)  --
//  thiscall: the intrusive-map object-chain free.  The map's two sentinels sit
//  at obj + 4 while the comparator (the object whose vt[4] yields the key
//  offset) is obj itself, i.e. the same mapbase-4 comparator relationship
//  AudioFaderBlockListTeardown uses for a block-list node's +0x2C map:
//    1. MapFirstNode(obj + 4) -- the leftmost owning entry (0 when empty);
//    2. per entry, release the entry's +0x14 sub-object through its vtable
//       slot 0 (the result is discarded);
//    3. MapSuccessorEntry(obj + 4, obj, entry) -- the next owning entry -- and
//       repeat until the successor is null.
//  The sole callers (AudioEngineFaderDtor over the engine's +0x2F4 block and
//  AudioFaderBlockListTeardown over a node's +0x28 block) discard the result,
//  and the loop can only exit on the null successor, so the function always
//  returns 0 -- the original simply leaves the final MapSuccessorEntry eax in
//  place.  [NOT byte-identical] placement-dependent -- the two relative E8
//  calls (MapFirstNode 0x150B9B0 / MapSuccessorEntry 0x150C1E0) plus the
//  indirect vtable dispatch.
static int AudioFaderObjectChainFree(void *obj)
{
    typedef char (__thiscall *F3VT0Fn)(void *);
    char *o = (char *)obj;
    char *mapbase = o + 4;
    void *entry = MapFirstNode(mapbase);
    while (entry != 0)
    {
        void *sub = *(void **)((char *)entry + 0x14);
        (void)((F3VT0Fn)F3_VT(sub)[0])(sub);
        entry = MapSuccessorEntry(mapbase, o, entry);
    }
    return (int)entry;
}


//  AudioFaderBlockListTeardown  (0x1480CD0 - 0x1480D7E, 174 B)  -- thiscall.
//  One +0xE0 block-list node's teardown (the sole caller AudioEngineFaderDtor
//  walks the engine's +0xE0 node chain through it and discards the result):
//    1. AudioFaderObjectChainFree(this + 0x28) -- the node's own object chain
//       (the same leaf the dtor calls on the engine's +0x2F4 block);
//    2. while the node cursor (this + 0x1C) still owns the list, per node:
//       walk the node's +0x2C intrusive map with MapFirstNode /
//       MapSuccessorEntry (the comparator at node + 0x28) and release every
//       entry's +0x14 sub-object through its vtable slot 0; then latch the
//       +0x3C flag object's +0x0C byte -- 1 when its +0x08 count is positive,
//       otherwise the node's own vtable slot 2 result -- and advance through
//       *(node + 0x10), stopping as soon as a node's +0x18 slot no longer
//       points back at the cursor (the same +0x10 / +0x18 unlinking walk the
//       dtor runs over the +0xE0 chain);
//    3. when this + 0x38 is set, dispatch the node's vtable slot 1 and store
//       the result byte at (*(this + 0x38)) + 8.
//  Returns the last dispatch's result byte; the original simply leaves whatever
//  the last eax-producing call left there on the paths that skip both latches,
//  and the caller discards it.  [NOT byte-identical] placement-dependent (the
//  relative E8 calls to AudioFaderObjectChainFree / MapFirstNode /
//  MapSuccessorEntry plus the two indirect vtable dispatches).
static char AudioFaderBlockListTeardown(void *obj)
{
    typedef char (__thiscall *F3VT0Fn)(void *);
    char *o = (char *)obj;
    char result = (char)AudioFaderObjectChainFree(o + 0x28);
    char *cursor = o + 0x1C;
    char *node = *(char **)(o + 0x1C);
    while (node != 0)
    {
        char *mapbase = node + 0x2C;
        char *comparator = node + 0x28;
        void *entry = MapFirstNode(mapbase);
        while (entry != 0)
        {
            void *sub = *(void **)((char *)entry + 0x14);
            result = (char)((F3VT0Fn)F3_VT(sub)[0])(sub);
            entry = MapSuccessorEntry(mapbase, comparator, entry);
        }
        char *flagObj = *(char **)(node + 0x3C);
        if (flagObj != 0)
        {
            if (*(int *)(flagObj + 8) > 0)
                *(BYTE *)(flagObj + 0x0C) = 1;
            else
                *(BYTE *)(flagObj + 0x0C) = (char)((F3VT0Fn)F3_VT(node)[2])(node);
        }
        char *next = *(char **)(node + 0x10);
        if (*(char **)(node + 0x18) != cursor || next == 0
            || *(char **)(next + 0x18) != cursor)
            break;
        node = next;
    }
    char *owner = *(char **)(o + 0x38);
    if (owner != 0)
    {
        result = (char)((F3VT0Fn)F3_VT(o)[1])(o);
        *(BYTE *)(owner + 8) = (BYTE)result;
    }
    return result;
}


//  AudioFaderNodeTeardown / AudioFaderEffectTeardown  -- the +0x18/+0x00-tag walk's per-node audio
//  record teardowns (deep stubs).
static void AudioFaderNodeTeardown(void *obj, int a2) { (void)obj; (void)a2; }

static int AudioFaderEffectTeardown(void *obj, int a2) { (void)obj; (void)a2; return 0; }


//  IsReleaseSlotPending (0x1499510 - 0x1499516)  -- bool __thiscall: the +0x14
//  "addref pending" check (obj[3] == 1).
static int IsReleaseSlotPending(DWORD obj) { return *(DWORD *)(obj + 12) == 1; }


//  MarkReleaseSlotPending (0x14995A0 - 0x14995A6)  -- void __thiscall: the +0x14
//  "addref pending" clear (obj[3] = 2).
static void MarkReleaseSlotPending(DWORD obj) { *(DWORD *)(obj + 12) = 2; }


//  AudioFaderOutSlotUpdate  (0x14860A0 - 0x1486102)  -- the +0x18-walk out-slot updater
//  (thiscall, ecx = &i; byte-0x15 invalid-marker check).  Fully implemented:
//  mirrors the pseudocode walk -- the out slot's *this must be non-null, the
//  marker byte at v2+0x15 must be 0, then the iterate-by-values branch
//  (byte at v3+0x15 != 0: follow i = *(v2+4) while byte at i+0x15 == 0,
//  writing the out slot to i while it tracks the cursor) or the j-chain branch
//  (byte at v3+0x15 == 0: walk j = *v3 while byte at j+0x15 == 0, writing
//  the out slot to the last j).
static void AudioFaderOutSlotUpdate(void *slot)
{
    DWORD *o = (DWORD *)slot;
    if (o[0] == 0)
        F3InvalidParam();
    DWORD v2 = o[1];
    if (*(BYTE *)(v2 + 0x15) != 0)
        F3InvalidParam();
    else
    {
        DWORD v3 = *(DWORD *)(v2 + 8);
        if (*(BYTE *)(v3 + 0x15) != 0)
        {
            int i = *(DWORD *)(v2 + 4);
            while (*(BYTE *)(i + 0x15) == 0)
            {
                if (o[1] != *(DWORD *)(i + 8))
                    break;
                o[1] = (DWORD)i;
                i = *(DWORD *)(i + 4);
            }
            o[1] = (DWORD)i;
        }
        else
        {
            DWORD keep = v3;
            DWORD j = *(DWORD *)v3;
            while (*(BYTE *)(j + 0x15) == 0)
            {
                keep = j;
                j = *(DWORD *)j;
            }
            o[1] = keep;
        }
    }
}


//  AudioFaderReleaseOutSlotUpdate  (0x1475470 - 0x14754D2)  -- the +0x58-walk out-slot updater
//  (thiscall, ecx = &i; byte-0x19 invalid-marker check).  Fully implemented:
//  structurally identical to AudioFaderOutSlotUpdate with the marker byte at +0x19.
static void AudioFaderReleaseOutSlotUpdate(void *slot)
{
    DWORD *o = (DWORD *)slot;
    if (o[0] == 0)
        F3InvalidParam();
    DWORD v2 = o[1];
    if (*(BYTE *)(v2 + 0x19) != 0)
        F3InvalidParam();
    else
    {
        DWORD v3 = *(DWORD *)(v2 + 8);
        if (*(BYTE *)(v3 + 0x19) != 0)
        {
            int i = *(DWORD *)(v2 + 4);
            while (*(BYTE *)(i + 0x19) == 0)
            {
                if (o[1] != *(DWORD *)(i + 8))
                    break;
                o[1] = (DWORD)i;
                i = *(DWORD *)(i + 4);
            }
            o[1] = (DWORD)i;
        }
        else
        {
            DWORD keep = v3;
            DWORD j = *(DWORD *)v3;
            while (*(BYTE *)(j + 0x19) == 0)
            {
                keep = j;
                j = *(DWORD *)j;
            }
            o[1] = keep;
        }
    }
}


//  AudioFaderUnlinkSlot  (0x1485710 - 0x148571C)  -- thiscall: the +0xD8 list-unlink
//  helper: when the +0x6C cursor marker at the node's slot matches the
//  +0xD8 cursor, the +0x68/+0x64/+0x6C slots are unlinked (v3/v2 pairing),
//  the +0x6C and +0x64 and +0x68 slots are zeroed, and the +0xD8 cursor is
//  set to the next live node (or 0).
static void AudioFaderUnlinkSlot(void *cursor, void *node)
{
    DWORD *thisD = (DWORD *)cursor;
    DWORD *a2 = (DWORD *)node;
    if ((DWORD *)a2[27] == thisD)
    {
        DWORD v2 = a2[26];
        DWORD v3 = a2[25];
        if (v2 != 0)
        {
            if (v3 != 0) { *(DWORD *)(v2 + 100) = v3; *(DWORD *)(v3 + 104) = v2; }
            else { *thisD = v2; *(DWORD *)(v2 + 100) = 0; }
            a2[26] = 0;
            a2[25] = 0;
            a2[27] = 0;
        }
        else
        {
            if (v3 != 0) { *thisD = v3; *(DWORD *)(v3 + 104) = 0; }
            else { *thisD = 0; thisD[1] = 0; }
            a2[26] = 0;
            a2[25] = 0;
            a2[27] = 0;
        }
    }
}


//  AudioFaderRelease  (0x1474830 - 0x14748B5)  -- thiscall: the +0x60 object
//  release.  Loads the chain pointer (the dword at engine+0x78), the first
//  live node (the dword at engine+0x60), stores the release value at
//  engine+0xC0, and walks the node chain: each iteration re-reads the cursor
//  at engine+0x60 and the chain pointer at engine+0x78, rejects violations
//  via __invalid_parameter_noinfo, then advances the out-slot (AudioFaderReleaseOutSlotUpdate)
//  after flipping the +0x14 slot of the release object (IsReleaseSlotPending /
//  MarkReleaseSlotPending).  Terminates when the saved release value matches the chain
//  pointer (v5 == v6); the tail guard is the this == (_DWORD *)-32 debug
//  guard.  The out-slot is 8 bytes: the walk variable (the chain head) and
//  the release value (the slot AudioFaderReleaseOutSlotUpdate updates).
static void AudioFaderRelease(void *obj, DWORD a2)
{
    DWORD *thisD = (DWORD *)obj;   // engine+0x60
    DWORD v3 = *(thisD + 6);        // dword at engine+0x78 (the chain pointer)
    DWORD v4 = *(thisD);            // dword at engine+0x60 (the chain head)
    *(thisD + 24) = a2;             // dword at engine+0xC0 = a2
    DWORD outSlot[2];               // [0] = the chain head, [1] = the release value
    outSlot[1] = *(DWORD *)v3;      // the initial release value
    outSlot[0] = v4;
    DWORD v5 = outSlot[1];
    for (;;)
    {
        DWORD v6 = *(thisD + 6);   // the chain pointer again
        if (outSlot[0] == 0 || outSlot[0] != v4)
            F3InvalidParam();
        if (v5 == v6)
            break;
        DWORD deref = 0;
        if (outSlot[0] != 0)
            deref = *(DWORD *)outSlot[0];
        else
            F3InvalidParam();
        if (deref != 0 && v5 == *(DWORD *)(deref + 0x18))
            F3InvalidParam();
        DWORD pending = *(DWORD *)(v5 + 0x14);
        if (IsReleaseSlotPending(pending))
            MarkReleaseSlotPending(pending);
        AudioFaderReleaseOutSlotUpdate(outSlot);
        v5 = outSlot[1];
    }
    if (obj == (DWORD *)-32)
        F3InvalidParam();
}


//  ReleaseScratchSlot  (0x145DC90 - 0x145DCA0)  -- thiscall: release the +0x00 slot
//  of the scratch block (the stdcall vtable slot 2 at r+8).  0 when empty.
static int ReleaseScratchSlot(void *obj)
{
    DWORD r = *(DWORD *)obj;
    if (r != 0)
    {
        typedef int (__stdcall *fn)(DWORD);
        return ((fn)(*(DWORD *)r + 8))(r);
    }
    return r;
}


//  AudioEngineFaderDtor  (0x14833E0 - 0x1483612)  -- thiscall.  The CEngineFader
//  teardown: reads the +0x3C1 flag byte -- if non-zero, returns it.  Otherwise
//  runs the full teardown in the original order:
//    1. AudioFaderVectorGroupSet(+0x300/+0x310/+0x320 vectors, the +0x330 scalar --
//       implemented: the SetListenerSpaceCmd command staging) /
//       AudioFaderAudioTeardown(this) -- implemented: the +0x334/-1 audio
//       teardown over AudioZoneEmitterFind + SetListenerEnvironmentalZoneCmd /
//       AudioFaderObjectChainFree(this+0x2F4) -- implemented: the +0x2F4
//       intrusive-map chain free (MapFirstNode / MapSuccessorEntry + the
//       per-entry +0x14 vtable-slot-0 release)
//    2. the +0xE0 block-list free (AudioFaderBlockListTeardown, via the +0xE0 node chain --
//       implemented: the per-node chain free + map release + flag latch)
//    3. the +0xD8 node-list teardown (vtable slot 4 dispatch + vtable slot 2
//       AddRef/Release + unlinking)
//    4. the +0x338 object release (AudioFaderRelease)
//    5. the +0x18/+0x00-tag walk (AudioFaderNodeTeardown / AudioFaderEffectTeardown / AudioFaderOutSlotUpdate,
//       __invalid_parameter_noinfo checks)
//    6. SetFrontendEvent(+0x33C) when +0x3C0 is set and +0xD8/+0x1C are empty
//    7. the VfsDescDefaultCtor scratch block + ReleaseScratchSlot's release of the
//       scratch slot
//  The remaining stubs (AudioFaderNodeTeardown / AudioFaderEffectTeardown) are
//  unimplemented deep chains in this build.
static int AudioEngineFaderDtor(void *obj)
{
    DWORD *engine = (DWORD *)obj;
    int result = *(BYTE *)((char *)engine + 961);   // +0x3C1 flag byte
    if (result != 0)
        return result;

    // (1) The +0x300/+0x310/+0x320 vector group + the +0x330 scalar, then the
    // audio teardown tail, then the +0x2F4 object-chain free.
    AudioFaderVectorGroupSet((int)((char *)engine + 768), (int)((char *)engine + 784),
                (int)((char *)engine + 800), *(float *)((char *)engine + 816));
    AudioFaderAudioTeardown(engine);
    AudioFaderObjectChainFree((char *)engine + 756);

    // (2) The +0xE0 block-list free (engine+224 = the +0xE0 cursor).
    int v3 = *(DWORD *)((char *)engine + 224);
    char *v4 = (char *)engine + 224;
    while (v3 != 0)
    {
        AudioFaderBlockListTeardown((char *)v3);
        if (*(char **)((char *)v3 + 24) == v4)
        {
            v3 = *(DWORD *)((char *)v3 + 16);
            if (v3 == 0)
                break;
            if (*(char **)((char *)v3 + 24) == v4)
                continue;
        }
        v3 = 0;
    }

    // (3) The +0xD8 node-list teardown (engine+216 = the +0xD8 cursor).
    int v5 = *(DWORD *)((char *)engine + 216);
    if (v5 != 0)
    {
        char *cursorSlot = (char *)engine + 216;
        int v16;
        for (;;)
        {
            // The +0x6C-cursor check sets v16 = the next node to process.
            if (*(char **)((char *)v5 + 108) == cursorSlot)
            {
                DWORD v6 = *(DWORD *)((char *)v5 + 100);
                if (v6 == 0 || *(char **)((char *)v6 + 108) == cursorSlot)
                    v16 = (int)v6;
                else
                    v16 = 0;
            }
            else
            {
                v16 = 0;
            }

            // The +0x50 dispatch (vtable slot 2 of the node) and the +0xA8 marker.
            DWORD v7 = *(DWORD *)((char *)v5 + 80);
            BYTE flag = 0;
            if (v7 != 0)
            {
                DWORD inner = *(DWORD *)v7;
                typedef BYTE (__thiscall *fn_byte_thiscall)(DWORD thisPtr);
                fn_byte_thiscall fn = (fn_byte_thiscall)*(DWORD *)inner;
                flag = (fn(v7) == 0) ? 1 : 0;
            }
            *(BYTE *)((char *)v5 + 168) = flag;

            DWORD v8 = *(DWORD *)((char *)v5 + 136);
            if (v8 != 0)
            {
                *(BYTE *)((char *)v8 + 16) = *(BYTE *)((char *)v5 + 168);
                *(DWORD *)((char *)v8 + 8) = *(DWORD *)((char *)v5 + 160);
                *(DWORD *)((char *)v8 + 12) = *(DWORD *)((char *)v5 + 164);
            }

            // The +0x00 vftable-slot-4 dispatch: teardown when it returns 0.
            DWORD m = *(DWORD *)v5;
            typedef BYTE (__thiscall *fn_thiscall_this)(DWORD thisPtr);
            fn_thiscall_this fn4 = (fn_thiscall_this)*(DWORD *)(m + 16);
            if (fn4((DWORD)v5) == 0)
            {
                if (*(DWORD *)((char *)v5 + 120) > 0)
                {
                    if (*(DWORD *)((char *)v5 + 80) != 0)
                    {
                        DWORD v9 = *(DWORD *)((char *)v5 + 84);
                        if (v9 != 0)
                        {
                            DWORD edx2 = *(DWORD *)v9;
                            typedef void (__thiscall *fn_void_thiscall)(DWORD thisPtr);
                            fn_void_thiscall fn9 = (fn_void_thiscall)*(DWORD *)(edx2 + 4);
                            fn9(v9);
                        }
                        *(DWORD *)((char *)v5 + 84) = 0;
                        *(DWORD *)((char *)v5 + 80) = 0;
                    }
                    DWORD *v10 = (DWORD *)*(DWORD *)((char *)v5 + 136);
                    if (v10 != 0)
                    {
                        DWORD v11 = v10[1];
                        if (v11 != 0)
                        {
                            DWORD edx3 = *(DWORD *)v11;
                            typedef void (__thiscall *fn_void_thiscall)(DWORD thisPtr);
                            fn_void_thiscall fn11 = (fn_void_thiscall)*(DWORD *)(edx3 + 4);
                            fn11(v11);
                        }
                        v10[1] = 0;
                        v10[0] = 0;
                        *(DWORD *)((char *)v5 + 136) = 0;
                    }
                }
                else
                {
                    AudioFaderUnlinkSlot(cursorSlot, (void *)v5);
                    DWORD m2 = *(DWORD *)v5;
                    typedef void (__thiscall *fn_void2)(DWORD thisPtr);
                    fn_void2 fn40 = (fn_void2)*(DWORD *)(m2 + 40);
                    fn40((DWORD)v5);
                }
            }

            if (v16 == 0)
                break;
            v5 = v16;
        }
    }

    // (4) The +0x338 object release (AudioFaderRelease, the +0x60 member).
    AudioFaderRelease((char *)engine + 96, *(DWORD *)((char *)engine + 0x338));

    // (5) The +0x18/+0x00-tag walk: the per-node teardown (AudioFaderNodeTeardown /
    // AudioFaderEffectTeardown), the +0x18-walk out-slot update (AudioFaderOutSlotUpdate), and the
    // +0x33C SetFrontendEvent gate.
    {
        DWORD v12 = *(DWORD *)(*(DWORD *)((char *)engine + 0x18));
        DWORD v13 = *engine;
        DWORD v18 = v12;
        DWORD i = v13;
        for (;;)
        {
            DWORD v14 = *(DWORD *)((char *)engine + 0x18);
            if (i == 0 || i != v13)
                F3InvalidParam();
            if (v12 == v14)
                break;
            if (i != 0)
                i = *(DWORD *)i;
            else
                F3InvalidParam();
            if (v12 == *(DWORD *)(i + 0x18))
                F3InvalidParam();
            DWORD v15 = *(DWORD *)(v12 + 0x10);
            AudioFaderNodeTeardown((void *)v15, (int)engine);
            AudioFaderEffectTeardown((void *)v15, (int)engine);
            AudioFaderOutSlotUpdate(&i);
            v12 = v18;
        }
    }

    // (6) SetFrontendEvent(+0x33C) when the +0x3C0 flag is set and +0xD8/+0x1C are empty.
    if (*(BYTE *)((char *)engine + 960) != 0 &&
        *(DWORD *)((char *)engine + 216) == 0 &&
        *(DWORD *)((char *)engine + 28) == 0)
    {
        SetFrontendEvent((char *)engine + 0x33C);
    }

    // (7) The VfsDescDefaultCtor scratch block + the +0x00-slot release.
    DWORD scratch[18];
    VfsDescDefaultCtor(scratch);
    *(DWORD *)((char *)engine + 0x338) += scratch[1];
    return ReleaseScratchSlot(scratch);
}




//  ProcessDelegateDtor  (0x146DFA0 - 0x146DFA7)  -- the CProcessDelegateThiscall
//  deleter: load the +0x0C engine pointer and tail-jump into the engine
//  destructor.  [NOT byte-identical] E9 jmp (placement-dependent).
static int ProcessDelegateDtor(void *obj)
{
    DWORD child = *(DWORD *)((char *)obj + 0x0C);
    return AudioEngineFaderDtor((void *)child);
}


// CProcessDelegateThiscallCtor  (0x146E220 - 0x146E275)  -- the 16-byte
//  CProcessDelegateThiscall<CEngine> constructor (thiscall).  Installs its
//  vtable, zeroes +0x04/+0x08/+0x0C, allocates the 976-byte engine
//  (AudioEngineFaderCtor) into +0x0C (0 on OOM), sets +0x04 = this and
//  +0x08 = ProcessDelegateDtor, registers this with worker slot 0, returns this.
static void *CProcessDelegateThiscallCtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    o[0] = kCProcessDelegateThiscallVftable;
    o[1] = 0;
    o[2] = 0;
    o[3] = 0;
    void *mem = LHAlloc(976);
    DWORD sub = (mem != 0) ? (DWORD)AudioEngineFaderCtor(mem) : 0;
    o[3] = sub;
    o[1] = (DWORD)obj;
    o[2] = (DWORD)ProcessDelegateDtor;
    VfsWorkerCallbackRegister(obj, 0);   // 0x1476D00
    return obj;
}


// AudioEngineCtor  (0x1479440 - 0x14795A0)  -- thiscall.  The 340-byte
//  (0x154) audio-engine build: nine 32-byte node-list blocks (at +0x00, the
//  six loop blocks at +0x20..+0xC0, and +0xE0/+0x100), then the provider
//  query buffer (the 32-byte block allocated at +0x120, filled by
//  VfsProviderAlloc) and the a2/a3/a4 fields (+0x12C/+0x130/+0x140 etc.).
//  Returns obj.  [NOT byte-identical] placement-dependent (the LHAlloc /
//  VfsProviderAlloc / GetVfsDesc calls, the sub_147D080 helper's LHAlloc).
static void *AudioEngineCtor(void *obj, int a2, int a3, int a4)
{
    DWORD *o = (DWORD *)obj;

    AudioNodeListInit(obj);                    // +0x00
    char *node = (char *)obj + 0x20;
    for (int i = 0; i < 6; ++i)
    {
        AudioNodeListInit(node);               // +0x20..+0xC0 (six blocks)
        node += 0x20;
    }
    AudioNodeListInit((char *)obj + 0xE0);     // +0xE0
    AudioNodeListInit((char *)obj + 0x100);    // +0x100

    o[0x12C / 4] = (DWORD)a3;                   // +0x12C = a3
    o[0x134 / 4] = (DWORD)a3;                   // +0x134 = a3
    o[0x120 / 4] = 0;                           // +0x120 = 0 (then the provider block)
    o[0x128 / 4] = 0;                           // +0x128 = 0
    o[0x130 / 4] = (DWORD)a4;                   // +0x130 = a4
    o[0x138 / 4] = (DWORD)a4;                   // +0x138 = a4
    o[0x13C / 4] = 0;                           // +0x13C = 0
    o[0x140 / 4] = (DWORD)a2;                   // +0x140 = a2

    DWORD *v0 = GetVfsDesc();
    DWORD v12 = v0[4] * v0[3];                  // VfsDesc[3] * VfsDesc[4]
    o[0x124 / 4] = v12;                         // +0x124 = v12
    DWORD v13 = v12 * (v0[6] + v0[7]);          // v12 * (VfsDesc[6] + VfsDesc[7])

    void *block = LHAlloc(32);
    if (block != 0)
        block = VfsProviderAlloc(block, (unsigned int)v13, (unsigned int)v12, 1, 0x10000, 0);
    else
        block = 0;
    o[0x120 / 4] = (DWORD)block;                // +0x120 = the provider block
    o[0x148 / 4] = 0;                           // +0x148 = 0
    o[0x14C / 4] = 0;                           // +0x14C = 0
    o[0x150 / 4] = 0;                           // +0x150 = 0
    *(WORD *)((char *)obj + 0x144) = 0;         // +0x144 (WORD) = 0
    return obj;
}


//  GetRwLockCriticalSection  (0x148D350 - 0x148D35C)  -- extract the critical
//  section of the concurrency RW-lock object: load dword_1DDCCD8, call vtable[1]
//  (thiscall, offset 0x4 -- the +0x4 / vtable[1] thiscall slot), and return its
//  result (the CRITICAL_SECTION pointer as an int).
//  [NOT byte-identical] refs the high-VA global dword_1DDCCD8.
//  Shared with the VfsCacheQuery chain (VfsCacheQueryStateCtor 0x1496E90 in
//  engine/gamemain_vfs.cpp calls it through the 0x146D560 getter).
extern int GetRwLockCriticalSection(void)
{
    DWORD obj = g_dword_1DDCCD8;   // 0x1DDCCD8 -- dword_1DDCCD8
    return ((int (*)(DWORD))(*(DWORD *)obj + 4))(obj);
}


//  SyncLockedStateChains  (0x1496FA0 - 0x1497122)  -- the RWLock-guarded tick
//  state-update (thiscall, obj in ECX).  Acquires the RW-lock critical section
//  (GetRwLockCriticalSection above), commits *(obj + 8) = the value at *(obj +
//  0x28), then syncs two element chains:
//    chain 1: obj[4] (the obj+0x10 pointer) followed while the node's +0x1C is
//      the marker (obj+0x10); each node (v5) copies the float at v7 = *(v5 +
//      0x60) into v5+0x30, overwrites the int at v5+0x38 with *(v7 + 4) when the
//      committed value is >= v5+0x3C, copies the float at v7+8 into v5+0x40, and
//      overwrites the int at v5+0x48 with *(v7 + 12) when the committed value
//      is >= v5+0x4C, then advances through +0x14 while the node's +0x1C is the
//      marker (a node with a non-marker +0x1C ends the walk; a null +0x14 also
//      ends it).
//    chain 2: obj[1] (the obj+0x04 pointer) followed while the node's +0x10 is
//      the marker (obj+0x04); each node (v13) copies the float at v15 = *(v13
//      + 0x48) into v13+0x20, overwrites the int at v13+0x28 with *(v15 + 4)
//      when the committed value is >= v13+0x2C, walks the nested inner chain
//      (the node at v13+0x30, marker v13+0x30, each step copying the float at
//      v19 = *(v17+0x38) into v17+0x20 and the int at v17+0x28 with *(v19+4)
//      when the committed value is >= v17+0x2C), then copies the six float
//      slots (v15+0x0C/+0x08/+0x10 -> v13+0x88/+0x84/+0x8C), the int slots
//      (v15+0x18/+0x20/+0x24/+0x28/+0x2C/+0x30 -> v13+0x94/+0xA0/+0xA4/+0xA8/
//      +0xAC/+0xB8) and the byte flags (v15+0x1C/+0x1D/+0x1E/+0x1F ->
//      v13+0xF2/+0xF3/+0xF5/+0xF7), then advances through +0x08 while the
//      node's +0x10 is the marker (a node with a non-marker +0x10 ends the
//      walk; a null +0x08 also ends it).
//  [NOT byte-identical] relative E8 calls to GetRwLockCriticalSection /
//  CsGuardAcquire / CsGuardRelease plus the x87 float semantics (fld/fstp).
static void SyncLockedStateChains(void *obj)
{
    F3CsGuard guard;
    DWORD cs = GetRwLockCriticalSection();
    CsGuardAcquire(&guard, (CRITICAL_SECTION *)cs, 0);
    DWORD *o = (DWORD *)obj;
    o[2] = *(DWORD *)o[10];      // *(this + 8) = the committed value at *(this + 0x28)
    DWORD marker1 = (DWORD)(o + 4);   // this + 0x10
    DWORD *v5 = (DWORD *)o[4];        // the obj+0x10 pointer
    while (v5 != 0)
    {
        DWORD v7 = *(DWORD *)((char *)v5 + 0x60);
        if (v7 != 0)
        {
            *(float *)((char *)v5 + 0x30) = *(float *)v7;
            if (o[2] >= *(DWORD *)((char *)v5 + 0x3C))
                *(DWORD *)((char *)v5 + 0x38) = *(DWORD *)(v7 + 4);
            *(float *)((char *)v5 + 0x40) = *(float *)(v7 + 8);
            if (o[2] >= *(DWORD *)((char *)v5 + 0x4C))
                *(DWORD *)((char *)v5 + 0x48) = *(DWORD *)(v7 + 12);
        }
        if (*(DWORD *)((char *)v5 + 0x1C) == marker1)
        {
            v5 = (DWORD *)*(DWORD *)((char *)v5 + 0x14);
            if (v5 == 0)
                break;
            if (*(DWORD *)((char *)v5 + 0x1C) == marker1)
                continue;
        }
        v5 = 0;
    }
    DWORD marker2 = (DWORD)(o + 1);   // this + 0x04
    DWORD *v13 = (DWORD *)o[1];       // the obj+0x04 pointer
    while (v13 != 0)
    {
        DWORD v15 = *(DWORD *)((char *)v13 + 0x48);
        *(float *)((char *)v13 + 0x20) = *(float *)v15;
        if (o[2] >= *(DWORD *)((char *)v13 + 0x2C))
            *(DWORD *)((char *)v13 + 0x28) = *(DWORD *)(v15 + 4);
        DWORD v17 = *(DWORD *)((char *)v13 + 0x30);
        if (v17 != 0)
        {
            DWORD marker3 = (DWORD)((char *)v13 + 0x30);
            do
            {
                DWORD v19 = *(DWORD *)((char *)v17 + 0x38);
                *(float *)((char *)v17 + 0x20) = *(float *)v19;
                if (o[2] >= *(DWORD *)((char *)v17 + 0x2C))
                    *(DWORD *)((char *)v17 + 0x28) = *(DWORD *)(v19 + 4);
                if (*(DWORD *)((char *)v17 + 0x1C) != marker3)
                    break;
                v17 = *(DWORD *)((char *)v17 + 0x14);
                if (v17 == 0)
                    break;
            } while (*(DWORD *)((char *)v17 + 0x1C) == marker3);
        }
        *(float *)((char *)v13 + 0x84) = *(float *)(v15 + 8);
        *(float *)((char *)v13 + 0x88) = *(float *)(v15 + 12);
        *(float *)((char *)v13 + 0x8C) = *(float *)(v15 + 16);
        *(DWORD *)((char *)v13 + 0x94) = *(DWORD *)(v15 + 24);
        *(BYTE *)((char *)v13 + 0xF2) = *(BYTE *)(v15 + 28);
        *(BYTE *)((char *)v13 + 0xF3) = *(BYTE *)(v15 + 29);
        *(DWORD *)((char *)v13 + 0xA0) = *(DWORD *)(v15 + 32);
        *(DWORD *)((char *)v13 + 0xA4) = *(DWORD *)(v15 + 36);
        *(DWORD *)((char *)v13 + 0xA8) = *(DWORD *)(v15 + 40);
        *(DWORD *)((char *)v13 + 0xAC) = *(DWORD *)(v15 + 44);
        *(DWORD *)((char *)v13 + 0xB8) = *(DWORD *)(v15 + 48);
        *(BYTE *)((char *)v13 + 0xF5) = *(BYTE *)(v15 + 30);
        *(BYTE *)((char *)v13 + 0xF7) = *(BYTE *)(v15 + 31);
        if (*(DWORD *)((char *)v13 + 0x10) == marker2)
        {
            v13 = (DWORD *)*(DWORD *)((char *)v13 + 0x08);
            if (v13 == 0)
                break;
            if (*(DWORD *)((char *)v13 + 0x10) == marker2)
                continue;
        }
        v13 = 0;
    }
    CsGuardRelease(&guard);
}


// AudioTickEnterStep  (0x146D930 - 0x146D93C)  -- the audio tick enter step:
//  loads the concurrency reader-writer-lock object (g_dword_1DDCD74, via the
//  sub_1495860 getter 0x1495860) and tail-calls SyncLockedStateChains(this=lock)
//  (0x1496FA0).
//  [NOT byte-identical] -- a relative E8 call + an E9 tail-jmp to
//  SyncLockedStateChains (placement-dependent) plus the high-VA global.
static int AudioTickEnterStep(void)
{
    DWORD lock = g_dword_1DDCD74;   // sub_1495860 (0x1495860): the RWLock getter
    SyncLockedStateChains((void *)lock);   // 0x1496FA0 (thiscall) -- tail-call
    return 0;
}


//  forward declaration -- the definition is below (0x147AF40)
static DWORD AudioNodeConsumedWalk(DWORD v3_current, DWORD v7);


//  AudioTreeThrowOutOfRange  (the 0x147CC80 invalid-iterator throw)  -- noreturn.
//
//  The original builds a std::out_of_range("invalid map/set<T> iterator")
//  record over the CRT source-string machinery (F3AStringAssign +
//  AStringAssignRange + the dword_4_1DDCF88 report hook + the vftable
//  slot-+8 dtor + std::_Throw).  The guard is only reached on a sentinel
//  element, which the game never passes here, so a plain std::out_of_range
//  throw is functionally equivalent (the banktree.cpp precedent).
static __declspec(noreturn) void AudioTreeThrowOutOfRange(void)
{
    throw std::out_of_range("invalid map/set<T> iterator");
}


//  AudioTreeLeftMost  (0x147AC10 - 0x147AC2A)  -- the leftmost (minimum) node
//  of the subtree rooted at `node` (cdecl, one arg).  Walks the left-child
//  (+0x00) chain and returns the last node whose +0x11 sentinel byte is clear.
//  [BYTE-IDENTICAL] (naked asm -- no calls, no high-VA refs).
static __declspec(naked) void *AudioTreeLeftMost(void *node)
{
    __asm {
        mov     eax, [esp+4]
        mov     ecx, [eax]
        cmp     byte ptr [ecx+11h], 0
        jnz     short atm_exit
        lea     esp, [esp+0]            ; the original's alignment padding
    atm_loop:
        mov     eax, ecx
        mov     ecx, [eax]
        cmp     byte ptr [ecx+11h], 0
        jz      short atm_loop
    atm_exit:
        ret
    }
}


//  AudioTreeRightMost  (0x147ABF0 - 0x147AC0B)  -- the rightmost (maximum)
//  node of the subtree rooted at `node` (cdecl, one arg).  Mirror of
//  AudioTreeLeftMost over the right-child (+0x08) chain.
//  [BYTE-IDENTICAL] (naked asm -- no calls, no high-VA refs).
static __declspec(naked) void *AudioTreeRightMost(void *node)
{
    __asm {
        mov     eax, [esp+4]
        mov     ecx, [eax+8]
        cmp     byte ptr [ecx+11h], 0
        jnz     short arm_exit
        lea     ecx, [ecx+0]            ; the original's alignment padding
    arm_loop:
        mov     eax, ecx
        mov     ecx, [eax+8]
        cmp     byte ptr [ecx+11h], 0
        jz      short arm_loop
    arm_exit:
        ret
    }
}


//  AudioTreeRotateLeft  (0x147B840 - 0x147B88B)  -- red-black rotate-left
//  (original: thiscall + retn 4; obj in ECX, the node x on the stack).
//  Standard MSVC _Rb_tree rotate-left of node `x` (y = x->right): y takes
//  x's place (including the H[1] root slot / the parent-child relink), x
//  becomes y's left child.  The sentinel byte is at +0x11, the color byte
//  at +0x10 (the audio delegate tree's node layout).
//  [NOT byte-identical] placement-dependent (the C++ convention passes both
//  args on the stack instead of ECX + retn 4).
static void AudioTreeRotateLeft(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = *(char **)(X + 8);              // y = x->right
    char *yl = *(char **)Y;                   // y->left

    *(char **)(X + 8) = yl;                   // x->right = y->left
    if (*(BYTE *)(yl + 0x11) == 0)
        *(char **)(yl + 4) = X;               // y->left->parent = x

    char *xp = *(char **)(X + 4);             // x->parent
    *(char **)(Y + 4) = xp;                   // y->parent = x->parent

    char *H = *(char **)((char *)obj + 0x18);
    if (X == *(char **)(H + 4))               // x was the root
        *(char **)(H + 4) = Y;                // root = y
    else if (X == *(char **)xp)               // x was the left child
        *(char **)xp = Y;
    else
        *(char **)(xp + 8) = Y;               // x was the right child

    *(char **)Y = X;                          // y->left = x
    *(char **)(X + 4) = Y;                    // x->parent = y
}


//  AudioTreeRotateRight  (0x147AC50 - 0x147AC9F)  -- red-black rotate-right
//  (original: thiscall + retn 4).  Mirror of AudioTreeRotateLeft (y = x->left).
//  [NOT byte-identical] placement-dependent (the same convention difference).
static void AudioTreeRotateRight(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = *(char **)X;                    // y = x->left
    char *yr = *(char **)(Y + 8);             // y->right

    *(char **)X = yr;                         // x->left = y->right
    if (*(BYTE *)(yr + 0x11) == 0)
        *(char **)(yr + 4) = X;               // y->right->parent = x

    char *xp = *(char **)(X + 4);             // x->parent
    *(char **)(Y + 4) = xp;                   // y->parent = x->parent

    char *H = *(char **)((char *)obj + 0x18);
    if (X == *(char **)(H + 4))               // x was the root
        *(char **)(H + 4) = Y;                // root = y
    else if (X == *(char **)(xp + 8))         // x was the right child
        *(char **)(xp + 8) = Y;
    else
        *(char **)xp = Y;                     // x was the left child

    *(char **)Y = X;                          // y->right = x
    *(char **)(X + 4) = Y;                    // x->parent = y
}


//  AudioTreeEraseCurrent  (0x147CC80 - 0x147CF9D)  -- erase the current
//  element from the audio delegate tree and advance the saved iterator.
//  Original: thiscall + retn 0Ch (obj in ECX; a2 = the out pair, a3 = the
//  iterator, a4 = the element).  Steps:
//    1. the sentinel guard (element+0x11) -> AudioTreeThrowOutOfRange;
//    2. the in-place pair advance: element = AudioNodeConsumedWalk(iter,
//       element) (the original passes &arg_4 so the walk rewrites the
//       element slot; the old element pointer is kept for the splice);
//    3. the replacement selection: the left child when it is real and the
//       right is the sentinel, else the right child (the disasm's
//       promote-left splice at 0x147CD8F is dead code -- the both-real case
//       keeps the right child);
//    4. the splice (LABEL_10): the replacement takes the erased node's slot
//       (the H[1] root slot / the parent's +0 / +8 slot), and the
//       survivor->parent relink;
//    5. the H[0] leftmost / H[2] rightmost slot fixups: when a slot pointed
//       at the erased node it takes the replacement -- or its subtree edge
//       (AudioTreeLeftMost / AudioTreeRightMost), or the parent when the
//       replacement is the sentinel;
//    6. the erase fix-up loop (the standard MSVC red-black erase rebalance:
//       the sibling recolor + the AudioTreeRotateLeft / AudioTreeRotateRight
//       pairs while the node is black (color byte 1), climbing the parent
//       chain until the root slot), and the final root color force;
//    7. LHFree(the erased node), the count decrement (this[7], when > 0),
//       and the out pair { *obj, the advanced element }.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the
//  walk / rotate / leftmost / rightmost helpers + LHFree + the throw path).
static DWORD *AudioTreeEraseCurrent(void *obj, void *a2, DWORD iter, DWORD element)
{
    char *m = (char *)obj;
    char *el = (char *)element;

    if (*(BYTE *)(el + 0x11) != 0)
        AudioTreeThrowOutOfRange();               // noreturn

    // 2. the in-place pair advance (the walk rewrites the element slot)
    DWORD newElement = AudioNodeConsumedWalk(iter, (DWORD)el);

    // 3. the replacement selection
    char *L = *(char **)el;
    char *R = *(char **)(el + 8);
    char *survivor;
    if (*(BYTE *)(L + 0x11) != 0)
        survivor = R;
    else if (*(BYTE *)(R + 0x11) != 0)
        survivor = L;
    else
        survivor = R;

    // 4. the splice (LABEL_10)
    char *parent = *(char **)(el + 4);
    if (*(BYTE *)(survivor + 0x11) == 0)
        *(char **)(survivor + 4) = parent;
    char *H = *(char **)(m + 0x18);
    if (*(char **)(H + 4) == el)
        *(char **)(H + 4) = survivor;
    else if (*(char **)parent == el)
        *(char **)parent = survivor;
    else
        *(char **)(parent + 8) = survivor;

    // 5. the leftmost-slot fixup (H[0])
    H = *(char **)(m + 0x18);
    if (*(char **)H == el)
    {
        char *repl = (*(BYTE *)(survivor + 0x11) != 0)
                         ? parent
                         : (char *)AudioTreeLeftMost(survivor);
        *(char **)H = repl;
    }
    // the rightmost-slot fixup (H[2])
    H = *(char **)(m + 0x18);
    if (*(char **)(H + 8) == el)
    {
        char *repl = (*(BYTE *)(survivor + 0x11) != 0)
                         ? parent
                         : (char *)AudioTreeRightMost(survivor);
        *(char **)(H + 8) = repl;
    }

    // 6. the erase fix-up loop (the erased node was black -- color byte 1)
    if (*(BYTE *)(el + 0x10) == 1)
    {
        char *v6 = survivor;                      // the current node
        char *v9 = parent;                        // the climbing parent
        for (;;)
        {
            char *Hh = *(char **)(m + 0x18);
            if (v6 == *(char **)(Hh + 4))
                break;                            // reached the root slot
            if (*(BYTE *)(v6 + 0x10) != 1)
                break;                            // the current is red

            char *v20;
            if (v6 == *(char **)v9)
            {
                // the current is the parent's left child
                v20 = *(char **)(v9 + 8);         // the sibling (right child)
                if (*(BYTE *)(v20 + 0x10) == 0)
                {
                    *(BYTE *)(v20 + 0x10) = 1;
                    *(BYTE *)(v9 + 0x10) = 0;
                    AudioTreeRotateLeft(obj, v9);
                    v20 = *(char **)(v9 + 8);
                }
                if (*(BYTE *)(v20 + 0x11) != 0)
                {
                    v6 = v9;                      // LABEL_56
                    v9 = *(char **)(v9 + 4);
                    continue;
                }
                if (*(BYTE *)(*(char **)v20 + 0x10) != 1
                 || *(BYTE *)(*(char **)(v20 + 8) + 0x10) != 1)
                {
                    if (*(BYTE *)(*(char **)(v20 + 8) + 0x10) == 1)
                    {
                        *(BYTE *)(*(char **)v20 + 0x10) = 1;
                        *(BYTE *)(v20 + 0x10) = 0;
                        AudioTreeRotateRight(obj, v20);
                        v20 = *(char **)(v9 + 8);
                    }
                    *(BYTE *)(v20 + 0x10) = *(BYTE *)(v9 + 0x10);
                    *(BYTE *)(v9 + 0x10) = 1;
                    *(BYTE *)(*(char **)(v20 + 8) + 0x10) = 1;
                    AudioTreeRotateLeft(obj, v9);
                    break;
                }
                *(BYTE *)(v20 + 0x10) = 0;
                v6 = v9;
                v9 = *(char **)(v9 + 4);
                continue;
            }
            else
            {
                // the mirror: the current is the parent's right child
                v20 = *(char **)v9;               // the sibling (left child)
                if (*(BYTE *)(v20 + 0x10) == 0)
                {
                    *(BYTE *)(v20 + 0x10) = 1;
                    *(BYTE *)(v9 + 0x10) = 0;
                    AudioTreeRotateRight(obj, v9);
                    v20 = *(char **)v9;
                }
                if (*(BYTE *)(v20 + 0x11) != 0)
                {
                    v6 = v9;                      // LABEL_56
                    v9 = *(char **)(v9 + 4);
                    continue;
                }
                if (*(BYTE *)(*(char **)(v20 + 8) + 0x10) != 1
                 || *(BYTE *)(*(char **)v20 + 0x10) != 1)
                {
                    if (*(BYTE *)(*(char **)v20 + 0x10) == 1)
                    {
                        *(BYTE *)(*(char **)(v20 + 8) + 0x10) = 1;
                        *(BYTE *)(v20 + 0x10) = 0;
                        AudioTreeRotateLeft(obj, v20);
                        v20 = *(char **)v9;
                    }
                    *(BYTE *)(v20 + 0x10) = *(BYTE *)(v9 + 0x10);
                    *(BYTE *)(v9 + 0x10) = 1;
                    *(BYTE *)(*(char **)v20 + 0x10) = 1;
                    AudioTreeRotateRight(obj, v9);
                    break;
                }
                *(BYTE *)(v20 + 0x10) = 0;
                v6 = v9;
                v9 = *(char **)(v9 + 4);
                continue;
            }
        }
        *(BYTE *)(v6 + 0x10) = 1;                 // the final color force
    }

    // 7. the free + the count decrement + the out pair
    LHFree(el);
    if (*(DWORD *)(m + 0x1C) != 0)
        *(DWORD *)(m + 0x1C) -= 1;
    ((DWORD *)a2)[0] = *(DWORD *)m;
    ((DWORD *)a2)[1] = newElement;
    return (DWORD *)a2;
}


//  AudioDelegateTickStep  (0x1478F20 - 0x1478FE1)  -- the audio delegate tick
//  step (thiscall, obj in ECX; the audio-engine object).  Walks the element
//  pointer-chain at the obj+0x100 header, processing or erasing each element:
//    v1  = **(obj + 0x118)   // the current element
//    v2  = obj + 0x100       // the header
//    v3  = *v2               // the iterator pointer
//    v10 = v1; v9 = v3;
//  in a while (1) loop:
//    v4 = v2[6];                         // = *(DWORD*)(obj + 0x118) -- sentinel
//    if (v3 == 0 || v3 != *v2) __invalid_parameter_noinfo();
//    if (v1 == v4) break;
//    v5 = (v3 != 0) ? *v3 : 0;           // (+ __invalid_parameter_noinfo in the null case)
//    if (v1 == *(v5 + 24)) __invalid_parameter_noinfo();
//    v6 = *(v1 + 12);
//    if (*(v6 + 206) != 0 || (vtable dispatch via v6+0x10; v14 != v13)) {
//        AudioNodeConsumedWalk(&v9);     // updates the saved v10 in place (v10 = consumed element)
//        v1 = v10;                       // v3 (v9) itself is unchanged by the callee
//    } else {
//        v7 = AudioTreeEraseCurrent(v2, &v11, v3, v1);  // returns the 2-DWORD pair
//        v3 = *(_DWORD **)v7;
//        v1 = *(_DWORD *)(v7 + 4);
//        v8 = vtable[18] via *(_DWORD *)v6;             // thiscall(v6, 1)
//        v9 = v3; v10 = v1;
//        v8(v6, 1);
//    }
//  The gate dispatch (the else-branch guard): A = *(v6 + 16); B = *A;
//  C = *(B + 0x38); C(this = A, &gate) -- the gate buffer's dwords at +24
//  (v13) and +28 (v14) are compared; v14 != v13 marks the element consumed.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  __invalid_parameter_noinfo / AudioNodeConsumedWalk / AudioTreeEraseCurrent
//  + the indirect vtable dispatch through the v6+0x10 pointer and the v6
//  vtable).
static void AudioDelegateTickStep(void *obj)
{
    char *o = (char *)obj;
    DWORD *hdr = (DWORD *)(o + 0x100);            // v2: the element-chain header
    DWORD v1 = **(DWORD **)(o + 0x118);           // the current element
    DWORD v3 = *hdr;                              // the iterator pointer
    DWORD v9 = v3;
    DWORD v10 = v1;

    for (;;)
    {
        DWORD v4 = hdr[6];                        // the sentinel
        if (v3 == 0 || v3 != *hdr)
            F3InvalidParam();                     // the original: __invalid_parameter_noinfo (no return)
        if (v1 == v4)
            break;

        DWORD v5;
        if (v3 != 0)
            v5 = *(DWORD *)v3;
        else
        {
            F3InvalidParam();
            v5 = 0;
        }
        if (v1 == *(DWORD *)(v5 + 24))
            F3InvalidParam();

        DWORD v6 = *(DWORD *)(v1 + 12);
        int consumed = *(BYTE *)(v6 + 206) != 0;
        if (!consumed)
        {
            // the delegate query dispatch: C = (*(*(v6 + 16)))[0x38]; C(A, gate)
            char gate[32];
            DWORD a = *(DWORD *)(v6 + 16);
            typedef void (__thiscall *AudioGateQueryFn)(DWORD holder, char *out);
            ((AudioGateQueryFn)(void *)(*(DWORD *)(*(DWORD *)a + 0x38)))(a, gate);
            int v13 = *(int *)(gate + 24);
            int v14 = *(int *)(gate + 28);
            consumed = (v14 != v13);
        }

        if (consumed)
        {
            // the consume walk: advance the saved {v9, v10} pair in place
            v10 = AudioNodeConsumedWalk(v9, v10);
            v1 = v10;                             // v3 (v9) is unchanged
        }
        else
        {
            // erase the current element + advance, then release the node
            DWORD v11[2];
            DWORD *v7 = AudioTreeEraseCurrent(hdr, v11, v3, v1);
            v3 = v7[0];
            v1 = v7[1];
            v9 = v3;
            v10 = v1;
            typedef void (__thiscall *AudioReleaseFn)(DWORD holder, int flag);
            ((AudioReleaseFn)(void *)(*(DWORD *)(*(DWORD *)v6 + 0x48)))(v6, 1);
        }
    }
}


// SpinlockAcquire  (0x18A6010 - 0x18A609F)  -- the spinlock acquire (thiscall;
//  the 3-word lock control block in ECX).  Spins while the lock is held by
//  another thread (SwitchToThread every 64 iterations); when it is free,
//  CAS it to 1 and store the current thread id (at +8) and nesting count = 1
//  (at +4); when the current thread already holds it (same thread id at +8),
//  increments the nesting count at +4 and returns.  A stale thread id on the
//  empty-acquire path is an int 3 (a debug guard).  The sibling release is
//  SpinlockRelease.  Non-static: the NParticleSystem::ThreadedInterface
//  message-queue poster cluster (the 0x20FC364 queue spinlock) in
//  gamemain_gui.cpp calls it through the gamemain_internal.h extern.
//  [NOT byte-identical] -- relative E8 calls / the CRT stack cookie; the spin
//  loop and the thread-id stores are C++-visible.
DWORD SpinlockAcquire(DWORD *obj)
{
    int retry = 0;
    for (;;)
    {
        if (obj[0] == 0)
        {
            // free -> CAS it to 1 (double-checked re-read)
            DWORD v4 = obj[0];
            DWORD v5;
            do
            {
                v5 = v4;
                v4 = InterlockedCompareExchange(&obj[0], 1, v4);
            } while (v5 != v4);
            if (v4 == 0)
            {
                // we acquired the lock (the old value was 0)
                if (obj[2] != 0)
                    __debugbreak();
                DWORD tid = GetCurrentThreadId();
                obj[2] = tid;
                obj[1] = 1;
                return tid;
            }
            // CAS lost the race -> retry (shared retry block)
            if ((++retry & 0x3F) == 0)
                SwitchToThread();
            continue;
        }
        DWORD tid = GetCurrentThreadId();
        if (obj[2] == tid)
        {
            obj[1]++;             // re-entrant: nesting count++
            return tid;
        }
        // not-same-thread -> retry (shared retry block)
        if ((++retry & 0x3F) == 0)
            SwitchToThread();
    }
}


// SpinlockRelease  (0x18A5F20 - 0x18A5F7A)  -- the spinlock release (thiscall;
//  the 3-word lock control block in ECX).  Stale test: the stored thread id at
//  +8 must match the current thread or an int 3; the lock word at +0 must be
//  non-zero or an int 3; the nesting count at +4 is decremented; when it
//  reaches 0 the lock is released (thread id at +8 = 0, CAS the lock word to
//  0).  Otherwise (nesting remains) the lock stays held and the function just
//  returns the current thread id.  Non-static: the message-queue poster cluster
//  in gamemain_gui.cpp calls it through the gamemain_internal.h extern.
//  [NOT byte-identical] -- relative E8 calls / the CRT stack cookie; the
//  thread-id check and the release CAS are C++-visible.
DWORD SpinlockRelease(DWORD *obj)
{
    DWORD result = GetCurrentThreadId();
    if (obj[2] != result)
        __debugbreak();
    if (obj[0] == 0)
        __debugbreak();
    if (--obj[1] == 0)
    {
        obj[2] = 0;                    // clear the thread id
        DWORD v4 = obj[0];
        DWORD v5;
        do
        {
            v5 = v4;
            v4 = InterlockedCompareExchange(&obj[0], 0, v4);
        } while (v5 != v4);
        result = v4;                    // the old lock value (the CAS made it 0)
    }
    return result;
}


// AudioQueuePop  (0x5BC1C0 - 0x5BC34C)  -- the audio queue consumer (thiscall;
//  this = the 0x20-byte queue control block, obj in ECX).  Acquires the lock at
//  this + 0x14, then pops the head item out of the lock-free queue:
//    - non-empty (head != tail): advance the head+1 fields (this[0] -> the
//      head item's +8 next pointer, this[1] -> this[1] + 1) via a 64-bit CAS,
//      decrement the +0x10 count, free the old head item via the heap-free
//      slot (dword_2075B24 + 16, i.e. LHFree), release the lock, and return the
//      next item's [0] (the item's vtable pointer).
//    - drained (head == tail and the head item's next pointer is null): release
//      the lock and return 0.
//    - head == tail but the head item carries a next pointer (tail-advance
//      case): CAS the tail pair (this[2] -> the next pointer, this[3] -> this[3]
//      + 1) and retry.
//  [NOT byte-identical] -- the 64-bit CAS / the interlocked count decrement /
//  the relative E8 calls to SpinlockAcquire / SpinlockRelease + LHFree + the
//  high-VA heap-table slot; the retry loop and the cookie frame are C++-visible.
static int AudioQueuePop(void *obj)
{
    DWORD *ctrl = (DWORD *)obj;
    DWORD *lock = (DWORD *)((char *)obj + 0x14);
    SpinlockAcquire(lock);
    for (;;)
    {
        DWORD head = ctrl[0];
        DWORD q1 = ctrl[1];
        DWORD tail = ctrl[2];
        DWORD q3 = ctrl[3];
        DWORD next = *(DWORD *)((char *)head + 8);   // the head item's +8 next pointer
        if (head == tail)
        {
            if (next == 0)
            {
                SpinlockRelease(lock);
                return 0;
            }
            // tail-advance: move the tail pair to the head item's next pointer
            _InterlockedCompareExchange64((__int64 *)&ctrl[2],
                ((__int64)(q3 + 1) << 32) | (DWORD)next,
                ((__int64)q3 << 32) | tail);
            continue;
        }
        // non-empty: pop the head item
        DWORD v7 = *(DWORD *)((char *)next);         // the popped item's +0 field
        __int64 expected = ((__int64)q1 << 32) | head;
        __int64 desired = ((__int64)(q1 + 1) << 32) | next;
        if (_InterlockedCompareExchange64((__int64 *)&ctrl[0], desired, expected) == expected)
        {
            InterlockedDecrement(&ctrl[4]);           // the +0x10 count
            LHFree((void *)head);                     // free the old head item
            SpinlockRelease(lock);
            return (int)v7;
        }
        // CAS lost the race (unreachable while the lock is held) -> retry
    }
}


// AudioQueuePoll  (0x150D380 - 0x150D399)  -- the audio queue poll: the
//  AudioQueuePop pair at the unk_1DDCF88 / unk_1DDCF00 slots; returns the first
//  queue's popped item, or the second queue's when the first drains (0 = no
//  pending item).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  AudioQueuePop + the high-VA globals g_unk_1DDCF88 / g_unk_1DDCF00).
static int AudioQueuePoll(void)
{
    int result = AudioQueuePop((void *)&g_unk_1DDCF88);   // 0x150D380: call AudioQueuePop(&unk_1DDCF88)
    if (result != 0)
        return result;                                    // 0x150D398: retn
    return AudioQueuePop((void *)&g_unk_1DDCF00);          // 0x150D395: tail-call AudioQueuePop(&unk_1DDCF00)
}


// AudioQueueBlockRelease  (0x147AA20 - 0x147AA86)  -- the audio queue block
//  release helper (thiscall, slot in ECX = the +0x20 block slot, block on the
//  stack): when the block's +8 back-pointer equals the slot, hand off / repoint
//  the slot and null the block's three header DWORDs (+0/+4/+8).  The block's
//  two optional out-pointers (+0 = a source object, +4 = a release target)
//  follow a four-case contract:
//    +0 == 0, +4 == 0  -- [slot] = 0, [slot + 4] = 0
//    +0 != 0, +4 == 0  -- [slot] = +0 (repoint), [+0 + 4] = 0
//    +0 == 0, +4 != 0  -- [slot + 4] = +4, [+4] = 0
//    +0 != 0, +4 != 0  -- [+4] = +0 and [+0 + 4] = +4 (the two-way handoff)
//  [NOT byte-identical] placement-dependent (the relative call site from
//  AudioQueueItemProcess + the plain vtable-less body); declared as a plain
//  free function (thiscall hybrid in the original).
static void AudioQueueBlockRelease(char *slot, DWORD *v4)
{
    if (v4[2] != (DWORD)(DWORD)slot)
        return;                    // [v4 + 8] != slot: nothing to release
    DWORD v2 = v4[1];              // +0x04: the release-target object, if any
    DWORD v3 = v4[0];              // +0x00: the source object, if any
    if (v2 != 0)
    {
        if (v3 != 0)
        {
            *(DWORD *)v2 = v3;         // [v2] = v3
            *(DWORD *)(v3 + 4) = v2;    // [v3 + 4] = v2
        }
        else
        {
            *(DWORD *)(slot + 4) = v2;  // [slot + 4] = v2
            *(DWORD *)v2 = 0;
        }
        v4[1] = 0;
        v4[0] = 0;
        v4[2] = 0;
    }
    else
    {
        if (v3 != 0)
        {
            *(DWORD *)slot = v3;        // [slot] = v3
            *(DWORD *)(v3 + 4) = 0;
        }
        else
        {
            *(DWORD *)slot = 0;         // [slot] = 0
            *(DWORD *)(slot + 4) = 0;   // [slot + 4] = 0
        }
        v4[1] = 0;
        v4[0] = 0;
        v4[2] = 0;
    }
}


// AudioQueueItemEmitFn  -- the object's vtable slot 11 (offset 0x2C): thiscall
//  (this = +0x10 object, five stack words).  Used by AudioQueueItemProcess.
typedef void (__thiscall *AudioQueueItemEmitFn)(DWORD self, DWORD a2, int a3,
                                                DWORD a4, DWORD a5, char a6);


// AudioQueueItemProcess  (0x1478820 - 0x1478977)  -- the audio queue item
//  processor (thiscall, obj in ECX = the audio queue item object, a2 on the
//  stack = the queue item; retn 4).  Zeroes the +0xCE flag, then, when the item
//  byte at +0x2C is clear: accumulates the item's +0x1C/+0x20 counters into the
//  heap block held at +0x20 (+0x14 sum / +0x18 difference), carries +0x1C into
//  +0x88, subtracts (+0x1C, +0x20) from the 64-bit counter at +0x70 (signed),
//  releases the block (AudioQueueBlockRelease + vtable[1] + LHFree, incrementing
//  +0x80), then, when the outer condition holds, dispatches the object's
//  vtable slot 11 (the audio-engine "emit" method) with the item's
//  +0x10/+0x18/+0x24/+0x16 values and the release flag, accumulates +0x88 into
//  the 64-bit counter at +0x78, and computes the ring cursor +0x84 as
//  (+0x84 + 1) % (GetVfsDesc()[4] * ((+0x38 - +0x34) >> 2)).
//  [NOT byte-identical] placement-dependent (the relative calls to
//  AudioQueueBlockRelease / LHFree / GetVfsDesc, the indirect vtable
//  dispatches, the high-VA globals and the retn 4 hybrid); declared as a plain
//  free function.
static void AudioQueueItemProcess(void *obj, int a2)
{
    char *o = (char *)obj;
    DWORD *objd = (DWORD *)obj;
    DWORD *a2d = (DWORD *)a2;

    *(BYTE *)(o + 206) = 0;                // +0xCE = 0
    if (*(BYTE *)((char *)a2 + 44) != 0)   // +0x2C != 0: the early-out
        return;

    DWORD *v4 = *(DWORD **)(o + 32);        // +0x20 -> the block
    if (v4 == 0)
        return;

    v4[5] += a2d[7];                      // +0x14 += a2+0x1C
    v4[5] += a2d[8];                      // +0x14 += a2+0x20
    v4[6] -= a2d[7];                      // +0x18 -= a2+0x1C
    int v13 = 0;
    v4[6] -= a2d[8];                      // +0x18 -= a2+0x20
    objd[136 / 4] += a2d[7];              // +0x88 += a2+0x1C

    // the 64-bit counter at +0x70 -= (a2+0x1C) (unsigned) then -= sign-extended
    // a2+0x20 (signed)
    DWORD lo = objd[112 / 4];             // +0x70 (lo)
    DWORD hi = objd[116 / 4];             // +0x74 (hi)
    DWORD v5 = a2d[7];                    // a2+0x1C
    DWORD borrow = (lo < v5) ? 1u : 0u;   // CF of `lo -= v5`
    lo -= v5;
    hi -= borrow;
    int v12 = 0;
    DWORD v8 = a2d[8];                    // a2+0x20
    DWORD sext = ((signed int)v8 < 0) ? 0xFFFFFFFFu : 0u;
    borrow = (lo < v8) ? 1u : 0u;         // CF of `lo -= v8`
    lo -= v8;
    hi -= sext + borrow;
    objd[112 / 4] = lo;
    objd[116 / 4] = hi;

    DWORD v7 = v4[6];                     // +0x18
    if (v7 == 0 || a2d[6] != 0)           // a2+0x18 != 0 (or the difference was 0)
    {
        if (*(WORD *)(o + 148) == 353 && v4[3] == 0)
            v13 = 1;                      // +0x94 == 0x161 && +0x0C == 0
        borrow = (lo < v7) ? 1u : 0u;     // CF of `lo -= v7`
        lo -= v7;
        hi -= borrow;
        objd[112 / 4] = lo;
        objd[116 / 4] = hi;
        AudioQueueBlockRelease(o + 32, v4);   // 0x14788B8
        DWORD v8b = v4[4];                 // +0x10
        if (v8b != 0)
            ((void (__thiscall *)(DWORD))(*(DWORD *)v8b + 4))(v8b);   // vtable[1]
        v4[4] = 0;                        // +0x10 = 0
        v4[3] = 0;                        // +0x0C = 0
        LHFree(v4);                       // free the block
        objd[128 / 4] -= 1;               // +0x80 -= 1
        v12 = 1;
    }

    DWORD v9 = objd[136 / 4];             // +0x88
    if (v9 == objd[140 / 4]               // v9 == +0x8C
        || v13 != 0                       // the release flag
        || *(WORD *)(o + 148) == 353      // +0x94 == 0x161
        || objd[32 / 4] == 0)             // +0x20 == 0
    {
        // the object's vtable slot 11 (offset 0x2C): (this = +0x10,
        // item+0x10, v9, item+0x28, item+0x24, v12)
        DWORD p = *(DWORD *)(o + 16);     // +0x10 = the object
        DWORD q = *(DWORD *)p;            // *p = its vtable
        AudioQueueItemEmitFn fn = (AudioQueueItemEmitFn)(*(DWORD *)(q + 44));
        fn(p, a2d[4], v9, a2d[10], a2d[9], (char)v12);

        // the 64-bit add at +0x78 (unsigned), re-reading +0x88 after the dispatch
        DWORD _lo = objd[120 / 4];        // +0x78
        DWORD _hi = objd[124 / 4];        // +0x7C
        DWORD _v9 = objd[136 / 4];        // +0x88 (re-read)
        DWORD _carry = (_lo + _v9 < _lo) ? 1u : 0u;
        objd[120 / 4] = _lo + _v9;
        objd[124 / 4] = _hi + _carry;

        DWORD diff = objd[56 / 4] - objd[52 / 4];   // +0x38 - +0x34
        DWORD v10;
        if ((diff & 0xFFFFFFFCu) != 0)
            v10 = (DWORD)((int)(GetVfsDesc()[4]) * ((int)diff >> 2));   // sar 2
        else
            v10 = 0;
        DWORD v11 = (objd[132 / 4] + 1u) % v10;      // +0x84 = (+0x84 + 1) % v10
        objd[136 / 4] = 0;                           // +0x88 = 0
        objd[132 / 4] = v11;                         // +0x84 = v11
    }
}


// AudioTickFairnessPass  (0x1478B30 - 0x1478B9A)  -- the audio tick fairness /
// fall-through pass (thiscall, obj in ECX).  Reads the counter pair at
// +0x128 / +0x138 and the quota at +0x130; when the pair's sum is below the
// quota, subtracts the sum from the quota, then walks the delegate chain with
// the guard at +0x1C: when the guard is clear, the element holder at +0x18 is
// dereferenced to the element pointer (b) and validated against *((*obj) + 0x18)
// (the __invalid_parameter_noinfo check -- the null case and the equality case
// both reproduce the original check, the null case calling the check-then-zero
// path), the delegate object at (b + 0x0C) is then probed for its +0x38 function
// pointer, and the delegate is invoked as a thiscall (self = the delegate
// object, stack args (1, 0)); the word at +0x96 of the delegate object is
// subtracted from the remaining quota and the walk repeats until the quota is
// exhausted or the guard clears.  [NOT byte-identical] the body calls
// __invalid_parameter_noinfo (reproduced here as the no-op F3InvalidParam) and
// performs an indirect thiscall dispatch (the +0x38 slot) -- placement-dependent.
static DWORD AudioTickFairnessPass(void *obj)
{
    BYTE *o = (BYTE *)obj;
    DWORD v2 = *(DWORD *)(o + 0x138) + *(DWORD *)(o + 0x128);
    DWORD result = *(DWORD *)(o + 0x130);
    if ((unsigned int)v2 < result)
    {
        result -= v2;
        DWORD remaining = result;
        if ((int)remaining > 0)
        {
            for (;;)
            {
                if (*(DWORD *)(o + 0x1C) == 0)
                    break;
                BYTE *a = *(BYTE **)(o + 0x18);       // the element holder
                BYTE *b = *(BYTE **)a;                 // the element pointer
                BYTE *c = *(BYTE **)o;                 // *obj
                BYTE *d;
                if (c != 0)
                    d = *(BYTE **)c;
                else
                {
                    F3InvalidParam();                  // the null-obj debug check
                    d = 0;
                }
                if (b == *(BYTE **)((BYTE *)d + 0x18))
                    F3InvalidParam();                  // the equality debug check
                BYTE *e = *(BYTE **)((BYTE *)b + 0x0C);  // the delegate object
                BYTE *f = *(BYTE **)e;                 // the vtable holder
                void *fn = *(void **)((BYTE *)f + 0x38); // the +0x38 slot
                result = (DWORD)((int (__thiscall *)(void *, int, int))(void *)fn)(e, 1, 0);
                WORD w = *(WORD *)((BYTE *)e + 0x96);
                remaining -= w;
                if ((int)remaining <= 0)
                    break;
            }
        }
    }
    return result;
}


//  AudioDelegateNodeAudioStep  (0x1478600 - 0x1478680)  -- the per-node audio
//  step (thiscall, this in ECX = the consumed node, a2 on the stack = the
//  +0x140 slot value).  The vtable[13] dispatch through the node's vtable holder
//  (+0x10, slot 13 = byte +0x34) with the float scratch slot on the stack;
//  when the slot float is >= 0.003 (dword_1BD1618) the +0xC0 counter is bumped
//  (clamped to 0xBB9) and the +0xC4 counter is cleared, otherwise the +0xC4
//  counter is bumped (clamped to 0x65) and the +0xC0 counter is cleared.
//  Returns the vtable[13] call's result.
static int AudioDelegateNodeAudioStep(void *node, DWORD a2)
{
    DWORD node_addr = (DWORD)node;
    DWORD holder = *(DWORD *)(node_addr + 0x10);
    typedef int (__thiscall *VTabCall13)(DWORD holder, float *v);
    float v = 0.0f;
    int result = ((VTabCall13)((DWORD *)(*(DWORD *)holder))[13])(holder, &v);
    if (v >= 0.003000000026077032f)
    {
        *(DWORD *)(node_addr + 0xC0) += (DWORD)a2;
        if (*(DWORD *)(node_addr + 0xC0) > 0xBB8u)
            *(DWORD *)(node_addr + 0xC0) = 0xBB9u;
        *(DWORD *)(node_addr + 0xC4) = 0;
    }
    else
    {
        *(DWORD *)(node_addr + 0xC4) += (DWORD)a2;
        if (*(DWORD *)(node_addr + 0xC4) > 0x64u)
            *(DWORD *)(node_addr + 0xC4) = 0x65u;
        *(DWORD *)(node_addr + 0xC0) = 0;
    }
    return result;
}


//  AudioEngineChainSelect  (0x1478260 - 0x14782A0)  -- the per-status chain
//  selector (thiscall, this in ECX = the audio-engine object, a2 on the stack =
//  the status byte).  Switches the status: 1 -> the tick-counter chain
//  (this + (word[this+0x144] + 1) * 32), 2 -> this, 3 -> this + 0xE0,
//  4 -> this + 0x100, anything else -> 0.
static DWORD AudioEngineChainSelect(DWORD obj, int a2)
{
    switch (a2)
    {
    case 1: return obj + (DWORD)(((DWORD)(unsigned int)(*(WORD *)(obj + 0x144)) + 1u) * 32u);
    case 2: return obj;
    case 3: return obj + 0xE0;
    case 4: return obj + 0x100;
    default: return 0;
    }
}


//  GetProcessDelegate  (0x14601D0 - 0x14601D2)  -- the CProcessDelegateThiscall
//  object getter (returns dword_1DDC820).
static int GetProcessDelegate(void) { return (int)g_dword_1DDC820; }


//  ProviderBlockInRange  (0x1477CE0 - 0x1477D01)  -- the provider-block bounds
//  check (thiscall; obj in ECX = the provider block, a2 on the stack = the
//  candidate buffer address).  Returns 1 when the address is within the block's
//  data buffer ([+0x0C] = the buffer, [+0x04] = totalBytes, i.e. the range
//  [+0x0C, +0x0C + +0x04)) -- else 0.
//  [NOT byte-identical] placement-dependent (the +0x0C / +0x04 reads).
static BOOL ProviderBlockInRange(void *obj, DWORD a2)
{
    DWORD *blk = (DWORD *)obj;
    DWORD buf = blk[3];                       // [+0x0C] = the data buffer
    if (a2 < buf)
        return 0;
    DWORD end = buf + blk[1];                 // [+0x04] = totalBytes
    if (end < a2)
        return 0;
    return 1;
}


//  ProviderBlockConsume  (0x1477EA0 - 0x1477F02)  -- the provider-block element
//  write (thiscall; obj in ECX = the provider block, a2 on the stack = the
//  element value, a pointer within the block's data buffer).  Computes the
//  buffer position for the element ((a2 - the data buffer) / the stride, the
//  stride = the block's [+0x00] count (+ the block's [+0x1C] stride when the
//  +0x18 byte is set)), writes the block's [+0x10] value at that position,
//  gates the position on ProviderBlockInRange (int 3 on a range miss), stores
//  the resulting buffer index at the block's [+0x10], traps (int 3) when the
//  index would run past the block's bound ([+0x08]), and increments the
//  block's [+0x14] bound.  Returns the ProviderBlockInRange result.
//  [NOT byte-identical] placement-dependent (the E8 call to ProviderBlockInRange
//  + the __debugbreak / __invalid_parameter_noinfo trap paths + the indirect
//  provider-block reads).
static BOOL ProviderBlockConsume(void *obj, DWORD a2)
{
    DWORD *blk = (DWORD *)obj;
    DWORD buf  = blk[3];                       // [+0x0C] = the data buffer
    BYTE  v4   = ((BYTE *)blk)[0x18];          // [+0x18]
    DWORD v5   = (v4 != 0) ? blk[7] : 0;       // [+0x1C]
    int   v6   = (int)(a2 - buf) / (int)(blk[0] + v5);   // the buffer index (signed div)
    int   v7   = (v4 != 0) ? (int)blk[7] * v6 : 0;        // imul (signed)
    DWORD blockAddr = (DWORD)((int)blk[0] * v6 + (int)buf + (int)v7);
    *(DWORD *)blockAddr = blk[4];              // write the block's [+0x10] value
    BOOL result = ProviderBlockInRange((void *)blk, blockAddr);
    if (result == 0)
        __debugbreak();
    blk[4] = (DWORD)v6;                        // [+0x10] = the index
    if ((DWORD)v6 >= blk[2])                   // [+0x08] = the bound
        __debugbreak();
    blk[5]++;                                  // [+0x14]++
    return result;
}


//  AudioQueueInsertTail  (0x147C9B0 - 0x147CA3F)  -- the audio-queue insertion
//  helper (thiscall; obj in ECX = the insertion array, a2 (the out-slot),
//  a3 / a4 = the descriptor, a4 = the insertion position (INS), Source = the
//  end pointer).  Writes the out-slot {array[0], INS}, then, when the
//  insertion position differs from the end pointer, shifts the tail (a
//  memmove_s of the [Source, Source + 4*v10) bytes to INS, v10 = (this[4] -
//  Source) >> 2) and updates the array's end pointer (this[4] = 4*v10 + INS).
//  In the ported caller the end pointer always equals Source, so v10 always
//  computes to 0 and the memmove is dead code (kept for exactness).  Returns
//  the out-slot (the 2-DWORD local out-pointer).
//  [NOT byte-identical] placement-dependent (the E8 call to _memmove_s + the
//  __invalid_parameter_noinfo checks + the high-VA reads).
static DWORD AudioQueueInsertTail(DWORD arr, DWORD *outSlot, DWORD ins, DWORD source)
{
    DWORD *a = (DWORD *)arr;
    outSlot[0] = 0;                            // the out-slot is cleared first
    if (arr == 0u || a[3] > ins || ins > a[4])
        F3InvalidParam();                      // the this / bounds checks
    outSlot[0] = a[0];                          // {this[0], INS}
    outSlot[1] = ins;
    if (a[3] > source || source > a[4])
        F3InvalidParam();
    if (outSlot[0] == 0u || outSlot[0] != a[0])
        F3InvalidParam();
    if (ins != source)
    {
        int v10 = (int)(a[4] - source) >> 2;
        DWORD end = 4u * (DWORD)v10 + ins;
        if (v10 > 0)
            memmove_s((char *)(DWORD)ins, 4 * (DWORD)v10, (const char *)(DWORD)source,
                      4 * (DWORD)v10);
        a[4] = end;                            // the array's end pointer
    }
    return (DWORD)outSlot;
}


//  AudioQueueInsert  (0x1478D20 - 0x1478E23)  -- the audio-queue insertion
//  (thiscall; obj in ECX = the audio-engine object (dword_1DDCCD0), a2 on the
//  stack = the insert value (the +0x96 word), a3 on the stack = the insertion
//  array (the +0x28 slot: 5 DWORDs)).  The per-node audio-queue builder:
//    (1) the +0x130 / +0x134 / +0x138 updates -- the +0x138 field follows the
//        +0x130 field (the deficit moves into the +0x134 counter when the
//        +0x130 - +0x138 sum is below a2);
//    (2) the loop over the insertion array (a3[3] .. a3[4]): the bounds are
//        re-checked every iteration (via the no-op F3InvalidParam), the stale
//        descriptor pointer (a3[0], captured before the loop) is re-compared
//        against the fresh a3[0], each element is checked against the
//        provider block's data buffer ([+0x120] = the provider block, [+0x0C]
//        = the data buffer, [+0x04] = totalBytes) and the element that is
//        within the buffer is passed to ProviderBlockConsume, and the cursor
//        is then re-checked against the provider descriptor and advanced by 4;
//    (3) the tail insertion (AudioQueueInsertTail -- the out-slot
//        {array[0], array[3]} and the array's end pointer (array[4] = array[3])).
//  Returns the out-slot (the 2-DWORD local out-pointer).
//  [NOT byte-identical] placement-dependent (the E8 calls to ProviderBlockConsume /
//  AudioQueueInsertTail / __invalid_parameter_noinfo + the indirect +0x120
//  provider-block reads).
static DWORD AudioQueueInsert(DWORD obj, DWORD a2, DWORD a3)
{
    DWORD *o   = (DWORD *)obj;
    DWORD *arr = (DWORD *)a3;

    DWORD v4 = o[78];                   // +0x138
    DWORD v5 = o[76] - v4;              // +0x130 - +0x138
    DWORD v6;
    DWORD v7;
    if (v5 < a2)
    {
        v7 = a2 - v5;                   // the deficit (moves into +0x134)
        v6 = v5 + v4;                   // +0x130
    }
    else
    {
        v6 = a2 + v4;                   // +0x138 + a2
        v7 = 0;
    }
    o[77] += v7;                        // +0x134 += v7
    o[78]  = v6;                        // +0x138 = v6

    DWORD descriptor = arr[0];          // the stale descriptor (a3[0])
    DWORD v8 = arr[3];                  // the current element pointer (a3[3])
    if (v8 > arr[4])
        F3InvalidParam();

    for (;;)
    {
        DWORD source  = arr[4];          // the end pointer (re-read each iteration)
        DWORD loopTop = v8;
        if (arr[3] > arr[4])
            F3InvalidParam();
        DWORD fresh = arr[0];
        if (descriptor == 0u || descriptor != fresh)
            F3InvalidParam();
        if (v8 == source)
            break;
        DWORD v11 = (descriptor != 0u) ? *(DWORD *)descriptor : 0;
        if (descriptor == 0u)
            F3InvalidParam();
        if (v8 >= *(DWORD *)(v11 + 0x10))
            F3InvalidParam();

        // the provider-block check (the +0x120 provider block)
        DWORD providerBlock = o[72];     // +0x120 = the provider block
        DWORD v13 = *(DWORD *)v8;        // the element value
        DWORD buf  = *(DWORD *)(providerBlock + 0x0C);
        if (v13 >= buf)
        {
            DWORD endBuf = *(DWORD *)(providerBlock + 4) + buf;
            if (endBuf >= v13)
                ProviderBlockConsume((void *)(DWORD)providerBlock, v13);
            v8 = loopTop;               // the reset
        }

        // the second re-check (post-reset)
        DWORD v15 = (descriptor != 0u) ? *(DWORD *)descriptor : 0;
        if (descriptor == 0u)
            F3InvalidParam();
        if (v8 >= *(DWORD *)(v15 + 0x10))
            F3InvalidParam();

        v8 += 4;
    }

    // the tail insertion
    DWORD source   = arr[4];
    if (arr[3] > source)
        F3InvalidParam();
    DWORD ins       = arr[3];
    if (ins > source)
        F3InvalidParam();

    DWORD outSlot[2];
    (void)AudioQueueInsertTail(a3, &outSlot[0], ins, source);
    return (DWORD)&outSlot[0];
}


//  AudioTreeKeyBoundPair  (0x147C530 - 0x147C677)  -- the audio delegate tree
//  boundary-pair search (original thiscall + retn 8; obj in ECX = the chain --
//  the +0x18 tree-header / +0x1C count layout -- a2 on the stack = the 4-DWORD
//  out pair, a3 on the stack = the key-node pointer).  Two red-black descents
//  over the tree (the root = H[1]; the node layout: +0x00 left / +0x04 parent /
//  +0x08 right / +0x0C element / +0x11 sentinel-color byte):
//    descent 1 -- at each real node the element is compared against the key
//      with the chain-order rule (the element +0xBC limit vs the key +0xBC
//      limit; the element +0xC8 status: 2 -> limit < / 1 -> limit > / anything
//      else -> the raw element-pointer order): element < key -> descend the
//      right child; element >= key -> when the B candidate is still the
//      sentinel H and key < el (the reversed roles, gated on the key +0xC8
//      status), record B = the node; then record A = the node and descend the
//      left child; the loop ends when the left child is the sentinel.
//    descent 2 -- starts at the root (when B == H) or at B's left child; with
//      the key-status rule (the key +0xBC limit vs the element +0xBC limit;
//      the key +0xC8 status: 2 -> key-limit < / 1 -> key-limit > / anything
//      else -> the raw key-pointer < element-pointer order), when key < el
//      records B = the node and descends left, else descends right; ends at
//      the sentinel.
//  The out pair = { obj[0], A, obj[0], B } -- the two boundary nodes of the
//  key's equal range (H itself when the range is empty).  Returns the out
//  pointer.
//  [NOT byte-identical] the body is the original's exact instruction sequence
//  (the setnbe / setb comparison trick + the short-jump layout) emitted as
//  naked asm, with one unavoidable encoding difference: the original's 7-byte
//  disp32 lea alignment padding at 0x147C559 (8D A4 24 00000000) assembles to
//  the 3-byte form (8D 24 24) under the VS2008 inline assembler, shifting the
//  body by 4 bytes (the near jnz displacement at 0x147C54D follows).  The
//  same situation exists for AudioTreeLeftMost's padding.
static __declspec(naked) DWORD *AudioTreeKeyBoundPair(void *obj, DWORD *out, DWORD *keyPtr)
{
    __asm
    {
        sub     esp, 8
        mov     edx, ecx
        mov     eax, [edx+18h]
        mov     ecx, [eax+4]
        cmp     byte ptr [ecx+11h], 0
        push    ebx
        push    ebp
        push    esi
        push    edi
        mov     [esp+14h], edx             ; the this scratch (var_4)
        mov     ebp, eax                   ; A = H
        mov     [esp+10h], eax             ; B = H (var_8)
        jnz     atbp_lf0                   ; the root is the sentinel -> descent 2
atbp_l53:
        mov     eax, [esp+20h]             ; a3 = the key pointer
        mov     edi, [eax]                 ; the key node
        lea     esp, [esp+0]               ; the original's alignment padding (the
                                           ; original's 7-byte disp32 form assembles
                                           ; to the 3-byte form -- see the header)
atbp_l60:                                  ; the descent-1 loop
        mov     eax, [ecx+0Ch]             ; the element
        mov     edx, [eax+0BCh]            ; the element limit
        mov     esi, [edi+0BCh]            ; the key limit
        cmp     edx, esi
        jz      short atbp_l8e             ; the limits equal -> the pointer order
        mov     ebx, [eax+0C8h]            ; the element status
        cmp     ebx, 2
        jnz     short atbp_l82
atbp_l7e:
        cmp     edx, esi
        jmp     short atbp_l90
atbp_l82:
        cmp     ebx, 1
        jnz     short atbp_l8e
        cmp     edx, esi
        setnbe  dl                         ; status 1 -> the limit > (reverse)
        jmp     short atbp_l93
atbp_l8e:
        cmp     eax, edi
atbp_l90:
        setb    dl                         ; the raw element-pointer order
atbp_l93:
        test    dl, dl
        jz      short atbp_l9c
        mov     ecx, [ecx+8]               ; element < key -> the right child
        jmp     short atbp_lde
atbp_l9c:
        mov     edx, [esp+10h]             ; B
        cmp     byte ptr [edx+11h], 0
        jz      short atbp_lda
        mov     edx, esi                   ; the reversed compare (key vs element)
        mov     esi, [eax+0BCh]
        cmp     edx, esi
        jz      short atbp_lcd
        mov     ebx, [edi+0C8h]            ; the key status
        cmp     ebx, 2
        jnz     short atbp_lc1
atbp_lbd:
        cmp     edx, esi
        jmp     short atbp_lcf
atbp_lc1:
        cmp     ebx, 1
        jnz     short atbp_lcd
        cmp     edx, esi
        setnbe  al
        jmp     short atbp_ld2
atbp_lcd:
        cmp     edi, eax
atbp_lcf:
        setb    al
atbp_ld2:
        test    al, al
        jz      short atbp_lda
        mov     [esp+10h], ecx             ; B = the node (key < element)
atbp_lda:
        mov     ebp, ecx                   ; A = the node
        mov     ecx, [ecx]                 ; the left child
atbp_lde:
        cmp     byte ptr [ecx+11h], 0
        jz      atbp_l60                   ; real -> the descent-1 loop
        mov     eax, [esp+10h]             ; B
        mov     edx, [esp+14h]             ; the this
atbp_lf0:
        cmp     byte ptr [eax+11h], 0
        jz      short atbp_lfe
        mov     eax, [edx+18h]             ; H
        mov     edi, [eax+4]               ; descent 2 starts at the root
        jmp     short atbp_l00
atbp_lfe:
        mov     edi, [eax]                 ; descent 2 starts at B's left child
atbp_l00:
        cmp     byte ptr [edi+11h], 0
        jnz     short atbp_l54
atbp_l06:
        mov     ecx, [esp+20h]             ; a3
        mov     ecx, [ecx]                 ; the key node
        mov     ebx, [ecx+0BCh]            ; the key limit
atbp_l12:                                  ; the descent-2 loop
        mov     eax, [edi+0Ch]
        mov     edx, [eax+0BCh]
        cmp     ebx, edx
        jz      short atbp_l3a
        mov     esi, [ecx+0C8h]            ; the key status
        cmp     esi, 2
        jnz     short atbp_l2e
atbp_l2a:
        cmp     ebx, edx
        jmp     short atbp_l3c
atbp_l2e:
        cmp     esi, 1
        jnz     short atbp_l3a
        cmp     ebx, edx
        setnbe  al
        jmp     short atbp_l3f
atbp_l3a:
        cmp     ecx, eax
atbp_l3c:
        setb    al
atbp_l3f:
        test    al, al
        jz      short atbp_l4b
        mov     [esp+10h], edi             ; B = the node (key < element)
        mov     edi, [edi]                 ; the left child
        jmp     short atbp_l4e
atbp_l4b:
        mov     edi, [edi+8]               ; the right child
atbp_l4e:
        cmp     byte ptr [edi+11h], 0
        jz      short atbp_l12
atbp_l54:
        mov     eax, [esp+1Ch]             ; out
        mov     edx, [esp+14h]             ; the this
        mov     ecx, [edx]                 ; obj[0]
        pop     edi
        pop     esi
        mov     [eax], ecx
        mov     [eax+4], ebp               ; A
        mov     [eax+8], ecx
        mov     ecx, [esp+8]               ; B (the var_8 slot, post-pops)
        pop     ebp
        mov     [eax+0Ch], ecx
        pop     ebx
        add     esp, 8
        retn    8
    }
}


//  AudioTreeBoundSpanCount  (0x147C2B0 - 0x147C2E1)  -- the boundary-span step
//  counter (cdecl; a1 / a3 = the pair's two obj[0] words -- the F3InvalidParam
//  check fires when a1 == 0 or a1 != a3 -- a2 / a4 = the two boundary nodes,
//  a5 = the counter slot).  While a2 != a4: ++*a5 and a2 advances through
//  AudioNodeConsumedWalk(a1, a2) (the original walks through the &a1 slot, so
//  the a2 slot is rewritten in place and the walk's return value discarded).
//  Returns the final a2.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  __invalid_parameter_noinfo / AudioNodeConsumedWalk).
static DWORD AudioTreeBoundSpanCount(DWORD a1, DWORD a2, DWORD a3, DWORD a4, DWORD *a5)
{
    if (a1 == 0 || a1 != a3)
        F3InvalidParam();
    while (a2 != a4)
    {
        ++*a5;
        a2 = AudioNodeConsumedWalk(a1, a2);
    }
    return a2;
}


//  AudioTreeBoundSpanErase  (0x147D100 - 0x147D1DE)  -- the boundary-span erase
//  (original thiscall + retn 14h; obj in ECX = the chain, a2 on the stack =
//  the 2-DWORD out pair, a3 / a5 = the pair's two obj[0] words, a4 / a6 = the
//  boundary nodes).  The guards: a3 must be non-zero and equal obj[0] (the
//  F3InvalidParam check, re-checked each loop iteration against a5).
//    full-tree reset -- when a4 == H[0] && a6 == H: obj[0] = 0 (the
//      sub_147BAE0 helper 0x147BAE0, *this = 0), the H self-links (H[1] = H,
//      H[0] = H, H[8] = H) and the +0x1C count = 0; the out = { obj[0], H }.
//    erase loop -- otherwise while a4 != a6: a4 advances through
//      AudioNodeConsumedWalk(a3, a4) (the original walks through the &a3 slot,
//      rewriting the a4 slot in place) and AudioTreeEraseCurrent(obj, scratch,
//      a3, the old a4) erases the node; the out = { obj[0], the final a4 }.
//  Returns the out pointer.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  __invalid_parameter_noinfo / sub_147BAE0 / AudioNodeConsumedWalk /
//  AudioTreeEraseCurrent).
static DWORD *AudioTreeBoundSpanErase(void *obj, DWORD *a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6)
{
    char *m = (char *)obj;
    char *H = *(char **)(m + 0x18);
    DWORD first = *(DWORD *)m;

    if (a3 == 0 || a3 != first)
        F3InvalidParam();

    if (a4 == (DWORD)*(char **)H)
    {
        if (a5 == 0 || a5 != first)
            F3InvalidParam();
        if (a6 == (DWORD)H)
        {
            // the full-tree reset
            *(DWORD *)m = 0;                   // sub_147BAE0 (0x147BAE0): *this = 0
            *(char **)(H + 4) = H;             // H[1] = H
            *(DWORD *)(m + 0x1C) = 0;          // the +0x1C count = 0
            *(char **)H = H;                   // H[0] = H
            *(char **)(H + 8) = H;             // H[8] = H
            a2[0] = *(DWORD *)m;               // out = { obj[0], H }
            a2[1] = (DWORD)*(char **)H;
            return a2;
        }
    }

    // the erase loop
    for (;;)
    {
        if (a3 == 0 || a3 != a5)
            F3InvalidParam();
        DWORD cur = a4;
        if (cur == a6)
            break;
        a4 = AudioNodeConsumedWalk(a3, a4);    // the walk rewrites the a4 slot
        DWORD scratch;
        AudioTreeEraseCurrent(obj, &scratch, a3, cur);
    }
    a2[0] = *(DWORD *)m;
    a2[1] = a4;
    return a2;
}


//  AudioTreeKeyRangeErase  (0x147DF10 - 0x147DF7A)  -- the key equal-range
//  erase (original thiscall + retn 4; obj in ECX = the chain, a2 on the stack
//  = the key-node pointer).  The three-step chain:
//    (1) AudioTreeKeyBoundPair(obj, pair, a2) -- the boundary-pair search
//        (the pair = { obj[0], A, obj[0], B });
//    (2) AudioTreeBoundSpanCount(obj[0], A, obj[0], B, &counter) -- counts the
//        consume-walk steps from A to B (the number of equal nodes);
//    (3) AudioTreeBoundSpanErase(obj, pair, obj[0], A, obj[0], B) -- erases
//        the [A, B) span (or resets the whole tree when A == H[0] && B == H).
//  Returns the counter.  Replaces the [STUB] no-op; the callers (the
//  status-change tails of AudioDelegateNodeProcess / AudioDelegateNodeTeardown
//  and the four chain status bodies) discard the return value.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the
//  three chain helpers).
static DWORD AudioTreeKeyRangeErase(void *obj, DWORD *a2)
{
    DWORD pair[4];
    AudioTreeKeyBoundPair(obj, pair, a2);
    DWORD v7  = pair[0];
    DWORD v8  = pair[1];
    DWORD v9  = pair[2];
    DWORD v10 = pair[3];
    DWORD counter = 0;
    (void)AudioTreeBoundSpanCount(v7, v8, v9, v10, &counter);
    (void)AudioTreeBoundSpanErase(obj, pair, v7, v8, v9, v10);
    return counter;
}


//  ChainOrderCompare  (0x1477F10 - 0x1477F65)  -- the two-element chain-order
//  check (stdcall; a1 in EAX/EDX = the first element, a2 on the stack = the
//  second element).  Compares the two elements' +0xBC limit fields: when the
//  limits match, falls back to the raw element-pointer order; otherwise the
//  first element's +0xC8 status is consulted -- 2 -> the limit order forward
//  (limit <), 1 -> the limit order reverse (limit >), anything else -> the raw
//  element-pointer order.  Result is a BOOL (0 / 1) in EAX.
//  [BYTE-IDENTICAL] no E8 call / no E9 jmp / no 0F 8x long conditional / no
//  high-VA globals -- the body is the original's exact instruction sequence
//  (cmp / jnz short / sbb+neg / pop / retn 8), emitted as naked asm so it
//  matches the original 85 bytes exactly.
static __declspec(naked) BOOL ChainOrderCompare(DWORD a1, DWORD a2)
{
    __asm
    {
        mov     edx, [esp+4]
        mov     eax, [edx+0BCh]
        push    esi
        mov     esi, [esp+0Ch]
        mov     ecx, [esi+0BCh]
        cmp     eax, ecx
        jnz     short loc_limit
        cmp     edx, esi
        sbb     eax, eax
        neg     eax
        pop     esi
        retn    8
    loc_limit:
        push    edi
        mov     edi, [edx+0C8h]
        cmp     edi, 2
        jnz     short loc_status
        cmp     eax, ecx
        pop     edi
        sbb     eax, eax
        neg     eax
        pop     esi
        retn    8
    loc_status:
        cmp     edi, 1
        jnz     short loc_raw
        cmp     ecx, eax
        pop     edi
        sbb     eax, eax
        neg     eax
        pop     esi
        retn    8
    loc_raw:
        cmp     edx, esi
        pop     edi
        sbb     eax, eax
        neg     eax
        pop     esi
        retn    8
    }
}


//  AudioTreeTooLong  -- noreturn: the audio delegate tree's capacity guard.
//
//  The original builds a std::length_error("map/set<T> too long") record over
//  the CRT source-string machinery (F3AStringAssign + AStringAssignRange + the
//  dword_4_1DDCF88 report hook + the vftable slot-+8 dtor + std::_Throw).  The
//  count guard (obj+0x1C >= 0x3FFFFFFE) is never approached in this build, so a
//  plain std::length_error throw stands in (the BankCacheTreeTooLong /
//  MapTreeTooLong precedent).
static __declspec(noreturn) void AudioTreeTooLong(void)
{
    throw std::length_error("map/set<T> too long");
}


//  AudioTreeInsertHinted  (0x147D1E0 - 0x147D490)  -- the audio delegate tree
//  insert (original: thiscall + retn 10h; obj in ECX).  688 bytes.
//
//  void *AudioTreeInsertHinted(void *obj, void *out, int side, void *parent,
//                              void *keyp)
//  `side` picks the child slot when the parent is a real node (1 = left, 0 =
//  right); `keyp` supplies the node key (*keyp).  The tree object's +0x18 slot
//  holds the 20-byte head block H (H[0] = leftmost, H[1] = root, H[2] =
//  rightmost, H+0x10 = black, H+0x11 = the sentinel byte) and +0x1C the node
//  count; a node's +0x00 / +0x08 are its children, +0x04 its parent, +0x0C its
//  key, +0x10 its colour (0 = red, 1 = black) and +0x11 its sentinel byte.
//  Steps:
//    1. the capacity guard (obj+0x1C >= 0x3FFFFFFE) -> AudioTreeTooLong;
//    2. LHAlloc(20): the new node's children default to H, +0x04 = parent,
//       +0x0C = *keyp, and the colour / sentinel bytes are cleared -- the whole
//       initialisation is skipped when the allocation returns 0;
//    3. the node-count bump (obj+0x1C, unconditional);
//    4. the link: parent == H rebuilds the H triple (leftmost / root /
//       rightmost all take the node -- the empty-tree case), otherwise the node
//       is linked into the chosen child slot together with the H[0] leftmost /
//       H[2] rightmost slot fixups;
//    5. the insert fix-up loop (the standard MSVC red-black rebalance: the
//       uncle-red recolor + climb, else the rotate pair, with the original's
//       "i = parent" trick before the rotate) while the parent is red, then the
//       final root-colour force (H[1] -> black);
//    6. the out pair { *obj, the new node }.
//  Returns the out pointer.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to LHAlloc /
//  AudioTreeRotateLeft / AudioTreeRotateRight / AudioTreeTooLong).
static void *AudioTreeInsertHinted(void *obj, void *out, int side,
                                   void *parent, void *keyp)
{
    char *m = (char *)obj;
    char *H = *(char **)(m + 0x18);

    if ((unsigned int)*(DWORD *)(m + 0x1C) >= 0x3FFFFFFEu)
        AudioTreeTooLong();                     // throws; does not return

    char *node = (char *)LHAlloc(20);
    if (node != 0)
    {
        *(char **)node = H;                     // left  = the head block
        *(char **)(node + 4) = (char *)parent;
        *(char **)(node + 8) = H;               // right = the head block
        *(int *)(node + 0xC) = *(int *)keyp;    // the key
        *(BYTE *)(node + 0x10) = 0;             // red
        *(BYTE *)(node + 0x11) = 0;             // not the sentinel
    }

    *(DWORD *)(m + 0x1C) += 1;

    if (parent == (void *)H)
    {
        *(char **)(H + 4) = node;               // root
        *(char **)H = node;                     // leftmost
        *(char **)(H + 8) = node;               // rightmost
    }
    else if (side == 0)
    {
        *(char **)((char *)parent + 8) = node;  // parent->right
        if (parent == *(void **)(H + 8))
            *(void **)(H + 8) = node;           // the rightmost grew
    }
    else
    {
        *(char **)parent = node;                // parent->left
        if (parent == *(void **)H)
            *(void **)H = node;                 // the leftmost grew
    }

    // ---- the insert fix-up (the disasm's rebalance loop) ----
    char *i = node;                             // the node being balanced
    while (*(BYTE *)(*(char **)(i + 4) + 0x10) == 0)   // the parent is red
    {
        char *P = *(char **)(i + 4);            // the parent
        char *G = *(char **)(P + 4);            // the grandparent
        if (P == *(char **)G)                   // P == G->left
        {
            char *uncle = *(char **)(G + 8);
            if (*(BYTE *)(uncle + 0x10) == 0)   // uncle is red: recolor + climb
            {
                *(BYTE *)(P + 0x10) = 1;
                *(BYTE *)(uncle + 0x10) = 1;
                *(BYTE *)(G + 0x10) = 0;
                i = G;
                continue;
            }
            if (i == *(char **)(P + 8))         // i == P->right
            {
                i = P;                          // the original's trick: the
                AudioTreeRotateLeft(obj, P);    // recolor targets G below
            }
            *(BYTE *)(*(char **)(i + 4) + 0x10) = 1;
            *(BYTE *)(*(char **)(*(char **)(i + 4) + 4) + 0x10) = 0;
            AudioTreeRotateRight(obj, *(char **)(*(char **)(i + 4) + 4));
        }
        else                                    // P == G->right
        {
            char *uncle = *(char **)G;
            if (*(BYTE *)(uncle + 0x10) == 0)   // uncle is red: recolor + climb
            {
                *(BYTE *)(P + 0x10) = 1;
                *(BYTE *)(uncle + 0x10) = 1;
                *(BYTE *)(G + 0x10) = 0;
                i = G;
                continue;
            }
            if (i == *(char **)P)               // i == P->left
            {
                i = P;
                AudioTreeRotateRight(obj, P);
            }
            *(BYTE *)(*(char **)(i + 4) + 0x10) = 1;
            *(BYTE *)(*(char **)(*(char **)(i + 4) + 4) + 0x10) = 0;
            AudioTreeRotateLeft(obj, *(char **)(*(char **)(i + 4) + 4));
        }
    }
    *(BYTE *)(*(char **)(H + 4) + 0x10) = 1;    // the root is forced black

    *(void **)((char *)out + 4) = node;         // out[1] = the new node
    *(void **)out = *(void **)m;                // out[0] = the base pointer
    return out;
}


//  ChainReseatIterator  (0x147B060 - 0x147B0E9)  -- the +0x04-slot iterator
//  re-seat (thiscall; this in ECX = the stack-slot pair: first = the node
//  value, second = the saved chain state).  Re-seats the saved chain state
//  over the iterator chain.  Three cases: (1) when the byte at the head of
//  the chain is set, the saved state is replaced by the 2-word-forward walk
//  (the +0x08 slot) and the tail must not trip the sentinel check; (2) when
//  the +0x04-slot's head byte is set, walk forward through the +0x04 slot
//  (the sentinel byte at +0x11 is the chain terminator, the break checks the
//  saved state against the current element's first word), then the tail byte
//  at the re-seated slot's +0x11 must be clear or the trap fires; (3) the
//  +0x08-slot walk, advanced through the +0x08 slot (the sentinel byte at
//  +0x11 is the chain terminator).  Traps (__invalid_parameter_noinfo, the
//  no-op F3InvalidParam stand-in here) when the first slot word is 0, the
//  re-seated slot's byte at +0x11 is set, or the head path's tail is set.
//  [NOT byte-identical] placement-dependent (the E8 call to
//  __invalid_parameter_noinfo).
static void ChainReseatIterator(void *obj)
{
    DWORD *pair = (DWORD *)obj;
    if (pair[0] == 0u)
        F3InvalidParam();                     // original: __invalid_parameter_noinfo
    DWORD v2 = pair[1];                        // *(this + 1)
    if (*(BYTE *)(v2 + 0x11) != 0)
    {
        // the head path: the saved state is replaced by the 2-word-forward
        // walk, and the tail must not trip the sentinel check
        DWORD v3 = *(DWORD *)(v2 + 0x08);
        pair[1] = v3;
        if (*(BYTE *)(v3 + 0x11) == 0)
            return;
        F3InvalidParam();
        return;
    }
    DWORD v4 = *(DWORD *)v2;                   // *(this + 1) -> the node
    if (*(BYTE *)(v4 + 0x11) != 0)
    {
        // the +0x04-slot walk: the sentinel byte at +0x11 is the terminator
        DWORD i = *(DWORD *)(v2 + 0x04);
        for (;;)
        {
            if (*(BYTE *)(i + 0x11) != 0)
                break;
            if (pair[1] != *(DWORD *)i)
                break;
            pair[1] = i;
            i = *(DWORD *)(i + 0x04);
        }
        if (*(BYTE *)(pair[1] + 0x11) != 0)
        {
            F3InvalidParam();
            return;
        }
        pair[1] = i;
        return;
    }
    // the +0x08-slot walk: the sentinel byte at +0x11 is the terminator
    DWORD v3 = *(DWORD *)(v4 + 0x08);
    if (*(BYTE *)(v3 + 0x11) != 0)
    {
        pair[1] = v4;
        return;
    }
    for (;;)
    {
        DWORD next = *(DWORD *)(v3 + 0x08);
        if (*(BYTE *)(next + 0x11) != 0)
        {
            pair[1] = v3;
            return;
        }
        v3 = next;
    }
}


//  ChainTickAdvance  (0x147DDE0 - 0x147DF07)  -- the tick-counter chain
//  update (thiscall; this in ECX = the chain node, a2 on the stack = the
//  12-byte out-slot, a3 on the stack = the element limit).  Walks the
//  self-linked chain forward: when the byte at the head's +0x11 is clear,
//  the head node and the limit comparison (the +0xBC limit, the +0xC8 status
//  is 2 -> forward / 1 -> reverse) pick the next node (the "down" walk
//  through the head's +0x00 pointer vs the "along" walk through the +0x08
//  slot).  After the walk the base pointer (*this) is captured and the
//  re-seat / sentinel checks run: when the walk advanced and the far node
//  matches *(this[6]), the deep AudioTreeInsertHinted path writes { *v17, v17[1], 1 }
//  to the out-slot; otherwise the ChainReseatIterator helper re-seats the
//  saved state, and when the ChainOrderCompare check returns true, the
//  AudioTreeInsertHinted path writes { *v17, v17[1], 1 }; otherwise the
//  out-slot is written { v14, the far node, 0 }.  Returns the out-slot pointer.
//  The saved { base, node } pair (the original's var_8 / var_4 locals) is the
//  one both helpers share: ChainReseatIterator re-seats it in place, and the
//  node word keeps its pre-reseat value for the ChainOrderCompare check and the
//  no-advance fallback (the original restores var_4 there).
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  ChainReseatIterator / ChainOrderCompare / AudioTreeInsertHinted + the
//  __invalid_parameter_noinfo trap paths).
static DWORD ChainTickAdvance(DWORD obj, DWORD outSlot, DWORD limitPtr)
{
    DWORD v4 = *(DWORD *)(obj + 0x18);         // this[6] -- the raw node pointer
    DWORD v5 = *(DWORD *)(v4 + 4);             // v4[1] -- the chain node
    DWORD v6 = v4;                             // the far node (initial)
    bool v7 = true;                            // the tail-walk flag
    BYTE v20 = 1;                              // the AudioTreeInsertHinted side arg
    if (*(BYTE *)(v5 + 0x11) == 0)
    {
        DWORD v8 = *(DWORD *)limitPtr;         // the element limit
        DWORD v9 = *(DWORD *)(v8 + 0xBC);      // the +0xBC limit
        for (;;)
        {
            DWORD v10 = *(DWORD *)(v5 + 0x0C); // the head's +0x0C field
            DWORD v11 = *(DWORD *)(v10 + 0xBC);
            v6 = v5;                           // the far node (per-iteration)
            bool v12;
            bool skipAssign = false;
            if (v9 == v11)
            {
                v12 = (v8 < v10);
            }
            else
            {
                int v13 = *(DWORD *)(v8 + 0xC8);
                if (v13 == 2)
                {
                    v12 = (v9 < v11);
                }
                else if (v13 == 1)
                {
                    v7 = (v9 > v11);
                    skipAssign = true;
                }
                else
                {
                    v12 = (v8 < v10);
                }
            }
            if (!skipAssign)
                v7 = v12;
            v20 = (BYTE)(v7 ? 1 : 0);
            if (v7)
                v5 = *(DWORD *)v5;             // the "down" walk
            else
                v5 = *(DWORD *)(v5 + 0x08);    // the "along" walk
            if (*(BYTE *)(v5 + 0x11) != 0)
                break;
        }
    }
    DWORD v14 = *(DWORD *)obj;                 // the base pointer
    DWORD pair[2];                             // the saved { base, node } pair
    pair[0] = v14;
    pair[1] = v6;
    if (v7)
    {
        DWORD v16 = *(DWORD *)v4;              // *(this[6])
        if (v14 == 0u)
            F3InvalidParam();                  // original: __invalid_parameter_noinfo
        if (v6 == v16)
        {
            DWORD v17 = (DWORD)AudioTreeInsertHinted(
                (void *)obj, (void *)pair, 1, (void *)v6, (void *)limitPtr);
            *(DWORD *)outSlot = *(DWORD *)v17;
            *(DWORD *)(outSlot + 4) = *(DWORD *)(v17 + 4);
            *(BYTE *)(outSlot + 8) = 1;
            return outSlot;
        }
        // the ChainReseatIterator helper re-seats the saved state (the node
        // word is deliberately left at its pre-reseat value below)
        ChainReseatIterator((void *)pair);
        v14 = pair[0];
    }
    typedef BOOL (__stdcall *ChainOrderCompareFn)(DWORD a1, DWORD a2);
    if (((ChainOrderCompareFn)ChainOrderCompare)(*(DWORD *)(v6 + 0x0C), *(DWORD *)limitPtr) != 0)
    {
        DWORD v17 = (DWORD)AudioTreeInsertHinted(
            (void *)obj, (void *)pair, (DWORD)v20, (void *)v6, (void *)limitPtr);
        *(DWORD *)outSlot = *(DWORD *)v17;
        *(DWORD *)(outSlot + 4) = *(DWORD *)(v17 + 4);
        *(BYTE *)(outSlot + 8) = 1;
        return outSlot;
    }
    *(DWORD *)(outSlot + 4) = v6;
    *(DWORD *)outSlot = v14;
    *(BYTE *)(outSlot + 8) = 0;
    return outSlot;
}



//  AudioDelegateNodeWalk  (0x1488800 - 0x148888A)  -- the audio delegate
//  node-list walk helper (thiscall: this in ECX = the delegate descriptor,
//  a2 = the out-slot (2 DWORDs), a3 = the limit (the 4-byte read at the
//  outer char slot)).  Walks the chain starting at this[6] (the raw node
//  pointer): v4 = this[6], v5 = v4[1]; while the byte at v5 + 0x15 is clear,
//  if v5[3] >= limit (unsigned): v6 = v5 and v5 = *v5 (the "down" walk);
//  else v5 = v5[2] (the "along" walk).  The out-slot pair is { v7 = *this,
//  v6 } when the walk advanced (v6 != v8 = this[6] and limit >= v6[3]), else
//  { v7 = *this, v8 = this[6] } (the "nothing advanced" fallback).  Returns
//  void (the out-slot is written in place).
//  [NOT byte-identical] placement-dependent (the E8 call to
//  __invalid_parameter_noinfo).
static void AudioDelegateNodeWalk(DWORD *thisObj, DWORD *out, DWORD limit)
{
    DWORD v4 = thisObj[6];                    // this[6] -- the raw node pointer
    DWORD v5 = *(DWORD *)(v4 + 4);            // v4[1] -- the chain node
    DWORD v6 = v4;                            // v6 -- the far node (initial)
    while (*(BYTE *)(v5 + 0x15) == 0)
    {
        if (*(DWORD *)(v5 + 0x0C) >= limit)
        {
            v6 = v5;
            v5 = *(DWORD *)v5;
        }
        else
        {
            v5 = *(DWORD *)(v5 + 8);
        }
    }
    DWORD v7 = *(DWORD *)thisObj;             // this[0] -- the base pointer
    DWORD v8 = thisObj[6];                    // the raw node pointer
    if (v7 == 0)
        F3InvalidParam();                     // original: __invalid_parameter_noinfo (no return)
    if (v6 == v8 || limit < *(DWORD *)(v6 + 0x0C))
    {
        out[0] = v7;
        out[1] = v8;
    }
    else
    {
        out[0] = v7;
        out[1] = v6;
    }
}


//  AudioDelegateSearchElement  (0x1486720 - 0x14867AB)  -- the sorted-array
//  binary search (thiscall: this in ECX = the search descriptor (the array
//  at this[0], the count at this[2]), a2 = the target (the search key),
//  a3 = the found-flag out slot).  Searches the sorted DWORD-pointer array
//  at this[0] (count = this[2]) for the first element whose pointed-to DWORD
//  value is >= target: on a >= hit *foundFlag = 1, the mid index is
//  returned; otherwise, after the loop, the tail mid is re-walked and mid or
//  mid + 1 is returned depending on whether the target is below the value at
//  the tail mid.  Returns the index (int).
//  [NOT byte-identical] placement-dependent (no calls -- the arithmetic is
//  the original's signed-division sequence).
static int AudioDelegateSearchElement(DWORD *descr, DWORD target, BYTE *foundFlag)
{
    *foundFlag = 0;
    int count = (int)descr[2];                // this[2] -- the array count
    if (count == 0)
        return 0;
    int hi = count - 1;
    int lo = 0;
    DWORD base = descr[0];                    // this[0] -- the base pointer
    while (lo <= hi)
    {
        int mid = (lo + hi) / 2;              // the mid (signed division)
        DWORD ptr = *(DWORD *)(base + 4 * mid);   // base[mid] -- the pointer value
        DWORD value = *(DWORD *)ptr;               // the DWORD at the pointer's pointee
        if (value > target)
        {
            hi = mid - 1;
        }
        else
        {
            if (value >= target)
            {
                *foundFlag = 1;
                return mid;
            }
            lo = mid + 1;
        }
    }
    int mid = (lo + hi) / 2;
    DWORD ptr = *(DWORD *)(base + 4 * mid);
    DWORD value = *(DWORD *)ptr;
    if (target < value)
        return mid;
    return mid + 1;
}


//  AudioDelegateReleaseElement  (0x14815E0 - 0x1481618)  -- the element
//  counter decrement (thiscall: this in ECX = the element holder (the +0x14
//  array descriptor pointer), a2 = the target (the search key)).  Decrements
//  the +0x0B byte at the array element selected by the sorted-array binary
//  search (sub_1486720): the element is the pointer value at base[idx], where
//  the search key is the target.  Returns void (the decrement is a side
//  effect).
//  [NOT byte-identical] placement-dependent (the E8 call to sub_1486720).
static void AudioDelegateReleaseElement(DWORD *node, DWORD a2)
{
    DWORD v2 = *(DWORD *)(node + 4);           // this[1] -- the descriptor pointer
    if (v2 == 0)
        return;
    BYTE found = 0;
    int idx = AudioDelegateSearchElement((DWORD *)v2, a2, &found);
    if (found == 0)
        return;
    DWORD base = *(DWORD *)v2;                 // this[0] -- the base pointer
    DWORD v4 = *(DWORD *)(base + 4 * idx);     // base[idx] -- the element pointer value
    if (v4 == 0)
        return;
    int v5 = (int)*(BYTE *)(v4 + 0x0B);        // the +0x0B byte
    if (v5 != 0)
        *(BYTE *)(v4 + 0x0B) = (BYTE)(v5 - 1);
}


//  AudioDelegateInvoke  (0x1483D70 - 0x1483DF3)  -- the audio delegate invoke
//  (thiscall: this in ECX = the delegate descriptor, a2 = the limit (the
//  element-search sentinel), a3 = the target (the search key)).  The +0xEC
//  delegate invoke: walks the element chain (sub_1488800), validates the walked
//  far node (the base pointer != 0, the walked far node != the raw this[6],
//  the far node != the DWORD at (base-object slot 0 + 0x18)), then, when the
//  DWORD at (far + 0x10) is non-zero, decrements the +0x0B byte at the array
//  element selected by the sorted-array binary search (sub_1486720) via
//  sub_14815E0.  Returns void (the side effects are the decrement and the
//  walk).
//  [NOT byte-identical] placement-dependent (the E8 calls to sub_1488800 /
//  sub_14815E0 / __invalid_parameter_noinfo).
static void AudioDelegateInvoke(DWORD obj, DWORD a2, DWORD a3)
{
    DWORD out[2];                              // the walk's out-slot
    AudioDelegateNodeWalk((DWORD *)obj, out, a2);
    DWORD basePtr = out[0];                    // this[0] -- the base pointer
    DWORD raw6 = *(DWORD *)(obj + 0x18);        // this[6] -- the raw node pointer
    if (basePtr == 0)
        F3InvalidParam();                      // original: __invalid_parameter_noinfo (no return)
    DWORD baseObj = *(DWORD *)basePtr;         // the DWORD at the base object's slot 0
    DWORD farNode = out[1];                    // the walked far node
    if (farNode == raw6)
        return;                                // the walk did not advance -- nothing to do
    // the first trap check (the far node == the DWORD at (baseObj + 0x18))
    if (farNode == *(DWORD *)(baseObj + 0x18))
        F3InvalidParam();                      // original: __invalid_parameter_noinfo
    if (*(DWORD *)(farNode + 0x10) == 0)
        return;                                // the +0x10 word is clear -- nothing to do
    // the second trap check (the far node == the DWORD at (baseObj + 0x18))
    if (farNode == *(DWORD *)(baseObj + 0x18))
        F3InvalidParam();                      // original: __invalid_parameter_noinfo
    AudioDelegateReleaseElement((DWORD *)*(DWORD *)(farNode + 0x10), a3);
}


//  AudioDelegateFaderGate  (sub_14836A0, 0x14836A0 - 0x1483746, 166 B) --
//  the fader delegate-list membership gate (thiscall + `retn 4`: the delegate
//  node holder in ECX -- the self[0] cursor / self[0x18] anchor pair -- and
//  the search key on the stack).  Walks the holder's cursor chain (the
//  _STL_VERIFY anchor / back-pointer re-validation per the file's idiom)
//  until the end word reaches the anchor (the empty sentinel): at every node
//  it binary-searches the endWord[0x10][1] descriptor's sorted array
//  (AudioDelegateSearchElement) for the key and returns 1 when the found
//  element is non-null and carries its +0x0F set byte; otherwise it advances
//  the {cursor, endWord} pair through AudioFaderOutSlotUpdate and keeps
//  walking.  Returns 0 when the chain empties.  Its only caller is
//  SoundEventFaderGate.  [NOT byte-identical] placement-dependent (the
//  relative E8 calls + the two _STL_VERIFY pairs modelled as F3InvalidParam
//  no-ops).  IDA renamed sub_1_1483690 -> AudioDelegateFaderGate.
static char AudioDelegateFaderGate(int self, unsigned int a2)
{
    int anchor = *(int *)(self + 0x18);
    int pair[2];                       // {cursor, endWord} -- the out-slot pair
    pair[1] = *(int *)anchor;
    pair[0] = *(int *)self;
    for (;;)
    {
        if (pair[0] == 0 || pair[0] != *(int *)self)
            F3InvalidParam();
        if (pair[1] == anchor)
            return 0;
        if (pair[0] != 0)
            pair[0] = *(int *)pair[0];
        else
            F3InvalidParam();
        if (pair[1] == *(int *)(pair[0] + 0x18))
            F3InvalidParam();
        int *descr = *(int **)((*(int *)(pair[1] + 0x10)) + 4);
        unsigned char found = 0;
        int idx = AudioDelegateSearchElement((DWORD *)descr, a2, &found);
        if (found != 0)
        {
            DWORD elem = *(DWORD *)(*(DWORD *)descr + 4 * idx);
            if (elem != 0 && *(unsigned char *)((char *)(elem) + 0xF) != 0)
                return 1;
        }
        AudioFaderOutSlotUpdate(pair);
    }
}


//  SoundEventFaderGate  (sub_18F9650, 0x18F9650 - 0x18F965D, 13 B) -- the
//  sound-event fader gate (the sub_947200 SoundEventDispatch dispatcher's
//  per-event check): when the process delegate is live (g_byte_1DDC828 +
//  g_dword_1DDC820) it asks AudioDelegateFaderGate over the delegate's +0xC
//  node holder whether the event's name hash sits in the fader delegate list,
//  else 0.  The original's dead `mov eax,[g_dword_2075ED8]; mov ecx,[eax+
//  0x1C]` this-load plus the three re-push thunk frames (sub_145D650 /
//  sub_14603E0 / sub_146DFE0) are folded per the AudioFaderVectorGroupSet
//  precedent -- the getter result and the thunk frames are both discarded.
//  [NOT byte-identical] placement-dependent (the folded thunk chain).
//  IDA renamed sub_1_18F9640 -> SoundEventFaderGate.
extern int SoundEventFaderGate(int player, int nameHash)
{
    (void)player;
    if (g_byte_1DDC828 == 0)
        return 0;
    int delegate = (int)g_dword_1DDC820;
    if (delegate == 0)
        return 0;
    return (int)AudioDelegateFaderGate(*(DWORD *)(delegate + 0xC), (unsigned)nameHash);
}


//  AudioDelegateNodeTeardown  (0x14796A0 - 0x14797FA)  -- the node-consume
//  destroy / teardown path (thiscall, this in ECX = the consumed node).  The
//  full node-list teardown:
//    (1) the vtable[12] dispatch on the +0x10 holder (the consumed-node consume
//        dispatch -- the thiscall a1 = the holder);
//    (2) the node-list walk over the +0x20 iterator chain: per iteration the
//        head check (v3[2] == &(+0x20 slot)) rewrites the saved chain state, the
//        vtable[1] consume dispatch (a1 = v3[4], the vtable[1] helper on the
//        +0x10 slot), v3[4] / v3[3] are cleared, the node is LHFreed, the saved
//        iterator is re-read from the +0x20 slot and the +0x80 counter is
//        decremented;
//    (3) the tail block (status = +0xC8): when the status is not 4, the status-2
//        decrement over the audio-engine +0x148 status table ((v10 - 2 > 0x3E5 ? 2 : (v10 > 1 ? 1 : 0))),
//        the audio-chain selector via AudioEngineChainSelect, the +0x128 fader-counter
//        subtraction for status 3 (*(v9 + 0x128) -= word[+0x96]), the status=4
//        writeback, the tick-counter advance + ChainTickAdvance (when v9 + 0x100 != 0) and
//        the +0xEC delegate invoke via GetProcessDelegate + AudioDelegateInvoke (the +0xEC byte
//        is reset unconditionally after).
//  [NOT byte-identical] placement-dependent (the E8 calls + the indirect vtable
//  dispatches + the high-VA obj + the high-VA audio-engine global dword_1DDCCD0).
static DWORD AudioDelegateNodeTeardown(void *obj)
{
    DWORD node = (DWORD)obj;
    DWORD result = 0;

    // ---- (1) the vtable[12] dispatch on the +0x10 holder
    DWORD holder = *(DWORD *)(node + 0x10);
    typedef int (__thiscall *VTabCall12)(DWORD holder);
    result = (DWORD)((VTabCall12)((DWORD *)(*(DWORD *)holder))[12])(holder);

    // ---- (2) the node-list walk (the iterator chain at +0x20)
    DWORD iterator = *(DWORD *)(node + 0x20);
    DWORD slot = node + 0x20;
    while (iterator != 0)
    {
        if (*(DWORD *)(iterator + 8) == slot)
        {
            DWORD v5 = *(DWORD *)(iterator + 4);
            DWORD v6 = *(DWORD *)iterator;
            if (v5 != 0)
            {
                if (v6 != 0)
                {
                    *(DWORD *)v5 = v6;
                    *(DWORD *)(v6 + 4) = v5;
                }
                else
                {
                    *(DWORD *)(node + 0x24) = v5;
                    *(DWORD *)v5 = 0;
                }
            }
            else if (v6 != 0)
            {
                *(DWORD *)slot = v6;
                *(DWORD *)(v6 + 4) = 0;
            }
            else
            {
                *(DWORD *)slot = 0;
                *(DWORD *)(node + 0x24) = 0;
            }
            *(DWORD *)(iterator + 4) = 0;
            *(DWORD *)iterator = 0;
            *(DWORD *)(iterator + 8) = 0;
        }
        DWORD v7 = *(DWORD *)(iterator + 0x10);
        if (v7 != 0)
        {
            DWORD victim = *(DWORD *)v7;
            typedef void (__thiscall *VTabCall1)(DWORD victim);
            ((VTabCall1)((DWORD *)victim)[1])(v7);
        }
        *(DWORD *)(iterator + 0x10) = 0;
        *(DWORD *)(iterator + 0x0C) = 0;
        LHFree((void *)iterator);
        iterator = *(DWORD *)slot;
        (*(DWORD *)(node + 0x80))--;
    }

    // ---- (3) the tail block
    DWORD status = *(DWORD *)(node + 0xC8);
    if (status != 4u)
    {
        DWORD v9 = g_dword_1DDCCD0;
        if (status == 2u)
        {
            DWORD v10 = *(DWORD *)(node + 0xBC);
            DWORD v11 = 0;
            if ((int)v10 > 1)
                v11 = (v10 - 2u > 0x3E5u) ? 2u : 1u;
            DWORD *slot148 = (DWORD *)(v9 + 4u * v11 + 328u);
            if (*slot148 != 0)
                *slot148 = *slot148 - 1u;
        }
        result = AudioEngineChainSelect(v9, (int)status);
        if (result != 0)
        {
            DWORD slot1 = node;
            result = AudioTreeKeyRangeErase((void *)result, &slot1);
        }
        if (status == 3u)
        {
            DWORD target = v9 + 296u;
            if (target != 0)
                *(DWORD *)target = *(DWORD *)target - (DWORD)(unsigned int)(*(WORD *)(node + 0x96));
            result = target;
        }
        *(DWORD *)(node + 0xC8) = 4u;
        DWORD tick_ptr = v9 + 256u;
        if (tick_ptr != 0)
        {
            DWORD limit = node;
            DWORD outSlot[3];
            (void)ChainTickAdvance(tick_ptr, (DWORD)outSlot, (DWORD)&limit);
        }
        if (*(BYTE *)(node + 0xEC) != 0)
        {
            DWORD dlg = (DWORD)GetProcessDelegate();
            AudioDelegateInvoke(*(DWORD *)(dlg + 0x0C), *(DWORD *)(node + 0xE0), *(DWORD *)(node + 0xE4));
        }
        *(BYTE *)(node + 0xEC) = 0;
    }
    return result;
}


//  AudioDelegateNodeFullDrain  (0x1478980 - 0x1478A5F)  -- the +0x34-slot full-
//  drain step (the GetVfsDesc / AudioQueueBlockRelease / LHFree chain).  The
//  tail-dispatch step for the +0x00-[0x34] dispatch chain (the AudioDelegateNode
//  Process tail).  Calls the object's vtable[14] (the +0x34 slot, thiscall --
//  self = the holder, the 32-byte scratch pointer on the stack), reads the global
//  GetVfsDesc() twice (the first result discarded, the second returned on the
//  early-out path), then builds the ring-cursor divisor v10 = GetVfsDesc()[4] *
//  (word at +0x96).  When `(v10 + v13 - v12) != 0` (v12/v13 = the two scratch slots
//  at esp+0x28 / esp+0x2c) and the +0x20 slot holds a live block chain, drains
//  every block held at the +0x20 slot: accumulates the block sum into +0x14,
//  carries the quota accounting at +0x88/+0x70/+0x74, releases each fully-consumed
//  block (the +0x80 decrement, AudioQueueBlockRelease + the block's vtable[1] +
//  LHFree), then dispatches the object's vtable[11] (the emit method: self = the
//  holder, stack words 0 / v4 / 0 / 0 / 0), accumulates the drained count into the
//  64-bit counter at +0x78 (unsigned), subtracts it from the 64-bit counter at
//  +0x70 (unsigned, with borrow), and computes the ring cursor +0x84 = (+0x84 + 1)
//  % v10 (returning the integer quotient).  On the early-out path (the condition
//  not met or the +0x20 slot empty) the function returns the GetVfsDesc() pointer.
//  [NOT byte-identical] placement-dependent (the relative calls to GetVfsDesc /
//  AudioQueueBlockRelease / LHFree, the two indirect vtable dispatches (the scratch
//  written by the vtable[14] call + the emit thiscall), and the stack scratch);
//  declared as a plain free function.
static DWORD AudioDelegateNodeFullDrain(void *obj)
{
    BYTE *o = (BYTE *)obj;
    DWORD holder = *(DWORD *)(o + 16);

    typedef void (__thiscall *VTab14Fn)(DWORD holder, DWORD *scratch);
    DWORD scratch[8];      // 32 bytes -- the stack scratch passed to vtable[14]
    ((VTab14Fn)((DWORD *)(*(DWORD *)holder))[14])(holder, scratch);   // 0x1478995

    (void)GetVfsDesc();    // 0x1478997 -- result discarded
    DWORD *vdesc = GetVfsDesc();   // 0x147899c -- returned on the early-out path

    DWORD v3 = *(DWORD *)(o + 32);
    DWORD v10 = (DWORD)vdesc[4] * (DWORD)((unsigned int)(*(WORD *)(o + 150)));
    DWORD cond = v10 + scratch[7] - scratch[6];   // v13 - v12 + v10 (32-bit wraparound)
    if (cond != 0 && v3 != 0)
    {
        DWORD v4 = 0;                 // the drained count
        for (;;)
        {
            DWORD v5 = *(DWORD *)(o + 140);   // the quota at +0x8c
            if (v4 >= v5)
                break;
            DWORD v6 = v5 - v4;
            DWORD block_6 = *(DWORD *)(v3 + 24);   // block[6]
            if (v6 > block_6)
                v6 = block_6;
            *(DWORD *)(v3 + 20) += v6;            // block[5] += v6
            v4 += v6;
            bool v7 = (block_6 == v6);             // the block is fully consumed
            *(DWORD *)(v3 + 24) -= v6;             // block[6] -= v6
            if (v7)
            {
                *(DWORD *)(o + 128) -= 1;         // +0x80 -= 1
                AudioQueueBlockRelease((char *)(o + 32), (DWORD *)v3);
                DWORD v8 = *(DWORD *)(v3 + 16);   // block[4]
                if (v8 != 0)
                    ((void (__thiscall *)(DWORD))(void *)(*(DWORD *)v8 + 4))(v8);   // block vtable[1]
                *(DWORD *)(v3 + 16) = 0;           // block[4] = 0
                *(DWORD *)(v3 + 12) = 0;           // block[3] = 0
                LHFree((void *)v3);
                v3 = *(DWORD *)(o + 32);           // re-read the +0x20 slot
            }
            if (v3 == 0)
                break;
        }

        // the emit dispatch (vtable[11], slot 11 = byte +0x2c): self = holder,
        // stack words 0 / v4 / 0 / 0 / 0
        DWORD vt = *(DWORD *)holder;
        AudioQueueItemEmitFn fn = (AudioQueueItemEmitFn)((DWORD *)vt)[11];
        fn(holder, 0, (int)v4, 0, 0, 0);

        // the 64-bit counter at +0x78 += v4 (unsigned)
        DWORD lo = *(DWORD *)(o + 120);
        DWORD hi = *(DWORD *)(o + 124);
        DWORD carry = (lo + v4 < lo) ? 1u : 0u;
        *(DWORD *)(o + 120) = lo + v4;
        *(DWORD *)(o + 124) = hi + carry;

        // the 64-bit counter at +0x70 -= v4 (unsigned, with borrow)
        DWORD lo2 = *(DWORD *)(o + 112);
        DWORD hi2 = *(DWORD *)(o + 116);
        DWORD borrow = (lo2 < v4) ? 1u : 0u;
        *(DWORD *)(o + 112) = lo2 - v4;
        *(DWORD *)(o + 116) = hi2 - borrow;

        DWORD result = (*(DWORD *)(o + 132) + 1u) / v10;   // +0x84: (+0x84 + 1) % v10
        *(DWORD *)(o + 132) = (*(DWORD *)(o + 132) + 1u) % v10;
        return result;
    }
    return (DWORD)vdesc;   // the early-out path returns the GetVfsDesc() pointer
}


//  AudioQueueInsertLockFree  (0x5BBFC0 - 0x5BC1B3)  -- the lock-free audio-queue insert (thiscall;
//  this = the 0x20-byte queue control block, a1 = the data pointer on the stack).
//  Acquires the lock at this + 0x14, allocates a 16-byte item via LHAlloc, zeroes its
//  +0x8 / +0xC fields, stamps the data into its +0, increments the +0x10 count, then
//  walks the tail: for the current tail (this+8 / this+12) the tail item's +8
//  next-pointer is read -- when it carries a next pointer (tail-advance), the tail
//  pair is CAS'd to {next, tail-count + 1} and the loop restarts; when it is null,
//  the tail item's +8 field is CAS'd to {new item, next-count + 1} and, on success,
//  the tail pair is CAS'd to {new item, tail-count + 1} and the lock is released,
//  returning 1.  A lost CAS (either step) retries from the loop head.  On OOM the
//  lock is released and 0 is returned.
//  [NOT byte-identical] -- the 64-bit CAS / the interlocked count increment / the
//  relative E8 calls to SpinlockAcquire / SpinlockRelease + LHAlloc; the retry
//  loop and the cookie frame are C++-visible.
//  Non-static: the request manager's vt[3] publish path (sub_18A4570,
//  engine/gamemain_vfs.cpp) drives it over the manager's +0x40 queue block.
int AudioQueueInsertLockFree(void *obj, DWORD a2)
{
    DWORD *ctrl = (DWORD *)obj;
    DWORD *lock = (DWORD *)((char *)obj + 0x14);
    SpinlockAcquire(lock);
    DWORD newItem = (DWORD)LHAlloc(16);
    if (newItem == 0)
    {
        SpinlockRelease(lock);
        return 0;
    }
    *(DWORD *)((char *)newItem + 8) = 0;            // +0x8 = 0
    *(DWORD *)((char *)newItem + 12) = 0;           // +0xC = 0
    *(DWORD *)((char *)newItem + 8) = 0;            // (the second zeroing of the same fields)
    *(DWORD *)((char *)newItem + 12) = 0;
    *(DWORD *)newItem = a2;                         // +0 = the data
    InterlockedIncrement((volatile LONG *)((char *)ctrl + 0x10));   // the +0x10 count

    for (;;)
    {
        DWORD tail = ctrl[2];
        DWORD tailCount = ctrl[3];
        DWORD next = *(DWORD *)((char *)tail + 8);       // the tail item's +8 next pointer
        DWORD nextCount = *(DWORD *)((char *)tail + 12);  // the tail item's +0xC next count
        if (next != 0)
        {
            // tail-advance: move the tail pair forward to the next pointer
            _InterlockedCompareExchange64((__int64 *)&ctrl[2],
                ((__int64)(tailCount + 1) << 32) | (DWORD)next,
                ((__int64)tailCount << 32) | (DWORD)tail);
            continue;
        }
        // insert: point the tail item's +8 at the new item
        __int64 comparand = ((__int64)nextCount << 32) | (DWORD)next;
        __int64 desired = ((__int64)(nextCount + 1) << 32) | (DWORD)newItem;
        if (_InterlockedCompareExchange64((__int64 *)((char *)tail + 8), desired, comparand) == comparand)
        {
            // commit: move the tail pair to the new item
            __int64 comparand2 = ((__int64)tailCount << 32) | (DWORD)tail;
            __int64 desired2 = ((__int64)(tailCount + 1) << 32) | (DWORD)newItem;
            _InterlockedCompareExchange64((__int64 *)&ctrl[2], desired2, comparand2);
            SpinlockRelease(lock);
            return 1;
        }
        // the CAS was lost -- retry from the loop head
    }
}


//  AudioQueueNoDispatchInsert  (0x150D2E0 - 0x150D310)  -- the no-dispatch insert path (thiscall;
//  this = unk_1DDCF40 + 0x20, one stack arg = the +0x40 slot pointer, retn 4).
//  Re-checks the three required slots at a1+0 / a1+0x10 / a1+0x18; on null returns 0.
//  Otherwise zeroes the +0x1C / +0x20 / +0x2C slots and runs the lock-free queue
//  insert (AudioQueueInsertLockFree) against the global control block at unk_1DDCF40 + 0x20,
//  returning 1.
//  [NOT byte-identical] placement-dependent (the E8 call to AudioQueueInsertLockFree + the
//  high-VA global unk_1DDCF40); declared as a plain free function.
static int AudioQueueNoDispatchInsert(void *a1)
{
    if (*(DWORD *)a1 == 0 || *(DWORD *)((char *)a1 + 16) == 0 || *(DWORD *)((char *)a1 + 24) == 0)
        return 0;
    *(DWORD *)((char *)a1 + 28) = 0;   // +0x1C
    *(DWORD *)((char *)a1 + 32) = 0;   // +0x20
    *(BYTE *)((char *)a1 + 44) = 0;    // +0x2C
    AudioQueueInsertLockFree((char *)g_unk_1DDCF40 + 0x20, (DWORD)a1);
    return 1;
}


//  AudioQueueInsertStep  (0x150D320 - 0x150D37A)  -- the audio queue dispatcher (cdecl; one
//  stack arg = the +0x40 slot pointer).  When the vtable slot at a1+0x04 carries a
//  live vtable, dispatches its vtable[3] (thiscall); if the result is 1 or 2, runs
//  the no-dispatch insert path (AudioQueueNoDispatchInsert).  Otherwise re-checks the three
//  required slots (a1+0 / a1+0x10 / a1+0x18) against zero; on null returns 0, else
//  zeroes the +0x1C / +0x20 / +0x2C slots and runs the lock-free queue insert
//  (AudioQueueInsertLockFree) against the global control block at unk_1DDCED8, returning 1.
//  [NOT byte-identical] placement-dependent (the E8 calls to AudioQueueNoDispatchInsert /
//  AudioQueueInsertLockFree + the high-VA globals unk_1DDCF40 / unk_1DDCED8); declared as a
//  plain free function.
static int AudioQueueInsertStep(void *a1)
{
    DWORD v1 = *(DWORD *)((char *)a1 + 4);
    if (v1 != 0)
    {
        typedef int (__thiscall *VTab3Fn)(DWORD obj);
        DWORD v2 = (DWORD)((VTab3Fn)((DWORD *)(*(DWORD *)v1))[3])(v1);
        if (v2 != 0 && (unsigned int)(v2 - 1) <= 1u)
            return AudioQueueNoDispatchInsert(a1);
    }
    if (*(DWORD *)a1 == 0 || *(DWORD *)((char *)a1 + 16) == 0 || *(DWORD *)((char *)a1 + 24) == 0)
        return 0;
    *(DWORD *)((char *)a1 + 28) = 0;   // +0x1C
    *(DWORD *)((char *)a1 + 32) = 0;   // +0x20
    *(BYTE *)((char *)a1 + 44) = 0;    // +0x2C
    AudioQueueInsertLockFree(g_unk_1DDCED8, (DWORD)a1);
    return 1;
}


//  AudioNodeAssignMove  (0x147A800 - 0x147A83A)  -- the +0xAC / +0x10 assign-or-move helper
//  (thiscall; this in ECX, one stack arg, retn 4).  When the argument is not the
//  slot itself: dispatch the argument's (at +4) object's vtable[0], then the
//  slot's (at +4) object's vtable[1], then copy the argument's two words (+0 / +4)
//  into the slot and return the slot.  When argument == the slot this is a no-op
//  and the slot is returned unchanged.
//  [NOT byte-identical] placement-dependent (the indirect vtable dispatches +
//  the stack arg the original pushes); declared as a plain free function.
static void *AudioNodeAssignMove(void *obj, DWORD arg)
{
    if (arg != (DWORD)obj)
    {
        DWORD arg4 = *(DWORD *)((char *)arg + 4);
        if (arg4 != 0)
        {
            typedef void (__thiscall *VTab0Fn)(DWORD obj);
            ((VTab0Fn)((DWORD *)(*(DWORD *)arg4))[0])(arg4);
        }
        DWORD this4 = *(DWORD *)((char *)obj + 4);
        if (this4 != 0)
        {
            typedef void (__thiscall *VTab1Fn)(DWORD obj);
            ((VTab1Fn)((DWORD *)(*(DWORD *)this4))[1])(this4);
        }
        *(DWORD *)((char *)obj + 4) = arg4;
        *(DWORD *)obj = *(DWORD *)arg;
    }
    return obj;
}


//  AudioDelegateNodeIncrementalDrain  (0x1478500 - 0x14785FA)  -- the +0x34-slot incremental-drain step.
//  The vtable[14] dispatch on the +0x10 holder (the 24-byte stack scratch written
//  by the dispatch), then the incremental-drain accounting: when the +0x38 - +0x34
//  delta is a non-zero multiple of 4, the drain step runs -- reads the VFS descriptor
//  (GetVfsDesc()[4]), computes the row/column divisor from the object at +0x20,
//  selects the item at (+0x34 + 4 * quotient) of the +0x34 slot, clamps the
//  difference against the block at +0x20 + 0x18, moves the object at +0x20 + 0x0C
//  via AudioNodeAssignMove (the slot at +0x44), snapshots the +0x20 + 0x14 count / the
//  +0x80 item / the +0x88 difference into the +0x4C / +0x50 / +0x54 / +0x58 slots,
//  and runs the lock-free queue insert (AudioQueueInsertStep) at +0x40 -- stamping the byte
//  at +0xCE.  On the early-out paths the function returns the virtual-call result
//  (or the VFS descriptor pointer, per the branch).
//  [NOT byte-identical] placement-dependent (the E8 calls to GetVfsDesc /
//  AudioNodeAssignMove / AudioQueueInsertStep + the indirect vtable dispatch + the high-VA global
//  g_dword_1D6A720); declared as a plain free function.
static DWORD AudioDelegateNodeIncrementalDrain(void *obj)
{
    BYTE *o = (BYTE *)obj;
    DWORD holder = *(DWORD *)(o + 16);   // +0x10

    typedef int (__thiscall *VTab14Fn)(DWORD holder, DWORD *scratch);
    DWORD scratch[8];                     // 32 bytes -- the 24-byte scratch written by the vtable[14] dispatch (the tail words are uninitialized)
    DWORD result = (DWORD)((VTab14Fn)((DWORD *)(*(DWORD *)holder))[14])(holder, scratch);

    DWORD diff = *(DWORD *)(o + 56) - *(DWORD *)(o + 52);   // +0x38 - +0x34
    DWORD v3 = 0;
    if ((diff & 0xFFFFFFFCu) != 0)
    {
        result = (DWORD)GetVfsDesc();     // 0x1478527 -- result = the VFS descriptor
        v3 = GetVfsDesc()[4] * (diff >> 2);
    }
    DWORD cond = v3 + scratch[7] - scratch[6];   // v14 - v13 + v3 (32-bit wraparound)
    if (cond != 0)
    {
        result = diff;
        if ((result & 0xFFFFFFFCu) != 0)
        {
            DWORD v4 = *(DWORD *)(o + 32);
            if (v4 != 0)
            {
                DWORD v5 = GetVfsDesc()[4];
                DWORD v6 = *(DWORD *)(o + 132) / v5;                 // +0x84 / v5
                DWORD v11 = *(DWORD *)(o + 132) % v5;                // +0x84 % v5
                if (v6 >= (DWORD)(diff >> 2))
                    F3InvalidParam();                                // original: __invalid_parameter_noinfo (no return)
                DWORD v7 = *(DWORD *)((char *)*(DWORD *)(o + 52) + 4 * v6) + v11 * *(DWORD *)(o + 140);   // (+0x34 + 4 * v6) + v11 * (+0x8C)
                DWORD v8 = *(DWORD *)(o + 140) - *(DWORD *)(o + 136);
                if (v8 > *(DWORD *)(v4 + 24))
                    v8 = *(DWORD *)(v4 + 24);
                AudioNodeAssignMove(o + 0x44, v4 + 12);
                DWORD v9 = *(DWORD *)(v4 + 20);
                DWORD v10 = *(DWORD *)(o + 136);
                *(DWORD *)(o + 100) = 0;
                *(DWORD *)(o + 104) = 0;
                *(DWORD *)(o + 76) = v9;
                *(DWORD *)(o + 80) = v7;
                *(DWORD *)(o + 84) = v10;
                *(DWORD *)(o + 88) = v8;
                result = (DWORD)AudioQueueInsertStep(o + 64);
                *(BYTE *)(o + 206) = (BYTE)result;
            }
        }
    }
    return result;
}


//  AudioDelegateNodeProcess  (0x1479800 - 0x1479A57)  -- the audio delegate
//  node-list per-node audio processing (thiscall, obj in ECX = the consumed
//  node, a2 on the stack = the +0x140 slot value).  The per-node audio step:
//  (1) the +0xDC gate: when the byte at +0xDC is clear, the vtable[9] dispatch
//      (slot 9 = byte +0x24) + the vtable[14] dispatch (slot 14 = byte +0x38;
//      the +0xD0 / +0xD4 accumulate / reset at +0xD8 / +0xDC);
//  (2) the always-called audio step (AudioDelegateNodeAudioStep: the node's
//      +0xC0 / +0xC4 counter updates driven by the vtable[13] dispatch);
//  (3) the +0xCE / +0xCF byte dispatches (+0x6C arm / AudioDelegateNodeTeardown teardown);
//  (4) the tail block (the vtable[7] dispatch at slot 7 = byte +0x1C; the
//      node-node vtable[2] call at the +0x0C node; the audio-queue insertion
//      via AudioQueueInsert; the +0xC8 status / decrement chain over the audio-
//      engine +0x148 status table; the audio-chain selector via
//      AudioEngineChainSelect; the +0x128 fader-counter subtraction; the
//      status = 1 write; the tick-counter advance + ChainTickAdvance; the +0xEC
//      delegate invoke (GetProcessDelegate + AudioDelegateInvoke); the +0xEC reset);
//  (5) the final +0x20 / +0x00-[0x34] dispatch chain (AudioDelegateNodeFullDrain / AudioDelegateNodeIncrementalDrain).
//  The deep callee AudioTreeKeyRangeErase (sub_147DF10) is now implemented;
//  AudioDelegateNodeIncrementalDrain (sub_1478500 -- the +0x34-slot incremental-drain
//  step) is now implemented; AudioDelegateNodeTeardown / AudioDelegateNodeAudioStep /
//  AudioEngineChainSelect / GetProcessDelegate / AudioQueueInsert /
//  AudioDelegateInvoke are implemented.
//  [NOT byte-identical] placement-dependent (the E8 calls + the indirect
//  vtable dispatches + the high-VA audio-engine global dword_1DDCCD0).
static DWORD AudioDelegateNodeProcess(void *obj, DWORD a2)
{
    DWORD node = (DWORD)obj;
    DWORD result;

    // ---- (1) the +0xDC gate + the vtable[9] / vtable[14] dispatch chain
    if (*(BYTE *)(node + 0xDC) == 0)
    {
        if (*(BYTE *)(node + 0xCD) != 0 || *(DWORD *)(node + 0xC8) == 3u)
        {
            DWORD holder = *(DWORD *)(node + 0x10);
            typedef unsigned char (__thiscall *VTabCall9)(DWORD holder);
            if ((unsigned char)((VTabCall9)((DWORD *)(*(DWORD *)holder))[9])(holder) == 0)
            {
                int v14 = 0, v15 = 0;
                typedef void (__thiscall *VTabCall14)(DWORD holder, int *slot);
                ((VTabCall14)((DWORD *)(*(DWORD *)holder))[14])(holder, &v14);
                if (*(DWORD *)(node + 0xD0) == (DWORD)v14 && *(DWORD *)(node + 0xD4) == (DWORD)v15)
                {
                    *(DWORD *)(node + 0xD8) += (DWORD)a2;
                    if (*(DWORD *)(node + 0xD8) > (*(WORD *)(node + 0x94) != 353u ? 7000u : 12000u))
                        *(BYTE *)(node + 0xDC) = 1;
                }
                else
                {
                    *(DWORD *)(node + 0xD0) = (DWORD)v14;
                    *(DWORD *)(node + 0xD4) = (DWORD)v15;
                    *(DWORD *)(node + 0xD8) = 0;
                    *(BYTE *)(node + 0xDC) = 0;
                }
            }
        }
    }

    // ---- (2) the always-called audio step
    result = (DWORD)AudioDelegateNodeAudioStep((void *)node, a2);

    // ---- (3) the +0xCE / +0xCF byte dispatches
    if (*(BYTE *)(node + 0xCE) != 0)
    {
        if (*(BYTE *)(node + 0xDC) != 0)
            *(BYTE *)(node + 0x6C) = 1;
        return result;
    }
    if (*(BYTE *)(node + 0xCF) != 0)
        return AudioDelegateNodeTeardown((void *)node);

    // ---- (4) the tail block
    DWORD node_holder = *(DWORD *)(node + 0x10);
    typedef unsigned char (__thiscall *VTabCall7)(DWORD holder);
    result = (DWORD)(unsigned char)((VTabCall7)((DWORD *)(*(DWORD *)node_holder))[7])(node_holder);
    if (*(DWORD *)(node + 0xC8) == 3u && (result & 0xFFu) != 0u)
    {
        // the node-node call (the vtable[2] on the +0x0C node)
        DWORD v6 = *(DWORD *)(node + 0x20);
        if (v6 != 0)
        {
            DWORD v7 = *(DWORD *)(v6 + 0x0C);
            if (v7 != 0)
            {
                DWORD vt7 = *(DWORD *)v7;
                typedef void (__thiscall *VTabCall2)(DWORD v7);
                ((VTabCall2)((DWORD *)vt7)[2])(v7);
            }
        }
        // the audio-queue insertion (the +0x96 word + the &(node + 0x28) arg)
        result = AudioQueueInsert(g_dword_1DDCCD0, (DWORD)(unsigned int)(*(WORD *)(node + 0x96)), node + 0x28);
        DWORD v8 = *(DWORD *)(node + 0xC8);
        if (v8 != 1u)
        {
            DWORD v9 = g_dword_1DDCCD0;
            if (v8 == 2u)
            {
                DWORD v10 = *(DWORD *)(node + 0xBC);
                DWORD v11 = 0;
                if ((int)v10 > 1)
                    v11 = (v10 - 2u > 0x3E5u) ? 2u : 1u;
                DWORD *slot = (DWORD *)(v9 + 4u * v11 + 328u);
                if (*slot != 0)
                    *slot = *slot - 1u;
            }
            result = AudioEngineChainSelect(v9, (int)v8);
            if (result != 0)
            {
                DWORD slot2 = node;
                result = AudioTreeKeyRangeErase((void *)result, &slot2);
            }
            if (v8 == 3u)
            {
                DWORD target = v9 + 0x128u;
                if (target != 0)
                {
                    *(DWORD *)target -= (DWORD)(unsigned int)(*(WORD *)(node + 0x96));
                }
                result = target;
            }
            *(DWORD *)(node + 0xC8) = 1u;
            DWORD tick_addr = v9 + (DWORD)((unsigned int)(*(WORD *)(v9 + 0x144)) + 1u) * 32u;
            if (tick_addr != 0)
            {
                DWORD limit = node;
                DWORD outSlot[3];
                (void)ChainTickAdvance(tick_addr, (DWORD)outSlot, (DWORD)&limit);
            }
            if (*(BYTE *)(node + 0xEC) != 0)
            {
                DWORD dlg = (DWORD)GetProcessDelegate();
                DWORD vE0 = *(DWORD *)(node + 0xE0);
                DWORD vE4 = *(DWORD *)(node + 0xE4);
                AudioDelegateInvoke(*(DWORD *)(dlg + 0x0C), vE0, vE4);
            }
            *(BYTE *)(node + 0xEC) = 0;
        }
    }

    // ---- (5) the +0x20 check + the [node + 0x00] +0x34 dispatch
    if (*(DWORD *)(node + 0x20) != 0)
    {
        DWORD v = *(DWORD *)node;
        DWORD fn = *(DWORD *)(v + 0x34);
        typedef unsigned char (__thiscall *NodeFn)(DWORD node);
        if ((unsigned char)((NodeFn)fn)(node) != 0)
            return AudioDelegateNodeFullDrain((void *)node);
        return AudioDelegateNodeIncrementalDrain((void *)node);
    }
    return result;
}



// AudioNodeConsumedWalk  (0x147AF40)  -- the audio delegate node-list
//  consume walk (thiscall, this in ECX = the &v3_current slot).  Reads the
//  saved sentinel at the slot + 4 (the saved v2), chain-checks it (the +0x11
//  byte checks at +0, +4, +8), and writes the updated sentinel back into the
//  slot + 4 (the original returns void and writes *(this + 4) in place).  Two
//  paths, selected by the +0x11 byte check at +8:
//    branch A (byte at [v7 + 8] != 0) -- the chain walk: i = *(v7 + 4);
//      while byte at [i + 17] == 0: if v7 != *(i + 8) break; v7 = i; i = *(i + 4);
//      v7 = i (the last i).
//    branch B (byte at [v7 + 8] == 0) -- the pointer walk: j = *(v7 + 8);
//      while byte at [j + 17] == 0: v3 = j; j = *j;
//      v7 = v3 (the last j).
//  Called by AudioDelegateNodeListPass (0x1479A90).
//  [NOT byte-identical] placement-dependent (the relative E8 call to
//  __invalid_parameter_noinfo).
static DWORD AudioNodeConsumedWalk(DWORD v3_current, DWORD v7)
{
    if (v3_current == 0)
        F3InvalidParam();                     // original: __invalid_parameter_noinfo (no return)
    if (*(BYTE *)(v7 + 17) != 0)
    {
        F3InvalidParam();                     // original: __invalid_parameter_noinfo (no return)
        return v7;
    }
    DWORD v3 = *(DWORD *)(v7 + 8);
    if (*(BYTE *)(v3 + 17) != 0)
    {
        // branch A -- the chain walk
        DWORD i = *(DWORD *)(v7 + 4);
        while (*(BYTE *)(i + 17) == 0)
        {
            if (v7 != *(DWORD *)(i + 8))
                break;
            v7 = i;
            i = *(DWORD *)(i + 4);
        }
        v7 = i;
    }
    else
    {
        // branch B -- the pointer walk
        DWORD v3_pseudo = v3;
        for (DWORD j = *(DWORD *)v3_pseudo; *(BYTE *)(j + 17) == 0; j = *(DWORD *)j)
            v3_pseudo = j;
        v7 = v3_pseudo;
    }
    return v7;
}


// AudioDelegateNodeListPass  (0x1479A90)  -- the audio delegate node-list pass
//  (thiscall, obj in ECX = the audio engine, a2 on the stack = the element
//  holder).  Walks the node-list chain in a fixed-point loop: the saved
//  sentinel (v2 = *(a2[6])) is updated by AudioNodeConsumedWalk each iteration
//  and the loop breaks when the updated sentinel equals a2[6] (the sentinel
//  pointer).  Per iteration: the invalid check (v3 == 0 or != a2[0]), the
//  fixed-point break check, the chain dereference (v3 = *v3), the fixed-point
//  invalid check (v2 == *(v3 + 0x18)), the capture of *(v2 + 0x0C), the node
//  consume walk (AudioNodeConsumedWalk), and the per-node audio processing
//  (AudioDelegateNodeProcess).  v2 (the sentinel) is the only loop-carried state;
//  v3 (the iterator pointer) is unchanged across iterations.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  __invalid_parameter_noinfo / AudioNodeConsumedWalk / AudioDelegateNodeProcess + the high
//  -VA obj +0x140 slot read).
static void AudioDelegateNodeListPass(void *obj, void *a2)
{
    BYTE *obj_p = (BYTE *)obj;
    DWORD v4 = *(DWORD *)((DWORD)a2 + 0x18);      // a2[6]: the sentinel pointer
    DWORD v2 = *(DWORD *)v4;                      // v2 = *(a2[6]): the saved sentinel
    DWORD v3_current = *(DWORD *)a2;              // v3 = a2[0]: the iterator pointer
    DWORD v7 = v2;

    for (;;)
    {
        // the head of the loop: the invalid check (v3 == 0 or != a2[0])
        if (v3_current == 0 || v3_current != *(DWORD *)a2)
            F3InvalidParam();                    // original: __invalid_parameter_noinfo (no return)

        // the fixed-point break check
        if (v2 == v4)
            break;

        // the chain dereference (v3 = *v3)
        DWORD esi = v3_current;
        if (esi != 0)
            esi = *(DWORD *)esi;
        else
            F3InvalidParam();                    // original: __invalid_parameter_noinfo (no return)

        // the fixed-point invalid check
        if (v2 == *(DWORD *)(esi + 0x18))
            F3InvalidParam();                    // original: __invalid_parameter_noinfo (no return)

        // capture esi = *(v2 + 0x0C), then the node consume walk (updates v7)
        DWORD new_v3 = *(DWORD *)(v2 + 0x0C);
        v7 = AudioNodeConsumedWalk(v3_current, v7);

        // the per-node audio processing (AudioDelegateNodeProcess) -- edx re-read each iteration
        DWORD edx = *(DWORD *)(obj_p + 0x140);    // edx = *(this + 0x140)
        AudioDelegateNodeProcess((void *)new_v3, (DWORD)edx);

        // the loop-back: v2 = v7; v3_current unchanged
        v2 = v7;
    }
}


// AudioDelegateQueueDrain  (0x1478BA0 - 0x1478D16)  -- the audio delegate queue-drain
//  pass (thiscall, obj in ECX = the audio-engine object) [IMPLEMENTED].  Two fixed-point
//  passes over the element pointer chain, each seeded from a different slot of the
//  object:
//    pass 1 -- the obj+0 chain (this = obj): the saved iterator is *(obj + 0x00) and the
//      saved sentinel value is **(obj + 0x18).  Loop head: the sentinel pointer is
//      *(obj + 0x18) (re-read each iteration), the iterator invariant is
//      iterator == *(obj + 0x00) (re-read each iteration), the loop breaks when the saved
//      sentinel value equals the sentinel pointer.  Per iteration: the non-null/equality
//      checks, the dereference (iterator = *iterator), the fixed-point invalid check
//      (sentinel == *(dereferenced iterator + 0x18)), the capture of *(sentinel + 0x0C),
//      the node consume walk (AudioNodeConsumedWalk -- rewrites the saved sentinel in
//      place) and the per-node audio processing (vtable[14] dispatch thiscall(node, 1, 0))
//      when the node's +0xCC byte is non-zero and the node's +0xC8 status word is 2
//      (gate: +0xC0 >= 0xBB8) or 1 (gate: +0xC4 < 0x64) or anything else (no gate -- the
//      dispatch runs unconditionally) and the gate condition holds.
//    pass 2 -- the obj + 32*(word[obj+0x144] + 1) chain (the second node-list slot):
//      the saved sentinel is seeded from **(obj + 32*(word+1) + 0x18) and the saved
//      iterator from *(obj + 32*(word+1)).  Loop head: the tick counter is re-read each
//      iteration (word[obj+0x144]), the sentinel pointer is
//      *(obj + 32*(word+1) + 0x18), the iterator invariant is
//      iterator == *(obj + 32*(word+1)), the loop breaks when the saved sentinel value
//      equals the sentinel pointer.  Per iteration: the same checks and the capture of
//      *(sentinel + 0x0C), the node consume walk, and the per-node audio processing
//      (vtable[14] dispatch thiscall(node, 0, 1000)) when the node's +0xCC byte is zero
//      -- the dispatch runs directly -- or the +0xC8 status word is 2 (gate: +0xC0 >=
//      0xBB8) or 1 (gate: +0xC4 < 0x64) and the gate condition fails (the dispatch runs);
//      a status neither 2 nor 1 skips the dispatch entirely.
//  The +0x144 tick counter is READ but never written here (the tick increments it after
//  this pass returns).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  __invalid_parameter_noinfo / AudioNodeConsumedWalk and the indirect vtable dispatch
//  through the node's vtable[14]).
static void AudioDelegateQueueDrain(void *obj)
{
    DWORD iterator;         // the saved iterator pointer (constant across iterations)
    DWORD sentinel;         // the saved sentinel value (updated in place by the callee)

    // ---------------- pass 1 -- the obj+0 chain ----------------
    iterator = *(DWORD *)obj;                                   // *(obj + 0x00)
    sentinel = *(DWORD *)*(DWORD *)((BYTE *)obj + 0x18);        // **(obj + 0x18)
    for (;;)
    {
        DWORD sentinel_ptr = *(DWORD *)((BYTE *)obj + 0x18);    // the sentinel POINTER
        DWORD obj_iterator = *(DWORD *)obj;                      // the obj+0 field
        if (iterator == 0 || iterator != obj_iterator)
            F3InvalidParam();                                   // original: __invalid_parameter_noinfo (no return)
        if (sentinel == sentinel_ptr)
            break;                                              // the fixed-point break

        DWORD deref = iterator;                                 // the dereference
        if (deref != 0)
            deref = *(DWORD *)deref;
        else
            F3InvalidParam();                                   // original: __invalid_parameter_noinfo (no return)
        if (sentinel == *(DWORD *)(deref + 0x18))
            F3InvalidParam();                                   // original: __invalid_parameter_noinfo (no return)

        DWORD node = *(DWORD *)(sentinel + 0x0C);               // the per-node audio processing node
        sentinel = AudioNodeConsumedWalk(iterator, sentinel);    // rewrites the saved sentinel in place

        if (*(BYTE *)(node + 0xCC) != 0)
        {
            DWORD status = *(DWORD *)(node + 0xC8);
            DWORD gate = 1u;
            if (status == 2)
                gate = (*(DWORD *)(node + 0xC0) >= 0xBB8u) ? 1u : 0u;
            else if (status == 1)
                gate = (*(DWORD *)(node + 0xC4) < 0x64u) ? 1u : 0u;
            // (status neither 2 nor 1): no gate -- the dispatch runs unconditionally
            if (gate)
            {
                void **vt = (void **)*(void **)node;
                ((void (__thiscall *)(void *, int, int))vt[14])((void *)node, 1, 0);
            }
        }
        // loop-back: iterator stays constant (the callee never rewrites the iterator slot)
    }

    // ---------------- pass 2 -- the obj + 32*(word[obj+0x144] + 1) chain ----------------
    DWORD offset0 = (DWORD)((unsigned int)(*(WORD *)((BYTE *)obj + 0x144)) + 1u) * 32u;
    sentinel = *(DWORD *)*(DWORD *)((BYTE *)obj + offset0 + 0x18);   // **(obj + offset + 0x18)
    iterator = *(DWORD *)((BYTE *)obj + offset0);                    // *(obj + offset)
    for (;;)
    {
        DWORD tick = (unsigned int)(*(WORD *)((BYTE *)obj + 0x144));
        DWORD offset = (tick + 1u) * 32u;
        DWORD sentinel_ptr = *(DWORD *)((BYTE *)obj + offset + 0x18);
        DWORD obj_iterator = *(DWORD *)((BYTE *)obj + offset);
        if (iterator == 0 || iterator != obj_iterator)
            F3InvalidParam();                                   // original: __invalid_parameter_noinfo (no return)
        if (sentinel == sentinel_ptr)
            break;                                              // the fixed-point break

        DWORD deref = iterator;                                 // the dereference
        if (deref != 0)
            deref = *(DWORD *)deref;
        else
            F3InvalidParam();                                   // original: __invalid_parameter_noinfo (no return)
        if (sentinel == *(DWORD *)(deref + 0x18))
            F3InvalidParam();                                   // original: __invalid_parameter_noinfo (no return)

        DWORD node = *(DWORD *)(sentinel + 0x0C);               // the per-node audio processing node
        sentinel = AudioNodeConsumedWalk(iterator, sentinel);    // rewrites the saved sentinel in place

        if (*(BYTE *)(node + 0xCC) == 0)
        {
            // byte == 0: the dispatch runs directly
            void **vt = (void **)*(void **)node;
            ((void (__thiscall *)(void *, int, int))vt[14])((void *)node, 0, 1000);
            continue;
        }

        DWORD status = *(DWORD *)(node + 0xC8);
        if (status == 2)
        {
            if (*(DWORD *)(node + 0xC0) >= 0xBB8u)
                continue;   // gate true: skip the dispatch, loop back
        }
        else if (status == 1)
        {
            if (*(DWORD *)(node + 0xC4) < 0x64u)
                continue;   // gate true: skip the dispatch, loop back
        }
        else
        {
            continue;       // status neither 2 nor 1: skip the dispatch, loop back
        }

        // gate false: the dispatch runs
        void **vt = (void **)*(void **)node;
        ((void (__thiscall *)(void *, int, int))vt[14])((void *)node, 0, 1000);
    }
}


// SetProcessedCommitNumber  (0x148E290 - 0x148E2C0)  -- the CSetProcessedCommitNumber
//  command-object wrapper (cdecl, 1 arg).  When the SetProcessedCommitNumber gate flag
//  (g_byte_1DDCCE0) is set, stages a slot from the command-wrapper allocation cache
//  (g_unk_1DDCCE8, 0x1DDCCE8, VfsAllocCacheAlloc wait = 1), stores the command's
//  vtable (kCSetProcessedCommitNumberVftable, 0x01B71390) in the slot, and stores the
//  commit number (the +4 payload); the staged object is finalized (VfsAllocCacheFinalize).
//  Gated off in this build (g_byte_1DDCCE0 is zero BSS) and, when the cache is not
//  initialised, the staged pointer is 0 -- the original would store the payload to
//  address 4, which this implementation does not reproduce (the original's unconditional
//  `v1[1] = a1` is dead on the 0-staged path and would fault; same null-guard convention
//  as AudioProcessDelegateTick).  [NOT byte-identical] placement-dependent (relative
//  E8 calls to the pool / slot callees) and refs the high-VA globals g_byte_1DDCCE0 /
//  g_unk_1DDCCE8.
static void SetProcessedCommitNumber(DWORD a1)
{
    if (g_byte_1DDCCE0 == 0)
        return;
    DWORD *v1 = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDCCE8, 1);
    if (v1 != 0) {
        v1[0] = kCSetProcessedCommitNumberVftable;
        v1[1] = a1;
    }
    VfsAllocCacheFinalize(g_unk_1DDCCE8);
}


// CommitCommand  (0x148E500 - 0x148E534)  -- the CCommitCommand command-object wrapper
//  (cdecl, 0 args).  Stages a slot from the command-wrapper allocation cache
//  (g_unk_1DDCCE8, 0x1DDCCE8), stores the command's vtable (kCCommitCommandVftable,
//  0x01B71450) in the slot when one is staged, finalizes the stage (VfsAllocCacheFinalize)
//  and returns the new commit counter: the InterlockedExchangeAdd(1) of the commit
//  counter (g_dword_1DDCD34, 0x1DDCD34) -- the original's `lock xadd` + `inc eax`.
//  [NOT byte-identical] placement-dependent (relative E8 calls to the pool / slot
//  callees) and refs the high-VA globals g_unk_1DDCCE8 / g_dword_1DDCD34.
static int CommitCommand(void)
{
    DWORD *v1 = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDCCE8, 1);
    if (v1 != 0)
        v1[0] = kCCommitCommandVftable;
    VfsAllocCacheFinalize(g_unk_1DDCCE8);
    return (int)(InterlockedExchangeAdd((volatile LONG *)&g_dword_1DDCD34, 1) + 1);
}


// AudioTickExitStep  (0x146D9D0 - 0x146D9DC)  -- the audio tick exit step: the RWLock
//  getter (g_dword_1DDCD74) + the SetProcessedCommitNumber / CommitCommand command
//  pair + SyncLockedStateChains.  Loads the concurrency reader-writer-lock object (via the
//  sub_1495860 getter 0x1495860), stages the commit number at [lock+0x1c] through
//  SetProcessedCommitNumber (0x148E290, cdecl), increments the counter, stages the
//  commit command (CommitCommand 0x148E500, cdecl -- result discarded) and tail-calls
//  SyncLockedStateChains(this=lock).
//  [NOT byte-identical] placement-dependent (relative E8 calls + an E9 tail-jmp to
//  SyncLockedStateChains) and refs the high-VA globals.
static int AudioTickExitStep(void)
{
    DWORD lock = g_dword_1DDCD74;   // sub_1495860 (0x1495860): the RWLock getter
    DWORD counter = *(DWORD *)(lock + 0x1c);
    SetProcessedCommitNumber(counter);           // 0x148E290 (cdecl)
    *(DWORD *)(lock + 0x1c) = counter + 1;       // ++[lock+0x1c]
    CommitCommand();                             // 0x148E500 (cdecl) -- result discarded
    SyncLockedStateChains((void *)lock);            // 0x1496FA0 (thiscall) -- tail-call
    return 0;
}


// AudioProcessDelegateTick  (0x147A740 - 0x147A74B)  -- the registered audio
//  process tick.  The stub loads ECX = the audio-engine object (dword_1DDCCD0)
//  and tail-jumps into the real body at 0x147A210: enter (AudioTickEnterStep), the
//  delegate step (AudioDelegateTickStep), the pending-queue item loop (AudioQueuePoll ->
//  AudioQueueItemProcess), the fairness pass (AudioTickFairnessPass), the three node-list passes
//  (AudioDelegateNodeListPass: this=v0 / v0 + 32*(word[v0+0x144] + 1) / v0 + 0xE0), the
//  queue-drain pass (AudioDelegateQueueDrain), the +0x144 tick counter ((word + 1) % 6),
//  then tail-calls the exit (AudioTickExitStep) and returns its result.
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the high-
//  VA audio-engine global dword_1DDCCD0); the deep callee chain is stubbed.
static int AudioProcessDelegateTick(void)
{
    DWORD v0 = g_dword_1DDCCD0;   // 0x1DDCCD0: the audio-engine object (340 bytes)
    if (v0 == 0)
        return 0;                // [guard] the original dereferences v0 unconditionally
    AudioTickEnterStep();         // 0x146D930 -- unused result
    AudioDelegateTickStep((void *)v0);   // 0x1478F20 (thiscall)
    for (int i = AudioQueuePoll(); i != 0; i = AudioQueuePoll())
        AudioQueueItemProcess((void *)*(DWORD *)i, i);   // 0x1478820 (thiscall + stack arg)
    AudioTickFairnessPass((void *)v0);   // 0x1478B30 (thiscall, result unused)
    AudioDelegateNodeListPass((void *)v0, (void *)v0);     // 0x1479A90 (this=v0, a2=v0)
    AudioDelegateNodeListPass((void *)v0, (void *)(v0 + 32 * ((unsigned int)(*(WORD *)(v0 + 0x144) + 1))));
    AudioDelegateNodeListPass((void *)v0, (void *)(v0 + 0xE0));   // 0x1479A90 (this=v0, a2=v0+0xE0)
    AudioDelegateQueueDrain((void *)v0);   // 0x1478BA0 (thiscall)
    *(WORD *)(v0 + 0x144) = (WORD)((unsigned int)(*(WORD *)(v0 + 0x144) + 1) % 6);
    return AudioTickExitStep();      // 0x146D9D0 -- tail-call, result returned
}


// AudioFrameworkInit  (0x150D180 - 0x150D1D8)  -- one-time audio framework
//  bring-up: register the two worker-callback pairs with VfsWorkerCallbackRegister
//  -- slot 1: &unk_1DDCF30 with the pair value dword_1DDCF2C = 1, slot 2:
//  &unk_1DDCFB8 with the pair value dword_1DDCFB4 = 2 -- each pair guarded by its
//  own done-flag (byte_1DDCF28 / byte_1DDCFB0).  The pair value is stored BEFORE
//  the call and the done-flag AFTER it.  Returns 1 when both pairs are freshly
//  registered, 0 when the first flag is already set (or the second one is).
//  [NOT byte-identical] two relative E8 calls to VfsWorkerCallbackRegister and
//  the high-VA globals g_byte_1DDCF28 / g_dword_1DDCF2C / g_unk_1DDCF30 /
//  g_byte_1DDCFB0 / g_dword_1DDCFB4 / g_unk_1DDCFB8.
static int AudioFrameworkInit(void)
{
    if (g_byte_1DDCF28 != 0)
        return 0;
    g_dword_1DDCF2C = 1;                                     // 0x1DDCF2C
    VfsWorkerCallbackRegister((void *)&g_unk_1DDCF30, 1);   // 0x150D19A
    g_byte_1DDCF28 = 1;                                      // 0x1DDCF28
    if (g_byte_1DDCFB0 != 0)
        return 0;
    g_dword_1DDCFB4 = 2;                                     // 0x1DDCFB4
    VfsWorkerCallbackRegister((void *)&g_unk_1DDCFB8, 2);   // 0x150D1C3
    g_byte_1DDCFB0 = 1;                                      // 0x1DDCFB0
    return 1;
}


// AudioProcessDelegateInit  (0x147A750 - 0x147A7AC)  -- build the audio process
//  delegate: AudioFrameworkInit, then LHAlloc(340) + AudioEngineCtor(desc[+0x04],
//  desc[+0x18], desc[+0x1C]) into g_dword_1DDCCD0 (0 on OOM), register the
//  {vtable, AudioProcessDelegateTick} pair into worker slot 0; returns the
//  (void) registration (0).
static int AudioProcessDelegateInit(void)
{
    DWORD *v0 = GetVfsDesc();
    AudioFrameworkInit();                    // 0x150D180
    void *mem = LHAlloc(340);
    g_dword_1DDCCD0 = (mem != 0) ? (DWORD)AudioEngineCtor(mem, v0[1], v0[6], v0[7]) : 0;
    g_off_1D6E9C8[1] = (DWORD)AudioProcessDelegateTick;   // 0x1D6E9CC
    VfsWorkerCallbackRegister(g_off_1D6E9C8, 0);         // 0x1476D00
    return 0;
}


static int VfsQueryTableDrain(void *obj, int elem);   // defined below (0x1474320)


//  VfsQueryTableBuild  (0x1473E70 - 0x1473F30)  -- build the query table:
//  drain the pending ring into the cache under the +0x34 critical section.
//  thiscall (obj in ECX, timeout on the stack, retn 4); void.  Under the CS
//  (a 8-byte F3CsGuard over the cache object's +0x34), when the cache is
//  initialised (+0x18 != 0): count = the ring's used counter (the control
//  block's +0x10C word) / the element size (+0x14); when count > 0, loop,
//  processing the slot at the ring cursor (+0x108): call its vtable[1] then
//  vtable[0](slot, 0), drain one query (VfsQueryTableDrain), and break out
//  once clock() - start > timeout (the unsigned comparison).  The timeout is
//  the `a2` stack argument (the descriptor's +0x04 = the worker count).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the
//  clock / VfsQueryTableDrain / CsGuardAcquire / CsGuardRelease / the
//  SetEvent IAT thunk, the high-VA cache global g_unk_1DDC830, and the
//  control-block wrapper at o+4 -- an indirect dispatch through the slot's
//  vtable, all of which relocate).
static void VfsQueryTableBuild(void *obj, unsigned int timeout)
{
    BYTE *o = (BYTE *)obj;
    F3CsGuard guard;
    CsGuardAcquire(&guard, (CRITICAL_SECTION *)(o + 0x34), 0);
    if (o[0x18] != 0)
    {
        BYTE *wrapper = *(BYTE **)(o + 4);           // o[1]: the block wrapper
        BYTE *ring = *(BYTE **)wrapper;              // the ring base (v7[0])
        DWORD used = *(DWORD *)(ring + 0x10C);       // the used counter
        DWORD elem = *(DWORD *)(o + 0x14);           // the element size
        unsigned int count = used / elem;            // the original divides unguarded
        clock_t start = clock();
        if ((int)count > 0)
        {
            for (unsigned int i = 0; i < count; ++i)
            {
                unsigned int cursor = *(DWORD *)(ring + 0x108);   // the ring cursor
                BYTE *slot = ring + 0x110 + cursor;              // the ring-slot object
                void **slotVtable = *(void ***)slot;
                void (*slot1)(void *) = (void (*)(void *))slotVtable[1];
                void (*slot0)(void *, unsigned int) = (void (*)(void *, unsigned int))slotVtable[0];
                slot1(slot);                                     // vtable slot 1 (thiscall)
                slot0(slot, 0);                                   // vtable slot 0 (thiscall + arg)
                VfsQueryTableDrain((void *)wrapper, (int)elem);   // drain one query
                DWORD elapsed = clock() - start;
                if (elapsed > timeout)                           // unsigned compare
                    break;
            }
        }
    }
    CsGuardRelease(&guard);
}


//  VfsQueryTableDrain  (0x1474320 - 0x147439F)  -- drain one pending query:
//  advance the ring cursor by the element size (wrapping to 0 at the limit,
//  __debugbreak on an overrun), decrement the used counter, and signal the
//  frontend event; returns the SetEvent result.  thiscall (obj in ECX =
//  the block wrapper, elemSize on the stack, retn 4).  The ring base is
//  v7[0] (the wrapper's first word); the limit is at +0x100, the cursor at
//  +0x108, the used counter at +0x10C, and the event handle is at wrapper
//  +0x88 (the second of the two EventObjCtor event wrappers -- +0x80 within
//  it, via SetFrontendEvent).
//  [NOT byte-identical] placement-dependent (the relative calls to
//  InterlockedExchangeAdd / SetFrontendEvent / clock IAT thunks, the high-
//  VA wrapper global, and the vtable dispatch in the caller).
static int VfsQueryTableDrain(void *obj, int elem)
{
    BYTE *wrapper = (BYTE *)obj;
    BYTE *ring = *(BYTE **)wrapper;              // the ring base (v7[0])
    DWORD limit = *(DWORD *)(ring + 0x100);
    DWORD cursor = *(DWORD *)(ring + 0x108);
    DWORD newCursor = cursor + (unsigned int)elem;
    if (newCursor > limit)
        __debugbreak();
    newCursor = (newCursor == limit) ? 0u : newCursor;
    *(DWORD *)(ring + 0x108) = newCursor;
    InterlockedExchangeAdd((volatile LONG *)(ring + 0x10C), -(LONG)elem);
    return (int)SetFrontendEvent((void *)(wrapper + 0x88));
}


// VfsGetQueryTable  (0x1460210 - 0x1474011)  -- the VFS query-table getter
//  registered as the worker-slot-0 callback.  In drain mode (g_dword_1DDC824 ==
//  2) it walks the cache's +0x10C counter, draining pending queries
//  (VfsQueryTableDrain) until caught up; otherwise it (re)builds the table via
//  VfsQueryTableBuild over the descriptor's +0x04 count.  Returns the result
//  pointer (the cache's +0x10C in drain mode; void/0 otherwise).
static DWORD *VfsGetQueryTable(void)
{
    if (g_dword_1DDC824 == 2) {
        void *wrapper = *(void **)((char *)g_unk_1DDC830 + 4);   // 0x1DDC834: the block wrapper (o[1])
        BYTE *ring = *(BYTE **)wrapper;                          // the ring base (v7[0])
        DWORD *result = (ring != 0) ? (DWORD *)(ring + 0x10C) : 0;  // the used counter
        while (ring != 0 &&
               *(DWORD *)(ring + 0x10C) > *(DWORD *)((char *)g_unk_1DDC830 + 0x14)) {
            VfsQueryTableDrain(wrapper, *(DWORD *)((char *)g_unk_1DDC830 + 0x14));
        }
        return result;
    }
    DWORD *v0 = GetVfsDesc();
    VfsQueryTableBuild(g_unk_1DDC830, v0[1]);
    return 0;
}


// InitVirtualFileSystem  (0x1460650 - 0x1460701)  -- see the header above.
static int InitVirtualFileSystem(void *descIn)
{
    DWORD *desc = (DWORD *)descIn;
    if (g_byte_1DDC828 != 0)
        return 0;
    if (VfsWorkerPoolInit(desc[2], desc[1]) == 0)              // 0x1476B50
        return 0;
    if (VfsAllocCacheInit() == 0)                              // 0x14743F0
        return 0;
    DWORD slot = 0;                                             // the [esp-4] BYREF slot
    void *probe = VfsAllocCacheIdentity((char *)&slot + 3);     // 0x146D870 (identity)
    if (VfsCacheQueryInit((int)probe) == 0)                    // 0x146D8E0
        return 0;
    AudioProcessDelegateInit();                                // 0x147A750
    if (VfsQueryProviderPair() == 0)                           // 0x1477990
        return 0;
    void *p = LHAlloc(16);                                     // the 16-byte process delegate
    g_dword_1DDC820 = (p != 0) ? (DWORD)CProcessDelegateThiscallCtor(p) : 0;  // 0x146E220
    if (VfsAllocCacheCtor(g_unk_1DDC830, 80, 4096) == 0)       // 0x1473CF0
        return 0;
    g_off_1D6A80C[1] = (DWORD)VfsGetQueryTable;                // 0x1D6A810
    VfsWorkerCallbackRegister(g_off_1D6A80C, 0);               // 0x1476D00
    g_byte_1DDC828 = 1;
    return 1;
}


// RegisterVfsGroup1..4  (0x146F130 / 0x146F200 / 0x146F240 / 0x146F250)  --
//  register the per-provider VFS module groups (audio / video / input /
//  codec-registration providers) after a successful init.
//
//  RegisterVfsGroup1/2/3/4 are implemented (below).
//
//  The 15 VFS source-program component vftables, the 4 effect-program component
//  vftables and the CRegisteredComponent/CRegisteredEffectProgramComponent block
//  layout (original high-VA addresses kept in comments).  Each component is a
//  bare vftable holder built by LHAlloc; the 40-byte registration block is built
//  by the registration helper (VfsRegisterSourceComponent /
//  VfsRegisterEffectProgramComponent).  Group 4's three audio codec components
//  (PCM / XWMA / Crescendo) are bare 4-byte vftable holders built by LHAlloc;
//  the 20-byte CRegisteredCodec block is built by VfsRegisterCodecComponent.
static const DWORD kVfsNAtmosComponentVftable         = 0x01B73B34;  // 0x1B73B34: ??_7CComponent@NAtmos@NSourcePrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsNCrescendoComponentVftable     = 0x01B73A38;  // 0x1B73A38: ??_7CComponent@NCrescendo@NSourcePrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsNMapSolverComponentVftable     = 0x01B738D8;  // 0x1B738D8: ??_7CComponent@NMapSolver@NSourcePrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsNMusicSolverComponentVftable   = 0x01B73730;  // 0x1B73730: ??_7CComponent@NMusicSolver@NSourcePrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsNChannelMachinesComponentVftable = 0x01B73500;  // 0x1B73500: ??_7CComponent@NChannelMachines@NSourcePrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsMusicalNotesComponentVftable   = 0x01B73368;  // 0x1B73368: ??_7CComponent@MusicalNotes@NSourcePrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsQueuedSequenceComponentVftable = 0x01B73150;  // 0x1B73150: ??_7CComponent@QueuedSequence@NSourcePrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsQueuePopperComponentVftable    = 0x01B72FE4;  // 0x1B72FE4: ??_7CComponent@QueuePopper@NSourcePrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsSequenceComponentVftable       = 0x01B72E20;  // 0x1B72E20: ??_7CComponent@Sequence@NSourcePrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsNSVComponentVftable            = 0x01B72D24;  // 0x1B72D24: ??_7CComponent@NSV@NSourcePrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsSmartVariationsComponentVftable = 0x01B72B50;  // 0x1B72B50: ??_7CComponent@SmartVariations@NSourcePrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsNSourceBlenderComponentVftable = 0x01B72954;  // 0x1B72954: ??_7CComponent@NSourceBlender@NSourcePrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsSplittersComponentVftable      = 0x01B72704;  // 0x1B72704: ??_7CComponent@Splitters@NSourcePrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsCWaveformsComponentVftable     = 0x01B72558;  // 0x1B72558: ??_7CWaveforms@NSourcePrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsCSpeechWaveformsComponentVftable = 0x01B72450;  // 0x1B72450: ??_7CSpeechWaveforms@NSourcePrograms@NFramework@NLHAudio@@6B@


static const DWORD kCRegisteredSourceProgramComponentVftable = 0x01B72414;  // 0x1B72414: ??_7CRegisteredSourceProgramComponent@NFramework@NLHAudio@@6B@

static const DWORD kCMapTableLookupVftable = 0x01B723D0;  // 0x1B723D0: ??_7?$CMap@VCTableLookupEntry@NFramework@NLHAudio@@...$0BM@@Intrusive@Containers@NSupport@@6B@

static const DWORD kVfsCRegisteredEffectProgramComponentVftable = 0x01B72408;  // 0x1B72408: ??_7CRegisteredEffectProgramComponent@NFramework@NLHAudio@@6B@

static const DWORD kVfsNFaderDuckerComponentVftable   = 0x01B74104;  // 0x1B74104: ??_7CComponent@NFaderDucker@NEffectPrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsNFaderPitchDuckerComponentVftable = 0x01B73F70;  // 0x1B73F70: ??_7CComponent@NFaderPitchDucker@NEffectPrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsNLinkToFaderComponentVftable   = 0x01B73E60;  // 0x1B73E60: ??_7CComponent@NLinkToFader@NEffectPrograms@NFramework@NLHAudio@@6B@

static const DWORD kVfsNRandomLevelModulatorComponentVftable = 0x01B73C98;  // 0x1B73C98: ??_7CComponent@NRandomLevelModulator@NEffectPrograms@NFramework@NLHAudio@@6B@

static const DWORD kCTestFilterFactoryVftable = 0x01B7422C;  // 0x1B7422C: ??_7CTestFilterFactory@NTestFilter@NAudioFilter@NLHAudio@@6B@


// ---- group 4: the three audio-codec components (PCM / XWMA / Crescendo) and
//  the 20-byte codec registration block (original high-VA addresses kept in
//  comments; group 1/2's component vftables are the source/effect-program ones).
static const DWORD kVfsCodecPcmVftable            = 0x01B743B4;  // 0x1B743B4: ??_7CodecPCM@NCodecPCM@NCodec@NLHAudio@@6B@

static const DWORD kVfsCodecXwmaVftable           = 0x01B7433C;  // 0x1B7433C: ??_7CodecXWMA@NCodecXWMA@NCodec@NLHAudio@@6B@

static const DWORD kVfsCodecCrescendoVftable      = 0x01B742C0;  // 0x1B742C0: ??_7CodecCrescendo@NCodecCrescendo@NCodec@NLHAudio@@6B@

static const DWORD kVfsCodecCBaseVftable          = 0x01B70744;  // 0x1B70744: ??_7?$CBase@VICodec@NCodec@NLHAudio@@...@@Allocated@Containers@NSupport@@6B@

static const DWORD kVfsCodecIntrusiveCBaseVftable = 0x01B70700;  // 0x1B70700: ??_7?$CBase@V?$CIterator@VICodec@NCodec@NLHAudio@@...@@Intrusive@Containers@NSupport@@6B@

static const DWORD kVfsCodecAllocatedCMapVftable  = 0x01B7074C;  // 0x1B7074C: ??_7?$CMap@VICodec@NCodec@NLHAudio@@...@@Allocated@Containers@NSupport@@6B@


static DWORD g_dword_1DDCCD4 = 0;               // 0x1DDCCD4: the 20-byte codec registration block (lazy init, shared across the three calls)

static DWORD g_dword_1DDCE7C = 0;               // 0x1DDCE7C: the XWMA worker-callback registration count (refcount)

static BYTE  g_byte_1DDCE78 = 0;                // 0x1DDCE78: the XWMA worker-callback registered flag

static DWORD g_dword_1D80B70 = 0;               // 0x1D80B70: the XWMA worker-callback slot (the pair's [1] word at 0x1D80B70)

static DWORD g_off_1D80B6C[2] = { kCProcessDelegateStaticVftable, 0 };  // 0x1D80B6C: the {vtable, callback} pair (vtable slot real; [1] is the dword_1D80B70 slot, set by the first call of VfsAllocCodecXwmaComponent)

//  the 0x20-byte XWMA audio-queue control block (all 0xFF = empty; 8-byte aligned
//  for the 64-bit CAS), drained by CodecXwmaWorkerCallback (sub_150B110).
__declspec(align(8)) static BYTE g_dword_1DDCE88[0x20] = {
    0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,
    0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF };


//  ClearNodeWords  (0x150C560) -- thiscall.  Zero the words 0, 1, 2 and 4 of
//  the node segment at obj (bytes 0/4/8/16).  [NOT byte-identical] trivial
//  port of the original 4-word zero idiom.
static void ClearNodeWords(void *obj)
{
    DWORD *p = (DWORD *)obj;
    p[0] = 0; p[1] = 0; p[2] = 0; p[4] = 0;
}


//  ComponentNodeCount  -- the wrapper-list node-build count the original
//  reads from the component's vtable[2] (the original dispatches that high-VA
//  virtual on the component; the vftable contents are not addressable in this
//  build, so the constant is looked up by the component's vftable address,
//  verified from the original binary: all source-program components return 2,
//  except NCrescendo / MusicalNotes / CWaveforms / CSpeechWaveforms which
//  return 1; all effect-program components return 1).  Returns 0 for an
//  unknown component (the node build is skipped).
static int ComponentNodeCount(DWORD vftable)
{
    switch (vftable) {
    case kVfsNAtmosComponentVftable:
    case kVfsNMapSolverComponentVftable:
    case kVfsNMusicSolverComponentVftable:
    case kVfsNChannelMachinesComponentVftable:
    case kVfsQueuedSequenceComponentVftable:
    case kVfsQueuePopperComponentVftable:
    case kVfsSequenceComponentVftable:
    case kVfsNSVComponentVftable:
    case kVfsSmartVariationsComponentVftable:
    case kVfsNSourceBlenderComponentVftable:
    case kVfsSplittersComponentVftable:
        return 2;
    case kVfsNCrescendoComponentVftable:
    case kVfsMusicalNotesComponentVftable:
    case kVfsCWaveformsComponentVftable:
    case kVfsCSpeechWaveformsComponentVftable:
    case kVfsNFaderDuckerComponentVftable:
    case kVfsNFaderPitchDuckerComponentVftable:
    case kVfsNLinkToFaderComponentVftable:
    case kVfsNRandomLevelModulatorComponentVftable:
        return 1;
    }
    return 0;
}


//  WrapListNodeBuild  (0x14B2350 - 0x14B23D2)  -- the 48-byte wrapper-list
//  node build behind the VFS source/effect component registration helpers
//  (the 0x146DF00 / 0x146DEF0 paths): this = the 40-byte
//  CRegisteredComponent block, stack = componentMap+0x18 (source) /
//  componentMap+0x24 (effect) -- the component-map block slot the caller
//  pushes as its arg.  Reads the component off [block+36] (the original
//  dispatches the block's vtable[0], sub_14B3430, which returns *(this+9) --
//  the getter is equivalent to reading [block+36] directly here), then
//  builds `count` 48-byte wrapper-list nodes: LHAlloc(48) each, zero [node+0]
//  [node+4] [node+8..24] [node+28..44] (ClearNodeWords twice, words 2/3/4/6
//  then words 7/8/9/11), then [node+4] = the component and [node+0] = the
//  iteration index (written last, as the original does).  The component-map
//  insertion (sub_150C060, itself with its sub_150BAF0 / sub_150BA10 chain)
//  is a documented no-op stub and is not performed.  [NOT byte-identical]
//  thiscall + relative LHAlloc call; the block's vtable[0] dispatch is
//  equivalently read from [block+36].
static int WrapListNodeBuild(DWORD block, DWORD mapBase, int count)
{
    DWORD component = *(DWORD *)((char *)block + 36);
    (void)mapBase;
    for (int i = 0; i < count; ++i) {
        DWORD node = (DWORD)LHAlloc(48);
        if (node == 0)
            continue;   // the original wild-writes [0]/[4] on OOM; this build
                        // skips the node (matching the simulated load failure)
        DWORD *n = (DWORD *)node;
        n[0] = 0; n[1] = 0;
        ClearNodeWords((void *)(node + 8));    // ClearNodeWords: words 2, 3, 4, 6
        ClearNodeWords((void *)(node + 28));   // ClearNodeWords: words 7, 8, 9, 11
        n[1] = component;                       // [node+4] = component
        n[0] = (DWORD)i;                        // [node+0] = iteration index
    }
    return 0;
}


//  VfsAllocSourceProgramComponent  -- the shared body of the 15 per-provider
//  allocation subs (sub_14F8BC0 / sub_14F1570 / ... / sub_14B3870): LHAlloc(4)
//  a bare 4-byte vftable holder; nullptr on allocation failure.
static void *VfsAllocSourceProgramComponent(DWORD vftable)
{
    void *p = LHAlloc(4);
    if (p != 0)
        *(DWORD *)p = vftable;
    return p;
}


//  VfsRegisterSourceComponent  (0x146DF00 + 0x14B2740)  -- the thiscall
//  registration helper: build the 40-byte CRegisteredSourceProgramComponent
//  block over the 4-byte component and register it into the VFS refcount wrapper.
//  The block: [0] CRegisteredSourceProgramComponent vtable (the temp
//  CRegisteredComponent slot is overwritten), [4] CMap vtable (the temp CBase
//  vtable is overwritten), [8..28] the two-node intrusive CMap base via
//  CMapBaseCtor (0x150C5A0), [16..24]/[32] words 0-2-4-8 zeroed, [36] the
//  component.  The wrapper-list node build (WrapListNodeBuild) is implemented
//  here (WrapListNodeBuild, called as WrapListNodeBuild(this=block, arg=componentMap+0x18)):
//  it allocates and zeroes 1 or 2 48-byte wrapper-list nodes per the component's
//  vftable[2].  The intrusive CMap insert (sub_150C060, itself with its
//  sub_150BAF0 / sub_150BA10 chain) remains a documented no-op stub.  The
//  original stores the component at block[9] unconditionally, which would crash
//  on allocation failure; this build skips the registration (returns 0) on OOM.
static int VfsRegisterSourceComponent(void *wrapper, void *component)
{
    DWORD block = (DWORD)LHAlloc(40);   // 40-byte CRegisteredSourceProgramComponent
    DWORD componentMap = wrapper != 0 ? *(DWORD *)wrapper : 0;  // the 48-byte component map block
    if (block != 0) {
        DWORD *b = (DWORD *)block;
        b[0] = kCRegisteredSourceProgramComponentVftable;
        b[1] = kCMapTableLookupVftable;
        CMapBaseCtor((void *)(block + 8));                 // 0x150C5A0
        ClearNodeWords((void *)(block + 16));               // ClearNodeWords: words 0-2-4
        b[9] = (DWORD)component;                          // [block+36] = component
        // the 48-byte wrapper-list node build (WrapListNodeBuild, this=block,
        // arg=componentMap+0x18): allocates and zeroes 1 or 2 wrapper-list
        // nodes per the component's vftable[2]; no map insert is performed
        // (sub_150C060, its sub_150BAF0 / sub_150BA10 chain, is the documented
        // no-op stub here).  No observable effect in this build.
        WrapListNodeBuild(block, componentMap + 0x18,
                          component != 0 ? ComponentNodeCount(*(DWORD *)component) : 0);
    }
    // (sub_150C060(this=componentMap+4, args={block, componentMap}) is the
    //  documented no-op stub here; the original registers the component into
    //  the wrapper's 48-byte component map through it.  No observable effect
    //  in this build.)
    return 0;
}


//  RegisterVfsGroup1  (0x146F130 - 0x146F1FA)  -- allocate the fifteen
//  VFS source-program components (NAtmos .. CSpeechWaveforms) and register each
//  into the refcount wrapper passed in (the 4-byte VfsRefCountCtor object at
//  dword_1DDC7E4, cdecl, one stack DWORD) through VfsRegisterSourceComponent.
//  Returns the result of the final registration (the original returns the last
//  VfsRegisterSourceComponent's result).  [NOT byte-identical] placement-dependent (the 15
//  relative E8 alloc calls plus the thiscall registration call) and refs the
//  original high-VA component vftables.
static int RegisterVfsGroup1(DWORD wrapper)
{
    int result;
    result = VfsRegisterSourceComponent((void *)wrapper, VfsAllocSourceProgramComponent(kVfsNAtmosComponentVftable));
    result = VfsRegisterSourceComponent((void *)wrapper, VfsAllocSourceProgramComponent(kVfsNCrescendoComponentVftable));
    result = VfsRegisterSourceComponent((void *)wrapper, VfsAllocSourceProgramComponent(kVfsNMapSolverComponentVftable));
    result = VfsRegisterSourceComponent((void *)wrapper, VfsAllocSourceProgramComponent(kVfsNMusicSolverComponentVftable));
    result = VfsRegisterSourceComponent((void *)wrapper, VfsAllocSourceProgramComponent(kVfsNChannelMachinesComponentVftable));
    result = VfsRegisterSourceComponent((void *)wrapper, VfsAllocSourceProgramComponent(kVfsMusicalNotesComponentVftable));
    result = VfsRegisterSourceComponent((void *)wrapper, VfsAllocSourceProgramComponent(kVfsQueuedSequenceComponentVftable));
    result = VfsRegisterSourceComponent((void *)wrapper, VfsAllocSourceProgramComponent(kVfsQueuePopperComponentVftable));
    result = VfsRegisterSourceComponent((void *)wrapper, VfsAllocSourceProgramComponent(kVfsSequenceComponentVftable));
    result = VfsRegisterSourceComponent((void *)wrapper, VfsAllocSourceProgramComponent(kVfsNSVComponentVftable));
    result = VfsRegisterSourceComponent((void *)wrapper, VfsAllocSourceProgramComponent(kVfsSmartVariationsComponentVftable));
    result = VfsRegisterSourceComponent((void *)wrapper, VfsAllocSourceProgramComponent(kVfsNSourceBlenderComponentVftable));
    result = VfsRegisterSourceComponent((void *)wrapper, VfsAllocSourceProgramComponent(kVfsSplittersComponentVftable));
    result = VfsRegisterSourceComponent((void *)wrapper, VfsAllocSourceProgramComponent(kVfsCWaveformsComponentVftable));
    result = VfsRegisterSourceComponent((void *)wrapper, VfsAllocSourceProgramComponent(kVfsCSpeechWaveformsComponentVftable));
    return result;
}


//  VfsAllocEffectProgramComponent4  -- the shared body of the three 4-byte
//  effect-program component alloc subs (sub_15046B0 / sub_15022B0 / sub_1500100):
//  LHAlloc(4), store the class's vftable; nullptr on allocation failure.
static void *VfsAllocEffectProgramComponent4(DWORD vftable)
{
    void *p = LHAlloc(4);
    if (p != 0)
        *(DWORD *)p = vftable;
    return p;
}


//  VfsAllocEffectProgramComponent36  -- the sub_1505770 body (NFaderDucker):
//  LHAlloc(36), store the class's vftable; nullptr on allocation failure.  The
//  original additionally builds a throwaway stack-local 32-byte scratch block
//  (two heap objects, never referenced or returned -- the net effect on the
//  returned component is just the allocation + the vftable store), so it is not
//  reproduced here.
static void *VfsAllocEffectProgramComponent36(DWORD vftable)
{
    void *p = LHAlloc(36);
    if (p != 0)
        *(DWORD *)p = vftable;
    return p;
}


//  VfsRegisterEffectProgramComponent  (0x146DEF0 + 0x14B27F0)  -- the thiscall
//  registration helper for the effect-program components: build the 40-byte
//  CRegisteredEffectProgramComponent block over the component and register it
//  into the VFS refcount wrapper.  The block: [0] CRegisteredEffectProgram
//  Component vtable (the temp CRegisteredComponent slot is overwritten), [4] CMap
//  vtable (the temp CBase vtable is overwritten), [8..28] the two-node intrusive
//  CMap base via CMapBaseCtor (0x150C5A0), [16..24]/[32] words 0-2-4-8 zeroed
//  (ClearNodeWords), [36] the component.  The wrapper-list node build (WrapListNodeBuild)
//  is implemented here (WrapListNodeBuild, called as
//  WrapListNodeBuild(this=block, arg=componentMap+0x24)): it allocates and zeroes the
//  48-byte wrapper-list node (the effect components return 1 from their
//  vtable[2]).  The intrusive CMap insert (sub_150C060, this=componentMap+0x10 /
//  a2=componentMap+0x0C / a3=block, with its sub_150BAF0 / sub_150BA10 chain)
//  remains a documented no-op stub.  componentMap is the first DWORD of the
//  4-byte wrapper (*wrapper, the 48-byte component-map block built by
//  VfsComponentMapCtor).  The original stores the component at block[9]
//  unconditionally, which would crash on allocation failure; this build skips
//  the registration (returns 0) on OOM.
static int VfsRegisterEffectProgramComponent(void *wrapper, void *component)
{
    DWORD block = (DWORD)LHAlloc(40);   // 40-byte CRegisteredEffectProgramComponent
    DWORD componentMap = wrapper != 0 ? *(DWORD *)wrapper : 0;  // the 48-byte component map block
    if (block != 0) {
        DWORD *b = (DWORD *)block;
        b[0] = kVfsCRegisteredEffectProgramComponentVftable;
        b[1] = kCMapTableLookupVftable;
        CMapBaseCtor((void *)(block + 8));                 // 0x150C5A0
        ClearNodeWords((void *)(block + 16));               // ClearNodeWords: words 0-2-4
        b[9] = (DWORD)component;                          // [block+36] = component
        // the 48-byte wrapper-list node build (WrapListNodeBuild, this=block,
        // arg=componentMap+0x24): allocates and zeroes the wrapper-list node
        // (the effect components return 1 from their vtable[2]); no map
        // insert is performed (sub_150C060, its sub_150BAF0 / sub_150BA10
        // chain, is the documented no-op stub here).  No observable effect
        // in this build.
        WrapListNodeBuild(block, componentMap + 0x24,
                          component != 0 ? ComponentNodeCount(*(DWORD *)component) : 0);
    }
    // (sub_150C060(this=componentMap+0x10, args={block, componentMap+0x0C}) is
    //  the documented no-op stub here; the original registers the component
    //  into the wrapper's 48-byte component map through it.  No observable
    //  effect in this build.)
    return 0;
}


//  RegisterVfsGroup2  (0x146F200 - 0x146F23B)  -- allocate the four
//  VFS effect-program components (NEffectPrograms: NFaderDucker /
//  NFaderPitchDucker / NLinkToFader / NRandomLevelModulator) and register each
//  into the refcount wrapper passed in (the 4-byte VfsRefCountCtor object at
//  dword_1DDC7E4, cdecl, one stack DWORD) through
//  VfsRegisterEffectProgramComponent.  Returns the result of the final
//  registration (the original returns the last VfsRegisterEffectProgramComponent's result).  [NOT
//  byte-identical] placement-dependent (the four relative E8 alloc calls plus
//  the thiscall registration call) and refs the original high-VA component
//  vftables.
static int RegisterVfsGroup2(DWORD wrapper)
{
    int result;
    result = VfsRegisterEffectProgramComponent((void *)wrapper, VfsAllocEffectProgramComponent36(kVfsNFaderDuckerComponentVftable));
    result = VfsRegisterEffectProgramComponent((void *)wrapper, VfsAllocEffectProgramComponent4(kVfsNFaderPitchDuckerComponentVftable));
    result = VfsRegisterEffectProgramComponent((void *)wrapper, VfsAllocEffectProgramComponent4(kVfsNLinkToFaderComponentVftable));
    result = VfsRegisterEffectProgramComponent((void *)wrapper, VfsAllocEffectProgramComponent4(kVfsNRandomLevelModulatorComponentVftable));
    return result;
}


//  VfsAllocTestFilterComponent  (0x15091F0 - 0x1509207)  -- the sub_15091F0
//  body: LHAlloc(4) a bare 4-byte CTestFilterFactory vftable holder; nullptr
//  on allocation failure.
static void *VfsAllocTestFilterComponent(void)
{
    void *p = LHAlloc(4);
    if (p != 0)
        *(DWORD *)p = kCTestFilterFactoryVftable;
    return p;
}


//  RegisterVfsGroup3  (0x146F240 - 0x146F24D)  -- allocate the
//  CTestFilterFactory component (sub_15091F0) and hand it to the registration
//  stub sub_15090C0, which ignores its argument and always returns 0.  The
//  original pushes the component, calls the stub, discards it (pop ecx) and
//  returns 0 -- the component allocation is not freed (leaked) and never
//  referenced again, exactly as in the original.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls) and refs the original high-VA
//  vftable.
static int RegisterVfsGroup3(void)
{
    void *component = VfsAllocTestFilterComponent();
    (void)component;   // the sub_15090C0 stub ignores its argument
    return 0;
}


//  VfsAllocCodecComponent  -- the shared body of the PCM / Crescendo
//  allocation subs (sub_150B6B0 / sub_15094F0): LHAlloc(4), store the class's
//  vftable; nullptr on allocation failure.
static void *VfsAllocCodecComponent(DWORD vftable)
{
    void *p = LHAlloc(4);
    if (p != 0)
        *(DWORD *)p = vftable;
    return p;
}


// =============================================================
//  The XWMA codec deep chain behind the worker callback's per-item
//  check (CodecXwmaItemCheck, sub_150ADB0): the RIFF parse
//  (CodecXwmaRiffParse, sub_1509DB0) + the CRIFF chunk helpers
//  (sub_1518860 / sub_1518A30 / sub_15189F0) + the meta-block copy /
//  index seek (sub_1518AD0 / sub_1518D20) + the LHVFS request
//  creation (sub_1A03E00 and its two builders) the original
//  dispatches through.  All placement-dependent (the relative E8
//  calls, the high-VA vftables and globals); none is byte-identical.
// =============================================================


//  SharedRefAssign  (sub_5B56A0 -- the value-form twin of the
//  gamemain_filesys.cpp SharedRefAssign static, which stands in for
//  the sub_42D0D0 / sub_6C9520 pair): refcounted slot assign -- AddRef
//  the source object (vtable slot 1), Release the old destination
//  object (vtable slot 2), store the source, return dst.  [NOT
//  byte-identical] placement-dependent.
static void *SharedRefAssign(void **dst, void *value)
{
    if (value != 0)
        ((void (WINAPI *)(void *))F3_VT(value)[1])(value);
    void *old = *dst;
    if (old != 0)
        ((void (WINAPI *)(void *))F3_VT(old)[2])(old);
    *dst = value;
    return dst;
}


//  VfsEntrySet  (sub_5AFD30 == sub_1806290 -- the same body as the
//  gamemain_filesys.cpp static): the object-into-slot assign: AddRef
//  the source object, Release the destination's old object, store.
//  [NOT byte-identical] placement-dependent (the two E8 vtable
//  dispatches).
static void VfsEntrySet(void **dst, void *src)
{
    if (src != 0)
        ((void (WINAPI *)(void *))F3_VT(src)[1])(src);
    if (*dst != 0)
        ((void (WINAPI *)(void *))F3_VT(*dst)[2])(*dst);
    *dst = src;
}


//  The original image VAs of the LHVFS request vftables the two request
//  builders below store (the rebuilt image does not place .rdata there --
//  they are only ever stored, never dispatched through).
static const DWORD kVfsIRequestOperationVftable  = 0x01BC8550;  // ??_7IRequestOperation@LHVFS@@6B@
static const DWORD kVfsAddRelQueryVftable        = 0x01BC84DC;  // CAddRelQueryImp<IRequest,IRequestOperation,CNULLCompose,CNULLCompose>
static const DWORD kVfsAddRelQueryVftable0       = 0x01BC84AC;  // its IRequestOperation base view
static const DWORD kVfsCompleteRequestVftable    = 0x01BF8B84;  // CBasicCompleteRequest vftable
static const DWORD kVfsCompleteRequestVftable0   = 0x01BF8BC0;  // CBasicCompleteRequest vftable0
static const DWORD kVfsBufferedRequestVftable    = 0x01BF7D98;  // CBasicBufferedRequest vftable
static const DWORD kVfsBufferedRequestVftable0   = 0x01BF7DD4;  // CBasicBufferedRequest vftable0


//  NewCompleteRequest  (sub_189D560, 0x189D560 - 0x189D5C4)  -- the
//  LHVFS::CBasicCompleteRequest builder: LHAlloc(16), install the
//  request vftables (+0x00 the CAddRelQueryImp pair, +0x04 the
//  CBasicCompleteRequest pair, the +0x08 null word), store the caller's
//  request object at +0x0C with an AddRef, store the result in the out
//  slot with an AddRef, and return the out slot.  [NOT byte-identical]
//  placement-dependent (the LHAlloc E8 + the high-VA vftables).
static void *NewCompleteRequest(void *req, void **out)
{
    void *obj = LHAlloc(16);
    if (obj != 0)
    {
        DWORD *o = (DWORD *)obj;
        o[1] = kVfsIRequestOperationVftable;
        o[0] = kVfsAddRelQueryVftable;
        o[1] = kVfsAddRelQueryVftable0;
        o[2] = 0;
        o[0] = kVfsCompleteRequestVftable;
        o[1] = kVfsCompleteRequestVftable0;
        o[3] = (DWORD)req;
        if (req != 0)
            ((void (WINAPI *)(void *))F3_VT(req)[1])(req);   // AddRef
    }
    *out = obj;
    if (obj != 0)
        ((void (WINAPI *)(void *))F3_VT(obj)[1])(obj);       // AddRef
    return out;
}


//  BufferedRequestCtor  (sub_1A03A60, 0x1A03A60 - 0x1A03AC1)  -- the
//  40-byte LHVFS::CBasicBufferedRequest ctor over the caller's LHAlloc'd
//  block (the original stages the block in ESI, the two pair objects in
//  EAX / EDI and the flag on the stack, `retn 4`): the request vftables
//  (+0x00 the CAddRelQueryImp pair, +0x04 the CBasicBufferedRequest
//  pair), the +0x08 null word, the +0x0C..+0x14 zero words, the +0x18 /
//  +0x1C pair-object slots (each AddRef'd), the +0x20 null word, the
//  +0x24 flag byte and the +0x25 zero byte; returns the block.
//  [NOT byte-identical] placement-dependent (the high-VA vftables).
static void *BufferedRequestCtor(void *block, void *reqA, void *reqB, char flag)
{
    DWORD *o = (DWORD *)block;
    BYTE *b = (BYTE *)block;
    o[1] = kVfsIRequestOperationVftable;
    o[0] = kVfsAddRelQueryVftable;
    o[1] = kVfsAddRelQueryVftable0;
    o[2] = 0;
    o[0] = kVfsBufferedRequestVftable;
    o[1] = kVfsBufferedRequestVftable0;
    o[3] = 0;           // +0x0C
    o[4] = 0;           // +0x10
    o[5] = 0;           // +0x14
    o[6] = (DWORD)reqA; // +0x18
    if (reqA != 0)
        ((void (WINAPI *)(void *))F3_VT(reqA)[1])(reqA);
    o[7] = (DWORD)reqB; // +0x1C
    if (reqB != 0)
        ((void (WINAPI *)(void *))F3_VT(reqB)[1])(reqB);
    o[8] = 0;           // +0x20
    b[0x25] = 0;
    b[0x24] = (BYTE)flag;
    return block;
}


//  VfsCreateRequest  (sub_1A03E00, 0x1A03E00 - 0x1A04056)  -- the LHVFS
//  request creator (cdecl, 8 args; the sole implemented caller
//  CodecXwmaRiffParse passes (out, codecObj, posLo, posHi, chunkSize,
//  1, 0, 0)): obj->vt[4](obj, &reqA, {0,0}, a3, a4, a5, a6, &reqB, 0)
//  builds the request pair; on a null member the out slot is nulled and
//  both released.  Otherwise reqA->vt[5](reqA, scratch)'s dereferenced
//  result selects the wrap: non-null -> NewCompleteRequest(reqA) (the
//  complete-request wrap), null -> LHAlloc(40) + BufferedRequestCtor over
//  the pair.  The wrap's embedded +0x04 object is AddRef'd (v13) and the
//  wrap itself AddRef'd through SharedRefAssign (v22, the local ref then
//  dropped).  v22 null -> out nulled, the pair + inner released.  v22 set:
//  outRef non-null -> *outRef = inner (AddRef'd); otherwise the request
//  manager takes the inner object (GetRequestManagerSlot + vt[3]; a
//  negative result nulls *reqB and unwinds).  Tail: *out = the wrap
//  (AddRef'd), then inner / the wrap / both pair objects released.
//  [NOT byte-identical] placement-dependent (the E8 calls, the
//  indirect vtable dispatches).
static void *VfsCreateRequest(void *outSlot, void *obj, int a3, int a4,
                              int a5, int a6, void *outRef, char a8)
{
    typedef void (__thiscall *OpenPairFn)(void *, void *, void *, int, int,
                                          int, int, void *, int);
    typedef void * (__thiscall *ReqDataFn)(void *, void *);
    typedef int  (__thiscall *MgrAddFn)(void *, void *);

    // obj->vt[4](obj, &reqA, {0,0}, a3, a4, a5, a6, &reqB, 0)
    void *reqA = 0;
    void *reqB = 0;
    void *desc[2];
    desc[0] = 0;
    desc[1] = 0;
    ((OpenPairFn)F3_VT(obj)[4])(obj, &reqA, desc, a3, a4, a5, a6, &reqB, 0);
    if (reqA == 0 || reqB == 0)
    {
        *(void **)outSlot = 0;
        if (reqA != 0)
            ((void (WINAPI *)(void *))F3_VT(reqA)[2])(reqA);
        if (reqB != 0)
            ((void (WINAPI *)(void *))F3_VT(reqB)[2])(reqB);
        return outSlot;
    }

    void *wrapped = 0;   // v12 -- the request wrapper
    void *inner = 0;     // v13 -- the wrapper's embedded +0x04 object
    void *held = 0;      // v22 -- the AddRef'd wrapper (SharedRefAssign result)

    void *scratch[2];
    void *pData = ((ReqDataFn)F3_VT(reqA)[5])(reqA, scratch);
    if (*(DWORD *)pData != 0)
    {
        // the complete-request wrap of reqA (AddRef'd inside)
        void *complete = 0;
        NewCompleteRequest(reqA, &complete);
        wrapped = complete;
        SharedRefAssign(&held, wrapped);
        if (wrapped != 0)
        {
            inner = (void *)((BYTE *)wrapped + 4);
            if (inner != 0)
                ((void (WINAPI *)(void *))F3_VT(inner)[1])(inner);
            ((void (WINAPI *)(void *))F3_VT(wrapped)[2])(wrapped);
        }
    }
    else
    {
        // the buffered-request build over the pair
        void *block = LHAlloc(40);
        if (block != 0)
        {
            wrapped = BufferedRequestCtor(block, reqA, reqB, a8);
            if (wrapped != 0)
            {
                ((void (WINAPI *)(void *))F3_VT(wrapped)[1])(wrapped);
                SharedRefAssign(&held, wrapped);
                inner = (void *)((BYTE *)wrapped + 4);
                if (inner != 0)
                    ((void (WINAPI *)(void *))F3_VT(inner)[1])(inner);
                ((void (WINAPI *)(void *))F3_VT(wrapped)[2])(wrapped);
            }
        }
    }

    if (held == 0)
    {
        *(void **)outSlot = 0;
        if (inner != 0)
            ((void (WINAPI *)(void *))F3_VT(inner)[2])(inner);
        if (reqA != 0)
            ((void (WINAPI *)(void *))F3_VT(reqA)[2])(reqA);
        if (reqB != 0)
            ((void (WINAPI *)(void *))F3_VT(reqB)[2])(reqB);
        return outSlot;
    }

    if (outRef != 0)
    {
        *(void **)outRef = inner;
        ((void (WINAPI *)(void *))F3_VT(inner)[1])(inner);
    }
    else
    {
        void *mgr = 0;
        GetRequestManagerSlot(&mgr);
        int r = ((MgrAddFn)F3_VT(mgr)[3])(mgr, inner);
        ((void (WINAPI *)(void *))F3_VT(mgr)[2])(mgr);
        if (r < 0)
        {
            *(int *)reqB = 0;
            if (inner != 0)
                ((void (WINAPI *)(void *))F3_VT(inner)[2])(inner);
            ((void (WINAPI *)(void *))F3_VT(held)[2])(held);
            if (reqA != 0)
                ((void (WINAPI *)(void *))F3_VT(reqA)[2])(reqA);
            if (reqB != 0)
                ((void (WINAPI *)(void *))F3_VT(reqB)[2])(reqB);
            return outSlot;
        }
    }

    *(void **)outSlot = held;
    ((void (WINAPI *)(void *))F3_VT(held)[1])(held);       // AddRef
    if (inner != 0)
        ((void (WINAPI *)(void *))F3_VT(inner)[2])(inner);
    ((void (WINAPI *)(void *))F3_VT(held)[2])(held);
    if (reqA != 0)
        ((void (WINAPI *)(void *))F3_VT(reqA)[2])(reqA);
    if (reqB != 0)
        ((void (WINAPI *)(void *))F3_VT(reqB)[2])(reqB);
    return outSlot;
}


//  RiffChunkInit  (sub_1518860, 0x1518860 - 0x1518881)  -- thiscall +
//  `retn 8`: the 20-byte CRIFFChunk slot's init-if-empty (the +0x04 pos /
//  +0x08 size pair both zero): store the position and size, return 1;
//  either word already set -> return 0.  [NOT byte-identical]
//  placement-dependent (the retn-8 shape).
static char RiffChunkInit(void *chunk, int pos, int size)
{
    DWORD *o = (DWORD *)chunk;
    if (o[1] != 0 || o[2] != 0)
        return 0;
    o[1] = (DWORD)pos;
    o[2] = (DWORD)size;
    return 1;
}


//  RiffChunkSetBuffer  (sub_1518A30, 0x1518A30 - 0x1518A64)  -- thiscall
//  + `retn 4`: free the slot's owned buffer (+0x0C, when the +0x10 owned
//  byte is set), store the caller's buffer pointer and clear the owned
//  byte.  The result is discarded by the caller.  [NOT byte-identical]
//  placement-dependent (the LHFree E8 + the retn-4 shape).
static void RiffChunkSetBuffer(void *chunk, void *buf)
{
    char *o = (char *)chunk;
    if (o[0x10] != 0)
    {
        LHFree(*(void **)(o + 0xC));
        o[0x10] = 0;
    }
    *(void **)(o + 0xC) = buf;
    o[0x10] = 0;
}


//  RiffChunkRealloc  (sub_15189F0, 0x15189F0 - 0x1518A2E)  -- thiscall:
//  free the slot's owned buffer (+0x0C, when the +0x10 owned byte is set),
//  null the +0x0C slot, then LHAlloc the +0x08 size again; on success
//  store it + set the owned byte and return it, else return 0 (the null
//  size path also returns 0).  [NOT byte-identical] placement-dependent
//  (the LHFree / LHAlloc E8s + the retn shape).
static void *RiffChunkRealloc(void *chunk)
{
    char *o = (char *)chunk;
    if (o[0x10] != 0)
    {
        LHFree(*(void **)(o + 0xC));
        o[0x10] = 0;
    }
    int size = *(int *)(o + 8);
    *(void **)(o + 0xC) = 0;
    if (size != 0)
    {
        void *p = LHAlloc((unsigned int)size);
        if (p != 0)
        {
            *(void **)(o + 0xC) = p;
            o[0x10] = 1;
            return p;
        }
    }
    return 0;
}


//  RiffMetaCopy  (sub_1518AD0, 0x1518AD0 - 0x1518B16)  -- thiscall +
//  `retn 4`: copy the container's +0x4C..+0x74 40-byte meta block (the
//  five qwords) into the caller's out buffer; the +0x4C state word zero
//  -> return 0 without copying.  The CodecXwmaItemCheck caller ignores
//  the result (the out stays uninitialized on the miss, as in the
//  original).  [NOT byte-identical] placement-dependent (the movq block
//  + the retn-4 shape).
static char RiffMetaCopy(void *container, void *out)
{
    char *c = (char *)container;
    if (*(unsigned short *)(c + 0x4C) == 0)
        return 0;
    memcpy(out, c + 0x4C, 40);
    return 1;
}


//  RiffMetaSeek  (sub_1518D20, 0x1518D20 - 0x1518DAA)  -- thiscall +
//  `retn 8`: the meta-block index query.  a2 non-zero: the index array is
//  the +0x74 pointer when the +0x40 flag is set and the +0x34 chunk-slot
//  size (the +0x2C slot's +0x08 word, sub_1518900) is >= 4 (the count =
//  (n + 8) >> 2), else the a3 pointer itself (count = a3 >> 2); walk it
//  from index 2 for the first entry > a2 -- found: *a3 = the entry and
//  the +0x78 word = (idx - 2) * the +0x58 state word; exhausted: +0x78 =
//  0.  a2 zero: +0x78 = 0, *a3 = 0.  Always returns 1.  [NOT
//  byte-identical] placement-dependent (the retn-8 shape + the
//  index walk).
static char RiffMetaSeek(void *container, unsigned int a2, DWORD *a3)
{
    DWORD *c = (DWORD *)container;
    if (a2 != 0)
    {
        DWORD *arr;
        unsigned int count;
        if (c[0x10] != 0)                     // +0x40: the loaded flag
        {
            int n = c[0x0D];                  // +0x34: chunk slot 2's size
            if (n >= 4)
            {
                arr = (DWORD *)c[0x1D];       // +0x74: the index array
                count = (unsigned int)n + 8;
            }
            else
            {
                arr = (DWORD *)a3;
                count = (unsigned int)a3;
            }
        }
        else
        {
            arr = (DWORD *)a3;
            count = (unsigned int)a3;
        }
        count >>= 2;
        int idx = 2;
        int mult = 0;
        if (count > 2)
        {
            while (arr[idx] <= a2)
            {
                if (++idx >= (int)count)
                {
                    c[0x1E] = 0;              // +0x78
                    return 1;
                }
            }
            mult = idx - 2;
            *a3 = arr[idx];
        }
        c[0x1E] = (DWORD)(mult * (int)*(unsigned short *)((BYTE *)c + 0x58));
        return 1;
    }
    c[0x1E] = 0;
    *a3 = 0;
    return 1;
}


//  CodecXwmaRiffParse  (sub_1509DB0, 0x1509DB0 - 0x150A19F)  -- the XWMA
//  item's RIFF parse: thiscall (ecx = the item+0x0C CRIFF container, the
//  item+0x08 codec object on the stack, `retn 4`).  Null / already-loaded
//  (container +0x40 set) -> 0.  NewBasicStream the codec object (the
//  0x10000 width), AddRef it, attach it through the container's vt[2];
//  then read the RIFF header (the FourCC + the payload size, both
//  big-endian-swapped: 'RIFF' -> the +0x44 endianness flag 1, 'RIFX' ->
//  0, else fail), the 4-byte form-type word (the container's vt[3]
//  check) and the first 8-byte chunk header.  Per chunk: Tell the header
//  position, the container's vt[5] yields the chunk kind, the size is
//  swapped when the flag says big-endian; kinds 0..2 init the 20-byte
//  CRIFFChunk slot (container + 4 + kind*20) and -- when the container's
//  vt[6] says data chunk -- fill it: for the CMemoryDevice stream (the
//  codec object's vt[9] result identity check) VfsCreateRequest the
//  (pos, size) range and take the request's vt[5] buffer when non-null,
//  else RiffChunkRealloc + the stream Read of the chunk size (the read
//  clears the seek flag).  The walk continues while pos + size < the RIFF
//  payload end + 8, seeking (stream vt[5], size, 0, 1) past un-read
//  chunks and reading the next 8-byte header each step.  Done: the
//  container's +0x40 slot takes the codec object (VfsEntrySet) and the
//  container's vt[4] finalizes; the result byte is returned (the stream
//  released on every exit).
//  [NOT byte-identical] placement-dependent (the E8 calls, the indirect
//  vtable dispatches, the retn-4 shape).
static char CodecXwmaRiffParse(void *container, void *codecObj)
{
    typedef char (__thiscall *SetStreamFn)(void *, void *);
    typedef char (__thiscall *CheckFormFn)(void *, int);
    typedef int  (__thiscall *ChunkKindFn)(void *, int);
    typedef char (__thiscall *IsDataChunkFn)(void *, int);
    typedef char (__thiscall *ParseFinishFn)(void *);
    typedef int  (__thiscall *StreamReadFn)(void *, void *, int);
    typedef int  (__thiscall *StreamSeekFn)(void *, int, int, int);
    typedef __int64 (__thiscall *StreamTellFn)(void *);
    typedef void * (__thiscall *ReqDataFn)(void *, void *);
    typedef void * (__thiscall *CodecStreamFn)(void *, void *);

    DWORD *c = (DWORD *)container;

    if (codecObj == 0)
        return 0;
    if (c[0x10] != 0)                          // +0x40: the container's entry slot
        return 0;

    void *stream = 0;
    NewBasicStream(&stream, codecObj, 0, 0, 0x10000u);
    if (stream == 0)
        return 0;
    ((void (WINAPI *)(void *))F3_VT(stream)[1])(stream);        // AddRef
    if (!((SetStreamFn)F3_VT(c)[2])(c, stream))                 // vt[2]: attach
    {
        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
        return 0;
    }

    int riffSize = 0;         // the RIFF payload size
    int pos = 0;              // the chunk-header Tell low dword
    int data[2];              // the 8-byte header read buffer
    int formWord = 0;         // the 4-byte form-type read buffer
    int scratch[2];           // the 8-byte vt[5] scratch
    void *desc[2];            // { bufPtr, field } the stream read descriptor
    void *descForm[2];
    void *descBuf[2];

    // 1) the RIFF header: the FourCC + the payload size
    desc[0] = data;
    desc[1] = 0;
    if (((StreamReadFn)F3_VT(stream)[3])(stream, desc, 8) < 0)
    {
        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
        return 0;
    }
    int fourcc = (int)_byteswap_ulong((unsigned int)data[0]);
    if (fourcc == 0x52494646)                   // 'RIFF' -- little-endian payload
        c[0x11] = 1;                            // +0x44: the endianness flag
    else if (fourcc == 0x52494658)              // 'RIFX' -- big-endian payload
        c[0x11] = 0;
    else
    {
        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
        return 0;
    }
    riffSize = (c[0x11] != 1) ? (int)_byteswap_ulong((unsigned int)data[1])
                              : data[1];

    // 2) the 4-byte form-type word + the container's vt[3] check
    formWord = 0;
    descForm[0] = &formWord;
    descForm[1] = 0;
    if (((StreamReadFn)F3_VT(stream)[3])(stream, descForm, 4) < 0)
    {
        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
        return 0;
    }
    if (!((CheckFormFn)F3_VT(c)[3])(c, (int)_byteswap_ulong((unsigned int)formWord)))
    {
        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
        return 0;
    }

    // 3) the first chunk header
    if (((StreamReadFn)F3_VT(stream)[3])(stream, desc, 8) < 0)
        goto riffParseDone;

    // 4) the chunk walk
    while (1)
    {
        pos = (int)((StreamTellFn)F3_VT(stream)[6])(stream);
        int kind = ((ChunkKindFn)F3_VT(c)[5])(c,
                     (int)_byteswap_ulong((unsigned int)data[0]));
        int chunkSize = (c[0x11] != 1) ? (int)_byteswap_ulong((unsigned int)data[1])
                                       : data[1];
        int needSeek = 1;
        if (kind < 3)
        {
            char isData = ((IsDataChunkFn)F3_VT(c)[6])(c, kind);
            void *memDev = 0;
            GetMemoryDeviceSlot(&memDev);
            void *streamOut = 0;
            void *p9 = ((CodecStreamFn)F3_VT(codecObj)[9])(codecObj, &streamOut);
            char isMem = (*(DWORD *)p9 == (DWORD)memDev);
            if (memDev != 0)
                ((void (WINAPI *)(void *))F3_VT(memDev)[2])(memDev);
            if (streamOut != 0)
                ((void (WINAPI *)(void *))F3_VT(streamOut)[2])(streamOut);

            DWORD *slot = (DWORD *)((BYTE *)c + 4 + kind * 20);
            if (!RiffChunkInit(slot, pos, chunkSize))
            {
                ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
                return 0;
            }
            if (isData)
            {
                int haveBuffer = 0;
                if (isMem)
                {
                    __int64 pos64 = ((StreamTellFn)F3_VT(stream)[6])(stream);
                    void *req = 0;
                    VfsCreateRequest(&req, codecObj, (int)pos64,
                                     (int)(pos64 >> 32), chunkSize, 1, 0, 0);
                    if (req != 0)
                    {
                        void *pData = ((ReqDataFn)F3_VT(req)[5])(req, scratch);
                        if (*(DWORD *)pData != 0)
                        {
                            RiffChunkSetBuffer(slot, *(void **)pData);
                            haveBuffer = 1;
                        }
                        ((void (WINAPI *)(void *))F3_VT(req)[2])(req);
                    }
                }
                if (!haveBuffer)
                {
                    void *buf = RiffChunkRealloc(slot);
                    if (buf == 0)
                    {
                        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
                        return 0;
                    }
                    descBuf[0] = buf;
                    descBuf[1] = 0;
                    if (((StreamReadFn)F3_VT(stream)[3])(stream, descBuf, chunkSize) < 0)
                    {
                        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
                        return 0;
                    }
                    needSeek = 0;
                }
            }
        }

        // the walk-continuation check: past the RIFF payload end -> done
        if ((unsigned int)(chunkSize + pos) >= (unsigned int)riffSize + 8u)
            goto riffParseDone;
        if (needSeek)
        {
            if (((StreamSeekFn)F3_VT(stream)[5])(stream, chunkSize, 0, 1) < 0)
            {
                ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
                return 0;
            }
        }
        if (((StreamReadFn)F3_VT(stream)[3])(stream, desc, 8) < 0)
            goto riffParseDone;
    }

riffParseDone:
    VfsEntrySet((void **)&c[0x10], codecObj);
    char result = ((ParseFinishFn)F3_VT(c)[4])(c);
    ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
    return result;
}


//  CodecXwmaItemCheck  (0x150ADB0 - 0x150AE86)  -- the XWMA item check
//  behind the worker callback: thiscall (ecx = the item).  The deep
//  chain: CodecXwmaRiffParse (the item+0x0C container / the item+0x08
//  codec object) -- a miss fails the check; RiffMetaCopy the container's
//  +0x4C 40-byte meta block (the result ignored, as in the original); the
//  item's codec-object vt[9] stream result compared against the
//  CMemoryDevice singleton (GetMemoryDeviceSlot) -- the bool written to
//  item+0x8C, the optional stream out and the singleton released; then
//  -- only when the meta block's state word (the copy's +0x02, i.e. the
//  item+0x5A word) is 1, 2 or 6 -- the RiffMetaSeek query (container,
//  0, &out) runs and its result (always 1 on that path) decides the
//  check.  [NOT byte-identical] placement-dependent (the E8 calls + the
//  indirect vtable dispatches + the security-cookie frame).
static int CodecXwmaItemCheck(int obj)
{
    typedef void * (__thiscall *CodecStreamFn)(void *, void *);

    char *item = (char *)obj;
    void *container = item + 12;
    void *codecObj = *(void **)(item + 8);

    if (!CodecXwmaRiffParse(container, codecObj))
        return 0;

    int meta[10];                                   // the 40-byte meta block
    RiffMetaCopy(container, meta);                  // the result is ignored

    void *memDev = 0;
    GetMemoryDeviceSlot(&memDev);
    void *streamOut = 0;
    void *p9 = ((CodecStreamFn)F3_VT(codecObj)[9])(codecObj, &streamOut);
    *(BYTE *)(item + 0x8C) = (*(DWORD *)p9 == (DWORD)memDev);
    if (streamOut != 0)
        ((void (WINAPI *)(void *))F3_VT(streamOut)[2])(streamOut);
    if (memDev != 0)
        ((void (WINAPI *)(void *))F3_VT(memDev)[2])(memDev);

    unsigned int state = *(unsigned short *)((char *)meta + 2);
    if (state != 1 && state != 2 && state != 6)
        return 0;

    DWORD query = 0;
    return RiffMetaSeek(container, 0, &query) != 0;
}


//  CodecXwmaWorkerCallback  (0x150B110 - 0x150B14F)  -- the XWMA audio-queue
//  worker callback (the pair's [1] fn slot at 0x1D80B70, registered in worker
//  slot 6 by VfsAllocCodecXwmaComponent): drain the XWMA audio queue (the
//  0x20-byte control block at 0x1DDCE88) -- for each popped item whose word at
//  +0x08 is non-zero, write 2 - (CodecXwmaItemCheck(item) != 0) to [item + 0x90]
//  (i.e. 2 when the check fails, 1 when it succeeds); then pop the next item
//  and repeat until the queue drains.  Returns 0.
static int CodecXwmaWorkerCallback(void)
{
    int item = AudioQueuePop(&g_dword_1DDCE88);  // 0x5BC1C0
    while (item != 0)
    {
        if (*(DWORD *)((char *)item + 8) != 0)
            *(DWORD *)((char *)item + 0x90) = (DWORD)(2 - (CodecXwmaItemCheck(item) != 0));
        item = AudioQueuePop(&g_dword_1DDCE88);
    }
    return 0;
}


//  VfsAllocCodecXwmaComponent  (0x150AFF0)  -- the sub_150AFF0 body: LHAlloc(4),
//  store the XWMA class's vftable; nullptr on allocation failure.  On the first
//  call (the refcount at dword_1DDCE7C == 0 and the flag at byte_1DDCE78 == 0)
//  the XWMA worker callback is registered as well: the CodecXwmaWorkerCallback
//  pointer (sub_150B110) is stored at dword_1D80B70 -- the pair's [1] word at
//  0x1D80B70 -- and the static {vtable, callback} pair at off_1D80B6C is handed
//  to VfsWorkerCallbackRegister(pair, 6); the refcount is then bumped and the
//  flag set.  On a repeat call only the refcount is bumped.
static void *VfsAllocCodecXwmaComponent(void)
{
    void *p = LHAlloc(4);
    if (p == 0)
        return 0;
    *(DWORD *)p = kVfsCodecXwmaVftable;
    if (g_dword_1DDCE7C == 0 && g_byte_1DDCE78 == 0) {
        g_dword_1D80B70 = (DWORD)CodecXwmaWorkerCallback;  // the sub_150B110 callback pointer
        g_off_1D80B6C[1] = g_dword_1D80B70;                 // the pair's fn slot (same memory in the original)
        VfsWorkerCallbackRegister(g_off_1D80B6C, 6);  // 0x1476D00
        g_dword_1DDCE7C += 1;
        g_byte_1DDCE78 = 1;
    } else {
        g_dword_1DDCE7C += 1;
    }
    return p;
}


//  VfsRegisterCodecComponent  (0x147E880)  -- the thiscall registration helper:
//  build the 20-byte codec registration block (only once -- the lazy init in
//  dword_1DDCCD4) and, for a non-null component, register it into the block.
//  The block: [0] the CBase<ICodec,...> vftable (overwritten with the CMap
//  vftable below), [8] the Intrusive::CBase vftable, [12..20] the two-node
//  intrusive CMap base via CMapBaseCtor (0x150C5A0), [0] overwritten with the
//  Allocated::CMap vftable, and the block stored in dword_1DDCCD4.  [NOT
//  byte-identical] placement-dependent (the relative LHAlloc call and the
//  thiscall registration call) and refs the original high-VA codec vftables.
//  The deep leaves -- the component's vtable[0] virtual dispatch (the original
//  high-VA codec vftable), the sub_150BD30 intrusive-map search (its
//  ClearNodeWords/sub_150C060 chain) and the sub_147EEF0 node registration
//  (LHAlloc(0x18) + set [node+0x14] = component + the sub_150C060 insert) --
//  are documented no-op stubs in this build, exactly like the deep leaves of
//  RegisterVfsGroup1/2.  This build returns 0 for a null component; the PCM /
//  XWMA / Crescendo results of the first two calls are discarded by the
//  caller, so its observable effect is the 20-byte block + the XWMA
//  callback-registration side effects.
static int VfsRegisterCodecComponent(void *component)
{
    if (g_dword_1DDCCD4 == 0) {
        DWORD block = (DWORD)LHAlloc(20);   // 20-byte codec registration block
        if (block != 0) {
            DWORD *b = (DWORD *)block;
            b[0] = kVfsCodecCBaseVftable;
            b[1] = 0;                              // [+4]: never written in the original; zeroed here
            b[2] = kVfsCodecIntrusiveCBaseVftable;
            CMapBaseCtor((void *)(block + 12));    // 0x150C5A0
            b[0] = kVfsCodecAllocatedCMapVftable;  // overwrite the temp CBase vftable
            g_dword_1DDCCD4 = block;
        } else {
            g_dword_1DDCCD4 = 0;
        }
    }
    (void)g_dword_1DDCCD4;
    if (component == 0)
        return 0;
    // deep leaves stubbed (see the header comment): the PCM/XWMA/Crescendo
    // components are never actually spliced into the map and the component is
    // never registered -- the original returns 1 after the deep leaves.
    return 1;
}


//  RegisterVfsGroup4  (0x146F250 - 0x146F279)  -- allocate the three audio
//  codec components (PCM / XWMA / Crescendo) and register each into the VFS
//  codec registration block through VfsRegisterCodecComponent.  cdecl, no
//  args, returning the last registration's result (the original returns the
//  final sub_147E880's result).  [NOT byte-identical] placement-dependent (the
//  three relative E8 alloc calls and the thiscall registration call) and refs
//  the original high-VA component vftables.
static int RegisterVfsGroup4(void)
{
    int result;
    void *pcm = VfsAllocCodecComponent(kVfsCodecPcmVftable);        // 0x150B6B0
    VfsRegisterCodecComponent(pcm);                                 // 0x147E880
    void *xwma = VfsAllocCodecXwmaComponent();                      // 0x150AFF0
    VfsRegisterCodecComponent(xwma);                                // 0x147E880
    void *crescendo = VfsAllocCodecComponent(kVfsCodecCrescendoVftable);  // 0x15094F0
    result = VfsRegisterCodecComponent(crescendo);                  // 0x147E880
    return result;
}



// CreateVirtualFilesystem  (0x145DD80 - 0x145DECE)  -- see the header above.
extern int CreateVirtualFilesystem(void *descIn)
{
    DWORD *desc = (DWORD *)descIn;
    DWORD vfsObj = 0;   // the BYREF slot the original seeds from ECX
    if (g_byte_1DDC7E0 != 0)
        return 0;
    if (g_ppv_1DDC7E8 == 0) {
        CoInitializeEx(NULL, 0);   // COINIT_APARTMENTTHREADED
        CoCreateInstance(g_rclsid_1D6A6F0, NULL, 0x17,
            g_riid_1D6A700, &g_ppv_1DDC7E8);   // dwClsContext 0x17 (original)
        if (g_ppv_1DDC7E8 != 0) {
            void **vt = (void **)(*(void **)g_ppv_1DDC7E8);
            ((void (WINAPI *)(void *, unsigned, unsigned, void *))vt[4])(
                g_ppv_1DDC7E8, 0, 0, g_unk_1DDC7EC);
            ((void (WINAPI *)(void *, void *))vt[6])(
                g_ppv_1DDC7E8, &g_off_1D6A768);
        }
    }
    if (desc[0] != 0) {
        if (desc[1] == 0) desc[1] = 1;
        if (desc[2] >= 0x20u) desc[2] = 31;
        VfsDescAssign(g_dword_1D6A720, desc);
        CreateFallbackVfs(&vfsObj, g_dword_1D6A720[0]);
        if (vfsObj != 0) F3CallVtable((void *)vfsObj, 1);
        if (g_dword_1DDC7F4 != 0) F3CallVtable((void *)g_dword_1DDC7F4, 2);
        g_dword_1DDC7F4 = vfsObj;
        if (vfsObj != 0) F3CallVtable((void *)vfsObj, 2);
        int result = InitVirtualFileSystem(desc);
        if (result != 0) {
            void *mem = LHAlloc(4);
            DWORD obj = (mem != 0) ? (DWORD)VfsRefCountCtor(mem) : 0;
            g_dword_1DDC7E4 = obj;
            RegisterVfsGroup1(g_dword_1DDC7E4);
            RegisterVfsGroup2(g_dword_1DDC7E4);
            RegisterVfsGroup3();
            RegisterVfsGroup4();
            g_byte_1DDC7E0 = 1;
            return 1;
        }
        return result;
    } else {
        SetSaveGamePath(&g_dword_1DDC7F0, "Virtual filesystem can not be null");
        return 0;
    }
}


// ============================================================
//  ManagerListCtor  (0x55B4F0 - 0x55B53A)  -- initialize the manager's
//  head node list (the 144-byte manager object built by CreateHeapManager)
//
//  void *ManagerListCtor(void *obj)   -- usercall: the object comes in ESI
//
//  +0x00 heap node: LHAlloc(4), *node = obj (0 on allocation failure);
//  +0x14 head: LHAlloc(12), head[0] = head[1] = head (self-linked empty
//  list); +0x18 count 0; +0x28 / +0x2C 0. Returns obj.
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc).
extern void *ManagerListCtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    void *node = LHAlloc(4);
    if (node != 0)
        *(void **)node = obj;
    o[0x00 / 4] = (DWORD)node;   // the heap node (0 on failure)
    void *head = LHAlloc(12);
    if (head != 0)
        *(void **)head = head;
    if (head != 0)
        *(void **)((char *)head + 4) = head;
    o[0x14 / 4] = (DWORD)head;
    o[0x18 / 4] = 0;
    o[0x28 / 4] = 0;
    o[0x2C / 4] = 0;
    return obj;
}
