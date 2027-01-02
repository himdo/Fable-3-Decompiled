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


static int CLoadMasteringProfilesSize(void) { return 8; }     // sub_14623C0 / sub_14623E0

static int CLoadMasteringProfilesExec(void *path)             // sub_1460510 / sub_1460520 (stub)
{ (void)path; return 0; }

static const void *kCLoadMasteringProfilesVftable[] = {
    (const void *)CLoadMasteringProfilesDtor,   // 0x1463730
    (const void *)CLoadMasteringProfilesSize,   // 0x14623C0
    (const void *)CLoadMasteringProfilesExec,   // 0x1460510
    (const void *)0x01C41624                     // rdata entry, original VA
};


static int StageLoadMasteringProfiles(const char *source)
{
    DWORD *obj = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDC830, 1);
    if (obj != 0) {
        obj[0] = (DWORD)kCLoadMasteringProfilesVftable;
        InitSharedSlot((F3SharedBuffer **)(obj + 1));
        SetSaveGamePath((F3SharedBuffer **)(obj + 1), source);
        return VfsAllocCacheFinalize(g_unk_1DDC830);
    }
    return 0;
}


//  LoadMasteringProfiles  (0x145D870 - 0x145D88B)  -- the NLHAudio::
//  NFramework::NComms::LoadMasteringProfiles(char const*) stdcall wrapper
//  (the ECX the caller stages is ignored):
//
//  int LoadMasteringProfiles(const char *source)   -- stdcall, retn 4
//
//  Publish the profile path into the global slot (dword_1DDC818) via
//  SetSaveGamePath, then stage the loader command
//  (StageLoadMasteringProfiles) and return its result.  Sole caller:
//  LoadAudioMasteringProfiles (sub_18FA3F0).
//  [NOT byte-identical] placement-dependent (relative calls to
//  SetSaveGamePath / StageLoadMasteringProfiles) and refs the high-VA global
//  g_dword_1DDC818 (0x01DDC818).
static int LoadMasteringProfiles(const char *source)
{
    SetSaveGamePath(&g_dword_1DDC818, source);
    return StageLoadMasteringProfiles(source);
}


// ============================================================
//  LoadAudioMasteringProfiles  (0x18FA3F0 - 0x18FA42D)  -- load the audio
//  mastering profiles from "audio/profiles.amp"
//
//  int LoadAudioMasteringProfiles(void)   -- cdecl (plain retn)
//
//  The compiler-generated empty local (the identity ctor sub_145D7C0
//  `mov eax, ecx; retn` + the nullsub_124 `retn` dtor on a 1-byte stack
//  object) is side-effect free and omitted, as is the __security_cookie
//  frame check.  Sets the profile path (the global slot g_dword_1DDC818)
//  and stages the CLoadMasteringProfiles ICommand into the audio-comms
//  allocation pool (LoadMasteringProfiles, sub_145D870), with the literal
//  "audio/profiles.amp" (0x01BD359C); returns its result (0 while the pool
//  is uninitialised).  Callers: RunFrontEnd (0x61D422 -- right after the
//  Havok aligned-alloc/free thunks are stored in off_1D8C850 / off_1D8C854)
//  and the vtable thunk 0x619B00 (both discard the value); replaces the
//  sub_18FA3F0 no-op stub in RunFrontEnd.
//  [NOT byte-identical] placement-dependent (relative calls to
//  LoadMasteringProfiles + the __security_check_cookie IAT slot) and refs
//  the high-VA "audio/profiles.amp" string (0x01BD359C) at its original
//  address.
// ============================================================
extern int LoadAudioMasteringProfiles(void)
{
    return LoadMasteringProfiles("audio/profiles.amp");
}


// ============================================================
//  CApplyMasteringProfile / StageApplyMasteringProfile / ApplyMasteringProfile /
//  LoadApplyMasteringProfile  (0x18FB930 - 0x18FB9AC frontend, 0x145D890 stdcall
//  wrapper, 0x14611F0 staging, 0x1473AB0 slot-string hash, 0x1B6F8E0 vftable)
//
//  The CApplyMasteringProfile lambda class is the sibling of the CLoadMasteringProfiles
//  one (0x14611B0): the NLHAudio::NFramework::NComms::ApplyMasteringProfile
//  (char const *) lambda builds an 8-byte ICommand {vtable, 4-byte payload} instead
//  of the 8-byte {vtable, path slot} of CLoadMasteringProfiles.  The payload is the
//  FNV hash (seed 0x811C9DC5, prime 0x01000193) of the source string -- computed in
//  this build as the seed only, because the compiler-generated identity
//  copy-then-release dance inside the hash helper nulls the temp slot before the
//  hash loop (the slot is nulled and re-released on the empty string), so the
//  loop is dead and the seed is the only value the function can return.
static void *CApplyMasteringProfileDtor(void *obj, int free)
{
    *(DWORD *)obj = 0x01B6F458;   // &NLHAudio::NThreading::ICommand::`vftable' (original VA)
    if (free & 1)
        LHFree(obj);
    return obj;
}

static int CApplyMasteringProfileSize(void) { return 8; }      // sub_14623E0

static int CApplyMasteringProfileExec(void *path)              // sub_1460520 (stub)
{ (void)path; return 0; }

static const void *kCApplyMasteringProfileVftable[] = {
    (const void *)CApplyMasteringProfileDtor,   // 0x1463760
    (const void *)CApplyMasteringProfileSize,   // 0x14623E0
    (const void *)CApplyMasteringProfileExec,   // 0x1460520
    (const void *)0x01C41674                     // rdata entry, original VA
};


//  HashSlotContent  (0x1473AB0 - 0x1473AF3)  -- the slot-string FNV hash
//  [NOT byte-identical] placement-dependent (relative calls to the identity
//  RefSharedSlot / GetSlotString / ReleaseSharedSlot callees).
//
//  int HashSlotContent(F3SharedBuffer **slot)   -- this: the slot to hash
//
//  The compiler-generated identity copy-then-release dance nulls the temp
//  slot and takes a live-slot reference; the toupper pass and the hash loop
//  are dead (the temp slot holds no block), so the function always returns
//  the FNV seed (0x811C9DC5).  The temp slot is released afterwards (the
//  live-slot count is dropped), balancing the +1 above.
// ============================================================
static int HashSlotContent(F3SharedBuffer **slot)
{
    F3SharedBuffer *v5 = (F3SharedBuffer *)slot;   // v5 = this: the slot pointer
    RefSharedSlot(&v5, &v5);                        // identity copy: null the temp slot, +1 g_Addend
    int hash = (int)0x811C9DC5u;                    // the loop is dead (the slot holds no block)
    (void)GetSlotString(&v5);                       // the dead-path empty-string read
    ReleaseSharedSlot(&v5);                         // drop the counter (the slot is null, no free)
    return hash;
}


//  StageApplyMasteringProfile  (0x14611F0 - 0x146122F)  -- stage the 8-byte
//  CApplyMasteringProfile ICommand into the main (80/4096) allocation cache
//  (g_unk_1DDC830, built by InitVirtualFileSystem, never reached here).
//
//  void StageApplyMasteringProfile(const char *source)   -- cdecl
//
//  On success, install the CApplyMasteringProfile vtable, assign the source
//  into a temp slot, store the slot-string hash as the +4 payload, release the
//  temp slot and finalize the cache.
//  [NOT byte-identical] placement-dependent (relative calls to the pool / slot
//  callees) and refs the high-VA global g_unk_1DDC830 (0x01DDC830) and the
//  CApplyMasteringProfile vtable at its original VA (0x01B6F8E0).
static void StageApplyMasteringProfile(const char *source)
{
    F3SharedBuffer *v2 = 0;
    DWORD *obj = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDC830, 1);
    if (obj != 0) {
        obj[0] = (DWORD)kCApplyMasteringProfileVftable;
        SetSharedSlot(&v2, source, -1);
        obj[1] = (DWORD)HashSlotContent(&v2);
        ReleaseSharedSlot(&v2);
        VfsAllocCacheFinalize(g_unk_1DDC830);
    }
}


//  ApplyMasteringProfile  (0x145D890 - 0x145D8C9)  -- the NLHAudio::
//  NFramework::NComms::ApplyMasteringProfile(char const*) stdcall wrapper
//  (the ECX the caller stages is ignored):
//
//  void ApplyMasteringProfile(F3SharedBuffer **dstSlot, const char *source, int a3)
//
//  Register the global GAME-path slot's block into the caller's temp slot
//  (RefSharedSlot, 0x1A012C0), stage the ApplyMasteringProfile command
//  (StageApplyMasteringProfile, 0x14611F0), and -- when a3 != 0 -- publish the
//  source path into the global slot (dword_1DDC81C) via SetSaveGamePath
//  (0x1A019B0).  Callers: LoadApplyMasteringProfile (sub_18FB930) and
//  HeapManagerNamedSlotAcquire (sub_18FAAF0, gamemain_gui.cpp -- it exports
//  this wrapper for that caller).
//  [NOT byte-identical] placement-dependent (relative calls to the slot / pool
//  / SetSaveGamePath callees) and refs the high-VA global g_dword_1DDC81C
//  (0x01DDC81C).
extern void ApplyMasteringProfile(F3SharedBuffer **dstSlot, const char *source, int a3)
{
    RefSharedSlot(dstSlot, &g_dword_1DDC81C);
    StageApplyMasteringProfile(source);
    if (a3 != 0)
        SetSaveGamePath(&g_dword_1DDC81C, source);
}


// ============================================================
//  LoadApplyMasteringProfile  (0x18FB930 - 0x18FB9AC)  -- load the GAME
//  mastering profile from "GAME"
//
//  int LoadApplyMasteringProfile(void)   -- cdecl (plain retn)
//
//  The compiler-generated empty local (the identity ctor sub_145D7C0 + the nullsub_124
//  `retn` dtor on a 1-byte stack object) is side-effect free and omitted, as is the
//  __security_cookie frame check.  Copies the global GAME-path slot's block into a
//  local slot (RefSharedSlot), stages the CApplyMasteringProfile ICommand into the
//  audio-comms allocation pool (ApplyMasteringProfile, sub_145D890), with the literal
//  "GAME" (0x01BD35B0), then sets the global slot (dword_1DDC81C) to the new path and
//  releases the copied block: decrements its refcount and frees it on zero.  Returns
//  the live-slot count after the final g_Addend decrement (the original returns the
//  InterlockedDecrement result through the nullsub_124 `retn` dtor).
//  Callers: RunFrontEnd (0x61D701 -- right after the nullsub_29 atexit pair) and the
//  vtable thunk 0x619B10 (both discard the value); replaces the sub_18FB930 no-op
//  stub in RunFrontEnd.
//  [NOT byte-identical] placement-dependent (relative calls to the slot / pool
//  callees + the __security_check_cookie IAT slot) and refs the high-VA "GAME"
//  string (0x01BD35B0) at its original address and the GAME path slot dword_1DDC81C.
// ============================================================
extern int LoadApplyMasteringProfile(void)
{
    F3SharedBuffer *v1 = 0;

    ApplyMasteringProfile(&v1, "GAME", 1);

    if (v1 != 0)
    {
        if (InterlockedDecrement(&v1->refcount) <= 0 && v1 != 0)
            SharedBufferFree(v1);
        v1 = 0;
    }
    return (int)InterlockedDecrement(&g_Addend);
}

//  0x619990 (the Havok aligned-allocate thunk) and 0x6199A0 (the aligned-
//  free thunk) are now the real JmpLHAllocAligned / JmpLHFreeAligned in
//  common/common.cpp.

//  WaitForEvent  (0x18C4560 - 0x18C45B3)  -- block on the event stored in
//  the frontend object (handle at obj+0x80; sibling SetFrontendEvent does
//  SetEvent on the same slot, EventStringClose does CloseHandle). Wraps
//  WaitForSingleObjectEx(hEvent, dwMilliseconds, bAlertable != 0) and maps
//  the wait status: 0 = WAIT_TIMEOUT (0x102), 1 = 0xC0, 2 = WAIT_OBJECT_0 /
//  WAIT_ABANDONED, and the raw bAlertable argument otherwise.
//  [NOT byte-identical] the original calls the WaitForSingleObjectEx IAT slot
//  at its original high VA (call ds:__imp_WaitForSingleObjectEx, 0x01ADC52F).
extern int WaitForEvent(void *obj, int dwMilliseconds, int bAlertable)
{
    HANDLE hEvent = *(HANDLE *)((char *)obj + 0x80);
    DWORD  status = WaitForSingleObjectEx(hEvent, (DWORD)dwMilliseconds,
                                          (BOOL)(bAlertable != 0));
    if (status > 0xC0) {
        if (status == WAIT_TIMEOUT)
            return 0;
    }
    else {
        if (status == 0xC0)
            return 1;
        if (status == WAIT_OBJECT_0 || status == WAIT_ABANDONED)
            return 2;
    }
    return bAlertable;
}

//  SetFrontendEvent  (0x18C4540 - 0x18C454E)  -- thiscall sibling of
//  WaitForEvent: signal the event stored at obj+0x80 of the frontend object
//  (the EventObjCtor (0x18C46E0) constructor's CreateEventA handle; 0 in this
//  build, so
//  SetEvent fails quietly).  The tail jump of RunGameLoop (0x619D70) lands
//  here with the frontend object (dword_1DBD9E8) in ECX.  [NOT byte-
//  identical] the original calls the SetEvent IAT slot at its original high
//  VA (call ds:__imp_SetEvent, 0x01AD5xxx).
extern BOOL SetFrontendEvent(void *obj)
{
    return SetEvent(*(HANDLE *)((char *)obj + 0x80));
}

// 0x18FA3E0 / 0x18FA3D0: the heap-manager getters. The original sub_18FA3E0
// takes no argument (callers push a value on the stack for a later stdcall
// call, which the decompiler mis-attributes to it): it returns the 144-byte
// manager object (dword_2075ED8), built by CreateHeapManager (0x18FBD00).
// sub_18FA3D0 is the thiscall `mov eax, [ecx+1Ch]; retn` getter for the
// manager's +0x1C slot (the 1-byte sound-system object), declared as a plain
// free function here. [NOT byte-identical] both ref the high-VA manager
// global (0x02075ED8).
void *GetHeapManager(void) { return g_dword_2075ED8; }

void *GetHeapManagerSlot1C(void *hm) { printf("TRACE GetHeapManagerSlot1C(hm=%p)\n", hm); return *(void **)((char *)hm + 0x1C); }

// 0x145D7B0  (0x145D7B0 - 0x145D7BC)  -- SetSoundHWND: __stdcall with one
// pushed int: store the window handle into dword_1DDC934 and return it.
//  [NOT byte-identical] refs the high-VA global dword_1DDC934 (0x01DDC934).
//  The original 12 bytes:
//    8B 44 24 04    mov eax, [esp+arg_0]
//    A3 34 C9 DD 01 mov dword_1DDC934, eax
//    C2 04 00       retn 4
// dword_1DDC934 is the HWND the lazy DirectSound8 init (sub_146D480, which
// reads it at 0x146D4A5) passes to SetCooperativeLevel (dwLevel = 2,
// DSSCL_NORMAL). The only caller is RunFrontEnd (0x61D47B).
static DWORD g_dword_1DDC934 = 0;   // 0x1DDC934: DirectSound SetCooperativeLevel window handle

extern int __stdcall SetSoundHWND(int hwnd)
{
    g_dword_1DDC934 = (DWORD)hwnd;
    return (int)g_dword_1DDC934;
}

// CNetVoiceManagerInit (sub_741E50 - 0x741F1B) is the CNetVoiceManager's voice
// bring-up (XNotifyCreateListener + XHVCreateEngine + the 4-user voice enable/
// reset pass); it is implemented in netinit.cpp and called from the frontend
// below as CNetVoiceManagerInit(CNetManagerGetVoiceManager(GetNetManager())).

// Worker callback functions the frontend installs (their addresses are stored
// in the worker at +0x25C/+0x260/+0x264/+0x268 by the sub_18F6Cxx setters).
// PauseGameOnVMState  (0x61A330 - 0x61A407)
// -- the VM-state-driven worker callback (registered by RunFrontEnd on the
// worker at +0x25C via SetPauseGameOnVMState).  Reads the VM core's state byte (0x674320);
// while the VM reports something active, dispatches the entity's vtable[1] step.
// On the pause-worthy result (10) — or, when the result is not 2 and the
// one-shot release flag is clear, releases the previous pause-debug instance
// (LHAlloc(0x44) + the +0x40/+0x41/+0x59 setup) and then runs the pause
// sequence.  The pause sequence (shared by both) re-reads the net manager
// twice, sends the pause packet through SendPauseGamePacket(v, 1, 1) and tail-calls
// sub_685520 with the +0x10 sub-object.  Returns the send's result; returns
// the raw state byte when the VM reports nothing.  Calls that are no-ops in
// this build (the worker callback is stored at +0x25C via SetPauseGameOnVMState
// but never invoked: the worker's pump loop does not read the slot).  Calls
// that are no-ops in this build are left as documented stubs.
//   [NOT byte-identical] refs the high-VA globals g_dword_1DBDD4C (via
// KoreGetVMCore) + byte_1DBD9E1 (0x1DBD9E1, kept static here) and ~13
// unimplemented engine callees (marked [STUB] below); placement-dependent
// (relative E8 calls throughout).
extern BYTE g_byte_1DBD9E1 = 0;   // 0x1DBD9E1: the one-shot pause release flag


// sub_674320 (0x674320 - 0x674336) -- reads the VM core's state byte:
// *(VMCore + 0x0C -> +0xC2); 0 when there is no live VM.
extern int VMStateByte(void)
{
    int core = KoreGetVMCore();
    if (core == 0)
        return 0;
    return (int)(signed char)*(unsigned char *)(*(DWORD *)(core + 0x0C) + 0xC2);
}


// sub_673F70 (0x673F70 - 0x673F77) -- the entity address read: *(VMCore+0x0C)+0x30.
extern int VMEntityOfCore(int core)
{
    return (int)*(DWORD *)(*(DWORD *)(core + 0x0C) + 0x30);
}


// sub_6E2BB0 (0x6E2BB0 - 0x6E2BF2) -- EntitySubObject (thiscall, plain retn):
// the entity sub-object build/validate.  Reads *(this + 4) as the sub-object
// pointer, validates it, then returns the live value at *(v4 + 0x8) of the
// sub-object it produced.  [NOT byte-identical] placement-dependent (relative
// E8 calls to __invalid_parameter_noinfo) so C++ reimplementation.
//
// The body (three invalid-parameter checks, each reports via F3InvalidParam and
// continues):
//   v1 = this->+4;  v2 = *v1;
//   if (v2 == 0) -> invalid-parameter (the original is noreturn here; this build
//                  reports and returns 0 so we do not wild-read below)
//   v3 = *(v1 + 0x14);  v4 = *(v3 + 4);
//   v5 = *v2;  if (v4 == *(v5 + 0x14)) -> invalid-parameter
//   v2 = *v2;  if (v4 == *(v2 + 0x14)) -> invalid-parameter (identical check to
//                  the previous one: the re-deref yields the same value)
//   return *(v4 + 0x8);
extern int EntitySubObject(void *obj)
{
    DWORD v1 = ((DWORD *)obj)[1];       // this + 4
    DWORD v2 = *(DWORD *)v1;            // *v1 (ESI = the sub-object pointer)
    if (v2 == 0)
    {
        F3InvalidParam();
        return 0;                      // original: __invalid_parameter_noinfo (no return)
    }
    DWORD v3 = *(DWORD *)(v1 + 0x14);  // *(v1 + 0x14) (EDI = the guard word)
    DWORD v4 = *(DWORD *)(v3 + 4);     // v4 = *(v3 + 4)
    DWORD v5 = *(DWORD *)v2;           // EAX = *v2 (ESI != 0 here)
    if (v4 == *(DWORD *)(v5 + 0x14))
        F3InvalidParam();
    v2 = *(DWORD *)v2;                  // re-deref (ESI = *ESI)
    if (v4 == *(DWORD *)(v2 + 0x14))
        F3InvalidParam();
    return *(DWORD *)(v4 + 8);
}


// ===============================================================
//  PauseDebugInstance -- the one-time pause-debug instance
//  (unk_1DBE300, 0x1DBE300..0x1DBE3A8).  [NOT byte-identical] refs the
//  high-VA globals (unk_1DBE300 / dword_1DBE3A8) and the relative E8 calls
//  (InitSharedSlot / InitSharedSlotWide / LHAlloc / the CRT
//  InitializeCriticalSection / GetNetManager / PauseDebugRegisterPacket).
//
//  The pause-debug instance is a 0xA8-byte object, built on first use by
//  GetPauseDebugInstance: two -1 owner words, the shared slot
//  at +0x08, the wide slot at +0x50, the critical section at +0x34, the 1.0f
//  floats at +0x5C / +0x60, the byte flags at +0x54..+0x5A, the linked
//  owner block at +0x68 (a 4-byte owner block holding &obj+0x68, plus a 24-byte
//  self-linked sentinel block at +0x7C), the CNetPacketCallback DNameNode
//  base at +0x88, and the +0x90 self back-pointer -- plus the two packet
//  registrations (519 / 520) on the net manager's packet manager.
// ===============================================================
extern BYTE g_unk_1DBE300[0xA8] = { 0 };   // 0x1DBE300: pause-debug instance
