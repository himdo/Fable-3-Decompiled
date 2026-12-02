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


// Placeholder vtable for the stub-constructed NUI::CGUI member (the engine's
// +0xB8 object).  The original ctor stores the real NUI::CGUI vtable
// (??_7CGUI@NUI@@6B@, 0x1AF2058, five dwords followed by the "GUI" Source
// string at 0x1AF206C):
//   slot 0: sub_6B6970 (0x6B6970) -- the release dispatcher (thiscall: the
//     teardown helper sub_6AFB80, then LHFree(obj) when free-it & 1)
//   slot 1: sub_6AE100 (0x6AE100) -- the activate dispatch RebuildGuiObject
//     tail-calls
//   slot 2: sub_6AF3F0 (0x6AF3F0) -- the big frame update (the ~90-call VM /
//     packet-callback chain)
//   slot 3: sub_6ADF50 (0x6ADF50) -- the per-frame tick/update
//   slot 4: sub_6AFC90 (0x6AFC90) -- the shutdown dispatch RebuildGuiObject
//     runs on the old object (the +0x68 / +0x64 / +0x18 / +0x1C / +0x08
//     chains + the +0x58 InterlockedDecrement release, then the sub_6ADDF0
//     tail-call)
// None of the five real slots is implemented in this build (their chains are
// dozens of unimplemented helpers), so every slot is a callable no-op; the
// array is 5-wide (matching the real 20-byte vtable) so the vt[4] shutdown
// dispatch in RebuildGuiObject stays in bounds.  Slot 0 is deliberately the
// F3StubRelease no-op so the release dispatches (RunFrontEnd's old-value
// frees and CGameEngineDestroy's slot-0 release of this member) do not
// dispatch through unconstructed memory.
static int F3StubInt(void *obj) { (void)obj; return 0; }

static void *g_CGuiVtable[5] = { (void *)F3StubRelease, (void *)F3StubInt, (void *)F3StubInt,
                                (void *)F3StubInt, (void *)F3StubInt };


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
static DWORD g_dword_1DC2558 = 0;   // 0x1DC2558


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
//  object: zero the +0x08..+0x73 fields, store the placeholder vtable, the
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

    // The vtable (5-slot placeholder - the real NUI::CGUI vtable 0x1AF2058 is unimplemented).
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
//  fresh 400-byte CGUI (LHAlloc + InitGuiObject over the placeholder vtable),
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
//  build + the entry dispatches; the 4 member-sync leaves + the self-ref
//  iteration remain no-op stubs).  SyncImplWithBankContainer (sub_7217B0) is
//  implemented (its four member-sync leaves remain no-op stubs).  The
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


//  SyncStringMemberReplay  (sub_72CE80, 0x72CE80 - 0x72D0AA)  -- the +0x1C
//  string-collection member sync (a1 = the object as the stack arg, a2 =
//  the container's +0x1C slot on the stack, stdcall).  Deep dependency chain (sub_72C090 /
//  sub_72BBC0 / sub_726D00 / sub_728270 / sub_72B820 / sub_72A280 /
//  sub_724C40 / CreateBankStringElement / LHAlloc / LHFree -- [remaining stubs]).
//  Returns 0.  [remaining stub]
static int SyncStringMemberReplay(DWORD *object, const void *containerMember)
{
    (void)object; (void)containerMember;
    return 0;
}


//  SyncNameBufferSlotMemberReplay  (sub_72B9A0, 0x72B9A0 - 0x72BA90)  -- the
//  +0x58 member sync (a1 = the object as the stack arg, a2 = the container's
//  +0x58 slot on the stack, stdcall).  Deep dependency chain (sub_727430 / sub_4C5CF0 /
//  sub_7285F0 / sub_727AC0 / sub_72B400 -- [remaining stubs]).
//  Returns 0.  [remaining stub]
static int SyncNameBufferSlotMemberReplay(DWORD *object, const void *containerMember)
{
    (void)object; (void)containerMember;
    return 0;
}


//  SyncSubNodeMemberReplay  (sub_72D9C0, 0x72D9C0 - 0x72DAB4)  -- the +0x74
//  (SubNode) member sync (a1 = the object as the stack arg, a2 = the
//  container's +0x74 slot on the stack, stdcall).  Deep dependency chain (SubNodeFreeSubtree /
//  sub_4C5CF0 / sub_72D700 / sub_72D520 / SubNodeIterNext / LHFree --
//  [remaining stubs]).  Returns 0.  [remaining stub]
static int SyncSubNodeMemberReplay(DWORD *object, const void *containerMember)
{
    (void)object; (void)containerMember;
    return 0;
}


//  SyncNameMapMemberReplay  (sub_72BA90, 0x72BA90 - 0x72BBB3)  -- the +0x94
//  (NameMap) member sync (a1 = the object as the stack arg, a2 = the
//  container's +0x94 slot on the stack, stdcall).  Deep dependency chain (NameMapFreeSubtree /
//  sub_4C5CF0 / sub_724C40 / sub_7282F0 / sub_5AA950 / NameMapIterNext /
//  LHFree -- [remaining stubs]).  Returns 0.  [remaining stub]
static int SyncNameMapMemberReplay(DWORD *object, const void *containerMember)
{
    (void)object; (void)containerMember;
    return 0;
}


//  SyncReloadedEntryObject  (sub_721840, 0x721840 - 0x7218E1)  -- the
//  critical-section-guarded member sync over the just-reloaded container:
//  CsGuardAcquire on container + 0xB4, then the +0x1C / +0x58 / +0x74 /
//  +0x94 member chain (SyncStringMemberReplay / SyncNameBufferSlotMemberReplay /
//  SyncSubNodeMemberReplay / SyncNameMapMemberReplay -- [remaining stubs]),
//  each returning a byte stored back at [v6+4] and stopping the chain on zero.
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
        //  sub_72CE80 -- the +0x1C (string) member sync -- [remaining stub]
        *flag = (BYTE)SyncStringMemberReplay(object, (const char *)container + 0x1C);
        if (*flag != 0)
        {
            //  sub_72B9A0 -- the +0x58 member sync -- [remaining stub]
            *flag = (BYTE)SyncNameBufferSlotMemberReplay(object, (const char *)container + 0x58);
            if (*flag != 0)
            {
                //  sub_72D9C0 -- the +0x74 (SubNode) member sync -- [remaining stub]
                *flag = (BYTE)SyncSubNodeMemberReplay(object, (const char *)container + 0x74);
                if (*flag != 0)
                {
                    //  sub_72BA90 -- the +0x94 (NameMap) member sync -- [remaining stub]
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
//  (SyncReloadedEntryObject -- [remaining stubs]) and the self-ref collection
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

//  sub_72C5F0 -- the +0x1C string-collection member replay (thiscall, the
//  container block in ECX, the stack container's block on the stack).  Deep
//  dependency chain (sub_728270 / sub_72B820 / sub_72ACE0 / sub_72B660 /
//  sub_72A280 / LHAlloc / memcpy_s / LHFree) -- out of scope.  Stub.  [remaining stub]
static int SyncBankStringCollection(char *obj, DWORD *a2) { (void)obj; (void)a2; return 0; }


//  sub_720250 -- the +0x74 SubNode-collection member replay (usercall hybrid:
//  the container object in EDI, the impl block on the stack).  Deep dependency
//  chain (sub_72D7A0 / sub_72A800 / SubNodeIterNext) -- out of scope.  Stub.  [remaining stub]
static void SyncSubNodeCollection(char *obj, DWORD *a2) { (void)obj; (void)a2; }


//  sub_71FD20 -- the +0x58 member replay (cdecl, both blocks on the stack).  Deep
//  dependency chain (sub_72B400 / sub_7285F0 / sub_725BF0 / sub_72AAE0) --
//  out of scope.  Stub.  [remaining stub]
static void SyncNameBufferSlot(const char *a1, DWORD *a2) { (void)a1; (void)a2; }


//  sub_720010 -- the +0x94 NameMap-collection member replay (cdecl, both blocks
//  on the stack).  Deep dependency chain (sub_5AA1A0 / sub_5AAB20 / sub_5AA950 /
//  SpeechBankWideAssign / NameMapIterNext) -- out of scope.  Stub.  [remaining stub]
static void SyncNameMapCollection(const char *a1, DWORD **a2) { (void)a1; (void)a2; }


//  SyncImplWithBankContainer  (0x7217B0 - 0x721833)  -- the deep "sync the
//  impl's bank container with the just-built stack container" step:
//  CsGuardAcquire the impl's +0xB4 critical section, then replay the +0x1C /
//  +0x74 / +0x58 / +0x94 members (SyncBankStringCollection /
//  SyncSubNodeCollection / SyncNameBufferSlot / SyncNameMapCollection --
//  [remaining stubs]), CsGuardRelease, return 1.  The original is thiscall +
//  retn 4 (the impl in ECX, the stack container on the stack) with a
//  __security_cookie prologue.  [NOT byte-identical] placement-dependent (the
//  E8 calls + the __security_cookie prologue).
static char SyncImplWithBankContainer(int impl, void *container)
{
    F3CsGuard guard;
    CsGuardAcquire(&guard, (CRITICAL_SECTION *)((char *)impl + 0xB4), 0);
    SyncBankStringCollection((char *)impl + 0x1C, (DWORD *)((char *)container + 0x1C));
    SyncSubNodeCollection((char *)container + 0x74, (DWORD *)((char *)impl + 0x74));
    SyncNameBufferSlot((char *)impl + 0x58, (DWORD *)((char *)container + 0x58));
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
        ReloadBankContainerEntry(buf, (int)outEntry);             // sub_721F60 (implemented; 4 member-sync leaves + the self-ref iteration [remaining stubs])
        SyncImplWithBankContainer(container, buf);                // sub_7217B0 (implemented; four member-sync leaves [remaining stubs])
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
//  The three remaining deep leaves (CollectionRangeConsume = sub_576EC0,
//  CollectionRangePopulate = sub_576DE0, CollectionRangeConsumeTail = sub_576E70)
//  are [remaining stub] -- their transitive chains (sub_576480 / sub_577280 /
//  sub_577160 / sub_577430 and the leaves behind them) are out of scope, so the
//  recursive structure is reproduced faithfully with those leaves stubbed.
//  CollectionRangePartition (sub_576640) and its deep leaves (sub_576C60 /
//  sub_5770C0 / sub_5775F0) are implemented.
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


//  CollectionRangePopulate  (sub_576DE0, 0x576DE0 - 0x576E6C)  -- the
//  second-stage per-half population: iterates the middle of the [a3, a5) span
//  down from ((a5 - a3) >> 3) / 2 to 1, bumping the refcount of each entry's
//  shared object (_InterlockedIncrement at [v+4]) and dispatching the
//  sub_577160 worker.  Deep dependency chain (sub_577160, sub_576480,
//  sub_577380) -- out of scope.  Stub.  [remaining stub]
static int CollectionRangePopulate(int a1, int a2, int a3, int a4, int a5)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5;
    return 0;
}


//  CollectionRangeConsumeTail  (sub_576E70, 0x576E70 - 0x576EB9)  -- the tail
//  consume: iterates the [a3, a5) span down to the 8-byte threshold, dispatching
//  the sub_577430 worker for each step.  Deep dependency chain (sub_577430,
//  sub_574D10) -- out of scope.  Stub.  [remaining stub]
static int CollectionRangeConsumeTail(int a1, int a2, int a3, int a4, int a5)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5;
    return 0;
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
// the sub_5493E0 pass), +8 = &container.
static DWORD g_dword_1DB113C[3] = { 0 };

// 0x1DB1140 (dword_1DB1140): the wide-load flag -- 0 while the container is
// armed, written 0 by WideLoadStream.
static DWORD g_dword_1DB1140 = 0;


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


// sub_19230E0 / sub_1913F40 / sub_1913690 / sub_1912E10 / sub_19124C0 (the
// wide-load dispatch chain over the stream object)  [remaining stubs] -- the
// per-family owner-list destroys + the +0x14/+0x0C/+0x04 4-byte consumption.
// Out of scope; no observable effect.
static void sub_19230E0(void *this_) { (void)this_; }

static void sub_1913F40(void *this_) { (void)this_; }

static void sub_1913690(void *this_) { (void)this_; }

static void sub_1912E10(void *this_) { (void)this_; }

static void sub_19124C0(void *this_) { (void)this_; }


// sub_5493E0 (0x5493E0 - 0x5493F1)  [remaining stub] -- the owner-list
// destroyer: walks the head node (the stack arg) and its +8 children, freeing
// the counted blocks at +0x14 and the node itself through the heap table.
// Out of scope -- the node model is not implemented in this build.
static void sub_5493E0(void *head) { (void)head; }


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

    sub_19230E0(o);                                              // sub_19230E0 [remaining stub]
    sub_1913F40(o);                                              // sub_1913F40 [remaining stub]
    sub_1913690(o);                                              // sub_1913690 [remaining stub]
    sub_1912E10(o);                                              // sub_1912E10 [remaining stub]
    sub_19124C0(o);                                              // sub_19124C0 [remaining stub]

    sub_5493E0((void *)g_dword_1DB113C[1]);                      // sub_5493E0 [remaining stub]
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
//  five sub-dispatch chain (sub_19230E0 / sub_1913F40 / sub_1913690 / sub_1912E10 /
//  sub_19124C0) + the sub_5493E0 owner-list cleanup over dword_1DB113C + the
//  freshly-built block's refcount drop).  The original is __thiscall + retn 0
//  (this in ECX, no stack args, result in EAX) and uses the __security_cookie
//  prologue.  The deep dispatch chain is [remaining stub]s in this build, so
//  the function reduces to: read the wide-load state, build the block (stub
//  -> null), take the null-return path (or, when the freshly-built block still
//  equals the stored one, the field-consuming path with a dormant swizzle),
//  and drop the live-slot counter.  [NOT byte-identical] placement-dependent
//  (the E8 calls to BuildWideLoadBlock / StreamBufferRead / the dispatch chain / sub_5493E0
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
