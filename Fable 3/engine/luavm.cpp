// Fable 3 — engine Lua / KoreVM module implementation: the engine's
// "Fable 3" Lua environment.  CreateLuaModule (sub_629570) / DestroyLuaModule
// (sub_6281B0) + the 1032-byte KoreVM host and its sub_5xxxxx VM-internals
// family (Kore* heap / string-table / record-table internals), the
// CLuaManager + CEntityScriptHandleManager wrappers, and ReinitEngineLua
// (sub_61A470).  Split out of gamemain.cpp (the frontend run module) so the
// Lua / Kore VM code lives in its own translation unit.

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS   // keep the module warning-parity with gamemain
#endif

#include "luavm.h"                // DestroyLuaModule / ReinitEngineLua decls
#include "common/common.h"        // LHAlloc / F3SharedBuffer / ReleaseSharedSlot
#include "gamemain.h"             // SharedSlotConcat / SharedSlotConcatLiteral / F3WString / F3WStringFromAnsi
#include "xlip.h"                 // MakeSettingsFilePath / GetSlotString (shared-slot helpers)
#include "netinit.h"              // GetNetManager / CNetLuaEventManagerListReset
#include "worker.h"             // GetEngineTime (0x18A88E0)

#include <windows.h>
#include <setjmp.h>               // setjmp / longjmp (the VM-heap OOM expand)
#include <float.h>                // _controlfp (the FPU round-toward-zero in KoreHeapInitGrow)
#include <intrin.h>               // __rdtsc (the QPC span accounting in KoreHeapInitGrow)
#include <string.h>               // memset
#include <stdlib.h>               // strtod / strtoul (the VM string-to-float)
#include <ctype.h>                // isspace (the VM string-to-float trailing check)
#include <malloc.h>               // _aligned_malloc / _aligned_free (the VM aligned allocator)
#include <stdio.h>                // _vsnprintf_s (the float / source formatting)
#include <stdarg.h>               // va_list (the vsnprintf wrapper)
#include <math.h>                 // fmod / pow / floor (the VM arithmetic opcodes)

// F3StubRelease (the vtable slot 0 release stub) — a module-private copy
// of gamemain.cpp's identical static stub, so the CLuaManager /
// CEntityScriptHandleManager vtables below can reference it locally.
static void F3StubRelease(void *obj, int freeIt) { (void)obj; (void)freeIt; }

// ============================================================
//  ReinitEngineLua  (0x61A470 - 0x61A5D1)  -- (re)build the engine's
//  Lua environment
//  [NOT byte-identical] placement-dependent (relative calls to
//  GetNetManager, the Lua-module / CLuaManager /
//  CEntityScriptHandleManager ctors, and LHAlloc) and it references
//  the high-VA data slots unk_1DBE2B4 / unk_1DBDA6C.
//
//  int ReinitEngineLua(void *obj, int flag)
//
//  thiscall + `retn 4` in the original: the CGameEngine in ECX and one
//  int on the stack (both implemented callers push 0: RunFrontEnd at
//  0x61D3CB and the engine destructor at 0x67914C).  It (re)builds the
//  three Lua-environment members of the engine:
//    +0xBC  the Lua module -- the 1032-byte "Fable 3" lua_State host
//           (CreateLuaModule, sub_629570; the old one is released via
//           DestroyLuaModule (sub_6281B0) -> DestroyLuaModuleBody (sub_5EDFE0))
//    +0xC0  the CLuaManager -- the 8-byte wrapper (CLuaManagerCtor,
//           0x6F9890; its impl wraps the Lua module and the engine's
//           +0x98 sorted map), followed by
//           CLuaManagerRunSerialiseScript (sub_6F9880)
//    +0xC4  the CEntityScriptHandleManager -- 80 bytes (sub_6E9620),
//           holding the Lua-state reference
//  First the old +0xC0 is released (vtable[0](slot, 1) deleting-dtor
//  dispatch) and the net manager's +0x1C sub-object list is cleared
//  (CNetManagerSlot1C + CNetLuaEventManagerListReset).  When the +0xC0 slot was already
//  empty (first-time init), the two startup-script path slots
//  (unk_1DBE2B4 + unk_1DBDA6C via the SharedSlotConcat, 0x1A02260,
//  2-source concat) are built and the Lua startup scripts are run (sub_616710).  Register
//  EngineLuaFunctions (sub_6169D0: the 100 Set*/Get* engine Lua builtins
//  -- see the engine Lua builtin block below) is called on the fresh Lua
//  module; when `flag` is set the
//  "EngineTest" module is registered too (ResetEngineTest +
//  RegisterEngineTest, 0x70DBB0 + sub_70DDB0), and the nullsub_27 no-op
//  is called when the new +0xC0 is set.  The
//  return value (the new +0xC4) is discarded by both callers.
// ============================================================
// 0x1DBE2B4 / 0x1DBDA6C: the two shared slots ReinitEngineLua concats
// into the Lua startup-script path (SharedSlotConcat, 0x1A02260): the
// "Data\Scripts\Startup\" directory slot (the sub_1A5D110 static
// initializer) + the "startup.lua" filename slot (sub_1A5C6C0).  Zero in
// this build (the original's static initializers do not run here).
static F3SharedBuffer *g_unk_1DBE2B4 = 0;   // 0x1DBE2B4: "Data\Scripts\Startup\" slot
static F3SharedBuffer *g_unk_1DBDA6C = 0;   // 0x1DBDA6C: "startup.lua" slot

// 0x1DBE2B0 / 0x1DC2680: the two shared slots CLuaManagerImplRunSerialiseScript
// concats into the Lua serialise-script path (SharedSlotConcat, 0x1A02260) --
// the serialise-script directory (0x1DBE2B0, the word just before the
// startup-script slot g_unk_1DBE2B4) + the serialise-script filename
// (0x1DC2680).  Zero in this build (populated by the real game's init).
static F3SharedBuffer *g_dword_1DBE2B0 = 0;   // 0x1DBE2B0: serialise-script dir slot
static F3SharedBuffer *g_dword_1DC2680 = 0;   // 0x1DC2680: serialise-script name slot

// ----------------------------------------------------------------
//  CreateLuaModule  (0x629570) and its build family: the 18-word config
//  record, the 1032-byte "Fable 3" module builder (sub_5F7FA0) and its
//  112-byte handle block, the module query/set dispatcher (sub_5EE1A0),
//  the builtin-library callback registration (sub_5FD2D0) and the builtin
//  function install (sub_629460).  Forward decls for the two later-defined
//  KoreVM helpers this family reaches (both defined further down):
// ----------------------------------------------------------------
static int    KorePanicTraceback(int table);                          // sub_5F1A20
static int    KoreSetupRecordTableBuffers(int obj);                    // sub_5DEA70
static int    KoreHeapBlockAlloc(int obj, int size);                   // sub_5DA1C0
static int    KoreVmHeapAlloc(int vmcore, int size);                   // sub_5EEAE0
static int    KoreVmAllocExpand(int vmcore, int size);                 // sub_5F6420
static int    KoreAllocHashTable(int registry, int rows, int buckets); // sub_5DDC90
static int    KoreHeapInitGrow(int obj, int size);                     // sub_5EDAC0
static int    KoreGrowRegistry(int obj, int size, int vmcore);         // sub_5EE150
static int    KoreAppendString(int vmcore, const void *src, int len);  // sub_407070
static int    KoreGlobalGetValue(int table, int out, int hint, int key);  // sub_5DDB40
// (defined just below, in this same block)
static int    KoreSetupContinuation(int handle);                        // sub_5D7F50
static int    KoreRegisterBuiltinTable(int handle, int *row);           // sub_5DE9D0
static int   *KoreInternStateName(int handle, const char *src);         // sub_5EF690
static void   KorePushClosureValue(int mod, int fn, int count, unsigned short tag); // sub_5FA400
static void   KoreBuiltinInitStack(int mod);                                       // sub_629100
static void   KoreRegisterBuiltinName(int mod, int key, const char *name);         // sub_4076D0
static int    KoreRegisterBuiltinName2(int mod, const char *name);                 // sub_407760
static __int64 KoreBuiltinStringOp(int mod, int a, int b, int c, int d);           // sub_5E4EE0 (the {value, type} pair)
static __int64 KoreTableGetClosure(int vmcore, int value, int type, int key, int keyType, int code, int depth); // sub_5E4500
static __int64 KoreTableGetStruct(int vmcore, int value, int type, int key, int keyType, int code, int depth);  // sub_5E4570
static __int64 KoreTableGetGeneric(int vmcore, int value, int type, int key, int keyType, int code, int depth); // sub_5E45E0
static int    KoreRegistryLookup(int obj, int out, int key, int hash);       // sub_60C5E0
static int    KoreBuiltinA(void);                                                  // sub_629200
static int    KoreBuiltinB(void);                                                  // sub_629370

// ---- the engine-specific config / allocator-context globals ----
// 0x1DC26E4: the one-time VM-heap object slot that KoreEnsureLuaHeapObject
// (sub_717A80) allocates (LHAlloc(80)) and constructs (sub_717370).
static int *g_dword_1DC26E4 = 0;   // 0x1DC26E4
// 0x1C841D4 / 0x1C841D8: the two "Main State" registry words KoreInitModuleConfig
// (sub_5F1BB0) seeds into the config record before CreateLuaModule overwrites
// its neighbours.
static int g_dword_1C841D4 = 0;    // 0x1C841D4
static int g_dword_1C841D8 = 0;    // 0x1C841D8
// 0x1DBDB98: the Lua allocator's user/context word (the config a1[15] word,
// stored into the module host's +0x29C).  Reads 0 in this build.
static int g_dword_1DBDB98 = 0;    // 0x1DBDB98

// sub_5D7970 (0x5D7970 - 0x5D79B2) -- KoreVmAllocFreeAligned: the VM's 16-byte
// aligned allocator (the module's a1[4] allocator slot).  It _aligned_malloc's
// the requested block (sub_151D61B(a4, 16) in the original), copies any existing
// source over it, and frees the old block (_aligned_free) -- the "allocate or
// replace" contract the VM heap bump allocator drives through.  `a1` (the
// allocator context, e.g. the sub_628DB0 Lua allocator) is carried but unused.
// [NOT byte-identical] placement-dependent + refs the CRT aligned-alloc slots.
static void *KoreVmAllocFreeAligned(int a1, void *src, size_t size, int aligned)
{
    void *dst = 0;
    if (aligned != 0)
    {
        dst = _aligned_malloc((size_t)aligned, 16);   // sub_151D61B(a4, 16)
        if (src == 0)
            return dst;
        memcpy(dst, src, size);
    }
    if (src != 0)
        _aligned_free(src);
    return dst;
}

// sub_5D7A10 (0x5D7A10 - 0x5D7A16) -- KoreReturnsOne: the VM's trivial
// "already initialised / succeed" flag handler (the record-table descriptor's
// +0x94 handler slot; always returns 1).
static int KoreReturnsOne(void) { return 1; }

// sub_5DBFC0 (0x5DBFC0 - 0x5DBFD7) -- KoreMinExpandSize: the config a1[3]
// expand-gate handler (stored into the module host's +0x294).  It is called
// first thing by KoreVmAllocExpand (sub_5F6420) as gate(vmcore, size) -- if
// the returned size is < the request the last-resort expand aborts into the
// panic path.  This default gate returns max(size, *( *(vmcore) + 4) >> 3):
// the requested size, or at least one eighth of the module host block size
// (the 1032-byte host -> 129), so it always authorises the expand.  Unreached
// in this build (the VM heap never OOM-expands).  Byte-identical: call-free
// with no data refs, the original 23 bytes are emitted exactly.
__declspec(naked) unsigned int KoreMinExpandSize(unsigned int vmcore, unsigned int size)
{
    __asm
    {
        mov eax, [esp+4]
        mov ecx, [eax]
        mov eax, [ecx+4]
        mov ecx, [esp+8]
        shr eax, 3
        cmp ecx, eax
        jbe short done
        mov eax, ecx
    done:
        ret
    }
}
// nullsub_3 -- no-op config handler (the a1[7] word, the module host's +0x2B4
// slot before CreateLuaModule rewrites it to the sub_628100 panic handler).
static int KoreNoopRet0(void) { return 0; }

// sub_717370 (0x717370 - 0x717414) -- KoreLuaHeapObjectCtor: construct the
// 80-byte VM-heap object (the size-class / free-list / record-table init).
// Remaining stub: the one-time heap-object bring-up is unreached in the test
// (its deep size-class init callees are unimplemented), so it returns the
// object pointer unchanged.
static void *KoreLuaHeapObjectCtor(void *obj) { return obj; }

// sub_717A80 (0x717A80 - 0x717AAF) -- KoreEnsureLuaHeapObject: the one-time
// lazy init of the VM-heap object (LHAlloc(80) + KoreLuaHeapObjectCtor) that
// CreateLuaModule runs before building the module.
static void KoreEnsureLuaHeapObject(void)
{
    if (g_dword_1DC26E4 == 0)
    {
        int v0 = (int)LHAlloc(80);
        g_dword_1DC26E4 = (v0 != 0) ? (int *)KoreLuaHeapObjectCtor((void *)v0) : 0;
    }
}

// ============================================================
//  The Kore-heap size-class table teardown pair.
//
//  The 80-byte VM-heap object KoreLuaHeapObjectCtor (sub_717370) builds is a
//  pair of 20-byte size-class tables plus one region-list object:
//    +0x00  the small-table (sizes 4 .. 0x40, max block 0x40)
//    +0x14  the large-table (sizes 0x40 .. 0x100, max block 0x100)
//    +0x28  the VirtualAlloc region-list object (sub_1_19FEA20)
//  Each 20-byte table is laid out by sub_1_19FE340 (0x19FE350, allocated as a
//  0x14-byte block by sub_1_405AE0):
//    +0x00  DWORD maxBlockSize   -- the class count is maxBlockSize >> 2
//    +0x04  int *                -- the per-size lookup table (classCount + 1
//                                   words), written by sub_1_19FE460
//    +0x08  void **              -- the class-head array (classCount words),
//                                   one 0x1C-byte arena node per 4-byte class
//    +0x0C  void *               -- the 0x24-byte arena node (sub_1_405ED0)
//                                   whose +0x1C word heads the region chain
// ============================================================

// 0x2075C78 / 0x2075C40 / 0x2075C44: the three Kore-heap accounting words the
// allocator family maintains.  0x2075C78 (IDA dword_4_2075C38) is the live
// CRT-heap byte total -- every allocation adds _msize and every free
// subtracts it (sub_1_19FD8E0, 0x19FD8F0, is its getter) -- and 0x2075C40 /
// 0x2075C44 (IDA dword_4_2075C00 / dword_4_2075C04) are the two VirtualAlloc
// reservation / commit totals the region chain tracks.  0x2075C7C
// (dword_4_2075C3C) is the largest-single-block high-water mark.
static int g_dword_2075C78 = 0;   // 0x2075C78: live CRT-heap bytes
static int g_dword_2075C40 = 0;   // 0x2075C40: VirtualAlloc reserved bytes
static int g_dword_2075C44 = 0;   // 0x2075C44: VirtualAlloc committed bytes

// 0x2075C28: the Kore 16-byte block-allocator context (lazily created by
// sub_1_19FEA00, 0x19FEA10 -- still a [remaining stub] -- through
// sub_1_405DA0, 0x405DB0).  A 16-byte malloc'd record laid out as
// { +0x00: 16 (block size), +0x04: 255 (blocks per 4K page), +0x08: the
// current-page / page-chain head, +0x0C: the spin lock }.  The locked
// return-block core is KoreHeapReturnBlock below (sub_1_19FD680) and the
// locked alloc counterpart is sub_1_19FD710 (0x19FD720, wrapped by
// sub_1_19FE810, 0x19FE820); the spin-lock pair is sub_1_405910 (acquire,
// 0x405920) / sub_1_405950 (release, 0x405960 -- KoreHeapUnlock below).
static int *g_dword_2075C28 = 0;  // 0x2075C28: the 16-byte block-allocator ctx

//  KoreHeapArenaRegionRelease  (sub_1_19FD520, 0x19FD530 - 0x19FD594)
//  -- release one arena node's VirtualAlloc region chain.  __usercall with the
//  chain-holder in EAX: all four call sites (the 0x405F73 / 0x406003 / 0x406013
//  arena-shrink steps and KoreHeapSizeClassTableRelease below) pass the arena
//  node already offset by 0x10, so `regionList` is the arena node + 0x10 and
//  the chain head is the word at regionList + 0x0C (the node's +0x1C).
//  Each 0x1C-byte region node (built by sub_1_19FD020, 0x19FD030) carries its
//  region base at +0x00 and its successor at +0x0C: query the region, take its
//  size off both VirtualAlloc totals, MEM_RELEASE it, then take the node off
//  the CRT-heap byte total and free it.  [NOT byte-identical] placement-
//  dependent (the relative E8 calls to VirtualQuery / VirtualFree / _msize /
//  free and the three high-VA accounting globals).
static void KoreHeapArenaRegionRelease(char *regionList)
{
    char *node = *(char **)(regionList + 0x0C);

    while (node != 0)
    {
        MEMORY_BASIC_INFORMATION info;
        char *base = *(char **)node;
        char *next = *(char **)(node + 0x0C);

        VirtualQuery(base, &info, sizeof(info));
        g_dword_2075C40 -= (int)info.RegionSize;
        g_dword_2075C44 -= (int)info.RegionSize;
        VirtualFree(base, 0, MEM_RELEASE);
        g_dword_2075C78 -= (int)_msize(node);
        free(node);
        node = next;
    }
}

//  KoreHeapSizeClassTableRelease  (sub_1_19FE500, 0x19FE510 - 0x19FE5B2)
//  -- tear down one 20-byte Kore-heap size-class table (the +0x00 / +0x14
//  sub-objects of the 80-byte VM-heap object; see the layout note above).
//  thiscall, no stack args, no result.  The teardown order is the original's:
//    1. every class head in the +0x08 array -- for i < (*(table) >> 2): take
//       the head's _msize off the heap-byte total (only when non-null) and
//       free it (free(NULL) on the empty classes, as the original does);
//    2. KoreHeapArenaRegionRelease over table[0x0C] + 0x10 -- the region chain
//       hanging off the arena node's +0x1C (unconditional: the original lea's
//       the pointer and calls without a null test, so an unset +0x0C would
//       fault in the original too);
//    3. the arena node itself (table[0x0C]), the class-head array
//       (table[0x08]) and the per-size lookup table (table[0x04]) -- each
//       _msize-accounted and freed when non-null.
//  The +0x00 max-block word and the +0x04 / +0x08 / +0x0C pointers are left
//  un-zeroed (the table block itself is freed by the caller).  Two call sites
//  drive it over the same 80-byte shape: sub_1_717AA0 (0x717AB0, the
//  KoreEnsureLuaHeapObject counterpart over g_dword_1DC26E4) and
//  GuiAudioBlockRelease (0xD6FD80) in engine/gamemain_gui.cpp.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  KoreHeapArenaRegionRelease / _msize / free and the high-VA g_dword_2075C78).
//  Exported through luavm.h so GuiAudioBlockRelease can release the audio
//  block's two sub-tables.  Replaces the sub_19FE500_stub in
//  engine/gamemain_gui.cpp.  IDA renamed sub_1_19FE500 ->
//  KoreHeapSizeClassTableRelease (plus sub_1_19FD520 ->
//  KoreHeapArenaRegionRelease).
void KoreHeapSizeClassTableRelease(void *table)
{
    char *obj = (char *)table;
    unsigned int count = *(unsigned int *)obj >> 2;
    unsigned int i;
    void **classHeads = *(void ***)(obj + 0x08);
    void *arenaNode = *(void **)(obj + 0x0C);
    void *sizeIndex = *(void **)(obj + 0x04);

    for (i = 0; i < count; ++i)
    {
        void *head = classHeads[i];
        if (head != 0)
            g_dword_2075C78 -= (int)_msize(head);
        free(head);
    }

    KoreHeapArenaRegionRelease((char *)arenaNode + 0x10);

    if (arenaNode != 0)
    {
        g_dword_2075C78 -= (int)_msize(arenaNode);
        free(arenaNode);
    }
    if (classHeads != 0)
    {
        g_dword_2075C78 -= (int)_msize(classHeads);
        free(classHeads);
    }
    if (sizeIndex != 0)
    {
        g_dword_2075C78 -= (int)_msize(sizeIndex);
        free(sizeIndex);
    }
}

//  KoreHeapUnlock  (sub_1_405950, 0x405960 - 0x40596C, 12 bytes)
//  -- release the Kore block-allocator spin lock.  The original is
//  `push ecx; xchg eax,[esp]; mov [ecx],0; pop ecx; retn`: the xchg only
//  shuffles the caller's EAX into ECX to honour the register-return
//  convention (sub_1_19FE7E0 forwards it as its own result); the sole side
//  effect is *lock = 0.  The acquire counterpart is sub_1_405910 (0x405920,
//  the cmpxchg spin with the >0x28 SwitchToThread step).  The target below
//  inlines the acquire and calls this only for the release.
//  [NOT byte-identical] trivial body (the xchg register shuffle is dropped
//  -- no caller of the target reads the shuffled value).
static void KoreHeapUnlock(int *lock)
{
    *lock = 0;
}

//  KoreHeapReturnBlock  (sub_1_19FD680, 0x19FD690 - 0x19FD716, 134 bytes)
//  -- the locked core of the Kore block free: __usercall with the block in
//  EAX and the allocator context (g_dword_2075C28: {16, 255, page-chain
//  head, lock}) in EDX.  page = block & ~0xFFF; --page[+0x08] is the page
//  refcount:
//    * 0    -- the page is last-referenced: unlink it from the ctx page
//              chain (head at ctx[+0x08], link at page[+0x04]), VirtualQuery
//              the page, take RegionSize off g_dword_2075C40 / g_dword_2075C44
//              and MEM_RELEASE it.
//    else   -- push the block on the page free list (link at block[+0x00],
//              head at page[+0x00]) and, when page[+0x08] == ctx[+0x04] - 1
//              (only one block still out of the 255), move the page to the
//              head of the ctx chain (page[+0x04] = old head; head = page).
//  Returns the VirtualFree BOOL on the free path, ctx[+0x04] - 1 otherwise
//  (the push path's leftover EAX).  The spin-lock wrapper is sub_1_19FE7E0
//  (0x19FE7F0: lock / this / KoreHeapUnlock); the alloc counterpart is
//  sub_1_19FD710 (0x19FD720, wrapped by sub_1_19FE810, 0x19FE820).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  VirtualQuery / VirtualFree + the high-VA g_dword_2075C40 / g_dword_2075C44).
static int KoreHeapReturnBlock(int block, int *ctx)
{
    int *page = (int *)(block & 0xFFFFF000);

    if (--page[2] == 0)
    {
        int *node = (int *)ctx[2];
        int *prev = 0;

        while (node != page)
        {
            prev = node;
            node = (int *)node[1];
        }
        int next = page[1];
        MEMORY_BASIC_INFORMATION info;

        if (prev != 0)
            prev[1] = next;
        else
            ctx[2] = next;
        VirtualQuery(page, &info, sizeof(info));
        g_dword_2075C40 -= (int)info.RegionSize;
        g_dword_2075C44 -= (int)info.RegionSize;
        return (int)VirtualFree(page, 0, MEM_RELEASE);
    }
    *(int *)block = page[0];
    page[0] = block;
    if (page[2] == ctx[1] - 1)
    {
        page[1] = ctx[2];
        ctx[2] = (int)page;
    }
    return ctx[1] - 1;
}

//  KoreHeapRegionListRelease  (sub_1_19FEA20, 0x19FEA30 - 0x19FEB22, 242 bytes)
//  -- release the VirtualAlloc region-list object at +0x28 of the 80-byte
//  VM-heap object (the third sub-object KoreLuaHeapObjectCtor, sub_717370,
//  builds; see the layout note above).  thiscall (the object in ECX), no
//  stack args, no used result.  The object is the arena-node pool: +0x08 is
//  the per-node slot count (128) and +0x18 heads the region-node list
//  (appended by sub_1_19FEF20, 0x19FEF30; each node built by sub_1_19FE920,
//  0x19FE930: node +0x00 = the region base, node +0x04 = the inline slot
//  array -- one free-block chain head per slot, chained through block +0x0C
//  --, node +0x08 = the next node).  Per node:
//    1. for i < obj[+0x08]: walk the arr[i] free-block chain and return
//       every block to the 16-byte block allocator -- the inline spin lock
//       at g_dword_2075C28 + 0x0C (cmpxchg 0->1, SwitchToThread once the
//       spin count passes 0x28), KoreHeapReturnBlock (sub_1_19FD680), then
//       KoreHeapUnlock (sub_1_405950).  The original re-reads the ctx global
//       per block (the chain loop re-enters at 0x19FEA70), mirrored here.
//    2. VirtualQuery the node base, take RegionSize off g_dword_2075C40 /
//       g_dword_2075C44 and MEM_RELEASE it, then walk node[+0x08].
//  The null-list early-out skips everything (the original jumps to the
//  `pop ebp; add esp,2Ch; retn` tail).  Two call sites drive it over the
//  same 80-byte shape: sub_1_717AA0 (0x717AB0, over g_dword_1DC26A4) and
//  GuiAudioBlockRelease (0xD6FD80) in engine/gamemain_gui.cpp.  Exported
//  through luavm.h.  Replaces the sub_19FEA20_stub in
//  engine/gamemain_gui.cpp.  IDA renamed sub_1_19FEA20 ->
//  KoreHeapRegionListRelease (plus sub_1_19FD680 -> KoreHeapReturnBlock /
//  sub_1_405950 -> KoreHeapUnlock).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  SwitchToThread / KoreHeapReturnBlock / KoreHeapUnlock / VirtualQuery /
//  VirtualFree and the high-VA g_dword_2075C28 / g_dword_2075C40 /
//  g_dword_2075C44).
void KoreHeapRegionListRelease(void *obj)
{
    int *o = (int *)obj;
    int *node = (int *)o[6];               // obj + 0x18: the region-node list

    if (node == 0)
        return;
    do
    {
        int count = o[2];                  // obj + 0x08: slots per node
        int i = 0;

        while (i < count)
        {
            int *arr = (int *)node[1];     // node + 0x04: the slot array
            int block = arr[i];

            if (block != 0)
            {
                do
                {
                    int next = *(int *)(block + 0x0C);   // the chain link
                    int *ctx = (int *)g_dword_2075C28;
                    int *lock = (int *)((char *)ctx + 0x0C);
                    int spins = 0;

                    while (_InterlockedCompareExchange((volatile long *)lock, 1, 0) != 0)
                    {
                        if (++spins > 0x28)
                            SwitchToThread();
                    }
                    KoreHeapReturnBlock(block, ctx);
                    KoreHeapUnlock(lock);
                    block = next;
                } while (block != 0);
            }
            ++i;
        }
        int base = node[0];
        int next = node[2];
        MEMORY_BASIC_INFORMATION info;

        VirtualQuery((LPCVOID)base, &info, sizeof(info));
        g_dword_2075C40 -= (int)info.RegionSize;
        g_dword_2075C44 -= (int)info.RegionSize;
        VirtualFree((LPVOID)base, 0, MEM_RELEASE);
        node = (int *)next;
    } while (node != 0);
}

// sub_5F1BB0 (0x5F1BB0 - 0x5F1C2E) -- KoreInitModuleConfig: seed the 18-word
// config record with the "Main State" defaults -- the two registry pointers
// (dword_1C841D4 / dword_1C841D8, the a1[12] / a1[13] words), the a1[4]
// aligned allocator (KoreVmAllocFreeAligned, sub_5D7970), the a1[6] panic
// traceback, the a1[7] nullsub_3, the a1[3] expand-gate handler
// (KoreMinExpandSize, sub_5DBFC0), the "Main State"
// name, and the 100 / 10 / 0x200000 / 8 / 8 / 128 / -1 words.  CreateLuaModule
// then overwrites the engine-specific fields on top of these.  thiscall in the
// original (the record in ECX); a plain free function here.
static int *KoreInitModuleConfig(int *cfg)
{
    cfg[4]  = (int)KoreVmAllocFreeAligned;
    cfg[5]  = 0;
    cfg[2]  = 0x200000;
    cfg[0]  = 100;
    cfg[1]  = 10;
    cfg[6]  = (int)KorePanicTraceback;
    cfg[7]  = (int)KoreNoopRet0;
    cfg[3]  = (int)KoreMinExpandSize;
    cfg[8]  = (int)"Main State";
    cfg[9]  = 8;
    cfg[10] = 8;
    cfg[11] = 128;
    cfg[15] = -1;
    cfg[16] = 0;
    cfg[14] = 0;
    cfg[12] = g_dword_1C841D4;
    cfg[13] = g_dword_1C841D8;
    cfg[17] = 0;
    return cfg;
}

// sub_5F7CB0 (0x5F7CB0 - 0x5F7D0F) -- KoreBuildValueStack: grow the record-table
// descriptor's (obj = the 1032-byte host's +0x2C block) 768-byte backing buffer
// via KoreHeapBlockAlloc (retrying through the last-resort expand, KoreVmAlloc
// Expand, on a miss) and initialise its count (-1) / capacity (32) words.
static void *KoreBuildValueStack(int obj)
{
    int *t = (int *)obj;
    int buf = KoreHeapBlockAlloc(t[3], 768);
    t[5] = buf;                          // obj + 0x14
    if (buf == 0)
    {
        do
        {
            (void)KoreVmAllocExpand(t[1], 0x300);
            buf = KoreHeapBlockAlloc(t[3], 768);
            t[5] = buf;
        } while (buf == 0);
    }
    memset((void *)buf, 0, 0x300);
    t[6] = -1;                           // obj + 0x18
    t[7] = 32;                           // obj + 0x1C
    return (void *)buf;
}

// sub_5F7FA0 (0x5F7FA0 - 0x5F81C5) -- KoreCreateLuaModule: build the "Fable 3"
// Lua module from the 18-word config record (a1).  It allocates the 1032-byte
// host block through the config allocator (a1[4], with the a1[5] context),
// stamps the host's header / allocator / panic / context words, allocates the
// 112-byte handle block (KoreHeapBlockAlloc), links them (*handle = host,
// host + 0xE4 = handle), builds the value-stack + record-table buffers (sub_5F7CB0
// / sub_5DEA70), the VM heap word table (KoreVmHeapAlloc, 4 * a1[11]) and the
// hash-table / backing-table cluster (KoreAllocHashTable), interning the a1[8]
// state name.  Returns the 112-byte handle block.  [NOT byte-identical]
// placement-dependent (relative calls) + refs high-VA rdata / the config code
// pointers.
static int *KoreCreateLuaModule(int *a1)
{
    int v2 = a1[5];                              // allocator context
    int v3 = a1[4];                              // allocator fn
    int v4 = ((int (*)(int, void *, int, int))v3)(v2, 0, 0, 1032);
    if (v4 == 0)
        return 0;
    memset((void *)v4, 0, 0x408);
    *(int *)(v4 + 0x29C) = a1[15];
    *(int *)(v4 + 0x2B4) = a1[7];
    *(int *)(v4 + 0x290) = a1[6];
    *(int *)(v4 + 0x294) = a1[3];
    *(int *)(v4 + 0x288) = a1[12];
    *(int *)(v4 + 0x28C) = a1[13];
    memset((void *)v4, 0, 0x2C);
    *(int *)(v4 + 0x0C) = v3;
    *(int *)(v4 + 0x10) = v2;
    *(int *)(v4 + 0x1C) &= 3;
    *(int *)(v4 + 0x24) &= 3;
    *(int *)(v4 + 0x28) = 0;
    *(int *)(v4 + 0x04) = 1032;

    int v5 = KoreHeapBlockAlloc(v4, 112);
    if (v5 == 0)
        return 0;
    *(int *)(v5 - 4) = (*(int *)(v5 - 4) & 0xFFFFFFFC) | 2;
    memset((void *)v5, 0, 0x70);
    *(int *)(v4 + 0xE4) = v5;
    *(int *)v5 = v4;

    int v11 = a1[1];
    int v12 = a1[16];
    int v14 = a1[0];
    int *base = (int *)(v4 + 0x2C);
    memset(base, 0, 0x90);
    base[1]  = v5;                          // v4 + 0x30
    base[3]  = *(int *)v5;                 // v4 + 0x38 = host
    base[4]  = 6;                           // v4 + 0x3C
    base[0x5C / 4] = v14;                   // v4 + 0x88
    base[0x64 / 4] = 1;                     // v4 + 0x90
    base[0x60 / 4] = v11;                   // v4 + 0x8C
    base[0x6C / 4] = v11;                   // v4 + 0x98
    base[0x70 / 4] = v11;                   // v4 + 0x9C
    base[0x78 / 4] = 317;                   // v4 + 0xA4
    base[0x8C / 4] = v12;                   // v4 + 0xB8
    base[0x68 / 4] = (int)KoreReturnsOne;   // v4 + 0x94 = sub_5D7A10
    (void)KoreBuildValueStack((int)base);           // sub_5F7CB0(base)
    (void)KoreSetupRecordTableBuffers(v5);          // sub_5DEA70 (usercall, ESI=v5)

    int v7 = a1[11];
    *(int *)(v4 + 0xC0) = 0;
    *(int *)(v4 + 0xC4) = v7 - 1;
    int wbuf = KoreVmHeapAlloc(v5, 4 * v7);
    *(int *)(v4 + 0xBC) = wbuf;
    if (wbuf != 0)
        memset((void *)wbuf, 0, 4 * v7);
    *(int *)(v4 + 0xC8) = 0;
    if (a1[14] != 0)
        (void)KoreSetupContinuation(v5);           // sub_5D7F50 (dead: a1[14] == 0)

    *(int *)(v4 + 0xD0) = 5;
    *(int *)(v4 + 0xCC) = KoreAllocHashTable(v5, 0, a1[9]);
    *(int *)(v4 + 0xDC) = KoreAllocHashTable(v5, 0, 0x10);
    *(int *)(v4 + 0xD4) = KoreVmHeapAlloc(v5, 0x40);
    *(unsigned short *)(v4 + 0xD8) = 0;
    *(unsigned short *)(v4 + 0xDA) = 0x10;
    *(int *)(v5 + 0x34) = 5;
    *(int *)(v5 + 0x30) = KoreAllocHashTable(v5, 0, a1[10]);
    (void)KoreRegisterBuiltinTable(v5, (int *)(v4 + 0xE8));   // sub_5DE9D0
    (void)KoreInternStateName(v5, (const char *)a1[8]);       // sub_5EF690
    *(int *)(v4 + 0x94) = a1[17];
    *(unsigned char *)((char *)(v4) + 0x90) = 0;
    return (int *)v5;
}

// sub_5D7F50 (0x5D7F50 - 0x5D7FC5) -- KoreSetupContinuation: build the module's
// 776-byte continuation-stack block (host + 0x290 / + 0x294 chain) and dispatch
// through the host's +0x94 handler.  Remaining stub: dead in this build (the
// config a1[14] word is 0, so KoreCreateLuaModule never calls it).
static int KoreSetupContinuation(int handle) { (void)handle; return 0; }

// sub_5DE9D0 (0x5DE9D0 - 0x5DEA6A) -- KoreRegisterBuiltinTable: intern the ~48
// builtin-library global names into the module's registry row (sub_5D6A40) and
// the ~10 builtins into the second row.  Remaining stub: the name-table fill
// (its intern / rdata-row callees) is unimplemented and unreached -- the VM is
// not running Lua in this build.
static int KoreRegisterBuiltinTable(int handle, int *row) { (void)handle; (void)row; return 0; }

// sub_5EF690 (0x5EF690 - 0x5EF8A3) -- KoreInternStateName: intern the module's
// state-name string (the a1[8] "Main State" / "Fable 3" literal) with the CRC32
// "kore" hash and publish the interned entry at the handle's +0x48 word.  The
// full CRC32 + intern body is a remaining stub: it only stores the literal
// (the published word is never dereferenced while the VM is not running).
static int *KoreInternStateName(int handle, const char *src)
{
    ((int *)handle)[18] = (int)src;
    return (int *)src;
}

// sub_5FA400 (0x5FA400 - 0x5FA507) -- KorePushClosureValue: push a closure value
// (fn, count, tag) onto the module's value stack (the Size[7] top) through the
// VM-heap allocation + debug-track path.  Remaining stub: unimplemented (the
// value-stack machinery is unreached while the VM is not running).
static void KorePushClosureValue(int mod, int fn, int count, unsigned short tag)
{ (void)mod; (void)fn; (void)count; (void)tag; }

// sub_5EE1A0 (0x5EE1A0 - 0x5EE2D4) -- KoreModuleSetParam: the module's command
// dispatcher (host = *handle, a2 the command, a3 the payload).  cmd 0 / 1 set /
// clear the host's +0x90 "Main State" flag; cmd 2 drives the registry heap grow
// (KoreHeapInitGrow, saving / restoring the +0x70 / +0x6C words); cmd 3 / 4
// return the host's +0x04 word split into KB / sub-KB; cmd 5 grows the registry
// (KoreGrowRegistry); cmd 6 / 7 swap the host's +0x88 / +0x8C slot and (for 7)
// mirror the value into the value-stack's +0x60 / +0x6C words.  [NOT
// byte-identical] placement-dependent (relative calls to KoreHeapInitGrow /
// KoreGrowRegistry).
static int KoreModuleSetParam(int mod, int cmd, int a3)
{
    unsigned char *h = *(unsigned char **)mod;     // the 1032-byte host
    switch (cmd)
    {
    case 0:  *(unsigned char *)((char *)(h) + 0x90) = 1;  return 0;
    case 1:  *(unsigned char *)((char *)(h) + 0x90) = 0;  return 0;
    case 2:
    {
        int inited;
        do
        {
            int (*f)(int) = (int (*)(int))(*(unsigned int *)(h + 0x94));
            unsigned char *v9 = (unsigned char *)((char *)(h) + 0x2C);
            do
            {
                f  = (int (*)(int))(*(unsigned int *)(h + 0x94));
                v9 = (unsigned char *)((char *)(h) + 0x2C);
            } while (f != 0 && f(*(unsigned int *)(h + 0x30)) != 0);
            int *v9p = (int *)v9;
            int v10  = v9p[28];
            v9p[28] = 10000;
            v9p[27] = 10000;
            inited  = KoreHeapInitGrow((int)v9, mod);
            v9p[28] = v10;
        } while (inited != 1);
        return 0;
    }
    case 3:  return (int)*(unsigned int *)(h + 0x04) / 1024;
    case 4:  return (int)*(unsigned int *)(h + 0x04) % 1024;
    case 5:  return KoreGrowRegistry((int)(h + 0x2C), mod, a3);
    case 6:  { int v = *(unsigned int *)(h + 0x88); *(unsigned int *)(h + 0x88) = a3; return v; }
    case 7:  {
        int v5 = a3;
        int v6 = *(unsigned int *)(h + 0x8C);
        int v7 = (int)(h + 0x2C);
        if (a3 <= 0) v5 = -1;
        *(unsigned int *)(h + 0x9C) = v5;
        *(int *)((unsigned char *)v7 + 96)  = v5;
        *(int *)((unsigned char *)v7 + 108) = v5;
        return v6;
    }
    default: return -1;
    }
}

// sub_5FD2D0 (0x5FD2D0 - 0x5FD30B) -- KoreRegisterLuaCallback: register a
// builtin-library callback on the module: push the closure (sub_5FA400) onto the
// value stack, store the (val, 2) pair at the Size[7] top, and insert the key-1
// row (KoreHashTableInsert).  Guarded: the module's Lua value-stack base
// (Size[7] = handle + 0x1C) is not (re)initialised in this build (KoreCreateLua
// Module leaves it 0), so the registration is a no-op here.
static int KoreRegisterLuaCallback(int mod, int fn, int val)
{
    int *Size = (int *)mod;
    if (Size[7] == 0)
        return 0;
    KorePushClosureValue(mod, fn, 0, 0);              // sub_5FA400 (stub)
    int *v3 = (int *)Size[7];
    *v3 = val;
    v3[1] = 2;
    Size[7] = (int)(v3 + 2);
    // The original's final step (sub_5EC960) invokes the just-pushed closure to
    // run the library's setup.  Here the closure push (sub_5FA400) is a stub and
    // the value slot is empty, and the VM does not run Lua in this build, so the
    // invocation is a no-op.
    (void)fn;
    return 0;
}

// sub_629460 (0x629460 - 0x629563) -- KoreRegisterBuiltins: install the module's
// builtin Lua functions (dofile / pairs / string.find / regfind, the two builtin
// closures sub_629200 / sub_629370, and the string.find C-function via
// sub_5E4EE0), then zero the value-stack tail.  Guarded: a no-op while the module's
// Lua value stack (Size[7]) is not initialised in this build.
static unsigned int KoreRegisterBuiltins(int mod)
{
    int *Size = (int *)mod;
    if (Size[7] == 0)
        return 0;
    KoreBuiltinInitStack(mod);                        // sub_629100 (stub)
    KoreRegisterBuiltinClosure(mod, (int)KoreBuiltinA, 0);   // sub_5FD310(mod, sub_629200, 0)
    KoreRegisterBuiltinName(mod, -10002, "dofile");          // sub_4076D0
    KoreRegisterBuiltinName2(mod, "kpairs");                 // sub_407760
    int v1 = *(Size + 7) - 8;
    if ((unsigned int)v1 >= (unsigned int)Size[8] && (*(int *)(v1 + 4) == 10 || *(int *)(v1 + 4) == 9))
        KoreRegisterBuiltinName(mod, -10002, "pairs");
    else
        *(Size + 7) -= 8;
    KoreRegisterBuiltinName2(mod, "string");                 // sub_407760
    int v3 = Size[7];
    int v4 = *(int *)(v3 - 8);
    int v5 = *(int *)(v3 - 4);
    KoreAppendString(mod, "find", 4);                     // sub_407070
    __int64 v6 = KoreBuiltinStringOp(mod, v4, v5, *(int *)(Size[7] - 8), *(int *)(Size[7] - 4)); // sub_5E4EE0
    int *v7 = (int *)(Size[7] - 8);
    *v7 = (int)v6;
    v7[1] = (int)(v6 >> 32);                              // the pair's type word (the original's edx)
    Size[7] = (int)(v7 + 2);
    KoreRegisterBuiltinName(mod, -2, "regfind");           // sub_4076D0
    KoreRegisterBuiltinClosure(mod, (int)KoreBuiltinB, 0);   // sub_5FD310(mod, sub_629370, 0)
    KoreRegisterBuiltinName(mod, -2, "find");              // sub_4076D0
    unsigned int result = (unsigned int)Size[7];
    unsigned int i = (unsigned int)Size[8];
    for (; result < i; result += 8)
        *(int *)(result + 4) = 0;
    Size[7] = (int)i;
    return result;
}

// ---- sub_629460's builtin-registration leaves (stubs; the value-stack
//      machinery is unreached while the VM is not running) ----
static void  KoreBuiltinInitStack(int mod) { (void)mod; }                            // sub_629100
void  KoreRegisterBuiltinClosure(int mod, int fn, int v) { (void)mod; (void)fn; (void)v; } // sub_5FD310
static void  KoreRegisterBuiltinName(int mod, int key, const char *name) { (void)mod; (void)key; (void)name; } // sub_4076D0
// sub_407760 (0x407760 - 0x4077D8) -- KoreRegisterBuiltinName2: intern a
// builtin name over the module's own +0x30 / +0x34 pair and push the resulting
// string cell.  The pair (module[0x30], module[0x34]) feeds the builtin string
// op (sub_5E4EE0) together with the freshly interned cell, and the op's result
// overwrites that cell in place -- the cell keeps the pushed position, so the
// net effect on the value stack is ONE pushed cell (the cursor is +8 on
// return, which is what every caller's cursor accounting depends on).  cdecl,
// two stack arguments (the module, the name -- a null name stamps {0, 0} and
// advances the cursor 8 without interning).  [NOT byte-identical]
// placement-dependent.
static int KoreRegisterBuiltinName2(int mod, const char *name)
{
    int *vm = (int *)mod;
    int pairValue = vm[12];                                    // the module's +0x30 word
    int pairTag   = vm[13];                                    // the module's +0x34 word

    if (name != NULL)
        (void)KoreAppendString(mod, name, (int)strlen(name));  // sub_407070
    else
    {
        int *cell = (int *)vm[7];
        cell[1] = 0;
        vm[7] = (int)((char *)cell + 8);
    }

    int *cell = ((int *)vm[7]) - 2;                            // the cell the push just made
    int a4 = cell[0];
    int a5 = cell[1];
    __int64 result = KoreBuiltinStringOp(mod, pairValue, pairTag, a4, a5);   // sub_5E4EE0
    cell[0] = (int)result;
    cell[1] = (int)(result >> 32);                           // the original stores edx (the result's type word)
    vm[7] = (int)((char *)cell + 8);
    return (int)result;
}
// ---- sub_5E4EE0 (KoreBuiltinStringOp): the builtin string op is implemented
//      below, right after KoreLookupStringRegistry (the helper it calls). ----
static int   KoreBuiltinA(void) { return 0; }                                          // sub_629200
static int   KoreBuiltinB(void) { return 0; }                                          // sub_629370

// ---- the six builtin-library registration callbacks CreateLuaModule hands to
//      sub_5FD2D0: they are stored as function pointers (invoked later when the
//      Lua module runs the corresponding library setup), so they exist here only
//      to be addressable.  Remaining stubs (the VM is not running in the test). ----
static int KoreLibBase(void)    { return 2; }      // sub_601EF0 (base library: _G / _VERSION / coroutine)
static int KoreLibTable(void)   { return 1; }      // sub_600530 (table library)
static int KoreLibString(void)  { return 1; }      // sub_6003E0 (string library)
static int KoreLibMath(void)    { return 1; }      // sub_5FFD10 (math library)
static int KoreLibPackage(void) { return 1; }      // sub_5FFF00 (package library)
static int KoreLibDebug(void)   { return 1; }      // sub_5FED80 (debug library)

// ---- the script-object memory report (the KoreLuaAlloc OOM expand path's
//      stats dump; the OOM path itself is still a stub -- see KoreLuaAlloc
//      below) ----

// The live-object counters the report reads (all zero in this build -- the
// constructors / GC handlers that bump them, CI32Vector2Constructor 0x62B7C0 /
// Vector3Constructor 0x62B840 / Box2DConstructor 0x62BA70 and their GC
// siblings, are no-op stubs), and the CScriptSearchHandle registry the
// memory total walks:
static int g_dword_1DBDBA4 = 0;    // 0x1DBDBA4: live CLuaI32Vector2Wrapper count
static int g_dword_1DBDBA8 = 0;    // 0x1DBDBA8: live CLuaVector3Wrapper count
static int g_dword_1DBDBB0 = 0;    // 0x1DBDBB0: live CLua2DBoxIWrapper count
static int g_dword_1DC265C = 0;    // 0x1DC265C: live CEntityScriptHandle count
static int g_dword_1DC4AFC = 0;    // 0x1DC4AFC: search-handle registry handle count
static int g_dword_1DC4B00 = 0;    // 0x1DC4B00: search-handle registry object
static int g_dword_1DC4B14 = 0;    // 0x1DC4B14: search-handle registry list sentinel

// SharedSlotAppendSlot (0x1A01940) -- module-local extern: the gamemain.cpp
// split's private API (declared in gamemain_internal.h, which this module does
// not include).  thiscall in the original (the dst slot in ECX): detach +
// append the src string onto dst, or adopt the src block when dst is null.
extern F3SharedBuffer **SharedSlotAppendSlot(F3SharedBuffer **dst, F3SharedBuffer **src);

// SharedSlotFormat (0x1A01670) -- the module-private copy defined further down
// this file (forward decl for the report builder below).
static F3SharedBuffer **SharedSlotFormat(F3SharedBuffer **out, const char *fmt, ...);

// sub_777D60 (0x777D60 - 0x777DFD) -- CalcScriptSearchHandleMemory: total bytes
//  charged by the CScriptSearchHandle registry
//  [NOT byte-identical] placement-dependent (the __invalid_parameter_noinfo
//  IAT calls + the __security_check_cookie prologue) and refs the high-VA
//  registry globals at their original VAs.
//
//  int (void) -- cdecl, no arguments.  Sole caller: FormatScriptObjectMemoryStats
//  (0x627A7E).
//
//  total = 8 * g_dword_1DC4AFC (the registry's per-handle base charge), then
//  per node of the registry list (sentinel at g_dword_1DC4B14, nodes linked
//  through node[0], the handle value at node[2]): total += 8 * *(value+0x18)
//  + 56.  The original's __invalid_parameter_noinfo calls are iterator-verify
//  no-ops (the registry global is compared against itself / null) and are not
//  reproduced.
static int CalcScriptSearchHandleMemory(void)
{
    int total = 8 * g_dword_1DC4AFC;
    int node  = g_dword_1DC4B14;                    // the sentinel's first node
    while (node != g_dword_1DC4B14)
    {
        int value = *((int *)node + 2);             // node[2]: the handle value
        total += 8 * *(int *)(value + 24) + 56;
        node = *(int *)node;                        // node[0]: the next node
    }
    return total;
}

// sub_627A30 (0x627A30 - 0x627E07) -- FormatScriptObjectMemoryStats: the
//  engine's script-object memory report (built by the KoreLuaAlloc OOM expand
//  path before its DebugBreak)
//  [NOT byte-identical] placement-dependent (the relative E8 calls into the
//  shared-slot helpers / CalcScriptSearchHandleMemory + the
//  __security_check_cookie prologue) and refs the high-VA counter globals and
//  .rdata literals at their original VAs.
//
//  long (void) -- cdecl, no arguments.  Sole caller: KoreLuaAlloc's OOM
//  expand path (0x628E25, which discards the result).
//
//  Builds (into a local shared-slot accumulator, released at the end and
//  returned) the five-line report over the live-object counters read up front
//  (the original pre-computes 8x / 16x / 24x the counts and calls
//  CalcScriptSearchHandleMemory before the first InitSharedSlot):
//    "CLuaI32Vector2Wrapper: Number: %d\tMemory usage: %d\n"   (8 bytes each)
//    "CLuaVector3Wrapper: Number: %d\tMemory usage: %d\n"      (16 bytes each)
//    "CLua2DBoxIWrapper: Number: %d\tMemory usage: %d\n"       (16 bytes each)
//    "CEntityScriptHandle: Number: %d\tMemory usage: %d\n"     (24 bytes each)
//    "CScriptSearchHandle: Memory usage: %d\n"                 (the registry total)
//  Each "Number" line is SharedSlotConcatLiteral(lit, formatted count) appended
//  to the report; each "Memory usage" line is the same with the pre-multiplied
//  byte count, then MakeSettingsFilePath(base, "\n") appends the newline
//  before the append.  The scratch-slot reuse pattern of the original (its
//  line slots rotate through four stack cells, some released without ever
//  being Init'd) is functionally collapsed to one num / line / line2 scratch
//  trio -- the built string and the release balance per block are identical.
static long FormatScriptObjectMemoryStats(void)
{
    // Read the counters up front, as the original does (its setup block runs
    // before the first InitSharedSlot).
    int countI32V2 = g_dword_1DBDBA4;
    int countV3    = g_dword_1DBDBA8;
    int countBox2D = g_dword_1DBDBB0;
    int countEnt   = g_dword_1DC265C;
    int searchMem  = CalcScriptSearchHandleMemory();

    F3SharedBuffer *report = 0;                     // the accumulator (var_8)
    F3SharedBuffer *num    = 0;                     // the "%d" scratch (var_24)
    F3SharedBuffer *line   = 0;                     // the concat scratch
    F3SharedBuffer *line2  = 0;                     // the +"\n" final line
    InitSharedSlot(&report);

    // CLuaI32Vector2Wrapper (8 bytes each)
    InitSharedSlot(&num);
    SharedSlotFormat(&num, "%d", countI32V2);
    SharedSlotAppendSlot(&report, SharedSlotConcatLiteral(&line, "CLuaI32Vector2Wrapper: Number: ", &num));
    ReleaseSharedSlot(&line);
    ReleaseSharedSlot(&num);
    InitSharedSlot(&num);
    SharedSlotFormat(&num, "%d", 8 * countI32V2);
    SharedSlotAppendSlot(&report, MakeSettingsFilePath(&line2, SharedSlotConcatLiteral(&line, "\tMemory usage: ", &num), "\n"));
    ReleaseSharedSlot(&line2);
    ReleaseSharedSlot(&line);
    ReleaseSharedSlot(&num);

    // CLuaVector3Wrapper (16 bytes each)
    InitSharedSlot(&num);
    SharedSlotFormat(&num, "%d", countV3);
    SharedSlotAppendSlot(&report, SharedSlotConcatLiteral(&line, "CLuaVector3Wrapper: Number: ", &num));
    ReleaseSharedSlot(&line);
    ReleaseSharedSlot(&num);
    InitSharedSlot(&num);
    SharedSlotFormat(&num, "%d", 16 * countV3);
    SharedSlotAppendSlot(&report, MakeSettingsFilePath(&line2, SharedSlotConcatLiteral(&line, "\tMemory usage: ", &num), "\n"));
    ReleaseSharedSlot(&line2);
    ReleaseSharedSlot(&line);
    ReleaseSharedSlot(&num);

    // CLua2DBoxIWrapper (16 bytes each)
    InitSharedSlot(&num);
    SharedSlotFormat(&num, "%d", countBox2D);
    SharedSlotAppendSlot(&report, SharedSlotConcatLiteral(&line, "CLua2DBoxIWrapper: Number: ", &num));
    ReleaseSharedSlot(&line);
    ReleaseSharedSlot(&num);
    InitSharedSlot(&num);
    SharedSlotFormat(&num, "%d", 16 * countBox2D);
    SharedSlotAppendSlot(&report, MakeSettingsFilePath(&line2, SharedSlotConcatLiteral(&line, "\tMemory usage: ", &num), "\n"));
    ReleaseSharedSlot(&line2);
    ReleaseSharedSlot(&line);
    ReleaseSharedSlot(&num);

    // CEntityScriptHandle (24 bytes each)
    InitSharedSlot(&num);
    SharedSlotFormat(&num, "%d", countEnt);
    SharedSlotAppendSlot(&report, SharedSlotConcatLiteral(&line, "CEntityScriptHandle: Number: ", &num));
    ReleaseSharedSlot(&line);
    ReleaseSharedSlot(&num);
    InitSharedSlot(&num);
    SharedSlotFormat(&num, "%d", 24 * countEnt);
    SharedSlotAppendSlot(&report, MakeSettingsFilePath(&line2, SharedSlotConcatLiteral(&line, "\tMemory usage: ", &num), "\n"));
    ReleaseSharedSlot(&line2);
    ReleaseSharedSlot(&line);
    ReleaseSharedSlot(&num);

    // CScriptSearchHandle (memory only -- no count line)
    InitSharedSlot(&num);
    SharedSlotFormat(&num, "%d", searchMem);
    SharedSlotAppendSlot(&report, MakeSettingsFilePath(&line2, SharedSlotConcatLiteral(&line, "CScriptSearchHandle: Memory usage: ", &num), "\n"));
    ReleaseSharedSlot(&line2);
    ReleaseSharedSlot(&line);
    ReleaseSharedSlot(&num);

    return ReleaseSharedSlot(&report);
}

// ---- the module host's config-referenced code words (addressable stubs) ----
// sub_628DB0 (0x628DB0 - 0x628E49) -- KoreLuaAlloc: the module host's allocator
// (the config a1[4] slot, called as alloc(ctx, src, size, dstSize)).  It routes
// through the game heap (sub_717960 in the original); a (src==0 && dstSize==0)
// request is a no-op (returns 0), otherwise it allocates dstSize bytes.  The
// OOM expand path (sub_673C50 / sub_673F30 / sub_6F0070 / KoreModulePacing re-alloc,
// then a FormatScriptObjectMemoryStats() (sub_627A30, now implemented above) +
// DebugBreak on a second miss) is a remaining stub: the game heap is not under
// pressure in this build.
static int KoreLuaAlloc(int a1, void *src, size_t srcSize, size_t dstSize)
{
    if (src == 0 && dstSize == 0)
        return 0;
    int v6 = (int)LHAlloc((unsigned int)dstSize);   // sub_717960
    (void)a1; (void)srcSize;
    return v6;
}
static int KoreLuaPanic(int a1) { (void)a1; return 0; }                                                        // sub_628100 (the panic handler)
static int KoreLocD00000(void) { return 0; }                                                                  // loc_D00000 (config a1[3] code ref)

// sub_629570 (0x629570 - 0x629655) -- CreateLuaModule: build the engine's
// "Fable 3" Lua module (the 1032-byte KoreVM host + 112-byte handle) and
// register its builtin libraries.  [NOT byte-identical] placement-dependent
// (relative calls to the module builder / callback-register / builtin-register
// helpers) and refs high-VA rdata (the "Fable 3" literal, loc_D00000, and the
// dword_1DBDB98 allocator-context word).
//
//  void *CreateLuaModule(void)
//
//  Runs the one-time VM-heap object init (KoreEnsureLuaHeapObject, sub_717A80),
//  seeds the 18-word config record (KoreInitModuleConfig, sub_5F1BB0) and
//  overwrites the engine-specific fields (the two 200-word buffer words, the
//  loc_D00000 / sub_628DB0 / sub_628100 code refs, the "Fable 3" state name,
//  the 512 / 0x10000 limits and the dword_1DBDB98 allocator context).  The
//  module is then built (KoreCreateLuaModule, sub_5F7FA0), the "Main State"
//  flag set (KoreModuleSetParam(mod, 0, 0), sub_5EE1A0), the six builtin-library
//  callbacks registered (KoreRegisterLuaCallback, sub_5FD2D0) and the builtin
//  functions installed (KoreRegisterBuiltins, sub_629460).  Returns the 112-byte
//  handle block (whose first word is the 1032-byte host).
static void *CreateLuaModule(void)
{
    int cfg[18];
    KoreEnsureLuaHeapObject();              // sub_717A80
    (void)KoreInitModuleConfig(cfg);        // sub_5F1BB0
    cfg[0]  = 200;
    cfg[1]  = 200;
    cfg[2]  = (int)KoreLocD00000;           // loc_D00000
    cfg[4]  = (int)KoreLuaAlloc;            // sub_628DB0 (the Lua allocator)
    cfg[6]  = (int)KoreLuaPanic;            // sub_628100 (the panic handler)
    cfg[8]  = (int)"Fable 3";
    cfg[10] = 0x200;                        // 512
    cfg[11] = 0x10000;
    cfg[14] = g_dword_1DBDB98;
    int *mod = KoreCreateLuaModule(cfg);    // sub_5F7FA0
    (void)KoreModuleSetParam((int)mod, 0, 0);   // sub_5EE1A0
    (void)KoreRegisterLuaCallback((int)mod, (int)KoreLibBase, 0);     // sub_5FD2D0(mod, sub_601EF0, 0)
    (void)KoreRegisterLuaCallback((int)mod, (int)KoreLibTable, 0);    // sub_5FD2D0(mod, sub_600530, 0)
    (void)KoreRegisterLuaCallback((int)mod, (int)KoreLibString, 0);   // sub_5FD2D0(mod, sub_6003E0, 0)
    (void)KoreRegisterLuaCallback((int)mod, (int)KoreLibMath, 0);     // sub_5FD2D0(mod, sub_5FFD10, 0)
    (void)KoreRegisterLuaCallback((int)mod, (int)KoreLibPackage, 0);  // sub_5FD2D0(mod, sub_5FFF00, 0)
    (void)KoreRegisterLuaCallback((int)mod, (int)KoreLibDebug, 0);    // sub_5FD2D0(mod, sub_5FED80, 0)
    (void)KoreRegisterBuiltins((int)mod);             // sub_629460
    return (void *)mod;
}

// ============================================================
//  DestroyLuaModule  (0x6281B0 - 0x6281B5)  -- release the engine's
//  "Fable 3" Lua module (the 1032-byte KoreVM host)
//  [NOT byte-identical] the original is a 5-byte near `jmp sub_5EDFE0`
//  thunk; that tail jump is rebased to the build's DestroyLuaModuleBody,
//  so the E9 displacement differs. A plain C tail call (the forward)
//  emits the same single-jmp shape under /O2.
//
//  void DestroyLuaModule(int luaModule)
//
//  The counterpart of CreateLuaModule (sub_629570). Called by
//  ReinitEngineLua (0x61A4BA, when the +0xBC module is rebuilt) and
//  CGameEngineCleanup (0x61AF0C, post-pump teardown) to release the old
//  Lua module: it forwards the module pointer to the body sub_5EDFE0
//  (DestroyLuaModuleBody), which marks the VM released, dumps its stats,
//  frees the memory-allocation list, runs the finalise step, and
//  deallocates the 1032-byte block through the VM's own heap-dealloc
//  function. (Shared declaration in gameengine.h; both call sites use it.)
// ============================================================
// sub_5D3680 (0x5D3680 - 0x5D372D) -- KoreFindFreeBlock: locate a free
// block of the requested (float) size in the KoreVM block table.  obj is
// the VM allocator object {+0x04 index mask, +0x08 20-byte block table};
// a block-table row is {+0x00 float size, +0x04 state, +0x08 value,
// +0x0C in-use flag, +0x10 next}.  The probe index is
// mask & (int)(float)size (the original truncates through the x87);
// a row matches when state == 3 and its stored float equals the request,
// otherwise the row's next pointer (block offset from the table / 20) is
// followed.  Returns the block index, or -4 (0xFFFFFFFC) when the chain
// is exhausted or unwinds to -4.  thiscall + retn 4 hybrid in the
// original (obj in ECX, size on the stack); a plain free function here.
static int KoreFindFreeBlock(int obj, int size)
{
    int mask   = *(int *)(obj + 4);
    int blocks = *(int *)(obj + 8);
    int idx    = ((int)(float)size) & mask;
    for (;;)
    {
        int state = *(int *)(blocks + idx * 20 + 4);
        int fsize = *(int *)(blocks + idx * 20);
        if (state == 3 && (float)size == (float)fsize)
            return idx;
        int next = *(int *)(blocks + idx * 20 + 16);
        if (next == 0)
            return 0xFFFFFFFC;
        idx = (next - blocks) / 20;
        if (idx == 0xFFFFFFFC)
            return 0xFFFFFFFC;
    }
}

// sub_5D97E0 (0x5D97E0 - 0x5D9937) -- KoreFindFirstFreeAlloc: find the
// first free allocation index in the VM's registry allocator (the vm+0xCC
// object, {+0x04 count field, +0x08 block table, +0x0C 8-byte item array
// {value, in-use flag}, +0x10 item count}).  When the item array is empty
// or its last item is in use the block table is probed instead: starting
// at size count+1 (KoreFindFreeBlock), doubling while the found block is
// still in use (a binary search between the last two sizes once the
// doubling overflows 0x7FFFFFFF -- or, past 0x7FFFFFFF, a linear scan
// from 1 + the in-use item count -- then the block's index is returned).
// Otherwise a binary search returns the first item whose flag is 0 (the
// in-use items are packed at the front).  The value KoreDumpVMStats
// prints as the "Registry Array Size".  thiscall free function in the
// original (obj in ECX, retn); a plain free function here.
// [NOT byte-identical] placement-dependent (relative calls to
// KoreFindFreeBlock).
static int KoreFindFirstFreeAlloc(int obj)
{
    int count = *(int *)(obj + 0x10);
    if (count > 0)
    {
        int items = *(int *)(obj + 0x0C);
        if (*(int *)(items + 8 * count - 4) == 0)
        {
            int result = 0;
            if (count > 1)
                while (count - result > 1)
                {
                    int mid = (result + count) >> 1;
                    if (*(int *)(items + 8 * mid - 4) != 0)
                        result = mid;
                    else
                        count = mid;
                }
            return result;
        }
    }
    if (*(int *)(obj + 4) == 0xFFFFFFFF)
        return count;
    int v5 = count;
    unsigned int v6 = (unsigned int)count + 1;
    int v7 = KoreFindFreeBlock(obj, (int)v6);
    int blocks = 0;
    if (v7 != 0xFFFFFFFC)
    {
        blocks = *(int *)(obj + 8);
        for (;;)
        {
            if (*(int *)(blocks + v7 * 20 + 12) == 0)
                break;
            v5 = (int)v6;
            v6 *= 2;
            if (v6 > 0x7FFFFFFFu)
            {
                int v9 = 1;
                if (count > 0)
                {
                    int p = *(int *)(obj + 0x0C);
                    while (*(int *)(p + 4) != 0)
                    {
                        ++v9;
                        p += 8;
                        if (v9 > count)
                            break;
                    }
                }
                while (KoreFindFreeBlock(obj, v9) == 0xFFFFFFFC)
                    ++v9;
                return v9 - 1;
            }
            v7 = KoreFindFreeBlock(obj, (int)v6);
            if (v7 == 0xFFFFFFFC)
                break;
        }
    }
    while (v6 - (unsigned int)v5 > 1)
    {
        int mid = (int)((v6 + (unsigned int)v5) >> 1);
        int v8 = KoreFindFreeBlock(obj, mid);
        if (v8 == 0xFFFFFFFC || *(int *)(blocks + v8 * 20 + 12) == 0)
            v6 = (unsigned int)mid;
        else
            v5 = mid;
    }
    return v5;
}

// sub_5DEB70 (0x5DEB70 - 0x5DEC12) -- KoreDumpVMStats: dump the KoreVM's
// stats through the VM's printf-like logger (vm+0x2B4, cdecl
// (module, format, ...)): the "KoreVM: %s" line (the module name from
// *(vm+0xE4)+0x48), the registry array size (KoreFindFirstFreeAlloc on
// the vm+0xCC registry allocator -- the original stashes the result in
// its own dead parameter slot and re-reads it for the line; a local is
// equivalent, the sole caller never re-reads the slot), the globals hash
// size (*( *(mod+0x30) )+4) + 1, the intern-string table (vm+0xC0
// allocated, vm+0xC4 + 1 used), the max memory allocated (vm+8 >> 10
// kilobytes), and a blank line.  [NOT byte-identical] placement-dependent
// (the relative call to KoreFindFirstFreeAlloc) and refs the six format
// strings at their original high VAs (0x01AE2DA0..0x01AE2E48).  mod is
// the module block; *mod is the VM every field below is read through
// (the original is `v2 = *a1`, then `*(_DWORD*)(*a1 + 204)` and friends).
// The vm == 0 guard keeps the stub-world (zeroed module block) a no-op
// where the original would fault.
static void KoreDumpVMStats(int mod)
{
    int *vm = (int *)*(int *)mod;
    if (vm == 0)
        return;
    int registrySize = KoreFindFirstFreeAlloc(vm[0xCC / 4]);
    typedef void (__cdecl *KoreLogFn)(int, const char *, ...);
    KoreLogFn log = (KoreLogFn)(void *)(unsigned int)vm[0x2B4 / 4];
    log(mod, "KoreVM:               %s\n", *(int *)(vm[0xE4 / 4] + 0x48) + 8);
    log(mod, "Registry Array Size:  %d\n", registrySize);
    log(mod, "Globals Hash Size:    %d\n", *(int *)(*(int *)(mod + 0x30) + 4) + 1);
    log(mod, "Intern String Table:  %d allocated, %d used\n", vm[0xC0 / 4], vm[0xC4 / 4] + 1);
    log(mod, "Max memory allocated: %d kilobytes\n", vm[8 / 4] >> 10);
    log(mod, "\n");
}
// sub_5D3370 (0x5D3370 - 0x5D33DD) -- KoreLookupStringTable: hash-chain
// search of the VM's 20-byte-row string table (thiscall + retn 12; the table
// object in ECX is {+0x04 mask, +0x08 row array}, a row is {+0x00 key,
// +0x04 hash, +0x08 value, +0x0C size, +0x10 next absolute row pointer}).
// Probe index = (key ^ ((key ^ (key>>3)) >> 5)) & mask; walk the chain until
// a row matches {key, hash} and copy {row+8, row+12} into the 8-byte out
// parameter; on exhaustion write the zero-initialized "no interned string"
// globals (dword_1DBCFE0 / dword_1DBCFE4, both image-zero) and return out.
// [NOT byte-identical] a thiscall + retn 12 hybrid in the original (declared
// object-first here) and refs the two high-VA globals.
static int KoreLookupStringTable(int table, int out, int key, int hash)
{
    int rows = *(int *)(table + 8);
    if (rows != 0)
    {
        int idx = (key ^ ((key ^ (key >> 3)) >> 5)) & *(int *)(table + 4);
        int *row = (int *)(rows + idx * 20);
        for (;;)
        {
            int next = row[4];
            if (row[0] == key && row[1] == hash)
            {
                *(int *)out = row[2];
                *(int *)(out + 4) = row[3];
                return out;
            }
            row = (int *)next;
            if (next == 0)
                break;
        }
    }
    *(int *)out = 0;       // dword_1DBCFE0 (zero-init "not found" global)
    *(int *)(out + 4) = 0; // dword_1DBCFE4
    return out;
}

// sub_60C5E0 (0x60C5E0 - 0x60C689) -- KoreLookupStringRegistry: the registry
// (odd-object) form of the interned-string lookup (thiscall + retn 16).
// obj's {+0x04 count, +0x1C 16-byte row array} is scanned for a row whose
// first word equals key; on a hit the row's +13 descriptor byte selects the
// result pair {obj word[desc], byte obj[16*(desc>>2) + (desc&3)]}. On a miss
// (or empty array) it falls back to the sub-table at obj+12 through
// KoreLookupStringTable (key, hash), or to the zero globals when that is
// null. [NOT byte-identical] a thiscall + retn 16 hybrid in the original
// (declared object-first here) and refs the two high-VA zero globals.
static int KoreLookupStringRegistry(int obj, int out, int key, int hash, int a4)
{
    (void)a4; // the 4 the sole caller pushes (dead in the original too)
    int count = *(int *)(obj + 4);
    if (count > 0)
    {
        int *row = (int *)(obj + 0x1C);
        for (int i = 0; i < count; ++i, row += 4)
        {
            if (*row == key && row != 0)
            {
                int desc = *(unsigned char *)(row + 13);
                *(int *)out = *(int *)(obj + 4 * desc);
                *(int *)(out + 4) = *(unsigned char *)(obj + 16 * (desc >> 2) + (desc & 3));
                return out;
            }
        }
    }
    int sub = *(int *)(obj + 12);
    if (sub != 0)
    {
        int tmp[2];
        (void)KoreLookupStringTable(sub, (int)tmp, key, hash);
        *(int *)out = tmp[0];
        *(int *)(out + 4) = tmp[1];
        return out;
    }
    *(int *)out = 0;       // dword_1DBCFE0 (zero-init "not found" global)
    *(int *)(out + 4) = 0; // dword_1DBCFE4
    return out;
}

// ---- sub_60C5E0 (0x60C5E0 - 0x60C689): the registry lookup (the tag-12
// path of the builtin string op).  The object's +0x04 word is a POINTER to a
// block whose [0] word is the row count and whose 16-byte rows live at
// block+0x18.  The 16-byte row's first word is the key; a hit reads the
// row's +0x0D descriptor byte (the tag this overflows off[18]), writes
// the obj's [desc] word (obj + 4*desc) into out[0] and the byte at
// obj + 4*(desc & ~3) + (desc & 3) into out[1].  On a miss (or an empty
// array) it falls back to the sub-table at obj+0x0C through
// KoreLookupStringTable, or the zero globals when that is null.
// [NOT byte-identical] placement-dependent and refs the two high-VA zero
// globals.  Declared thiscall-style (obj first) in the original.
static int KoreRegistryLookup(int obj, int out, int key, int hash)
{
    int *block = (int *)*(int *)(obj + 4);
    if (block != NULL)
    {
        int count = *(int *)block;
        if (count > 0)
        {
            int *row = (int *)(block + 6);   // the row array at block + 0x18
            for (int i = 0; i < count; ++i, row += 4)
            {
                if (row[0] == key)
                {
                    int desc = *(unsigned char *)(row + 13);
                    *(int *)out = *(int *)(obj + 4 * desc);
                    *(unsigned char *)(out + 4) = *(unsigned char *)(obj + 4 * (desc & ~3) + (desc & 3));
                    return out;
                }
            }
        }
    }
    int sub = *(int *)(obj + 12);
    if (sub != 0)
    {
        int tmp[2];
        (void)KoreLookupStringTable(sub, (int)tmp, key, hash);
        *(int *)out = tmp[0];
        *(int *)(out + 4) = tmp[1];
        return out;
    }
    *(int *)out = 0;       // dword_1DBCFE0 (zero-init "not found" global)
    *(int *)(out + 4) = 0; // dword_1DBCFE4
    return out;
}

// ---- sub_5E4EE0 (0x5E4EE0 - 0x5E4FBE): the builtin string op.  Tag 5
// (closure/string): KoreLookupStringTable(fetchedValue, out, key, hash).  Tag
// 12 (registry): KoreRegistryLookup.  Any other tag: the recursive __index
// chain (sub_5E45E0) -- a documented [remaining stub] (the deep gettable
// resolver sub_5E3290 is not reimplemented here).  [NOT byte-identical].
// Returns the {value, type} pair in eax:edx (every original caller stores
// both words into the result cell); the tag-5 / tag-12 / other dispatch
// tails into the gettable family (sub_5E4500 / sub_5E4570 / sub_5E45E0) on
// a lookup miss.
static __int64 KoreBuiltinStringOp(int mod, int a2, int a3, int a4, int a5)
{
    int out[2] = { 0, 0 };
    if (a3 == 5)
    {
        KoreLookupStringTable(a2, (int)out, a4, a5);
        if (out[1] != 0)
            return ((unsigned __int64)(unsigned int)out[1] << 32) | (unsigned int)out[0];
        // the fail path: sub_5E4500 -- the closure __index chain continues
        return KoreTableGetClosure(mod, a2, 5, a4, a5, 0, 32);
    }
    if (a3 == 12)
    {
        KoreRegistryLookup(a2, (int)out, a4, a5);
        if (out[1] != 0)
            return ((unsigned __int64)(unsigned int)out[1] << 32) | (unsigned int)out[0];
        // the fail path: sub_5E4570 -- the struct __index chain continues
        return KoreTableGetStruct(mod, a2, 12, a4, a5, 0, 32);
    }
    // any other tag: sub_5E45E0 -- the generic name resolver.  Remaining
    // stub: the per-type name cells (host + 8*type + 372) are not seeded in
    // this build (the name-registration family, e.g. KoreRegisterBuiltinTable
    // sub_5DE9D0, is a stub), so the resolver's name lookup always misses and
    // the panic-message formatter path it drives -- previously unreachable in
    // the engine test -- crashes in pre-existing machinery (KoreConcatValues
    // reads a clobbered nil cell during the heap grow the message allocation
    // drives).  Re-wire when the registration / formatter gaps land; the nil
    // pair keeps the previous observable behaviour.
    return 0;
}

// sub_5DDE20 (0x5DDE20 - 0x5DDE86) -- KoreLookupInternedString: resolve an
// interned string to the {pointer, size} qword (returned in {eax, edx}).
// The table is *(obj+0) + 0xE8 + 4*index; when obj's low bit is set the
// registry form is used (KoreLookupStringRegistry on obj & ~1 with index
// a3), otherwise the plain hash table (KoreLookupStringTable on obj with
// index a2). [NOT byte-identical] placement-dependent (relative calls).
static unsigned __int64 KoreLookupInternedString(int obj, int idxEven, int idxOdd)
{
    int out[2];
    if (obj & 1)
    {
        int table = *(int *)(*(int *)obj + 4 * idxOdd + 0xE8);
        (void)KoreLookupStringRegistry(obj & ~1, (int)out, obj, table, 4);
    }
    else
    {
        int table = *(int *)(*(int *)obj + 4 * idxEven + 0xE8);
        (void)KoreLookupStringTable(obj, (int)out, table, 4);
    }
    return ((unsigned __int64)(unsigned int)out[1] << 32) | (unsigned int)out[0];
}

// sub_5DA0A0 (0x5DA0A0 - 0x5DA14F) -- KoreSwapTableContext: swap the 12-word
// {+0x04..+0x2C} block + the +0x48 word between two 80-byte VM table-context
// objects (a pure word exchange; the original is a usercall taking the two
// objects in EAX/ECX and returns the first). [NOT byte-identical] a plain
// C++ reimplementation of the swap (the original is call-free 175 bytes).
static void KoreSwapTableContext(int a, int b)
{
    int *pa = (int *)a, *pb = (int *)b;
    int t;
    int i;
    for (i = 1; i <= 11; ++i)
    {
        t = pa[i]; pa[i] = pb[i]; pb[i] = t;
    }
    t = pa[18]; pa[18] = pb[18]; pb[18] = t;
}

// ============================================================
//  KorePanicTraceback  (0x5F1A20 - 0x5F1BA6)  and its full
//  reachable closure -- the "Kore Panic" traceback printer.
//
//  When the VM heap OOM-expands past its last-resort handler the
//  error path (sub_5F1C30) dispatches here to dump the current
//  VM state: the main / state names, the unprotected error string
//  (the top of the value array, reformatted through the float /
//  string interning), and a full function / local traceback (one
//  "Function ... Line ..." line per frame plus the local variable
//  of each frame).  The whole path is dead in the stub world (the
//  VM heap never actually grows or panics), but it is reimplemented
//  faithfully here: every reachable frame / source / string-intern
//  / value-format helper is implemented per IDA, and only the deep
//  local-dump table machinery (the 'L' / 'f' branches of the frame
//  fillers, which the "Snlu" flag string never reaches) is left as
//  documented stubs.
//  [NOT byte-identical] placement-dependent (relative calls to the
//  VM-printf at *a1+692, the frame fillers, the intern / alloc
//  helpers) and it references the high-VA string slots
//  unk_1ADDF7E / unk_1ADDF7F / unk_1ADDF82 (all empty strings).
// ============================================================

// The VM-printf dispatch slot (a1+692) takes (this, format, ...).
typedef int (*KoreVprintfFn)(int, const char *, ...);

// ROL / ROR helpers for the KoreVM string hash (the seed constant
// 0x6B6F7265 == "kore" little-endian).
static unsigned int KROL(unsigned int x, int s) { return (x << s) | (x >> (32 - s)); }
static unsigned int KROR(unsigned int x, int s) { return (x >> s) | (x << (32 - s)); }

// Forward declarations for the reachable closure.
int           KoreFormatValue(int table, int valuePtr, int *outLen);   // sub_5EF090 (exported via luavm.h)
static int    KoreResolveFrameIndex(int table, int frameNo, int *fr);  // sub_5D9240
static int    KoreResolveFrameInfo(int table, const char *flags, int *fr); // sub_5E1520
static int    KoreGetLocalName(int table, int *fr, int localIndex);    // sub_5D8D50
static int    KoreFillLuaFrame(int *fr, int table, int desc, const char *flags); // sub_5E1280
static int    KoreFillCFrame(int *fr, int table, int desc, const char *flags);   // sub_5D9090
static int    KoreSourceVarName(int table, int *fr);                    // sub_5D8DE0
static int    KoreBuildSourceDesc(int *fr);                             // sub_5D2430
static int    KoreVsnprintf(char *buf, unsigned int cnt, const char *fmt, ...); // sub_5D1390
static int    KoreStrncpy(char *dst, unsigned int size, const char *src);        // sub_5D1330
static int   *KoreInternString(int *table, int vmcore, const void *src, int size, unsigned int hash); // sub_5EEED0
static int    KoreFloatToDec(double value, char *buf, unsigned int bufCount); // sub_5D83D0
static int    KoreNumberToString(int vmcore, int index);              // sub_5DC000
static int    KoreRehashInterned(int *table, int vmcore);               // sub_5EEC00
static int   *KoreAllocVmMem(int vmcore, unsigned int size);            // sub_5DA410
static int    KoreVmAlloc(int vmcore, int size);                        // sub_5DA4F0 (VM-heap bump alloc)
static int    KoreFrameLocalBase(int *fr, int table);                   // sub_5D8D30
static int    KoreFrameLocalRange(int table, int frameIndex);           // sub_5D2860
static int    KoreFrameRowValid(int table, int frameIndex);             // sub_5D27D0
static int    KoreFrameRowEntry(int table, int frameIndex);             // sub_5D2810
static int    KoreLocalNameAt(int offset, int localIndex, int descriptor); // sub_5D23E0
static int    KoreFrameLocalStart(int table, int frameIndex);           // sub_5D2710
static int    KoreFrameLocalEnd(int table, int frameIndex);             // sub_5D2740
// 'L' / 'f' local-dump table machinery (the table-set cluster below is
// implemented; the rest remain documented stubs, not reached by the "Snlu"
// flag string in the panic path):
static void   KoreReallocValueStack(int thisObj, int vmcore, int extra); // sub_5DD730
static int    KoreAllocHashTable(int registry, int rows, int buckets);  // sub_5DDC90
static int    KoreTableSet(int table, int vmcore, int key, int value);   // sub_5E7400
static int    KoreTablePanic(int vmcore, const char *format, ...);      // sub_5E2580
// The setjmp/longjmp-guarded "call a value" handler cluster (implemented with
// KoreHashTableInsert / sub_5EC960 below):
static void   KoreRotateValueStackTop(int table, int n);                 // sub_407540
static int    KoreGrowContinuationStack(int obj, int vmcore);            // sub_5DD8C0
static void   KoreReverseValuePairs(int p, int count);                   // sub_60F9C0
static int    KoreGrowHashTableRows(int obj, int vmcore, int newCount);  // sub_5DDC20
static int    KoreResizeHashTable(int obj, int vmcore, int newRows, int hashBits); // sub_5E2BD0
static int    KoreCopyTableRows(int obj, int vmcore, int start, int count, int src); // sub_5E4FC0
static int    KoreCreateUpvalueTable(int obj, int vmcore, int closure, int dst, int src); // sub_5E7EF0
static int    KoreNormalizeValue(int table, int v, int top);             // sub_5DDED0
static int    KorePushCFrame(int obj, int vmcore, int retPos, int v, int newTop, int valIdx); // sub_612D50
static int    KorePushClosureFrame(int obj, int vmcore, int retPos, int v, int top, int valIdx); // sub_612BB0
static int    KoreReturnFromClosure(int obj, int vmcore, int v, int rpos);          // sub_5E8FA0
static int    KorePopCFrame(int obj, int table, int rv);                 // sub_60BBD0
static int    KoreRunCode(int table, int code, int arg2);                // sub_5E9AA0 (interpreter)
static int    KoreInvokeValue(int table, int argCount, int retPos, int valIdx); // sub_5EC770
// The VM error-message / panic formatter closure (KoreTablePanic and friends):
static int    KoreRaisePanic(int vmcore, int code);                     // sub_5F1C30
static void   KoreFormatMessage(int vmcore, const char *format, const char *suffix, va_list args); // sub_5E24E0
static int    KoreMessagePrefix(int vmcore, int frameNo);               // sub_5E19D0
static int    KoreVmVprintf(int vmcore, const char *format, ...);       // sub_5DBFE0
static int    KoreVmSprintf(int vmcore, const char *format, void *arglist); // sub_5D7A90
static int    KoreInternPush(int vmcore, const void *src, int len, unsigned int hash); // sub_5D2A50
static int    KoreAppendString(int vmcore, const void *src, int len);   // sub_407070
static void   KoreStackTraceback(int vmcore, int frameNo, int startFrame, int endFrame); // sub_5E1AA0
static void   KoreConcatValues(int vmcore, int n);                       // sub_5DC2B0
static int    KoreInternBuffer(int vmcore, int *buf, int len);           // sub_5DA6F0
static int   *KoreInsertInterned(int *table, int vmcore, int *buf, int len); // sub_5D6A40
static int    KoreTableEnsureRow(int table, int vmcore, int key, int value); // sub_5E5040
static int    KoreFindEmptyRow(int table);                              // sub_5D3640
static int    KoreRowRelocateHash(int mask, int key, int type);         // sub_5D3120
static int    KoreProfileIntegerKey(int pair, int counters);            // sub_5D2FB0
static int    KoreScanResizeProfile(int counters, int *total);          // sub_5D37B0
static int    KoreTableResize(int table, int vmcore, int key);          // sub_5E3F20
static int    KoreEnsureBackingTable(int table, int vmcore, int rows, int buckets, int key); // sub_610CA0
static void   KoreArraySet(int table, int vmcore, int index, int value); // sub_5D3210
static void   KoreDebugMarkDirty(int flags, int key);                    // sub_5F7E10
static void   KoreSetInstanceField(int obj, int vmcore, int field, int slot); // sub_6146A0
static int    KoreDebugTrackAppend(int obj, int *value);               // sub_5F7D80
// Existing VM-heap helpers defined later in this translation unit:
static int    KoreHeapBlockAlloc(int obj, int size);                    // sub_5DA1C0
static int    KoreGrowRegistry(int obj, int size, int vmcore);          // sub_5EE150
static int    KoreVmAllocExpand(int vmcore, int size);                  // sub_5F6420
static int    KoreVmHeapAlloc(int vmcore, int size);                    // sub_5EEAE0
static int    KoreReleaseAllocNode(int list, int node, int vmcore);     // sub_5ED860

// ---- sub_5D1390: the vsnprintf wrapper (returns BufferCount on a
// negative truncation result, matching the original's contract). ----
static int KoreVsnprintf(char *buf, unsigned int cnt, const char *fmt, ...)
{
    va_list va;
    va_start(va, fmt);
    int result = vsnprintf(buf, cnt, fmt, va);
    va_end(va);
    if (result < 0)
        return (int)cnt;
    return result;
}

// ---- sub_5D1330: the strncpy wrapper (null-terminates at size-1). ----
static int KoreStrncpy(char *dst, unsigned int size, const char *src)
{
    if (size != 0)
    {
        (void)strncpy(dst, src, size - 1);
        dst[size - 1] = 0;
    }
    return 0;
}

// ---- sub_5D83D0-style Kore string hash: the "kore" 32-bit string hash
// used by every string-interning path.  Seed = (len + 0x6B6F7265) ("kore"
// little-endian).  Up to two 12-byte chunks are mixed (each through an
// 11-step rotation/xor DAG), the remaining <=12 bytes are folded into the
// three lane accumulators, then a 6-step finalization.  The effective hash
// only ever sees the first min(31, len) bytes of the content. ----
// One 12-byte chunk's mixing DAG.  P, Q, R are the three pre-mixed dwords
// (their exact derivation differs between chunk 1 and chunk 2); `useQ`
// selects which of P / Q feeds the first rotate-xor step (chunk 1 uses P,
// chunk 2 uses Q).  Writes the updated lane state to (*oS1, *oS2, *oS3).
static void KoreHashMixChunk(unsigned int P, unsigned int Q, unsigned int R,
                             int useQ, unsigned int *oS1, unsigned int *oS2,
                             unsigned int *oS3)
{
    unsigned int t1 = P + Q;
    unsigned int t5 = (useQ ? (Q - R) : (P - R)) ^ KROL(R, 6);
    unsigned int t6 = (t1 - t5) ^ KROL(t5, 8);
    unsigned int t4 = t1 + R;
    unsigned int t7 = t4 + t5;
    unsigned int t8 = (t4 - t6) ^ KROL(t6, 16);
    unsigned int t9 = t7 + t6;
    unsigned int t10 = (t7 - t8) ^ KROR(t8, 13);
    unsigned int s3 = t9 + t8;
    *oS3 = s3;
    *oS2 = s3 + t10;
    *oS1 = (t9 - t10) ^ KROL(t10, 4);
}

static unsigned int KoreHashKore(const char *buf, int len)
{
    unsigned int acc1 = (unsigned int)len + 0x6B6F7265u;  // S1
    unsigned int acc2 = acc1;                              // S2
    unsigned int acc3 = acc1;                              // S3
    int n = len;
    const unsigned int *p = (const unsigned int *)buf;
    if (n >= 0x1F)
        n = 31;
    if (n > 12)
    {
        // chunk 1 (dwords d0,d1,d2): P=S1+d1, Q=S1+d2, R=(S3+d0-Q)^ROL(Q,4)
        unsigned int d0 = p[0], d1 = p[1], d2 = p[2];
        unsigned int Q = acc1 + d2;
        KoreHashMixChunk(acc1 + d1, Q, (acc3 + d0 - Q) ^ KROL(Q, 4), 0,
                         &acc1, &acc2, &acc3);
        n -= 12;
        p += 3;
        if (n > 12)
        {
            // chunk 2 (dwords d3,d4,d5): P=S1+d5, Q=S2+d4, R=(S3+d3-P)^ROL(P,4)
            unsigned int d3 = p[0], d4 = p[1], d5 = p[2];
            unsigned int P = acc1 + d5;
            KoreHashMixChunk(P, acc2 + d4, (acc3 + d3 - P) ^ KROL(P, 4), 1,
                             &acc1, &acc2, &acc3);
            n -= 12;
            p += 3;
        }
    }
    const unsigned char *q = (const unsigned char *)p;
    switch (n)
    {
        case 12: acc1 += *(const unsigned int *)(q + 8);
        case 11: acc1 += ((unsigned int)q[10]) << 8;
        case 10: acc1 += ((unsigned int)q[9]) << 16;
        case 9:  acc1 += ((unsigned int)q[8]) << 24;
        case 8:  acc2 += *(const unsigned int *)(q + 4);
                 acc3 += *(const unsigned int *)(q + 0);
                 break;
        case 7:  acc2 += ((unsigned int)q[6]) << 8;
        case 6:  acc2 += ((unsigned int)q[5]) << 16;
        case 5:  acc2 += ((unsigned int)q[4]) << 24;
        case 4:  acc3 += *(const unsigned int *)(q + 0);
                 break;
        case 3:  acc3 += ((unsigned int)q[2]) << 8;
        case 2:  acc3 += ((unsigned int)q[1]) << 16;
        case 1:  acc3 += ((unsigned int)q[0]) << 24;
                 break;
        default: break;   // case 0
    }
    unsigned int v41 = (acc2 ^ acc1) - KROL(acc2, 14);
    unsigned int v42 = (acc3 ^ v41) - KROL(v41, 11);
    unsigned int v43 = (v42 ^ acc2) - KROR(v42, 7);
    unsigned int v44 = (v43 ^ v41) - KROL(v43, 16);
    unsigned int v45 = (v42 ^ v44) - KROL(v44, 4);
    unsigned int v46 = (v45 ^ v43) - KROL(v45, 14);
    unsigned int result = (v46 ^ v44) - KROR(v46, 8);
    return result;
}

// ---- sub_5D83D0: convert a double to a fixed-point decimal string.
// For |x| <= 2^31 it emits the integer part, then (if the fractional
// mantissa is nonzero) a '.' and up to 14 fractional digits with trailing
// zeros trimmed; for |x| > 2^31 it falls back to "%e" of the signed value.
// The value is a 32-bit float widened to double (the VM number type), so
// the significant fractional digits never exceed ~7.  Returns the character
// count excluding the null terminator. ----
static int KoreFloatToDec(double value, char *buf, unsigned int bufCount)
{
    int neg = (value < 0.0);
    double ax = neg ? -value : value;
    if (ax > 2147483648.0)
        return KoreVsnprintf(buf, bufCount, "%e", value);

    unsigned __int64 ipart = (unsigned __int64)ax;
    double f = (ax - (double)ipart) * 1.0e14;
    unsigned __int64 v4 = (unsigned __int64)f;
    double r = f - (double)v4;
    if (r <= 0.5)
    {
        if (r == 0.5 && (v4 == 0 || (v4 & 1)))
            v4 += 1;
    }
    else
    {
        v4 += 1;
        if (v4 >= 100000000000000ULL)
        {
            v4 = 0;
            ipart += 1;
        }
    }

    // Build the final string most-significant-digit-first.  The original
    // builds it least-significant-digit-first and reverses in place; the
    // resulting byte sequence is identical either way.
    char tmp[32];
    int n = 0;
    if (neg)
        tmp[n++] = '-';
    char intbuf[32];
    int in = 0;
    unsigned __int64 ip = ipart;
    do
    {
        intbuf[in++] = (char)('0' + (ip % 10));
        ip /= 10;
    } while (ip != 0);
    for (int i = in - 1; i >= 0; i--)
        tmp[n++] = intbuf[i];
    if (v4 != 0)
    {
        // 14-digit zero-padded form of the fractional mantissa, then strip
        // the trailing zeros.
        unsigned __int64 fv = v4;
        char frac[15];
        for (int i = 13; i >= 0; i--)
        {
            frac[i] = (char)('0' + (fv % 10));
            fv /= 10;
        }
        int fend = 14;
        while (fend > 0 && frac[fend - 1] == '0')
            fend--;
        tmp[n++] = '.';
        for (int i = 0; i < fend; i++)
            tmp[n++] = frac[i];
    }
    tmp[n] = 0;
    for (int i = 0; i <= n; i++)
        buf[i] = tmp[i];
    return n;
}

// ---- sub_5DA410: the VM-heap block allocation with retry.  `vmcore`
// holds the heap object at +0; it decrement the free-block counter
// (+0xA4), re-seeds the registry when the free-list is over the
// threshold, then bump-allocates (advance +0x04, call the +0x0C
// block-alloc fn with the +0x10 context) in a bounded 4-attempt retry,
// driving the last-resort expand (KoreVmAllocExpand) before each re-seed.
// Returns the block just past the 4-byte header, or 0 on exhaustion. ----
static int *KoreAllocVmMem(int vmcore, unsigned int size)
{
    int *heap = (int *)vmcore;
    int v2 = heap[0];
    if (size != 0)
    {
        --*(int *)(v2 + 164);
        if (*(int *)(*(int *)(v2 + 56) + 4) > *(int *)(v2 + 160)
            && *(int *)(v2 + 164) <= 0
            && *(int *)(v2 + 144) == 0)
        {
            int v4 = *(int *)(v2 + 140);
            *(int *)(v2 + 164) = 317;
            int v5 = (v4 == -1) ? 0 : 317 * v4;
            KoreGrowRegistry((int)(v2 + 44), (size_t)heap, v5);
        }
        int v6 = 3;
        int v7 = (int)size + 4;
        while (1)
        {
            int v8 = *(int *)(v2 + 4);
            *(int *)(v2 + 4) = v8 + v7;
            --v6;
            int v9 = (*(int (**)(int, int, int, unsigned int))(v2 + 12))(
                         *(int *)(v2 + 16), 0, 0, (unsigned int)v7);
            if (v9 != 0)
            {
                *(int *)v9 = 0;
                *(int *)v9 = *(int *)v2;
                int v10 = *(int *)(v2 + 4);
                if (*(int *)(v2 + 8) > v10)
                    v10 = *(int *)(v2 + 8);
                *(int *)(v2 + 8) = v10;
                if (v9 + 4 != 0)
                    return (int *)(v9 + 4);
            }
            else
            {
                *(int *)(v2 + 4) = v8;   // roll back the bump
            }
            if (v6 == 0)
            {
                KoreVmAllocExpand(vmcore, (int)size);
                v6 = 3;
            }
            KoreGrowRegistry((int)(v2 + 44), (size_t)heap, -1);
        }
    }
    return 0;
}

// ---- sub_5DA4F0: KoreVmAlloc -- the raw VM-heap block allocation, the
// header-less sibling of KoreAllocVmMem (sub_5DA410) above: same free-block
// counter decrement (+0xA4), same registry re-seed when the free list runs
// under the +0x38 threshold, same bounded 4-attempt bump allocation (advance
// the +0x04 bump pointer, call the +0x0C block-alloc fn with the +0x10
// context) driving KoreVmAllocExpand before each re-seed -- but WITHOUT the
// 4-byte header KoreAllocVmMem stamps in front of the block, so the returned
// pointer is the block itself.  The +0x08 high-water mark is refreshed to the
// bump pointer's new value.  Returns the block, or 0 for a 0-size request.
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// KoreGrowRegistry / KoreVmAllocExpand and the +0x0C vcall). ----
static int KoreVmAlloc(int vmcore, unsigned int size)
{
    int *heap = (int *)vmcore;
    int v2 = heap[0];
    if (size == 0)
        return 0;

    --*(int *)(v2 + 164);
    if (*(int *)(*(int *)(v2 + 56) + 4) > *(int *)(v2 + 160)
        && *(int *)(v2 + 164) <= 0
        && *(int *)(v2 + 144) == 0)
    {
        int v4 = *(int *)(v2 + 140);
        *(int *)(v2 + 164) = 317;
        int v5 = (v4 == -1) ? 0 : 317 * v4;
        KoreGrowRegistry((int)(v2 + 44), (size_t)heap, v5);
    }

    int v6 = 3;
    int result = 0;
    while (1)
    {
        int v7 = *(int *)(v2 + 4);
        *(int *)(v2 + 4) = v7 + (int)size;
        --v6;
        result = (*(int (**)(int, int, int, unsigned int))(v2 + 12))(
                     *(int *)(v2 + 16), 0, 0, size);
        if (result != 0)
            break;
        *(int *)(v2 + 4) = v7;                  // roll back the bump
        if (v6 == 0)
        {
            KoreVmAllocExpand(vmcore, (int)size);
            v6 = 3;
        }
        KoreGrowRegistry((int)(v2 + 44), (size_t)heap, -1);
    }

    int v8 = *(int *)(v2 + 4);
    if (*(int *)(v2 + 8) > v8)
        v8 = *(int *)(v2 + 8);
    *(int *)(v2 + 8) = v8;
    return result;
}

// ---- sub_5EEC00: rehash the interned-string hash table (double the
// capacity, reinsert every existing entry).  `table` is the intern
// object (+0 array base, +4 count, +8 mask); `vmcore` is the VM core. ----
static int KoreRehashInterned(int *table, int vmcore)
{
    unsigned int newCount = (unsigned int)table[2] + 1;
    int oldArray = table[0];
    void *v4 = (void *)KoreVmHeapAlloc(vmcore, 8 * (int)newCount);
    table[0] = (int)v4;
    memset(v4, 0, 8 * newCount);
    if (*(int *)(*(int *)vmcore + 60) == 1)
        *(int *)((int)v4 - 8) |= 1;
    table[2] = (int)newCount * 2 - 1;
    int i = 0;
    for (i = 0; i < *(int *)(*(int *)vmcore + 172); ++i)
    {
        int e = *(int *)(oldArray + 4 * i);
        if (e != 0 && *(int *)e >= 0)
            *(int *)(e - 4) |= 1;
    }
    i = 0;
    *(int *)(*(int *)vmcore + 172) = 0;
    while (i < (int)newCount)
    {
        int slot = *(int *)(oldArray + 4 * i);
        if (slot != 0)
        {
            int mask = table[2];
            int h = *(int *)(slot + 4);
            if (*(int *)(table[0] + 4 * (h & mask)) != 0)
            {
                do
                    ++h;
                while (*(int *)(table[0] + 4 * (h & mask)) != 0);
            }
            *(int *)(table[0] + 4 * (h & mask)) = slot;
        }
        ++i;
    }
    *(int *)(oldArray - 8) &= ~1;
    return 0;
}

// ---- sub_5EEED0: intern a string into the interned-string table
// (find-or-insert by (hash, length, content)).  On a content match it
// sets the debug dirty flag (bit 0 of entry-1) when debug level is 2-4
// and returns the existing entry; on a miss it grows the table when the
// load factor exceeds half, allocates a {length, hash, bytes, NUL}
// record via KoreAllocVmMem, and linearly probes for a free slot. ----
static int *KoreInternString(int *table, int vmcore, const void *src, int size, unsigned int hash)
{
    int probe = (int)hash;
    for (int i = (int)(hash & (unsigned int)table[2]); ; ++probe, i = table[2] & probe)
    {
        int *entry = *(int **)(table[0] + 4 * i);
        if (entry == 0)
            break;
        if (entry[1] == (int)hash && (*entry & 0x3FFFFFFF) == size)
        {
            if (memcmp(entry + 2, src, (size_t)size) == 0)
            {
                int dbg = *(int *)(*(int *)vmcore + 60);
                if (dbg > 1 && dbg <= 4 && *entry >= 0)
                    *(entry - 1) |= 1;
                return entry;
            }
        }
    }
    if ((unsigned int)(table[1] + 1) > (unsigned int)(table[2] + 1) >> 1)
        KoreRehashInterned(table, vmcore);
    int *v20 = KoreAllocVmMem(vmcore, (unsigned int)(size + 11));
    *v20 = size;
    v20[1] = (int)hash;
    memcpy(v20 + 2, src, (size_t)size);
    *((char *)v20 + size + 8) = 0;
    ++table[1];
    int j = (int)hash;
    while (*(int *)(table[0] + 4 * (j & table[2])) != 0)
        ++j;
    *(int *)(table[0] + 4 * (j & table[2])) = (int)v20;
    return v20;
}

// ---- sub_5DC000: format a value-stack number (type 3) as an interned
// string.  `index` addresses the cell relative to the value stack: when
// positive, base + index*8 - 8; otherwise (zero / negative), top + index*8.
// The 32-bit float at that cell is converted with KoreFloatToDec, hashed,
// and interned; the cell is then rewritten in place to {entry, 4}.  Returns
// the interned string's length. ----
static int KoreNumberToString(int vmcore, int index)
{
    int *top = (int *)(*(int *)(vmcore + 0x1C));
    int *base = (int *)(*(int *)(vmcore + 0x20));
    int cell = (index > 0) ? (int)base + index * 8 - 8 : (int)top + index * 8;
    float f = *(float *)cell;
    char buf[0x100];
    int len = KoreFloatToDec((double)f, buf, 0x100);
    unsigned int hash = KoreHashKore(buf, len);
    int *entry = KoreInternString((int *)(*(int *)vmcore + 0xBC), vmcore, buf, len, hash);
    *(int *)cell = (int)entry;
    *(int *)(cell + 4) = 4;
    return len;
}

// ---- sub_5EF090: reformat a stack value as an interned string.  For a
// float (type 3) it formats with "%0.14g", hashes, and interns; for a
// pointer (type 4) it returns the pointee; otherwise null.  On a float /
// pointer hit it rewrites the value in place to {entry, 4} and, when
// `outLen` is non-null, writes entry[0] & 0x3FFFFFFF (the length). ----
int KoreFormatValue(int table, int valuePtr, int *outLen)
{
    int *a2 = (int *)valuePtr;
    if (a2[1] == 3)
    {
        char Buffer[0x100];
        float f = *(float *)a2;
        int len = KoreVsnprintf(Buffer, 0x100u, "%0.14g", f);
        unsigned int hash = KoreHashKore(Buffer, len);
        // The intern table object lives at vmstate+0xBC (table[0]+0xBC);
        // the vmcore passed through is `table` itself.
        int *v5 = KoreInternString((int *)(*(int *)table + 0xBC), table, Buffer, len, hash);
        if (outLen != 0)
            *outLen = *(int *)v5 & 0x3FFFFFFF;
        a2[1] = 4;
        a2[0] = (int)v5;
        return (int)(v5 + 2);
    }
    if (a2[1] == 4)
    {
        if (outLen != 0)
            *outLen = *(int *)a2[0] & 0x3FFFFFFF;
        return (int)((int *)a2[0] + 2);
    }
    if (outLen != 0)
        *outLen = 0;
    return 0;
}

// ---- Frame-row helpers: the 16-byte circular frame list that starts
// at table[1] and ends at table[3] (frame count = (table[3]-table[1])>>4).
// Each row's leading 8 bytes (row-8 descriptor, row-4 type word) precede
// the row; type 9 marks a Lua frame, 10 a C frame. ----

// sub_5D27D0: is the frame row at `frameIndex` a valid Lua (type 9) row?
static int KoreFrameRowValid(int table, int frameIndex)
{
    int frameCount = (*(int *)(table + 12) - *(int *)(table + 4)) >> 4;
    int v3;
    if (frameIndex == frameCount)
        v3 = *(int *)(table + 32);
    else
        v3 = *(int *)(*(int *)(table + 4) + 16 * (frameIndex + 1));
    return *(int *)(v3 - 4) == 9;
}

// sub_5D2810: the 8-byte value descriptor pointer for the frame row.
static int KoreFrameRowEntry(int table, int frameIndex)
{
    int frameCount = (*(int *)(table + 12) - *(int *)(table + 4)) >> 4;
    if (frameIndex == frameCount)
        return *(int *)(*(int *)(table + 32) - 8);
    int p = *(int *)(*(int *)(table + 4) + 16 * (frameIndex + 1));
    return *(int *)(p - 8);
}

// sub_5D2710: the start of the frame's local range.
static int KoreFrameLocalStart(int table, int frameIndex)
{
    int frameCount = (*(int *)(table + 12) - *(int *)(table + 4)) >> 4;
    if (frameIndex == frameCount)
        return *(int *)(table + 32);
    return *(int *)(*(int *)(table + 4) + 16 * (frameIndex + 1));
}

// sub_5D2740: the end of the frame's local range.
static int KoreFrameLocalEnd(int table, int frameIndex)
{
    int frameCount = (*(int *)(table + 12) - *(int *)(table + 4)) >> 4;
    int v4;
    if (frameIndex == frameCount)
        v4 = *(int *)(table + 28);
    else if (frameIndex + 1 == frameCount)
        v4 = *(int *)(table + 32);
    else
        v4 = *(int *)(*(int *)(table + 4) + 16 * (frameIndex + 2));
    int localCount = *(short *)(*(int *)(table + 4) + 16 * frameIndex + 0xA);
    return v4 - (8 * localCount + 8);
}

// sub_5D2860: resolve the start of the frame's local range (validating
// the row is a Lua frame and adjusting for the descriptor base).
static int KoreFrameLocalRange(int table, int frameIndex)
{
    int frameCount = (*(int *)(table + 12) - *(int *)(table + 4)) >> 4;
    int v3;
    if (frameIndex == frameCount)
        v3 = *(int *)(table + 32);
    else
        v3 = *(int *)(*(int *)(table + 4) + 16 * (frameIndex + 1));
    if (*(int *)(v3 - 4) != 9)
        return 0;
    if (frameIndex == *(int *)(table + 24))       // this[5] = table[6]
        return *(int *)(table + 20);              // this[4] = table[5]
    if (frameIndex == frameCount)
        return *(int *)(table + 16);              // this[3] = table[4]
    int v5 = *(int *)(*(int *)(table + 4) + 16 * frameIndex + 0x14);
    if (v5 == 0)
        return 0;
    int v6 = *(int *)KoreFrameRowEntry(table, frameIndex);
    if (v5 != *(int *)(v6 + 8))
        return v5 - 4;
    return v5;
}

// sub_5D23E0: resolve the name of the Nth local whose [low,high] range
// contains `offset`, from the descriptor's 12-byte local-name entries.
static int KoreLocalNameAt(int offset, int localIndex, int descriptor)
{
    if (offset == 0)
        return 0;
    int v7 = (offset - *(int *)(descriptor + 8)) >> 2;
    int count = *(int *)(descriptor + 60);
    int base = *(int *)(descriptor + 64);
    int v8 = 0;
    if (count > 0 && localIndex > 0)
    {
        int *v9 = (int *)(base + 8);
        while (localIndex > 0)
        {
            if (*(v9 - 1) <= v7 && *v9 >= v7)
                --localIndex;
            if (localIndex == 0)
                return *(int *)(base + 12 * v8) + 8;
            ++v8;
            v9 += 3;
            if (v8 >= count)
                return 0;
        }
    }
    return 0;
}

// sub_5D8D30: the base of the frame's local range (0 for tail-call
// frames, i.e. frame[141] != 0; otherwise the resolved local range).
static int KoreFrameLocalBase(int *fr, int table)
{
    if (*(int *)(fr + 564) != 0)
        return 0;
    return KoreFrameLocalRange(table, *(int *)(fr + 560));
}

// ---- sub_5D2430: format the source description into frame+0x2C
// (512 bytes) from the frame's +0x10 source string: '@' is a file path
// (copy path-1, "..."-truncated to the last 504 bytes when long), '='
// is a chunk name (copy up to 512 bytes), anything else is shown as
// [string "first line..."] (first line truncated at 494 bytes); a null
// source writes [string "?"]. ----
static int KoreBuildSourceDesc(int *fr)
{
    char *v1 = *(char **)(fr + 16);
    if (v1 != 0)
    {
        if (*v1 == 64)   // '@' -> file path
        {
            unsigned int v3 = (unsigned int)strlen(v1);
            if (v3 <= 0x1F9)
            {
                (void)KoreStrncpy((char *)(fr + 44), 0x200u, v1 + 1);
                *(char *)(fr + 555) = 0;
            }
            else
            {
                (void)KoreStrncpy((char *)(fr + 44), 4u, "...");
                *(char *)(fr + 47) = 0;
                (void)KoreStrncpy((char *)(fr + 47), 0x1F9u, &v1[v3 - 504]);
                *(char *)(fr + 551) = 0;
            }
        }
        else if (*v1 == 61)   // '=' -> chunk name
        {
            unsigned int v4 = (unsigned int)strlen(v1);
            if (v4 > 0x200)
                v4 = 512;
            (void)KoreStrncpy((char *)(fr + 44), v4, v1 + 1);
            *(char *)(fr + 44 + v4 - 1) = 0;
        }
        else   // -> [string "first line..."]
        {
            (void)KoreStrncpy((char *)(fr + 44), 0xAu, "[string \"");
            *(char *)(fr + 53) = 0;
            unsigned int v5 = (unsigned int)strcspn(v1, "\n\r");
            if (v5 <= 0x1EF)
            {
                unsigned int v6 = (unsigned int)strlen(v1);
                KoreStrncpy((char *)(fr + 53), v5 + 1, v1);
                if (v5 < v6)
                {
                    KoreStrncpy((char *)(v5 + fr + 53), 4u, "...");
                    v5 += 3;
                }
            }
            else
            {
                v5 = 498;
                KoreStrncpy((char *)(fr + 53), 0x1F3u, v1);
                (void)KoreStrncpy((char *)(fr + 548), 4u, "...");
                *(char *)(fr + 551) = 0;
            }
            char *v7 = (char *)(v5 + fr + 53);
            (void)KoreStrncpy(v7, 3u, "\"]");
            v7[2] = 0;
        }
    }
    else
    {
        (void)KoreStrncpy((char *)(fr + 44), 0x200u, "[string \"?\"]");
        *(char *)(fr + 555) = 0;
    }
    return 0;
}

// ---- sub_5D8DE0: resolve the source variable name for a frame, writing
// the class label ("field" / "global" / "local" / "method" / "UpValue")
// to frame+8 and the resolved name pointer to frame+4.  It reads the
// frame's code-object descriptor and walks its 12-byte operand range
// entries to match the current instruction operand's type tag. ----
static int KoreSourceVarName(int table, int *fr)
{
    int v3 = fr[140];
    fr[2] = (int)"";      // class label default = ""
    fr[1] = 0;            // function name default = 0
    if (v3 >= 1 && fr[141] == 0)
    {
        int v4 = v3 - 1;
        int v2b = *(int *)(table + 4);
        int v6 = KoreFrameLocalRange(table, v3 - 1);
        if (*(short *)(16 * v3 + v2b + 8) == 0)
        {
            int valid = KoreFrameRowValid(table, v4);
            if (valid != 0 && v6 != 0)
            {
                int v7 = KoreFrameRowEntry(table, v4);
                int v8 = *(int *)v7;
                int v9 = *(unsigned char *)v6;
                int v10 = *(int *)(v7 + 16);
                int v2c = *(int *)v6 >> 25;
                if (v2c == 2 || v2c == 3 || v2c == 22 || v2c == 23 || v2c == 24
                    || v2c == 29 || v2c == 30 || v2c == 31 || v2c == 62 || v2c == 63)
                {
                    int v11 = *(int *)(v8 + 8);
                    int *v12 = (int *)(v6 - 4);
                    if ((unsigned int)v12 >= (unsigned int)v11)
                    {
                        int result = v11 + 4 * *(int *)(v8 + 4);
                        do
                        {
                            if ((unsigned int)v12 >= (unsigned int)(v11 + 4 * *(int *)(v8 + 4)))
                                return result;
                            int d = *v12;
                            int tag = *(unsigned char *)v12;
                            --v12;
                            if (tag == v9)
                            {
                                switch (d >> 25)
                                {
                                    case 0:
                                    case 0x43:
                                        result = v10 + 8 * ((d >> 8) & 0xFF);
                                        fr[2] = (int)"field";
                                        if (*(int *)(result + 4) == 4)
                                            fr[1] = *(int *)result + 8;
                                        else
                                            fr[1] = (int)"?";
                                        return result;
                                    case 2:
                                    case 3:
                                    case 0x1D:
                                    case 0x1E:
                                    case 0x3F:
                                        return d;
                                    case 6:
                                        {
                                            int idx = (d >> 8) & 0x1FFFF;
                                            result = v10 + 8 * idx;
                                            if (*(int *)(result + 4) != 4)
                                                return result;
                                            fr[2] = (int)"global";
                                            fr[1] = *(int *)result + 8;
                                            return result;
                                        }
                                    case 7:
                                        {
                                            int idx = (d >> 17) & 0xFF;
                                            if (idx < *(unsigned char *)(v8 + 3))
                                            {
                                                fr[2] = (int)"local";
                                                int name = KoreLocalNameAt((int)(v12 + 8), idx + 1, v8);
                                                fr[1] = name;
                                                return name;
                                            }
                                            v9 = idx;
                                            break;
                                        }
                                    case 8:
                                        {
                                            result = (d >> 8) & 0x1FF;
                                            fr[2] = (int)"method";
                                            if (result >= 0x100)
                                                fr[1] = *(int *)(v10 + 8 * (result & 0xFF)) + 8;
                                            return result;
                                        }
                                    case 0xA:
                                    case 0xC:
                                        {
                                            result = (d >> 8) & 0x1FF;
                                            fr[2] = (int)"field";
                                            if (result < 0x100)
                                                return result;
                                            result = v10 + 8 * (result & 0xFF);
                                            if (*(int *)(result + 4) == 4)
                                                fr[1] = *(int *)result + 8;
                                            else
                                                fr[1] = (int)"?";
                                            return result;
                                        }
                                    case 0x20:
                                        {
                                            result = (d >> 17) & 0xFF;
                                            fr[2] = (int)"UpValue";
                                            if ((signed int)result < *(int *)(v8 + 44))
                                                fr[1] = *(int *)(*(int *)(v8 + 48) + 4 * result) + 8;
                                            return result;
                                        }
                                    default:
                                        break;
                                }
                            }
                        }
                        while ((unsigned int)v12 >= (unsigned int)v11);
                    }
                }
            }
        }
    }
    return 0;
}

// ---- 'L' / 'f' local-dump table machinery.  The 'L' flag's hash-table
// allocation (KoreAllocHashTable, below) is implemented; the remaining
// helpers are only reached through the uppercase 'L' (local dump) and
// 'f' (push the function value) flag characters, which the panic path's
// "Snlu" flag string never contains, so they are never executed in the
// traceback.  They remain no-op stubs consistent with the other deep
// KoreVM table internals already stubbed in this file.
// sub_5DD730 (0x5DD730 - 0x5DD87F) -- KoreReallocValueStack: grow the value
// stack.  thiscall + retn 8 with this = vmcore + 4 (the value-stack
// sub-object), arg1 = vmcore, arg2 = extra slots.  The new slot count is
// extra + 2*((end - start) >> 3) + 5; a fresh block of 8*count bytes is
// always allocated via KoreVmAlloc.  When top + 8*extra > end it copies the
// old block, memsets the tail, fixes up the circular 16-byte node list at
// thisObj[0..2] and the 12-stride linked list at vmcore[11], rewrites the
// top / base / end / start pointers, and hands the old block back to the
// heap.  Otherwise it simply charges the heap for the (unused) new block.
// [NOT byte-identical] a thiscall hybrid, placement-dependent.
static void KoreReallocValueStack(int thisObj, int vmcore, int extra)
{
    int *v = (int *)vmcore;
    int *hp = (int *)(*(int *)vmcore);
    int count = extra + 2 * ((v[9] - v[10]) >> 3) + 5;
    int bytes = 8 * count;
    int newBuf = KoreVmAlloc(vmcore, bytes);
    if ((unsigned int)(v[7] + 8 * extra) > (unsigned int)v[9]) // top + 8*extra > end
    {
        int oldStart = v[10];
        int nTop = (v[7] - oldStart) >> 3;
        int nBase = (v[8] - oldStart) >> 3;
        int copySize = (oldStart != 0) ? 8 * ((v[9] - oldStart) >> 3) + 40 : 0;
        if (oldStart != 0)
            memcpy((void *)newBuf, (void *)oldStart, copySize);
        memset((void *)(newBuf + copySize), 0, bytes - copySize);
        int nodeCount = (*(int *)(thisObj + 8) - *(int *)thisObj) >> 4;
        if (nodeCount >= 0)
        {
            int off = 16 * nodeCount;
            for (;;)
            {
                int *node = (int *)(*(int *)thisObj + off);
                *node = newBuf + 8 * ((*node - oldStart) >> 3);
                if (off == 0)
                    break;
                off -= 16;
            }
        }
        for (int i = v[11]; i != 0; i = *(int *)(i + 12))
            *(int *)(i + 8) = newBuf + 8 * ((*(int *)(i + 8) - oldStart) >> 3);
        v[9] = newBuf + 8 * count - 40;                     // end
        v[8] = newBuf + 8 * nBase;                          // base
        v[10] = newBuf;                                     // start
        v[7] = newBuf + 8 * nTop;                           // top
        hp[1] -= copySize;                                  // return the old block
        ((void (*)(int, int, int, int))hp[3])(hp[4], oldStart, copySize, 0);
    }
    else
    {
        hp[1] -= bytes;
        ((void (*)(int, int, int, int))hp[3])(hp[4], newBuf, bytes, 0);
    }
}
// byte_1AE32B0 (0x01AE32B0) -- the 256-byte low-byte bit-length table
// shared by the VM's bit-length computations (this function and its
// other original referrers): t[i] = the number of bits needed to hold
// i (floor(log2(i)) + 1), with t[0] = 0.
static const unsigned char KoreLog2Byte[256] =
{
    0, 1, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4, 4, 4,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
    6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
    6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
    6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
    7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7,
    7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7,
    7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7,
    7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7,
    8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8,
    8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8,
    8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8,
    8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8,
    8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8,
    8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8
};

// sub_5DA240 (0x5DA240 - 0x5DA40A) -- KoreAllocTableParts: allocate the
// three regions of a VM hash-table build in one shot (the vm-core registry
// object in arg0 — a pointer whose first word is the heap object — the
// block size in arg1, the two raw region sizes in arg2 / arg3, and the
// 3-word out array in arg4): out[0] = the block (KoreHeapBlockAlloc, the
// size + the 8-byte block header), out[1] / out[2] = the raw regions
// (bump-allocated through the heap's +0x0C alloc-fn, no header). It first
// decrements the heap's free-block counter (+0xA4) by 3 and, when the
// pending-alloc high-water overruns the +0xA0 bound with the counter
// drained and the +0x90 flag clear, re-seeds it to 317 and grows the
// registry (KoreGrowRegistry over heap+0x2C). On a full hit it returns the
// last allocated region; on any miss it frees the partial regions (the
// block's header tag bit 0 cleared, the raw regions handed back through
// the alloc-fn with the bump cursor rewound — the third free reuses the
// arg2 size, the original's own quirk), grows the registry, and retries,
// driving the last-resort expand (KoreVmAllocExpand with the total size)
// after every third failed attempt and looping. [NOT byte-identical]
// placement-dependent (the relative calls to the three heap helpers).
static int __stdcall KoreAllocTableParts(int registry, int blockSize,
                                         int sizeA, int sizeB, int *out)
{
    int *h = (int *)*(int *)registry;
    h[0xA4 / 4] -= 3;
    int total = blockSize + sizeA + sizeB;
    if (*(int *)(h[0x38 / 4] + 4) > h[0xA0 / 4]
        && h[0xA4 / 4] <= 0
        && h[0x90 / 4] == 0)
    {
        int count   = h[0x8C / 4];
        h[0xA4 / 4] = 317;
        int newsize = (count == -1) ? 0 : 317 * count;
        (void)KoreGrowRegistry((int)((char *)h + 0x2C), newsize, registry);
    }
    int attempts = 0;
    for (;;)
    {
        int block = KoreHeapBlockAlloc((int)h, blockSize);
        out[0] = block;
        int ok = (block != 0);
        int rawA = 0;
        if (sizeA != 0)
        {
            int bump = h[1];
            h[1] = bump + sizeA;
            rawA = ((int (*)(int, int, int, int))h[3])(h[4], 0, 0, sizeA);
            if (rawA != 0)
                h[2] = (h[2] > h[1]) ? h[2] : h[1];
            else
                h[1] = bump;
            out[1] = rawA;
            if (rawA == 0)
                ok = 0;
        }
        int rawB = 0;
        if (sizeB != 0)
        {
            int bump = h[1];
            h[1] = bump + sizeB;
            rawB = ((int (*)(int, int, int, int))h[3])(h[4], 0, 0, sizeB);
            if (rawB != 0)
                h[2] = (h[2] > h[1]) ? h[2] : h[1];
            else
                h[1] = bump;
            out[2] = rawB;
            if (ok != 0 && rawB != 0)
                return rawB;
        }
        else if (ok != 0)
            return (sizeA != 0) ? rawA : block;
        // free the partial regions
        if (block != 0)
        {
            *(int *)(block - 8) &= ~1;
            out[0] = 0;
        }
        if (rawA != 0)
        {
            h[1] -= sizeA;
            ((void (*)(int, int, int, int))h[3])(h[4], rawA, sizeA, 0);
            out[1] = 0;
        }
        if (rawB != 0)
        {
            h[1] -= sizeA; // the original reuses the arg2 size here too
            ((void (*)(int, int, int, int))h[3])(h[4], rawB, sizeA, 0);
            out[2] = 0;
        }
        (void)KoreGrowRegistry((int)((char *)h + 0x2C), -1, registry);
        if (++attempts < 3)
            continue;
        (void)KoreVmAllocExpand(registry, total);
        attempts = 0;
    }
}

// sub_5D3190 (0x5D3190 - 0x5D3206) -- KoreInitHashTable: initialize a
// freshly allocated 28-byte VM hash-table header (thiscall + retn 0x1C;
// this = the header, arg1 = the vm-core registry — present in the
// original's signature but unused, arg2 = the dense row count, arg3 = the
// hash bucket count, arg4 = the bucket bit length, arg5 = the bucket-array
// byte size, arg6 / arg7 = the bucket / row arrays). It writes +0x00 := 0,
// +0x10 := the row count, +0x04 := the hash mask (2^bitLen - 1, or -1 when
// the bucket count is 0), +0x14 := the bucket count (2^bitLen, or 0),
// +0x0C := the row array (zeroed for 8 bytes per row when both the array
// and the row count are non-zero), and +0x08 := the bucket array (zeroed
// for the bucket-array byte size); it returns the bucket array (the caller
// discards it). [NOT byte-identical] placement-dependent (the relative
// call to _memset).
static int KoreInitHashTable(int obj, int registry, int rows, int buckets,
                             int bitLen, int bucketBytes, int bucketArray,
                             int rowArray)
{
    (void)registry; // in the original's signature, unused
    int *t = (int *)obj;
    t[2] = 0;
    t[0] = 0;
    t[4] = rows;
    int count = (buckets > 0) ? (1 << bitLen) : 0;
    int mask  = count - 1;
    t[1] = mask;
    t[5] = mask + 1;
    t[3] = rowArray;
    if (rowArray != 0 && rows > 0)
        (void)memset((void *)rowArray, 0, (size_t)8 * rows);
    t[2] = bucketArray;
    if (bucketArray != 0)
        return (int)memset((void *)bucketArray, 0, (size_t)bucketBytes);
    return 0;
}

// sub_5DDC90 (0x5DDC90 - 0x5DDD6E) -- KoreAllocHashTable: allocate and
// initialize a new VM hash table (the vm-core registry object in arg0, the
// dense row count in arg1, the hash bucket count in arg2). The bucket bit
// length is the number of bits needed to hold bucketCount - 1 (the
// byte_1AE32B0 log2 table + 8 per shifted-out byte), so the bucket count
// rounds up to a power of two; the bucket array is 20 bytes per bucket and
// the row array 8 bytes per row. It allocates the 28-byte header block +
// the two arrays in one shot (KoreAllocTableParts), zeroes the 7-word
// header, flags the block's free-list word at header-4 (bit 0 set, bit 2
// cleared), runs the constructor (KoreInitHashTable), and clears the last
// header word (+0x18); it returns the header. Sole in-project caller:
// KoreFillLuaFrame's 'L' local-dump path. [NOT byte-identical]
// placement-dependent (the relative calls to the two helpers).
static int KoreAllocHashTable(int registry, int rows, int buckets)
{
    int bitLen = 0;
    if (buckets != 0)
    {
        int v = buckets - 1;
        while (v >= 0x100)
        {
            v >>= 8;
            bitLen += 8;
        }
        bitLen += KoreLog2Byte[(unsigned char)v];
    }
    int bucketBytes = (buckets != 0) ? (int)(20u * (1u << bitLen)) : 0;
    int parts[3] = {0, 0, 0};
    (void)KoreAllocTableParts(registry, 28, bucketBytes, 8 * rows, parts);
    int *t = (int *)parts[0];
    for (int i = 0; i < 7; ++i)
        t[i] = 0;
    *(int *)(t - 4) = (*(int *)(t - 4) & 0xFFFFFFFD) | 1;
    (void)KoreInitHashTable((int)t, registry, rows, buckets, bitLen,
                            bucketBytes, parts[1], parts[2]);
    t[6] = 0;
    return (int)t;
}
// sub_610CA0 (0x610CA0 - 0x610D1E) -- KoreEnsureBackingTable: lazily create
// and cache the backing hash table for a numeric-keyed table descriptor.
// `table` is the 16-byte descriptor (+0x04 the key's type descriptor, +0x0C
// the backing-table slot): a non-null slot is returned as-is.  Otherwise, when
// the type descriptor's +0x08 "allows a backing table" flag is 0, it panics
// (KoreTablePanic) with "Cannot set value for a numeric key %d on instances of
// '%s' as it doesn't allow a backing table." (the key, and the type name from
// the descriptor's +0x14 word + 8); else it allocates a fresh hash table
// (KoreAllocHashTable(vmcore, rows, buckets)), stores it in the slot, and --
// when the vm-core object's +0x3C debug byte is 1 -- marks the new {table, 5}
// value pair dirty (KoreDebugMarkDirty); returns the backing table.  Every
// in-tree caller passes rows = buckets = 0.  thiscall + retn 10h in the
// original (the table descriptor in ECX; declared plain, object-first, here).
// [NOT byte-identical] a thiscall + retn 10h hybrid, placement-dependent (the
// three relative calls), and refs the high-VA panic-format string (0x01AE4180).
static int KoreEnsureBackingTable(int table, int vmcore, int rows, int buckets, int key)
{
    int *t = (int *)table;
    int bt = t[3];
    if (bt != 0)
        return bt;
    int td = t[1];
    if (*(int *)(td + 8) == 0)
        KoreTablePanic(vmcore, "Cannot set value for a numeric key %d on instances of '%s' as it doesn't allow a backing table.",
                       key, *(int *)(td + 20) + 8);
    bt = KoreAllocHashTable(vmcore, rows, buckets);
    t[3] = bt;
    int *vm = (int *)(*(int *)vmcore + 0x2C);
    int pair[2] = {bt, 5};
    if (*(int *)(vm + 0x10) == 1)
        KoreDebugMarkDirty(table - 8, (int)pair);
    return bt;
}
// sub_5D3210 (0x5D3210 - 0x5D3278) -- KoreArraySet: set element `index` of a
// numeric-keyed table descriptor to the {value, size} pair `value`.  When
// (index-1) is within the table's dense count (this+0x10) the pair is written
// straight into the dense row (this+0x0C, (index-1)*2); otherwise an 8-byte
// {float(index), 3} numeric key is built and the entry is set through
// KoreTableSet (which inserts it into the hash part when it is out of the dense
// range).  Afterward, when the vm-core object's +0x3C debug byte is 1 the new
// {value, size} pair is marked dirty (KoreDebugMarkDirty).  thiscall + retn 0Ch
// in the original (the table descriptor in ECX; the vm-core wrapper, the 1-based
// index and the value pair on the stack; declared plain, object-first, here).
// [NOT byte-identical] a thiscall + retn 0Ch hybrid, placement-dependent (the
// relative calls to KoreTableSet / KoreDebugMarkDirty) and it uses the x87 FPU
// for the int->float key conversion.
static void KoreArraySet(int table, int vmcore, int index, int value)
{
    int *t = (int *)table;
    int *v = (int *)value;
    int i = index - 1;
    if ((unsigned int)i >= (unsigned int)t[4])
    {
        int key[2];
        *(float *)key = (float)index;   // {float(index), 3} numeric key
        key[1] = 3;
        (void)KoreTableSet(table, vmcore, (int)key, value);
    }
    else
    {
        int *dense = (int *)t[3];
        dense[i * 2 + 0] = v[0];
        dense[i * 2 + 1] = v[1];
    }
    if (*(int *)(*(int *)vmcore + 0x3C) == 1)
        KoreDebugMarkDirty(table - 8, value);
}
// sub_5F7D80 (0x5F7D80 - 0x5F7E0F) -- KoreDebugTrackAppend: append the
// {payload, type} pair `value` to the debug track, the growable
// 8-bytes-per-entry record array of the debug-flag object (the table's -8
// header object the table-set / alloc-record paths mark dirty through).
// Object (`obj`) layout: +0x04 the vm-core (the KoreVmAllocExpand
// last-resort growth target), +0x0C the heap object (the
// KoreHeapBlockAlloc allocator), +0x20 the record buffer, +0x24 the entry
// count, +0x28 the entry capacity.  When the count equals the capacity the
// buffer is reallocated at double the capacity (32 when the capacity was
// 0): a first KoreHeapBlockAlloc miss retries through the
// KoreVmAllocExpand expand until a block is carved, the old records (8
// bytes per entry, 8 * old capacity) are copied into the new buffer, and
// the capacity is updated.  The pair is then written at count*8, the count
// is bumped, and the record buffer is returned.  thiscall + retn 4 hybrid
// in the original (declared plain, object-first, here).  [NOT
// byte-identical] placement-dependent (the relative E8 calls to
// KoreHeapBlockAlloc / KoreVmAllocExpand) and refs the IAT _memcpy slot.
static int KoreDebugTrackAppend(int obj, int *value)
{
    int *t = (int *)obj;
    int cap = t[10];
    if (t[9] == cap)
    {
        int newCap = (cap != 0) ? cap + cap : 32;
        int oldBuf = t[8];
        int newBuf = KoreHeapBlockAlloc(t[3], 8 * newCap);
        t[8] = newBuf;
        if (newBuf == 0)
        {
            do
            {
                (void)KoreVmAllocExpand(t[1], 8 * newCap);
                newBuf = KoreHeapBlockAlloc(t[3], 8 * newCap);
                t[8] = newBuf;
            }
            while (newBuf == 0);
        }
        if (oldBuf != 0)
            memcpy((void *)t[8], (const void *)oldBuf, 8 * (size_t)cap);
        t[10] = newCap;
    }
    int count = t[9];
    int *buf = (int *)t[8];
    buf[count * 2 + 0] = value[0];
    buf[count * 2 + 1] = value[1];
    t[9] = count + 1;
    return (int)buf;
}
// KoreTableSet (sub_5E7400) and KoreDebugMarkDirty (sub_5F7E10), along with
// their insert-path closure (KoreTablePanic / KoreTableEnsureRow /
// KoreFindEmptyRow / KoreRowRelocateHash / KoreTableResize), are implemented
// further down in this file, after KoreFindGlobalRow (their probe helper).

// ---- sub_5E1280: fill a Lua frame record from the 8-byte value
// descriptor, walking the flag characters.  'S' sets the type /
// description / line-range words, 'n' resolves the function name, 'l'
// resolves the line, 'u' copies the two value words; 'f' pushes the
// descriptor as a type-9 value and 'L' performs the full local dump
// (the deep table machinery, stubbed above). ----
static int KoreFillLuaFrame(int *fr, int table, int desc, const char *flags)
{
    int v5 = desc;                 // the descriptor base (*a3)
    char c = *flags;
    int fL = 0;                    // 'L' seen
    int ff = 0;                    // 'f' seen
    int ebp = 0;                   // the 'l'-resolved line / locals pointer
    if (c != 0)
    {
        do
        {
            switch (c)
            {
                case 'L':
                    fL = 1;
                    break;
                case 'S':
                    fr[3] = (int)"Lua";
                    fr[4] = *(int *)(v5 + 52) + 8;
                    KoreBuildSourceDesc(fr);
                    fr[9] = *(int *)(v5 + 28);
                    fr[10] = *(int *)(v5 + 32);
                    break;
                case 'f':
                    ff = 1;
                    break;
                case 'l':
                {
                    fr[5] = -1;
                    if (v5 != 0)
                    {
                        int v8 = *(int *)(v5 + 40);
                        ebp = v8;
                        if (v8 != 0 && fr[140] != -1)
                        {
                            int v9 = KoreFrameLocalBase(fr, table);
                            if (v9 != 0)
                                fr[5] = ((int *)v8)[((v9 - *(int *)(v5 + 8)) >> 2)];
                            else
                                fr[5] = *(int *)v8;
                        }
                    }
                    break;
                }
                case 'n':
                {
                    KoreSourceVarName(table, fr);
                    int v7 = *(int *)(v5 + 56);
                    if (v7 != 0)
                        fr[1] = v7 + 8;
                    if (fr[1] == 0)
                        fr[1] = (int)"(anonymous)";
                    break;
                }
                case 'u':
                    fr[6] = *(unsigned char *)v5;
                    fr[7] = *(unsigned char *)(v5 + 1);
                    fr[8] = ebp;
                    break;
                default:
                    break;
            }
            c = *++flags;
        } while (*flags != 0);
        if (ff != 0)
        {
            int top = *(int *)(table + 28);
            *(int *)top = desc;
            *(int *)(top + 4) = 9;
            *(int *)(table + 28) = top + 8;
        }
        if (fL != 0)
        {
            if ((unsigned int)(*(int *)(table + 28) + 24) > (unsigned int)*(int *)(table + 36))
                KoreReallocValueStack(table + 4, table, 3);
            int v11 = KoreAllocHashTable(table, 1, 1);
            *(int *)(*(int *)(table + 28) + 4) = 5;
            *(int *)(*(int *)(table + 28)) = v11;
            *(int *)(table + 28) += 8;
            if (v5 != 0)
            {
                int v12 = 0;
                while (v12 < *(int *)(v5 + 36))
                {
                    int v13 = *(int *)(table + 28);
                    *(int *)v13 = 1;
                    *(int *)(v13 + 4) = 1;
                    v13 += 8;
                    *(int *)(table + 28) = v13;
                    int v14 = *(int *)(*(int *)(v5 + 40) + 4 * v12);
                    int is5 = *(int *)(v13 - 12) == 5;
                    int v16 = v13 - 8;
                    int v17 = *(int *)(v13 - 16);
                    int v25 = v14;
                    if (is5)
                    {
                        int v18 = v14 - 1;
                        int v23 = v17;
                        if ((unsigned int)v18 >= (unsigned int)*(int *)(v17 + 16))
                        {
                            int v22[2];
                            v22[0] = (int)(float)v25;
                            v22[1] = 3;
                            KoreTableSet(v17, table, v22[0], v16);
                            v17 = v23;
                        }
                        else
                        {
                            int v19 = *(int *)v16;
                            int v24 = ((int *)v16)[1];
                            int v20 = *(int *)(v17 + 12);
                            *(int *)(v20 + 8 * v18) = v19;
                            *(int *)(v20 + 8 * v18 + 4) = v24;
                        }
                        if (*(int *)(*(int *)table + 60) == 1)
                            KoreDebugMarkDirty(v17 - 8, v16);
                    }
                    else
                    {
                        int v21 = KoreEnsureBackingTable(v17, table, 0, 0, v14);
                        KoreArraySet(v21, table, v14, v16);
                    }
                    *(int *)(table + 28) -= 8;
                    ++v12;
                }
            }
        }
    }
    return 1;
}

// ---- sub_5D9090: fill a C frame record from the 8-byte value
// descriptor, walking the flag characters.  'S' sets the "C" type /
// "=[C]" description / "[C]" buffer, 'n' resolves the name, 'l' clears
// the line, 'u' copies the two 16-bit value words; 'f' pushes the
// descriptor as a type-10 value and 'L' pushes an 8-byte zero record. ----
static int KoreFillCFrame(int *fr, int table, int desc, const char *flags)
{
    char c = *flags;
    int fL = 0;                    // 'L' seen
    int ff = 0;                    // 'f' seen
    if (c != 0)
    {
        do
        {
            switch (c)
            {
                case 'L':
                    fL = 1;
                    break;
                case 'S':
                    *(int *)(fr + 16) = (int)"=[C]";
                    *(int *)(fr + 12) = (int)"C";
                    *(int *)(fr + 36) = -1;
                    *(int *)(fr + 40) = -1;
                    (void)KoreStrncpy((char *)(fr + 44), 0x200u, "[C]");
                    *(char *)(fr + 555) = 0;
                    break;
                case 'f':
                    ff = 1;
                    break;
                case 'l':
                    *(int *)(fr + 20) = -1;
                    break;
                case 'n':
                    KoreSourceVarName(table, fr);
                    break;
                case 'u':
                    *(int *)(fr + 28) = 0;
                    *(int *)(fr + 24) = *(short *)(desc + 8);
                    *(int *)(fr + 32) = *(short *)(desc + 10);
                    break;
                default:
                    break;
            }
            c = *++flags;
        } while (*flags != 0);
        if (ff != 0)
        {
            int *v7 = *(int **)(table + 28);
            *v7 = desc;
            v7[1] = 10;
            *(int *)(table + 28) = (int)(v7 + 2);
        }
        if (fL != 0)
        {
            int v8 = *(int *)(table + 28);
            *(int *)(v8 + 4) = 0;
            *(int *)(table + 28) = v8 + 8;
        }
    }
    return 1;
}

// ---- sub_5D9240: resolve the frame that contains the Nth value in the
// traceback (walking the circular 16-byte frame list backward,
// subtracting each frame's local-count+1) and initialize the 568-byte
// frame record (defaults, then the frame index at +0x230 and the
// partial-remaining flag at +0x234).  Returns 1 on success, 0 when the
// index is negative or out of range. ----
static int KoreResolveFrameIndex(int table, int frameNo, int *fr)
{
    int v3 = frameNo;
    *(int *)(fr + 4) = 0;
    *(int *)(fr + 8) = (int)"";          // unk_1ADDF82 (empty)
    *(int *)(fr + 12) = 0;
    *(int *)(fr + 16) = 0;
    *(int *)(fr + 20) = -1;
    *(int *)(fr + 24) = 0;
    *(int *)(fr + 28) = 0;
    *(int *)(fr + 36) = -1;
    *(int *)(fr + 40) = -1;
    *(char *)(fr + 44) = 0;
    *(int *)(fr + 560) = -1;
    *(int *)(fr + 564) = -1;
    if (frameNo < 0)
        return 0;
    int v5 = (*(int *)(table + 12) - *(int *)(table + 4)) >> 4;
    if (v5 < 0)
        return 0;
    short *i = (short *)(16 * v5 + *(int *)(table + 4) + 8);
    for (; ; i -= 8)
    {
        int v7 = *i + 1;
        if (v3 < v7)
            break;
        --v5;
        v3 -= v7;
        if (v5 < 0)
            return 0;
    }
    *(int *)(fr + 560) = v5;
    *(int *)(fr + 564) = v3 > 0;
    return 1;
}

// ---- sub_5E1520: resolve the function name / type / line for a frame,
// filling the 568-byte record.  Three paths: (a) a '>'-prefixed flag
// pops one 8-byte value from the top of the value array and resets the
// frame state; (b) a tail-call frame (frame[141] != 0) writes the
// "tail" / "=(tail call)" labels and consumes the 'f' / 'L' value slots;
// (c) otherwise it dispatches to the Lua (type 9) or C (type 10) frame
// filler based on the row's type word. ----
static int KoreResolveFrameInfo(int table, const char *flags, int *fr)
{
    char *v3 = (char *)flags;
    int v7, v8;
    if (*flags == 62)   // '>'
    {
        int top = *(int *)(table + 28);
        if ((int)((top - *(int *)(table + 32)) & 0xFFFFFFF8) < 8)
            return 0;
        v7 = *(int *)(top - 8);
        v8 = *(int *)(top - 4);
        v3 = (char *)flags + 1;
        *(int *)(table + 28) = top - 8;
        *(int *)(fr + 564) = 0;
        *(int *)(fr + 560) = -1;
    }
    else
    {
        if (*(int *)(fr + 564) != 0)   // tail-call frame
        {
            *(int *)(fr + 12) = (int)"tail";
            *(int *)(fr + 16) = (int)"=(tail call)";
            (void)KoreStrncpy((char *)(fr + 44), 0x200u, "(tail call)");
            *(char *)(fr + 555) = 0;
            *(int *)(fr + 8) = (int)"";       // unk_1ADDF7F (empty)
            *(int *)(fr + 4) = (int)"";       // unk_1ADDF7F (empty)
            int v11 = 0, v10 = 0;
            char *p = (char *)flags;
            while (*p != 0)
            {
                if (*p == 'f')
                    v11 = 1;
                else if (*p == 'L')
                    v10 = 1;
                ++p;
            }
            if (v11 != 0)
            {
                int t = *(int *)(table + 28);
                *(int *)(t + 4) = 0;
                *(int *)(table + 28) = t + 8;
            }
            if (v10 != 0)
            {
                int t = *(int *)(table + 28);
                *(int *)(t + 4) = 0;
                *(int *)(table + 28) = t + 8;
            }
            return 1;
        }
        int v15 = *(int *)(fr + 560);
        int v16;
        if (v15 == (*(int *)(table + 12) - *(int *)(table + 4)) >> 4)
            v16 = *(int *)(table + 32);
        else
            v16 = *(int *)(16 * (v15 + 1) + *(int *)(table + 4));
        v7 = *(int *)(v16 - 8);
        v8 = *(int *)(v16 - 4);
    }
    int v17 = v8 - 9;
    if (v17 == 0)
        return KoreFillLuaFrame(fr, table, v7, v3);
    if (v17 != 1)
        return 0;
    return KoreFillCFrame(fr, table, v7, v3);
}

// ---- sub_5D8D50: the local-variable name for the Nth local of the
// frame.  Returns the resolved name, "(*temporary)" for an unnamed local
// within the frame's local range, or 0 when out of range / tail-call. ----
static int KoreGetLocalName(int table, int *fr, int localIndex)
{
    if (*(int *)(fr + 564) != 0)
        return 0;
    int v3 = *(int *)(fr + 560);
    int frameCount = (*(int *)(table + 12) - *(int *)(table + 4)) >> 4;
    if (v3 < 0 || v3 > frameCount || localIndex <= 0)
        return 0;
    int result = 0;
    if (KoreFrameRowValid(table, v3) != 0)
    {
        int entry = KoreFrameRowEntry(table, v3);
        int offset = KoreFrameLocalBase(fr, table);   // sub_5D8D30 return
        result = KoreLocalNameAt(offset, localIndex, *(int *)entry);
    }
    if (result == 0)
    {
        int v6 = KoreFrameLocalStart(table, v3) + 8 * localIndex - 8;
        return v6 < KoreFrameLocalEnd(table, v3) ? (int)"(*temporary)" : 0;
    }
    return result;
}

// ---- sub_5F1A20: the "Kore Panic" traceback printer (the top of the
// error path).  Prints the main / state names, the unprotected error
// string (the top value, reformatted), and a full function / local
// traceback; returns -1.  [NOT byte-identical] placement-dependent (the
// relative calls to the VM-printf at *a1+692, the frame fillers, the
// intern / alloc helpers) and it references the high-VA string slots
// unk_1ADDF7E / unk_1ADDF7F / unk_1ADDF82.
static int KorePanicTraceback(int table)
{
    int *T = (int *)table;
    int top = T[7] - 8;
    int errstr = 0;
    if (top >= T[8])
        errstr = KoreFormatValue(table, top, 0);
    else
        errstr = 0;
    KoreVprintfFn vprintf = *(KoreVprintfFn *)(T[0] + 692);
    int mainstate = *(int *)(*(int *)(T[0] + 228) + 72) + 8;
    vprintf(table, "Kore Panic - Main State: %s - State name: %s\n\n",
            (const char *)mainstate, (const char *)(T[18] + 8));
    vprintf(table, "Unprotected error (%s)\n\n", (const char *)errstr);
    vprintf(table, "Full Traceback:\n\n");
    int frameInfo[142];   // the 568-byte frame record
    for (int i = 1; KoreResolveFrameIndex(table, i, frameInfo) != 0; ++i)
    {
        int name = frameInfo[1];
        if (name == 0)
            name = (int)"?";
        KoreResolveFrameInfo(table, "Snlu", frameInfo);
        vprintf(table, "Function %s() %s Line %d\n", (const char *)name,
                (const char *)(frameInfo + 0x2C), frameInfo[5]);
        for (int j = 1; ; ++j)
        {
            int localName = KoreGetLocalName(table, frameInfo, j);
            if (localName == 0)
                break;
            int v16 = frameInfo[140];
            int v6;
            if (v16 == (*(int *)(table + 12) - *(int *)(table + 4)) >> 4)
                v6 = *(int *)(table + 32);
            else
                v6 = *(int *)(16 * (v16 + 1) + *(int *)(table + 4));
            int *v7 = (int *)T[7];
            *v7 = *(int *)(v6 + 8 * j - 8);
            v7[1] = *(int *)(v6 + 8 * j - 4);
            v7 += 2;
            T[7] = (int)v7;
            int v8 = (int)v7 - 8;
            int v9 = 0;
            if ((unsigned int)v8 >= (unsigned int)T[8])
                v9 = KoreFormatValue(table, v8, 0);
            else
                v9 = 0;
            vprintf(table, "    Local %2d: %s = %s\n", j,
                    (const char *)localName, (const char *)v9);
            T[7] -= 8;
        }
    }
    return -1;
}

// ---- KoreHeapInitGrow's callees: the VM-heap alloc-node bookkeeping ----

// sub_5D56D0 (0x5D56D0 - 0x5D5704) -- KoreHeapPanic: the OOM abort. The
// heap sub-object's +0x3C / +0x40 / +0x44 words are the OOM-handler list
// (head / tail / pending node) whose nodes link through their +0x50 next.
// When the +0x44 pending node is non-null and not already the +0x40 tail it
// is spliced in: the +0x3C head becomes the node's old +0x50 next, the node's
// +0x50 next is cleared, the old tail's +0x50 next becomes the old head, and
// the +0x40 tail becomes the node; then longjmp(*(obj+0), 1) back into the
// KoreHeapInitGrow setjmp frame (the +0x00 slot is the published jmp buffer).
// [NOT byte-identical] a pure thiscall in the original (declared object-first
// here) that ends in a relative call to the _longjmp IAT slot (high-VA
// import), so it is placement-dependent.
static void KoreHeapPanic(int obj)
{
    int *h = (int *)obj;
    int node = h[17];                    // the +0x44 pending OOM-handler node
    if (node != 0 && node != h[16])      // skip when null or already the tail
    {
        int head = h[15];                // the +0x3C OOM-handler list head
        h[15]  = *(int *)(node + 0x50);  // head  := node's next
        *(int *)(node + 0x50) = 0;       // node's next := 0 (detach)
        *(int *)(h[16] + 0x50) = head;   // old tail's next := old head
        h[16] = node;                    // tail := node
    }
    longjmp(*(jmp_buf *)h[0], 1);        // back into the KoreHeapInitGrow setjmp
}

// sub_5D5B20 (0x5D5B20 - 0x5D5D1E) -- KoreDeallocAllocNode: free an
// allocation-node block (and its type-specific sub-objects) through the
// object's block-dealloc fn (obj+0x0C, called cdecl as fn(obj+0x10, ptr,
// size, 0)), updating the object's used-bytes counter (obj+0x04) as each
// piece is released. The node is the 8-byte free-list header {[0] (size <<
// 2) | flags, [1] next | 2-bit node type}; the type (the low 2 bits of the
// next word) selects the sub-object layout: type 0 owns no sub-objects (the
// plain block, sized node[0] >> 2, released and returned at once); type 1
// owns the 20*(node[3]+1)-byte block at node+0x10 (the counter charged
// -20 - 20*node[3]) and the 8*node[6]-byte block at node+0x14 (charged
// -8*node[6]); type 2 owns the 40 + 8*((node[11]-node[12]) >> 3)-byte block
// at node+0x30 (gated on node[12] non-zero) and always releases node[3]
// with size 16*((node[4]-node[3]) >> 4) (0 when node[3] is 0); type 3 owns
// the blocks at node+0x10 / +0x18 / +0x20 / +0x30 / +0x48 / +0x38 sized
// 4*node[3] / 8*node[5] / 4*node[7] / 4*node[11] / 12*node[17] /
// 4*node[13] (each gated on its pointer non-zero). Every other type falls
// through to the shared final step (release the node's own block, size node
// [0] >> 2, through the same fn); a corrupt type >= 4 skips even that
// (the original returns the type word, which both callers ignore).
// KoreDrainFreeList and the VM-heap detach (KoreDetachHeap) call it for
// every unclaimed / pending node. [NOT byte-identical] a thiscall + retn 4
// hybrid in the original (declared object-first here), placement-dependent.
static int KoreDeallocAllocNode(int obj, int node)
{
    int *o = (int *)obj;
    int *n = (int *)node;
    int ctx = o[0x10 / 4];
    int (*fn)(int, int, int, int) = (int (*)(int, int, int, int))o[0x0C / 4];
    switch (n[1] & 3)
    {
    case 0:
        o[1] -= (unsigned)n[0] >> 2;
        return fn(ctx, node, (unsigned)n[0] >> 2, 0);
    case 1:
        if (n[4] != 0)
        {
            o[1] += -20 - 20 * n[3];
            fn(ctx, n[4], 20 * (n[3] + 1), 0);
        }
        if (n[5] != 0)
        {
            o[1] += -8 * n[6];
            fn(ctx, n[5], 8 * n[6], 0);
        }
        break;
    case 2:
        if (n[12] != 0)
        {
            int size = 40 + 8 * ((n[11] - n[12]) >> 3);
            o[1] -= size;
            fn(ctx, n[12], size, 0);
        }
        {
        int size = (n[3] != 0) ? 16 * ((n[4] - n[3]) >> 4) : 0;
        o[1] -= size;
        fn(ctx, n[3], size, 0);
        }
        break;
    case 3:
        if (n[4] != 0)
        {
            o[1] -= 4 * n[3];
            fn(ctx, n[4], 4 * n[3], 0);
        }
        if (n[6] != 0)
        {
            o[1] -= 8 * n[5];
            fn(ctx, n[6], 8 * n[5], 0);
        }
        if (n[8] != 0)
        {
            o[1] -= 4 * n[7];
            fn(ctx, n[8], 4 * n[7], 0);
        }
        if (n[12] != 0)
        {
            o[1] -= 4 * n[11];
            fn(ctx, n[12], 4 * n[11], 0);
        }
        if (n[18] != 0)
        {
            o[1] -= 12 * n[17];
            fn(ctx, n[18], 12 * n[17], 0);
        }
        if (n[14] != 0)
        {
            o[1] -= 4 * n[13];
            fn(ctx, n[14], 4 * n[13], 0);
        }
        break;
    default:   // a corrupt type: the original falls straight to the
        return 0;                     // epilogue (return reg = the type word)
    }
    o[1] -= (unsigned)n[0] >> 2;
    return fn(ctx, node, (unsigned)n[0] >> 2, 0);
}

// sub_5D5D30 (0x5D5D30 - 0x5D5DCD) -- KoreDrainFreeList: walk the free-list
// object's (obj) block list from the cursor node's (obj+0x28) next, claiming
// the free blocks and releasing the unclaimed pending ones. Each list node
// is 8 bytes {flags, next | 2-bit state}: a node with flags bit 0 set is a
// plain free block (the budget word decrements by 1, the cursor advances
// onto the node, and its flag bit 0 is cleared); a node with the flag clear
// is a pending allocation (spliced out from under the cursor — the cursor's
// next word keeps its own low 2 state bits, budget charged 16 — and freed
// through KoreDeallocAllocNode). With the claim word set, the walk returns 0
// (the caller zeroes the budget and panics when the guard is armed) as soon
// as the budget word is drained to 0 or below. When the list runs out — or
// the cursor's next is empty from the start — the low-2-bit state words are
// folded (the cursor's next word := old obj+0x1C ^ ((old obj+0x1C ^ next) &
// 3), obj+0x1C := old obj+0x24 ^ ((old obj+0x24 ^ old obj+0x1C) & 3),
// obj+0x24 &= 3), the cursor is zeroed, and 1 is returned. The table word
// (the heap's API table, the original's a2) is unused by the body.
// [NOT byte-identical] a thiscall + retn 0Ch hybrid in the original
// (declared object-first here), placement-dependent (relative call to
// KoreDeallocAllocNode).
static int KoreDrainFreeList(int obj, int table, int claim, int budget)
{
    (void)table;
    int *o = (int *)obj;
    int head = o[0x28 / 4];
    if ((*(int *)(head + 4) & ~3) != 0)
    {
        int node = *(int *)(head + 4) & ~3;
        for (;;)
        {
            int flags = *(int *)node;
            int next  = *(int *)(node + 4) & ~3;
            if (flags & 1)
            {
                --budget;
                o[0x28 / 4] = node;
                *(int *)node = flags & ~1;
            }
            else
            {
                int cur = o[0x28 / 4];
                *(int *)(cur + 4) = (*(int *)(cur + 4) & 3) | next;
                budget -= 16;
                (void)KoreDeallocAllocNode(obj, node);
            }
            node = next;
            if (claim != 0 && budget <= 0)
                return 0;
            if (node == 0)
                break;
        }
    }
    int cur = o[0x28 / 4];
    *(int *)(cur + 4) = o[0x1C / 4] ^ ((o[0x1C / 4] ^ *(int *)(cur + 4)) & 3);
    o[0x1C / 4] = o[0x24 / 4] ^ ((o[0x24 / 4] ^ o[0x1C / 4]) & 3);
    o[0x24 / 4] &= 3;
    o[0x28 / 4] = 0;
    return 1;
}

// sub_5D9F80 (0x5D9F80 - 0x5D9FBE) -- KoreFlagAllocRefs: mark the adopted /
// in-use bit (bit 0 of the header word 4 bytes before the payload) for the
// reference list described by a1 -- a1[0] = the reference count, a1[5]
// (a1+0x14) = the first reference pointer, and a1[6..] (a1+0x18 + 4*i, the
// index masked to a byte) = the remaining reference pointers. Each reference
// p is flagged only when the pointed-at word is signed non-negative (a live
// payload, not a sentinel). Returns the last reference pointer read (the
// first one when the count is 0). Original convention: stdcall (retn 4).
// Byte-identical: the original's exact instruction sequence is assembled in
// engine/luavm_asm.asm (ml.exe, linked as luavm_asm.obj) because the
// 7-byte `lea esp, [esp+0]` nop (8D A4 24 00 00 00 00) and the
// `mov eax, [eax+edx+18h]` (8B 44 10 18) form cannot be emitted by the C
// inline assembler; the body is call- and reference-free, so it matches at
// any placement.
extern "C" int __stdcall KoreFlagAllocRefs(int a1);

// sub_5DF740 (0x5DF740 - 0x5DF9C6) -- KoreInitAllocNode8: adopt / register a
// type-8 (heap-block) alloc node, recursing through the node's sub-objects.
// Two modes: in new mode (node == 0) it registers the payload (ptr) by
// first checking the node flag byte at ptr-8 (already set: bail with a null
// return), then growing the primary alloc-node table (obj+0x20 list of
// 24-byte entries, cursor obj+0x24, capacity obj+0x28) by one slot --
// re-carving the table buffer (KoreHeapBlockAlloc, retrying through the
// last-resort KoreVmAllocExpand expand) at tripled-plus-96-word capacity
// (capacity += 32, old buffer copied with _memcpy and its flag bit cleared)
// when the slot would overflow -- and stamping the entry {type = 8, payload,
// stage = 0, first child = payload+0x2C}. It then charges the alloc budget
// (obj+0x6C) one per node (plus one more when the payload's +0x48 sub-node
// word is non-null, flagging that sub-node when its pointed-at word is
// signed non-negative), zeroes payload+0x50, links the payload into the
// obj+0x3C / obj+0x40 secondary chain (published at the previous node's
// +0x50), panics (KoreHeapPanic) when the guard (obj+0x70) is not -1 and the
// budget drains to 0 or below, and panics again when flags > 0x40. In
// re-adopt mode (node != 0) it resumes adoption of that node's payload from
// the saved stage word (node[2]). Both modes then run the staged adoption
// switch on the entry's stage word: stage 0 walks the entry's child node
// chain (entry[3], each child {flag at child-8, node pair at child+8, next
// at child+12}), flagging each child, charging the budget, re-adopting it
// through KoreInitAllocNode with flags - 2, and repointing entry[3] at the
// remaining chain; stage 1 adopts the payload's +0x30 list through
// KoreInitAllocNode5; stage 2 verifies the payload's +0xE4 back-link points
// at the payload (else skips straight to the pop); stage 3 adopts the
// +0xCC list, flags the +0xD4 payload block, and flags every reference in
// its +0xD4 block (count at +0xD8) through KoreFlagAllocRefs; stage 4
// adopts the +0xDC list, flags the +0xBC payload block and charges the
// budget; stage 6 recurses on the obj+0x08 node with the original flags.
// Every path that reaches the switch pops one slot off the table
// (--obj+0x24) and returns the current table entry pointer. [NOT
// byte-identical] placement-dependent (relative calls into
// KoreHeapBlockAlloc / KoreVmAllocExpand / KoreHeapPanic / KoreInitAllocNode
// / KoreInitAllocNode5 / KoreFlagAllocRefs and itself, plus an IAT _memcpy
// slot); a thiscall + retn 0Ch hybrid in the original (declared object-first
// here). Note: the new-mode early bailout (the flag at ptr-8 already set)
// shares the original's epilogue, where the decrement addend register is
// left undefined by the compiler, so it is treated as a plain null return.
// The per-type helpers the staged adoption forwards to (defined further down
// in this file):
static void   KoreInitAllocNode5(int obj, int ptr, int node, int flags);  // sub_5E0C30
static void   KoreInitAllocNode7(int obj, int ptr, int node, int flags);  // sub_5E1770
static int    KoreInitAllocNode9(int obj, int ptr, int node, int flags);  // sub_5DF9F0
static void   KoreInitAllocNode10(int obj, int ptr, int node, int flags); // sub_5DFB80
static int    KoreInitAllocNode12(int obj, int ptr, int node, int flags); // sub_5DFCE0
static void   KoreInitAllocNode(int obj, int node, int flags);            // sub_5E21E0
static int   *KoreMarkNodeRefs(int obj, int a2);                          // sub_5D5840
// The adopt primitives the per-type routines build on (defined just above the
// type-5 routine):
static void   KoreAdoptAllocNode(int obj, int ptr, int type, int flags);          // sub_5E0A00
static void   KoreReadoptAllocEntry(int obj, int ptr, int entry, int flags);      // sub_5E0B00
static int   *KoreAppendAllocRecord(int obj, int stringPtr, int flags);           // sub_5DDDD0
static int KoreInitAllocNode8(int obj, int ptr, int node, int flags)
{
    int *h = (int *)obj;
    int *result = (int *)node;
    int *v6;
    if (node != 0)
    {
        v6 = (int *)result[1];
    }
    else
    {
        v6 = (int *)ptr;
        if ((*(unsigned char *)(ptr - 8) & 1) != 0)
            return node;                     // 0: already registered
        int cursor = h[6];                   // obj+0x24
        int cap    = h[7];                   // obj+0x28
        h[6] = cursor + 1;
        if (!(cursor + 1 < cap))             // signed: overflow the table
        {
            int size = 8 * (3 * cap + 96);
            int i = KoreHeapBlockAlloc(h[3], size);
            while (i == 0)
            {
                (void)KoreVmAllocExpand(h[1], size);   // last-resort expand
                i = KoreHeapBlockAlloc(h[3], size);
            }
            memcpy((void *)i, (const void *)h[5], 24 * (unsigned)cap);
            *(int *)(h[5] - 8) &= ~1;        // clear the old buffer's flag
            h[7] += 32;
            h[5] = i;
        }
        result = (int *)(h[5] + 8 * (3 * cursor + 3));
        result[0] = 8;
        result[1] = (int)v6;
        result[2] = 0;
        result[3] = v6[11];                  // first child, payload+0x2C
        *(int *)(v6 - 2) |= 1;               // flag the node
        --h[27];                             // charge the alloc budget
        int sub = v6[18];                    // payload+0x48 sub-node
        if (sub != 0)
        {
            if (*(int *)sub >= 0)
                *(int *)((int)sub - 4) |= 1;
            --h[27];
        }
        v6[20] = 0;                          // payload+0x50
        if (h[15] != 0)                      // obj+0x3C secondary chain
            *(int *)(h[16] + 20) = (int)v6;  // previous node's +0x50
        else
            h[15] = (int)v6;
        h[16] = (int)v6;                     // obj+0x40 current node
        if (h[28] != -1 && h[27] <= 0)       // guard armed, budget drained
            KoreHeapPanic(obj);
        if ((unsigned)flags > 0x40)   // original jbe 40h (unsigned)
            KoreHeapPanic(obj);
    }
    switch (result[2])
    {
        case 0:
        {
            int child = result[3];
            if (child != 0)
            {
                do
                {
                    *(int *)(child - 8) |= 1;
                    --h[27];
                    KoreInitAllocNode(obj, child + 8, flags - 2);
                    child = *(int *)(child + 12);
                    result = (int *)(h[5] + 24 * h[6]);
                    result[3] = child;
                } while (child != 0);
            }
            result[2] = 1;
            /* fallthrough */
        }
        case 1:
            result[2] = 2;
            KoreInitAllocNode5(obj, v6[12], 0, flags - 1);  // payload+0x30
            result = (int *)(h[5] + 24 * h[6]);
            /* fallthrough */
        case 2:
            if (*(int *)(v6[0] + 228) != (int)v6)   // +0xE4 back-link
                break;                              // skip to the pop
            result[2] = 3;
            KoreInitAllocNode5(obj, *(int *)(v6[0] + 204), 0, flags - 1);
            result = (int *)(h[5] + 24 * h[6]);
            /* fallthrough */
        case 3:
            result[2] = 4;
            *(int *)(*(int *)(v6[0] + 212) - 8) |= 1;      // +0xD4 block
            for (int j = 0;; ++j)
            {
                int p = v6[0];
                if ((unsigned)j >= (unsigned)(*(unsigned short *)(p + 216)))
                    break;   // +0xD8 reference count
                (void)KoreFlagAllocRefs(*(int *)(*(int *)(p + 212) + 4 * (j & 0xFF)));
            }
            KoreInitAllocNode5(obj, *(int *)(v6[0] + 220), 0, flags - 1);
            result = (int *)(h[5] + 24 * h[6]);
            /* fallthrough */
        case 4:
            result[2] = 5;
            *(int *)(*(int *)(v6[0] + 188) - 8) |= 1;      // +0xBC block
            --h[27];
            /* fallthrough */
        case 5:
            result[2] = 6;
            /* fallthrough */
        case 6:
        {
            int next = h[2];                   // obj+0x08 node
            if (next != 0)
                result = (int *)KoreInitAllocNode8(obj, next, 0, flags);
            break;
        }
        default:
            break;
    }
    --h[6];                                    // pop the slot off the table
    return (int)result;
}

// sub_5E0A00 (0x5E0A00 - 0x5E0ACE) -- KoreAdoptAllocNode: adopt a single
// alloc node given the payload pointer and its type explicitly (the
// {ptr,type} pair is split; cf. KoreInitAllocNode, which reads the pair from
// a node word). Switches on the type: 4 (scalar) sets the 4-byte block
// header's adopted bit (at ptr-4, only when the 4-byte value at ptr is signed
// non-negative and the bit is not already set) and, when the guard (obj+0x70)
// is not -1, charges the alloc budget one (panicking through KoreHeapPanic
// when the budget drains to 0 or below); 5 / 7 / 8 / 9 / 10 / 12 forward to
// the per-type adopt routine with node = 0; any other type is a no-op.
// Original convention: thiscall + retn 0Ch (object-first in ECX here), no
// frame. [NOT byte-identical] placement-dependent (jumptable dispatch plus
// relative calls into the per-type routines and KoreHeapPanic).
static void KoreAdoptAllocNode(int obj, int ptr, int type, int flags)
{
    switch (type)
    {
    case 4:
        if (*(int *)ptr >= 0 && (*(unsigned char *)(ptr - 4) & 1) == 0)
        {
            *(int *)(ptr - 4) |= 1;
            if (*(int *)(obj + 0x70) != -1)
            {
                int budget = *(int *)(obj + 0x6C) - 1;
                if (budget <= 0)
                    KoreHeapPanic(obj);
                *(int *)(obj + 0x6C) = budget;
            }
        }
        break;
    case 5:  KoreInitAllocNode5(obj, ptr, 0, flags);   break;
    case 7:  KoreInitAllocNode7(obj, ptr, 0, flags);   break;
    case 8:  (void)KoreInitAllocNode8(obj, ptr, 0, flags);  break;
    case 9:  (void)KoreInitAllocNode9(obj, ptr, 0, flags);  break;
    case 10: KoreInitAllocNode10(obj, ptr, 0, flags);  break;
    case 12: (void)KoreInitAllocNode12(obj, ptr, 0, flags); break;
    default: break;
    }
}

// sub_5E0B00 (0x5E0B00 - 0x5E0C27) -- KoreReadoptAllocEntry: resume adoption
// of the children of the payload described by a 24-byte alloc-table entry.
// The entry's +0x10 flags word carries two suppress bits: bit 0 set skips the
// non-type-4 adoptions of the child-pair list (the 8-byte {ptr,type} array at
// ptr+0x0C, count at ptr+0x10) and of the 20-byte entries' second field;
// bit 1 set skips the non-type-4 adoptions of the 20-byte entries' first
// field (the array at ptr+0x08, count at ptr+0x04 + 1). Adoption of the child
// list resumes from the entry's +0x08 index and of the 20-byte entries from
// the entry's +0x0C index, republishing the running index into the entry (the
// entry is re-fetched after every adopt because the table may grow) and
// adopting each node through KoreAdoptAllocNode with the flags decremented.
// Finishes by popping one entry off the table (--obj+0x18). Original
// convention: thiscall + retn 0Ch (object-first here). [NOT byte-identical]
// placement-dependent (relative calls into KoreAdoptAllocNode).
static void KoreReadoptAllocEntry(int obj, int ptr, int entry, int flags)
{
    int *h = (int *)obj;
    int *p = (int *)ptr;
    int *e = (int *)entry;
    int adoptAll0 = (e[4] & 1) == 0;   // bit 0 clear -> adopt all (list + field 2)
    int adoptAll1 = (e[4] & 2) == 0;   // bit 1 clear -> adopt all (field 1)
    int f = flags - 1;

    int i = e[2];
    if (i < p[4])
    {
        int count = p[4];
        do
        {
            int *base = (int *)p[3];
            if (adoptAll0 || base[2 * i + 1] == 4)
                KoreAdoptAllocNode(obj, base[2 * i], base[2 * i + 1], f);
            ++i;
            e = (int *)(h[5] + 24 * h[6]);
            e[2] = i;
        } while (i < count);
    }
    int j = e[3];
    if (j < p[1] + 1)
    {
        int count = p[1] + 1;
        int *base = (int *)(p[2] + 20 * j);
        do
        {
            if (base[1] != 0)
            {
                if (adoptAll1 || base[1] == 4)
                    KoreAdoptAllocNode(obj, base[0], base[1], f);
                if (adoptAll0 || base[3] == 4)
                    KoreAdoptAllocNode(obj, base[2], base[3], f);
            }
            ++j;
            base += 5;
            e = (int *)(h[5] + 24 * h[6]);
            e[3] = j;
        } while (j < count);
    }
    --h[6];
}

// sub_5DDDD0 (0x5DDDD0 - 0x5DDE1A) -- KoreAppendAllocRecord: allocate a
// 12-byte record (KoreHeapBlockAlloc on the obj+0x0C heap, retrying through
// the last-resort KoreVmAllocExpand expand on the obj+0x04 vm-core) and push
// it onto the linked list headed at obj+0x2C: the record is {flags, ptr,
// previous head} and the counter at obj+0x58 is incremented. Returns the new
// record. Original convention: thiscall + retn 8 (object-first here).
// [NOT byte-identical] placement-dependent (relative calls into
// KoreHeapBlockAlloc / KoreVmAllocExpand).
static int *KoreAppendAllocRecord(int obj, int stringPtr, int flags)
{
    int *h = (int *)obj;
    int *r;
    for (r = (int *)KoreHeapBlockAlloc(h[3], 12); r == 0; r = (int *)KoreHeapBlockAlloc(h[3], 12))
        (void)KoreVmAllocExpand(h[1], 12);
    r[0] = flags;
    r[1] = stringPtr;
    r[2] = h[11];
    ++h[22];
    h[11] = (int)r;
    return r;
}

// sub_5E0C30 (0x5E0C30 - 0x5E0ED8) -- KoreInitAllocNode5: adopt / register a
// type-5 (interned key/value string) alloc node. Two modes: in new mode
// (node == 0) it registers the payload (ptr) by first checking the node flag
// byte at ptr-8 (already set: bail out), then scanning the payload's interned
// key (KoreLookupInternedString on obj+0x04 with the payload's +0x00 key; the
// 64-bit result's high word must be 4 and the low word's 30-bit length
// non-zero) for 'k' / 'v' characters, ORing bits 2 / 1 into a local flag word
// (bit 1 = key has a 'v', bit 2 = key has a 'k'). It then grows the primary
// alloc-node table (obj+0x20 list of 24-byte entries, cursor obj+0x18,
// capacity obj+0x1C) by one slot -- re-carving the table buffer
// (KoreHeapBlockAlloc, retrying through the last-resort KoreVmAllocExpand
// expand) at tripled-plus-96-word capacity (capacity += 32, old buffer copied
// with memcpy and its flag bit cleared) when the slot would overflow -- and
// stamps the entry {type = 5, payload, index 0, index 0, flag word,
// payload+0x18}. When the flag word is non-zero it also appends a {flags,
// payload, old head} record through KoreAppendAllocRecord, flags the payload
// (ptr-8 |= 1), and, when the payload's +0x00 child word is non-zero,
// re-adopts it through KoreInitAllocNode12 (odd: tagged, & ~1) or
// KoreInitAllocNode5 (even) with the flags decremented, re-fetching the
// entry afterwards. It charges the alloc budget (obj+0x6C) one per node
// (panicking when the guard obj+0x70 is not -1 and the budget drains),
// panics when flags > 0x40, and, when the flag word is non-zero, hands the
// entry to KoreReadoptAllocEntry and returns. In re-adopt mode (node != 0)
// it re-syncs the entry (+0x14 must equal payload+0x18, else +0x08 / +0x0C
// reset to 0 and +0x14 re-stamped), and, when +0x10 is non-zero, calls
// KoreReadoptAllocEntry and returns. Both modes that reach the tail run the
// staged child adoption: adopt the payload's child-pair list (+0x0C array of
// 8-byte {ptr,type} pairs, count at +0x10) and its 20-byte entries (+0x08
// array, count at +0x04 + 1) through KoreAdoptAllocNode with the flags
// decremented, resuming from the entry's +0x08 / +0x0C progress indices and
// republishing them, then pop one entry off the table (--obj+0x18). [NOT
// byte-identical] placement-dependent (relative calls into
// KoreLookupInternedString / KoreHeapBlockAlloc / KoreVmAllocExpand /
// KoreAppendAllocRecord / KoreInitAllocNode12 / itself / KoreHeapPanic /
// KoreReadoptAllocEntry / KoreAdoptAllocNode plus an IAT _memcpy slot); a
// thiscall + retn 0Ch hybrid in the original (declared object-first here).
static void KoreInitAllocNode5(int obj, int ptr, int node, int flags)
{
    int *h = (int *)obj;
    int *p = (int *)ptr;
    int *payload;
    int *entry;

    if (node != 0)
    {
        // re-adopt mode: resume adoption of this entry's payload
        int *n = (int *)node;
        payload = (int *)n[1];
        if (n[5] != payload[6])
        {
            n[2] = 0;
            n[3] = 0;
            n[5] = payload[6];
        }
        if (n[4] != 0)
        {
            KoreReadoptAllocEntry(obj, (int)payload, (int)n, flags - 1);
            return;
        }
        entry = n;
    }
    else
    {
        // new mode: register the payload as a fresh type-5 entry
        if ((*(unsigned char *)(ptr - 8) & 1) != 0)
            return;                          // already registered
        int keyFlags = 0;
        if (p[0] != 0)
        {
            unsigned __int64 r = KoreLookupInternedString(h[1], p[0], 0);
            if ((r >> 32) == 4)
            {
                int *s = (int *)r;
                int len = s[0] & 0x3FFFFFFF;
                for (int i = 0; i < len; ++i)
                {
                    char c = *((char *)s + 8 + i);
                    if (c == 'k')
                        keyFlags |= 2;
                    else if (c == 'v')
                        keyFlags |= 1;
                }
            }
        }
        int cursor = h[6];
        int cap = h[7];
        h[6] = cursor + 1;
        if (cursor + 1 >= cap)               // signed: overflow the table
        {
            int size = 8 * (3 * cap + 96);
            int i = KoreHeapBlockAlloc(h[3], size);
            while (i == 0)
            {
                (void)KoreVmAllocExpand(h[1], size);   // last-resort expand
                i = KoreHeapBlockAlloc(h[3], size);
            }
            memcpy((void *)i, (const void *)h[5], 24 * (unsigned)cap);
            *(int *)(h[5] - 8) &= ~1;        // clear the old buffer's flag
            h[7] += 32;
            h[5] = i;
        }
        entry = (int *)(h[5] + 24 * h[6]);
        entry[0] = 5;
        entry[1] = ptr;
        entry[2] = 0;
        entry[3] = 0;
        entry[4] = keyFlags;
        entry[5] = p[6];
        if (keyFlags != 0)
            (void)KoreAppendAllocRecord(obj, ptr, keyFlags);
        *(int *)(ptr - 8) |= 1;              // flag the node
        int child = p[0];
        if (child != 0)
        {
            if (child & 1)
                (void)KoreInitAllocNode12(obj, child & ~1, 0, flags - 1);
            else
                KoreInitAllocNode5(obj, child, 0, flags - 1);
            entry = (int *)(h[5] + 24 * h[6]);
        }
        int budget = h[27] - 1;
        if (h[28] != -1)
        {
            if (budget <= 0)
                KoreHeapPanic(obj);
            h[27] = budget;
        }
        if ((unsigned)flags > 0x40)
            KoreHeapPanic(obj);
        if (keyFlags != 0)
        {
            KoreReadoptAllocEntry(obj, ptr, (int)entry, flags - 1);
            return;
        }
        payload = p;
    }
    // tail: adopt the payload's children (the shared adoption epilogue)
    int f = flags - 1;
    int i = entry[2];
    if (i < payload[4])
    {
        int count = payload[4];
        do
        {
            int *base = (int *)payload[3];
            KoreAdoptAllocNode(obj, base[2 * i], base[2 * i + 1], f);
            ++i;
            entry = (int *)(h[5] + 24 * h[6]);
            entry[2] = i;
        } while (i < count);
    }
    int j = entry[3];
    if (j < payload[1] + 1)
    {
        int count = payload[1] + 1;
        int *base = (int *)(payload[2] + 20 * j);
        do
        {
            if (base[1] != 0)
            {
                KoreAdoptAllocNode(obj, base[0], base[1], f);
                KoreAdoptAllocNode(obj, base[2], base[3], f);
            }
            ++j;
            base += 5;
            entry = (int *)(h[5] + 24 * h[6]);
            entry[3] = j;
        } while (j < count);
    }
    --h[6];                                  // pop the entry off the table
}

// sub_5E1770 (0x5E1770 - 0x5E189B) -- KoreInitAllocNode7: adopt / register a
// type-7 alloc node. Two modes: in new mode (node == 0) it registers the
// payload (ptr) by first checking the node flag at ptr-4 (already set: bail
// out), then growing the primary alloc-node table (obj+0x20 list of 24-byte
// entries, cursor obj+0x24, capacity obj+0x28) by one slot -- re-carving the
// table buffer (KoreHeapBlockAlloc, retrying through the last-resort
// KoreVmAllocExpand expand) at 8*(3*cap + 96) bytes (capacity += 32, old
// buffer copied with memcpy and its flag bit cleared) when the slot would
// overflow -- and stamping the 2-word entry {type = 7, payload}. It then flags
// the payload (ptr-4 |= 1), charges the alloc budget (obj+0x6C) one, re-adopts
// the payload's +0x00 child through KoreInitAllocNode5 with flags - 1 (when
// non-zero), panics (KoreHeapPanic) when the guard (obj+0x70) is not -1 and the
// budget drains to 0 or below, and panics again when flags > 0x40. In
// re-adopt mode (node != 0) it resumes from the payload saved at node+4. Both
// modes finish by popping one slot off the table (--obj+0x24) and re-adopting
// the payload's +0x04 child through KoreInitAllocNode12 (odd: tagged, & ~1) or
// KoreInitAllocNode5 (even) with the flags decremented. [NOT byte-identical]
// placement-dependent (relative calls into KoreHeapBlockAlloc /
// KoreVmAllocExpand / KoreInitAllocNode5 / KoreInitAllocNode12 /
// KoreHeapPanic, plus an IAT _memcpy slot); a thiscall + retn 0Ch hybrid in
// the original (declared object-first here).
static void KoreInitAllocNode7(int obj, int ptr, int node, int flags)
{
    int *h = (int *)obj;
    int payload;

    if (node != 0)
    {
        // re-adopt mode: resume adoption of this entry's payload
        payload = *(int *)(node + 4);
    }
    else
    {
        // new mode: register the payload as a fresh type-7 entry
        payload = ptr;
        if ((*(unsigned char *)(ptr - 4) & 1) != 0)
            return;                          // already registered
        int cursor = h[6];                   // obj+0x24
        int cap    = h[7];                   // obj+0x28
        h[6] = cursor + 1;
        if (cursor + 1 >= cap)               // signed: overflow the table
        {
            int size = 8 * (3 * cap + 96);
            int i = KoreHeapBlockAlloc(h[3], size);
            while (i == 0)
            {
                (void)KoreVmAllocExpand(h[1], size);   // last-resort expand
                i = KoreHeapBlockAlloc(h[3], size);
            }
            memcpy((void *)i, (const void *)h[5], 24 * (unsigned)cap);
            *(int *)(h[5] - 8) &= ~1;        // clear the old buffer's flag
            h[7] += 32;
            h[5] = i;
        }
        int *entry = (int *)(h[5] + 8 * (3 * cursor + 3));
        entry[0] = 7;
        entry[1] = payload;
        *(int *)(payload - 4) |= 1;          // flag the node
        --h[27];                             // charge the alloc budget (obj+0x6C)
        if (*(int *)payload != 0)
            KoreInitAllocNode5(obj, *(int *)payload, 0, flags - 1);
        if (h[28] != -1 && h[27] <= 0)       // guard armed, budget drained
            KoreHeapPanic(obj);
        if ((unsigned)flags > 0x40)          // original jbe 40h (unsigned)
            KoreHeapPanic(obj);
    }
    --h[6];                                  // pop the slot off the table
    int child = *(int *)(payload + 4);
    if (child != 0)
    {
        if ((child & 1) != 0)
            (void)KoreInitAllocNode12(obj, child & ~1, 0, flags - 1);
        else
            KoreInitAllocNode5(obj, child, 0, flags - 1);
    }
}

// sub_5D5840 (0x5D5840 - 0x5D5971) -- KoreMarkNodeRefs: mark every alloc
// pointer referenced by a payload node as live.  For the payload (a2) it sets
// bit 0 of the 4-byte header word just before each referenced pointer (ptr-4)
// when the value the pointer refers to is non-negative (signed), over: the two
// single slots (a2+0x34 / a2+0x38), the 12-byte-stride reference chain (count
// a2+0x3C, base a2+0x40 -- each reference is the 4 bytes at the start of a
// slot), and the 4-byte pointer array (count a2+0x2C, base a2+0x30).  It then
// walks the 8-byte {ptr, type} entry array (count a2+0x0C, base a2+0x10)
// backward from index (count-1) to 0, marking the entry's ptr when its type
// word is 4 and the referenced value is non-negative.  The "counted marks"
// (the two single slots + the 4-byte array, i.e. the v3 total) are charged off
// the alloc budget (obj+0x6C): either one per child while recursing over the
// child chain (count a2+0x14, base a2+0x18: each child flagged at child-8,
// the budget charged one, then the child re-adopted through itself) plus the
// counted total, or the plain counted total when childless.  thiscall +
// retn 4 in the original (declared object-first here). [NOT byte-identical] a
// self-recursive thiscall hybrid (the C++ translation uses a different frame
// and cannot match the original's byte-for-byte).
static int *KoreMarkNodeRefs(int obj, int a2)
{
    int *p = (int *)a2;
    int *h = (int *)obj;
    int v3 = 0;                          // running "counted mark" total
    int *result = (int *)p[14];          // eax's default carry (a2+0x38)

    int *e = (int *)p[13];               // a2+0x34
    if (e != 0)
    {
        if (*e >= 0)
            *(e - 1) |= 1;
        v3 = 1;
    }
    if (result != 0)                     // a2+0x38
    {
        if (*result >= 0)
            *(result - 1) |= 1;
        v3 += 1;
    }
    if (p[16] != 0 && p[15] > 0)         // a2+0x40 base, a2+0x3C count (12-byte stride)
    {
        int count = p[15];
        int idx = 12 * count;
        do
        {
            result = (int *)*(int *)(p[16] + idx - 12);
            idx -= 12;
            --count;
            if (*result >= 0)
                *(result - 1) |= 1;
        } while (count != 0);
    }
    if (p[12] != 0 && p[11] > 0)         // a2+0x30 base, a2+0x2C count (4-byte)
    {
        int i = 0;
        do
        {
            result = (int *)*(int *)(p[12] + 4 * i);
            v3 += 1;
            if (*result >= 0)
                *(result - 1) |= 1;
            ++i;
        } while (i < p[11]);
    }
    if (p[4] != 0 && p[3] > 0)           // a2+0x10 base, a2+0x0C count (8-byte {ptr,type})
    {
        int r = p[3];
        do
        {
            --r;
            if (*(int *)(p[4] + 8 * r + 4) == 4)
            {
                int *ce = (int *)*(int *)(p[4] + 8 * r);
                if (*ce >= 0)
                    *(ce - 1) |= 1;
            }
        } while (r != 0);
        result = 0;                      // eax = 0 at the loop exit
    }
    if (p[6] != 0 && p[5] > 0)           // a2+0x18 base, a2+0x14 count (child chain, recurse)
    {
        int count = p[5];
        int *base = (int *)p[6];
        do
        {
            int elem = base[count - 1];
            *(int *)(elem - 8) |= 1;
            --h[27];
            --count;
            result = KoreMarkNodeRefs(obj, elem);
        } while (count != 0);
        h[27] -= v3;                     // v3 == v15 (the counted total)
    }
    else
    {
        h[27] -= v3;
    }
    return result;
}

// sub_5DF9F0 (0x5DF9F0 - 0x5DFB80) -- KoreInitAllocNode9: adopt / register a
// type-9 alloc node.  Two modes.  New mode (node == 0): bail when the
// payload's "adopted" flag byte (ptr-8, bit 0) is already set; otherwise grow
// the primary alloc-node table (obj+0x14 buffer of 24-byte entries, cursor
// obj+0x18, capacity obj+0x1C) by one slot -- re-carving the buffer
// (KoreHeapBlockAlloc, retrying through the last-resort KoreVmAllocExpand
// expand) at 8*(3*cap + 96) bytes (capacity += 32, the old buffer copied with
// memcpy and its flag bit cleared) when the slot would overflow -- and stamp
// the 3-word entry {type = 9, payload = ptr, state = -2}.  It then flags the
// payload (ptr-8 |= 1), and -- only when the guard (obj+0x70) is not -1 --
// decrements the alloc budget (obj+0x6C), panicking (KoreHeapPanic) when it
// drains to 0 or below; it panics again when flags > 0x40.  Re-adopt mode
// (node != 0) resumes from the payload (node[1]) using the entry's state word
// (node[2]).  Both modes share a tail: state -2 sets the state to -1 and
// re-adopts the payload's +4 child through KoreInitAllocNode5 with flags - 1
// (when non-zero, then repointing the tracked entry at buffer + 24*cursor);
// state -1 (and the state -2 path) read the payload's +0 child count (the byte
// at payload[0]) into the entry state; a positive count walks the payload's
// child array (payload+0x14, 4-byte pointers, `count` of them) backward,
// flagging each non-null child (child-8 |= 1), charging the budget one, and
// re-adopting it through KoreInitAllocNode with the child's +8 state word and
// flags - 2.  Finally the cursor (obj+0x18) is popped, and the payload's +0
// pointer is returned when its flag byte (payload[0]-8) is already set, else
// it is flagged, the budget is charged, and KoreMarkNodeRefs (sub_5D5840) is
// invoked and returned.  [NOT byte-identical] placement-dependent (relative
// calls into KoreHeapBlockAlloc / KoreVmAllocExpand / KoreHeapPanic /
// KoreInitAllocNode5 / KoreInitAllocNode / KoreMarkNodeRefs, plus an IAT
// _memcpy slot); a thiscall + retn 0Ch hybrid in the original (declared
// object-first here). Replaces the pop-only stub.
static int KoreInitAllocNode9(int obj, int ptr, int node, int flags)
{
    int *h = (int *)obj;
    int nodePtr, payload, state;

    if (node == 0)
    {
        // new mode: register the payload as a fresh type-9 entry
        if ((*(unsigned char *)(ptr - 8) & 1) != 0)
            return node;                       // already adopted
        int cursor = h[6];                     // obj+0x18
        int cap    = h[7];                     // obj+0x1C
        h[6] = cursor + 1;
        if (cursor + 1 >= cap)                 // signed: overflow the table
        {
            int size = 8 * (3 * cap + 96);
            int i = KoreHeapBlockAlloc(h[3], size);
            while (i == 0)
            {
                (void)KoreVmAllocExpand(h[1], size);   // last-resort expand
                i = KoreHeapBlockAlloc(h[3], size);
            }
            memcpy((void *)i, (const void *)h[5], 24 * (unsigned)cap);
            *(int *)(h[5] - 8) &= ~1;          // clear the old buffer's flag
            h[7] += 32;
            h[5] = i;
        }
        int *entry = (int *)(h[5] + 8 * (3 * cursor + 3));
        entry[0] = 9;
        entry[1] = ptr;
        entry[2] = -2;
        *(int *)(ptr - 8) |= 1;                // flag the payload
        if (h[28] != -1)                       // guard armed: account the budget
        {
            int budget = h[27] - 1;
            if (budget <= 0)
                KoreHeapPanic(obj);
            h[27] = budget;
        }
        if ((unsigned)flags > 0x40)
            KoreHeapPanic(obj);
        nodePtr = (int)entry;
        payload = ptr;
        state   = -2;                          // into the state -2 tail
    }
    else
    {
        // re-adopt mode: resume from this entry's payload
        nodePtr = node;
        payload = *(int *)(node + 4);
        state   = *(int *)(node + 8);
    }

    int counter;
    if (state == -2)
    {
        *(int *)(nodePtr + 8) = -1;            // entry state = -1
        int child = *(int *)(payload + 4);
        if (child != 0)
        {
            KoreInitAllocNode5(obj, child, 0, flags - 1);
            nodePtr = h[5] + 24 * h[6];        // buffer + 24*cursor
        }
        int c0 = *(int *)payload;
        counter = *(unsigned char *)c0;
        *(int *)(nodePtr + 8) = counter;       // entry state = child count
    }
    else if (state == -1)
    {
        int c0 = *(int *)payload;
        counter = *(unsigned char *)c0;
        *(int *)(nodePtr + 8) = counter;
    }
    else
    {
        counter = state;
    }

    if (counter > 0)                           // walk the payload's child array
    {
        int *cur = (int *)(payload + 4 * counter + 0x14);
        do
        {
            --counter;
            --cur;
            *(int *)(nodePtr + 8) = counter;   // entry state = running index
            int cp = *cur;
            if (cp != 0)
            {
                *(int *)(cp - 8) |= 1;
                --h[27];
                KoreInitAllocNode(obj, *(int *)(cp + 8), flags - 2);
                nodePtr = h[5] + 24 * h[6];    // buffer + 24*cursor
            }
        } while (counter != 0);
    }

    --h[6];                                    // pop the entry off the table
    int c0 = *(int *)payload;
    if ((*(unsigned char *)(c0 - 8) & 1) != 0)
        return c0;                             // already live
    *(int *)(c0 - 8) |= 1;
    --h[27];
    return (int)KoreMarkNodeRefs(obj, c0);     // sub_5D5840
}

// sub_5DFB80 (0x5DFB80 - 0x5DFCD7) -- KoreInitAllocNode10: adopt / register a
// type-10 alloc node.  Two modes.  New mode (node == 0): bail when the
// payload's "adopted" flag byte (ptr-8, bit 0) is already set; otherwise grow
// the primary alloc-node table (obj+0x14 buffer of 24-byte entries, cursor
// obj+0x18, capacity obj+0x1C) by one slot -- re-carving the buffer
// (KoreHeapBlockAlloc, retrying through the last-resort KoreVmAllocExpand
// expand) at 8*(3*cap + 96) bytes (capacity += 32, the old buffer copied with
// memcpy and its flag bit cleared) when the slot would overflow -- and stamp
// the 3-word entry {type = 10, payload = ptr, state = the payload's +0x08
// signed word (the child slot count)}.  It flags the payload (ptr-8 |= 1)
// and decrements the alloc budget (obj+0x6C) unconditionally (no flags > 0x40
// check, unlike the type-8 / type-9 routines).  Re-adopt mode (node != 0)
// resumes from the entry's payload (node[1]) using the entry's state word
// (node[2]).  Both modes share a tail: a positive state stores the budget and
// walks the payload's child slots (payload + 8*i + 4, i = state down to 1),
// storing the running index into the entry state before re-adopting each slot
// through KoreInitAllocNode with flags - 1 (re-locating the tracked entry at
// buffer + 24*cursor after each recurse in case the table grew); a
// non-positive state skips the walk.  It panics (KoreHeapPanic) when the
// guard (obj+0x70) is not -1 and the budget is 0 or below, pops the slot off
// the table (--obj+0x18), stores the budget back, and, when the payload's
// +0x04 child is non-null, adopts it through KoreInitAllocNode5 with flags -
// 1.  [NOT byte-identical] placement-dependent (relative calls into
// KoreHeapBlockAlloc / KoreVmAllocExpand / KoreHeapPanic / KoreInitAllocNode
// / KoreInitAllocNode5, plus an IAT _memcpy slot); a thiscall + retn 0Ch
// hybrid in the original (declared object-first here). Replaces the pop-only
// stub.
static void KoreInitAllocNode10(int obj, int ptr, int node, int flags)
{
    int *h = (int *)obj;
    int budget = h[27];                 // obj+0x6C alloc budget
    int payload, state;

    if (node != 0)
    {
        // re-adopt mode: resume from this entry's payload / state
        payload = *(int *)(node + 4);
        state   = *(int *)(node + 8);
    }
    else
    {
        // new mode: register the payload as a fresh type-10 entry
        payload = ptr;
        if ((*(unsigned char *)(ptr - 8) & 1) != 0)
            return;                     // already adopted
        int cursor = h[6];              // obj+0x18
        int cap    = h[7];              // obj+0x1C
        state = *(short *)(ptr + 8);    // the payload's +0x08 signed word
        h[6] = cursor + 1;
        if (cursor + 1 >= cap)          // signed: overflow the table
        {
            int size = 8 * (3 * cap + 96);
            int i = KoreHeapBlockAlloc(h[3], size);
            while (i == 0)
            {
                (void)KoreVmAllocExpand(h[1], size);   // last-resort expand
                i = KoreHeapBlockAlloc(h[3], size);
            }
            memcpy((void *)i, (const void *)h[5], 24 * (unsigned)cap);
            *(int *)(h[5] - 8) &= ~1;          // clear the old buffer's flag
            h[7] += 32;
            h[5] = i;
        }
        int *entry = (int *)(h[5] + 8 * (3 * cursor + 3));
        entry[0] = 10;
        entry[1] = payload;
        entry[2] = state;
        *(int *)(payload - 8) |= 1;        // flag the payload
        --budget;                           // charge the alloc budget
    }

    int *entry = (int *)node;
    if (state > 0)                           // walk the child slot chain
    {
        if (node == 0)
            entry = (int *)(h[5] + 24 * h[6]);   // the just-adopted entry
        h[27] = budget;
        do
        {
            int child = payload + 8 * state + 4;
            --state;
            entry[2] = state;                // entry state = running index
            KoreInitAllocNode(obj, child, flags - 1);
            entry = (int *)(h[5] + 24 * h[6]);   // re-locate the entry
        } while (state > 0);
        budget = h[27];
    }
    if (h[28] != -1 && budget <= 0)          // guard armed, budget drained
        KoreHeapPanic(obj);
    --h[6];                                    // pop the slot off the table
    h[27] = budget;
    int child = *(int *)(payload + 4);
    if (child != 0)
        KoreInitAllocNode5(obj, child, 0, flags - 1);
}

// sub_5DFCE0 (0x5DFCE0 - 0x5DFE81) -- KoreInitAllocNode12: adopt / register a
// type-12 (table) alloc node.  Two modes.  New mode (node == 0): bail with a
// zero return when the payload's "adopted" flag byte (ptr-8, bit 0) is already
// set; otherwise grow the primary alloc-node table (obj+0x14 buffer of
// 24-byte entries, cursor obj+0x18, capacity obj+0x1C) by one slot --
// re-carving the buffer (KoreHeapBlockAlloc, retrying through the last-resort
// KoreVmAllocExpand expand) at 8*(3*cap + 96) bytes (capacity += 32, the old
// buffer copied with memcpy and its flag bit cleared) when the slot would
// overflow -- and stamp the 3-word entry {type = 12, payload = ptr, state =
// 0}.  It flags the payload (ptr-8 |= 1) and decrements the alloc budget
// (obj+0x6C) unconditionally (no guard / flags > 0x40 checks, unlike the
// type-5 / 7 / 8 routines).  Re-adopt mode (node != 0) resumes from the
// entry's payload (node[1]) using the entry's state word (node[2]).  Both
// modes share the record walk: the payload's +0x04 word is the table pointer,
// whose +0x00 word is the record count and whose +0x18 word starts an array
// of 16-byte records {word, word, kind, index16}.  For each record from state
// up to count - 1 (record index = state & 0xFF, kind at record+8, index byte
// at record+13): kind 0 (leaf slot) reads the payload's slot index byte and,
// when the slot's type byte (payload + (i & 3) + 4*(i & 0xFC)) is non-zero,
// re-adopts the {slot pointer (payload + 4*i), type} pair through
// KoreInitAllocNode with flags - 1; kind 1 re-adopts the payload's +0x08 word
// through KoreInitAllocNode12 (odd: tagged, & ~1) or KoreInitAllocNode5
// (even) with flags - 1 when non-zero; kind 2 re-adopts the payload's slot i
// (payload + 4*i) through KoreInitAllocNode5 with flags - 1 when non-null;
// any other kind is a no-op.  After each record the running index is stored
// into the current entry's state word (re-located at buffer + 24*cursor in
// case the table grew).  Finishes by popping the slot off the table
// (--obj+0x18) and returning the table buffer base -- or the record count
// when the state was already at / above the count, or 0 on the new-mode early
// bail (the callers discard the result).  [NOT byte-identical]
// placement-dependent (relative calls into KoreHeapBlockAlloc /
// KoreVmAllocExpand / KoreInitAllocNode / KoreInitAllocNode5 / itself, plus
// an IAT _memcpy slot); a thiscall + retn 0Ch hybrid in the original
// (declared object-first here).  Replaces the pop-only stub -- the last of
// the seventeen alloc-node bookkeeping helpers.
static int KoreInitAllocNode12(int obj, int ptr, int node, int flags)
{
    int *h = (int *)obj;
    int payload, state, count, result;

    if (node == 0)
    {
        // new mode: register the payload as a fresh type-12 entry
        payload = ptr;
        if ((*(unsigned char *)(ptr - 8) & 1) != 0)
            return 0;                      // already registered
        int cursor = h[6];                 // obj+0x18
        int cap    = h[7];                 // obj+0x1C
        h[6] = cursor + 1;
        if (cursor + 1 >= cap)             // signed: overflow the table
        {
            int size = 8 * (3 * cap + 96);
            int i = KoreHeapBlockAlloc(h[3], size);
            while (i == 0)
            {
                (void)KoreVmAllocExpand(h[1], size);   // last-resort expand
                i = KoreHeapBlockAlloc(h[3], size);
            }
            memcpy((void *)i, (const void *)h[5], 24 * (unsigned)cap);
            *(int *)(h[5] - 8) &= ~1;      // clear the old buffer's flag
            h[7] += 32;
            h[5] = i;
        }
        node = (int)(h[5] + 8 * (3 * cursor + 3));
        *(int *)node = 12;                 // entry {type, payload, state}
        *(int *)(node + 4) = payload;
        *(int *)(node + 8) = 0;
        *(int *)(payload - 8) |= 1;        // flag the payload
        --h[27];                           // charge the alloc budget (obj+0x6C)
    }
    else
        payload = *(int *)(node + 4);      // re-adopt mode

    state = *(int *)(node + 8);
    int *table = *(int **)(payload + 4);
    count   = *(int *)table;
    if (state < count)
    {
        do
        {
            int *rec = (int *)((char *)table + 0x18 + 16 * (state & 0xFF));
            int kind = *(int *)(rec + 8);
            int idx  = ((unsigned char *)rec)[13];
            if (kind == 0)
            {
                // leaf slot: adopt the payload's slot idx
                int slotType = *(unsigned char *)(payload + (idx & 3)
                                                           + 4 * (idx & 0xFC));
                if (slotType != 0)
                {
                    int pair[2] = { *(int *)(payload + 4 * idx), slotType };
                    KoreInitAllocNode(obj, (int)pair, flags - 1);
                }
            }
            else if (kind == 1)
            {
                int child = *(int *)(payload + 8);
                if (child != 0)
                {
                    if ((child & 1) != 0)
                        (void)KoreInitAllocNode12(obj, child & ~1, 0, flags - 1);
                    else
                        KoreInitAllocNode5(obj, child, 0, flags - 1);
                }
            }
            else if (kind == 2)
            {
                int child = *(int *)(payload + 4 * idx);
                if (child != 0)
                    KoreInitAllocNode5(obj, child, 0, flags - 1);
            }
            ++state;
            *(int *)((char *)h[5] + 8 * (3 * h[6]) + 8) = state;  // entry state
        } while (state < count);
        result = (int)h[5];                // the table buffer base
    }
    else
        result = count;
    --h[6];                                // pop the slot off the table
    return result;
}

// sub_5E21E0 (0x5E21E0 - 0x5E229F) -- KoreInitAllocNode: the alloc-node
// init/adopt dispatcher -- the node's type word (node[1]) selects the
// per-type routine. Thiscall + `retn 8`: `this` is ecx, the node pointer
// (a 2-word header, [0] = payload pointer, [1] = type) and the flags are
// the stack parameters. Type 4 (plain buffer) just marks the byte just
// before the buffer with bit 0 (the "adopted" flag) when the buffer
// pointer is non-negative and the flag is still clear, then decrements
// the alloc budget (obj+0x6C) -- unless the guard word (obj+0x70) is -1,
// which suspends budget accounting -- and panics (KoreHeapPanic) when the
// decrement would drive the budget to 0 or below. Types 5 / 7 / 8 / 9 /
// 10 / 12 forward to their per-type routine with node = 0 (adopt mode).
// [NOT byte-identical] the body has relative calls to the per-type
// helpers and to KoreHeapPanic, so it is placement-dependent.
static void KoreInitAllocNode(int obj, int node, int flags)
{
    int *n = (int *)node;
    switch (n[1])
    {
        case 4:
        {
            int p = n[0];
            if (p >= 0 && (*((unsigned char *)p - 1) & 1) == 0)
            {
                *((unsigned char *)p - 1) |= 1;   // mark the buffer header
                int budget = *(int *)(obj + 0x6C) - 1;  // the alloc budget
                if (*(int *)(obj + 0x70) != -1)
                {
                    if (budget <= 0)
                        KoreHeapPanic(obj);   // longjmps to the grow setjmp
                    *(int *)(obj + 0x6C) = budget;
                }
            }
            break;
        }
        case 5:  KoreInitAllocNode5(obj, n[0], 0, flags);  break;
        case 7:  KoreInitAllocNode7(obj, n[0], 0, flags);  break;
        case 8:  (void)KoreInitAllocNode8(obj, n[0], 0, flags);  break;
        case 9:  (void)KoreInitAllocNode9(obj, n[0], 0, flags);  break;
        case 0xA:(void)KoreInitAllocNode10(obj, n[0], 0, flags); break;
        case 0xC:(void)KoreInitAllocNode12(obj, n[0], 0, flags); break;
        default: break;
    }
}

// sub_5E22D0 (0x5E22D0 - 0x5E2331) -- KoreInitAllocList: re-adopt every node
// of the heap's primary alloc-node list (the obj+0x20 list of 8-byte
// {payload, type} pairs, count at obj+0x24) through KoreInitAllocNode. The
// walk runs from the last pair (base + 8*count - 8) backward down to the
// base: each node's header word is unflagged (bit 0 cleared at payload-4 for
// types 4 / 7, else payload-8), the list count (obj+0x24) is popped, and the
// node pair is re-adopted through KoreInitAllocNode via a stack copy of the
// two words, with flags - 1. A null list base skips the walk entirely.
// [NOT byte-identical] a thiscall + retn 4 hybrid in the original (the heap
// object in ECX, the flags word on the stack; declared object-first here) and
// placement-dependent (relative call into KoreInitAllocNode). The sole caller
// (KoreHeapInitGrow stage 1) discards the return value.
static int KoreInitAllocList(int obj, int flags)
{
    int *h = (int *)obj;
    int base = h[5];                 // obj+0x20 primary alloc-node list
    if (base != 0)
    {
        int *cur = (int *)(base + 8 * h[6] - 8);   // the last node pair
        for (;;)
        {
            if ((unsigned int)cur < (unsigned int)base)
                break;
            int payload = cur[0];
            int type    = cur[1];
            *(int *)((type == 4 || type == 7) ? payload - 4
                                              : payload - 8) &= ~1;
            --h[6];                  // pop the node off the list
            int nodeCopy[2] = { payload, type };
            KoreInitAllocNode(obj, (int)nodeCopy, flags - 1);
            cur -= 2;
        }
    }
    return 0;
}

// sub_5E2340 (0x5E2340 - 0x5E23B6) -- KoreInitAllocTable: re-adopt every node
// of the heap's secondary alloc-node table chain (the obj+0x3C linked list of
// nodes, each node's next pointer at +0x50) through KoreInitAllocNode, first
// zeroing each node's retired payload blocks. For each node i in the chain the
// current node is published at obj+0x44, and (only when the node's
// "retired" bit is set, the low bit at i-8) the node's payload block base
// (i+0x1C, non-null) is memset to zero for 8*((i+0x24 - base + 40) >> 3) - 8
// bytes, then every 8-byte {payload, type} node pair in [i+0x28 .. i+0x1C)
// is re-adopted through KoreInitAllocNode with flags - 1. On exit obj+0x44 is
// reset to null. [NOT byte-identical] a thiscall + retn 4 hybrid in the
// original (the heap object in ECX, the flags word on the stack; declared
// object-first here) and placement-dependent (relative call into
// KoreInitAllocNode plus an IAT call to memset).
static void KoreInitAllocTable(int obj, int flags)
{
    int *h = (int *)obj;
    int i = h[15];                     // obj+0x3C secondary alloc-node chain
    for (; i != 0; i = ((int *)i)[20]) // next node at i+0x50
    {
        int *n = (int *)i;
        h[17] = i;                     // obj+0x44 current node
        if ((*(unsigned char *)(i - 8) & 1) != 0)  // retired bit at i-8
        {
            int base = n[7];           // i+0x1C payload block base
            if (base != 0)
            {
                int span = ((n[9] - base + 40) >> 3);   // (end - base + 40) / 8
                memset((void *)base, 0, 8 * span - 8);  // zero the retired block
            }
            for (int j = n[10]; (unsigned int)j < (unsigned int)n[7]; j += 8)
                KoreInitAllocNode(obj, j, flags - 1);   // i+0x28..i+0x1C node pairs
        }
    }
    h[17] = 0;                         // clear the current-node slot
}

// sub_5DC610 (0x5DC610 - 0x5DC721) -- KoreForEachAllocNode: walk every
// alloc node registered in the VM's alloc-node registry (the heap+0x50
// sub-object) and invoke the callback (a1 = the registry's +0x0C context
// pointer, a2 = the node) on each. When the registry's +0x7E58 single node
// is non-null it is the only visit and the callback's result is returned.
// Otherwise, when the +0x7E40 record count is non-zero, the row chain is
// walked: each row (the +0x7E38 head, linked through +0x7B04) owns a block
// of three 0x1EC0-byte table records at +0x7B00; each record's +0x04 node
// is visited, and when that node is null or child-less (node+0x18 == 0) and
// the record's +0xB20 flag is set, the record's inline node array is
// visited too: the 12-byte chain elements at +0xB18 (each owning a
// 28-byte run of 4-byte nodes at +0x20, linked through +0x24) are walked
// up to the record's +0xB24 end pointer, invoking the callback on every
// 4-byte slot. The walk ends when the record pointer reaches the registry's
// +0x7E44 end (or becomes null); the last row pointer is returned. The
// callback is a plain cdecl int(int, int). Byte-identical: the original's
// exact instruction sequence with the original thiscall + retn 4
// convention (the registry in ECX, the callback on the stack); the body is
// assembled in engine/luavm_asm.asm (ml.exe, linked as luavm_asm.obj)
// because the 3-byte `lea ecx, [ecx]` nop (8D 49 00) after the entry jmp
// cannot be emitted by the C inline assembler -- both it and ml normalize
// the zero-displacement lea to the 2-byte 8D 09 form -- so the nop is raw
// bytes there. Callers invoke it through the KoreForEachAllocFn __thiscall
// function-pointer cast.
extern "C" int KoreForEachAllocNode(int obj, int (*callback)(int, int));
typedef int (__thiscall *KoreForEachAllocFn)(int, int (*callback)(int, int));

// sub_5D59E0 (0x5D59E0 - 0x5D5A1D) -- KoreMarkAllocTree: the stage-1 mark
// pass over the alloc-node tree rooted at a2. Set bit 0 of the node's
// 4-byte block header (at a2 - 8 -- the same low "live" bit the per-type
// adopt routines and the stage-3 chain reassign test), then, when the node
// has children (signed count at a2 + 0x14, 4-byte child array at
// a2 + 0x18), mark each child's block header and recurse into it. a1 is
// the callback context the KoreForEachAllocNode registry walk threads
// through (the registry's +0x0C word, or 0 from KoreHeapInitGrow's direct
// call on the h[21] + 56 child) -- threaded into every recursion but
// otherwise unused. Returns the last child's recursion result (0 when
// childless). Plain cdecl int(int, int).
// Byte-identical: __declspec(naked) inline asm of the original's exact
// 61-byte sequence -- the self-recursive call's -0x30 relative
// displacement and the two short jumps (0x29 / 0xDD) depend only on the
// in-function layout, so the bytes match at any placement.
static int __declspec(naked) KoreMarkAllocTree(int a1, int a2)
{
    (void)a1; (void)a2;
    __asm {
        push esi
        push edi
        mov  edi, [esp+10h]            ; a2, the node
        or   dword ptr [edi-8], 1      ; mark the node's block header
        xor  esi, esi
        cmp  dword ptr [edi+14h], esi  ; the signed child count
        jbe  kmat_done
        push ebx
        mov  ebx, [esp+10h]            ; a1, the context
kmat_loop:
        mov  eax, [edi+18h]            ; the child array
        mov  eax, [eax+esi*4]          ; the child
        or   dword ptr [eax-8], 1      ; mark the child's block header
        mov  ecx, [edi+18h]
        mov  edx, [ecx+esi*4]
        sub  eax, 8
        push edx
        push ebx
        call KoreMarkAllocTree
        inc  esi
        add  esp, 8
        cmp  esi, [edi+14h]
        jb   kmat_loop
        pop  ebx
kmat_done:
        pop  edi
        pop  esi
        ret
    }
}

// sub_5D2950 (0x5D2950 - 0x5D29C0) -- KoreReleaseAllocRecords: the per-node
// record release the sweep (KoreSweepAllocNodes, sub_5D5980) calls on each
// unmarked alloc node, and which is also used directly by the VM hash /
// table code (sub_5E9AA0, the 0x5D9390 dispatch thunk, KoreHashTableInsert).
// Walks the node's own 16-byte-entry record list (head at node+0x2C; entries
// linked via entry+0x0C) and splices out every entry whose key (entry+0x08,
// a pointer) is >= the threshold (the node's +0x28 word).  For each such
// entry it copies the pointed-to record's first two dwords into the entry,
// self-references the entry (entry+0x08 = the entry itself) to mark it
// detached, marks the record dirty for the debug GC
// (KoreDebugMarkDirty(entry-8, entry)) when the table's (node[0]'s) +0x3C
// debug flag is 1, and unlinks the entry (updating the head at node+0x2C if
// it is the head, else the previous entry's +0x0C next pointer).  Takes
// (node, threshold); returns nothing.  cdecl in the original (retn, two
// stack args).
// [NOT byte-identical] placement-dependent: the relative call to
// KoreDebugMarkDirty (0x5F7E10) has a displacement that changes with the
// build's placement.
static void KoreReleaseAllocRecords(int node, int threshold)
{
    int *headSlot = (int *)(node + 0x2C);
    int base   = *(int *)node;          // node[0]: the table base
    int prev   = *headSlot;
    int entry  = *headSlot;
    while (entry != 0)
    {
        int *e = (int *)entry;
        int key = e[2];                 // entry+0x08
        if ((unsigned int)key < (unsigned int)threshold)
        {
            prev = entry;               // keep: advance prev
        }
        else
        {
            int *r = (int *)key;        // the pointed-to record
            e[0] = r[0];
            e[1] = r[1];
            e[2] = entry;               // self-reference (detached)
            if (*(int *)(base + 60) == 1)
                KoreDebugMarkDirty(entry - 8, entry);
            int head = *headSlot;       // re-read the head
            if (entry == head)
            {
                int next = *(int *)(head + 0x0C);
                *headSlot = next;
                prev = next;
            }
            else
            {
                ((int *)prev)[3] = *(int *)(entry + 0x0C);   // prev[3] = entry[3]
            }
        }
        entry = *(int *)(entry + 0x0C); // entry = entry[3] (next)
    }
}

// sub_5D5980 (0x5D5980 - 0x5D59D5) -- KoreSweepAllocNodes: the stage-2 sweep
// pass over the heap's alloc-node chain (the obj+0x04 sub-object's +0x4C
// 4-byte list).  Each 19-dword node is checked for the live bit the stage-1
// mark set in its 4-byte block header (node-8): a marked node is kept and
// counted, with the sub-object's +0x6C charge decremented once every third
// marked node; an unmarked node is released via KoreReleaseAllocRecords
// (sub_5D2950, with the node's +0x28 word as the threshold) and unlinked from
// the list (the previous node's +0x4C next pointer skips over it, the charge
// -= 2).  No return value; thiscall in the original.
// [NOT byte-identical] placement-dependent: the relative call to
// KoreReleaseAllocRecords (0x5D2950) has a displacement that changes with the
// build's placement.
static void KoreSweepAllocNodes(int obj)
{
    int *headSlot = (int *)(*(int *)(obj + 4) + 0x4C);   // the list-head slot
    int count = 0;
    int node = *headSlot;
    while (node != 0)
    {
        int *n = (int *)node;
        if ((*(unsigned char *)(node - 8) & 1) != 0)
        {
            ++count;                              // marked / live
            headSlot = &n[19];                    // advance the prev-next slot
            if (count == 3)
            {
                --*(int *)(obj + 0x6C);
                count = 0;
            }
        }
        else
        {
            KoreReleaseAllocRecords(node, n[10]); // unmarked: release it
            *headSlot = n[19];                    // unlink (prev's next skips it)
            *(int *)(obj + 0x6C) -= 2;
        }
        node = n[19];                             // advance to the next node
    }
}

// ---- KoreRebindAllocNodes' callees: the VM's global-table enumeration ----
//
// A VM table object (the KoreVM "globals" table) is laid out:
//   +0x00  (owner / tag)
//   +0x04  hash row count - 1
//   +0x08  20-byte hash row array, a row is {key, type, value, size, next}
//          (next is an absolute row-array pointer; type 3 = integer key,
//          type 4 = string key, 0 = empty, 5..10 / 12 = reference types)
//   +0x0C  8-byte dense row array, a row is {size, state}
//   +0x10  dense row count
// The enumeration walks the dense rows first, then the hash rows; the 2-word
// `key` parameter is the enumerator's in/out cursor of the form
// {index (as float), 3} while walking the dense rows, or {row key, row type}
// while walking the hash rows.  A 2-word `cursor` receives the entry
// {row value, row size} (the "not found" marker pair on exhaustion).

// dword_1DBCFE0 / dword_1DBCFE4 (both image-zero): the "not found" marker
// pair a KoreVM lookup fills when it misses and a table entry holds when it
// is absent.
static int g_dword_1DBCFE0 = 0;
static int g_dword_1DBCFE4 = 0;

// sub_5D30B0 (0x5D30B0 - 0x5D3115) -- KoreGlobalRowHash: the probe index
// into a table's 20-byte row hash array (the mask word first, the {key,
// type} pair second). Type 3 (integer key): (key >> 2) * 0x9E3779B1 & mask;
// type 4 (string key): (key ^ ((key ^ (key>>3)) >> 5)) & mask; anything
// else: the x87-truncated int of the key & mask.
// [NOT byte-identical] trivial reimplementation.
static int KoreGlobalRowHash(int mask, int *key)
{
    if (key[1] == 3)
        return (int)((((unsigned int)key[0] >> 2) * 0x9E3779B1u) & (unsigned int)mask);
    if (key[1] == 4)
    {
        unsigned int k = (unsigned int)key[0];
        return (int)((k ^ ((k ^ (k >> 3)) >> 5)) & (unsigned int)mask);
    }
    return (int)(((unsigned int)(int)(float)key[0]) & (unsigned int)mask);
}

// sub_5D3730 (0x5D3730 - 0x5D37AA) -- KoreFindGlobalStringRow: hash-chain
// search of the table's 20-byte rows for the string key (type 4, key at
// row+0, chain through row+16); returns the row index, or -1 when the table
// is empty (count-1 word == -1), the chain exhausts, or the row index
// unwinds to -1. Thiscall + retn 4 in the original (the table in ECX, the
// key on the stack); a plain function here. [NOT byte-identical]
// placement-dependent (the relative call shape of the original).
static int KoreFindGlobalStringRow(int table, int key)
{
    int *t = (int *)table;
    if (t[1] == -1)
        return -1;
    int *rows = (int *)t[2];
    int k4[2] = { key, 4 };
    int idx = KoreGlobalRowHash(t[1], k4);
    for (;;)
    {
        int *row = rows + 5 * idx;
        int v = (row[1] == 4) ? row[0] : 0;
        if (v == key)
            return idx;
        int next = row[4];
        if (next != 0)
        {
            idx = (next - t[2]) / 20;
            if (idx != -1)
                continue;
        }
        return -1;
    }
}

// sub_5D9940 (0x5D9940 - 0x5D9A86) -- KoreFindGlobalRow: find the 20-byte
// row index of a {key, type} pair in the table's hash rows. Empty table
// (the +0x04 count-1 word == -1) or type-0 key -> -1; an integer key (type
// 3, a whole number) -> the free-block-table lookup KoreFindFreeBlock (its
// -4 miss result is passed through); a string key (type 4) ->
// KoreFindGlobalStringRow. Everything else probes (KoreGlobalRowHash) and
// walks the row chain: a row matches when its type equals the key's type
// and (for type 3) the row key equals the key exactly as floats (an
// unordered NaN comparison falls straight to the chain), or when the key
// words are equal as dwords. Thiscall + retn 8 in the original (the table
// in ECX, the vm-core and the key on the stack; the vm-core is dead).
// [NOT byte-identical] placement-dependent (relative calls).
static int KoreFindGlobalRow(int table, int vmcore, int *key)
{
    (void)vmcore;
    int *t = (int *)table;
    if (t[1] == -1 || key[1] == 0)
        return -1;
    if (key[1] == 3)
    {
        float f = *(float *)key;
        int v = (int)f;
        if ((double)v == (double)f)
            return KoreFindFreeBlock(table, v);
    }
    else if (key[1] == 4)
        return KoreFindGlobalStringRow(table, key[0]);
    int idx = KoreGlobalRowHash(t[1], key);
    int *rows = (int *)t[2];
    for (;;)
    {
        int *row = rows + 5 * idx;
        if (row[1] == key[1])
        {
            if (key[1] == 3)
            {
                float a = *(float *)row;
                float b = *(float *)key;
                if (a == b)
                    return idx;
                if (a != a || b != b)   // unordered (NaN): skip to the chain
                    goto next_row;
            }
            if (row[0] == key[0])
                return idx;
        }
next_row:
        int next = row[4];
        if (next == 0)
            return -1;
        idx = (next - t[2]) / 20;
        if (idx == -1)
            return -1;
    }
}

// ---------------------------------------------------------------------------
// The VM error-message / panic formatter closure.  These push 8-byte
// {pointer, type} cells onto the value stack (top at vmcore[7], base at
// vmcore[8]) and intern the pieces via the intern table at *(vmcore)+0xBC.
// A string cell stores the interned record pointer (the record's low-30
// bits hold its length) with type 4; a number cell stores the float in the
// low 4 bytes with type 3.  The intern table is a linear-probing hash table
// whose bucket array holds pointers to inline records ({length, hash, content}).
// ---------------------------------------------------------------------------

// Push an interned literal string (known length + kore hash) as a {ptr,4} cell.
static void KorePushStringCell(int vmcore, const char *str, int len, unsigned int hash)
{
    int *vm = (int *)vmcore;
    int *entry = KoreInternString((int *)(*(int *)vmcore + 0xBC), vmcore, str, len, hash);
    int *top = (int *)vm[7];
    *top = (int)entry;
    top[1] = 4;
    vm[7] = (int)(top + 2);
}

// ---- sub_5D6A40: insert a freshly-built interned record (buf) into the
// intern hash table.  thiscall (this = the intern table) in the original.
// Linearly probes from bucket[hash & mask]; on a full (hash, length, content)
// match it sets the debug "dirty" flag (bit 0 of the record's 4-byte pre-header)
// when the debug level is 2-4 and returns the existing record; on a miss it
// rehashes when the load factor would exceed half, bumps the count, and stores
// the record in the first empty slot (returns 0).  [NOT byte-identical]
// thiscall hybrid, placement-dependent.
static int *KoreInsertInterned(int *table, int vmcore, int *buf, int len)
{
    int hash = buf[1];
    int *chain = (int *)table[0];
    int mask = table[2];
    int probe = hash;
    int *slot = (int *)chain[probe & mask];
    while (slot != 0)
    {
        if (slot[1] == hash && (*slot & 0x3FFFFFFF) == len
            && memcmp((char *)slot + 8, (char *)buf + 8, len) == 0)
        {
            int debugLevel = *(int *)(*(int *)vmcore + 60);
            if (debugLevel > 1 && debugLevel <= 4 && *slot >= 0)
                *(slot - 1) |= 1;
            return slot;
        }
        probe++;
        slot = (int *)chain[probe & mask];
    }
    if ((unsigned int)(table[1] + 1) > (unsigned int)(table[2] + 1) >> 1)
        KoreRehashInterned(table, vmcore);
    ++table[1];
    // CRASH #49 FIX: the original (sub_5D6A40 at 0x5D6BB2-0x5D6BB8) re-reads
    // the hash, the mask AND the chain base from the table after the possible
    // rehash; the rebuild only re-read the mask, so when this insert grew the
    // table the new record was stored through the stale chain pointer into the
    // abandoned (smaller) bucket array -- the record never reached the active
    // table and the stray write corrupted a bucket (the 5 in B[0xFFFD] that
    // KoreFinalizeVM's KoreRehashAllocNode walk later dereferenced).
    chain = (int *)table[0];
    mask = table[2];    // re-read (the rehash may have resized the table)
    probe = hash;
    while (chain[probe & mask] != 0)
        probe++;
    chain[probe & mask] = (int)buf;
    return 0;
}

// ---- sub_5DA6F0: hash a freshly-allocated buffer's content (buf+8, len bytes)
// with the kore hash, stamp buf[0] = len / buf[1] = hash, and insert the record
// via KoreInsertInterned.  thiscall + retn 0x0C in the original (this = the
// intern table); a plain free function here.  Returns the existing record on a
// match, or 0 when the record was newly inserted.
static int KoreInternBuffer(int vmcore, int *buf, int len)
{
    unsigned int hash = KoreHashKore((char *)buf + 8, len);
    buf[0] = len;
    buf[1] = hash;
    return (int)KoreInsertInterned((int *)(*(int *)vmcore + 0xBC), vmcore, buf, len);
}

// ---- sub_5DC2B0: concatenate the top n value-stack cells into a single
// interned string.  n < 0 is ignored; n == 0 pushes the empty string; n == 1
// is a no-op; n >= 2 first sums the lengths (converting number cells in place
// via KoreNumberToString), allocates len+11, memcpys the string contents into
// buf+8, null-terminates, replaces the n cells with one {buf,4} cell, and
// interns the buffer (freeing the fresh buffer when an identical entry already
// exists).  A non-number / non-string cell raises the panic.
static void KoreConcatValues(int vmcore, int n)
{
    if (n < 0)
        return;
    if (n == 0)
    {
        KorePushStringCell(vmcore, "", 0, 0x6B6F7265u);
        return;
    }
    if (n == 1)
        return;
    int *vm = (int *)vmcore;
    int top = vm[7];
    int totalLen = 0;
    for (int i = -n; i < 0; ++i)
    {
        int *cell = (int *)(top + i * 8);
        int type = cell[1];
        if (type == 3)
            totalLen += KoreNumberToString(vmcore, i);
        else if (type == 4)
            totalLen += (*(int *)cell[0]) & 0x3FFFFFFF;
        else
        {
            KoreTablePanic(vmcore, "can only concat number and string");
            return;
        }
    }
    int buf = (int)KoreAllocVmMem(vmcore, (unsigned int)(totalLen + 11));
    char *dst = (char *)buf + 8;
    int *srcCell = (int *)(top - 8 * n);
    for (int i = 0; i < n; ++i)
    {
        int ptr = srcCell[0];
        int len = (*(int *)ptr) & 0x3FFFFFFF;
        memcpy(dst, (char *)ptr + 8, len);
        dst += len;
        srcCell += 8;
    }
    *dst = 0;
    int *resultCell = (int *)(top - 8 * n);
    vm[7] = (int)(resultCell + 2);
    resultCell[1] = 4;
    *resultCell = buf;
    int existing = KoreInternBuffer(vmcore, (int *)buf, totalLen);
    if (existing != 0)
    {
        *resultCell = existing;
        resultCell[1] = 4;
        int *hp = (int *)(*(int *)vmcore);
        int freeLen = (*(int *)buf & 0x3FFFFFFF) + 15;
        hp[1] -= freeLen;
        ((void (*)(int, int, int, int))hp[3])(hp[4], buf - 4, freeLen, 0);
    }
}

// ---- sub_5D7A90: VM vsprintf -- vsnprintf the format into a 512-byte buffer
// (capping at 511), hash the result, intern it, and push a {entry,4} cell.
// Returns the cell's entry+2 (matching the original's return).
static int KoreVmSprintf(int vmcore, const char *format, void *arglist)
{
    char buf[0x200];
    int len = vsnprintf(buf, 0x200, format, (va_list)arglist);
    if (len < 0 || len > 511)
        len = 511;
    unsigned int hash = KoreHashKore(buf, len);
    int *entry = KoreInternString((int *)(*(int *)vmcore + 0xBC), vmcore, buf, len, hash);
    int *vm = (int *)vmcore;
    int *top = (int *)vm[7];
    *top = (int)entry;
    top[1] = 4;
    vm[7] = (int)(top + 2);
    return (int)(entry + 8);   // the interned payload bytes (the original returns entry + 8)
}

// ---- sub_5DBFE0: variadic wrapper that forwards to the VM vsprintf.
static int KoreVmVprintf(int vmcore, const char *format, ...)
{
    va_list va;
    va_start(va, format);
    int result = KoreVmSprintf(vmcore, format, (void *)va);
    va_end(va);
    return result;
}

// ---- sub_5D2A50: intern a buffer and return its record pointer (the
// original additionally returns {eax=ptr, edx=4} for a stack push).
static int KoreInternPush(int vmcore, const void *src, int len, unsigned int hash)
{
    return (int)KoreInternString((int *)(*(int *)vmcore + 0xBC), vmcore, src, len, hash);
}

// ---- sub_407070: hash a buffer, intern it, and push a {entry,4} cell.
static int KoreAppendString(int vmcore, const void *src, int len)
{
    unsigned int hash = KoreHashKore((const char *)src, len);
    int entry = KoreInternPush(vmcore, src, len, hash);
    int *vm = (int *)vmcore;
    int *top = (int *)vm[7];
    *top = entry;
    top[1] = 4;
    vm[7] = (int)(top + 2);
    return entry;
}

// ---- sub_5E19D0: the message prefix.  Resolves frame 0's source/line; when
// the line is > 0 it vsprintfs "%s:%d: " (source description, line) and
// pushes it; otherwise it pushes the empty string.
static int KoreMessagePrefix(int vmcore, int frameNo)
{
    int fr[142];   // the 568-byte frame record
    if (KoreResolveFrameIndex(vmcore, frameNo, fr) != 0)
    {
        KoreResolveFrameInfo(vmcore, "Sl", fr);
        int line = fr[5];   // fr + 20
        if (line > 0)
            return KoreVmVprintf(vmcore, "%s:%d: ", (char *)(fr + 44), line);
    }
    int *entry = KoreInternString((int *)(*(int *)vmcore + 0xBC), vmcore, "", 0, 0x6B6F7265u);
    int *vm = (int *)vmcore;
    int *top = (int *)vm[7];
    *top = (int)entry;
    top[1] = 4;
    vm[7] = (int)(top + 2);
    return (int)entry;
}

// ---- sub_5E1AA0: build the "stack traceback" text.  When startFrame >= 0 and
// the VM state at vmcore+0x54 is in {-2, 0, -100} it pushes the "stack
// traceback:" header, then for each frame in [startFrame, endFrame) resolves
// its info ("nSl") and appends "\n\t<desc>:" (optional "<line>:") plus a
// per-frame suffix (" in function '<name>'", " ?", " in main chunk", or
// " in function <desc:line>"), consolidating each frame into the running
// string via KoreConcatValues.  Otherwise it pushes "stack traceback:\n".
// [NOT byte-identical] the frame record and loop are placement-dependent.
static void KoreStackTraceback(int vmcore, int frameCtx, int startFrame, int endFrame)
{
    int *vm = (int *)vmcore;   // the value-stack owner (Size in the original)
    int state = *(int *)(frameCtx + 0x54);   // a2[21] (the frame context)
    if (startFrame >= 0 && (state == -2 || state == 0 || state == -100))
    {
        int n0 = (vm[7] - vm[8]) >> 3;
        if ((unsigned int)(vm[7] + 32) > (unsigned int)vm[9])
            KoreReallocValueStack(vmcore + 4, vmcore, 4);
        KorePushStringCell(vmcore, "stack traceback:", 16, (unsigned int)-699903551);
        if (startFrame < endFrame)
        {
            int frame = startFrame;
            do
            {
                int fr[142];
                if (KoreResolveFrameIndex(frameCtx, frame, fr) == 0)
                    return;
                if (KoreResolveFrameInfo(frameCtx, "nSl", fr) == 0)
                    return;
                KoreVmVprintf(vmcore, "\n\t%s:", (char *)(fr + 44));
                int line = fr[5];   // fr + 20 (current line)
                if (line > 0)
                    KoreVmVprintf(vmcore, "%d:", line);
                int name = fr[1];   // fr + 4 (function name)
                if (name != 0 && *(char *)name != 0)
                {
                    KoreVmVprintf(vmcore, " in function '%s'", (char *)name);
                }
                else
                {
                    char c = *(char *)(fr + 12);   // descriptor ('L'/'C'/'m'/'t'/...)
                    if (c == 'C')
                        KorePushStringCell(vmcore, " ?", 2, (unsigned int)-1049149715);
                    else if (c == 'm')
                        KorePushStringCell(vmcore, " in main chunk", 14, (unsigned int)-1721606804);
                    else if (c == 't')
                        KorePushStringCell(vmcore, " ?", 2, (unsigned int)-1049149715);
                    else
                        KoreVmVprintf(vmcore, " in function <%s:%d>", (char *)(fr + 44), fr[9]);
                }
                KoreConcatValues(vmcore, ((vm[7] - vm[8]) >> 3) - n0);
                ++frame;
            } while (frame < endFrame);
        }
    }
    else
    {
        KorePushStringCell(vmcore, "stack traceback:\n", 17, (unsigned int)-1567176437);
    }
}

// ---- sub_5E24E0: the VM message formatter.  Pushes the message prefix
// (frame 0), the vsprintf'ed format string, an optional suffix, a newline, and
// the stack traceback (frames 0-9), then concatenates the 4 (or 5, with a
// suffix) cells into a single interned error message.
static void KoreFormatMessage(int vmcore, const char *format, const char *suffix, va_list args)
{
    int v4 = 4;
    KoreMessagePrefix(vmcore, 0);
    KoreVmSprintf(vmcore, format, (void *)args);
    if (suffix != 0 && *suffix != 0)
    {
        KoreAppendString(vmcore, suffix, (int)strlen(suffix));
        v4 = 5;
    }
    KorePushStringCell(vmcore, "\n", 1, 1798745018u);
    KoreStackTraceback(vmcore, vmcore, 0, 10);
    KoreConcatValues(vmcore, v4);
}

// ---- sub_5F1C30: the VM panic raiser.  Clears heap[0x64], and if a jmp_buf
// is live at vmcore+0x40 it pops the chain (vmcore+0x40 <- the next buffer
// stored at jmp_buf+0x40) and longjmps to it with the code; otherwise it calls
// the error callback at heap+0x290 if set, then the panic traceback.
// [NOT byte-identical] the jmp_buf chain bookkeeping is placement-dependent.
static int KoreRaisePanic(int vmcore, int code)
{
    int *vm = (int *)vmcore;
    int heap = *(int *)vmcore;
    *(int *)(heap + 0x64) = 0;
    int jmpbuf = vm[0x40 / 4];   // the live jmp_buf (next-in-chain at jmpbuf+0x40)
    if (jmpbuf != 0)
    {
        vm[0x40 / 4] = *(int *)(jmpbuf + 0x40);
        jmp_buf *jb = (jmp_buf *)(void *)jmpbuf;
        longjmp(*jb, code);
    }
    void (*errCb)(int) = *(void (**)(int))(heap + 0x290);
    if (errCb != 0)
        errCb(vmcore);
    return KorePanicTraceback(vmcore);
}

// ---- sub_5E2580 (KoreTablePanic): the table-operation error path.  Formats
// the message via the VM formatter (no suffix) and raises the VM panic with
// code -100 (which longjmps to the nearest handler and never returns).  A
// cdecl variadic in the original ((Size, Format, ...)).
static int KoreTablePanic(int vmcore, const char *format, ...)
{
    va_list va;
    va_start(va, format);
    KoreFormatMessage(vmcore, format, 0, va);
    va_end(va);
    return KoreRaisePanic(vmcore, -100);
}

// sub_5D3640 (0x5D3640 - 0x5D3676) -- KoreFindEmptyRow: find an empty
// (type == 0) 20-byte hash row by walking the hash-row count (the table's
// +0x14 word) downward; returns the row index, or -1 when the table has no
// rows (count <= 0) or the walk reaches row 0.  thiscall in the original
// (the table in ECX); a plain free function here.  [NOT byte-identical] a
// thiscall hybrid and placement-dependent.
static int KoreFindEmptyRow(int table)
{
    int *t = (int *)table;
    if (t[5] <= 0)
        return -1;
    int *rows = (int *)t[2];
    for (;;)
    {
        int idx = --t[5];
        if (rows[idx * 5 + 1] == 0)   // the row's type word is 0
            return idx;
        if (idx == 0)
            return -1;
    }
}

// sub_5D3120 (0x5D3120 - 0x5D3188) -- KoreRowRelocateHash: recompute the
// probe index of a {key, type} pair after a table rehash.  Type 3 (integer
// key): the x87 round-to-nearest int of the key & mask; type 4 (string):
// (key ^ ((key ^ (key>>3)) >> 5)) & mask; anything else: (key>>2) *
// 0x9E3779B1 & mask.  [NOT byte-identical] a trivial reimplementation (the
// x87 round-to-nearest is approximated by a plain int cast).
static int KoreRowRelocateHash(int mask, int key, int type)
{
    if (type == 3)
        return (int)(((unsigned int)(int)(float)key) & (unsigned int)mask);
    if (type == 4)
    {
        unsigned int k = (unsigned int)key;
        return (int)((k ^ ((k ^ (k >> 3)) >> 5)) & (unsigned int)mask);
    }
    return (int)((((unsigned int)key >> 2) * 0x9E3779B1u) & (unsigned int)mask);
}

// sub_5D2FB0 (0x5D2FB0 - 0x5D301A) -- KoreProfileIntegerKey: the resize
// profile helper.  If the {payload, type} pair is an exact positive integer
// key (type 3, 1 <= key <= 2^24; the x87 round-to-int + exactness test, the
// sign test, and the 2^24 bound), bump the profile bucket for the key's
// magnitude (bucket 0 holds key 1, bucket b > 0 holds keys in (2^(b-1),
// 2^b] -- bitlen(key-1) through the byte_1AE32B0 table, the -1 shift seed
// putting key 1 into bucket 0) and return 1; any other pair returns 0
// without touching the profile.  usercall in the original (the pair in EAX,
// the counters in ECX).  [NOT byte-identical] a reimplementation of the x87
// float-to-int round / exactness test.
static int KoreProfileIntegerKey(int pair, int counters)
{
    int *p = (int *)pair;
    if (p[1] != 3)
        return 0;
    float f = *(float *)p;
    int k = (int)f;
    if ((float)k != f || k <= 0 || k > 0x1000000)
        return 0;
    unsigned x = (unsigned)k - 1u;
    int shift = -1;
    while (x >= 0x100)
    {
        x >>= 8;
        shift += 8;
    }
    ++((int *)counters)[shift + (int)KoreLog2Byte[(unsigned char)x] + 1];
    return 1;
}

// sub_5D37B0 (0x5D37B0 - 0x5D3806) -- KoreScanResizeProfile: walk the
// resize profile (KoreTableResize's 25-bucket magnitude counts) from
// bucket 0 upward, *total holding the entry count.  *total <= 0: *total :=
// 0, return 0.  Otherwise accumulate the bucket counts while doubling the
// size (1, 2, 4, ...), remembering the size + running count each time the
// running count passes half the size, and stop at the first bucket that
// holds every entry or once the size reaches the total; *total becomes the
// remembered size (0 when the running count never passed half a size) and
// the running count at that remembered size is returned.  stdcall (retn 8)
// in the original.  [NOT byte-identical] a straightforward reimplementation.
static int KoreScanResizeProfile(int counters, int *total)
{
    int *c = (int *)counters;
    int n = *total;
    int acc = 0;
    int result = 0;
    int size = 1;
    int bucket = 0;
    if (n > 0)
    {
        for (;;)
        {
            int k = *c++;
            if (k > 0)
            {
                acc += k;
                if (acc > size >> 1)
                {
                    bucket = size;
                    result = acc;
                }
            }
            if (acc == n)
                break;
            size <<= 1;
            if (size >> 1 >= n)
                break;
        }
    }
    *total = bucket;
    return result;
}

// sub_5E3F20 (0x5E3F20 - 0x5E406F) -- KoreTableResize: the deep resize
// taken when a table insert finds no free hash row.  Bumps the table's
// +0x18 word and builds the 25-bucket magnitude profile: the 8-byte dense
// rows ({value, tag}) are counted non-nil in doubling chunks (chunk 0
// covers index 1, chunk b > 0 covers indices (2^(b-1), 2^b]), then the
// 20-byte hash rows (size word 0 = unused) are counted, each integer
// (type 3) row's key profiled (KoreProfileIntegerKey), and so is the
// incoming key pair.  KoreScanResizeProfile then sizes the new dense part
// from the profile (overwriting the total with the remembered size) and
// the hash part gets (dense non-nil + used hash rows) - rememberedCount +
// 1 bits; it returns KoreResizeHashTable's result.  thiscall + retn 8 in
// the original (declared plain here: the table, the vm-core holder, the
// key pair).  [NOT byte-identical] a thiscall + retn-8 hybrid with
// placement-dependent relative calls.
static int KoreTableResize(int table, int vmcore, int key)
{
    int *t = (int *)table;
    ++t[6];
    int counters[25];
    memset((void *)counters, 0, sizeof(counters));
    int total = 0;
    int start = 1;   // 1-based dense index where the chunk begins
    int chunk = 1;   // the chunk's nominal size (doubles per bucket)
    for (int v5 = 0; v5 < 24; ++v5)
    {
        int count = t[4];
        int nonNil = 0;
        int end = chunk <= count ? chunk : count;
        if (chunk > count)
        {
            if (start > count)
                break;
        }
        else if (start > chunk)
        {
            // the previous chunk was truncated: nothing to count here
        }
        else
        {
            int v10 = end - start + 1;
            int *row = (int *)(t[3] + 8 * start - 8);
            start += v10;
            do
            {
                if (row[1] != 0)
                    ++nonNil;
                row += 2;
                --v10;
            }
            while (v10 != 0);
        }
        counters[v5] += nonNil;
        total += nonNil;
        chunk *= 2;
    }
    int mask = t[1];
    int profiled = 0;   // integer-keyed hash rows that profiled
    int used = 0;       // hash rows in use (size word != 0)
    int i = mask + 1;
    while (i != 0)
    {
        int *row = (int *)(t[2] + 20 * (i - 1));
        --i;
        if (row[3] != 0)
        {
            if (row[1] == 3)
            {
                int pair[2] = { row[0], row[1] };
                if (KoreProfileIntegerKey((int)pair, (int)counters))
                    ++profiled;
            }
            ++used;
        }
    }
    int usedTotal = total + used;
    int newRows = total + profiled;
    if (KoreProfileIntegerKey(key, (int)counters))
        ++newRows;
    int dense = KoreScanResizeProfile((int)counters, &newRows);
    return KoreResizeHashTable(table, vmcore, newRows, usedTotal - dense + 1);
}


// sub_5F7E10 (0x5F7E10 - 0x5F7E6F) -- KoreDebugMarkDirty: mark a referenced
// global as dirty for the debug GC.  `flags` is a pointer to a debug-flag
// byte (the table's -8 header) and `key` is the {payload, type} value pair.
// When the pair's type is a reference type (4..10 or 12), the flag byte's
// bit 0 is clear, and (for type 4) the payload's high bit is clear, the
// payload's header byte (payload-4 for type 4 / 7, else payload-8) has bit 0
// set; for a non-type-4 payload it then appends to the debug track
// (KoreDebugTrackAppend).  thiscall + retn 8 hybrid in the
// original (declared plain here).  [NOT byte-identical] a retn-8 hybrid and
// placement-dependent.
static void KoreDebugMarkDirty(int flags, int key)
{
    int *pair = (int *)key;
    int type = pair[1];
    if (!((type >= 4 && type <= 10) || type == 12))
        return;
    if ((*(unsigned char *)flags & 1) != 0)
        return;
    int payload = pair[0];
    if (type == 4 && (*(int *)payload & 0x80000000) != 0)
        return;
    int header = (type == 7 || type == 4) ? payload - 4 : payload - 8;
    if ((*(unsigned char *)header & 1) != 0)
        return;
    *(int *)header |= 1;
    if (type != 4)
        (void)KoreDebugTrackAppend(flags, pair);
}

// sub_5E5040 (0x5E5040 - 0x5E52AB) -- KoreTableEnsureRow: reserve the 20-byte
// hash row for a {key, type} pair and return the row index the key now
// occupies (or a negative dense index, -index, for a whole-number integer key
// once the table has been resized).  The probe (KoreGlobalRowHash) row is used
// directly when its value word is empty; otherwise a free row
// (KoreFindEmptyRow) is taken and the probe's incumbent is relocated -- either
// chained right after the probe (when the incumbent's rehashed probe
// KoreRowRelocateHash equals the probe) or spliced into its own rehashed chain
// (the incumbent's 20 bytes are copied, the probe row is reset to the "not
// found" globals, and KoreDebugMarkDirty is invoked for the relocated key and
// value halves when the relocated row precedes the probe and the vm's +0x3C
// debug byte is 1) -- then the key pair is written into the reserved row. With
// no free row the value is stashed in the vm-core's +0x60 / +0x64 words and
// the table is resized (KoreTableResize); a whole-number integer key within
// the dense range then returns -index, otherwise the probe is recomputed.
// thiscall + retn 0Ch in the original (declared plain here).  [NOT
// byte-identical] a thiscall + retn 0Ch hybrid, placement-dependent (relative
// calls), and refs the high-VA "not found" globals.
static int KoreTableEnsureRow(int table, int vmcore, int key, int value)
{
    int *t = (int *)table;
    int *kp = (int *)key;      // {key, type}
    int *vp = (int *)value;    // {value, size}
    int *rows;
    int v8;
    for (;;)
    {
        rows = (int *)t[2];
        v8 = (rows != 0) ? KoreGlobalRowHash(t[1], kp) : 0;
        if (rows != 0 && rows[v8 * 5 + 3] == 0)
            break;   // empty probe row: write the key directly
        int freerow = KoreFindEmptyRow(table);
        if (freerow != -1)
        {
            int newhash = KoreRowRelocateHash(t[1], rows[v8 * 5 + 0], rows[v8 * 5 + 1]);
            if (newhash == v8)
            {
                // fast: chain the free row right after the probe
                rows[freerow * 5 + 4] = rows[v8 * 5 + 4];
                rows[v8 * 5 + 4] = (int)(rows + freerow * 20);
                v8 = freerow;
            }
            else
            {
                // walk the rehashed chain to find where the probe sits
                int pos = newhash;
                int found = 0;
                for (;;)
                {
                    int next = rows[pos * 5 + 4];
                    int nidx = (next == 0) ? -1 : (next - (int)rows) / 20;
                    if (nidx == v8)
                    {
                        found = 1;
                        break;
                    }
                    if (nidx == -1)
                        break;   // chain exhausted before the probe
                    pos = nidx;
                }
                if (found)
                {
                    rows[pos * 5 + 4] = (int)(rows + freerow * 20);
                    // copy the probe's 20 bytes into the free row
                    rows[freerow * 5 + 0] = rows[v8 * 5 + 0];
                    rows[freerow * 5 + 1] = rows[v8 * 5 + 1];
                    rows[freerow * 5 + 2] = rows[v8 * 5 + 2];
                    rows[freerow * 5 + 3] = rows[v8 * 5 + 3];
                    rows[freerow * 5 + 4] = rows[v8 * 5 + 4];
                    if (freerow < v8 && *(int *)(*(int *)vmcore + 0x3C) == 1)
                    {
                        int relocated[2] = { rows[v8 * 5 + 0], rows[v8 * 5 + 1] };
                        int rvalue[2]    = { rows[v8 * 5 + 2], rows[v8 * 5 + 3] };
                        KoreDebugMarkDirty(table - 8, (int)relocated);
                        KoreDebugMarkDirty(table - 8, (int)rvalue);
                    }
                    // reset the probe row to the "not found" globals
                    rows[v8 * 5 + 4] = 0;
                    rows[v8 * 5 + 2] = g_dword_1DBCFE0;
                    rows[v8 * 5 + 3] = g_dword_1DBCFE4;
                }
            }
            break;
        }
        // no free row: stash the value and resize the table
        *(int *)(*(int *)vmcore + 0x60) = vp[0];
        *(int *)(*(int *)vmcore + 0x64) = vp[1];
        (void)KoreTableResize(table, vmcore, key);
        *(int *)(*(int *)vmcore + 0x64) = 0;
        int idx = (int)(float)kp[0];
        if (kp[1] == 3 && (double)idx == (double)(float)kp[0] && idx > 0 &&
            (unsigned int)(idx - 1) < (unsigned int)t[4])
            return -idx;
        // else recompute the probe (loop)
    }
    rows[v8 * 5 + 1] = kp[1];
    rows[v8 * 5 + 0] = kp[0];
    return v8;
}

// sub_5E7400 (0x5E7400 - 0x5E7521) -- KoreTableSet: set a {key, type} ->
// {value, size} entry in a VM table.  The table layout is {+0x00 ?, +0x04
// hash mask, +0x08 20-byte hash rows, +0x0C 8-byte dense rows, +0x10 dense
// count, +0x14 hash row count}.  A whole-number integer key (type 3) within
// the dense range is written straight into the dense row (index-1); a NaN
// index raises the "table index is NaN" panic and a nil key (type 0) the
// "table index is nil" panic (both then fall through).  Otherwise the key's
// row is found (KoreFindGlobalRow): a found row gets the value pair written
// into its +0x08 / +0x0C words; a not-found key is inserted (KoreTableEnsureRow)
// -- a non-negative result writes the value into the new hash row (with
// KoreDebugMarkDirty when the vm's +0x3C debug byte is 1), a negative result
// is a dense index that writes into the dense row.  Returns the value's size
// word.  thiscall + retn 0Ch in the original (declared plain here).  [NOT
// byte-identical] a thiscall + retn 0Ch hybrid, placement-dependent (relative
// calls), and refs the high-VA "table index" string globals.
static int KoreTableSet(int table, int vmcore, int key, int value)
{
    int *t = (int *)table;
    int *kp = (int *)key;      // {key, type}
    int *vp = (int *)value;    // {value, size}
    if (kp[1] == 3)
    {
        float f = *(float *)kp;
        if (f != f)   // NaN index
            KoreTablePanic(vmcore, "table index is NaN");
        else
        {
            int idx = (int)f;
            if (idx > 0 && (unsigned int)(idx - 1) < (unsigned int)t[4])
            {
                int *dense = (int *)t[3];
                dense[(idx - 1) * 2 + 0] = vp[0];
                dense[(idx - 1) * 2 + 1] = vp[1];
                return vp[1];
            }
        }
    }
    else if (kp[1] == 0)
        KoreTablePanic(vmcore, "table index is nil");
    int row = KoreFindGlobalRow(table, vmcore, kp);
    // CRASH #49 FIX: for an integer key KoreFindGlobalRow forwards
    // KoreFindFreeBlock's -4 (chain-exhausted miss) unchanged, so `row` can
    // be negative without being -1.  The found-row tail below indexes rows[]
    // with `row`; a negative `row` writes in front of the row array and --
    // when that array sits just past the 64K intern-bucket array -- lands in
    // a live intern bucket (here rows[-17] == B[0xFFFD]), which the finalize
    // walk later dereferences as a node and faults.  Send every negative row
    // down the insert path, not just -1.
    if (row < 0)
    {
        int r = KoreTableEnsureRow(table, vmcore, key, value);
        if (r >= 0)
        {
            if (*(int *)(*(int *)vmcore + 0x3C) == 1)
                KoreDebugMarkDirty(table - 8, key);
            int *rows = (int *)t[2];
            rows[r * 5 + 2] = vp[0];
            rows[r * 5 + 3] = vp[1];
            return vp[1];
        }
        int *dense = (int *)t[3];
        int base = -(r + 1);   // r = -index, so base = index - 1
        dense[base * 2 + 0] = vp[0];
        dense[base * 2 + 1] = vp[1];
        return vp[1];
    }
    int *rows = (int *)t[2];
    rows[row * 5 + 2] = vp[0];
    rows[row * 5 + 3] = vp[1];
    return vp[1];
}

// sub_5D34E0 (0x5D34E0 - 0x5D3587) -- KoreNextHashGlobal: advance the
// enumerator to the first occupied (type != 0) 20-byte hash row at or after
// row `start` (0-based, the count is the +0x04 word + 1): the key pair
// becomes {row key, row type} and the cursor {row value, row size}. On
// exhaustion (an empty row array or the scan reaching the count) the cursor
// becomes the "not found" marker pair (key is left untouched, exactly as
// in the original). Thiscall + retn 12 in the original (the table in ECX,
// the cursor / start / key on the stack). [NOT byte-identical] a thiscall +
// retn 12 hybrid (declared object-first here) and refs the high-VA globals.
static void KoreNextHashGlobal(int table, int *cursor, int start, int *key)
{
    int *t = (int *)table;
    int *rows = (int *)t[2];
    if (rows == 0)
    {
        cursor[0] = g_dword_1DBCFE0;
        cursor[1] = g_dword_1DBCFE4;
        return;
    }
    int n = t[1] + 1;
    int i = start;
    while (i < n && rows[5 * i + 1] == 0)
        ++i;
    if (i >= n)
    {
        cursor[0] = g_dword_1DBCFE0;
        cursor[1] = g_dword_1DBCFE4;
        return;
    }
    int *row = rows + 5 * i;
    key[0]     = row[0];
    key[1]     = row[1];
    cursor[0]  = row[2];
    cursor[1]  = row[3];
}

// sub_5D3590 (0x5D3590 - 0x5D363E) -- KoreNextDenseGlobal: advance the
// enumerator over the table's 8-byte dense rows ({size, state}, count at
// +0x10, base +0x0C): the index resumes at the whole-number float in the
// key (0 when the key type is 0) and skips empty (state 0) rows. On a hit
// the key becomes {index+1 (as a float, + 2^32 when negative, exactly as
// the original), 3} and the cursor {row size, row state}; when the scan
// reaches the count it hands off to the hash rows through
// KoreNextHashGlobal (start 0). Thiscall + retn 8 in the original.
// [NOT byte-identical] a thiscall + retn 8 hybrid (declared object-first
// here) and placement-dependent (the relative call into KoreNextHashGlobal).
static void KoreNextDenseGlobal(int table, int *cursor, int *key)
{
    int *t = (int *)table;
    int i = (key[1] != 0) ? (int)(float)key[0] : 0;
    int count = t[4];
    int *rows = (int *)t[3];
    if (i < count)
        while (i < count && rows[2 * i + 1] == 0)
            ++i;
    if (i >= count)
    {
        KoreNextHashGlobal(table, cursor, 0, key);
        return;
    }
    int next = i + 1;
    *(float *)key = (float)next;
    if (next < 0)
        *(float *)key += 4294967296.0f;  // the original's 2^32 bias branch
    key[1] = 3;
    int *row = rows + 2 * i;
    cursor[0] = row[0];
    cursor[1] = row[1];
}

// sub_5DDBD0 (0x5DDBD0 - 0x5DDE1A) -- KoreNextGlobalByKey: the hash-side
// step of the global enumerator -- find the row of the key (KoreFindGlobalRow
// with the vm-core forwarded, dead) and advance to the next occupied row
// past it (KoreNextHashGlobal, start = row + 1; a -1 miss makes the cursor
// the "not found" marker pair). Returns the cursor pointer. Thiscall +
// retn 12 in the original. [NOT byte-identical] a thiscall + retn 12 hybrid
// (declared object-first here), placement-dependent, and refs the high-VA
// globals.
static int *KoreNextGlobalByKey(int table, int *cursor, int vmcore, int *key)
{
    int idx = KoreFindGlobalRow(table, vmcore, key);
    if (idx == -1)
    {
        cursor[0] = g_dword_1DBCFE0;
        cursor[1] = g_dword_1DBCFE4;
    }
    else
        KoreNextHashGlobal(table, cursor, idx + 1, key);
    return cursor;
}

// sub_5DF6B0 (0x5DF6B0 - 0x5DF73A) -- KoreNextGlobal: one step of the VM's
// global-table enumerator. `key` is the in/out cursor ({index-as-float, 3}
// while walking the dense rows, {row key, row type} while walking the hash
// rows) and `cursor` receives the entry {value, size}; the vm-core (the 2nd
// stack arg) is forwarded to the hash-side step but dead there. The dense
// side runs when the key type is 0 (fresh enumerator) or when it is 3 with
// a whole-number index in 1..dense count (the dense row array's count at
// +0x10 must be > 0); anything else takes the hash side
// (KoreNextGlobalByKey). Returns the cursor pointer. Thiscall + retn 12 in
// the original. [NOT byte-identical] a thiscall + retn 12 hybrid (declared
// object-first here) and placement-dependent (relative calls).
static int *KoreNextGlobal(int table, int *cursor, int vmcore, int *key)
{
    int dense = (key[1] == 0);
    if (!dense && *(int *)(table + 16) > 0 && key[1] == 3)
    {
        float f = *(float *)key;
        int v = (int)f;
        dense = ((double)v == (double)f && v > 0 && v - 1 < *(int *)(table + 16));
    }
    if (dense)
        KoreNextDenseGlobal(table, cursor, key);
    else
        KoreNextGlobalByKey(table, cursor, vmcore, key);
    return cursor;
}

// sub_5E8220 (0x5E8220 - 0x5E83D9) -- KoreRebindAllocNodes: the post-grow
// rebind of the heap's alloc-node chain (obj+0x2C head, a node is {flags,
// table, next}). For each node, every global of the node's table is
// enumerated (KoreNextGlobal, the fresh key from the "not found" globals);
// for each entry whose key half ({row key, row type}) or value half
// ({row value, row size}) carries a reference type (5..10 or 12), whose
// node flag bit is set (bit 2 for the key half, bit 1 for the value half)
// and whose payload header byte is unflagged (the low bit clear at
// pointer-4 for type 4 / 7 payloads, else pointer-8), the global is reset
// through KoreTableSet to the "not found" marker pair, the VM's +0x3C
// debug byte (behind the vm-core's +0x00, the heap's obj+0x04 slot) is
// checked and KoreDebugMarkDirty invoked when it is 1, and the alloc
// budget (obj+0x6C) is charged 5 per rebind. Every third node additionally
// charges the budget 1. The chain head (obj+0x2C) is cleared and the null
// tail returned. [NOT byte-identical] a thiscall in the original (declared
// object-first here), placement-dependent (relative calls into the
// enumerator, KoreTableSet and KoreDebugMarkDirty), and refs the high-VA
// globals.
static int KoreRebindAllocNodes(int obj)
{
    int *h = (int *)obj;
    int *node = (int *)h[11];      // the obj+0x2C alloc-node chain head
    if (node == 0)
    {
        h[11] = 0;
        return 0;
    }
    int vmcore = h[1];             // obj+0x04 (the table enumerator arg, dead)
    int counter = 0;
    for (;;)
    {
        int table = node[1];       // the node's table
        int key[2]  = { g_dword_1DBCFE0, g_dword_1DBCFE4 };
        int nil[2]  = { g_dword_1DBCFE0, g_dword_1DBCFE4 };
        int cursor[2];
        (void)KoreNextGlobal(table, cursor, vmcore, key);
        int i = cursor[0];
        int v = cursor[1];
        while (v != 0)
        {
            if ((key[1] >= 5 && key[1] <= 10 || key[1] == 12) && (node[0] & 2) != 0)
            {
                int p = (key[1] == 7) ? (key[0] - 4) : (key[0] - 8);
                if ((*(unsigned char *)p & 1) == 0)
                {
                    (void)KoreTableSet(table, vmcore, (int)key, (int)nil);
                    if (*(int *)(*(int *)vmcore + 0x3C) == 1)
                        KoreDebugMarkDirty((int)cursor, (int)nil);
                    h[27] -= 5;
                }
            }
            if ((v >= 5 && v <= 10 || v == 12) && (node[0] & 1) != 0)
            {
                int p = (v == 7) ? (i - 4) : (i - 8);
                if ((*(unsigned char *)p & 1) == 0)
                {
                    (void)KoreTableSet(table, vmcore, (int)key, (int)nil);
                    if (*(int *)(*(int *)vmcore + 0x3C) == 1)
                        KoreDebugMarkDirty((int)cursor, (int)nil);
                    h[27] -= 5;
                }
            }
            (void)KoreNextGlobal(table, cursor, vmcore, key);
            i = cursor[0];
            v = cursor[1];
        }
        if (++counter == 3)
        {
            --h[27];
            counter = 0;
        }
        node = (int *)node[2];
        if (node == 0)
        {
            h[11] = 0;
            return 0;
        }
    }
}

// sub_5ED980 (0x5ED980 - 0x5EDAB2) -- KoreReassignAllocHeap: the
// heap-grow stage-3 chain reassign (thiscall + retn 4 on the VM-heap
// sub-object, the vm-core object as the sole stack arg). Walk the
// alloc-node chain starting at the sub-object's +0x88 new-chain head
// (falling back to the old-chain head at *vmcore+0xE0, the same slot the
// +0x04 object reaches); a node is a 12-byte record {+0x00 kind, +0x04
// string id, +0x08 next, +0x0C size} with the 4-byte block header at
// node-4 (the block flag byte just before the record). A node whose header
// bit 0 is set is adopted into the new chain (clear bit 0 of the previous
// new head, new head := node, and every third adoption decrements the
// +0x6C charge by 1 when the +0x70 limit is not -1, panicking through
// KoreHeapPanic when it reaches 0); any other node is unlinked (the new
// head's +0x08 splices past it, or, with an empty new head, the old-chain
// head is updated — or the whole old chain is adopted into +0x88 when the
// node is not the head), released (KoreReleaseAllocNode), and its block is
// dealloc'd through the sub-object's +0x0C heap object (used-bytes counter
// at heap+0x04 -= size + 20, then the heap+0x0C dealloc fn with the
// heap+0x10 context on node-4 / size + 20 / 0), the +0x6C charge being
// decremented by 2 with the same limit / panic guard. On the way out the
// final new head's header bit 0 is cleared, the +0x88 slot is zeroed, and
// the (pre-zero) new-head value is returned. [NOT byte-identical]
// placement-dependent (the relative calls to KoreReleaseAllocNode /
// KoreHeapPanic) and a thiscall + retn 4 hybrid in the original
// (declared object-first here).
static int KoreReassignAllocHeap(int obj, int vmcore)
{
    int *L     = (int *)obj;
    int node   = L[0x88 / 4];
    if (node == 0)
    {
        node = *(int *)(*(int *)(L + 4) + 0xE0);   // the old-chain head
        if (node == 0)
            goto done;
    }
    int counter = 0;
    for (;;)
    {
        int next = *(int *)(node + 8);
        if ((*(int *)(node - 4) & 1) != 0)
        {
            int cur = L[0x88 / 4];
            if (cur != 0 && cur != node)
                *(int *)(cur - 4) &= ~1;
            L[0x88 / 4] = node;
            if (++counter == 3)
            {
                int b = L[0x6C / 4] - 1;
                if (L[0x70 / 4] != -1)
                {
                    if (b <= 0)
                        KoreHeapPanic(obj);
                    L[0x6C / 4] = b;
                }
                counter = 0;
            }
            node = next;
        }
        else
        {
            int cur = L[0x88 / 4];
            if (cur != 0)
            {
                *(int *)(cur + 8) = next;
            }
            else
            {
                int *oldHead = (int *)(*(int *)vmcore + 0xE0);
                if (node == *oldHead)
                    *oldHead = next;
                else
                {
                    L[0x88 / 4] = *oldHead;
                    *(int *)(*oldHead + 8) = next;
                }
            }
            (void)KoreReleaseAllocNode(obj, node, vmcore);
            int freed = node;
            node = (L[0x88 / 4] != 0) ? next : *(int *)(*(int *)vmcore + 0xE0);
            int heap  = L[0x0C / 4];
            int bytes = *(int *)(freed + 0xC) + 20;
            *(int *)(heap + 4) -= bytes;
            ((void (*)(int, int, int, int))*(int *)(heap + 0xC))(
                *(int *)(heap + 0x10), freed - 4, bytes, 0);
            int b = L[0x6C / 4] - 2;
            if (L[0x70 / 4] != -1)
            {
                if (b <= 0)
                    KoreHeapPanic(obj);
                L[0x6C / 4] = b;
            }
        }
        if (node == 0)
            break;
    }
done:
    int result = L[0x88 / 4];
    if (result != 0)
    {
        *(int *)(result - 4) &= ~1;
        L[0x88 / 4] = 0;
    }
    return result;
}

// sub_5D6C10 (0x5D6C10 - 0x5D6DD2) -- KoreRehashAllocNode: the per-bucket
// rehash step that KoreRehashAllocTable (and the VM finaliser) call on a live
// alloc node (thiscall + retn 8 in the original: this = the bucket sub-object
// at table+0xBC, arg 1 = the table wrapper, arg 2 = the bucket cursor). It
// drops the node: decrements the sub-object's +0x04 node count, sizes the
// block as (node+0x00 & 0x3FFFFFFF) + 15, subtracts that from the table's
// +0x04 used-bytes, and calls the table's +0x0C dealloc fn (its +0x10 context
// on node-4 / size / 0), then clears the bucket. When the next bucket is empty
// the unchanged cursor is returned; otherwise it finds the first empty bucket
// at or after cursor + 2 and, walking the bucket index backward from there,
// re-inserts each out-of-order node into its home bucket (B[home] = B[cur],
// B[cur] = 0) and ORs bit 0 of the block header of every shifted node (whose
// key's top bit is clear) so the outer pass re-does it, updating the home /
// accumulator as it goes. Returns the final cursor. [NOT byte-identical] a
// thiscall + retn 8 hybrid in the original (declared object-first here) and it
// calls the table's mutable +0x0C dealloc slot.
static int KoreRehashAllocNode(int obj, int wrapper, int cursor)
{
    int *sub = (int *)obj;                    // the bucket sub-object (thiscall this)
    int T    = *(int *)wrapper;               // the table behind the wrapper
    int *B   = (int *)sub[0];                 // the bucket array
    unsigned int mask = (unsigned int)sub[2];
    --sub[1];                                 // the sub-object's node count
    int node = B[cursor];
    int n0   = *(int *)node;
    int size = (n0 & 0x3FFFFFFF) + 15;
    *(int *)(T + 4) -= size;                  // the table's used-bytes
    ((void (*)(int, int, int, int))*(int *)(T + 0x0C))(*(int *)(T + 0x10), node - 4, size, 0);
    B[cursor] = 0;
    if (B[(cursor + 1) & mask] == 0)
        return cursor;

    // Find the first empty bucket at or after cursor + 2.
    unsigned int firstEmpty = (unsigned int)cursor + 2;
    if (B[mask & firstEmpty] != 0)
    {
        do
        {
            ++firstEmpty;
        } while (B[mask & firstEmpty] != 0);
    }
    unsigned int home = (unsigned int)cursor;
    unsigned int acc  = (unsigned int)cursor;
    if (firstEmpty - 1 <= (unsigned int)cursor)
        return (int)acc;

    unsigned int vC = firstEmpty - 1;         // the outer walk cursor
    do
    {
        unsigned int v13 = vC & mask;         // the current bucket
        int nd = B[v13];
        unsigned int v14 = (unsigned int)(*(int *)(nd + 4)) & mask;
        unsigned int v15 = firstEmpty & mask;
        unsigned char v28 = (firstEmpty >= mask + 1) || (v14 > vC);
        unsigned char v22 = (v28 == 0) && (v14 <= home);
        unsigned char v23 = (v28 != 0) && (v14 <= home) && (v14 > v15);
        int v16 = (v28 != 0) && (v14 >= (unsigned int)cursor) && (home < v15);

        unsigned int nextVC;
        if (v22 != 0 || v23 != 0 || v16 != 0)
        {
            unsigned int v17 = home & mask;
            B[v17] = B[v13];
            B[v13] = 0;
            home = vC;
            if (v17 >= acc)
            {
                if (v13 < acc)
                {
                    int nn = B[v17];
                    if (*(int *)nn >= 0)
                        *(int *)(nn - 4) |= 1;
                }
            }
            else if (v13 >= acc)
            {
                for (unsigned int i = v17 + 1; i < acc; ++i)
                {
                    int nn = B[i];
                    if (nn != 0 && *(int *)nn >= 0)
                        *(int *)(nn - 4) |= 1;
                }
                acc = v17;
            }
            nextVC = firstEmpty - 1;
        }
        else
        {
            nextVC = vC - 1;
        }
        vC = nextVC;
    } while (vC > home);

    return (int)acc;
}

// sub_5D9FC0 (0x5D9FC0 - 0x5DA09C) -- KoreRehashAllocTable: the stage-4
// rehash of the heap sub-object's alloc table (thiscall on the heap
// sub-object). The alloc table sits behind the sub-object's +0x04 wrapper
// pointer (*wrapper = the table; its bucket sub-object at table+0xBC holds the
// bucket array / node count / mask at its +0x00 / +0x04 / +0x08). It walks the
// bucket cursor from the persisted +0x80 (reset to 0 whenever the +0x84
// "table size" stamp differs from mask + 1, i.e. the table just grew) up to
// mask + 1. For each bucket, an empty or negative-key node is skipped; a node
// whose block-header bit 0 is already set, or whose key has bit 0x40000000
// set, is just cleared (bit 0 dropped) and advanced; any other live node is
// rehashed through the per-node helper KoreRehashAllocNode (which returns the
// resumed cursor) and charges the alloc budget (obj+0x6C) 5. Every fourth such
// node additionally charges 1, persists the cursor to +0x80, and -- when the
// +0x70 panic-limit is not -1 -- panics through KoreHeapPanic if the budget is
// non-positive. On completion the final budget and a zeroed cursor are written
// back and the cursor is returned. [NOT byte-identical] a thiscall in the
// original (declared object-first here), placement-dependent (relative calls
// into KoreRehashAllocNode and KoreHeapPanic).
static int KoreRehashAllocTable(int obj)
{
    int *h = (int *)obj;
    int wrapper = h[1];                       // obj + 0x04 (the table wrapper)
    int T       = *(int *)wrapper;            // the table
    int *t      = (int *)T;
    unsigned int mask = (unsigned int)t[0xC4 / 4];
    int *B       = (int *)t[0xBC / 4];
    int bound    = (int)mask + 1;

    if (bound != h[33])                       // obj + 0x84 (the table-size stamp)
    {
        h[33] = bound;
        h[32] = 0;                            // obj + 0x80 (the rehash cursor)
    }
    int cursor  = h[32];
    int budget  = h[27];                      // obj + 0x6C
    int counter = 0;
    while (cursor < bound)
    {
        int node = B[mask & (unsigned int)cursor];
        if (node != 0 && *(int *)node >= 0)
        {
            if ((*(int *)(node - 4) & 1) != 0 || (*(int *)node & 0x40000000) != 0)
            {
                *(int *)(node - 4) &= ~1;     // drop the rehash-pending flag
                ++cursor;
            }
            else
            {
                cursor = KoreRehashAllocNode(T + 0xBC, wrapper, cursor);
                budget -= 5;
            }
            if (++counter == 4)
            {
                --budget;
                h[32] = cursor;               // persist progress
                if (h[28] != -1 && budget <= 0)   // obj + 0x70 (the panic limit)
                    KoreHeapPanic(obj);
                counter = 0;
            }
        }
        else
        {
            ++cursor;
        }
    }
    h[27] = budget;
    h[32] = 0;
    return cursor;
}

// sub_5EDAC0 (0x5EDAC0 - 0x5EDDB7) -- KoreHeapInitGrow: the setjmp/longjmp
// state machine that (re)initialises / grows the VM heap (thiscall on the
// heap+0x2C sub-object, the grow size / vm-core on the stack). It publishes
// a local setjmp buffer in the sub-object's +0x00 slot (KoreHeapPanic and the
// other OOM paths longjmp back into it) and then resumes the six-stage
// machine from the persisted +0x10 state: (0) zero the OOM-handler list and
// register the heap object as an alloc node; (1) re-adopt every alloc node of
// the type tables, the two inline nodes at +0x34 / +0x48, and the eight fixed
// nodes of the API table at +0x1F0 .. +0x228, mark them, and flag the array
// blocks; (2) sweep + rebind the alloc nodes; (3) reassign the alloc chain
// from the old heap; (4) rehash the alloc table and reset the free list;
// (5) drain the free list (panics when it cannot claim a block); (6) compute
// the new grow size (48 * +0x1C + 20 * +0x58 + 2576), warn through the API
// table's +0x2B4 printer when occupancy is over the +0x8C percent threshold,
// store floor(used * +0x5C percent / 100) at +0x74 (the FPU is put in
// round-toward-zero with a 2^32 bias for negative values, only the low dword
// is kept), and set the API table's +0x2B0 flag. On the way out it zeroes the
// +0x00 slot and adds the QPC span to the API table's +0x2A8 / +0x2AC
// 64-bit counter. Returns 1 on completion, 0 when a panic longjmped in (with
// +0x6C restored from +0x70); a call with a live +0x00 slot returns 0 at
// once. [NOT byte-identical] a thiscall + retn 4 hybrid in the original
// (declared object-first here), placement-dependent (relative calls into the
// alloc-node helpers), and refs the "Low memory warning" string, the 100.0 /
// 2^32 doubles, and the API table's mutable slots.
static int KoreHeapInitGrow(int obj, int size)
{
    int *h = (int *)obj;
    if (h[0] != 0)
        return 0;

    // aLowMemoryWarni (0x1AE1454)
    static const char lowMemoryWarning[] =
        "Low memory warning: %d out of %d (%d%%) bytes occupied\n";
    // dbl_1AE36F8 (100.0) / dbl_1BF9398 (2^32)
    static const double koreHundredDouble    = 100.0;
    static const double koreTwoThirtyTwoBias = 4294967296.0;
    // first arg lands in ECX (the original's "this"), the rest on the stack
    typedef void (__thiscall *KoreLowMemoryPrintFn)(int, int, const char *, int, int, int);

    unsigned __int64 start = __rdtsc();
    jmp_buf jmb;
    h[0] = (int)jmb;
    int ret = 0;
    if (setjmp(jmb) != 0)                       // a panic longjmped back in
    {
        h[27] = h[28];                          // restore +0x6C from +0x70
    }
    else
    {
        switch (h[4])
        {
        case 0:
            h[6]  = -1;                         // the type-table node count
            h[15] = h[16] = h[17] = 0;          // the +0x3C OOM-handler list
            h[4]  = 1;
            (void)KoreInitAllocNode8(obj, h[1], 0, 0x40);
            // fall through (the original falls into the case 1 code)
        case 1:
            {
            while (h[6] >= 0)
            {
                int node = h[5] + 24 * h[6];
                switch (*(int *)node)
                {
                case 5:  (void)KoreInitAllocNode5(obj, 0, node, 0x40);  break;
                case 7:  (void)KoreInitAllocNode7(obj, 0, node, 0x40);  break;
                case 8:  (void)KoreInitAllocNode8(obj, 0, node, 0x40);  break;
                case 9:  (void)KoreInitAllocNode9(obj, 0, node, 0x40);  break;
                case 0xA:(void)KoreInitAllocNode10(obj, 0, node, 0x40); break;
                case 0xC:(void)KoreInitAllocNode12(obj, 0, node, 0x40); break;
                default: break;
                }
            }
            (void)KoreInitAllocList(obj, 0x40);
            if (h[14] != 0)
                KoreInitAllocNode(obj, (int)(h + 13), 0x40);
            if (h[19] != 0)
                KoreInitAllocNode(obj, (int)(h + 18), 0x40);
            int table = *(int *)h[1];           // the API table behind the heap
            for (int off = 0x1F0; off < 0x230; off += 8)
                KoreInitAllocNode(obj, table + off, 0x40);
            KoreInitAllocTable(obj, 0x40);
            if (h[20] != 0)
                (void)((KoreForEachAllocFn)KoreForEachAllocNode)(h[20], KoreMarkAllocTree);
            int child = h[21];
            if (child != 0)
            {
                int kid = *(int *)(child + 56);
                if (kid != 0)
                    (void)KoreMarkAllocTree(0, kid);
            }
            *(int *)h[3]           = 1;         // the free-list head tag
            *(int *)(h[5] - 8)    |= 1;         // the type-table block flag
            if (h[8] != 0)
                *(int *)(h[8] - 8) |= 1;        // the second array block flag
            h[4] = 2;
            }
            // fall through
        case 2:
            KoreSweepAllocNodes(obj);
            (void)KoreRebindAllocNodes(obj);
            h[4] = 3;
            // fall through
        case 3:
            (void)KoreReassignAllocHeap(obj, size);
            h[4] = 4;
            // fall through
        case 4:
            (void)KoreRehashAllocTable(obj);
            {
                int *freeList = (int *)h[3];
                freeList[0]  = 0;
                freeList[9]  = freeList[7] ^ ((freeList[7] ^ freeList[9]) & 3);
                freeList[10] = (int)(freeList + 8);
                freeList[7] &= 3;
            }
            h[4] = 5;
            // fall through
        case 5:
            {
                int claim = (h[28] != -1) ? 1 : 0;
                if (KoreDrainFreeList(h[3], h[1], claim, h[27]) == 0)
                {
                    h[27] = 0;
                    if (h[28] != -1)
                        KoreHeapPanic(obj);     // longjmps to the setjmp above
                }
            }
            h[4] = 6;
            // fall through
        case 6:
            {
                int threshold = h[35];
                h[31] = 48 * h[7] + 20 * h[22] + 2576;  // the new grow size
                h[22] = 0;
                int used = *(int *)(h[3] + 4);
                if (threshold != 0)
                {
                    int pct = 100 * used / used;  // 100, exactly as the original div
                    if (pct > threshold)
                    {
                        // The API table lives *behind* the +0x04 word
                        // (original: `**(_DWORD **)(v5 + 4)`), so h[1] must be
                        // dereferenced first -- as case 1 already does.
                        int *table = *(int **)h[1];
                        ((KoreLowMemoryPrintFn)(table + 173))(used, h[1],
                            lowMemoryWarning, used, used, pct);
                    }
                }
                double scale  = (double)h[23] / koreHundredDouble;
                double scaled = (double)used;
                if (used < 0)
                    scaled += koreTwoThirtyTwoBias;
                h[4] = 0;
                unsigned short cw = _controlfp(0, 0);
                _controlfp(_RC_CHOP, _MCW_RC);       // round toward zero
                h[29] = (int)(__int64)(scaled * scale);   // only the low dword kept
                _controlfp(cw, 0xFFFF);
                // Original: `*(_BYTE *)(*(_DWORD *)v16 + 688) = 1;` -- the API
                // table behind h[1], then a *byte* offset of 0x2B0.  Writing
                // `(int *)h[1] + 0x2B0` scaled the offset by 4 (0xAC0) and
                // skipped the indirection, so the flag write landed 2752 bytes
                // past a 0x2B0-offset field and ran off the block
                // (AV c0000005 writing 0x033ffa10, GameThread).
                *(char *)((char *)(*(int *)h[1]) + 0x2B0) = 1;   // the API-table flag
            }
            break;
        default:
            break;
        }
        ret = 1;
    }

    // the QPC span goes onto the API table's 64-bit counter at +0x2A8 / +0x2AC
    unsigned __int64 now   = __rdtsc();
    unsigned __int64 delta = now - start;
    h[0] = 0;
    int *table = *(int **)h[1];      // the API table behind the +0x04 word
    unsigned __int64 sum = (unsigned __int64)(unsigned int)table[170] + (unsigned int)delta;
    table[170] = (int)sum;
    table[171] = (int)((sum >> 32) + (unsigned int)(delta >> 32));
    return ret;
}

// sub_5F6420 (0x5F6420 - 0x5F64A5) -- KoreVmAllocExpand: the last-resort
// expansion for a failed VM-heap allocation (the OOM path). First retries a
// direct alloc through the heap's +0x294 function pointer and returns 1 when
// it satisfies the size; otherwise it records a {heap+0x144, heap+0x148} pair
// at the vm-core's +0x1C entry cursor (advancing it by 8), zeroes the heap's
// +0x78 and +0x64 counters, and either longjmp(-200) back through the
// vm-core's +0x40 saved jmp buffer (when set) or calls the heap's +0x290
// handler and the KorePanicTraceback. [NOT byte-identical] placement-dependent
// (the relative call to KorePanicTraceback) and refs the heap's +0x290 / +0x294
// function slots.
static int KoreVmAllocExpand(int vmcore, int size)
{
    int *heap = (int *)*(int *)vmcore;
    int fn = *(int *)((char *)heap + 0x294);
    int r  = ((int (*)(int, int))fn)(vmcore, size);
    if (r >= size)
        return 1;
    *(int *)((char *)heap + 0x78) = 0;
    int *cur = (int *)(vmcore + 0x1C);
    cur[0]   = *(int *)((char *)heap + 0x144);
    cur[1]   = *(int *)((char *)heap + 0x148);
    *(int *)(vmcore + 0x1C) = (int)(cur + 2);
    *(int *)((char *)heap + 0x64) = 0;
    int jmpbuf = *(int *)(vmcore + 0x40);
    if (jmpbuf != 0)
    {
        *(int *)(vmcore + 0x40) = *(int *)(jmpbuf + 0x40);
        longjmp(*(jmp_buf *)jmpbuf, -200);
    }
    int handler = *(int *)((char *)heap + 0x290);
    if (handler != 0)
        ((void (*)(int))handler)(vmcore);
    (void)KorePanicTraceback(vmcore);
    return 0;
}

// sub_5DA1C0 (0x5DA1C0 - 0x5DA238) -- KoreHeapBlockAlloc: allocate a block of
// the given size from the VM heap's bump region (thiscall + retn 4; the heap
// object in ECX is {+0x00 tag word, +0x04 bump cursor, +0x08 high-water, +0x0C
// alloc-fn ptr, +0x10 alloc-fn context, +0x1C free-list link}). Advance the
// bump cursor by size+8 and call the alloc-fn (context, 0, 0, size+8); on
// success stamp the 8-byte block header {tag | ((size+8)*4 & ~1), free-list
// link = heap+0x1C & ~3} at the block and relink the free-list tag, on failure
// revert the cursor; returns the block at result+8 (the 8-byte header sits
// just before it). [NOT byte-identical] a thiscall + retn 4 hybrid in the
// original (declared object-first here).
static int KoreHeapBlockAlloc(int obj, int size)
{
    int *h    = (int *)obj;
    int bump  = h[1];
    int bytes = size + 8;
    h[1] = bump + bytes;
    int r = ((int (*)(int, int, int, int))h[3])(h[4], 0, 0, bytes);
    if (r == 0)
    {
        h[1] = bump;
        return 0;
    }
    *(int *)r       = ((bytes * 4) & ~1) | h[0];
    *(int *)(r + 4) = h[7] & ~3;
    h[7] = (h[7] & 3) | r;
    h[2] = (h[2] > h[1]) ? h[2] : h[1];
    return r + 8;
}

// sub_5EE150 (0x5EE150 - 0x5EE196) -- KoreGrowRegistry: the VM-heap grow
// wrapper (thiscall + retn 8; the heap+0x2C sub-object in ECX, the grow size in
// the first stack arg, the vm-core in the second). When the sub-object's +0x68
// notify slot is set and fires (called with the sub-object's +0x04 arg) it
// aborts (returns 0); otherwise it temporarily sets the sub-object's +0x70 slot
// to the vm-core (when non-zero), mirrors it to +0x6C, drives the heap grow
// through KoreHeapInitGrow, and restores +0x70. [NOT byte-identical] a thiscall
// + retn 8 hybrid in the original (declared object-first here).
static int KoreGrowRegistry(int obj, int size, int vmcore)
{
    int *b      = (int *)obj;
    int handler = b[0x68 / 4];
    if (handler != 0)
    {
        int r = ((int (*)(int))handler)(b[1]);
        if (r != 0)
            return 0;
    }
    int saved = b[0x70 / 4];
    if (vmcore != 0)
        b[0x70 / 4] = vmcore;
    b[0x6C / 4] = b[0x70 / 4];
    int r = KoreHeapInitGrow(obj, size);
    b[0x70 / 4] = saved;
    return r;
}

// sub_5DA4F0 (0x5DA4F0 - 0x5DA5B5) -- KoreVmAlloc: the VM-heap bump allocator
// (the primary size-class allocator; the vm-core object is the first arg, the
// size the second; returns the allocated block or 0). A zero size returns 0;
// otherwise it decrements the heap's free-block counter (+0xA4) and, when the
// pending-alloc high-water (+0x38) has overrun the +0xA0 bound with the counter
// drained and the +0x90 flag clear, re-seeds the counter to 317 and grows the
// registry (KoreGrowRegistry over heap+0x2C). It then bump-allocates (advance
// heap+0x04 by the size and call the heap's +0x0C alloc-fn with the +0x10
// context) up to three times, growing the registry after each miss and, on the
// third miss, driving the last-resort expand (KoreVmAllocExpand); a hit updates
// the +0x08 high-water and returns the block. [NOT byte-identical]
// placement-dependent (relative calls to the grow / expand helpers) and refs the
// heap's +0x0C alloc-fn slot.
static int KoreVmAlloc(int vmcore, int size)
{
    int *heap = (int *)*(int *)vmcore;
    if (size == 0)
        return 0;
    --heap[0xA4 / 4];
    if (*(int *)(heap[0x38 / 4] + 4) > heap[0xA0 / 4]
        && heap[0xA4 / 4] <= 0
        && heap[0x90 / 4] == 0)
    {
        int count   = heap[0x8C / 4];
        heap[0xA4 / 4] = 317;
        int newsize = (count == -1) ? 0 : 317 * count;
        (void)KoreGrowRegistry((int)((char *)heap + 0x2C), newsize, vmcore);
    }
    int retry = 3;
    for (;;)
    {
        int bump = heap[1];
        heap[1] = bump + size;
        --retry;
        int result = ((int (*)(int, int, int, int))heap[3])(heap[4], 0, 0, size);
        if (result != 0)
        {
            heap[2] = (heap[2] > heap[1]) ? heap[2] : heap[1];
            return result;
        }
        heap[1] = bump;
        if (retry == 0 && KoreVmAllocExpand(vmcore, size) != 0)
            retry = 3;
        (void)KoreGrowRegistry((int)((char *)heap + 0x2C), -1, vmcore);
        if (retry == 0)
            return 0;
    }
}

// sub_5EEAE0 (0x5EEAE0 - 0x5EEBA3) -- KoreVmHeapAlloc: allocate a block from
// the VM heap for a record-table build (the vm-core object is the first arg,
// the size the second; returns the allocated block or 0). It mirrors the
// growth re-seed of KoreVmAlloc (decrement the free-block counter +0xA4,
// re-seed it to 317 and grow the registry over heap+0x2C when the pending
// high-water overruns +0xA0 with the counter drained and +0x90 clear), then
// block-allocates (KoreHeapBlockAlloc) in a bounded retry: after each miss it
// fires the heap's +0x94 error handler (with the +0x30 arg; a non-zero result
// aborts), sets the heap+0x2C sub-object's +0x9C / +0x98 slots to -1 and drives
// the heap grow through KoreHeapInitGrow, restoring +0x9C; on the third miss it
// first drives the last-resort expand (KoreVmAllocExpand) before the grow, and
// only gives up (returns 0) once the expand has not reset the retry count.
// [NOT byte-identical] placement-dependent (relative calls to the block / grow /
// expand helpers) and refs the heap's +0x94 handler slot.
static int KoreVmHeapAlloc(int vmcore, int size)
{
    int *heap = (int *)*(int *)vmcore;
    --heap[0xA4 / 4];
    if (*(int *)(heap[0x38 / 4] + 4) > heap[0xA0 / 4]
        && heap[0xA4 / 4] <= 0
        && heap[0x90 / 4] == 0)
    {
        int count   = heap[0x8C / 4];
        heap[0xA4 / 4] = 317;
        int newsize = (count == -1) ? 0 : 317 * count;
        (void)KoreGrowRegistry((int)((char *)heap + 0x2C), newsize, vmcore);
    }
    int retry = 3;
    for (;;)
    {
        --retry;
        int result = KoreHeapBlockAlloc((int)heap, size);
        if (result != 0)
            return result;
        if (retry == 0 && KoreVmAllocExpand(vmcore, size) != 0)
            retry = 3;
        int handler = heap[0x94 / 4];
        int hr = 0;
        if (handler != 0)
        {
            hr = ((int (*)(int))handler)(heap[0x30 / 4]);
            if (hr != 0)
                return hr;
        }
        int saved = heap[0x9C / 4];
        heap[0x9C / 4] = -1;
        heap[0x98 / 4] = -1;
        (void)KoreHeapInitGrow((int)((char *)heap + 0x2C), vmcore);
        heap[0x9C / 4] = saved;
        if (retry == 0)
            return 0;
    }
}

// sub_5DEA70 (0x5DEA70 - 0x5DEAC6) -- KoreSetupRecordTableBuffers: set up the
// two backing buffers of a freshly allocated 112-byte record-table object (a
// usercall passing the block in ESI). Allocate a 440-byte buffer (zeroed) and
// publish it at the block's +0x1C / +0x20 / +0x28 words (all the buffer) and
// +0x24 (the buffer's +400 tail); then a 128-byte buffer published at the
// block's +0x04 (head), +0x08 (head+128) and +0x0C (head-16) words; and mark
// the block's +0x18 word -2. Returns the -16 base of the 128-byte buffer.
// [NOT byte-identical] a usercall in the original (declared object-first here)
// and placement-dependent (relative calls to KoreVmAlloc).
static int KoreSetupRecordTableBuffers(int obj)
{
    int *b    = (int *)obj;
    int buf1  = KoreVmAlloc(obj, 440);
    memset((void *)buf1, 0, 440);
    b[9]  = buf1 + 400;
    b[8]  = buf1;
    b[7]  = buf1;
    b[10] = buf1;
    int buf2 = KoreVmAlloc(obj, 128);
    b[1]  = buf2;
    b[2]  = buf2 + 128;
    b[3]  = buf2 - 16;
    b[6]  = -2;
    return buf2 - 16;
}

// sub_5DEAD0 (0x5DEAD0 - 0x5DEB6D) -- KoreBuildRecordTable: build a fresh
// 112-byte record-table object from the vm-core (the vm-core is the sole arg;
// returns the new block). Allocate 112 bytes (KoreVmHeapAlloc), zero them, clear
// bit 0 and set bit 1 of the 4-byte header word just before the block, then
// clone the table-context fields from the vm-core: the +0x00 head, the +0x30 /
// +0x34 words, the +0x48 word (from *vmcore+0x1B4, later corrected by the
// caller), the +0x58..+0x6C run, and the +0x4C chain pointer (linked into the
// *vmcore+0xE4 chain); record the {block, 8} entry at the vm-core's +0x1C entry
// cursor (advancing it by 8); and set up the two backing buffers
// (KoreSetupRecordTableBuffers). [NOT byte-identical] placement-dependent
// (relative calls to KoreVmHeapAlloc / KoreSetupRecordTableBuffers).
static int KoreBuildRecordTable(int vmcore)
{
    int *block = (int *)KoreVmHeapAlloc(vmcore, 112);
    memset(block, 0, 112);
    *(int *)((char *)block - 4) =
        (*(int *)((char *)block - 4) & 0xFFFFFFFE) | 2;
    block[18] = *(int *)(*(int *)vmcore + 0x1B4);
    block[12] = *(int *)(vmcore + 0x30);
    block[13] = *(int *)(vmcore + 0x34);
    block[0]  = *(int *)vmcore;
    block[22] = *(int *)(vmcore + 0x58);
    block[23] = *(int *)(vmcore + 0x5C);
    block[24] = *(int *)(vmcore + 0x60);
    block[25] = *(int *)(vmcore + 0x64);
    block[26] = *(int *)(vmcore + 0x68);
    block[27] = *(int *)(vmcore + 0x6C);
    int chainHead = *(int *)(*(int *)vmcore + 0xE4);
    block[19]  = *(int *)(chainHead + 0x4C);
    *(int *)(chainHead + 0x4C) = (int)block;
    int *cursor = (int *)*(int *)(vmcore + 0x1C);
    cursor[0]   = (int)block;
    cursor[1]   = 8;
    *(int *)(vmcore + 0x1C) = (int)(cursor + 2);
    (void)KoreSetupRecordTableBuffers((int)block);
    return (int)block;
}

// sub_5DFE90 (0x5DFE90 - 0x5DFEB9) -- KoreAllocRecordTable: lazily create the
// allocation list's +0x08 record-table object (thiscall on the list object,
// whose +0x04 word is the vm-core). Build the 112-byte record table from the
// vm-core (KoreBuildRecordTable), publish it at the list's +0x08, set the
// table's +0x48 word to *vmcore+0x14C, and rewind the vm-core's +0x1C entry
// cursor by 8 (KoreBuildRecordTable advanced it by 8); returns the new table.
// [NOT byte-identical] placement-dependent (the relative call to
// KoreBuildRecordTable).
static int KoreAllocRecordTable(int obj)
{
    int vmcore = *(int *)(obj + 4);
    int table  = KoreBuildRecordTable(vmcore);
    *(int *)(obj + 8) = table;
    *(int *)(table + 0x48) = *(int *)(*(int *)vmcore + 0x14C);
    *(int *)(vmcore + 0x1C) -= 8;
    return table;
}




// =====================================================================
// The setjmp/longjmp-guarded "call a value" handler cluster (sub_5EC960 and
// its callees).  The VM installs a jmp buffer at table+0x40 (a 68-byte stack
// region: a 44-byte setjmp context plus a next-in-chain pointer at +0x40); a
// panic (KoreRaisePanic) pops the chain (table+0x40 <- jmpbuf+0x40) and
// longjmps back here.  A value-stack entry is an 8-byte {low, high} pair where
// "high" (the +4 word) is the value's type/size tag.  table fields: +0x1C top,
// +0x20 base, +0x24 end (usable limit), +0x28 start (raw buffer), +0x0C array
// end, +0x04 array base, +0x44 C-call depth, +0x40 jmp buffer.
// =====================================================================

// ---- sub_407540: rotate the value-stack window up by one pair.  n is the
// window length in pairs (negative n = -n pairs, positive n = the distance from
// the base in pairs).  The top pair is saved, the n-1 pairs below it are shifted
// up by one (toward the end), and the saved pair is written at the bottom of
// the window; the top pointer is left untouched.
static void KoreRotateValueStackTop(int table, int n)
{
    int *v = (int *)table;
    int k;
    if (n > 0)
        k = ((v[0x1C / 4] - v[0x20 / 4]) >> 3) - n + 1;
    else
        k = -n;
    if (k <= 1)
        return;
    int *top = (int *)v[0x1C / 4];
    int *a = top - 8 * (k - 1);
    int saveLo = top[0];
    int saveHi = top[1];
    while (a < top)
    {
        a[2] = a[0];
        a[3] = a[1];
        a += 2;
    }
    top[-2 * k] = saveLo;
    top[-2 * k + 1] = saveHi;
}

// ---- sub_5DD8C0: grow the continuation stack (a 16-byte-slot vector at
// +0x00 start / +0x04 end / +0x08 top).  Doubles the slot count, copies the
// used slots into a fresh VM block, advances the top, and frees the old block.
// Returns the VM free's result (callers ignore it).
static int KoreGrowContinuationStack(int obj, int vmcore)
{
    int *t = (int *)obj;
    int oldStart = t[0];
    int oldEnd = t[1];
    int oldTop = t[2];
    int oldSlots = (oldEnd - oldStart) >> 4;
    int newSlots = oldSlots * 2;
    int newStart = KoreVmAlloc(vmcore, newSlots * 16);
    memcpy((void *)newStart, (void *)oldStart, oldTop + 16 - oldStart);
    t[0] = newStart;
    t[2] = newStart + newSlots * 16 - 16;
    int copySize = oldStart != 0 ? 16 * (oldEnd - oldStart) / 16 : 0;
    int *global = (int *)(*(int *)vmcore);
    global[1] -= copySize;
    return ((int (*)(int, int, int, int))global[3])(global[4], oldStart, copySize, 0);
}

// ---- sub_60F9C0: in-place reversal of `count` 8-byte value pairs (swap i with
// count-1-i).  count <= 0 is a no-op.
static void KoreReverseValuePairs(int p, int count)
{
    int n = (count - (int)((unsigned)count >> 31)) >> 1;
    int *a = (int *)p;
    int *b = (int *)(p + 8 * (count - 1));
    while (n > 0)
    {
        int t0 = a[0], t1 = a[1];
        a[0] = b[0]; a[1] = b[1];
        b[0] = t0;   b[1] = t1;
        a += 2;
        b -= 2;
        --n;
    }
}

// ---- sub_5DDC20: grow the hash table's row array (8-byte {key, type} entries)
// to newCount, copying the old rows and freeing the old array.  Returns the new
// array pointer.
static int KoreGrowHashTableRows(int obj, int vmcore, int newCount)
{
    int *t = (int *)obj;
    int oldArray = t[3];
    int oldCount = t[4];
    int newArray = KoreVmAlloc(vmcore, newCount * 8);
    memset((void *)newArray, 0, newCount * 8);
    memcpy((void *)newArray, (void *)oldArray, oldCount * 8);
    t[3] = newArray;
    t[4] = newCount;
    if (oldCount != 0)
    {
        int *global = (int *)(*(int *)vmcore);
        global[1] -= oldCount * 8;
        ((void (*)(int, int, int, int))global[3])(global[4], oldArray, oldCount * 8, 0);
    }
    return newArray;
}

// ---- sub_5E2BD0: resize a hash table to a new hash size and (optionally) row
// count.  Recomputes the power-of-two hashsize from the requested bit length,
// allocates the new hash block, re-inserts every live row, and frees the old
// block.  Panics if the hash part would exceed 2^24 slots.
static int KoreResizeHashTable(int obj, int vmcore, int newRows, int hashBits)
{
    int *t = (int *)obj;
    int oldRowCount = t[4];
    int oldMask = t[1];
    int oldHashSize = oldMask + 1;
    int oldHashBlock = t[2];
    int *global = (int *)(*(int *)vmcore);

    if (newRows > oldRowCount)
    {
        int oldArray = t[3];
        int newArray = KoreVmAlloc(vmcore, newRows * 8);
        t[3] = newArray;
        t[4] = newRows;
        memset((void *)newArray, 0, newRows * 8);
        memcpy((void *)newArray, (void *)oldArray, newRows * 8);
    }

    if (hashBits == 0)
    {
        t[2] = 0;
        t[1] = -1;
        t[5] = 0;
        return 0;
    }

    int norm = hashBits - 1;
    int shift = 0;
    while (norm >= 0x100)
    {
        norm >>= 8;
        shift += 8;
    }
    int bitLen = (int)KoreLog2Byte[norm] + shift + 1;
    int hashsize = 1 << bitLen;
    if (bitLen > 0x18)
        KoreTablePanic(vmcore, "Table overflow (hash part too big)");
    int newHashBlock = KoreVmAlloc(vmcore, hashsize * 20);
    memset((void *)newHashBlock, 0, hashsize * 20);
    t[1] = hashsize - 1;
    t[2] = newHashBlock;
    t[5] = hashsize;

    if (hashsize > 0)
    {
        for (int i = oldHashSize - 1; i >= 0; --i)
        {
            int *slot = (int *)(oldHashBlock + i * 20);
            int key = slot[0];
            int type = slot[1];
            int rowKey = slot[2];
            int rowType = slot[3];
            if (rowType == 0)
                continue;
            if (type == 3)
            {
                double d = *(double *)&key;
                long l = (long)d;
                if ((double)l == d && l > 0 && (unsigned)(l - 1) < (unsigned)newRows)
                {
                    int *rowArray = (int *)t[3];
                    rowArray[(l - 1) * 2] = rowKey;
                    rowArray[(l - 1) * 2 + 1] = rowType;
                    continue;
                }
            }
            int pair[2] = { key, type };
            int index = KoreTableEnsureRow(obj, vmcore, (int)pair, 0);
            int *block = (int *)t[2];
            block[index * 5 + 2] = rowKey;
            block[index * 5 + 3] = rowType;
        }
    }

    if (oldHashSize > 0)
    {
        global[1] -= oldHashSize * 20;
        ((void (*)(int, int, int, int))global[3])(global[4], oldHashBlock, oldHashSize * 20, 0);
    }
    return 0;
}

// ---- sub_5E4FC0: copy `count` 8-byte value pairs from src into the row array
// starting at slot `start - 1`, growing the row array (and hash) to fit if
// needed.
static int KoreCopyTableRows(int obj, int vmcore, int start, int count, int src)
{
    int *t = (int *)obj;
    if (count > t[4] && count + 1 > t[4])
        KoreResizeHashTable(obj, vmcore, count + 1, t[1] + 1);
    int *rowArray = (int *)t[3];
    int *s = (int *)src;
    int *d = (int *)(rowArray + 8 * (start - 1));
    for (int i = 0; i < count; ++i)
    {
        d[0] = s[0];
        d[1] = s[1];
        d += 2;
        s += 2;
    }
    return 0;
}

// ---- sub_5E7EF0: capture `upcount` upvalue pairs from src into a fresh hash
// table, store {table, 5} at dst, set the table's "upvalue count" field, and
// mark it dirty.
static int KoreCreateUpvalueTable(int obj, int vmcore, int closure, int dst, int src)
{
    int *t = (int *)obj;
    int *g = (int *)(*(int *)vmcore);
    int upcount = *(int *)(closure + 0xB);
    int table = KoreAllocHashTable(vmcore, upcount, 1);
    *(int *)(dst) = table;
    *(int *)(dst + 4) = 5;
    double d = (double)upcount;
    int valpair[2];
    *(double *)&valpair[0] = d;
    valpair[1] = 3;
    KoreTableSet(table, vmcore, g[0x13C / 4], (int)valpair);
    KoreCopyTableRows(table, vmcore, 1, upcount, src);
    if (g[0x2C / 4 + 4] == 1)
        KoreDebugMarkDirty((int)((char *)obj - 8), src);
    return table;
}

// ---- sub_5DDED0: make the value at v resolvable as a callable.  Inserts an
// 8-byte gap before v (shifting [v, top) up), then, for the non-special value
// types, looks up the metatable entry and re-interns the resolved value in
// place.  Returns the new top (v + 8).
static int KoreNormalizeValue(int table, int v, int top)
{
    int *tv = (int *)table;
    if (top + 8 > tv[0x24 / 4])
    {
        int start = tv[0x28 / 4];
        int *v2 = (int *)(start + 8 * ((v - start) / 8));
        int top2 = start + 8 * ((top - start) / 8);
        KoreReallocValueStack(table + 4, table, 1);
        v = (int)v2;
        top = top2;
    }
    int *vp = (int *)v;
    int *tp = (int *)top;
    int *p = tp - 2;
    while (p >= vp)
    {
        p[2] = p[0];
        p[3] = p[1];
        p -= 2;
    }
    int type = *(int *)(v + 4);
    int val;
    switch (type)
    {
    case 5:
        val = *(int *)(vp[0]);
        break;
    case 7:
        val = *(int *)(vp[0] + 4);
        break;
    case 0xC:
        val = *(int *)(vp[0] + 8);
        break;
    default:
    {
        int *g = (int *)(*(int *)table);
        int key = g[type * 2 + 0x174 / 4];
        int out[2] = { 0, 0 };
        if (KoreLookupStringTable(g[0x1CC / 4], (int)out, key, 4) == 0)
            return top;
        val = out[0];
        if (out[1] == 0)
            return top;
        if (out[1] != 5)
            val |= 1;
        break;
    }
    }
    if (val != 0)
    {
        int *g = (int *)(*(int *)table);
        int hash = g[0x128 / 4];
        int out2[2] = { 0, 0 };
        if (val & 1)
            KoreLookupStringRegistry(val & ~1, (int)out2, table, hash, 4);
        else
            KoreLookupStringTable(val, (int)out2, hash, 4);
        if (out2[1] != 0)
        {
            vp[0] = out2[0];
            vp[1] = out2[1];
        }
    }
    return v + 8;
}

// ---- sub_612D50: push a C-function call frame onto the continuation stack and
// set the value-stack base/top for the C call.  Returns the new base (v + 8).
static int KorePushCFrame(int obj, int vmcore, int retPos, int v, int newTop, int valIdx)
{
    int *t = (int *)obj;
    int *tv = (int *)vmcore;
    if (t[2] + 16 == t[1])
        KoreGrowContinuationStack(obj, vmcore);
    int *frame = (int *)t[2];
    t[2] += 16;
    frame[0] = tv[0x20 / 4];
    frame[1] = valIdx;
    frame[2] = 0;
    frame[3] = retPos;
    tv[0x20 / 4] = v + 8;
    tv[0x1C / 4] = newTop;
    if (((tv[0x24 / 4] - newTop) & ~7) < 0xA0)
        KoreReallocValueStack(obj, vmcore, 0x14);
    return tv[0x20 / 4];
}

// ---- sub_612BB0: push a closure call frame.  Relocates upvalues into place,
// materializes them into a hash table when requested, and sets the base/top.
// Returns the new base (p).
static int KorePushClosureFrame(int obj, int vmcore, int retPos, int v, int top, int valIdx)
{
    int *tv = (int *)vmcore;
    int *closure = (int *)(*(int *)v);
    int upcount = *(unsigned char *)((char *)(closure) + 0xB);
    int argcount = *(unsigned char *)(closure + 9);
    int newEnd = top + 8 * argcount + 8;
    int nslots = (top - v) >> 3;
    if (newEnd > tv[0x24 / 4])
    {
        int extra = (newEnd - top) >> 3;
        int start = tv[0x28 / 4];
        int *v2 = (int *)(start + 8 * ((v - start) / 8));
        int top2 = start + 8 * ((top - start) / 8);
        KoreReallocValueStack(obj, vmcore, extra);
        v = (int)v2;
        top = top2;
    }
    int p = v + 8;
    int *t = (int *)obj;
    if (t[2] + 16 == t[1])
        KoreGrowContinuationStack(obj, vmcore);
    int *frame = (int *)t[2];
    t[2] += 16;
    frame[0] = newEnd;
    frame[1] = valIdx;
    frame[2] = 0;
    frame[3] = retPos;

    if (*(int *)(closure + 0xA) & 2)
    {
        int m = (top - 8 * upcount - p) >> 3;
        if (m < 0)
            m = 0;
        if (m != 0)
        {
            frame[2] = m;
            int *vp = (int *)v;
            KoreReverseValuePairs(v, nslots - m);
            KoreReverseValuePairs(v + 8 * (nslots - m), m);
            KoreReverseValuePairs(v, nslots);
            p = top + 8 * m;
            (void)vp;
        }
    }
    if (*(int *)(closure + 0xA) & 4)
        KoreCreateUpvalueTable(obj, vmcore, (int)closure, p + 8 * upcount, v);
    else
        *(int *)(p + 8 * upcount + 4) = 0;
    tv[0x20 / 4] = p;
    if (newEnd < p + 8 * upcount)
    {
        int *z = (int *)newEnd + 1;
        int *ze = (int *)(p + 8 * upcount) + 1;
        while (z < ze)
        {
            *z = 0;
            z += 2;
        }
    }
    tv[0x1C / 4] = v + 8 * argcount;
    return p;
}

// ---- sub_60BBD0: pop a C-function call frame, compacting the value stack to
// hold the `rv` returned pairs and restoring the pre-call base.  Returns the
// saved base (frame[0]).
static int KorePopCFrame(int obj, int table, int rv)
{
    int *t = (int *)obj;
    int *tv = (int *)table;
    int *frame = (int *)t[2];
    t[2] -= 16;
    int retPos = frame[3];
    int base = tv[0x20 / 4];
    int top = tv[0x1C / 4];
    int minv;
    if ((unsigned)rv < (unsigned)retPos)
        minv = rv;
    else
        minv = retPos;
    int *src = (int *)(top - rv * 8);
    int *dst = (int *)(base - 8);
    for (int i = 0; i < minv; ++i)
    {
        dst[0] = src[0];
        dst[1] = src[1];
        dst += 2;
        src += 2;
    }
    if (retPos != -1 && minv < retPos)
    {
        int *z = (int *)(base - 8 + minv * 8) + 1;
        int *ze = (int *)(base - 8 + retPos * 8) + 1;
        while (z < ze)
        {
            *z = 0;
            z += 2;
        }
    }
    if (retPos == -1)
        tv[0x1C / 4] = base - 8 + minv * 8;
    else
        tv[0x1C / 4] = base - 8 + retPos * 8;
    tv[0x20 / 4] = frame[0];
    return frame[0];
}


// The interpreter op-primitives (KoreRunCode callees) and the interpreter itself.


// ---------------------------------------------------------------------------
// Kore bytecode op-primitives: the functions KoreRunCode (sub_5E9AA0) calls out
// to for individual opcode semantics.  Faithful reimplementation of the
// sub_XXXXXX callees (all take/return int addresses, matching the project
// convention for the VM helpers).
// ---------------------------------------------------------------------------


// ============================================================================
//  The Kore bytecode interpreter (sub_5E9AA0) and its op-primitive helpers.
//  The VM stores every value as an 8-byte pair { value (dword), type (dword) }.
//  A "slot" is such a pair; value registers are addressed as base + 8*index.
//  Types: 0=nil, 4=string, 5=closure, 6=bool(true), 7=table, 12=struct.
//  Instruction word: bits 25-31 = opcode, bits 0-7 = destination register,
//  bits 8-16 = operand A (9-bit), bits 17-25 = operand B (9-bit).
//  A 9-bit operand < 0x100 selects a local register (base + 8*op); otherwise
//  it selects a global (globals + 8*(op & 0xFF)).  [NOT byte-identical]
// ============================================================================

// ---- VM data globals (high-VA image globals, declared static per project).
static int        g_qword_1DBCFD8[2]  = { 0, 0 };                        // 0x1DBCFD8 nil pair
static int        g_qword_1DBD110[2]  = { -1, -1 };                      // 0x1DBD110
static int        g_qword_1DBCF1C[2]  = { 0x7475706E, 0x00004040 };      // 0x1DBCF1C
static int        g_qword_1DBCF64[2]  = { 0x7475706E, 0x00004040 };      // 0x1DBCF64
static int        g_qword_1DBD270[2]  = { -1, -1 };                      // 0x1DBD270
static int        g_word_1DBD02A      = 0xFFFF;                          // 0x1DBD02A
static int        g_word_1DBD02C      = 0xFFFF;                          // 0x1DBD02C
static int        g_proto_1DBD890[4]  = { -1, -1, -1, -1 };              // 0x1DBD890
static int        g_proto_1DBD8A0[4]  = { -1, -1, -1, -1 };              // 0x1DBD8A0
// off_1C830B8: type-name table (index = type tag): 0 nil, 1 boolean,
// 2 userdata, 3 number, 4 string, 5 table, 6 function, 7 userdata,
// 8 thread, 9/10 function (closure kinds), 11 ui64, 12 struct, 13 (null),
// 14 "no value", 15 nil.
static const char *g_KoreTypeNames[16] = {
    "nil", "boolean", "userdata", "number", "string", "table",
    "function", "userdata", "thread", "function", "function",
    "ui64", "struct", 0, "no value", "nil"
};
// off_1C83014: metamethod / operator-name table (index = op id).
static const char *g_KoreOpNames[16] = {
    "index", "newindex", "mode", "eq", "lt", "le", "concat",
    "add", "sub", "mul", "div", "mod", "pow", "unm", "len", "call"
};

// ---- sub_5D97E0: set the table's array-part length field.
static int KoreSetArrayEnd(int vmcore, int count)
{
    *(int *)(vmcore + 40) = count;
    return count;
}

// ---- structural value equality (top of the value stack).  NOTE: the
// `sub_407440` label this used to carry is stale -- IDA's 0x407440 is the
// 2-arg KoreValueStackSetDepth defined further down this file (it is named
// KoreValueStackSetDepth in IDA too); this helper's own address is unlabelled.
static int KoreValueEq(int type, int a, int b)
{
    if (type == 4) {
        int pa = *(int *)a, pb = *(int *)b;
        if (pa != pb)
            return 0;
        if ((pa & 0x80000000) == 0) {
            int la = *(int *)(pa + 8), lb = *(int *)(pb + 8);
            if (la != lb)
                return 0;
            return memcmp((char *)pa + 12, (char *)pb + 12, la) == 0;
        }
        return 1;
    }
    return a == b;
}

// ---- sub_5D3280: table get by numeric key. (0x5D3280 - 0x5D336E)
// The original is a thiscall + retn 8 hybrid (the table in ECX, the out
// slot and the float key on the stack). An integer-valued key (the
// __ftol2_sse truncation round-trips exactly) reads dense row n - 1 of the
// 8-byte row array ({value, type}) at the table's +0x0C (the row count is
// at +0x10); the dense array pointer being 0 skips straight to the 20-byte
// hash rows at +0x08: the bucket is (the key rounded toward +infinity by
// the FPU, saturating to INT_MIN / INT_MAX) & the +0x04 mask, and the row
// chain ({key, key type, value, type, next absolute row pointer}) is walked
// until a type-3 row whose key equals the key, returning that row's
// {value, type} pair; on exhaustion (or no bucket array) the
// zero-initialized nil pair globals are written. [NOT byte-identical]
// placement-dependent (the relative call to __ftol2_sse); the original's
// x87 flag tests read the ambient FPU status word and its row-key
// comparison duplicates the key instead of the row key, so this implements
// the intended semantics (round-trip / key equality, NaN never hits).
static int KoreGlobalGetByFloat(int table, int out, int index)
{
    float f = *(float *)&index;
    int *t = (int *)table;
    // __ftol2_sse: truncate toward zero, saturating NaN / out-of-range to INT_MIN.
    int n;
    if (f != f || f >= 2147483648.0f || f < -2147483648.0f)
        n = 0x80000000;
    else
        n = (int)f;
    int rows = t[3];
    if (rows != 0 && (float)n == f && (unsigned)(n - 1) < (unsigned)t[4])
    {
        int *r = (int *)(rows + 8 * n - 8);
        *(int *)out = r[0];
        *(int *)(out + 4) = r[1];
        return out;
    }
    int buckets = t[2];
    if (buckets != 0)
    {
        int idx;                          // fistp, RC = +infinity (saturating)
        if (f != f)
            idx = 0x80000000;
        else if (f >= 2147483648.0f)
            idx = 0x7FFFFFFF;
        else if (f <= -2147483648.0f)
            idx = 0x80000000;
        else
        {
            idx = (int)f;                 // truncate toward zero
            if ((float)idx < f)
                idx++;                    // round toward +infinity
        }
        int *r = (int *)(buckets + 20 * ((unsigned)idx & (unsigned)t[1]));
        for (;;)
        {
            if (r[1] == 3 && *(float *)r == f)
            {
                *(int *)out = r[2];
                *(int *)(out + 4) = r[3];
                return out;
            }
            int next = r[4];
            if (next == 0)
                break;
            r = (int *)next;
        }
    }
    *(int *)out = g_dword_1DBCFE0;
    *(int *)(out + 4) = g_dword_1DBCFE4;
    return out;
}

// ---- sub_5D6EB0: string compare (strcmp of the payload bytes).
static int KoreStringCompare(int a, int b)
{
    int pa = *(int *)a, pb = *(int *)b;
    if (pa == pb) return 0;
    if ((pa & 0x80000000) == 0 && (pb & 0x80000000) == 0)
        return strcmp((const char *)pa + 12, (const char *)pb + 12);
    return pa - pb;
}

// ---- sub_5D6DE0 (0x5D6DE0 - 0x5D6E7B): string-to-float conversion (the VM's
// strtod).  s is a string value cell (the interned record in the cell's value
// word; payload bytes at record + 8, len the payload length); out receives
// the float.  strtod first; when it stops at 'x' / 'X' the whole payload is
// re-parsed as a base-16 integer (strtoul radix 16, +2^32 added back over the
// top bit) so hex literals parse.  Trailing whitespace is skipped; returns 1
// only when the whole payload is consumed, 0 otherwise (the failure the
// number-arg checkers branch on).  [NOT byte-identical] reimplemented with
// the CRT strtod / strtoul / isspace.
static int KoreFloatFromString(int cell, int len, int out)
{
    const char *p = (const char *)*(int *)cell + 8;
    char *end = 0;
    *(float *)out = (float)strtod(p, &end);
    if (end == p)
        return 0;
    if (*end == 'x' || *end == 'X')
    {
        unsigned int v = strtoul(p, &end, 16);
        double d = (double)v;
        if ((int)v < 0)
            d += 4294967296.0;
        *(float *)out = (float)d;
    }
    while (*end != 0 && isspace((unsigned char)*end))
        ++end;
    return end == p + len;
}

// ---- sub_610BA0: struct field get by {value, type} key. (0x610BA0 - 0x610C56)
// The type-12 (struct) arm of the VM's gettable-by-value-key opcode (0x0C),
// the direct getter counterpart of KoreStructSetField (0x612630). The
// original is a thiscall + retn 0x0C hybrid (the instance in ECX, the out
// slot, the vm-core and the key slot on the stack). A string key (type 4)
// linearly scans the instance's prototype / descriptor table (the +0x04
// pointer): the +0x00 field count and the 16-byte rows from +0x18, each
// keyed by its +0x00 interned id; on a match the row's +13 descriptor byte
// is the field slot -- the value is the instance's +4 * slot word and the
// type the packed byte at +4 * (slot & 0xFC) + (slot & 3) (the same layout
// KoreStructSetField writes). A non-string key or a scan miss falls back to
// the instance's +0x0C backing hash table via KoreGlobalGetValue; a null
// backing table yields the zero-initialized nil pair globals.
// [NOT byte-identical] placement-dependent (the relative call to
// KoreGlobalGetValue) and refs the two high-VA nil pair globals.
static int KoreStructFieldGet(int obj, int out, int vmcore, int key)
{
    int *inst = (int *)obj;
    if (*(int *)(key + 4) == 4)
    {
        int *reg = (int *)inst[1];
        int count = reg ? reg[0] : 0;
        if (count > 0)
        {
            int *row = (int *)(reg + 6);
            for (int i = 0; i < count; ++i, row += 4)
            {
                if (row[0] == *(int *)key)
                {
                    if ((int)row != 0)
                    {
                        int slot = *(unsigned char *)(row + 13);
                        *(int *)out = inst[slot];
                        *(int *)(out + 4) = *(unsigned char *)((char *)inst + 4 * (slot & 0xFC) + (slot & 3));
                        return out;
                    }
                    break;
                }
            }
        }
    }
    int backing = inst[3];
    if (backing != 0)
    {
        int tmp[2] = {0, 0};
        KoreGlobalGetValue(backing, (int)tmp, vmcore, key);
        *(int *)out = tmp[0];
        *(int *)(out + 4) = tmp[1];
        return out;
    }
    *(int *)out = g_dword_1DBCFE0;
    *(int *)(out + 4) = g_dword_1DBCFE4;
    return out;
}

// sub_606AE0 (0x606AE0 - 0x606B10) -- KoreStructFindSlot: linear lookup of a
// struct prototype / descriptor table's 16-byte field-slot row by its +0x00
// interned field id. The object (ECX) is the same table KoreStructFieldGet /
// KoreMakeStructInstance use: the +0x00 field count, the 16-byte rows from
// +0x18 keyed by their +0x00 interned id. Returns a pointer to the matching
// row, or 0 for a zero count or a scan miss. Thiscall + retn 4 hybrid.
// Byte-identical: __declspec(naked) inline asm of the original's exact 48-byte
// sequence -- no calls and no data references, so the bytes match at any
// placement.
static int __declspec(naked) KoreStructFindSlot(int obj, int key)
{
    (void)obj; (void)key;
    __asm {
        push esi
        mov  esi, [ecx]
        xor  eax, eax
        push edi
        test esi, esi
        jna  kfs_done
        mov  edi, [esp+0Ch]           ; key
        lea  edx, [ecx+18h]           ; first slot row
kfs_loop:
        cmp  dword ptr [edx], edi
        jz   kfs_hit
        inc  eax
        add  edx, 10h
        cmp  eax, esi
        jb   kfs_loop
kfs_done:
        pop  edi
        xor  eax, eax
        pop  esi
        retn 4
kfs_hit:
        shl  eax, 4
        pop  edi
        lea  eax, [eax+ecx+18h]
        pop  esi
        retn 4
    }
}

// ---- sub_5DDFD0: metatable operator lookup -> interned string (or the nil pair).
static __int64 KoreLookupMetamethod(int vmcore, int valA, int valB, int opId)
{
    int type = *(int *)(valA + 4);
    int name = 0;
    if (type == 5)
        name = *(int *)valA + 8;
    else if (type == 7)
        name = *(int *)(valA + 4) + 8;
    else if (type == 12)
        name = *(int *)(valA + 8) + 8;
    int out[2] = {0, 0};
    if (name) {
        int meta = *(int *)(name + 4);
        if (meta) {
            KoreLookupStringTable(vmcore, (int)out, *(int *)(meta + 4), 0);
            name = out[0];
        }
    }
    if (!name && valB != valA) {
        int type2 = *(int *)(valB + 4);
        if (type2 == 5)      name = *(int *)valB + 8;
        else if (type2 == 7) name = *(int *)(valB + 4) + 8;
        else if (type2 == 12) name = *(int *)(valB + 8) + 8;
        if (name) {
            int meta = *(int *)(name + 4);
            if (meta) {
                KoreLookupStringTable(vmcore, (int)out, *(int *)(meta + 4), 0);
                name = out[0];
            }
        }
    }
    if (name)
        return (__int64)(unsigned int)*(int *)(name + 8) | ((__int64)1 << 32);
    return ((unsigned __int64)(unsigned int)g_dword_1DBCFE4 << 32) | (unsigned int)g_dword_1DBCFE0;
}

// ---- sub_5E2970: make a struct instance from a prototype. (0x5E2970)
// The block is 4 * BYTE1(proto[4 * count + 5]) + 4 bytes: word 0 = 0, word
// 1 = the prototype (the descriptor table the field get / set routines
// scan), words 2.. zeroed, word 3 = the backing table. With a backing table
// (rows / buckets nonzero) the prototype must have its +0x08 backing-table
// flag (else the VM panics); the table is registered in the vm-core's
// +44+72 slot (type 5 at +76) and the vm-core's +120 counter is zeroed.
// The no-backing-table path (rows == buckets == 0) is the sub_5D2D70 helper
// inlined here. [NOT byte-identical] placement-dependent (the relative
// calls to the allocation / panic helpers).
static int KoreMakeStructInstance(int vmcore, int proto, int rows, int buckets)
{
    int count = *(int *)proto;
    int size = 4 * (int)(*(unsigned char *)(proto + 16 * count + 21) & 0xFF) + 4;
    if (rows != 0 || buckets != 0)
    {
        if (*(int *)(proto + 8) == 0)
            KoreTablePanic(vmcore, "Attempt to create a struct instance with a backing table, which isn't enabled in the prototype.");
        int backing = KoreAllocHashTable(vmcore, rows, buckets);
        int base = *(int *)vmcore;
        *(int *)(base + 44 + 72) = backing;
        *(int *)(base + 44 + 76) = 5;
        int *inst = (int *)KoreVmHeapAlloc(vmcore, size);
        if (inst != 0)
        {
            inst[1] = proto;
            inst[0] = 0;
            memset(inst + 2, 0, size - 8);
            inst[3] = backing;
        }
        *(int *)(base + 120) = 0;
        return inst ? (int)inst : 0;
    }
    int *inst = (int *)KoreVmHeapAlloc(vmcore, size);
    if (inst == 0)
        return 0;
    inst[1] = proto;
    inst[0] = 0;
    memset(inst + 2, 0, size - 8);
    return (int)inst;
}

// ---- build a table with arraySize / hashSize from the encodings.
// (Dead stub; its former sub_5E8FA0 label was wrong -- 0x5E8FA0 is
// KoreReturnFromClosure. Not wired to any in-tree caller.)
static int KoreMakeInstance(int vmcore, int proto, int rows, int buckets)
{
    int obj = KoreAllocHashTable(vmcore, rows, buckets);
    (void)proto;
    return obj;
}

// ---- sub_5DDB40: table get by {value, type} key. (0x5DDB40 - 0x5DDBCF)
// The original is a thiscall + retn 0x0C hybrid (the table in ECX, the out
// slot, the vm-core hint and the key slot on the stack). A string key
// (type 4) is a string-table lookup (KoreLookupStringTable, hash 4); a
// number key (type 3) is the float-key read (KoreGlobalGetByFloat); any
// other key type finds its 20-byte row through KoreFindGlobalRow (the
// vm-core hint is dead there) and returns that row's {+0x08 value, +0x0C
// type} pair read from the hash rows at the table's +0x08; the -1 miss
// writes the zero-initialized nil pair globals. [NOT byte-identical]
// placement-dependent (the relative calls) and refs the two high-VA nil
// pair globals.
static int KoreGlobalGetValue(int table, int out, int hint, int key)
{
    int type = *(int *)(key + 4);
    if (type == 4)
        return KoreLookupStringTable(table, out, *(int *)key, 4);
    if (type == 3)
        return KoreGlobalGetByFloat(table, out, *(int *)key);
    int row = KoreFindGlobalRow(table, hint, (int *)key);
    if (row == -1)
    {
        *(int *)out = g_dword_1DBCFE0;
        *(int *)(out + 4) = g_dword_1DBCFE4;
        return out;
    }
    int *r = (int *)((int *)*(int *)(table + 8) + 20 * row);
    *(int *)out = r[2];
    *(int *)(out + 4) = r[3];
    return out;
}

// Forward decl: KoreGettableResolve is defined below (the stub).
static __int64 KoreGettableResolve(int vmcore, int value, int type, int key, int code, int nameValue, int nameType, int depth);

// ---- sub_5E4360 (0x5E4360 - 0x5E43BD): the indexed get -- intern the
// container's OWN first word (value + 0x00) and delegate to the recursive
// __index resolver.  A null first word or a zero interned type word returns
// the nil pair.  The original is cdecl 6 args (vmcore, value, type, key,
// code, depth); the in-tree interpreter call sites (the 0x0A / 0x0B opcode
// miss paths) carry an extra key-type word at position 5, so the reimplementation
// keeps the 7-param signature with `keyType` dead (the original has no such
// argument -- its three call sites all push six words).  [NOT byte-identical]
// placement-dependent (the relative E8 calls into KoreLookupInternedString /
// KoreGettableResolve) and refs the two high-VA nil pair globals.
static __int64 KoreIndexOp(int vmcore, int value, int type, int key, int keyType, int code, int flags)
{
    (void)type; (void)keyType;
    int v = value ? *(int *)value : 0;
    unsigned __int64 nil = ((unsigned __int64)(unsigned int)g_dword_1DBCFE4 << 32) | (unsigned int)g_dword_1DBCFE0;
    unsigned __int64 r;
    if (v == 0)
        return nil;
    r = KoreLookupInternedString(vmcore, v, 1);
    if ((int)(r >> 32) == 0)
        return nil;
    return KoreGettableResolve(vmcore, value, type, key, code, (int)r, (int)(r >> 32), flags);
}

// ---- sub_5E30C0 (0x5E30C0 - 0x5E3290): the recursive __index / gettable
// metamethod resolver. Switches on the {value,type} pair's type word (the
// interned name's type flag, the 7th arg): 10/9 invoke the metamethod, 5
// (closure) does a closure gettable + recurse, 12 (struct) does a struct
// gettable + recurse, any other type falls through to the name resolver
// (KoreGettableByName, sub_5E4420). Panics "loop in gettable" when the
// recursion depth (8th arg) is 0. cdecl, 8 args. [STUB] Not yet reimplemented;
// returns the zero nil pair.
static __int64 KoreGettableResolve(int vmcore, int value, int type, int key, int code, int nameValue, int nameType, int depth)
{
    (void)vmcore; (void)value; (void)type; (void)key; (void)code;
    (void)nameValue; (void)nameType; (void)depth;
    return ((unsigned __int64)(unsigned int)g_dword_1DBCFE4 << 32) | (unsigned int)g_dword_1DBCFE0;
}

// ---- sub_5E4420 (0x5E4420 - 0x5E44F4): the gettable name resolver. Resolves
// the metatable lookup "name" for a value of a given type: types 5/7/12 read
// the name from the value's own fields (+0x00/+0x04/+0x08); any other type
// looks the type's name up in the global string table (base = *vmcore, key at
// base + 8*type + 372, the string table at base + 204, hash 4) and ORs in the
// low bit of the name when the resolved type word is not 5. Panics "attempt to
// index a nil value" when the name is 0, interns it (KoreLookupInternedString
// -> the {value, type} qword; panics "error in gettable_event" when the type
// word is 0), and delegates to the recursive __index resolver
// (KoreGettableResolve, sub_5E30C0). cdecl, 6 args (vmcore, value, type, key,
// code, depth), returns the resolver's {value,type} qword. [NOT byte-identical]
// placement-dependent (the relative calls) and refs the two high-VA
// panic-format strings (0x01AE15D4 / 0x01AE15F4).
static __int64 KoreGettableByName(int vmcore, int value, int type, int key, int code, int depth)
{
    int *v = (int *)value;
    int name;
    switch (type)
    {
    case 5:  name = v[0]; break;
    case 7:  name = v[1]; break;
    case 12: name = v[2]; break;
    default:
    {
        int base = *(int *)vmcore;
        int out[2] = {0, 0};
        (void)KoreLookupStringTable(*(int *)(base + 204), (int)out, *(int *)(base + 8 * type + 372), 4);
        if (out[1] != 0)
        {
            if (out[1] != 5)
                out[0] |= 1;
            name = out[0];
        }
        else
            name = 0;
        break;
    }
    }
    if (name == 0)
        KoreTablePanic(vmcore, "attempt to index a nil value");
    unsigned __int64 r = KoreLookupInternedString(vmcore, name, 1);
    int nameValue = (int)r;       // low 32: the interned value/pointer
    int nameType  = (int)(r >> 32); // high 32: the interned type word
    if (nameType == 0)
        KoreTablePanic(vmcore, "error in gettable_event");
    return KoreGettableResolve(vmcore, value, type, key, code, nameValue, nameType, depth);
}

// ---- sub_5E43C0 (0x5E43C0 - 0x5E441E): the struct gettable resolver -- the
// type-12 fallback of the gettable event (KoreGettableEvent below), also
// called directly from KoreRunCode (0x5EA1CF) and sub_611E00 (0x611EA4).
// Interns the struct instance's OWN name field (value + 0x08) and delegates
// to the recursive __index resolver (KoreGettableResolve).  A null name field
// or a zero interned type word returns the nil pair -- no panic, unlike
// KoreGettableByName.  cdecl, 6 args (vmcore, value, type, key, code, depth),
// returns the resolver's {value, type} qword.  [NOT byte-identical]
// placement-dependent (the relative E8 calls into KoreLookupInternedString /
// KoreGettableResolve) and refs the two high-VA nil pair globals.
static __int64 KoreStructGettable(int vmcore, int value, int type, int key, int code, int depth)
{
    int name = *(int *)(value + 8);
    unsigned __int64 nil = ((unsigned __int64)(unsigned int)g_dword_1DBCFE4 << 32) | (unsigned int)g_dword_1DBCFE0;
    unsigned __int64 r;
    if (name == 0)
        return nil;
    r = KoreLookupInternedString(vmcore, name, 1);
    if ((int)(r >> 32) == 0)
        return nil;
    return KoreGettableResolve(vmcore, value, type, key, code, (int)r, (int)(r >> 32), depth);
}

// ---- sub_5E4E10 (0x5E4E10 - 0x5E4EDC): the gettable event -- the type-tag
// dispatch of the VM's value get over a container, keyed by a POINTER to the
// {value, type} cell.  Tag 5 reads the key from the container through
// KoreGlobalGetValue and falls back to the indexed get (KoreIndexOp) on a
// miss; tag 12 reads the struct field (KoreStructFieldGet) and falls back to
// the struct-name resolver (KoreStructGettable); any other tag delegates to
// the gettable name resolver (KoreGettableByName).  The 4-arg cell-pointer
// sibling of KoreBuiltinStringOp (sub_5E4EE0 -- the 5-arg form);
// same tag 5 / 12 / generic dispatch shape.  cdecl, 4 args (vmcore,
// container, tag, key cell); returns the {value, type} qword.  21 call sites
// (EngineLuaGlobalTable, the Permanents pair assemblers, SetupUpdateZones,
// KoreRunCode, ...).  [NOT byte-identical] placement-dependent (the relative
// E8 calls).
static __int64 KoreGettableEvent(int vmcore, int container, int tag, int key)
{
    if (tag == 5)
    {
        int out[2] = { 0, 0 };
        (void)KoreGlobalGetValue(container, (int)out, vmcore, key);
        if (out[1] != 0)
            return ((unsigned __int64)(unsigned int)out[1] << 32) | (unsigned int)out[0];
        return KoreIndexOp(vmcore, container, 5, key, 0, 0, 32);
    }
    if (tag == 12)
    {
        int out[2] = { 0, 0 };
        (void)KoreStructFieldGet(container, (int)out, vmcore, key);
        if (out[1] != 0)
            return ((unsigned __int64)(unsigned int)out[1] << 32) | (unsigned int)out[0];
        return KoreStructGettable(vmcore, container, 12, key, 0, 32);
    }
    return KoreGettableByName(vmcore, container, tag, key, 0, 32);
}

// ---- sub_610B50 (0x610B50 - 0x610B9E): get a global by integer index from a
// table object. Fast path: the (idx - 1)-th 8-byte dense row of the row array at
// tableObj + 0x0C (count at tableObj + 0x10). On a miss, falls back to the general
// value lookup (KoreGlobalGetValue) with a number key { (float)idx, 3 }. Returns a
// packed { value, type } pair (value in low 32, type in high 32). The first arg is
// the vm-core hint threaded to the miss fallback. Shared by the 0xE iterate-globals
// opcode and the value-stack / upvalue helpers.
static __int64 KoreGlobalGetByInt(int hint, int tableObj, int idx)
{
    if ((unsigned)(idx - 1) < (unsigned)*(int *)(tableObj + 0x10))
        return *(unsigned __int64 *)(*(int *)(tableObj + 0x0C) + 8 * (idx - 1));
    float fv = (float)idx;
    int key[2] = { *(int *)&fv, 3 };
    int out[2] = { 0, 0 };
    KoreGlobalGetValue(tableObj, (int)out, hint, (int)key);
    return ((unsigned __int64)(unsigned int)out[1] << 32) | (unsigned int)out[0];
}

// ---- sub_610C60 (0x610C60 - 0x610CA0): thiscall wrapper over KoreGlobalGetByInt.
// The object's +0x0C field is the inner row base; when it is nonzero it is passed
// straight to KoreGlobalGetByInt, otherwise the nil pair is written. The result is
// stored through *out (two dwords: value, then type) and *out is returned.
static int *KoreGlobalGetByIntIndirect(int thisobj, int *out, int hint, int idx)
{
    int rowbase = *(int *)(thisobj + 0x0C);
    if (rowbase != 0)
    {
        __int64 r = KoreGlobalGetByInt(hint, rowbase, idx);
        out[0] = (int)r;
        out[1] = (int)(r >> 32);
    }
    else
    {
        out[0] = g_dword_1DBCFE0;
        out[1] = g_dword_1DBCFE4;
    }
    return out;
}

// ---- sub_5E7330: store the value at a string/global key.
static int KoreGlobalSet(int vmcore, int value, int key)
{
    (void)vmcore; (void)key;
    int obj = value;
    if (obj && (*(int *)(obj + 4) == 7 || *(int *)(obj + 4) == 5))
        KoreTableSet(obj, vmcore, *(int *)key, *(int *)key);
    return obj;
}

// ---- sub_612750: struct field assign by value key.
static int KoreStructSet(int vmcore, int value, int key)
{
    (void)vmcore; (void)key;
    int obj = value;
    if (obj && *(int *)(obj + 4) == 7)
        KoreTableSet(obj, vmcore, *(int *)key, *(int *)key);
    return obj;
}

// sub_6112D0 (0x6112D0 - 0x611353) -- KoreStructEnsureBackingTable: lazily
// create and cache the backing hash table for a struct instance's numeric
// (float-keyed) fields. `obj` (this, in ECX in the original) is the struct
// instance (+0x04 the type descriptor, +0x0C the backing-table slot): a
// non-null slot is returned as-is.  Otherwise, when the type descriptor's
// +0x08 "allows a backing table" flag is 0, it panics (KoreTablePanic) with
// "Cannot set value for a numeric key %0.14g on instances of '%s' as it
// doesn't allow a backing table." (the key, and the type name from the
// descriptor's +0x14 word + 8); else it allocates a fresh hash table
// (KoreAllocHashTable(vmcore, rows, buckets)), stores it in the slot, and --
// when the vm-core object's +0x3C debug byte is 1 -- marks the new {table, 5}
// value pair dirty (KoreDebugMarkDirty) with the instance's -8 block header;
// returns the backing table.  The sole in-tree caller passes rows = buckets =
// 0.  thiscall + retn 10h in the original (the struct instance in ECX; the
// vm-core wrapper / rows / buckets / float key on the stack; declared plain,
// object-first, here).  [NOT byte-identical] a thiscall + retn-16 hybrid,
// placement-dependent (the three relative calls), and refs the high-VA
// panic-format string (0x01AE42B8).
static int KoreStructEnsureBackingTable(int obj, int vmcore, int rows, int buckets, float fkey)
{
    int *t = (int *)obj;
    int bt = t[3];
    if (bt != 0)
        return bt;
    int td = t[1];
    if (*(int *)(td + 8) == 0)
        KoreTablePanic(vmcore, "Cannot set value for a numeric key %0.14g on instances of '%s' as it doesn't allow a backing table.",
                       fkey, *(int *)(td + 20) + 8);
    bt = KoreAllocHashTable(vmcore, rows, buckets);
    t[3] = bt;
    int *vm = (int *)(*(int *)vmcore + 0x2C);
    int pair[2] = {bt, 5};
    if (*(int *)(vm + 0x10) == 1)
        KoreDebugMarkDirty(obj - 8, (int)pair);
    return bt;
}

// sub_612A80 (0x612A80 - 0x612AB0) -- KoreStructSetFloat: set the float-
// (numeric-)keyed value of a struct instance.  `obj` (this, in ECX in the
// original) is the struct instance; `vmcore` is the VM-core wrapper; `fkey`
// is the float key; `value` is the {payload, type} value pair to store.  It
// ensures the instance's backing hash table (KoreStructEnsureBackingTable,
// rows = buckets = 0) and stores the pair at `fkey` (KoreArraySet: dense row
// when (int)fkey - 1 is within the dense count, else a hash entry with a
// {float, 3} numeric key, plus KoreDebugMarkDirty when the vm's +0x3C debug
// byte is 1); returns the instance.  The original is a thiscall + retn 0Ch
// hybrid with the float key passed through the x87 FPU (declared plain,
// object-first, here).  [NOT byte-identical] a thiscall + retn-12 hybrid with
// a broken x87 float-argument slot in the original (the compiler's fstp
// spills target the wrong stack offsets -- the callee re-reads the adjacent
// stack words, so the effective float operands at runtime are the neighboring
// pointer values rather than the caller's float), plus placement-dependent
// relative calls to sub_6112D0 (KoreStructEnsureBackingTable) and
// KoreGlobalSetFloat (sub_5E7FE0, the same dense-row / hash-set store the
// project implements as KoreArraySet).  This implementation follows the
// intended semantics: store `value` at float key `fkey` in the instance's
// backing table.
static int KoreStructSetFloat(int obj, int vmcore, float fkey, int value)
{
    int backing = KoreStructEnsureBackingTable(obj, vmcore, 0, 0, fkey);
    (void)KoreArraySet(backing, vmcore, (int)fkey, value);
    return obj;
}

// ---- sub_5E95C0: store at a float key.
static int KoreGlobalSetFieldVal(int vmcore, int val, int type, int index, int key, int code, int flags)
{
    (void)type; (void)code; (void)flags;
    int obj = val;
    if (obj && (*(int *)(obj + 4) == 7 || *(int *)(obj + 4) == 5))
        KoreTableSet(obj, vmcore, *(int *)key, *(int *)key);
    (void)index;
    return obj;
}

// sub_6146A0 (0x6146A0 - 0x6146E4) -- KoreSetInstanceField: store a value
// into a struct instance's field.  `obj` (this, in ECX) is the struct
// instance's 8-byte field slot ({type byte, payload}); `vmcore` is the VM
// core; `field` is the encoded field slot number; `slot` is the {payload,
// type} value pair being stored.  The value's type byte is written into the
// type-byte array at obj + 4 * (field & 0xFC) + (field & 3), and the pair's
// payload word is copied into the field slot at obj + 4 * field.  When the
// VM core's +0x3C debug flag is 1 the pair is additionally marked dirty
// (KoreDebugMarkDirty) through the debug object at +0x2C with the instance's
// -8 block header.  thiscall + retn 0Ch hybrid in the original (declared
// plain here).  [NOT byte-identical] a retn-12 hybrid and placement-
// dependent (relative call to the high-VA KoreDebugMarkDirty stub at 0xFE37A0).
static void KoreSetInstanceField(int obj, int vmcore, int field, int slot)
{
    *(unsigned char *)(obj + 4 * (field & 0xFC) + (field & 3)) = *(unsigned char *)(slot + 4);
    *(int *)(obj + 4 * field) = *(int *)slot;
    if (*(int *)(*(int *)vmcore + 60) == 1)
        KoreDebugMarkDirty(obj - 8, slot);
}

// ---- sub_5E2B30: raise a type-check panic.
static void KoreTypeCheckFail(int vmcore, int typeA, int valA, int slot, const char *fmt, ...)
{
    (void)typeA; (void)valA; (void)slot;
    KoreTablePanic(vmcore, "%s", fmt);
}

// ---- sub_5E2B70: raise a type-check panic for the value pair.
static void KoreTypeCheckFail2(int vmcore, int obj, int slot, const char *fmt, ...)
{
    (void)obj; (void)slot;
    KoreTablePanic(vmcore, "%s", fmt);
}

// ---- sub_5E3010 (0x5E3010 - 0x5E305D): resolve the metamethod for an
// operator on the value at `slot`, or panic when none is installed.  It calls
// KoreLookupMetamethod(vmcore, slot, slot, op) -- the operand is passed for
// both value slots, i.e. a unary lookup -- and returns the {payload, type}
// pair that yields.  When the pair's type word is 0 (no metamethod, i.e. the
// nil pair) it raises "operator <op> is not supported for <op> <type>" via
// KoreTablePanic, where <type> is g_KoreTypeNames[*(int*)(slot + 4)] (the
// operand's type name) and <op> is the caller's operator-name string, then
// still returns the (nil) pair.  [NOT byte-identical] placement-dependent
// (relative calls to the high-VA KoreLookupMetamethod / KoreTablePanic
// helpers).  This is a distinct operator-metamethod lookup, NOT sub_5E30C0
// (the recursive __index gettable resolver, KoreGettableResolve).
static __int64 KoreLookupOperatorName(int vmcore, int slot, int op, const char *opname)
{
    __int64 pair = KoreLookupMetamethod(vmcore, slot, slot, op);
    if ((int)(pair >> 32) == 0)
        KoreTablePanic(vmcore, "operator %s is not supported for %s %s",
                       opname, opname, g_KoreTypeNames[*(int *)(slot + 4)]);
    return pair;
}

// ---- sub_5E3CD0 (0x5E3CD0 - 0x5E3E4F): the ".." concat opcode helper
// (opcode 0x36 in KoreRunCode).  Concatenates the run of value-stack slots
// [startIdx .. endIdx] into a single value left at slot startIdx, then
// copies it into the destination slot.  Each step folds the two slots at
// indices i-1 and i into one: when both are numbers (type 3) or strings
// (type 4) the pair is copied to the stack top and folded by
// KoreConcatValues (sub_5DC2B0); otherwise the ".." metamethod (operator id
// 9) is looked up via KoreLookupMetamethod -- preferring the non-plain-
// string side as the receiver when one side is a plain string (type 4) and
// the other is not -- and invoked with the two slots as its two arguments.
// A nil metamethod pair panics with "operator %s is not supported for %s %s
// %s" (the two type names from g_KoreTypeNames).  The folded result is
// popped back down to slot i-1 each step.  Grows the value stack first if
// top + 24 would exceed capacity, and returns the (possibly relocated)
// value-stack base.  [NOT byte-identical] placement-dependent: relative
// calls to the high-VA KoreReallocValueStack / KoreConcatValues /
// KoreLookupMetamethod / KoreTablePanic / KoreInvokeValue helpers and the
// g_KoreTypeNames table, plus the variadic panic call.
static int KoreConcatSlots(int vmcore, int base, int code, int dest, int startIdx, int endIdx)
{
    int *vm = (int *)vmcore;
    if (vm[7] + 24 > (unsigned)vm[9])
        KoreReallocValueStack(vmcore + 4, vmcore, 3);
    base = vm[8];
    if (startIdx < endIdx)
    {
        int i = endIdx;
        do
        {
            int *slotHi = (int *)(base + 8 * i);
            int *slotLo = slotHi - 2;
            int loType = slotLo[1];
            int hiType = slotHi[1];
            if ((loType == 4 || loType == 3) && (hiType == 4 || hiType == 3))
            {
                int *top = (int *)vm[7];
                top[0] = slotLo[0];
                top[1] = loType;
                top[2] = slotHi[0];
                top[3] = hiType;
                vm[7] = (int)(top + 4);
                KoreConcatValues(vmcore, 2);
            }
            else
            {
                int *primary = slotLo;
                int *other = slotHi;
                if (loType == 4 && hiType != 4)
                {
                    primary = slotHi;
                    other = slotLo;
                }
                __int64 meta = KoreLookupMetamethod(vmcore, (int)primary, (int)other, 9);
                if ((int)(meta >> 32) == 0)
                    KoreTablePanic(vmcore, "operator %s is not supported for %s %s %s",
                                   "..", g_KoreTypeNames[*(int *)(primary + 4)], "..",
                                   g_KoreTypeNames[*(int *)(other + 4)]);
                int *top = (int *)vm[7];
                top[0] = (int)meta;
                top[1] = (int)(meta >> 32);
                top[2] = slotLo[0];
                top[3] = slotLo[1];
                top[4] = slotHi[0];
                top[5] = slotHi[1];
                vm[7] = (int)(top + 6);
                KoreInvokeValue(vmcore, 2, 1, code);
            }
            int *top = (int *)vm[7];
            int val = *(int *)(top - 8);
            int type = *(int *)(top - 4);
            base = vm[8];
            vm[7] = (int)(top - 2);
            *(int *)(base + 8 * (i - 1)) = val;
            *(int *)(base + 8 * (i - 1) + 4) = type;
            --i;
        } while (i > startIdx);
    }
    *(int *)(base + 8 * dest) = *(int *)(base + 8 * startIdx);
    *(int *)(base + 8 * dest + 4) = *(int *)(base + 8 * startIdx + 4);
    return base;
}

// ---- sub_611360 family: the arithmetic binary operator with metatable fallback.
static __int64 KoreArithOp(int vmcore, int a, int typeA, int b, int typeB, int code, int op)
{
    (void)code;
    float fa = *(float *)&a, fb = *(float *)&b;
    int r;
    switch (op) {
    case 3:  r = (int)fa; break;
    case 4:  r = (int)(fa - fb); break;
    case 5:  r = (int)(fa * fb); break;
    case 6:  r = (int)(fa / fb); break;
    case 7:  r = (int)fmod(fa, fb); break;
    case 8:  r = (int)pow(fa, fb); break;
    case 11: r = (int)(-fa); break;
    default: r = (int)fa; break;
    }
    return ((unsigned __int64)3 << 32) | (unsigned int)r;
}

// ---- sub_5E8FA0 (0x5E8FA0 - 0x5E9142) -- KoreReturnFromClosure: the
// RETURN-from-Lua-closure opcode handler; the mirror of
// KorePushClosureFrame.  Reads the frame's saved local-slot count
// (frame+10 word), increments its use counter (frame+8 word) and clears
// the slot count, then shrinks the value-stack base by 8*nslots and copies
// the return-value run [v, rpos) down to the slot just below the new base
// (8 bytes under it).  Grows the stack if the prospective top (last
// returned value + 8*argcount + 8) would pass end.  When the closure's
// flag byte (+10) has bit 0x02 set, the run of non-upvalue values between
// the upvalue slots and the new base is moved to the top of the locals
// (three KoreReverseValuePairs passes) and the count is recorded in
// frame+10; with bit 0x04 set the upvalues are materialized into a hash
// table via KoreCreateUpvalueTable, otherwise the upvalue-slot type word
// is zeroed.  Finishes by zeroing the type words of any unfilled local
// slots above the returned values, setting base = dst + 8 and
// top = base + 8*argcount.  Returns top (or argcount on the zero-fill
// path, which the sole caller never uses).  [NOT byte-identical]
// placement-dependent: relative calls to the high-VA
// KoreReallocValueStack / KoreReverseValuePairs / KoreCreateUpvalueTable.
static int KoreReturnFromClosure(int obj, int vmcore, int v, int rpos)
{
    int *t = (int *)obj;                    // continuation object (vmcore+4)
    int *tv = (int *)vmcore;                // value-stack table
    int frame = t[2];                       // current frame record (byte addr)
    int *s = (int *)v;
    int closure = *s;                       // closure being returned from
    int pop8 = 8 * *(unsigned short *)(frame + 10);   // 8 * saved local count
    int base = tv[8];
    ++*(unsigned short *)(frame + 8);       // frame use counter
    int newbase = base - pop8;
    *(unsigned short *)(frame + 10) = 0;
    int dst = newbase - 8;                  // return values land here
    int *d = (int *)dst;
    int *e = (int *)rpos;
    if (s != e)
    {
        do
        {
            *d = *s;
            d[1] = s[1];
            s += 2;
            d += 2;
        } while (s != e);
    }
    tv[8] = newbase;
    int argcount = *(unsigned char *)(closure + 9);
    int upcount = *(unsigned char *)(closure + 11);
    int topEnd = (int)d + 8 * argcount + 8; // prospective top
    int nret = ((int)d - dst) >> 3;         // number of returned pairs
    int v31 = (int)d;
    if ((unsigned int)topEnd > (unsigned int)tv[9])
    {
        int start = tv[10];
        int dstSlots = (dst - start) >> 3;
        int dSlots = ((int)d - start) >> 3;
        KoreReallocValueStack(obj, vmcore, (topEnd - tv[7]) >> 3);
        int nstart = tv[10];
        dst = nstart + 8 * dstSlots;
        v31 = nstart + 8 * dSlots;
    }
    int p = dst + 8;
    if ((*(unsigned char *)(closure + 10) & 2) != 0)
    {
        int m = (v31 - 8 * upcount - p) >> 3;
        if (m <= 0) m = 0;
        if (m != 0)
        {
            *(unsigned short *)(frame + 10) = (unsigned short)m;
            int v29 = nret - m;
            KoreReverseValuePairs(dst, nret - m);
            KoreReverseValuePairs(dst + 8 * v29, m);
            KoreReverseValuePairs(dst, nret);
            p += 8 * m;
        }
        int up8 = 8 * upcount;
        if ((*(unsigned char *)(closure + 10) & 4) != 0)
            KoreCreateUpvalueTable(obj, vmcore, closure, p + up8, dst);
        else
            *(int *)(p + up8 + 4) = 0;
    }
    int localsEnd = p + 8 * upcount;
    tv[8] = p;
    if ((unsigned int)v31 >= (unsigned int)localsEnd)
    {
        int result = p + 8 * argcount;
        tv[7] = result;
        return result;
    }
    int *z = (int *)v31;
    do
    {
        z[1] = 0;                       // zero the type word of each slot
        z += 2;
    } while ((unsigned int)z < (unsigned int)localsEnd);
    tv[7] = p + 8 * argcount;
    return argcount;                    // unused by the sole caller
}

// ---- sub_60AE60: return from a C function frame.
static int KorePopCFrameRet(int vmcore, int result)
{
    (void)vmcore;
    return result;
}

// ---- sub_6074C0: build the panic payload word.
static unsigned int KoreBuildPanicWord(unsigned int opcode, int arg)
{
    (void)arg;
    return opcode;
}

// ---- sub_5E86C0: store the value at a string/global key (full __newindex).
static int KoreGlobalSetValue(int vmcore, int val, int type, int value, int key, int code, int flags)
{
    (void)type; (void)value; (void)code; (void)flags;
    int obj = val;
    if (obj && (*(int *)(obj + 4) == 7 || *(int *)(obj + 4) == 5))
        KoreTableSet(obj, vmcore, *(int *)key, *(int *)key);
    return obj;
}

// ---- sub_5E83E0: store at a generic (value-keyed) slot.
static int KoreGlobalSetField(int vmcore, int val, int type, int keyA, int keyB, int code, int flags)
{
    (void)type; (void)keyB; (void)code; (void)flags;
    int obj = val;
    if (obj && (*(int *)(obj + 4) == 7 || *(int *)(obj + 4) == 5))
        KoreTableSet(obj, vmcore, keyA, keyA);
    return obj;
}

// ---- sub_612630: struct field assign by value key.
static int KoreStructSetField(int vmcore, int value, int key)
{
    (void)vmcore; (void)key;
    int obj = value;
    if (obj && *(int *)(obj + 4) == 7)
        KoreTableSet(obj, vmcore, *(int *)key, *(int *)key);
    return obj;
}

// ---- sub_5D93D0 (0x5D93D0 - 0x5D941C): read a VM value cell as a number.
// Type 3 (number): the stored float.  Type 4 (string): the payload parsed in
// place by KoreFloatFromString (the converted float overwrites the cell's
// value word).  Anything else: 0.0.  206 callers; the shared number-arg
// primitive of the builtin argument checkers.
static double KorePopNumberValue(int vmcore, int cell)
{
    (void)vmcore;
    float out = 0.0f;
    int *c = (int *)cell;
    if (c[1] == 3)
        out = *(float *)c;
    else if (c[1] == 4)
    {
        if (KoreFloatFromString(cell, *(int *)c[0] & 0x3FFFFFFF, cell) != 0)
            out = *(float *)c;
    }
    return out;
}

// ---- sub_5D9420 (0x5D9420 - 0x5D946B): is the cell a number?  Type 3 -> 1;
// type 4 -> 1 when KoreFloatFromString can parse the payload (the parse
// writes the converted float into the cell's value word); else 0.
static int KoreValueIsNumber(int vmcore, int cell)
{
    (void)vmcore;
    int *c = (int *)cell;
    if (c[1] == 3)
        return 1;
    if (c[1] == 4)
        return KoreFloatFromString(cell, *(int *)c[0] & 0x3FFFFFFF, cell) != 0;
    return 0;
}

// ---- sub_4082C0 (0x4082C0 - 0x408385): the Nth Lua argument as a number
// (0.0 when the slot is absent).  Positive idx counts from the frame base
// (arg 1 at the vmcore + 32 cell); negative idx from the top; the -10000 /
// -10001 / -10002 specials address the VM buffer's +0xCC cell, the callee
// function slot's type word aliased as a string cell at vmcore + 56, and
// the vmcore + 48 cell respectively; other -1000x values index the callee
// function object's payload (fn - 8*idx - 80012).
static double KoreArgNumberValue(int vmcore, int idx)
{
    int *vm = (int *)vmcore;
    if (idx <= -10000)
    {
        if (idx == -10000) return KorePopNumberValue(vmcore, vm[0] + 204);
        if (idx == -10002) return KorePopNumberValue(vmcore, vmcore + 48);
        int base = vm[8];
        if (idx == -10001)
        {
            vm[14] = *(int *)(base - 4);
            vm[15] = 5;
            return KorePopNumberValue(vmcore, vmcore + 56);
        }
        return KorePopNumberValue(vmcore, *(int *)(base - 8) - 8 * idx - 80012);
    }
    if (idx < 0)
    {
        int cell = vm[7] + 8 * idx;
        return cell >= vm[8] ? KorePopNumberValue(vmcore, cell) : 0.0;
    }
    if (idx > 0)
    {
        int cell = vm[8] + 8 * idx - 8;
        return cell < vm[7] ? KorePopNumberValue(vmcore, cell) : 0.0;
    }
    return 0.0;
}

// ---- sub_408200 (0x408200 - 0x4082BB): the Nth Lua-number argument off a
// VM stack (0.0 when the slot is absent).  cdecl, two stack args (the vmcore
// pointer, the idx).  Positive idx counts from the frame base (arg 1 at the
// vmcore + 32 cell); negative idx from the top; the -10000 / -10001 / -10002
// specials address the VM buffer's +0xCC cell, the callee function slot's
// type word staged at vmcore + 56/+60 as {type, 5} and aliased as a cell at
// vmcore + 56, and the vmcore + 48 cell respectively; any other -1000x value
// indexes the callee function object's payload (fn - 8*idx - 80012).
// [NOT byte-identical] placement-dependent (the body is a conditional tree of
// `jmp KorePopNumberValue` tails + one `fldz; retn` -- the jmp displacements
// depend on where the function lands, so naked asm cannot match the original
// bytes).
static double KoreGetNumberArg(int vmcore, int idx)
{
    int *vm = (int *)vmcore;
    if (idx <= -10000)
    {
        if (idx == -10000)
            return KorePopNumberValue(vmcore, vm[0] + 204);
        if (idx == -10002)
            return KorePopNumberValue(vmcore, vmcore + 48);
        int base = vm[8];
        if (idx == -10001)
        {
            vm[14] = *(int *)(*(int *)(base - 8) + 4);
            vm[15] = 5;
            return KorePopNumberValue(vmcore, vmcore + 56);
        }
        return KorePopNumberValue(vmcore, *(int *)(base - 8) - 8 * idx - 80012);
    }
    if (idx < 0)
    {
        int cell = vm[7] + 8 * idx;
        return (unsigned int)cell >= (unsigned int)vm[8] ? KorePopNumberValue(vmcore, cell) : 0.0;
    }
    if (idx > 0)
    {
        int cell = vm[8] + 8 * idx - 8;
        return (unsigned int)cell < (unsigned int)vm[7] ? KorePopNumberValue(vmcore, cell) : 0.0;
    }
    return 0.0;
}

// ---- sub_408140 (0x408140 - 0x4081FB): is the Nth Lua argument a number?
// 1/0 (0 when the slot is absent).  Same index rules as KoreArgNumberValue;
// in-range slots go through KoreValueIsNumber (which converts a parseable
// string cell in place).
static int KoreArgIsNumber(int vmcore, int idx)
{
    int *vm = (int *)vmcore;
    if (idx <= -10000)
    {
        if (idx == -10000) return KoreValueIsNumber(vmcore, vm[0] + 204);
        if (idx == -10002) return KoreValueIsNumber(vmcore, vmcore + 48);
        int base = vm[8];
        if (idx == -10001)
        {
            vm[14] = *(int *)(base - 4);
            vm[15] = 5;
            return KoreValueIsNumber(vmcore, vmcore + 56);
        }
        return KoreValueIsNumber(vmcore, *(int *)(base - 8) - 8 * idx - 80012);
    }
    if (idx < 0)
    {
        int cell = vm[7] + 8 * idx;
        return cell >= vm[8] ? KoreValueIsNumber(vmcore, cell) : 0;
    }
    if (idx > 0)
    {
        int cell = vm[8] + 8 * idx - 8;
        return cell < vm[7] ? KoreValueIsNumber(vmcore, cell) : 0;
    }
    return 0;
}

// ---- sub_408C50 (0x408C50 - 0x408CEC): the type tag of the Nth Lua
// argument (-1 when the slot is absent), with the two closure tags (9/10)
// folded to 6 ("function") for messages.  Same index rules as
// KoreArgNumberValue.
static int KoreArgTypeTag(int vmcore, int idx)
{
    int *vm = (int *)vmcore;
    int cell;
    if (idx <= -10000)
    {
        if (idx == -10000) cell = vm[0] + 204;
        else if (idx == -10002) cell = vmcore + 48;
        else
        {
            int base = vm[8];
            if (idx == -10001)
            {
                vm[14] = *(int *)(base - 4);
                vm[15] = 5;
                cell = vmcore + 56;
            }
            else cell = *(int *)(base - 8) - 8 * idx - 80012;
        }
    }
    else if (idx > 0)
    {
        cell = vm[8] + 8 * idx - 8;
        if (cell >= vm[7]) return -1;
    }
    else if (idx < 0)
    {
        cell = vm[7] + 8 * idx;
        if (cell < vm[8]) return -1;
    }
    else
        return -1;
    int t = *(int *)(cell + 4);
    return (t == 9 || t == 10) ? 6 : t;
}

// ---- sub_5E39E0 (0x5E39E0 - 0x5E3AD4): the builtin bad-argument panic.
// Resolves the current (top) frame; when the frame index cannot be resolved
// it panics "bad argument #%d (%s)", otherwise it resolves the function name
// ('n'), decrements the argument number for "method" frames, and panics
// "bad argument #%d to '%s' (%s)".  Never returns (longjmp).
static int KoreBadArgumentPanic(int vmcore, int idx, const char *msg)
{
    int fr[143] = { 0 };   // the 568-byte frame record
    if (KoreResolveFrameIndex(vmcore, 0, fr) == 0)
        return KoreTablePanic(vmcore, "bad argument #%d (%s)", idx, msg);
    (void)KoreResolveFrameInfo(vmcore, "n", fr);
    const char *name = *(const char **)(fr + 4);
    if (name == 0)
        name = "?";
    if (strcmp(name, "method") == 0)
        --idx;
    return KoreTablePanic(vmcore, "bad argument #%d to '%s' (%s)", idx, name, msg);
}

// ---- sub_5E4970 (0x5E4970 - 0x5E49CB): the builtin integer-argument
// checker (51 callers).  The Nth argument as an integer
// (KoreArgNumberValue); a zero value from a number slot (including an absent
// argument) yields 0; a zero from a non-number slot panics "integer
// expected, got <type>" through KoreBadArgumentPanic (the type name from
// g_KoreTypeNames, tag -1 = "no value").  The panic path pushes the
// formatted message as a string cell (KoreVmVprintf) before raising.
static int KoreGetIntegerArg(int vmcore, int idx)
{
    int result = (int)KoreArgNumberValue(vmcore, idx);
    if (result == 0)
    {
        if (KoreArgIsNumber(vmcore, idx) == 0)
        {
            int t = KoreArgTypeTag(vmcore, idx);
            const char *tname = (t == -1) ? "no value" : g_KoreTypeNames[t & 0xF];
            int msg = KoreVmVprintf(vmcore, "%s expected, got %s", "integer", tname);
            KoreBadArgumentPanic(vmcore, idx, (const char *)msg);
        }
        return 0;
    }
    return result;
}

// ---- 0x5DF650 (0x5DF650 - 0x5DF6A4): fetch a global by integer index from
// a {value, type} pair.  Type 5 (table) indexes the pair's table object
// directly via KoreGlobalGetByInt; any other type dispatches through
// KoreGlobalGetByIntIndirect (the object's +0x0C row base, the nil pair when
// it is zero).  The {value, type} result is stored through out.  Shared by
// the 0xE iterate-globals opcode family, the builtin argument accessors, and
// the module-registration helpers (2908 callers).  (Misidentified as the
// value-stack "reserve" helper in earlier passes; the reserve is the
// sub_5DC450 slot push.)
static void KoreGlobalGetByIntPair(int vmcore, int pair, int idx, int *out)
{
    if (*(int *)(pair + 4) == 5)
    {
        *(unsigned __int64 *)out = KoreGlobalGetByInt(vmcore, *(int *)pair, idx);
    }
    else
    {
        int tmp[2] = { 0, 0 };
        KoreGlobalGetByIntIndirect(*(int *)pair, tmp, vmcore, idx);
        out[0] = tmp[0];
        out[1] = tmp[1];
    }
}

// ---- sub_5E4CB0 (0x5E4CB0 - 0x5E4D1E): the built-in C closure
// "iterate globals" -- next() over the globals table: argument 1 is the table object
// (or an object with a +0x0C row base), argument 2 the current integer
// index.  Fetches entry (index + 1) into a fresh top-of-stack cell
// (KoreGlobalGetByIntPair); a nil entry ends the iteration with one result
// (the nil cell), otherwise the float (index + 1) is staged in the next
// cell and copied over the index argument's slot, returning two results:
// (next index, fetched value).  The VM's 0xE opcode special-cases this
// closure by pointer (see the interpreter), so this body is the explicit
// Lua call path of the closure.
// [NOT byte-identical] placement-dependent (relative E8 calls to
// KoreGetIntegerArg and KoreGlobalGetByIntPair).
static int KoreIterGlobals(int vmcore)
{
    int i = KoreGetIntegerArg(vmcore, 2);
    int top = *(int *)(vmcore + 28);
    int next = i + 1;
    KoreGlobalGetByIntPair(vmcore, *(int *)(vmcore + 32), next, (int *)top);
    *(int *)(vmcore + 28) = top + 8;
    if (top >= *(int *)(vmcore + 32) && *(int *)(top + 4) == 0)
        return 1;
    *(int *)(top + 12) = 3;
    *(float *)(top + 8) = (float)next;
    *(int *)(vmcore + 28) = top + 16;
    *(int *)(top - 8) = *(int *)(top + 8);
    *(int *)(top - 4) = *(int *)(top + 12);
    *(int *)(vmcore + 28) = top + 8;
    return 2;
}

// ---- sub_5DE0D0: metatable operator lookup for comparison / assignment ops.
// a2/a3 are the two value-pair pointers ({value,type}); a4 is the operator id.
// Returns a packed { value, type } pair, or the nil pair when no operator is defined.
static __int64 KoreCompareMetamethod(int Size, int a2, int a3, int a4)
{
    const unsigned __int64 NILPAIR = ((unsigned __int64)(unsigned int)g_dword_1DBCFE4 << 32) | (unsigned int)g_dword_1DBCFE0;
    int tA = *(int *)(a2 + 4);
    int tB = *(int *)(a3 + 4);
    if (tA != tB) return NILPAIR;
    int nameA = 0;
    if (tA == 5)      nameA = *(int *)a2;
    else if (tA == 7) nameA = *(int *)(*(int *)a2 + 4);
    else if (tA == 12) nameA = *(int *)(*(int *)a2 + 8);
    else
    {
        int out[2] = {0, 0};
        KoreLookupStringTable(*(int *)(*(int *)Size + 204), (int)out, *(int *)(*(int *)Size + 8 * tA + 372), 4);
        if (out[1] == 0) return NILPAIR;
        if (out[1] != 5) out[0] |= 1;
        nameA = out[0];
    }
    if (nameA == 0) return NILPAIR;
    __int64 v10 = KoreLookupInternedString(Size, nameA, a4);
    if ((int)(v10 >> 32) == 0) return NILPAIR;
    return v10;
}

// ---- sub_5E3060: require the metamethod (two-operand compare panic message).
static __int64 KoreRequireMetamethod2(int Size, int a2, int a3, int a4, const char *op)
{
    __int64 r = KoreCompareMetamethod(Size, a2, a3, a4);
    if ((int)(r >> 32) == 0)
        KoreTablePanic(Size, "operator %s is not supported for %s %s %s",
            op, g_KoreTypeNames[*(int *)(a2 + 4) & 0xF], op, g_KoreTypeNames[*(int *)(a3 + 4) & 0xF]);
    return r;
}

// forward declaration: the name resolver the default arm of KoreGettableString
// tail-calls (sub_5E45E0, defined just after KoreGettableString below).
static __int64 KoreTableGetGeneric(int Size, int value, int type, int key, int keyType, int code, int depth);

// ---- sub_5E3290 (0x5E3290 - 0x5E3434): the __index-chain resolver of the
// gettable family.  Resolves the {value,type} pair (args 7-8, the interned
// __index name) against the value (args 2-3) under key/keyType (args 4-5);
// depth (arg 9) bounds the recursion.  Type 10/9 (callable metamethod): push
// the 6-word frame {name, nameType, value, type, key, keyType} onto the value
// stack (growing 3 slots via KoreReallocValueStack when sp+24 exceeds the
// limit), invoke it (KoreInvokeValue(Size, 2, 1, code)) and return the
// resulting pair, popping the frame.  Otherwise walk the __index chain,
// panicking "loop in gettable" (0x01AE1658) at depth 0: type 5 looks the name
// up in the closure's string table and, on a miss, follows the closure's
// __index field at +0; type 12 the registry (KoreLookupStringRegistry) and
// the struct's __index field at +8; any other type tail-calls the name
// resolver KoreTableGetGeneric (sub_5E45E0).  A followed name is interned
// (KoreLookupInternedString(name, 1) -> the {value,type} qword) and the chain
// recurses with the NEW pair as the resolver pair (the metamethod of the next
// link receives the previous link as its object); a null or uninterned follow
// returns the zero nil pair (qword_4_1DBCFA0 = g_dword_1DBCFE0/E4).
// [NOT byte-identical] placement-dependent (the relative E8 calls) and refs
// the high-VA "loop in gettable" string.
static __int64 KoreGettableString(int Size, int value, int v9, int key, int keyType, int code, int meta, int metaType, int depth)
{
    const unsigned __int64 NILPAIR = ((unsigned __int64)(unsigned int)g_dword_1DBCFE4 << 32) | (unsigned int)g_dword_1DBCFE0;
    int *S = (int *)Size;
    if (metaType == 10 || metaType == 9)
    {
        if (S[7] + 24 > (unsigned)S[9]) KoreReallocValueStack((int)(S + 1), Size, 3);
        int *t = (int *)S[7];
        t[0] = meta; t[1] = metaType; t[2] = value; t[3] = v9; t[4] = key; t[5] = keyType;
        S[7] = (int)(t + 6);
        KoreInvokeValue(Size, 2, 1, code);
        int top = S[7];
        int r = *(int *)(top - 8);
        S[7] = top - 8;
        return (unsigned __int64)(unsigned int)*(int *)(top - 4) << 32 | (unsigned int)r;
    }
    if (depth == 0)
    {
        KoreTablePanic(Size, "loop in gettable");
    }
    int newDepth = depth - 1;
    if (metaType == 5)
    {
        int out[2] = {0, 0};
        KoreLookupStringTable(meta, (int)out, key, keyType);
        if (out[1] != 0) return (unsigned __int64)(unsigned int)out[1] << 32 | (unsigned int)out[0];
        int next = *(int *)meta;        // closure __index slot at +0
        if (next != 0) { __int64 s = KoreLookupInternedString(Size, next, 1); if ((int)(s >> 32) != 0) return KoreGettableString(Size, meta, metaType, key, keyType, code, (int)s, (int)(s >> 32), newDepth); }
        return NILPAIR;
    }
    if (metaType == 12)
    {
        int out[2] = {0, 0};
        KoreLookupStringRegistry((int)meta, (int)out, Size, key, keyType);
        if (out[1] != 0) return (unsigned __int64)(unsigned int)out[1] << 32 | (unsigned int)out[0];
        int next = *(int *)(meta + 8);  // struct __index slot at +8
        if (next != 0) { __int64 s = KoreLookupInternedString(Size, next, 1); if ((int)(s >> 32) != 0) return KoreGettableString(Size, meta, metaType, key, keyType, code, (int)s, (int)(s >> 32), newDepth); }
        return NILPAIR;
    }
    // any other resolver type: the name resolver tail call
    return KoreTableGetGeneric(Size, meta, metaType, key, keyType, code, newDepth);
}

// ---- sub_5E45E0 (0x5E45E0 - 0x5E4700): the gettable name resolver with the
// __index tail call (the 7-arg sibling of KoreGettableByName sub_5E4420, used
// by the VM's opcode 0x43/0x44 default arms and by KoreGettableString's
// default arm).  Resolves the lookup "name" for a value of a given type:
// types 5/7/12 read the name from the value's own fields (+0x00/+0x04/
// +0x08); any other type looks the type's name up in the global string table
// (base = *vmcore, key at base + 8*type + 372, the string table at base +
// 204, hash 4) and ORs the low bit into the name when the resolved type word
// is not 5.  Panics "attempt to index a nil value" (0x01AE1620) when the name
// is 0, interns it (KoreLookupInternedString(name, 1) -> the {value,type}
// qword; panics "error in gettable_event" (0x01AE1640) when the type word is
// 0), and tail-calls KoreGettableString with the interned pair (the value /
// type / key / keyType / code pass through unchanged).  cdecl, 7 args.
// [NOT byte-identical] placement-dependent (the relative E8 calls) and refs
// the two high-VA panic-format strings.
static __int64 KoreTableGetGeneric(int Size, int value, int type, int key, int keyType, int code, int depth)
{
    int name;
    if (type == 5)       name = *(int *)value;
    else if (type == 7)  name = *(int *)(value + 4);
    else if (type == 12) name = *(int *)(value + 8);
    else
    {
        int base = *(int *)Size;
        int out[2] = {0, 0};
        (void)KoreLookupStringTable(*(int *)(base + 204), (int)out, *(int *)(base + 8 * type + 372), 4);
        name = 0;
        if (out[1] != 0)
        {
            if (out[1] != 5)
                out[0] |= 1;
            name = out[0];
        }
    }
    if (name == 0)
        KoreTablePanic(Size, "attempt to index a nil value");
    __int64 r = KoreLookupInternedString(Size, name, 1);
    if ((int)(r >> 32) == 0)
        KoreTablePanic(Size, "error in gettable_event");
    return KoreGettableString(Size, value, type, key, keyType, code, (int)r, (int)(r >> 32), depth);
}

// ---- sub_5E4500 (0x5E4500 - 0x5E4563): KoreTableGetClosure -- the closure
// (type-5) arm of the gettable family.  Reads the closure's __index name
// field at +0; a null name yields the zero nil pair (qword_4_1DBCFA0 =
// g_dword_1DBCFE0/E4).  Otherwise the name is interned
// (KoreLookupInternedString(vmcore, name, 1) -> the {value, type} qword) and,
// when the intern resolves, the chain resolver KoreGettableString continues
// with the interned pair as the resolver pair (value / type / key / keyType /
// code / depth pass through unchanged); an uninterned name returns the zero
// nil pair.  cdecl, 7 args.  Called by the VM's opcode 0x43 miss path and by
// KoreBuiltinStringOp (sub_5E4EE0).  [NOT byte-identical] placement-dependent
// (the relative E8 calls) and refs the high-VA nil-pair global (0x01DBCFA0).
static __int64 KoreTableGetClosure(int vmcore, int value, int type, int key, int keyType, int code, int depth)
{
    const unsigned __int64 NILPAIR = ((unsigned __int64)(unsigned int)g_dword_1DBCFE4 << 32) | (unsigned int)g_dword_1DBCFE0;
    int name = *(int *)value;                    // the closure __index name slot at +0
    if (name == 0)
        return NILPAIR;
    __int64 r = KoreLookupInternedString(vmcore, name, 1);
    if ((int)(r >> 32) != 0)
        return KoreGettableString(vmcore, value, type, key, keyType, code, (int)r, (int)(r >> 32), depth);
    return NILPAIR;
}

// ---- sub_5E4570 (0x5E4570 - 0x5E45D4): KoreTableGetStruct -- the struct
// (type-12) twin of KoreTableGetClosure: identical body except the __index
// name is read from the struct's +8 field instead of +0.  [NOT
// byte-identical] for the same reasons.
static __int64 KoreTableGetStruct(int vmcore, int value, int type, int key, int keyType, int code, int depth)
{
    const unsigned __int64 NILPAIR = ((unsigned __int64)(unsigned int)g_dword_1DBCFE4 << 32) | (unsigned int)g_dword_1DBCFE0;
    int name = *(int *)(value + 8);              // the struct __index name slot at +8
    if (name == 0)
        return NILPAIR;
    __int64 r = KoreLookupInternedString(vmcore, name, 1);
    if ((int)(r >> 32) != 0)
        return KoreGettableString(vmcore, value, type, key, keyType, code, (int)r, (int)(r >> 32), depth);
    return NILPAIR;
}

// ---- sub_5E9AA0: the Kore bytecode interpreter (the main dispatch loop).
// Faithful C reimplementation of the ~80-case dispatcher.  [NOT byte-identical]
// Instruction word layout: bits 25-31 = opcode, bits 0-7 = dest register,
// bits 8-16 = operand A (9-bit), bits 17-25 = operand B (9-bit).  A 9-bit
// operand < 0x100 is a local register (base + 8*op); otherwise a global
// (globals + 8*(op & 0xFF)).
static int KoreRunCode(int table, int code, int arg2)
{
    int *Size = (int *)table;
    int v4 = Size[8];                                     // local-variable base
    int v421 = *(int *)(v4 - 8);                          // frame object
    int v387 = *(int *)(v421 + 12);                       // global-variable table
    int v425 = 0, v424 = 0;                               // value-stack pointers
    int v417 = g_dword_1DBCFE0, v418 = g_dword_1DBCFE4;   // working value (nil)
    int a2 = code;                                        // current code pointer
    int a3 = arg2;                                        // frame count
    char *v374 = (char *)a2;
    int v375 = 0, v388 = 0, v7 = 0;

#define KORE_RES9(op) ((int)((op) < 0x100 ? (v4 + 8 * (int)(op)) : (v387 + 8 * (int)((op) & 0xFF))))

    for (;;)
    {
        unsigned int v5 = *(unsigned int *)v374;
        v374 += 4;
        v375 = (unsigned char)v5;
        v388 = 8 * (unsigned char)v5;
        v7 = v4 + v388;

        switch (v5 >> 25)
        {
        case 0:
        {
            unsigned int opB = (v5 >> 17) & 0x1FF;
            v417 = *(int *)(v4 + 8 * opB);
            v418 = *(int *)(v4 + 8 * opB + 4);
            break; // -> LABEL_6
        }
        case 1:
            v417 = *(int *)v7;
            v418 = *(int *)(v7 + 4);
            goto lbl_338;
        case 2:
            goto lbl_285;
        case 3:
            goto lbl_274;
        case 4:
        case 5:
        {
            int opB = (v5 >> 17) & 0x1FF;
            int *pB = (int *)KORE_RES9(opB);
            int *opA = (int *)KORE_RES9((v5 >> 8) & 0x1FF);
            int a = pB[0], ta = pB[1], b = opA[0], tb = opA[1];
            int r = 0;
            if (ta == tb)
            {
                r = KoreValueEq(ta, a, b);
                if (r == 0 && ta >= 5)
                {
                    int out[2] = { a, ta };
                    __int64 mm = KoreLookupMetamethod(table, (int)out, b, 13);
                    if ((int)(mm >> 32) != 0)
                    {
                        if (Size[7] + 24 > (unsigned)Size[9])
                            KoreReallocValueStack((int)(Size + 1), table, 3);
                        int *t = (int *)Size[7];
                        t[1] = (int)(mm >> 32);
                        t[0] = (int)mm;
                        t[4] = b; t[2] = a;
                        t[3] = ta; t[5] = tb;
                        Size[7] = (int)(t + 6);
                        KoreInvokeValue(table, 2, 1, (int)v374);
                        int top = Size[7];
                        r = *(int *)(top - 8);
                        v4 = Size[8];
                        Size[7] = top - 8;
                    }
                }
            }
            if (r == v375) goto lbl_334;
            goto lbl_335;
        }
        case 6:
        {
            int *tbl = *(int **)(v421 + 4);
            int opA = (v5 >> 8) & 0x1FFFF;
            int *p = (int *)(v387 + 8 * opA);
            int key = p[0], kt = p[1];
            int out[2];
            KoreLookupStringTable((int)tbl, (int)out, key, kt);
            if (out[1] != 0)
            {
                v417 = out[0]; v418 = out[1];
            }
            else
            {
                __int64 q = KoreIndexOp(table, key, kt, p[0], p[1], (int)v374, 32);
                v417 = (int)q; v418 = (int)(q >> 32);
            }
            goto lbl_16;
        }
        case 7:
        {
            unsigned int opB = (v5 >> 17) & 0x1FF;
            v417 = *(int *)(v4 + 8 * opB);
            v418 = *(int *)(v4 + 8 * opB + 4);
            *(int *)v7 = v417;
            *(int *)(v7 + 4) = v418;
            break;
        }
        case 8:
        {
            unsigned int opB = (v5 >> 17) & 0x1FF;
            int *pB = (int *)(v4 + 8 * opB);
            int *pA = (int *)KORE_RES9((v5 >> 8) & 0x1FF);
            int a = pB[0], ta = pB[1], k = pA[0], kt = pA[1];
            __int64 q;
            if (ta == 5)
            {
                int out[2];
                int rr = KoreLookupStringTable(a, (int)out, k, kt);
                if (out[1] != 0) q = *(__int64 *)out;
                else q = KoreIndexOp(table, a, ta, k, kt, (int)v374, 32);
                (void)rr;
            }
            else if (ta == 12)
            {
                int out[2];
                KoreLookupStringRegistry(a, (int)out, table, k, kt);
                if (out[1] != 0) q = *(__int64 *)out;
                else q = KoreIndexOp(table, a, ta, k, kt, (int)v374, 32);
            }
            else
            {
                q = KoreIndexOp(table, a, ta, k, kt, (int)v374, 32);
            }
lbl_15:
            v4 = Size[8];
            *(int *)(v388 + v4) = (int)q;
            *(int *)(v388 + v4 + 4) = (int)(q >> 32);
            break;
        }
        case 9:
        {
            if (*(unsigned char *)(v421 + 8) != 0)
                KoreReleaseAllocRecords(table, v4);
            int count = (unsigned char)(v5 >> 17) - 1;
            if (a3 > 0)
            {
                int *fr = (int *)Size[3];
                --a3;
                int nLoc = *(int *)(fr + 12);
                if ((int)(Size[7] - v7) >> 3 < (unsigned)count)
                    count = (int)(Size[7] - v7) >> 3;
                int v381 = count;
                if ((unsigned)count >= (unsigned)nLoc)
                    v381 = nLoc;
                int v170 = *(short *)(fr + 10);
                int v171 = Size[8] - (8 * v170 + 8);
                int v172 = v381;
                if (v381 != 0)
                {
                    int *d = (int *)(Size[8] - (8 * v170 + 8));
                    int off = v7 - v171;
                    while (v172 != 0)
                    {
                        *d = *(int *)((char *)d + off);
                        d[1] = *(int *)((char *)d + off + 4);
                        d += 2; --v172;
                    }
                }
                v4 = *(int *)fr;
                int v175 = *(int *)(v4 - 8);
                int v176;
                if (nLoc == -1)
                    v176 = v171 + 8 * v381;
                else
                {
                    v176 = v4 + 8 * (*(short *)(fr + 10) + *(unsigned char *)(v175 + 9));
                    for (int i = v171 + 8 * v381; i < v176; i += 8)
                        *(int *)(i + 4) = 0;
                }
                char *v178 = *(char **)(fr + 4);
                Size[8] = v4;
                Size[7] = v176;
                Size[3] = (int)(fr - 4);
                v421 = v175;
                v374 = v178;
                v387 = *(int *)(v175 + 12);
                continue;
            }
            if ((unsigned char)(v5 >> 17) == 0)
                return (Size[7] - 8 * (unsigned char)v5 - v4) >> 3;
            Size[7] = v4 + 8 * (count + (unsigned char)v5);
            return count;
        }
        case 0xA:
        {
            int *pA = (int *)KORE_RES9((v5 >> 8) & 0x1FF);
            if (pA[1] != 4)
            {
                int Xa = *(int *)(v374 - 4);
                v374 -= 4;
                *(int *)v374 = (int)KoreBuildPanicWord((unsigned)Xa, 11);
                break;
            }
            int *pB = (int *)(v4 + 8 * ((v5 >> 17) & 0xFF));
            int a = pB[0], ta = pB[1], k = pA[0], kt = pA[1];
            __int64 q;
            if (ta == 5)
            {
                int out[2];
                KoreLookupStringTable(a, (int)out, k, kt);
                if (out[1] != 0)
                {
                    v4 = Size[8];
                    *(int *)(v388 + v4) = out[0];
                    *(int *)(v388 + v4 + 4) = out[1];
                    break;
                }
                q = KoreIndexOp(table, a, ta, k, kt, (int)v374, 32);
            }
            else if (ta == 12)
            {
                int out[2];
                KoreLookupStringRegistry(a, (int)out, table, k, kt);
                if (out[1] != 0)
                {
                    v4 = Size[8];
                    *(int *)(v388 + v4) = out[0];
                    *(int *)(v388 + v4 + 4) = out[1];
                    break;
                }
                q = KoreIndexOp(table, a, ta, k, kt, (int)v374, 32);
            }
            else
            {
                q = KoreIndexOp(table, a, ta, k, kt, (int)v374, 32);
            }
            v4 = Size[8];
            *(int *)(v388 + v4) = (int)q;
            *(int *)(v388 + v4 + 4) = (int)(q >> 32);
            break;
        }
        case 0xB:
        {
            int *pA = (int *)KORE_RES9((v5 >> 8) & 0x1FF);
            if (pA[1] != 3)
            {
                int Xb = *(int *)(v374 - 4);
                v374 -= 4;
                *(int *)v374 = (int)KoreBuildPanicWord((unsigned)Xb, 12);
                break;
            }
            int *pB = (int *)(v4 + 8 * ((v5 >> 17) & 0xFF));
            int a = pB[0], ta = pB[1], fkey = pA[0];
            __int64 q;
            if (ta == 5)
            {
                int out[2];
                KoreGlobalGetByFloat(a, (int)out, fkey);
                if (out[1] != 0)
                {
                    v4 = Size[8];
                    *(int *)(v388 + v4) = out[0];
                    *(int *)(v388 + v4 + 4) = out[1];
                    break;
                }
                q = KoreIndexOp(table, a, ta, fkey, 3, (int)v374, 32);
            }
            else if (ta == 12)
            {
                q = KoreIndexOp(table, a, ta, fkey, 3, (int)v374, 32);
            }
            else
            {
                q = KoreIndexOp(table, a, ta, fkey, 3, (int)v374, 32);
            }
            v4 = Size[8];
            *(int *)(v388 + v4) = (int)q;
            *(int *)(v388 + v4 + 4) = (int)(q >> 32);
            break;
        }
        case 0xC:
        {
            int *pB = (int *)(v4 + 8 * ((v5 >> 17) & 0xFF));
            int a = pB[0], ta = pB[1];
            int key = KORE_RES9((v5 >> 8) & 0x1FF);
            __int64 q;
            if (ta == 5)
            {
                int out[2];
                KoreGlobalGetValue(a, (int)out, table, key);
                if (out[1] != 0)
                {
                    v4 = Size[8];
                    *(int *)(v388 + v4) = out[0];
                    *(int *)(v388 + v4 + 4) = out[1];
                    break;
                }
                q = KoreIndexOp(table, a, ta, key, 0, (int)v374, 32);
            }
            else if (ta == 12)
            {
                int out[2];
                KoreStructFieldGet(a, (int)out, table, key);
                if (out[1] != 0)
                {
                    v4 = Size[8];
                    *(int *)(v388 + v4) = out[0];
                    *(int *)(v388 + v4 + 4) = out[1];
                    break;
                }
                q = KoreIndexOp(table, a, ta, key, 0, (int)v374, 32);
            }
            else
            {
                q = KoreIndexOp(table, a, ta, key, 0, (int)v374, 32);
            }
            v4 = Size[8];
            *(int *)(v388 + v4) = (int)q;
            *(int *)(v388 + v4 + 4) = (int)(q >> 32);
            break;
        }
        case 0xD:
            *(int *)v7 = (unsigned char)(v5 >> 17);
            *(int *)(v7 + 4) = 1;
            a2 = (int)(v374 + 4 * (unsigned char)v5);
            v374 = (char *)a2;
            break;
        case 0xE:
        {
            int v404 = (unsigned char)v5;
            if (v404 == 2 && *(int *)(v7 + 4) == 10)
            {
                // The value is the "iterate globals" C closure: *(v7+0) points at the
                // closure object whose first word is the function pointer (sub_5E4CB0).
                if (*(int *)(*(int *)v7) == (int)KoreIterGlobals)
                {
                    int idx = (int)*(float *)(v7 + 16) + 1;
                    __int64 outq;
                    if (*(int *)(v7 + 12) == 5)
                    {
                        // type 5: read the dense row straight off the closure's +0x08 table object.
                        outq = KoreGlobalGetByInt(table, *(int *)(v7 + 8), idx);
                    }
                    else
                    {
                        // otherwise go through the closure's +0x08 object's +0x0C row base.
                        int o[2] = { 0, 0 };
                        KoreGlobalGetByIntIndirect(*(int *)(v7 + 8), o, table, idx);
                        outq = ((unsigned __int64)(unsigned int)o[1] << 32) | (unsigned int)o[0];
                    }
                    *(int *)(v7 + 0x20) = (int)outq;
                    *(int *)(v7 + 0x24) = (int)(outq >> 32);
                    if ((int)(outq >> 32) == 0)
                    {
                        // nil result: reset the iterator state block.
                        *(int *)(v7 + 0x14) = 0;
                        *(int *)(v7 + 0x18) = *(int *)(v7 + 16);
                        *(int *)(v7 + 0x1C) = 0;
                    }
                    else
                    {
                        // non-nil: advance the float iterator by 1.0.
                        *(int *)(v7 + 0x1C) = *(int *)(v7 + 0x14);
                        *(float *)(v7 + 16) = *(float *)(v7 + 16) + 1.0f;
                        *(int *)(v7 + 0x18) = *(int *)(v7 + 16);
                    }
                }
            }
            break;
        }
        case 0xF:
            v417 = *(int *)v7;
            v418 = *(int *)(v7 + 4);
            goto lbl_208;
        case 0x10:
        case 0x11:
        {
            int *pB = (int *)KORE_RES9((v5 >> 17) & 0x1FF);
            if (pB[1] != 4)
            {
                int Xc = *(int *)(v374 - 4);
                v374 -= 4;
                *(int *)v374 = (int)KoreBuildPanicWord((unsigned)Xc, 18);
                break;
            }
            int pA = KORE_RES9((v5 >> 8) & 0x1FF);
            int key = pB[0];
            int a = *(int *)v7, ta = *(int *)(v7 + 4);
            if (ta == 5)
            {
                int *obj = (int *)a;
                if (obj[0] == 0) { KoreGlobalSet(table, key, (int)pA); v4 = Size[8]; break; }
            }
            else if (ta == 12)
            {
                int *obj = (int *)a;
                if (obj[2] == 0) { KoreStructSet(table, key, (int)pA); v4 = Size[8]; break; }
            }
            KoreGlobalSetValue(table, a, ta, key, (int)pA, (int)v374, 32);
            v4 = Size[8];
            break;
        }
        case 0x12:
        case 0x13:
        {
            int *pB = (int *)KORE_RES9((v5 >> 17) & 0x1FF);
            if (*(int *)(pB + 4) != 3)
            {
                int Xd = *(int *)(v374 - 4);
                v374 -= 4;
                *(int *)v374 = (int)KoreBuildPanicWord((unsigned)Xd, 20);
                break;
            }
            int pA = KORE_RES9((v5 >> 8) & 0x1FF);
            float fkey = *(float *)pB;
            int a = *(int *)v7, ta = *(int *)(v7 + 4);
            int *obj = (int *)a;
            if (ta == 5)
            {
                if (obj[0] == 0) { KoreGlobalSetFieldVal(table, a, ta, *(int *)&fkey, (int)pA, (int)v374, 32); v4 = Size[8]; break; }
            }
            else if (ta == 12)
            {
                if (obj[2] == 0) { KoreStructSetFloat(a, table, fkey, (int)pB); v4 = Size[8]; break; }
            }
            KoreGlobalSetFieldVal(table, a, ta, *(int *)&fkey, (int)pA, (int)v374, 32);
            v4 = Size[8];
            break;
        }
        case 0x14:
        case 0x15:
        {
            int pB = KORE_RES9((v5 >> 17) & 0x1FF);
            int pA = KORE_RES9((v5 >> 8) & 0x1FF);
            int ta = *(int *)(v7 + 4);
            int a = *(int *)v7;
            int *obj = (int *)a;
            if (ta != 5)
            {
                if (ta == 12 && obj[2] == 0)
                {
                    KoreStructSetField(table, pB, (int)pA);
                    v4 = Size[8];
                    break;
                }
                goto lbl_262;
            }
            if (obj[0] != 0)
                goto lbl_262;
            KoreTableSet((int)obj, table, pB, pA);
            if (*(int *)(*Size + 60) == 1)
                KoreDebugMarkDirty(*Size + 44, (int)pA);
            v4 = Size[8];
            break;
        }
        case 0x16:
            goto lbl_517;
        case 0x17:
            goto lbl_506;
        case 0x18:
            goto lbl_497;
        case 0x19:
        {
            int opA = (v5 >> 8) & 0x1FFFF;
            *(int *)v7 = *(int *)(v387 + 8 * opA);
            *(int *)(v7 + 4) = *(int *)(v387 + 8 * opA + 4);
            break;
        }
        case 0x1A:
        {
            int end = v4 + 8 * ((v5 >> 17) & 0xFF);
            for (int i = v7; i <= end; i += 8)
                *(int *)(i + 4) = 0;
            break;
        }
        case 0x1B:
        {
            int *tbl = *(int **)v7;
            int opA = (v5 >> 8) & 0x1FFFF;
            int gval = *(int *)(v387 + 8 * opA);
            if (*(int *)tbl != 0)
                KoreGlobalSetValue(table, *(int *)tbl, 5, gval, (int)(v4 + v388), (int)v374, 32);
            else
                KoreGlobalSet(table, gval, (int)(v4 + v388));
            v4 = Size[8];
            break;
        }
        case 0x1C:
            goto lbl_413;
        case 0x1D:
            goto lbl_265;
        case 0x1E:
            if (*(int *)(v7 + 4) == 9)
                goto lbl_285;
            if (*(int *)(v7 + 4) == 10)
                goto lbl_274;
            goto lbl_265;
        case 0x1F:
            if (*(int *)(v7 + 4) == 9)
                goto lbl_517;
            if (*(int *)(v7 + 4) == 10)
                goto lbl_506;
            goto lbl_497;
        case 0x20:
        {
            int *up = *(int **)(v421 + 4 * ((v5 >> 17) & 0xFF) + 20);
            int *src = *(int **)(up + 8);
            *(int *)v7 = *(int *)src;
            *(int *)(v7 + 4) = *(int *)(src + 4);
            v417 = *(int *)src;
            v418 = *(int *)(src + 4);
            break;
        }
        case 0x21:
            v417 = *(int *)v7;
            v418 = *(int *)(v7 + 4);
            goto lbl_347;
        case 0x22:
        case 0x23:
        {
            int *pB = (int *)KORE_RES9((v5 >> 17) & 0x1FF);
            int *pA = (int *)KORE_RES9((v5 >> 8) & 0x1FF);
            if (pA[1] == 3 && pB[1] == 3)
            {
                *(int *)(v7 + 4) = 3;
                *(float *)v7 = *(float *)pB + *(float *)pA;
                break;
            }
            __int64 q = KoreArithOp(table, *(float *)pB, pB[1], *(float *)pA, pA[1], (int)v374, 0);
            goto lbl_131;
        }
        case 0x24:
        case 0x25:
        {
            int *pB = (int *)KORE_RES9((v5 >> 17) & 0x1FF);
            int *pA = (int *)KORE_RES9((v5 >> 8) & 0x1FF);
            if (pB[1] == 3 && pA[1] == 3)
            {
                *(int *)(v7 + 4) = 3;
                *(float *)v7 = *(float *)pB - *(float *)pA;
                break;
            }
            __int64 q = KoreArithOp(table, *(float *)pB, pB[1], *(float *)pA, pA[1], (int)v374, 1);
            goto lbl_131;
        }
        case 0x26:
        case 0x27:
        {
            int *pB = (int *)KORE_RES9((v5 >> 17) & 0x1FF);
            int *pA = (int *)KORE_RES9((v5 >> 8) & 0x1FF);
            if (pB[1] == 3 && pA[1] == 3)
            {
                *(int *)(v7 + 4) = 3;
                *(float *)v7 = *(float *)pB * *(float *)pA;
                break;
            }
            __int64 q = KoreArithOp(table, *(float *)pB, pB[1], *(float *)pA, pA[1], (int)v374, 2);
            goto lbl_131;
        }
        case 0x28:
        case 0x29:
        {
            int *pB = (int *)KORE_RES9((v5 >> 17) & 0x1FF);
            int *pA = (int *)KORE_RES9((v5 >> 8) & 0x1FF);
            if (pB[1] == 3 && pA[1] == 3)
            {
                *(int *)(v7 + 4) = 3;
                *(float *)v7 = *(float *)pB / *(float *)pA;
                break;
            }
            __int64 q = KoreArithOp(table, *(float *)pB, pB[1], *(float *)pA, pA[1], (int)v374, 3);
            goto lbl_131;
        }
        case 0x2A:
        case 0x2B:
        {
            int *pB = (int *)KORE_RES9((v5 >> 17) & 0x1FF);
            int *pA = (int *)KORE_RES9((v5 >> 8) & 0x1FF);
            if (pB[1] == 3 && pA[1] == 3)
            {
                float fa = *(float *)pB, fb = *(float *)pA;
                float f = fa / fb;
                *(int *)(v7 + 4) = 3;
                *(float *)v7 = fa - (float)(long long)(long long)floor(f) * fb;
                break;
            }
            __int64 q = KoreArithOp(table, *(float *)pB, pB[1], *(float *)pA, pA[1], (int)v374, 4);
            goto lbl_131;
        }
        case 0x2C:
        case 0x2D:
        {
            int *pB = (int *)KORE_RES9((v5 >> 17) & 0x1FF);
            int *pA = (int *)KORE_RES9((v5 >> 8) & 0x1FF);
            if (pB[1] == 3 && pA[1] == 3)
            {
                *(int *)(v7 + 4) = 3;
                *(float *)v7 = (float)pow((double)*(float *)pB, (double)*(float *)pA);
                break;
            }
            __int64 q = KoreArithOp(table, *(float *)pB, pB[1], *(float *)pA, pA[1], (int)v374, 5);
            goto lbl_131;
        }
        case 0x2E:
        {
            int n, rows;
            if ((v5 & 0xF800) != 0)
                rows = (((v5 >> 11) & 7) + 8) * (1 << (((v5 >> 14) & 7) - 1));
            else
                rows = (v5 >> 11) & 7;
            if (((v5 >> 17) & 0xF8) != 0)
                n = ((((v5 >> 17) & 7)) + 8) * (1 << (((unsigned char)(v5 >> 17) >> 3) - 1));
            else
                n = (v5 >> 17) & 7;
            int *ht = (int *)KoreAllocHashTable(table, n, rows);
            v4 = Size[8];
            *(int *)(v388 + v4) = (int)ht;
            *(int *)(v388 + v4 + 4) = 5;
            v417 = (int)ht;
            v418 = 5;
            break;
        }
        case 0x2F:
        {
            int *p = (int *)(v4 + 8 * ((v5 >> 17) & 0xFF));
            if (*(int *)(p + 4) == 3)
            {
                *(int *)(v7 + 4) = 3;
                *(float *)v7 = -*(float *)p;
                break;
            }
            __int64 q = KoreArithOp(table, *(float *)p, p[1], *(float *)p, p[1], (int)v374, 6);
lbl_131:
            v4 = Size[8];
            *(int *)(v388 + v4) = (int)q;
            *(int *)(v388 + v4 + 4) = (int)(q >> 32);
            break;
        }
        case 0x30:
        {
            unsigned int opB = (v5 >> 17) & 0xFF;
            int *p = (int *)(v4 + 8 * opB);
            v417 = *(int *)p;
            v418 = *(int *)(p + 4);
            goto lbl_474;
        }
        case 0x31:
        {
            int off = 8 * ((v5 >> 17) & 0xFF);
            int *p = (int *)(off + v4);
            int type = *(int *)(p + 4);
            if (type == 5)
            {
                int fa = KoreFindFirstFreeAlloc(*(int *)p);
                double d = (double)fa;
                if (fa < 0) d += 4294967300.0;
                *(float *)v7 = (float)d;
                *(int *)(v7 + 4) = 3;
            }
            else if (type == 12)
            {
                int *obj = (int *)*(int *)p;
                int *t = obj ? (int *)obj[3] : 0;
                int fa = t ? KoreFindFirstFreeAlloc((int)t) : 0;
                *(float *)v7 = (float)(double)fa;
                *(int *)(v7 + 4) = 3;
            }
            else if (type == 4)
            {
                unsigned int h = *(unsigned int *)*(int *)p & 0x3FFFFFFF;
                *(int *)(v7 + 4) = 3;
                *(float *)v7 = (float)h;
            }
            else
            {
                if (Size[7] + 24 > (unsigned)Size[9])
                    KoreReallocValueStack((int)(Size + 1), table, 3);
                int *slot = (int *)(off + Size[8]);
                __int64 pair = KoreLookupOperatorName(table, (int)slot, 10, "#");
                int *t = (int *)Size[7];
                int v0 = *(int *)slot, v1 = *(int *)(slot + 4);
                t[1] = (int)(pair >> 32);
                t[0] = (int)pair;
                t[2] = v0;
                t[3] = v1;
                Size[7] = (int)(t + 4);
                KoreInvokeValue(table, 1, 1, (int)v374);
                int top = Size[7];
                v4 = Size[8];
                Size[7] = top - 8;
                *(int *)(v388 + v4) = *(int *)(top - 8);
                *(int *)(v388 + v4 + 4) = *(int *)(top - 4);
            }
            break;
        }
        case 0x32:
        case 0x33:
        {
            int opB = (v5 >> 17) & 0x1FF;
            int *pB = (int *)(KORE_RES9(opB));
            int opA = (v5 >> 8) & 0x1FF;
            int *pA = (int *)(KORE_RES9(opA));
            int va = pA[0], ta = pA[1], vb = pB[0], tb = pB[1];
            int v193 = 0;
            if (tb != ta || (tb != 3 && tb != 4))
            {
                int pairA[2] = {va, ta}, pairB[2] = {vb, tb};
                __int64 mm = KoreCompareMetamethod(table, (int)pairA, (int)pairB, 14);
                if ((int)(mm >> 32) == 0)
                    KoreTablePanic(table, "operator %s is not supported for %s %s %s", "<", g_KoreTypeNames[tb & 0xF], "<", g_KoreTypeNames[ta & 0xF]);
                if (Size[7] + 24 > (unsigned)Size[9]) KoreReallocValueStack((int)(Size + 1), table, 3);
                int *t = (int *)Size[7];
                t[0] = (int)mm; t[1] = (int)(mm >> 32); t[2] = va; t[3] = ta; t[4] = vb; t[5] = tb;
                Size[7] = (int)(t + 6);
                KoreInvokeValue(table, 2, 1, (int)v374);
                int top = Size[7];
                v193 = (*(int *)(top - 8) == v375);
                v4 = Size[8]; Size[7] = top - 8;
            }
            else if (tb == 3)
                v193 = ((double)va <= (double)vb) ? (v375 == 0) : (v375 == 1);
            else
                v193 = (KoreStringCompare(vb, va) < 0) == v375;
            if (v193 == 0) v374 = (char *)(v374 + 4 * (((*v374) >> 8) & 0x1FFFF) - 262136);
            else v374 += 4;
            continue;
        }
        case 0x34:
        case 0x35:
        {
            int opB = (v5 >> 17) & 0x1FF;
            int *pB = (int *)(KORE_RES9(opB));
            int opA = (v5 >> 8) & 0x1FF;
            int *pA = (int *)(KORE_RES9(opA));
            int va = pA[0], ta = pA[1], vb = pB[0], tb = pB[1];
            int v259 = 0, v260 = 0;
            if (tb == 3 && ta == 3)
                v259 = (double)va >= (double)vb;
            else if (tb == 4 && ta == 4)
                v260 = (KoreStringCompare(vb, va) <= 0) == v375;
            else
            {
                int pairA[2] = {va, ta}, pairB[2] = {vb, tb};
                __int64 mm = KoreCompareMetamethod(table, (int)pairA, (int)pairB, 12);
                if ((int)(mm >> 32) != 0)
                {
                    if (Size[7] + 24 > (unsigned)Size[9]) KoreReallocValueStack((int)(Size + 1), table, 3);
                    int *t = (int *)Size[7];
                    t[0] = (int)mm; t[1] = (int)(mm >> 32); t[2] = va; t[3] = ta; t[4] = vb; t[5] = tb;
                    Size[7] = (int)(t + 6);
                    KoreInvokeValue(table, 2, 1, (int)v374);
                    int top = Size[7];
                    v260 = (*(int *)(top - 8) == v375);
                    v4 = Size[8]; Size[7] = top - 8;
                }
                else
                {
                    mm = KoreRequireMetamethod2(table, (int)pairA, (int)pairB, 12, ">");
                    if (Size[7] + 24 > (unsigned)Size[9]) KoreReallocValueStack((int)(Size + 1), table, 3);
                    int *t = (int *)Size[7];
                    t[0] = (int)mm; t[1] = (int)(mm >> 32); t[2] = va; t[3] = ta; t[4] = vb; t[5] = tb;
                    Size[7] = (int)(t + 6);
                    KoreInvokeValue(table, 2, 1, (int)v374);
                    int top = Size[7];
                    v260 = (*(int *)(top - 8) == 0);
                    v4 = Size[8]; Size[7] = top - 8;
                }
            }
            v260 = v259 == v375;
            if (v260) v374 = (char *)(v374 + 4 * (((*v374) >> 8) & 0x1FFFF) - 262136);
            else v374 += 4;
            continue;
        }
        case 0x36:
            v4 = KoreConcatSlots(table, v4, (int)v374, (unsigned char)v5, (unsigned char)(v5 >> 17), (unsigned char)(v5 >> 8));
            continue;
        case 0x37:
        {
            int *p = (int *)(v4 + 8 * ((v5 >> 17) & 0xFF));
            int flag = (unsigned char)(v5 >> 8);
            int nonzero = p[1] != 0 && (p[1] != 1 || p[0] != 0);
            if (nonzero != flag) { v374 += 4; continue; }
            *(int *)v7 = p[0];
            *(int *)(v7 + 4) = p[1];
            goto lbl_334;
        }
        case 0x38:
        {
            int *b = (int *)v7;
            float cur = 0.0f, step = 0.0f, lim = 0.0f, tmpf = 0.0f;
            int ok = 0;
            if (*(int *)(b + 4) == 3) { cur = *(float *)b; ok = 1; }
            else if (*(int *)(b + 4) == 4) { ok = KoreFloatFromString((int)b, *(int *)b[0] & 0x3FFFFFFF, (int)&tmpf) != 0; if (ok) cur = tmpf; }
            if (!ok) { KoreTablePanic(table, "number expected for loop variables"); continue; }
            if (*(int *)(b + 12) == 3) { lim = *(float *)(b + 8); ok = 1; }
            else if (*(int *)(b + 12) == 4) { ok = KoreFloatFromString((int)(b + 8), *(int *)b[8] & 0x3FFFFFFF, (int)&tmpf) != 0; if (ok) lim = tmpf; }
            if (!ok) { KoreTablePanic(table, "number expected for loop variables"); continue; }
            if (*(int *)(b + 20) == 3) { step = *(float *)(b + 16); ok = 1; }
            else if (*(int *)(b + 20) == 4) { ok = KoreFloatFromString((int)(b + 16), *(int *)b[16] & 0x3FFFFFFF, (int)&tmpf) != 0; if (ok) step = tmpf; }
            if (!ok) { KoreTablePanic(table, "number expected for loop variables"); continue; }
            float n = (lim - cur) / step;
            if (n < 0.0f || n > 1073741800.0f) n = -1.0f;
            *(int *)(b + 12) = 2;
            *(float *)(b + 16) = step;
            *(int *)(b + 8) = (int)n + 1;
            *(int *)(b + 20) = 3;
            *(float *)b = cur - step;
            *(int *)(b + 4) = 3;
            *(int *)(b + 28) = 3;
            *(float *)(b + 24) = cur;
            v374 = (char *)(v374 + 4 * (((v5 >> 8) & 0x1FFFF)) - 262140);
            continue;
        }
        case 0x39:
        {
            int *b = (int *)v7;
            if (*(int *)(b + 8) <= 0) continue;
            float nv = *(float *)(b + 16) + *(float *)b;
            *(int *)(b + 8) = *(int *)(b + 8) - 1;
            *(float *)b = nv;
            *(int *)(b + 4) = 3;
            *(float *)(b + 24) = nv;
            *(int *)(b + 28) = 3;
            v374 = (char *)(v374 + 4 * (((v5 >> 8) & 0x1FFFF)) - 262140);
            continue;
        }
        case 0x3A:
        {
            int *obj = *(int **)v7;
            int count = (unsigned char)(v5 >> 17);
            int idx = (v5 >> 8) & 0x1FF;
            int *tbl;
            if (*(int *)(v7 + 4) == 5) tbl = *(int **)v7;
            else { tbl = (int *)KoreEnsureBackingTable((int)obj, table, 0, 0, 0); }
            if (idx == 0) { idx = *(int *)v374; v374 += 4; }
            int base = 50 * idx - 50;
            if (count == 0)
            {
                int n = (int)(Size[7] - v7 - 8) >> 3;
                if (base + n > (unsigned)tbl[4]) { KoreResizeHashTable((int)tbl, table, base + n, tbl[1] + 1); }
                v4 = Size[8]; v7 = v388 + v4;
            }
            KoreCopyTableRows((int)tbl, table, base + 1, base + (count == 0 ? (int)(Size[7] - v7 - 8) >> 3 : count), v7 + 8);
            break;
        }
        case 0x3B:
            KoreReleaseAllocRecords(table, v4 + v388);
            continue;
        case 0x3C:
        {
            int reg = *(int *)(v421 + 24);
            int proto = *(int *)(reg + 4 * ((v5 >> 8) & 0x1FFFF));
            // create the closure's upvalue table from the prototype, then store a type-9 closure
            (void)KoreCreateUpvalueTable(table, table, proto, 0, 0);
            v4 = Size[8];
            *(int *)(v388 + v4) = proto;
            *(int *)(v388 + v4 + 4) = 9;
            break;
        }
        case 0x3D:
        {
            int n = (unsigned char)(v5 >> 17) - 1;
            int frameN = *(__int16 *)(Size[3] + 10);
            int v352, v407;
            if (frameN >= n) { v352 = n; v407 = n; } else { v352 = frameN; v407 = frameN; }
            int v353 = (int)(Size[7] - 8 * v352 - v7) >> 3;
            if (v353 > 0 && Size[7] + 8 * v353 > (unsigned)Size[9]) { KoreReallocValueStack((int)(Size + 1), table, v353); v4 = Size[8]; v7 = v388 + v4; }
            int *src = (int *)(v4 - 8 * frameN - 8);
            int cnt = v352;
            if (v352 != 0)
            {
                int *dst = (int *)v7;
                while (cnt != 0) { dst[0] = src[0]; dst[1] = src[1]; src += 2; dst += 2; --cnt; }
            }
            int total = (unsigned char)(v5 >> 17);
            if (v352 < total)
            {
                int *z = (int *)(v7 + 8 * v352 + 4);
                int zc = total - v352;
                while (zc != 0) { z[0] = 0; z[1] = 0; z += 2; --zc; }
            }
            if (total == 0) Size[7] = v7 + 8 * v352;
            (void)v407;
            break;
        }
        case 0x3E:
            goto lbl_518;
        case 0x3F:
            goto lbl_286;
        case 0x40:
            goto lbl_347;
        case 0x41:
            goto lbl_338;   // jump-if-true on the working value (v417/v418)
        case 0x42:
        {
            int v302 = v418;
            int v303 = (v302 != 0 && (v302 != 1 || v417 != 0));
            *(int *)(v7 + 4) = 1;
            *(int *)v7 = !v303;
            continue;
        }
        case 0x43:
        {
            int key = *(int *)(v387 + 8 * (unsigned char)(v5 >> 8));
            int kt = *(int *)(v387 + 8 * (unsigned char)(v5 >> 8) + 4);
            __int64 r;
            if (v418 == 5)
            {
                int out[2] = {0, 0};
                (void)KoreLookupStringTable(v417, (int)out, key, kt);
                if (out[1] != 0) { v417 = out[0]; v418 = out[1]; goto lbl_16; }
                r = KoreTableGetClosure(table, v417, 5, key, kt, (int)v374, 32);   // sub_5E4500
            }
            else if (v418 == 12)
            {
                int out[2] = {0, 0};
                KoreLookupStringRegistry((int)v417, (int)out, table, key, kt);
                if (out[1] != 0) { v417 = out[0]; v418 = out[1]; goto lbl_16; }
                r = KoreTableGetStruct(table, v417, 12, key, kt, (int)v374, 32);   // sub_5E4570
            }
            else
                r = KoreTableGetGeneric(table, v417, v418, key, kt, (int)v374, 32); // sub_5E45E0
            v417 = (int)r; v418 = (int)(r >> 32);
            goto lbl_16;
        }
        case 0x44:
        {
            int v128 = v417, v129 = v418;
            int v130 = (v5 >> 8) & 0x1FF;
            int v131 = (v130 < 0x100) ? (v4 + 8 * v130) : (v387 + 8 * (unsigned char)v5);
            int v132 = *(int *)(v387 + 8 * (unsigned char)(v5 >> 17));
            if (v129 == 12 && *(int *)(v128 + 8) == 0)
            {
                KoreStructSet(table, v131, v132);
                v4 = Size[8];
                continue;
            }
            // closure / table: plain set-by-key (the __newindex metatable path is omitted here)
            KoreGlobalSet(table, v128, v132);
            v4 = Size[8];
            (void)v131;
            continue;
        }
        case 0x45:
        {
            int v287 = *(int *)v374;
            v374 += 4;
            int v288 = ((v5 & 0xF800) != 0) ? (((unsigned char)v5 & 7) + 8) * (1 << (((unsigned char)v5 >> 3) - 1)) : ((unsigned char)v5 & 7);
            int v289 = (((v5 >> 17) & 0xF8) != 0) ? (((unsigned char)(v5 >> 17) & 7) + 8) * (1 << (((unsigned char)(v5 >> 17) >> 3) - 1)) : ((v5 >> 17) & 7);
            int proto = *(int *)(*(int *)(*Size + 212) + 4 * (unsigned __int16)(v287 >> 8) - 4);
            int v290 = KoreMakeStructInstance(table, proto, 0, 0);
            v4 = Size[8];
            *(int *)(v388 + v4) = v290;
            *(int *)(v388 + v4 + 4) = 12;
            continue;
        }
        case 0x47:
        {
            if (*(int *)(v7 + 4) == 0) KoreTablePanic(table, "attempt to index a nil value");
            *(unsigned char *)((unsigned char)v5 & 3 + 4 * ((unsigned char)v5 & 0xFC) + *(int *)v7) = 0;
            continue;
        }
        case 0x48:
        {
            if (*(int *)(v7 + 4) == 0) KoreTablePanic(table, "attempt to index a nil value");
            int v127 = (v5 >> 8) & 0x1FF;
            int dst = (v127 < 0x100) ? (v4 + 8 * v127) : (v387 + 8 * (unsigned char)v5);
            KoreSetInstanceField(*(int *)v7, table, v5 >> 17, dst);
            continue;
        }
        case 0x49:
        {
            if (*(int *)(v7 + 4) == 0) KoreTablePanic(table, "attempt to index a nil value");
            int v119 = (v5 >> 8) & 0x1FF;
            int dst = (v119 < 0x100) ? (v4 + 8 * v119) : (v387 + 8 * (unsigned char)v5);
            int v121 = *(int *)v7;
            int v123 = *(int *)v374 >> 8;
            v374 += 4;
            int v125 = v5 >> 17;
            int v126 = v123 & 0x1FFFF;
            if (*(int *)(dst + 4) == 0 || *(int *)(dst + 4) == v126)
                KoreSetInstanceField(v121, table, (unsigned char)v125, dst);
            else
                KoreTypeCheckFail2(table, 16 * (unsigned char)((v125 & 3) + 3 * ((unsigned char)v125 >> 2) - 1) + *(int *)(v121 + 4) + 24, dst, "Type check failed on assigning to slot '%s' of structure '%s':");
            continue;
        }
        case 0x4A:
        {
            if (*(int *)(v7 + 4) == 0) KoreTablePanic(table, "attempt to index a nil value");
            int *v113 = (int *)(v4 + 8 * (unsigned char)v5);
            int v115 = *(int *)v374;
            v374 += 4;
            int v117 = v5 >> 17;
            int v118 = v115 >> 8;
            if (v113[1] == 0 || (v113[1] == 12 && *(__int16 *)(*(int *)(*v113 + 4) + 16) == (unsigned char)v118))
                KoreSetInstanceField(*(int *)v7, table, (unsigned char)v117, (int)v113);
            else
                KoreTypeCheckFail(table, 12, *(int *)(*(int *)(*Size + 212) + 4 * *(unsigned __int16 *)(16 * (unsigned char)((v117 & 3) + 3 * ((unsigned char)v117 >> 2) - 1) + *(int *)(*(int *)v7 + 4) + 28) - 4), (int)v113, "Type check failed on assigning to slot '%s' of structure '%s':");
            continue;
        }
        case 0x4C:
        {
            int v15 = *(int *)(v7 + 4);
            int v16 = (v5 >> 8) & 0x1FFFF;
            if (v15 != 0 && v15 != v16) KoreTypeCheckFail(table, v16, 0, v4 + v388, "Type check failed:");
            continue;
        }
        case 0x4D:
        {
            int v17 = *(int *)(v7 + 4);
            int v18 = *(int *)(*(int *)(*Size + 212) + 4 * (unsigned __int16)(v5 >> 8) - 4);
            if (v17 != 0 && (v17 != 12 || *(int *)(*(int *)v7 + 4) != v18)) KoreTypeCheckFail(table, 12, v18, v4 + v388, "Type check failed:");
            continue;
        }
        case 0x4E:
        {
            int *v19 = (int *)(v4 + 8 * (unsigned char)(v5 >> 17));
            if (v19[1] == 0) KoreTablePanic(table, "attempt to index a nil value");
            int v20 = *v19;
            *(int *)(v7 + 4) = *(unsigned char *)(v20 + ((unsigned char)v5 & 3) + 4 * ((unsigned char)v5 & 0xFC));
            *(int *)v7 = *(int *)(v20 + 4 * (unsigned char)v5);
            continue;
        }
        case 0x50:
        {
            int *v21 = (int *)(v4 + 8 * (unsigned char)(v5 >> 17));
            if (v21[1] == 0) KoreTablePanic(table, "attempt to index a nil value");
            int v22 = *v21;
            *(int *)(v7 + 8) = *v21;
            *(int *)(v7 + 12) = v21[1];
            *(int *)(v7 + 4) = *(unsigned char *)(v22 + ((unsigned char)v5 & 3) + 4 * ((unsigned char)v5 & 0xFC));
            *(int *)v7 = *(int *)(v22 + 4 * (unsigned char)v5);
            continue;
        }
        default:
            break;
        }
        (void)v425; (void)v424;
        continue;

// ---- shared label bodies (LABEL_x) -------------------------------------
lbl_413:
        a2 = (int)(v374 + 4 * ((v5 >> 8) & 0x1FFFF) - 262140);
        continue;
lbl_338:
    {
        int v205 = (unsigned char)v5;
        int v206 = (v418 != 0 && (v418 != 1 || v417 != 0));
        if (v206 == v205) goto lbl_334;
        goto lbl_335;
    }
lbl_285:
lbl_265:
    {
        int type = *(int *)(v7 + 4);
        if (type == 10 || type == 9)
        {
            int Xe = *(int *)(v374 - 4);
            v374 -= 4;
            *(int *)v374 = (int)KoreBuildPanicWord((unsigned)Xe, 30);
            continue;
        }
        int sp = ((v5 >> 17) & 0xFF) ? v7 + 8 * ((v5 >> 17) & 0xFF) : Size[7];
        int norm = KoreNormalizeValue(table, v4 + v388, sp);
        v4 = Size[8];
        v7 = v388 + v4;
        v425 = norm;
        int nt = *(int *)(v388 + v4 + 4);
        if (nt != 9)
        {
            if (nt != 10)
            {
                KoreTablePanic(table, "function expected instead of %s", g_KoreTypeNames[nt & 0xF]);
                continue;
            }
            goto lbl_274;
        }
        goto lbl_286;
    }
lbl_274:
    {
        if (*(int *)(v7 + 4) != 10)
        {
            int Xf = *(int *)(v374 - 4);
            v374 -= 4;
            *(int *)v374 = (int)KoreBuildPanicWord((unsigned)Xf, 29);
            continue;
        }
        int nret = (unsigned char)v5 - 1;
        int opB = (v5 >> 17) & 0xFF;
        int sp = v425 ? v425 : (opB ? v7 + 8 * opB : Size[7]);
        if (v425) v425 = 0;
        int *obj = (int *)*(int *)v7;
        KorePushCFrame((int)(Size + 1), table, nret, v7, sp, (int)v374);
        int (*fnc)(size_t) = *(int (**)(size_t))*obj;
        if (++Size[17] > 128)
            KoreTablePanic(table, "C stack overflow: too many (%d) nested C function calls.\n", 128);
        int res = fnc((size_t)Size);
        --Size[17];
        if (res < 0)
            return res;
        goto lbl_284;
    }
lbl_286:
    {
        if (v418 != 9)
        {
            int Xg = *(int *)(v374 - 4);
            v374 -= 4;
            *(int *)v374 = (int)KoreBuildPanicWord((unsigned)Xg, 3);
            continue;
        }
        int opB = (v5 >> 17) & 0xFF;
        int nret = (unsigned char)v5 - 1;
        int sp = v425 ? v425 : (opB ? v7 + 8 * opB : Size[7]);
        if (v425) v425 = 0;
        int *cl = (int *)*(int *)v7;
        ++a3;
        v421 = *(int *)v7;
        int base = KorePushClosureFrame((int)(Size + 1), table, nret, v7, sp, (int)v374);
        a2 = (int)*(char **)(cl + 16);
        v387 = *(int *)(cl + 12);
        v4 = base;
        v374 = (char *)a2;
        continue;
    }
lbl_284:
    v4 = KorePopCFrameRet((int)Size, 0);
    continue;
lbl_497:
    {
        int type = *(int *)(v7 + 4);
        if (type == 9 || type == 10)
        {
            int Xh = *(int *)(v374 - 4);
            v374 -= 4;
            *(int *)v374 = (int)KoreBuildPanicWord((unsigned)Xh, 31);
            continue;
        }
        int opB = (v5 >> 17) & 0xFF;
        int sp = opB ? v7 + 8 * opB : Size[7];
        int norm = KoreNormalizeValue(table, v4 + v388, sp);
        v4 = Size[8];
        v424 = norm;
        v7 = v388 + v4;
        int nt = *(int *)(v388 + v4 + 4);
        if (nt == 9)
        {
lbl_517:
            v417 = *(int *)v7;
            v418 = *(int *)(v7 + 4);
lbl_518:
            if (v418 == 9)
            {
                int ob = (v5 >> 17) & 0xFF;
                int rpos = v424 ? v424 : (ob ? v7 + 8 * ob : Size[7]);
                if (v424) v424 = 0;
                if (*(unsigned char *)(v421 + 8) != 0)
                    KoreReleaseAllocRecords(table, v4);
                int *cl = (int *)*(int *)v7;
                v421 = *(int *)v7;
                KoreReturnFromClosure((int)(Size + 1), table, v7, rpos);
                a2 = (int)*(char **)(cl + 16);
                v387 = *(int *)(cl + 12);
                v4 = Size[8];
                v374 = (char *)a2;
                continue;
            }
            else
            {
                int Xj = *(int *)(v374 - 4);
                v374 -= 4;
                *(int *)v374 = (int)KoreBuildPanicWord((unsigned)Xj, 23);
                continue;
            }
        }
        else if (nt == 10)
        {
lbl_506:
            if (*(int *)(v7 + 4) == 10)
            {
                int ob = (v5 >> 17) & 0xFF;
                int rpos = v424 ? v424 : (ob ? v7 + 8 * ob : Size[7]);
                if (v424) v424 = 0;
                int *obj = (int *)*(int *)v7;
                KorePushCFrame((int)(Size + 1), (int)Size, -1, v7, rpos, (int)v374);
                int (*fnc)(size_t) = *(int (**)(size_t))*obj;
                if (++Size[17] > 128)
                    KoreTablePanic(table, "C stack overflow: too many (%d) nested C function calls.\n", 128);
                int res = fnc((size_t)Size);
                --Size[17];
                if (res < 0)
                    return res;
                goto lbl_284;
            }
            else
            {
                int Xi = *(int *)(v374 - 4);
                v374 -= 4;
                *(int *)v374 = (int)KoreBuildPanicWord((unsigned)Xi, 24);
                continue;
            }
        }
        else
        {
            KoreTablePanic(table, "function expected instead of %s", g_KoreTypeNames[nt & 0xF]);
            continue;
        }
    }
lbl_208:
    {
        int pA = KORE_RES9((v5 >> 8) & 0x1FF);
        int gval = *(int *)(v387 + 8 * ((v5 >> 17) & 0xFF));
        int ta = v418, a = v417;
        int *obj = (int *)a;
        if (ta == 5)
        {
            if (obj[0] == 0) { KoreGlobalSet(table, gval, (int)pA); v4 = Size[8]; continue; }
        }
        else if (ta == 12)
        {
            if (obj[2] == 0) { KoreStructSet(table, gval, (int)pA); v4 = Size[8]; continue; }
        }
        KoreGlobalSetValue(table, a, ta, gval, (int)pA, (int)v374, 32);
lbl_218:
        v4 = Size[8];
        continue;
    }
lbl_474:
    {
        int v303 = (v418 != 0 && (v418 != 1 || v417 != 0));
        *(int *)(v7 + 4) = 1;
        *(int *)v7 = !v303;
        continue;
    }
lbl_347:
lbl_16:
    {
        v4 = Size[8];
        *(int *)(v388 + v4) = v417;
        *(int *)(v388 + v4 + 4) = v418;
        continue;
    }
lbl_262:
    {
        KoreGlobalSetField(table, *(int *)v7, *(int *)(v7 + 4), KORE_RES9((v5 >> 17) & 0x1FF), KORE_RES9((v5 >> 8) & 0x1FF), (int)v374, 32);
        v4 = Size[8];
        continue;
    }
lbl_334:
    v374 = (char *)&v374[4 * ((*(unsigned int *)v374 >> 8) & 0x1FFFF) - 262136];
    continue;
lbl_335:
        v374 += 4;
        continue;
    }
}
// ---- sub_5EC770: invoke the value at the caller's position.  argCount is the
// number of arguments (the callee sits argCount pairs below the top), retPos is
// the expected return-slot count, valIdx the caller's value index.  For a
// closure (type 9) it pushes a closure frame and runs the code; for a C
// function (type 10) it pushes a C frame and calls it; otherwise it resolves
// the value via a metatable __call lookup and, if still not callable, panics.
static int KoreInvokeValue(int table, int argCount, int retPos, int valIdx)
{
    int *tv = (int *)table;
    int obj = table + 4;
    int top = tv[0x1C / 4];
    if (retPos > 0 && top + retPos * 8 > tv[0x24 / 4])
        KoreReallocValueStack(obj, table, retPos);
    int *v = (int *)(top - 8 * (argCount + 1));
    int type = v[1];
    if (type == 9)
    {
        int *closure = (int *)v[0];
        int base = KorePushClosureFrame(obj, table, retPos, (int)v, top, valIdx);
        int n = KoreRunCode(table, closure[0x10 / 4], 0);
        int *frame = (int *)tv[0x0C / 4];
        int rpos = n;
        int cap = (int)((top - base) >> 3);
        if (rpos > cap)
            rpos = cap;
        if (rpos > frame[3])
            rpos = frame[3];
        int upcount = *(unsigned short *)(frame + 2);
        int *dstBase = (int *)(tv[0x20 / 4] - 8 * upcount - 8);
        int *dst = dstBase;
        int *src = (int *)(tv[0x1C / 4] - n * 8);
        for (int i = 0; i < rpos; ++i)
        {
            dst[0] = src[0];
            dst[1] = src[1];
            dst += 2;
            src += 2;
        }
        if (rpos < frame[3] && frame[3] != -1)
        {
            int *z = dstBase + 2 * rpos + 1;
            int *ze = dstBase + 2 * frame[3] + 1;
            while (z < ze)
            {
                *z = 0;
                z += 2;
            }
        }
        tv[0x20 / 4] = frame[0];
        if (frame[3] == -1)
            tv[0x1C / 4] = (int)(dstBase - 2);
        else
            tv[0x1C / 4] = (int)(dstBase + 2 * frame[3]);
        tv[0x0C / 4] = (int)frame - 16;
        return 0;
    }
    if (type == 10)
    {
        int *slot = (int *)(tv[0x28 / 4] + 8 * valIdx);
        int *func = (int *)slot[0];
        int newTop = tv[0x1C / 4];
        int base = KorePushCFrame(obj, table, retPos, (int)v, newTop, valIdx);
        int *slot2 = (int *)(tv[0x28 / 4] + 8 * valIdx);
        int *func2 = (int *)slot2[0];
        int depth = tv[0x44 / 4] + 1;
        tv[0x44 / 4] = depth;
        if (depth > 0x80)
            KoreTablePanic(table, "C stack overflow: too many (%d) nested C function calls.\n", depth);
        int rv = ((int (*)(int))func2)(table);
        tv[0x44 / 4] = depth - 1;
        return KorePopCFrame(obj, table, rv);
    }
    // Not callable: resolve via a metatable __call lookup (may change the type).
    top = KoreNormalizeValue(table, (int)v, top);
    int *tv2 = (int *)table;
    int *v2 = (int *)(tv2[0x28 / 4] + 8 * valIdx);
    type = v2[1];
    if (type == 9)
        return KoreInvokeValue(table, argCount, retPos, valIdx);
    if (type == 10)
        return KoreInvokeValue(table, argCount, retPos, valIdx);
    int *g = (int *)(*(int *)table);
    const char *name = (const char *)g[type];
    KoreTablePanic(table, "Attempt to call a %s value", name);
    return 0;
}

// ---- sub_5EC960 (KoreHashTableInsert): the setjmp/longjmp-guarded call
// handler.  Installs a jmp buffer at table+0x40, dispatches the call via
// KoreInvokeValue, and on a panic longjmps back here to unwind the call/return
// bookkeeping (restoring the C depth, array end and base, releasing any
// pending allocation records, and dropping the arguments off the value stack).
// Returns 0 on the normal path; on a panic it returns the panic code, or -300
// if the guarded "call the resolved __call method" re-raise itself panicked.
int KoreHashTableInsert(int table, int a2, int a3, int a4)
{
    int *tv = (int *)table;
    int start = tv[0x28 / 4];
    int var8 = (tv[0x20 / 4] - start) >> 3;      // base-start in qwords
    int varC = (tv[0x1C / 4] - start) >> 3;      // top-start in qwords
    int var10 = tv[0x44 / 4];                    // C-call depth
    int var14 = (tv[0x0C / 4] - tv[0x04 / 4]) >> 4; // array count
    int jmpBuf[17];                              // setjmp context + chain link at [16]
    jmpBuf[16] = tv[0x40 / 4];                   // next-in-chain (old jmp buffer)
    tv[0x40 / 4] = (int)jmpBuf;                  // install
    int r = setjmp(jmpBuf);
    if (r == 0)
    {
        int rv = KoreInvokeValue(table, a2, a3, 0);
        tv[0x40 / 4] = jmpBuf[16];               // restore the old jmp buffer
        return rv;
    }
    // A panic longjmped back in (table+0x40 already points at the old buffer).
    if (a4 != 0)
    {
        int off;
        if (a4 >= 0)
            off = var8 - 1;
        else
            off = varC;
        int *src = (int *)(start + 8 * (off + a4));
        int *tp = (int *)tv[0x1C / 4];
        tp[0] = src[0];
        tp[1] = src[1];
        tv[0x1C / 4] = (int)tp + 8;
        KoreRotateValueStackTop(table, -2);
        jmpBuf[16] = tv[0x40 / 4];               // re-link the chain
        tv[0x40 / 4] = (int)jmpBuf;              // reinstall for the guarded re-raise
        if (setjmp(jmpBuf) == 0)
        {
            int rv2 = KoreInvokeValue(table, 1, 1, 0);
            tv[0x40 / 4] = jmpBuf[16];
            (void)rv2;
        }
        else
        {
            r = -300;
        }
    }
    // Unwind the call/return bookkeeping.
    tv[0x44 / 4] = var10;
    int arg;
    if (var14 == -1)
        arg = start;
    else
        arg = tv[0x04 / 4] + var14 * 16;
    KoreReleaseAllocRecords(table, arg);
    tv[0x0C / 4] = tv[0x04 / 4] + var14 * 16;
    tv[0x20 / 4] = start + var8 * 8;
    int newTop = start + 8 * (varC - a2) - 8;
    tv[0x1C / 4] = newTop;
    int *src2 = (int *)(tv[0x1C / 4] - 8);
    int *dst2 = (int *)newTop;
    dst2[0] = src2[0];
    dst2[1] = src2[1];
    tv[0x1C / 4] = newTop + 8;
    return r;
}




// sub_5ED860 (0x5ED860 - 0x5ED90E) -- KoreReleaseAllocNode: the per-node
// step of the allocation-list free (thiscall on the list + retn 8: stack
// args are the node, then the vm-core object vmcore = list+0x04). Look up
// the node's interned string (node+0x04 is the string id):
// (name, size) = KoreLookupInternedString(vmcore, id, 0x0F); when size != 0,
// lazily create the list's record table (KoreAllocRecordTable on list+0x08
// when null), swap the vm-core's table context into the record table
// (KoreSwapTableContext), append the {name, size, node, 7} 16-byte entry at
// the vm-core's entry cursor (+0x1C, advanced by 16), and insert it into the
// hash table (KoreHashTableInsert, the list+0x30 re-entrancy flag set for
// the duration). A non-zero insert result truncates the entry array: zero
// the second word of each 8-byte pair from the new cursor to +0x20 and set
// the cursor to +0x20. Swap the context back; returns the name word (the
// original returns the lookup qword; both callers ignore it).
// [NOT byte-identical] placement-dependent (relative calls to the helpers).
static int KoreReleaseAllocNode(int list, int node, int vmcore)
{
    int id = *(int *)(node + 4);
    if (id == 0)
        return 0;
    unsigned __int64 r = KoreLookupInternedString(vmcore, id, 0x0F);
    int name = (int)r;
    int size = (int)(r >> 32);
    if (size == 0)
        return name;
    if (*(int *)(list + 8) == 0)
        KoreAllocRecordTable(list);
    int table = *(int *)(list + 8);
    KoreSwapTableContext(table, vmcore);
    int *ent = (int *)*(int *)(vmcore + 0x1C);
    ent[0] = name;
    ent[1] = size;
    ent[2] = node;
    ent[3] = 7;
    *(int *)(vmcore + 0x1C) = (int)(ent + 4);
    *(int *)(list + 0x30) = 1;
    int r2 = KoreHashTableInsert(vmcore, 1, 0, 0);
    *(int *)(list + 0x30) = 0;
    if (r2 != 0)
    {
        int *cur = (int *)*(int *)(vmcore + 0x1C);
        int end = *(int *)(vmcore + 0x20);
        for (;;)
        {
            if ((int)cur >= end)
                break;
            cur[1] = 0;
            cur += 2;
        }
        *(int *)(vmcore + 0x1C) = end;
    }
    KoreSwapTableContext(table, vmcore);
    return name;
}

// sub_5ED910 (0x5ED910 - 0x5ED97E) -- KoreFreeAllocList: free the VM's
// memory-allocation list (thiscall on the VM's +0x2C list object, which is
// {+0x00 state flag, +0x04 vm-core object P, +0x08 record-table ptr,
// +0x0C heap object}). Set the state flag to -1, then walk P's
// allocation-node freelist (head at *(P+0)+0xE0; a node is {+0x04 string
// id, +0x08 next, +0x0C size}, with the block flag word at node-4): release
// the node's interned
// string record (KoreReleaseAllocNode), then dealloc the node's block
// through the list's heap object — decrement the used-byte counter
// (heap+0x04) by size + 20 and call heap+0x0C(heap+0x10, node-4, size+20,
// 0) (the 4 bytes before the node are the block header). Zero the freelist
// head (P+0xE0) and the record-table pointer (list+0x08); returns P (the
// original's return value, ignored by both callers).
// [NOT byte-identical] placement-dependent (the relative call to
// KoreReleaseAllocNode).
static int KoreFreeAllocList(int list)
{
    int vmcore = *(int *)(list + 4);
    *(int *)list = -1;
    int node = *(int *)(((int *)vmcore)[0] + 0xE0);
    while (node != 0)
    {
        KoreReleaseAllocNode(list, node, vmcore);
        int next = *(int *)(node + 8);
        int heap = *(int *)(list + 0xC);
        int bytes = *(int *)(node + 0xC) + 20;
        *(int *)(heap + 4) -= bytes;
        int fn = *(int *)(heap + 0xC);
        int ctx = *(int *)(heap + 0x10);
        ((void (*)(int, int, int, int))fn)(ctx, node - 4, bytes, 0);
        node = next;
    }
    *(int *)(((int *)vmcore)[0] + 0xE0) = 0;
    *(int *)(list + 8) = 0;
    return vmcore;
}
// sub_5DA690 (0x5DA690 - 0x5DA6D2) -- KoreFinalizeVM: the VM finalise step
// (thiscall + retn 4 in the original: this = the VM's +0xBC alloc-table bucket
// sub-object, arg 1 = the module wrapper). Walk the bucket table's count
// (mask + 1) slots from cursor 0; a slot holds a node pointer, and when the
// node's first word (flags/id) is >= 0 the slot is dropped + rehashed through
// KoreRehashAllocNode (which also decrements the sub-object's node count and
// re-inserts out-of-order neighbours), whose returned cursor continues the
// walk; empty or negative-key slots just advance. A mask of -1 (0xFFFFFFFF,
// the table never built) returns 0 without walking. Returns the final cursor
// (ignored by its sole caller). [NOT byte-identical] a thiscall + retn 4
// hybrid in the original (declared object-first here) and placement-dependent
// (the relative call to KoreRehashAllocNode).
static int KoreFinalizeVM(int obj, int wrapper)
{
    int *sub = (int *)obj;                    // the bucket sub-object (thiscall this)
    int *B   = (int *)sub[0];                 // the bucket array
    unsigned int mask = (unsigned int)sub[2];
    unsigned int count = mask + 1u;
    unsigned int i = 0;
    if (sub[2] != -1)
        do
        {
            int node = B[mask & i];
            if (node != 0 && *(int *)node >= 0)
                i = (unsigned int)KoreRehashAllocNode(obj, wrapper, (int)i);
            else
                ++i;
        } while (i < count);
    return (int)i;
}
// sub_5DA150 (0x5DA150 - 0x5DA1C0) -- KoreDetachHeap: detach the VM's own
// heap (the VM object, obj, is itself the heap manager). Free the two
// pending-allocation node lists headed by obj+0x1C and obj+0x24: each head
// word's low 2 bits hold state (the walk masks the node pointers with ~3),
// and each node's next word (node+4, likewise masked) is captured BEFORE
// KoreDeallocAllocNode is called, so the walk survives the block release.
// The low-2-bit state is folded back into both head words, the +0x28 slot
// is zeroed, and the 3-word heap-dealloc context {obj+0x0C (the dealloc
// fn), obj+0x10 (its ctx), obj+0x14} is pulled out into the 3-DWORD out
// buffer (heap), which is also the return value. The sole caller
// (DestroyLuaModuleBody) then frees the 1032-byte VM block through that
// pulled-out fn / ctx: fn(ctx, vm, 0x408, 0). [NOT byte-identical] a
// thiscall + retn 4 hybrid in the original (the VM object in ECX, the out
// pointer on the stack; declared object-first here) and placement-dependent
// (the relative calls to KoreDeallocAllocNode sub_5D5B20).
static int *KoreDetachHeap(int obj, int heap)
{
    int *o = (int *)obj;
    int *h = (int *)heap;
    int node = o[0x1C / 4] & ~3;
    while (node != 0)
    {
        int next = *(int *)(node + 4) & ~3;
        (void)KoreDeallocAllocNode(obj, node);
        node = next;
    }
    node = o[0x24 / 4] & ~3;
    while (node != 0)
    {
        int next = *(int *)(node + 4) & ~3;
        (void)KoreDeallocAllocNode(obj, node);
        node = next;
    }
    o[0x1C / 4] &= 3;
    o[0x24 / 4] &= 3;
    h[0] = o[3];
    h[1] = o[4];
    h[2] = o[5];
    o[0x28 / 4] = 0;
    return h;
}

// sub_5EDFE0 (0x5EDFE0 - 0x5EE03C) -- DestroyLuaModuleBody: the Lua module's
// (KoreVM's) release.  [NOT byte-identical] placement-dependent (relative
// calls to the four VM-teardown helpers above).
//
//  void DestroyLuaModuleBody(int luaModule)
//
//  luaModule is the 1032-byte block; *luaModule is the VM object it hosts.
//  (In the real binary *luaModule is always the valid VM object; the stub
//  CreateLuaModule leaves the block zeroed, so the guard below keeps that
//  path a no-op instead of writing to address 0x29C.)
static void DestroyLuaModuleBody(int luaModule)
{
    int *mod = (int *)luaModule;
    int *vm  = (int *)mod[0];
    if (vm == 0)
        return;
    int heap[3];                                        // the original's sub esp, 0Ch frame
    vm[0x29C / 4] = -1;                                 // mark the VM released
    KoreDumpVMStats((int)mod);                          // sub_5DEB70(mod)
    KoreFreeAllocList((int)(vm + 0x2C / 4));            // sub_5ED910 (thiscall vm+0x2C)
    KoreFinalizeVM((int)(vm + 0xBC / 4), luaModule);    // sub_5DA690 (thiscall vm+0xBC, a1)
    (void)KoreDetachHeap((int)vm, (int)heap);           // sub_5DA150 (thiscall vm, &heap)
    ((void (*)(int, int, int, int))heap[0])(heap[1], (int)vm, 0x408, 0); // free the 1032-byte block
}

void DestroyLuaModule(int luaModule)
{
    DestroyLuaModuleBody(luaModule);   // the original's 5-byte `jmp sub_5EDFE0`
}

// CNetLuaEventManagerListReset (0x6AA2C0 - 0x6AA2EC) -- clear the net
// manager's +0x1C sub-object's internal list (sub_6AB810 + list reset);
// implemented in netinit.cpp, declared in netinit.h.

// CNetManagerSlot1C (0x6A6900 - 0x6A6904) -- thiscall getter of the
// CNetManager's +0x1C sub-object (the same stub as the gamethread.cpp
// copy; GetNetManager is canonical in netinit.h).
static void *CNetManagerSlot1C(void *obj) { return *(void **)((char *)obj + 0x1C); }

// NTools base-class helpers (module-private copies of the gamethread.cpp
// statics, the same pattern as netinit.cpp's CNetBaseClassDtor):
// CBaseClassNonCopyableCtor (0x18984D0) / CBaseClassDtor (0x18984C0).
// [NOT byte-identical] each -- they store the base-class vtable at its
// original high VA, not present in this build.
static void *g_NToolsCBaseClassNonCopyableVtable[1] = { 0 };
static void *g_NToolsCBaseClassVtable[1]             = { 0 };
static void *CBaseClassNonCopyableCtor(void *obj)
{ *(void **)obj = g_NToolsCBaseClassNonCopyableVtable; return obj; }
static void CBaseClassDtor(void *obj)
{ *(void **)obj = g_NToolsCBaseClassVtable; }

// HandleMapEmptyInit (defined further down, before the CEntityScriptHandleManager
// ctor) -- the shared "empty handle-map" owner-wrapper ctor (the sub_708370 /
// sub_6ECEC0 family, 28-byte element here).
static void *HandleMapEmptyInit(void *obj, unsigned int elemSize);

// sub_6F7F60 (0x6F7F60 - 0x6F844A) -- CLuaManagerImplCtor: the 708-byte
// (0x2C4) CLuaManager implementation object.
// [NOT byte-identical] placement-dependent (relative calls to LHAlloc /
// InitSharedSlot / HandleMapEmptyInit / ScriptHandleTableCtor / the slot
// writer) and it refs the high-VA NLuaConsole vtable; the script-handle
// table is a documented VM-internal stub (see below).
//
//  void *CLuaManagerImplCtor(void *obj, void *luaModule, void *sortedMap, void *manager)
//
//  thiscall (the impl in ECX) + `retn 0Ch`: the impl is built in the
//  LHAlloc(708) block the CLuaManagerCtor handed it.  The three stack args
//  are (luaModule, sortedMap, manager):
//    +0  the Lua module (a2)
//    +4  the back-pointer to the CLuaManager (a4)
//  Then the script-table cluster, in disasm order:
//    - 6 owner-wrappers (LHAlloc(4), each storing the slot's address):
//      this+2 (+0x08) / this+9 (+0x24) / this+16 (+0x40) / this+23 (+0x5C)
//      / this+45 (+0xB4) / this+51 (+0xCC)
//    - 3 self-linked 12-byte nodes (LHAlloc(12): node[0] = node[1] = node):
//      this+7 (+0x1C) / this+14 (+0x38) / this+21 (+0x54), each with the word
//      at +0x20 / +0x3C / +0x58 zeroed
//    - one self-linked 28-byte node (LHAlloc(28)) at this+28 (+0x70), with
//      [this+29] (+0x74) = 0 and [this+32..39] / [this+42..44]
//      (+0x80/0x84/0x88/0x94/0x98/0x9C/0xA8/0xAC/0xB0) = 0
//    - [this+45] (+0xB4) owner-wrapper with [this+48..50] (+0xC0/0xC4/0xC8) = 0
//    - [this+51] (+0xCC) owner-wrapper with [this+55..57] (+0xD8/0xDC/0xE0) = 0
//    - the handle-map owner-wrapper ctor (sub_708370) at +0xE4
//    - 20 InitSharedSlot'd shared slots (+0x10C .. +0x210), each with its
//      pre-zeroed words; the +0x1E0 zero precedes the slot at +0x1E4 and the
//      +0x1DC zero follows the slot at +0x1D8
//    - 4 _ReaderWriterLock ctors (zero both words): +0x128 / +0x148 /
//      +0x198 / +0x1E8
//    - the handle-map owner-wrapper ctor (sub_6ECEC0) at +0x214
//    - words +0x23C/+0x240/+0x244/+0x250/+0x254/+0x258 = 0
//    - the 8 byte flags at +0x25C..+0x263 (0,0,1,1,1,0,0,0)
//    - words +0x264/+0x268/+0x26C/+0x270 = 0
//    - 20 words +0x274..+0x2C0 = -2 (0xFFFFFFFE)
//    - LHAlloc(152) for the script-handle table; its result is stored in
//      this+153 (+0x264)
//    - sub_18F3B20 (the script-handle table's +0x38 back-pointer writer) is
//      called with the sorted map as the stack arg (the manager is NOT used
//      here; ebp = sortedMap, the engine's +0x98 sorted map)
//    - the two high-VA function-pointer slots (0x2075EF4/0x2075EF8) are
//      installed via sub_18F2DB0 (sub_6EF380) and sub_18F2DA0 (sub_6EF390)
//  Remaining stub: the script-handle table's deep VM-internal content
//  (sub_18F5E10: the NLuaConsole CLuaPlusConsole / CLuaConsoleBase vtables,
//  the CLuaConsoleBase ctor, the "autocomplete" builtin registration, the
//  two Addend bumps, the sub_561C50 / sub_561820 / Kore* registrations) is a
//  documented no-op: the 152-byte block is zeroed and returned.  Same
//  allocation size and storage as the original, so the +0x264 slot and the
//  sub_18F3B20 back-pointer write land in bounds.  Note the [4] wild-write
//  the original performs on the LHAlloc failure path (node == 0) is
//  deliberately NOT replicated; a null node simply leaves the slots alone.
// ============================================================

// The two high-VA function-pointer slots the script-handle table's cprint
// path reads; this build never dispatches them (the table is never built
// for real), but the ctor installs the helper addresses faithfully.
static DWORD g_dword_2075EF4 = 0;   // 0x2075EF4: the pause-flag-setter slot
static DWORD g_dword_2075EF8 = 0;   // 0x2075EF8: the pause-flag-clearer slot
static BYTE  g_byte_1DC2660 = 0;     // 0x1DC2660: the 2-byte pause flag

// sub_6EF380 / sub_6EF390 -- the two 2-byte flag helpers (set / clear
// byte_1DC2660).  Stored in the g_dword_2075EF4/EF8 function-pointer slots.
static void SetPauseFlag1()
{ g_byte_1DC2660 = 1; }              // sub_6EF380
static void SetPauseFlag0()
{ g_byte_1DC2660 = 0; }              // sub_6EF390

// The 4-byte owner-wrapper helper: LHAlloc(4), *wrap = the slot address; the
// caller stores the wrapper (or null) into the impl.
static void *OwnerSlotWrapper(DWORD *slot)
{
    DWORD *wrap = (DWORD *)LHAlloc(4);
    if (wrap != 0)
        wrap[0] = (DWORD)slot;
    return wrap;
}

// The self-linked 12-byte / 28-byte node (node[0] = node[1] = node).  The
// original's -4 sentinel path (node == -4 -- never returned by LHAlloc)
// simply leaves the tail bytes unwritten; a null node leaves nothing.
static DWORD *SelfLinkedNode(unsigned int size)
{
    DWORD *node = (DWORD *)LHAlloc(size);
    if (node != 0)
    {
        node[0] = (DWORD)node;
        node[1] = (DWORD)node;
    }
    return node;
}

// The 8-byte _ReaderWriterLock ctor (zeroes both words).
static void ReaderWriterLockCtor(void *lock)
{
    DWORD *dw = (DWORD *)lock;
    dw[0] = 0;
    dw[1] = 0;
}

// sub_18F3B20 (0x18F3B20) -- the script-handle-table back-pointer writer:
// *(this + 14) = a2 (the sorted map); return a2.
static void *ScriptHandleTableSlotWriter(void *table, void *sortedMap)
{
    DWORD *t = (DWORD *)table;
    t[14] = (DWORD)sortedMap;
    return t;
}

// The placeholder vtable for the stub script-handle table (the table's
// +0 vtable slot).  Slot 0 is a callable no-op (the deleting-dtor dispatch
// in the dtor -- vt[0](table, 1) -- never dereferences an unconstructed
// table); the same pattern as the g_CEntityScriptHandleManagerVtable
// placeholder below.  The original installed the real NLuaConsole vtable
// (sub_55E0A0's deleting-dtor) here.
static void *g_ScriptHandleTableVtable[2] = { (void *)F3StubRelease, 0 };

// sub_18F5E10 (0x18F5E10) -- the 152-byte script-handle table ctor.
// [STUB] the deep VM-internal content is out of scope (see the ctor header);
// the block is zeroed (152 bytes) and returned.  Same allocation size and
// storage as the original, except the +0 vtable slot installs the
// placeholder (below) so the dtor's vt[0](table, 1) dispatch is a no-op
// call rather than a crash.
static void *ScriptHandleTableCtor(void *table, int luaModule)
{
    (void)luaModule;
    memset(table, 0, 152);
    *(void **)table = g_ScriptHandleTableVtable;   // +0: the placeholder vtable
    return table;
}

static void *CLuaManagerImplCtor(void *obj, void *luaModule, void *sortedMap, void *manager)
{
    DWORD *this8 = (DWORD *)obj;

    this8[0] = (DWORD)luaModule;                       // +0  the Lua module
    this8[1] = (DWORD)manager;                          // +4  the back-pointer

    // owner-wrapper 0x08 -> self-linked 12-byte node 0x1C + zero 0x20:
    this8[2]  = (DWORD)OwnerSlotWrapper((DWORD *)((char *)obj + 0x08));
    this8[7]  = (DWORD)SelfLinkedNode(12);              // +0x1C
    this8[8]  = 0;                                      // +0x20
    // owner-wrapper 0x24 -> self-linked 12-byte node 0x38 + zero 0x3C:
    this8[9]  = (DWORD)OwnerSlotWrapper((DWORD *)((char *)obj + 0x24));
    this8[14] = (DWORD)SelfLinkedNode(12);              // +0x38
    this8[15] = 0;                                      // +0x3C
    // owner-wrapper 0x40 -> self-linked 12-byte node 0x54 + zero 0x58:
    this8[16] = (DWORD)OwnerSlotWrapper((DWORD *)((char *)obj + 0x40));
    this8[21] = (DWORD)SelfLinkedNode(12);              // +0x54
    this8[22] = 0;                                      // +0x58
    // owner-wrapper 0x5C -> self-linked 28-byte node 0x70 + zero 0x74:
    this8[23] = (DWORD)OwnerSlotWrapper((DWORD *)((char *)obj + 0x5C));
    this8[28] = (DWORD)SelfLinkedNode(28);              // +0x70
    this8[29] = 0;                                      // +0x74

    // +0x80/0x84/0x88 = 0
    this8[32] = 0; this8[33] = 0; this8[34] = 0;
    // +0x94/0x98/0x9C = 0
    this8[37] = 0; this8[38] = 0; this8[39] = 0;
    // +0xA8/0xAC/0xB0 = 0
    this8[42] = 0; this8[43] = 0; this8[44] = 0;

    // owner-wrapper 0xB4, then +0xC0/0xC4/0xC8 = 0:
    this8[45] = (DWORD)OwnerSlotWrapper((DWORD *)((char *)obj + 0xB4));
    this8[48] = 0; this8[49] = 0; this8[50] = 0;

    // owner-wrapper 0xCC, then +0xD8/0xDC/0xE0 = 0:
    this8[51] = (DWORD)OwnerSlotWrapper((DWORD *)((char *)obj + 0xCC));
    // (It was this8[55]/[56]/[57] = +0xDC/+0xE0/+0xE4, one word high: the
    // original zeroes the *words after the wrapper it just stored*, i.e.
    // 0x6F80D3 `mov [edi],eax` (edi = esi+0CCh) then 0x6F80E1/0E4/0E7
    // `mov [edi+0Ch|10h|14h],ebx` = +0D8h/+0DCh/+0E0h.  Leaving +0D8h
    // un-initialised made CLuaManagerImplDtor's `if (this8[54]) LHFree(...)`
    // free whatever LHAlloc had left there -- the heap manager reported it as
    // c0000374 with the "freed" pointer 0x00520045, i.e. the UTF-16 text
    // "ER..".  +0E4h needs no zeroing here: HandleMapEmptyInit below writes
    // d[0] (the head node) itself.)
    this8[54] = 0; this8[55] = 0; this8[56] = 0;

    HandleMapEmptyInit((char *)obj + 0xE4, 0x1C);       // sub_708370

    // the 20 InitSharedSlot'd shared slots + their pre-zeroed words
    this8[65] = 0; this8[66] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x10C));
    this8[68] = 0; this8[69] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x118));
    this8[71] = 0; this8[72] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x124));
    ReaderWriterLockCtor((char *)obj + 0x128);
    this8[76] = 0; this8[77] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x138));
    this8[79] = 0; this8[80] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x144));
    ReaderWriterLockCtor((char *)obj + 0x148);
    this8[84] = 0; this8[85] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x158));
    this8[87] = 0; this8[88] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x164));
    this8[90] = 0; this8[91] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x170));
    this8[93] = 0; this8[94] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x17C));
    this8[96] = 0; this8[97] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x188));
    this8[99] = 0; this8[100] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x194));
    ReaderWriterLockCtor((char *)obj + 0x198);
    this8[104] = 0; this8[105] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x1A8));
    this8[107] = 0; this8[108] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x1B4));
    this8[110] = 0; this8[111] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x1C0));
    this8[113] = 0; this8[114] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x1CC));
    this8[116] = 0; this8[117] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x1D8));
    this8[119] = 0;
    this8[120] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x1E4));
    ReaderWriterLockCtor((char *)obj + 0x1E8);
    this8[124] = 0; this8[125] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x1F8));
    this8[127] = 0; this8[128] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x204));
    this8[130] = 0; this8[131] = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 0x210));

    HandleMapEmptyInit((char *)obj + 0x214, 0x1C);       // sub_6ECEC0

    // +0x23C/+0x240/+0x244/+0x250/+0x254/+0x258 = 0
    this8[143] = 0; this8[144] = 0; this8[145] = 0;
    this8[148] = 0; this8[149] = 0; this8[150] = 0;

    // the 8 byte flags at +0x25C..+0x263
    BYTE *flags = (BYTE *)obj + 0x25C;
    flags[0] = 0; flags[1] = 0; flags[2] = 1; flags[3] = 1;
    flags[4] = 1; flags[5] = 0; flags[6] = 0; flags[7] = 0;

    // +0x264/+0x268/+0x26C/+0x270 = 0
    this8[153] = 0; this8[154] = 0; this8[155] = 0; this8[156] = 0;

    // the 20 -2 words at +0x274..+0x2C0
    this8[157] = 0xFFFFFFFE; this8[158] = 0xFFFFFFFE; this8[159] = 0xFFFFFFFE;
    this8[160] = 0xFFFFFFFE; this8[161] = 0xFFFFFFFE; this8[162] = 0xFFFFFFFE;
    this8[163] = 0xFFFFFFFE; this8[164] = 0xFFFFFFFE; this8[165] = 0xFFFFFFFE;
    this8[166] = 0xFFFFFFFE; this8[167] = 0xFFFFFFFE; this8[168] = 0xFFFFFFFE;
    this8[169] = 0xFFFFFFFE; this8[170] = 0xFFFFFFFE; this8[171] = 0xFFFFFFFE;
    this8[172] = 0xFFFFFFFE; this8[173] = 0xFFFFFFFE; this8[174] = 0xFFFFFFFE;
    this8[175] = 0xFFFFFFFE; this8[176] = 0xFFFFFFFE;

    // the 152-byte script-handle table over the Lua module
    DWORD *table = (DWORD *)LHAlloc(152);
    if (table != 0)
        table = (DWORD *)ScriptHandleTableCtor(table, (int)luaModule);
    else
        table = 0;
    this8[153] = (DWORD)table;             // [this+153] = the table
    // (the original's [this+153] vtable-call check is dead here: the word was
    //  zeroed just above and never re-touched before the check, so v22 is
    //  always null and the branch never executes.)
    if (table != 0)
        ScriptHandleTableSlotWriter(table, sortedMap);   // sub_18F3B20

    // the two high-VA function-pointer slots (sub_18F2DB0 / sub_18F2DA0)
    g_dword_2075EF4 = (DWORD)&SetPauseFlag1;            // sub_6EF380
    g_dword_2075EF8 = (DWORD)&SetPauseFlag0;            // sub_6EF390

    return obj;
}

// The owner-wrapper release shared by the 20 shared-slot blocks and the
// handle-map loops (sub_707A60 / sub_706D70): when [slotWord] holds a live
// owner-wrapper block, drop its refcount; on zero, call the block's function
// at [owner + 4] with the arg at [owner + 8], and LHFree the block.  Then
// zero [slotWord].  (the original: `if (*slotWord != 0) { InterlockedDecrement(*slotWord); if (*slotWord == 0) { fn(arg); LHFree(*slotWord); } }`)
static void OwnerBlockRelease(DWORD *slotWord)
{
    DWORD *owner = (DWORD *)*slotWord;
    if (owner != 0 && InterlockedDecrement((volatile LONG *)owner) == 0)
    {
        ((void (*)(DWORD))((DWORD *)owner + 1)[0])(*((DWORD *)owner + 2));
        LHFree(owner);
    }
    *slotWord = 0;
}

// sub_6F7680 (0x6F7680 - 0x6F7F60) -- CLuaManagerImplDtor: the impl
// destructor -- zeroes +0 / +4, releases the script-handle table
// (vt[0](obj, 1)), the +0x250 / +0x23C handle maps (sub_707A60 / sub_70BE70
// + LHFree), and walks the shared-slot / lock / owner-wrapper cluster in
// reverse (the 20 InitSharedSlot'd blocks / the sub_7088A0 / sub_70A460 /
// sub_707690 / sub_7031C0 / sub_55F120 release walks / ReleaseSharedSlot /
// the SEH-block InterlockedDecrement releases), LHFree'ing every member.
//
// [NOT byte-identical] placement-dependent (relative calls to
// ReleaseSharedSlot / LHFree / InterlockedDecrement) and it refs no
// high-VA globals (the table's placeholder vtable, g_ScriptHandleTableVtable,
// is module-local).  The original is a thiscall + `retn 0`; the C++ body
// matches the original's observable behavior, not its byte stream.
//
// The handle-map destructors (sub_6EDDE0 / sub_7088A0) carry a full
// iterator-walk path for a non-empty map (std::map/set-style node
// iteration + std::out_of_range throws) that is unreachable in this build
// -- the ctor only ever creates empty 28-byte map heads and no code ever
// inserts into them.  The empty case (the only reachable case) is
// reproduced exactly: the sub_6EB2C0/sub_705710 empty-node release is a
// no-op, the v9 stack buffer is discarded, and the dtor LHFrees the wrapper
// + the 28-byte node and zeroes the two slots.  The +0x80 cluster's inner
// sub_707570 walk (the 32-byte element loop + the
// PauseDebugSharedNodeFinalize helper, gamemain-internal) is likewise
// unreachable in this build (the +0x80 slot is always null): the guard +
// LHFree + zeroing is kept and the walk is documented, not reproduced.
//
//  void CLuaManagerImplDtor(void *obj)
static void CLuaManagerImplDtor(void *obj)
{
    DWORD *this8 = (DWORD *)obj;

    this8[0] = 0;     // the Lua module
    this8[1] = 0;     // the back-pointer

    // the 152-byte script-handle table: the deleting-dtor dispatch
    // vt[0](table, 1) -- the original's vt[0] (the NLuaConsole deleting-dtor)
    // releases the table's members and frees the block; in this build the
    // placeholder slot 0 is a no-op, so LHFree(table) below performs the
    // block free directly (the block is a documented VM-internal stub with
    // no real members to release).
    DWORD *table = (DWORD *)this8[153];
    if (table != 0)
    {
        void **vtable = (void **)*(void **)table;
        if (vtable != 0 && vtable[0] != 0)
            ((void (*)(void *, int))vtable[0])(table, 1);
        LHFree(table);
    }
    this8[153] = 0;

    // +0x250: the 16-byte-element handle map (sub_707A60) + LHFree
    DWORD *mapA = (DWORD *)this8[148];
    if (mapA != 0)
    {
        DWORD *end = (DWORD *)this8[149];
        DWORD *start = mapA;
        while (start != end)
        {
            ReleaseSharedSlot((F3SharedBuffer **)((char *)start + 12));
            OwnerBlockRelease((DWORD *)((char *)start + 8));
            start[1] = 0;                     // the element's +4 word
            start = (DWORD *)((char *)start + 16);
        }
        LHFree((void *)mapA);
    }
    this8[148] = 0;
    this8[149] = 0;
    this8[150] = 0;

    // +0x23C: the 24-byte-element handle map (sub_70BE70) + LHFree
    DWORD *mapB = (DWORD *)this8[143];
    if (mapB != 0)
    {
        DWORD *end = (DWORD *)this8[144];
        DWORD *start = mapB;
        while (start != end)
        {
            DWORD *block = (DWORD *)start[3];
            if (block != 0)
                LHFree(block);
            start[3] = 0;
            start[4] = 0;
            start[5] = 0;
            start = (DWORD *)((char *)start + 24);
        }
        LHFree((void *)mapB);
    }
    this8[143] = 0;
    this8[144] = 0;
    this8[145] = 0;

    // +0x214: the 28-byte handle-map (sub_6ECEC0) -- empty-case release
    if (this8[139] != 0)
        LHFree((void *)this8[139]);       // the 28-byte node (the sub_6EB2C0 no-op)
    this8[139] = 0;
    // [+0x214] the wrapper -- original: `lea ebx,[esi+214h]` ... `mov edx,[ebx]`
    // then LHFree(edx), i.e. this[0x214] = this8[133].  (It was this8[85] =
    // +0x154, which is the owner block of the 0x158 shared slot and is
    // released again by the slot walk below -- a double free that the heap
    // manager reported as c0000374.)
    if (this8[133] != 0)
        LHFree((void *)this8[133]);       // the +0x214 wrapper
    this8[140] = 0;                // the +0x230 size slot

    // the 24 owner-block slots (disasm order: 0x210 .. 0x10C) -- 20 carry a
    // shared buffer (ReleaseSharedSlot) plus an owner block, the four
    // marked "owner-only" carry just the owner block.
    ReleaseSharedSlot((F3SharedBuffer **)&this8[132]); OwnerBlockRelease(&this8[131]); this8[130] = 0;   // slot=0x210
    ReleaseSharedSlot((F3SharedBuffer **)&this8[129]); OwnerBlockRelease(&this8[128]); this8[127] = 0;   // slot=0x204
    ReleaseSharedSlot((F3SharedBuffer **)&this8[126]); OwnerBlockRelease(&this8[125]); this8[124] = 0;   // slot=0x1F8
    OwnerBlockRelease(&this8[123]); this8[122] = 0;                                                          // owner-only=0x1EC
    ReleaseSharedSlot((F3SharedBuffer **)&this8[121]); OwnerBlockRelease(&this8[120]); this8[119] = 0;   // slot=0x1E4
    ReleaseSharedSlot((F3SharedBuffer **)&this8[118]); OwnerBlockRelease(&this8[117]); this8[116] = 0;   // slot=0x1D8
    ReleaseSharedSlot((F3SharedBuffer **)&this8[115]); OwnerBlockRelease(&this8[114]); this8[113] = 0;   // slot=0x1CC
    ReleaseSharedSlot((F3SharedBuffer **)&this8[112]); OwnerBlockRelease(&this8[111]); this8[110] = 0;   // slot=0x1C0
    ReleaseSharedSlot((F3SharedBuffer **)&this8[109]); OwnerBlockRelease(&this8[108]); this8[107] = 0;   // slot=0x1B4
    ReleaseSharedSlot((F3SharedBuffer **)&this8[106]); OwnerBlockRelease(&this8[105]); this8[104] = 0;   // slot=0x1A8
    OwnerBlockRelease(&this8[103]); this8[102] = 0;                                                          // owner-only=0x19C
    ReleaseSharedSlot((F3SharedBuffer **)&this8[101]); OwnerBlockRelease(&this8[100]); this8[99]  = 0;   // slot=0x194
    ReleaseSharedSlot((F3SharedBuffer **)&this8[98]);  OwnerBlockRelease(&this8[97]);  this8[96]  = 0;   // slot=0x188
    ReleaseSharedSlot((F3SharedBuffer **)&this8[95]);  OwnerBlockRelease(&this8[94]);  this8[93]  = 0;   // slot=0x17C
    ReleaseSharedSlot((F3SharedBuffer **)&this8[92]);  OwnerBlockRelease(&this8[91]);  this8[90]  = 0;   // slot=0x170
    ReleaseSharedSlot((F3SharedBuffer **)&this8[89]);  OwnerBlockRelease(&this8[88]);  this8[87]  = 0;   // slot=0x164
    ReleaseSharedSlot((F3SharedBuffer **)&this8[86]);  OwnerBlockRelease(&this8[85]);  this8[84]  = 0;   // slot=0x158
    OwnerBlockRelease(&this8[83]);  this8[82]  = 0;                                                          // owner-only=0x14C
    ReleaseSharedSlot((F3SharedBuffer **)&this8[81]);  OwnerBlockRelease(&this8[80]);  this8[79]  = 0;   // slot=0x144
    ReleaseSharedSlot((F3SharedBuffer **)&this8[78]);  OwnerBlockRelease(&this8[77]);  this8[76]  = 0;   // slot=0x138
    OwnerBlockRelease(&this8[75]);  this8[74]  = 0;                                                          // owner-only=0x12C
    ReleaseSharedSlot((F3SharedBuffer **)&this8[73]);  OwnerBlockRelease(&this8[72]);  this8[71]  = 0;   // slot=0x124
    ReleaseSharedSlot((F3SharedBuffer **)&this8[70]);  OwnerBlockRelease(&this8[69]);  this8[68]  = 0;   // slot=0x118
    ReleaseSharedSlot((F3SharedBuffer **)&this8[67]);  OwnerBlockRelease(&this8[66]);  this8[65]  = 0;   // slot=0x10C

    // +0xE4: the 28-byte handle-map (sub_708370) -- empty-case release
    if (this8[63] != 0)
        LHFree((void *)this8[63]);      // the 28-byte node (the sub_705710 no-op)
    this8[63] = 0;
    // [+0xE4] the wrapper -- original: `lea ebx,[esi+0E4h]` ... `mov eax,[ebx]`
    // then LHFree(eax), i.e. this[0xE4] = this8[57].  (It was this8[58] =
    // +0xE8, one word past the head of the cluster.)
    if (this8[57] != 0)
        LHFree((void *)this8[57]);       // the +0xE4 wrapper
    this8[64] = 0;                // the +0x100 size slot

    // +0xD8: if set, free it; zero +0xD8 / +0xDC / +0xE0
    if (this8[54] != 0)
        LHFree((void *)this8[54]);
    this8[54] = 0;
    this8[55] = 0;
    this8[56] = 0;
    LHFree((void *)this8[51]);           // the +0xCC owner-wrapper (unconditional)

    // +0xB4: the sub_70A460 cluster -- the 8-byte-element handle map (sub_706D70)
    if (this8[48] != 0)          // [0xC0] -- the start
    {
        DWORD *end = (DWORD *)this8[49];   // [0xC4]
        DWORD *start = (DWORD *)this8[48];
        while (start != end)
        {
            OwnerBlockRelease((DWORD *)((char *)start + 4));
            start[0] = 0;              // the element's +0 word
            start = (DWORD *)((char *)start + 8);
        }
        LHFree((void *)((DWORD *)this8[48]));    // the start block
    }
    this8[48] = 0;
    this8[49] = 0;
    this8[50] = 0;
    LHFree((void *)this8[45]);           // the +0xB4 owner-wrapper (unconditional)

    // +0x94: the 32-byte-element handle map (sub_707690)
    DWORD *mapE = (DWORD *)this8[37];   // [0x94]
    if (mapE != 0)
    {
        DWORD *end = (DWORD *)this8[38];  // [0x98]
        DWORD *start = mapE;
        while (start != end)
        {
            ReleaseSharedSlot((F3SharedBuffer **)((char *)start + 4));
            ReleaseSharedSlot((F3SharedBuffer **)start);
            start = (DWORD *)((char *)start + 32);
        }
        LHFree((void *)mapE);
    }
    this8[37] = 0;
    this8[38] = 0;
    this8[39] = 0;

    // +0x80: the +0x84 handle-map slots -- a no-op in this build (the +0x80
    // slot is always null; the inner sub_707570 walk is documented, not
    // reproduced).  The guard + LHFree + zeroing is kept faithfully.
    if (this8[32] != 0)
        LHFree((void *)this8[32]);
    this8[32] = 0;
    this8[33] = 0;
    this8[34] = 0;

    // +0x5C: the 28-byte self-linked node (sub_7031C0)
    if (this8[28] != 0)
        this8[29] = 0;            // the +0x74 size slot
    LHFree((void *)this8[28]);            // the 28-byte node
    this8[28] = 0;
    if (this8[23] != 0)
        LHFree((void *)this8[23]);        // the +0x5C wrapper

    // +0x40: the 12-byte self-linked node (sub_55F120)
    if (this8[21] != 0)
        this8[22] = 0;            // the +0x58 size slot
    LHFree((void *)this8[21]);            // the 12-byte node
    this8[21] = 0;
    if (this8[16] != 0)
        LHFree((void *)this8[16]);        // the +0x40 wrapper

    // +0x24: the 12-byte self-linked node (sub_55F120)
    if (this8[14] != 0)
        this8[15] = 0;            // the +0x3C size slot
    LHFree((void *)this8[14]);            // the 12-byte node
    this8[14] = 0;
    if (this8[9] != 0)
        LHFree((void *)this8[9]);         // the +0x24 wrapper

    // +0x8: the 12-byte self-linked node (sub_55F120)
    if (this8[7] != 0)
        this8[8] = 0;             // the +0x20 size slot
    LHFree((void *)this8[7]);             // the 12-byte node
    this8[7] = 0;
    if (this8[2] != 0)
        LHFree((void *)this8[2]);         // the +0x8 wrapper
}

// sub_70DB40 (0x70DB40 - 0x70DB7E) -- CLuaManagerDeletingDtor: the
// CLuaManager vtable slot 0 (the one-slot 0x1AF41A4 vtable) -- release the
// +4 impl (CLuaManagerImplDtor + LHFree) when set, clear it, CBaseClassDtor,
// and LHFree the 8-byte wrapper when the free-flag bit 0 is set.
// [NOT byte-identical] placement-dependent (relative calls to
// CLuaManagerImplDtor / CBaseClassDtor / LHFree).
//
//  void *CLuaManagerDeletingDtor(void *obj, int freeIt)
static void *CLuaManagerDeletingDtor(void *obj, int freeIt)
{
    void **impl = (void **)((char *)obj + 4);
    if (*impl != 0)
    {
        CLuaManagerImplDtor(*impl);
        LHFree(*impl);
    }
    *impl = 0;
    CBaseClassDtor(obj);
    if (freeIt & 1)
        LHFree(obj);
    return obj;
}

// The CLuaManager vtable (0x1AF41A4 in the original -- a one-slot table
// holding the deleting-dtor, followed immediately by rdata strings).  The
// CEntityScriptHandleManager vtable is still the placeholder (the same
// trick as the g_CLoadingScreenVtable set): slot 0 a callable no-op so the
// deleting-dtor dispatch (vt[0](obj, 1)) in ReinitEngineLua and
// CGameEngineDestroy never dereferences an unconstructed table.
static void *g_CLuaManagerVtable[2]                = { (void *)CLuaManagerDeletingDtor, 0 };
static void *g_CEntityScriptHandleManagerVtable[2] = { (void *)F3StubRelease, 0 };

// ============================================================
//  CLuaManagerCtor  (0x6F9890 - 0x6F98F2)  -- the 8-byte CLuaManager ctor
//  [NOT byte-identical] placement-dependent (relative calls to
//  CBaseClassNonCopyableCtor / LHAlloc / CLuaManagerImplCtor /
//  CLuaManagerImplDtor) and it references the high-VA CLuaManager::
//  `vftable' (0x1AF41A4).
//
//  void *CLuaManagerCtor(void *obj, void *luaModule, void *sortedMap)
//
//  thiscall + `retn 8` in the original: the 8-byte wrapper in ECX, the
//  Lua module (the 1032-byte "Fable 3" block) as stack arg 0 and the
//  engine's +0x98 sorted map as stack arg 1.  It builds the wrapper:
//  CBaseClassNonCopyableCtor base init, the CLuaManager vtable, the +4
//  impl slot zeroed, then LHAlloc(708) (0x2C4) + CLuaManagerImplCtor
//  (sub_6F7F60) building the impl over (luaModule, sortedMap, this) -- a
//  null allocation leaves the slot empty.  If the +4 slot held an old
//  impl it is released (CLuaManagerImplDtor sub_6F7680 + LHFree) -- dead
//  here since the slot was just zeroed.  ReinitEngineLua (0x61A4F5) is
//  the sole caller.  The 8-byte wrapper is freed by the deleting-dtor
//  (CLuaManagerDeletingDtor, the vtable slot 0) with free-flag 1.
// ============================================================
static void *CLuaManagerCtor(void *obj, void *luaModule, void *sortedMap)
{
    CBaseClassNonCopyableCtor(obj);
    *(void **)obj = g_CLuaManagerVtable;        // CLuaManager::`vftable' (0x1AF41A4)
    void *impl    = LHAlloc(708);               // 0x2C4
    *(void **)((char *)obj + 4) = 0;
    void *newImpl = (impl != 0) ? CLuaManagerImplCtor(impl, luaModule, sortedMap, obj)
                                : 0;
    if (*(void **)((char *)obj + 4) != 0)
    {
        CLuaManagerImplDtor(*(void **)((char *)obj + 4));
        LHFree(*(void **)((char *)obj + 4));
    }
    *(void **)((char *)obj + 4) = newImpl;
    return obj;
}

// ============================================================
//  The VM-internal callees of CLuaManagerImplRunSerialiseScript.  All but
//  GetWideStringHash (sub_56DFD0, now implemented in gamemain.cpp with the
//  F3WString family and declared in gamemain.h) are deep VM / Kore /
//  localisation internals (out of scope for this module), so each is a
//  documented no-op stub -- the same pattern as the script-handle-table
//  stub above.  Each keeps its original IDA address in
//  the comment.
// ============================================================

// sub_180AF10 (0x180AF10 - 0x180AF64) -- ScriptHashHasError: test a Lua script
// hash for a recorded error.  The original builds a small stack query
// ({0, 0, hash, 0}, count 7) and virtual-calls the +48 slot of the global
// table object (dword_1E2D864), freeing the local buffer (LHFree) when it grew
// past 8, and returns the 0/1 result byte.  VM-internal -- out of scope.
// Stub: returns 0 (no error, so the caller's error branch is not taken).
static int ScriptHashHasError(int hash) { (void)hash; return 0; }

// sub_17FDD90 (0x17FDD90 - 0x17FDDAF) -- the inner memory-file's data word:
// guard the +8 file handle, run the inner stream-member release
// (MemoryFileReleaseStreamMember), and return the inner buffer-start word
// (+0x0C); 0 when the handle is unset.  thiscall in the original (the file
// object in ECX); a plain free function per the project convention.
//  [NOT byte-identical] placement-dependent (the E8 call to
//  MemoryFileReleaseStreamMember + the stack spill).
static int LegacyMemoryFileGetDataWord(void *obj)
{
    DWORD *o = (DWORD *)obj;
    DWORD handle = o[2];
    if (handle == 0)
        return 0;
    DWORD buf[2];
    MemoryFileReleaseStreamMember((void *)handle, buf);
    return (int)buf[0];
}

// ----------------------------------------------------------------
//  sub_6281C0 (0x6281C0 - 0x6282E7) -- the Lua-module script error report
//  emitter, shared by LogScriptError (sub_629660) and the speech-bank
//  mount error report (SpeechBankMountReportError, sub_616660).
//
//  int ReportLuaScriptError(int vmcore, int a2, int a3,
//                           F3SharedBuffer **pathSlot, F3SharedBuffer **msgSlot)
//
//  cdecl, four used stack arguments (the callers push a fifth -- msgSlot --
//  which the emitter never reads):
//    arg_0  the KoreVM core (the same object KoreFormatValue / KoreGetArgSlot
//           index; +0x1C is the value-stack TOP pointer, +0x20 the frame BASE)
//    arg_4  the caller's first int (LogScriptError passes the inner file's
//           data word, sub_17FDD90)
//    arg_8  the caller's second int (LogScriptError passes the inner file's
//           length, sub_17FDD50)
//    arg_C  the script's path slot
//
//  It snapshots the live value depth ((top - base) >> 3), builds the
//  script's chunk name -- the 0x1DBE290 script-directory slot concat'd with
//  the path slot (SharedSlotConcat 0x1A02260), run through the path resolver
//  (ResolvePathSlot, sub_18AFB90) and "@"-prefixed (SharedSlotConcatLiteral,
//  0x1A02200 -- the Lua file-chunk name convention) -- and hands the name to
//  the run/format leaf (Sub604CF0, sub_604CF0).
//    * the leaf returned non-zero (the script reported an error): format the
//      top-of-stack value (KoreFormatValue, sub_5EF090) into a scratch slot
//      (SetSharedSlot 0x1A01CC0 -- the slot is released again and never read,
//      exactly as the original discards it) and restore the depth; returns 0.
//    * otherwise insert into the VM hash table (KoreHashTableInsert,
//      sub_5EC960) and restore the depth; returns 0 when the insert
//      reported a conflict and 1 otherwise.
//  The depth restore is KoreValueStackSetDepth (sub_407440) in all three
//  paths.
//
//  [NOT byte-identical] placement-dependent (the E8 calls to the shared-slot
//  builders / the VM helpers + the __security_cookie prologue) and it refs
//  the high-VA 0x1DBE290 data slot through g_unk_1DBE290.
//  Exported (declared in engine/luavm.h) so the speech-bank mount error
//  report can dispatch the same emitter.

// 0x1DBE290: the script-directory slot ReportLuaScriptError concats with the
// script's path slot (SharedSlotConcat, 0x1A02260) before the path resolve +
// the "@" chunk-name prefix.  Zero in this build (populated by the real
// game's init); sibling of the startup-script slot g_unk_1DBE2B4 above.
static F3SharedBuffer *g_unk_1DBE290 = 0;   // 0x1DBE290: script-directory slot

// sub_18AFB90: the path resolver (implemented in engine/gamemain_disk.cpp;
// declared here file-locally the same way gamemain_disk.cpp declares it).
extern F3SharedBuffer **ResolvePathSlot(F3SharedBuffer **a1, F3SharedBuffer **a2);

// sub_407440 (0x407440 - 0x407481) -- the value-stack depth setter.  The
// KoreVM core carries the stack TOP at +0x1C and the frame BASE at +0x20
// (the same pair KoreGetArgSlot / KoreFormatValue index).  With a negative
// `depth` the top moves down by 8 * depth + 8 bytes (a relative pop) and the
// core pointer is returned; with a non-negative `depth` every 8-byte slot
// between the current top and base + 8 * depth has its type word (+4) zeroed
// and the top is set to base + 8 * depth (the final cell pointer is
// returned).  25 callers; VM-internal.
//  [NOT byte-identical] placement-dependent (the zeroing loop is not
//  straight-line code).
int KoreValueStackSetDepth(int vmcore, int depth)
{
    int *vm = (int *)vmcore;
    if (depth < 0)
    {
        vm[7] += 8 * depth + 8;              // vmcore+0x1C the stack top
        return vmcore;
    }
    int end = vm[8] + 8 * depth;             // base + 8 * depth
    int cell;
    for (cell = vm[7]; cell < end; cell += 8)
        *(int *)(cell + 4) = 0;              // clear each slot's type word
    vm[7] = end;
    return end;
}
// NOTE: the 3-arg `KoreValueEq` above carries a stale `sub_407440` label --
// IDA's 0x407440 is this 2-arg depth setter (the structural-equality helper
// lives elsewhere in the VM).

// <KoreKeyRecord>  (sub_19FAF90, 0x19FAF90 - 0x19FAF94) -- the key object's
// record getter.  __thiscall (the key object in ECX); returns the pointer
// stored at the object's +0x04 -- the Kore value record a slot element
// publishes through.  1 caller: SlotElementPublish (sub_D6FE10,
// engine/gamemain_gui.cpp), which null-checks it before publishing.
// Byte-identical: __declspec(naked) inline asm of the original's exact 4
// bytes (mov eax,[ecx+4]; retn) -- no calls, no jumps, no data refs, so the
// bytes match at any placement.  The direct call site dispatches it through a
// __thiscall function-pointer cast (KoreKeyRecordFn, engine/luavm.h).
__declspec(naked) DWORD *KoreKeyRecord(int obj)
{
    (void)obj;
    __asm
    {
        mov     eax, [ecx+4]
        ret
    }
}

// ================== the name / chunk record chain ==================
//
//  The VM's "record a name string" family: KoreNameDotCollapse (sub_5D7820)
//  folds the dot runs / path separators of a name, KoreRecordNameString
//  (sub_604C60) packages the name plus a 2-word payload into the {data, len}
//  span the VM consumes, KoreTimedClosureRun (sub_603950) times the run and
//  KoreClosureFrameRun (sub_603480) installs the frame's closure object.  The
//  chain has 8 callers: Sub604CF0 below, sub_604D80, sub_604E10 (x2),
//  sub_605A00, sub_605C10 and -- from engine/gamemain_gui.cpp --
//  SlotElementRecordString (sub_604D50).

// sub_5D7820 (0x5D7820 - 0x5D787C) -- KoreNameDotCollapse: normalise a name /
// path string in place-safe copy form: runs of two or more '.' collapse to a
// single '.', and a lone '.' immediately followed by a '/' or a '\\' is
// dropped together with that separator (so "a\\.\\b" -> "a\\b" and a leading
// "." vanishes).  The source is walked at most 0x103 characters (the 259th
// stops the copy, leaving the tail un-copied), and the destination is
// NUL-terminated -- the caller's buffer only has to hold 0x104 bytes.
// usercall in the original (the destination in EAX, the source in ECX); a
// plain free function here.
// [NOT byte-identical] placement-dependent (the relative E8 call to memset).
static void KoreNameDotCollapse(char *dst, const char *src)
{
    char *out = dst;
    int seen = 0;                    // the pending dot run
    int used = 0;                    // the source characters consumed

    for (;;)
    {
        char c = *src;
        if (c == 0)
            break;
        if (++used == 0x103)         // the original's 259-character budget
            break;

        if (c == '.')
        {
            ++seen;                  // accumulate; the run is flushed later
        }
        else if (seen == 1 && (c == '/' || c == '\\'))
        {
            seen = 0;                // "." + separator: both are dropped
        }
        else
        {
            if (seen != 0)
            {
                memset(out, '.', (int)seen);   // flush the dot run
                out += seen;
                seen = 0;
            }
            *out++ = c;
        }
        ++src;
    }
    *out = 0;
}

// sub_5D78F0 (0x5D78F0 - 0x5D790E) -- KoreConsumeStringSpan: the span reader
// KoreRecordNameString installs as the frame's callback.  a2 is the
// { data, len } pair the frame carries and a3 the out length slot: a zero
// length yields 0 (nothing consumed), otherwise the length is written to the
// out slot, cleared in the pair and the data pointer is returned.
// [NOT byte-identical] placement-dependent (call-free, but the callers place
// it through an imm32 function pointer).
static int KoreConsumeStringSpan(int pair, int outLen)
{
    int *span = (int *)pair;
    int len = span[1];
    if (len == 0)
        return 0;
    *(int *)outLen = len;
    span[1] = 0;
    return span[0];
}

// 0x6031C0: the single word KoreClosureFrameRun hands to
// KorePushClosureValue as the frame closure's environment (a pointer to
// 0x826CB8, unimplemented in this build -- the VM never runs Lua here).
static int g_dword_6031C0 = 0x826CB8;   // 0x6031C0

// sub_60C490 (0x60C490 - 0x60C58F) -- KoreClosureDetachCells: the closure's
// cell-detach pass.  thiscall in the original (the closure object in ECX).
// The object is the 0x250-byte block KoreClosureFrameRun carves: +0x00 the VM
// core, +0x04 the closure it replaced, +0x08 / +0x90 the value-cell range
// bounds and +0x80 past the +0x90 bound the 132-byte cell-block chain head.
// Phase 1 walks the +0x08..+0x90 cell range DOWNWARDS, and for every cell
// clears the 0x40000000 "still referenced" bit of the cell's pointee word and,
// when the host's +0x3C mode word is 2..4 and that word's sign bit is clear,
// sets bit 0 of the word in front of the pointee.  Phase 2 frees the
// 132-byte block the +0x90 bound points at and then walks the chain, running
// the same per-cell pass over each block's 128-byte cell area and freeing each
// block that still has a successor (the host's +0x04 live-byte counter is
// debited by 0x84 per free through the host's +0x0C free hook with the +0x10
// context).
// [NOT byte-identical] placement-dependent (the vcalls + the two copies of the
// per-cell pass).
static void KoreClosureDetachCell(int closure, int cellPtr)
{
    int *p = (int *)*((int *)cellPtr);         // *cell -- the value cell's word
    *p &= ~0x40000000;                         // clear the referenced bit

    int mode = *(int *)(*(*(int **)closure) + 0x3C);  // the host's +0x3C mode
    if (mode > 1 && mode <= 4 && (*p & 0x80000000) == 0)
        p[-1] |= 1;
}

static void KoreClosureDetachCells(int closure)
{
    int *obj = (int *)closure;

    // phase 1 -- the descending cell-range pass (+0x08 down to +0x90)
    int *sentinel = (int *)obj[0x90 / 4];
    int *cell = (int *)(obj[8 / 4] - 4);
    while ((unsigned int)cell >= (unsigned int)sentinel)
    {
        KoreClosureDetachCell(closure, (int)cell);
        cell -= 1;
    }

    // phase 2 -- the 132-byte cell-block chain
    int *host = *(int **)obj;                   // *closure+0 -- the module host
    int block = *(int *)((char *)sentinel + 0x80);
    if (block != 0)
    {
        host[1] -= 0x84;
        // the block freed first is the +0x90 bound itself (the chain head it
        // points at is freed by the walk below)
        ((void (*)(int, int, int, int))*(int *)(host + 0x0C))(
            *(int *)(host + 0x10), (int)sentinel, 0x84, 0);
    }
    while (block != 0)
    {
        int *end = (int *)(block + 0x80);
        int *p;
        for (p = (int *)block; p < end; p += 1)
            KoreClosureDetachCell(closure, (int)p);

        int *next = *(int **)end;              // *(block + 0x80)
        if (next != 0)
        {
            host[1] -= 0x84;
            ((void (*)(int, int, int, int))*(int *)(host + 0x0C))(
                *(int *)(host + 0x10), block, 0x84, 0);
        }
        block = (int)next;
    }
}

// sub_603480 (0x603480 - 0x60355F) -- KoreClosureFrameRun: install a frame
// closure, run the hash-table insert against it, then put the previous closure
// back.  It (1) pushes the sub_5FA400 closure value for the frame body
// (g_dword_6031C0) and stores the 4-word frame record {member, callback, span,
// string} as the new value-stack cell pair (top += 8);
// (2) carves the 0x250-byte closure object through KoreVmAlloc, linking it to
// the VM core, saving the closure it replaces at +0x04 and self-linking its
// +0x08 / +0x90 cell-range bounds to +0x0C, then installs it at host+0xC8;
// (3) runs KoreHashTableInsert(vmcore, 1, 1, 0) and KoreClosureDetachCells over
// the new closure; and (4) frees the temporary closure (0x94 debited from the
// host's +0x04 live-byte counter through the host's +0x0C free hook) and
// restores the saved closure at host+0xC8.  Returns the insert result.
// [NOT byte-identical] placement-dependent (the relative E8 calls, the +0x0C
// vcall and the __security-free stack frame the original lays out by hand).
static int KoreClosureFrameRun(int vmcore, int member, int callback, int span,
                               const char *str)
{
    int frame[4];
    frame[0] = member;
    frame[1] = callback;
    frame[2] = span;
    frame[3] = (int)str;

    KorePushClosureValue(vmcore, (int)&g_dword_6031C0, 0, 1);   // sub_5FA400 (stub)
    int *top = (int *)((int *)vmcore)[7];       // the value-stack top (+0x1C)
    *top = (int)frame;
    top[1] = 2;
    ((int *)vmcore)[7] = (int)(top + 2);

    int *host = *(int **)vmcore;
    int *obj = (int *)KoreVmAlloc(vmcore, 0x94);
    if (obj != 0)
    {
        obj[1] = host[0xC8 / 4];                // the closure being replaced
        obj[0] = vmcore;
        obj[0x8C / 4] = 0;
        obj[0x90 / 4] = (int)(obj + 3);         // the self-linked cell bounds
        obj[8 / 4] = (int)(obj + 3);
        host[0xC8 / 4] = (int)obj;
    }

    int result = KoreHashTableInsert(vmcore, 1, 1, 0);

    host = *(int **)vmcore;
    int installed = host[0xC8 / 4];             // the closure just installed
    int outer = ((int *)installed)[1];          // the closure it replaced
    host[1] -= 0x94;
    ((void (*)(int, int, int, int))*(int *)(host + 0x0C))(
        *(int *)(host + 0x10), installed, 0x94, 0);
    host[0xC8 / 4] = outer;                     // put the previous one back
    return result;
}

// sub_5D7A40 (0x5D7A40 - 0x5D7A81) -- KoreReleaseFrameChain: the frame-release
// pass the timed run takes when the frame run reported no result.  It releases
// the frame descriptor (sub_5D5EE0: the +4 data / +8 count / +0x10 length /
// +0x14 child-count / +0x18 child-array opcode-fixup pass, unimplemented here)
// and then recurses over the descriptor's child array.
// Remaining stub: sub_5D5EE0 (the 582-byte bytecode-fixup pass over the +0x1C835E8
// / +0x1C83600 opcode tables) is unimplemented, so nothing is released.
static void KoreReleaseFrameChain(int vmcore, int frame)
{
    (void)vmcore;
    (void)frame;
}

// sub_603950 (0x603950 - 0x6039B7) -- KoreTimedClosureRun: the timing wrapper
// around KoreClosureFrameRun.  It snapshots __rdtsc, substitutes the "?"
// literal for a null name, runs the frame, releases the frame chain when the
// run reported no result (the last value-stack cell's word 0 is the descriptor)
// and accumulates the elapsed TSC delta into the host's +0x1E8 / +0x1EC
// 64-bit cycle counters with a carry between the two words.  Returns the frame
// run's result.
// [NOT byte-identical] placement-dependent (the relative E8 calls and the
// imm32 "?" address, 0x1AE2E68 in the original).
static int KoreTimedClosureRun(int vmcore, int member, int callback, int span,
                               const char *str)
{
    unsigned __int64 t0 = __rdtsc();
    if (str == 0)
        str = "?";

    int result = KoreClosureFrameRun(vmcore, member, callback, span, str);

    if (result == 0)
    {
        int *top = (int *)((int *)vmcore)[7];
        int cell = *(int *)(top - 2);           // *(the last value-stack cell)
        KoreReleaseFrameChain(vmcore, cell);
    }

    // the original accumulates the raw 64-bit delta with add / adc into the
    // host's +0x1E8 / +0x1EC word pair (the low word carries into the high)
    unsigned __int64 delta = __rdtsc() - t0;
    unsigned int lo = (unsigned int)delta;
    unsigned int hi = (unsigned int)(delta >> 32);
    int *host = *(int **)vmcore;
    unsigned int old = (unsigned int)host[0x1E8 / 4];
    unsigned int sum = old + lo;
    host[0x1E8 / 4] = (int)sum;
    host[0x1EC / 4] = (int)((unsigned int)host[0x1EC / 4] + hi
                            + ((sum < old) ? 1u : 0u));
    return result;
}

// int KoreRecordNameString(int vmcore, int member, int w0, int w1,
//                          const char *str)   (sub_604C60, 0x604C60 - 0x604CF0)
// -- the name / chunk record entry point.  It packages the two caller words
// into the { data, len } span the VM consumes, collapses the dot runs of `str`
// into a 260-byte scratch buffer when it is shorter than 0x103 characters (the
// long form is passed through unchanged), and dispatches
// KoreTimedClosureRun with the KoreConsumeStringSpan reader over that span.
// `member` is the host member the frame carries (the callers pass
// *vmcore + 0x288); `w0` / `w1` are the slot's object word and its length (or
// two plain ints for the script-error path).
// Declared in engine/luavm.h so engine/gamemain_gui.cpp's
// SlotElementRecordString (sub_604D50) can drive it.
// [NOT byte-identical] placement-dependent (the __security_cookie prologue,
// the relative E8 calls and the 260-byte stack buffer).
int KoreRecordNameString(int vmcore, int member, int w0, int w1, const char *str)
{
    int span[2];
    span[0] = w0;
    span[1] = w1;

    char buffer[260];
    const char *name = str;
    if ((int)strlen(str) < 0x103)
    {
        KoreNameDotCollapse(buffer, str);
        name = buffer;
    }
    return KoreTimedClosureRun(vmcore, member, (int)KoreConsumeStringSpan,
                               (int)span, name);
}

// sub_604CF0 (0x604CF0 - 0x604D16) -- the script run/format leaf: a 38-byte
// wrapper that forwards to KoreRecordNameString(vmcore, *vmcore + 0x288, a2,
// a3, chunk) -- the host object behind the VM core's first word plus its +0x288
// member, the two caller ints and the "@"-prefixed chunk name.  Its result is
// ReportLuaScriptError's "reported" flag: non-zero takes the hash-table-insert
// path, zero the format-the-top-of-stack path.
// [NOT byte-identical] placement-dependent (the relative E8 call).
static int Sub604CF0(int vmcore, int a2, int a3, const char *chunk)
{
    return KoreRecordNameString(vmcore, *((int *)vmcore) + 0x288, a2, a3, chunk);
}

int ReportLuaScriptError(int vmcore, int a2, int a3,
                         F3SharedBuffer **pathSlot, F3SharedBuffer **msgSlot)
{
    int *vm = (int *)vmcore;
    (void)msgSlot;                           // the callers push it; never read

    // the live value depth the three exit paths all restore
    int depth = (vm[7] - vm[8]) >> 3;

    // the chunk name: the script directory + the path, resolved, "@"-prefixed.
    // Each builder stores its result in its out slot and returns that same
    // address, so the chain feeds the out-slot address forward exactly as the
    // original feeds the previous call's return value forward.
    F3SharedBuffer *slotConcat = 0;          // var_8
    SharedSlotConcat(&slotConcat, &g_unk_1DBE290, pathSlot);

    F3SharedBuffer *slotResolved = 0;        // var_10
    ResolvePathSlot(&slotResolved, &slotConcat);

    F3SharedBuffer *slotChunk = 0;           // var_C
    SharedSlotConcatLiteral(&slotChunk, "@", &slotResolved);

    const char *chunk = GetSlotString(&slotChunk);
    int reported = Sub604CF0(vmcore, a2, a3, chunk);

    ReleaseSharedSlot(&slotChunk);
    ReleaseSharedSlot(&slotResolved);
    ReleaseSharedSlot(&slotConcat);

    if (reported != 0)
    {
        // format the top-of-stack value into the scratch slot (the original
        // reuses var_8 and discards the result); an empty stack yields null
        int cell = vm[7] - 8;
        int formatted = ((unsigned int)cell >= (unsigned int)vm[8])
                            ? KoreFormatValue(vmcore, cell, 0) : 0;
        SetSharedSlot(&slotConcat, (const char *)formatted, -1);
        KoreValueStackSetDepth(vmcore, depth);
        ReleaseSharedSlot(&slotConcat);
        return 0;
    }

    if (KoreHashTableInsert(vmcore, 0, 0, 0) != 0)
    {
        KoreValueStackSetDepth(vmcore, depth);
        return 0;
    }

    KoreValueStackSetDepth(vmcore, depth);
    return 1;
}

// sub_629660 (0x629660 - 0x629732) -- LogScriptError: report an error against
// a Lua module.  The original builds a 16-byte LHSFS::CLegacyMemoryFile over
// the caller's path slot (sub_17FDC40: vtable + InitSharedSlotWide + zero the
// +8 handle, then the CLegacyMemoryFileOpen-setup, sub_17FE290, with mode 1
// and flag 2) and, when the file resolves (CLegacyMemoryFileReleaseInnerStream,
// sub_17FDD60 -- the +8 inner file's stream member releases and its
// buffer-start word is non-zero), reads the inner file's length
// (CLegacyMemoryFileGetLength, sub_17FDD50) and data word (sub_17FDD90) and
// emits the error via sub_6281C0(Size = the Lua module, the data word,
// the length, the path slot, the message slot).  Otherwise
// (the open returned no inner stream) it releases the file and returns 0.
// ReleaseLegacyMemoryFile (sub_17FDE20) releases the object either way.
//  cdecl (the Lua module, the path-slot address and the message-slot address
//  as arg_0 / arg_4 / arg_8); returns the sub_6281C0 result byte.
//  [NOT byte-identical] placement-dependent (the E8 calls to the memory-file
//  helpers + the __security_check_cookie prologue) and it refs the high-VA
//  vtables / globals through the helpers.  Sub-callees: CLegacyMemoryFileCtorInit,
//  CLegacyMemoryFileOpen, CLegacyMemoryFileReleaseInnerStream,
//  CLegacyMemoryFileGetLength (gamemain.cpp, implemented), ReportLuaScriptError
//  (sub_6281C0, implemented below) + LegacyMemoryFileGetDataWord (local).
static int LogScriptError(int luaModule, F3SharedBuffer **pathSlot, F3SharedBuffer **msgSlot)
{
    DWORD file[4];   // the 16-byte LHSFS::CLegacyMemoryFile (v8)

    CLegacyMemoryFileCtorInit(file);          // sub_17FDC40
    CLegacyMemoryFileOpen(file, pathSlot, 1, 2);

    if (CLegacyMemoryFileReleaseInnerStream(file) != 0)
    {
        // sub_17FDD50 is a naked thiscall (it reads its object from ECX), so
        // the direct cdecl call would leave ECX undefined; dispatch it through
        // a __thiscall pointer instead.
        int length = ((int (__thiscall *)(void *))CLegacyMemoryFileGetLength)(file);   // sub_17FDD50
        int v3     = LegacyMemoryFileGetDataWord(file);  // sub_17FDD90
        int result = ReportLuaScriptError((int)(DWORD)luaModule, v3, length, pathSlot, msgSlot);
        ReleaseLegacyMemoryFile(file);                   // sub_17FDE20
        return result;
    }

    ReleaseLegacyMemoryFile(file);
    return 0;
}

// ---- the CLuaManagerImplInitialisePermanents callees -----------------------
// Forward decl: EngineLuaGlobalTable (sub_67C390) is defined further down this
// file, next to the RegisterEngineLuaFunctions family (the same pattern as the
// HandleMapEmptyInit forward decl above).
int *EngineLuaGlobalTable(int *obj, int luaModule);

// (F3LuaFuncRef -- the 12-byte "callable reference" the global-function lookup
// writes into the caller's out slot (the original's three adjacent stack
// structs at var_24 / var_10 / var_C of sub_700140's callers): { the callable
// object, its 12-byte refcounted control block, the name's shared slot } --
// the typedef lives in luavm.h so engine/gamemain_gui.cpp's
// CharacterInteractionSetup (sub_CB2D00) can share it.)

// The refcounted-pair release the original inlines three times in
// CLuaManagerImplInitialisePermanents (0x6F0C6E / 0x6F0CA0 / 0x6F0CC9): when
// the pair's control word is live, InterlockedDecrement it and -- on zero --
// dispatch the value block's release callback (block+4) with its context
// (block+8) and LHFree the block.  (NOTE: the sibling release in
// RegisterEngineLuaFunctions drives the SAME shape off local[1] alone -- see
// 0x617169; the two pairs are laid out differently in the original.)
static void LuaRefPairRelease(int *pair)
{
    volatile LONG *ref = (volatile LONG *)(size_t)pair[1];
    if (ref != 0 && InterlockedDecrement(ref) == 0)
    {
        DWORD *block = (DWORD *)(size_t)pair[0];
        ((void (*)(DWORD))(size_t)block[1])((size_t)block[2]);
        LHFree((void *)(size_t)block);
    }
}

// sub_700140 (0x700140 - 0x700297) -- KoreLookupGlobalFunction: resolve a
// named global on a module's GlobalTable {value, ctrl} pair and build the
// 12-byte callable reference (F3LuaFuncRef) into the caller's out slot.
// __thiscall (the pair in ECX) + `retn 0Ch`; the three stack args are
// (out, name, key) -- `name` is interned onto the module value stack and
// `key` becomes the shared slot carried along with the reference.
// The original: bail to the failure path when the pair's value word is null;
// otherwise fetch the {value, tag} pair over the VM core's +0xCC cell
// (KoreGlobalGetByIntPair, sub_5DF650) at the value-stack cursor, push the
// cursor by 8, intern `name` (KoreAppendString, sub_407070) -- or, with a null
// name, zero the cell and push by 16 -- run the builtin string op
// (KoreBuiltinStringOp, sub_5E4EE0) over the fetched pair plus the new cell,
// roll the cursor back 8 and re-stamp the {result, tag} cell over it.  The
// lookup succeeds only when the new cell is at or above the value-stack base
// (VM core +0x20) and carries tag 9 or 10; on success the key becomes a shared
// slot (SetSharedSlot, size -1), the callable block is built over the VM core
// (sub_6FF650: LHAlloc(12) -> sub_9F6B90 for the object + the 12-byte
// {1, sub_64A350, object} control block + RefSharedSlot of the name slot), the
// control block's refcount is bumped (InterlockedIncrement), the slot is
// copied into out+8 (RefSharedSlot) and the temporary block is released
// (sub_6FF7A0).  The failure path (and the null-pair path) zeroes out+0 /
// out+4 and initialises out+8 (InitSharedSlot).
// [documented no-op stub] -- the callable builder (sub_6FF650 / sub_6FF7A0 /
// sub_9F6B90) and the two-value form of the builtin string op are VM-internal
// and out of scope here, so the out is always {0, 0, initialised slot} --
// which is also what the null-pair path produces whenever the caller's
// GlobalTable pair (EngineLuaGlobalTable, sub_67C390) fails to {0, 0}.
void *KoreLookupGlobalFunction(void *pair, F3LuaFuncRef *out,
                               const char *name, const void *key)
{
    (void)pair; (void)name; (void)key;
    out->obj  = 0;
    out->ctrl = 0;
    InitSharedSlot(&out->slot);
    return out;
}

// sub_6FD290 (0x6FD290 - 0x6FD322) -- KoreInvokeGlobalFunction: install / run
// a callable reference built by KoreLookupGlobalFunction.  __thiscall (the
// F3LuaFuncRef in ECX, no stack args).  The original: when ref->obj is set,
// take the VM core out of the object (*obj), register the builtin closure
// (KoreRegisterBuiltinClosure, sub_5FD310 with sub_628D00), push the value-stack
// cursor by 8 after fetching the {value, tag} pair over the core's +0xCC cell
// (KoreGlobalGetByIntPair) using the reference's shared slot as the key, then
// KoreHashTableInsert(core, 0, 0, -2); a non-zero result builds a throwaway
// shared slot (sub_628CF0 + SetSharedSlot, size -1) and releases it
// (ReleaseSharedSlot), and the cursor is rolled back 8 either way.  Returns the
// object pointer (0 when the reference is empty).
// [documented no-op stub] -- sub_628D00 / sub_628CF0 and the hash-table insert
// are VM-internal and out of scope, so the install records nothing and the
// reference's object word stays 0 (KoreLookupGlobalFunction never builds one in
// this build).
static int KoreInvokeGlobalFunction(F3LuaFuncRef *ref)
{
    (void)ref;
    return 0;
}

// sub_6F0BF0 (0x6F0BF0 - 0x6F0D12) -- CLuaManagerImplInitialisePermanents:
// initialise the "Permanents" save/load tables for the serialise run.
// thiscall (the 708-byte CLuaManager impl in ECX); sole caller
// CLuaManagerImplRunSerialiseScript (0x6F9842).
//
//  void CLuaManagerImplInitialisePermanents(void *impl)
//
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// EngineLuaGlobalTable / KoreLookupGlobalFunction / KoreInvokeGlobalFunction /
// ReleaseSharedSlot / InterlockedDecrement / LHFree), it reads the high-VA
// "InitialisePermanentsSaveTable" / "InitialisePermanentsLoadTable" .rdata
// strings (0x01AF3064 / 0x01AF3044) and the `___security_cookie` global, and
// the original's __security_check_cookie prologue is not reproduced.
//
// The original's stack frame (0x24 bytes + esi) holds three adjacent objects:
//   var_24 / var_20 / var_1C (S+00 / 04 / 08) -- the SAVE lookup's F3LuaFuncRef
//   var_18 / var_14           (S+0C / 10)     -- the GlobalTable {value, ctrl} pair
//   var_10 / var_C  / var_8   (S+14 / 18 / 1C) -- the LOAD lookup's F3LuaFuncRef
// and releases them in this order: the load pair inside the save branch
// (ReleaseSharedSlot of the slot, then the ctrl-pair release), then the save
// pair unconditionally, then the GlobalTable pair last -- with the save pair's
// two leading words re-zeroed (0x6F0CCD / 0x6F0CD5) just before that last
// release.  Each of the three releases is the same inlined
// InterlockedDecrement -> (dispatch + LHFree) idiom, factored here into
// LuaRefPairRelease.
static void CLuaManagerImplInitialisePermanents(void *impl)
{
    int         globalTable[2];                        // var_18 / var_14: the {value, ctrl} pair
    F3LuaFuncRef save;                                 // var_24 / var_20 / var_1C
    F3LuaFuncRef load;                                 // var_10 / var_C  / var_8

    EngineLuaGlobalTable(globalTable, *(int *)impl);   // sub_67C390 over impl+0

    KoreLookupGlobalFunction(globalTable, &save,       // sub_700140
                             "InitialisePermanentsSaveTable",
                             "InitialisePermanentsSaveTable");

    if (save.obj != 0)
    {
        KoreInvokeGlobalFunction(&save);               // sub_6FD290

        KoreLookupGlobalFunction(globalTable, &load,   // sub_700140
                                 "InitialisePermanentsLoadTable",
                                 "InitialisePermanentsLoadTable");
        if (load.obj != 0)
            KoreInvokeGlobalFunction(&load);           // sub_6FD290

        ReleaseSharedSlot(&load.slot);                 // sub_1A01320
        LuaRefPairRelease((int *)&load.obj);           // the load ctrl-pair release
    }

    ReleaseSharedSlot(&save.slot);                     // sub_1A01320
    LuaRefPairRelease((int *)&save.obj);               // the save ctrl-pair release

    save.obj  = 0;                                     // 0x6F0CCD / 0x6F0CD5
    save.ctrl = 0;

    LuaRefPairRelease(globalTable);                    // the GlobalTable pair release
}

// ---- The 30 per-component serialise initialisers (sub_6F9690's callees) ----
// Each is a VM-internal Lua-builtin registration routine (the per-table /
// per-metatable register set driven by the "serialise" finalise path); the
// full bodies are out of scope for this build, so each is a documented no-op
// stub.  The original's IDA addresses are kept in the comments.

// Forward declarations for the helpers CLuaManagerImplRegisterWorld uses that
// are defined further down this file.
static void *KoreValueArraySlot(void *table, int size);                      // sub_5DC450 (0x5DC450 - 0x5DC49E)
static void EngineLuaStoreGlobalName(DWORD *pair, DWORD *Size, const char *Source);  // sub_67C540 (0x67C540 - 0x67C6DC)
static void EngineLuaRegisterIntGet(int *obj, const char *name, void *fn);           // sub_618590 (0x618590 - 0x61860C)
static void ReleaseLookupCtrl(DWORD ctrl);     // the pair epilogue; the original inlines it at every release site
static DWORD *EngineLuaEnsureTable(DWORD *thisPair, DWORD *out, const char *name);   // sub_67C2B0 (0x67C2B0 - 0x67C381)
static DWORD *EngineLuaDebugTable(DWORD *out, int luaModule);                           // sub_633E70 (0x633E70 - 0x633EE8)

static F3SharedBuffer *g_slot_1DCA570 = 0;   // 0x1DCA570: "CameraManager" -- the sub_856C20() name slot (the static initializer sub_1A63F80 fills it)

// ----------------------------------------------------------------
//  The 110 world/entity Lua builtin bodies (the closure target
//  pointers) + the "GetWorldFrame" int-get target
// ----------------------------------------------------------------
//  Every registration below stores {impl, target} into a fresh value-array
//  slot; the closure machinery calls target(impl, ...) through it.  The
//  bodies are the individual world/entity builtins (the entity create /
//  reload / draw / quest / camera / limbo / text / gameflow families), out
//  of scope for this pass, so each is a documented no-op stub keeping its
//  IDA address and Lua name.  The four flag readers and the three
//  argument-popping thunks are byte-identical naked asm (see their
//  comments); the three `jmp` thunks (to sub_A108C0 / GetTickRate (sub_673C70)
//  / CGuiMaybeCoreValue) stay documented no-op stubs.
// CreateEntityAt (0x6F6760 - 0x6F68CC) -- the "CreateEntityAt" world builtin (out of scope): no-op stub.
static int CreateEntityAt(void *impl) { (void)impl; return 0; }

// CreateEntityAtPosition (0x6F6B40 - 0x6F6C15) -- the "CreateEntityAtPosition" world builtin (out of scope): no-op stub.
static int CreateEntityAtPosition(void *impl) { (void)impl; return 0; }

// CreateEntityAtEntitysPosition (0x6F68D0 - 0x6F69B5) -- the "CreateEntityAtEntitysPosition" world builtin (out of scope): no-op stub.
static int CreateEntityAtEntitysPosition(void *impl) { (void)impl; return 0; }

// CreateEntityAtPositionWithFacingVector (0x6F69C0 - 0x6F6B3A) -- the "CreateEntityAtPositionWithFacingVector" world builtin (out of scope): no-op stub.
static int CreateEntityAtPositionWithFacingVector(void *impl) { (void)impl; return 0; }

// CreateDogAt (0x6EEDA0 - 0x6EEDC7) -- the "CreateDogAt" world builtin (out of scope): no-op stub.
static int CreateDogAt(void *impl) { (void)impl; return 0; }

// ReloadAI (0x6F57C0 - 0x6F5D2D) -- the "ReloadAI" world builtin (out of scope): no-op stub.
static int ReloadAI(void *impl) { (void)impl; return 0; }

// IsReloadingAI (0x6EEB10 - 0x6EEB17) -- the "IsReloadingAI" builtin: reads the impl flag at +0x263 (`mov al, [ecx+0x263]; retn`, 7 bytes).  Byte-identical.
static int __declspec(naked) IsReloadingAI(void *impl)
{
    (void)impl;   // reads ECX (the impl thiscall object)
    __asm
    {
        mov al, [ecx+0x263]
        retn
    }
}

// ReloadQuestScripts (0x6F3840 - 0x6F3845) -- the "ReloadQuestScripts" world builtin (out of scope): no-op stub.
static int ReloadQuestScripts(void *impl) { (void)impl; return 0; }

// ReloadCameras (0x6F2AC0 - 0x6F2BAE) -- the "ReloadCameras" world builtin (out of scope): no-op stub.
static int ReloadCameras(void *impl) { (void)impl; return 0; }

// DrawTextBuiltin (0x6F5390 - 0x6F5582) -- the "DrawText" world builtin (the bare DrawText name is the windows.h DrawText -> DrawTextA macro, which would overload the Win32 declaration, so the stub takes the Builtin suffix) (out of scope): no-op stub.
static int DrawTextBuiltin(void *impl) { (void)impl; return 0; }

// DrawLine (0x6F1D30 - 0x6F1FD6) -- the "DrawLine" world builtin (out of scope): no-op stub.
static int DrawLine(void *impl) { (void)impl; return 0; }

// DrawCircle (0x6F6C20 - 0x6F6DDB) -- the "DrawCircle" world builtin (out of scope): no-op stub.
static int DrawCircle(void *impl) { (void)impl; return 0; }

// RemoveCircle (0x6F4B80 - 0x6F4C6D) -- the "RemoveCircle" world builtin (out of scope): no-op stub.
static int RemoveCircle(void *impl) { (void)impl; return 0; }

// RemoveAllCircles (0x6F4DF0 - 0x6F4E25) -- the "RemoveAllCircles" world builtin (out of scope): no-op stub.
static int RemoveAllCircles(void *impl) { (void)impl; return 0; }

// Draw3DText (0x6F1FE0 - 0x6F2304) -- the "Draw3DText" world builtin (out of scope): no-op stub.
static int Draw3DText(void *impl) { (void)impl; return 0; }

// Error (0x6F05C0 - 0x6F0682) -- the "Error" world builtin (out of scope): no-op stub.
static int Error(void *impl) { (void)impl; return 0; }

// SetDrawBehaviourNames (0x6EEF10 - 0x6EEF1D) -- the "SetDrawBehaviourNames" world builtin (out of scope): no-op stub.
static int SetDrawBehaviourNames(void *impl) { (void)impl; return 0; }

// SetDrawCombatGroupDebug (0x6EEF20 - 0x6EEF2D) -- the "SetDrawCombatGroupDebug" world builtin (out of scope): no-op stub.
static int SetDrawCombatGroupDebug(void *impl) { (void)impl; return 0; }

// GetDrawBehaviourNames (0x6EEF90 - 0x6EEF97) -- the "GetDrawBehaviourNames" builtin: reads the impl flag at +0x25C (`mov al, [ecx+0x25C]; retn`, 7 bytes).  Byte-identical.
static int __declspec(naked) GetDrawBehaviourNames(void *impl)
{
    (void)impl;   // reads ECX (the impl thiscall object)
    __asm
    {
        mov al, [ecx+0x25C]
        retn
    }
}

// GetDrawCombatGroupDebug (0x6EEFA0 - 0x6EEFA7) -- the "GetDrawCombatGroupDebug" builtin: reads the impl flag at +0x25D (`mov al, [ecx+0x25D]; retn`, 7 bytes).  Byte-identical.
static int __declspec(naked) GetDrawCombatGroupDebug(void *impl)
{
    (void)impl;   // reads ECX (the impl thiscall object)
    __asm
    {
        mov al, [ecx+0x25D]
        retn
    }
}

// AddLuaDebugKeyFunc (0x6F7520 - 0x6F7673) -- the "AddLuaDebugKeyFunc" world builtin (out of scope): no-op stub.
static int AddLuaDebugKeyFunc(void *impl) { (void)impl; return 0; }

// QuitCurrentGameComponent (0x6EF3A0 - 0x6EF3D4) -- the "QuitCurrentGameComponent" world builtin (out of scope): no-op stub.
static int QuitCurrentGameComponent(void *impl) { (void)impl; return 0; }

// SetUpdateGeneralScripts (0x6EEF30 - 0x6EEF3D) -- the "SetUpdateGeneralScripts" world builtin (out of scope): no-op stub.
static int SetUpdateGeneralScripts(void *impl) { (void)impl; return 0; }

// SetUpdateAIScripts (0x6EEF40 - 0x6EEF4D) -- the "SetUpdateAIScripts" world builtin (out of scope): no-op stub.
static int SetUpdateAIScripts(void *impl) { (void)impl; return 0; }

// SetUpdateQuestScripts (0x6EEF50 - 0x6EEF5D) -- the "SetUpdateQuestScripts" world builtin (out of scope): no-op stub.
static int SetUpdateQuestScripts(void *impl) { (void)impl; return 0; }

// GetWorldMapInstance (0x6EEF60 - 0x6EEF65) -- 5-byte thunk (0x6EEF60 - 0x6EEF65): `jmp sub_A108C0`; sub_A108C0 is not implemented anywhere in the project, so this stays a documented no-op stub.
static int GetWorldMapInstance(void *impl) { (void)impl; return 0; }

// CreateEntityFromIDAt (0x6EF700 - 0x6EF7D0) -- the "CreateEntityFromIDAt" world builtin (out of scope): no-op stub.
static int CreateEntityFromIDAt(void *impl) { (void)impl; return 0; }

// CreateEntityFromIDAtPosition (0x6EED10 - 0x6EED9A) -- the "CreateEntityFromIDAtPosition" world builtin (out of scope): no-op stub.
static int CreateEntityFromIDAtPosition(void *impl) { (void)impl; return 0; }

// GetRandomNumber (0x6EEFD0 - 0x6EF00F) -- the "GetRandomNumber" world builtin (out of scope): no-op stub.
static int GetRandomNumber(void *impl) { (void)impl; return 0; }

// GetRandomFloat (0x6EF010 - 0x6EF05B) -- the "GetRandomFloat" world builtin (out of scope): no-op stub.
static int GetRandomFloat(void *impl) { (void)impl; return 0; }

// AddAIScriptFile (0x6F5000 - 0x6F50DE) -- the "AddAIScriptFile" world builtin (out of scope): no-op stub.
static int AddAIScriptFile(void *impl) { (void)impl; return 0; }

// AddQuestScriptFile (0x6F52B0 - 0x6F538E) -- the "AddQuestScriptFile" world builtin (out of scope): no-op stub.
static int AddQuestScriptFile(void *impl) { (void)impl; return 0; }

// AddCameraScriptFile (0x6F50E0 - 0x6F51BE) -- the "AddCameraScriptFile" world builtin (out of scope): no-op stub.
static int AddCameraScriptFile(void *impl) { (void)impl; return 0; }

// SetQuestUpdateFunction (0x6F0410 - 0x6F0492) -- the "SetQuestUpdateFunction" world builtin (out of scope): no-op stub.
static int SetQuestUpdateFunction(void *impl) { (void)impl; return 0; }

// SetQuestConnectedToServerFunction (0x6F0530 - 0x6F05B2) -- the "SetQuestConnectedToServerFunction" world builtin (out of scope): no-op stub.
static int SetQuestConnectedToServerFunction(void *impl) { (void)impl; return 0; }

// SetQuestOnLevelUnloadFunction (0x6F04A0 - 0x6F0522) -- the "SetQuestOnLevelUnloadFunction" world builtin (out of scope): no-op stub.
static int SetQuestOnLevelUnloadFunction(void *impl) { (void)impl; return 0; }

// SetGeneralScriptManager (0x6F19F0 - 0x6F1AC1) -- the "SetGeneralScriptManager" world builtin (out of scope): no-op stub.
static int SetGeneralScriptManager(void *impl) { (void)impl; return 0; }

// RunScript (0x6F4A50 - 0x6F4B7B) -- the "RunScript" world builtin (out of scope): no-op stub.
static int RunScript(void *impl) { (void)impl; return 0; }

// GetNearestHero (0x6EF810 - 0x6EF93A) -- the "GetNearestHero" world builtin (out of scope): no-op stub.
static int GetNearestHero(void *impl) { (void)impl; return 0; }

// GetNearestHeroAndSqDistance (0x6EF940 - 0x6EFA96) -- the "GetNearestHeroAndSqDistance" world builtin (out of scope): no-op stub.
static int GetNearestHeroAndSqDistance(void *impl) { (void)impl; return 0; }

// SetAIManager (0x6F1B70 - 0x6F1D2D) -- the "SetAIManager" world builtin (out of scope): no-op stub.
static int SetAIManager(void *impl) { (void)impl; return 0; }

// J_CGuiMaybeCoreValue (0x6EF060 - 0x6EF065) -- 5-byte thunk (0x6EF060 - 0x6EF065): `jmp CGuiMaybeCoreValue` -- the "GetCurrentWorldFrame" target; CGuiMaybeCoreValue is static in engine/gamemain_gui.cpp (0x659320) so luavm.cpp cannot reach it, and the project has no absolute `jmp XXXh` precedent in any __asm block, so this stays a documented no-op stub.
static int J_CGuiMaybeCoreValue(void *impl) { (void)impl; return 0; }

// IsPlayer (0x6EF100 - 0x6EF122) -- the "IsPlayer" world builtin (out of scope): no-op stub.
static int IsPlayer(void *impl) { (void)impl; return 0; }

// IsHeroGameOwner (0x6EEE70 - 0x6EEE92) -- the "IsHeroGameOwner" world builtin (out of scope): no-op stub.
static int IsHeroGameOwner(void *impl) { (void)impl; return 0; }

// IsDog (0x6F4E30 - 0x6F4E52) -- the "IsDog" world builtin (out of scope): no-op stub.
static int IsDog(void *impl) { (void)impl; return 0; }

// GetLocalHero (0x6EEDF0 - 0x6EEE0A) -- the "GetLocalHero" world builtin (out of scope): no-op stub.
static int GetLocalHero(void *impl) { (void)impl; return 0; }

// GetRemoteHero (0x6EEE10 - 0x6EEE2A) -- the "GetRemoteHero" world builtin (out of scope): no-op stub.
static int GetRemoteHero(void *impl) { (void)impl; return 0; }

// GetGameOwningHero (0x6EEE30 - 0x6EEE4A) -- the "GetGameOwningHero" world builtin (out of scope): no-op stub.
static int GetGameOwningHero(void *impl) { (void)impl; return 0; }

// GetGameOwningHeroFromGameWorld (0x6EEE50 - 0x6EEE63) -- the "GetGameOwningHeroFromGameWorld" world builtin (out of scope): no-op stub.
static int GetGameOwningHeroFromGameWorld(void *impl) { (void)impl; return 0; }

// GetDog (0x6EF7D0 - 0x6EF804) -- the "GetDog" world builtin (out of scope): no-op stub.
static int GetDog(void *impl) { (void)impl; return 0; }

// GetLocalHeroDog (0x6EEEA0 - 0x6EEEBA) -- the "GetLocalHeroDog" world builtin (out of scope): no-op stub.
static int GetLocalHeroDog(void *impl) { (void)impl; return 0; }

// GetRemoteHeroDog (0x6EEEC0 - 0x6EEEDA) -- the "GetRemoteHeroDog" world builtin (out of scope): no-op stub.
static int GetRemoteHeroDog(void *impl) { (void)impl; return 0; }

// GetBreadcrumbEntity (0x6F51C0 - 0x6F52AC) -- the "GetBreadcrumbEntity" world builtin (out of scope): no-op stub.
static int GetBreadcrumbEntity(void *impl) { (void)impl; return 0; }

// GetEntityWithEditorID (0x6EEEE0 - 0x6EEF0B) -- the "GetEntityWithEditorID" world builtin (out of scope): no-op stub.
static int GetEntityWithEditorID(void *impl) { (void)impl; return 0; }

// GetLandscapeHeightAt (0x6EF070 - 0x6EF092) -- the "GetLandscapeHeightAt" world builtin (out of scope): no-op stub.
static int GetLandscapeHeightAt(void *impl) { (void)impl; return 0; }

// GetWaterDepthAt (0x6EF0A0 - 0x6EF0C2) -- the "GetWaterDepthAt" world builtin (out of scope): no-op stub.
static int GetWaterDepthAt(void *impl) { (void)impl; return 0; }

// SetCombatRegister (0x6F2350 - 0x6F25F4) -- the "SetCombatRegister" world builtin (out of scope): no-op stub.
static int SetCombatRegister(void *impl) { (void)impl; return 0; }

// SetXPBonusTable (0x6F2600 - 0x6F276C) -- the "SetXPBonusTable" world builtin (out of scope): no-op stub.
static int SetXPBonusTable(void *impl) { (void)impl; return 0; }

// FNVHash (0x6EEBC0 - 0x6EEBEB) -- the "FNVHash" world builtin (out of scope): no-op stub.
static int FNVHash(void *impl) { (void)impl; return 0; }

// IsLoadedFromSaveGame (0x6EEB20 - 0x6EEB27) -- the "IsLoadedFromSaveGame" builtin: reads the impl flag at +0x262 (`mov al, [ecx+0x262]; retn`, 7 bytes).  Byte-identical.
static int __declspec(naked) IsLoadedFromSaveGame(void *impl)
{
    (void)impl;   // reads ECX (the impl thiscall object)
    __asm
    {
        mov al, [ecx+0x262]
        retn
    }
}

// IsMultiplayerGame (0x6EF690 - 0x6EF6D6) -- the "IsMultiplayerGame" world builtin (out of scope): no-op stub.
static int IsMultiplayerGame(void *impl) { (void)impl; return 0; }

// IsDemoModeActive (0x6EEC30 - 0x6EEC42) -- the "IsDemoModeActive" world builtin (out of scope): no-op stub.
static int IsDemoModeActive(void *impl) { (void)impl; return 0; }

// IsDistanceBetweenThingsUnder (0x6F0690 - 0x6F071D) -- the "IsDistanceBetweenThingsUnder" world builtin (out of scope): no-op stub.
static int IsDistanceBetweenThingsUnder(void *impl) { (void)impl; return 0; }

// IsDistanceBetweenThingsOver (0x6F0720 - 0x6F07AF) -- the "IsDistanceBetweenThingsOver" world builtin (out of scope): no-op stub.
static int IsDistanceBetweenThingsOver(void *impl) { (void)impl; return 0; }

// IsDistanceBetweenThingAndPositionUnder (0x6F07B0 - 0x6F081E) -- the "IsDistanceBetweenThingAndPositionUnder" world builtin (out of scope): no-op stub.
static int IsDistanceBetweenThingAndPositionUnder(void *impl) { (void)impl; return 0; }

// IsDistanceBetweenThingAndPositionUnder2D (0x6EFC20 - 0x6EFCBC) -- the "IsDistanceBetweenThingAndPositionUnder2D" world builtin (out of scope): no-op stub.
static int IsDistanceBetweenThingAndPositionUnder2D(void *impl) { (void)impl; return 0; }

// IsDistanceBetweenThingAndPositionOver (0x6F0820 - 0x6F0890) -- the "IsDistanceBetweenThingAndPositionOver" world builtin (out of scope): no-op stub.
static int IsDistanceBetweenThingAndPositionOver(void *impl) { (void)impl; return 0; }

// GetSquaredDistanceBetweenEntities (0x6F0890 - 0x6F0903) -- the "GetSquaredDistanceBetweenEntities" world builtin (out of scope): no-op stub.
static int GetSquaredDistanceBetweenEntities(void *impl) { (void)impl; return 0; }

// GetDistanceBetweenEntities (0x6F0910 - 0x6F0985) -- the "GetDistanceBetweenEntities" world builtin (out of scope): no-op stub.
static int GetDistanceBetweenEntities(void *impl) { (void)impl; return 0; }

// GetDistanceBetweenEntities2D (0x6EFCC0 - 0x6EFD30) -- the "GetDistanceBetweenEntities2D" world builtin (out of scope): no-op stub.
static int GetDistanceBetweenEntities2D(void *impl) { (void)impl; return 0; }

// GetSquaredDistanceBetweenEntityAndPosition (0x6F0990 - 0x6F09E5) -- the "GetSquaredDistanceBetweenEntityAndPosition" world builtin (out of scope): no-op stub.
static int GetSquaredDistanceBetweenEntityAndPosition(void *impl) { (void)impl; return 0; }

// GetDistanceBetweenEntityAndPosition (0x6F09F0 - 0x6F0A47) -- the "GetDistanceBetweenEntityAndPosition" world builtin (out of scope): no-op stub.
static int GetDistanceBetweenEntityAndPosition(void *impl) { (void)impl; return 0; }

// GetDistanceBetweenEntityAndPosition2D (0x6EFD30 - 0x6EFDAE) -- the "GetDistanceBetweenEntityAndPosition2D" world builtin (out of scope): no-op stub.
static int GetDistanceBetweenEntityAndPosition2D(void *impl) { (void)impl; return 0; }

// GetSquaredDistanceBetweenPositions (0x6F0A50 - 0x6F0A82) -- the "GetSquaredDistanceBetweenPositions" world builtin (out of scope): no-op stub.
static int GetSquaredDistanceBetweenPositions(void *impl) { (void)impl; return 0; }

// GetDistanceBetweenPositions (0x6F0A90 - 0x6F0AC4) -- the "GetDistanceBetweenPositions" world builtin (out of scope): no-op stub.
static int GetDistanceBetweenPositions(void *impl) { (void)impl; return 0; }

// GetDistanceBetweenPositions2D (0x6EFDB0 - 0x6EFE01) -- the "GetDistanceBetweenPositions2D" world builtin (out of scope): no-op stub.
static int GetDistanceBetweenPositions2D(void *impl) { (void)impl; return 0; }

// IsEntityWithinDistanceOfLODCentre (0x6EFE10 - 0x6EFE6C) -- the "IsEntityWithinDistanceOfLODCentre" world builtin (out of scope): no-op stub.
static int IsEntityWithinDistanceOfLODCentre(void *impl) { (void)impl; return 0; }

// GetSquaredDistanceBetweenEntityAndLODCentre (0x6EFE70 - 0x6EFEB4) -- the "GetSquaredDistanceBetweenEntityAndLODCentre" world builtin (out of scope): no-op stub.
static int GetSquaredDistanceBetweenEntityAndLODCentre(void *impl) { (void)impl; return 0; }

// GetSquaredDistanceBetweenPositionAndLODCentre (0x6EF140 - 0x6EF15B) -- the "GetSquaredDistanceBetweenPositionAndLODCentre" world builtin (out of scope): no-op stub.
static int GetSquaredDistanceBetweenPositionAndLODCentre(void *impl) { (void)impl; return 0; }

// IsItSafeToTeleportToPos (0x6F5590 - 0x6F57A9) -- the "IsItSafeToTeleportToPos" world builtin (out of scope): no-op stub.
static int IsItSafeToTeleportToPos(void *impl) { (void)impl; return 0; }

// IsLineOfSightBetweenPositions (0x6EF160 - 0x6EF187) -- the "IsLineOfSightBetweenPositions" world builtin (out of scope): no-op stub.
static int IsLineOfSightBetweenPositions(void *impl) { (void)impl; return 0; }

// IsThingAlmostFacingThing (0x6F2770 - 0x6F27C9) -- the "IsThingAlmostFacingThing" world builtin (out of scope): no-op stub.
static int IsThingAlmostFacingThing(void *impl) { (void)impl; return 0; }

// IsThingAlmostFacingPosition (0x6F0AD0 - 0x6F0B54) -- the "IsThingAlmostFacingPosition" world builtin (out of scope): no-op stub.
static int IsThingAlmostFacingPosition(void *impl) { (void)impl; return 0; }

// IsThingAlmostFacingDirection (0x6EFEC0 - 0x6EFF60) -- the "IsThingAlmostFacingDirection" world builtin (out of scope): no-op stub.
static int IsThingAlmostFacingDirection(void *impl) { (void)impl; return 0; }

// Lerp (0x6EF190 - 0x6EF2B2) -- the "Lerp" world builtin (out of scope): no-op stub.
static int Lerp(void *impl) { (void)impl; return 0; }

// IsEntityHandle (0x6EF330 - 0x6EF370) -- the "IsEntityHandle" world builtin (out of scope): no-op stub.
static int IsEntityHandle(void *impl) { (void)impl; return 0; }

// LoadFileAsString (0x6F28F0 - 0x6F29CF) -- the "LoadFileAsString" world builtin (out of scope): no-op stub.
static int LoadFileAsString(void *impl) { (void)impl; return 0; }

// ReloadGDB (0x6EF2C0 - 0x6EF2E5) -- the "ReloadGDB" world builtin (out of scope): no-op stub.
static int ReloadGDB(void *impl) { (void)impl; return 0; }

// StartPVPGame (0x6EF2F0 - 0x6EF313) -- the "StartPVPGame" world builtin (out of scope): no-op stub.
static int StartPVPGame(void *impl) { (void)impl; return 0; }

// LeavePVPGame (0x6EF320 - 0x6EF328) -- the "LeavePVPGame" world builtin (out of scope): no-op stub.
static int LeavePVPGame(void *impl) { (void)impl; return 0; }

// JmpGetTickRate (0x6EEBA0 - 0x6EEBA5) -- 5-byte thunk: `jmp GetTickRate`
// (sub_673C70, the game tick-rate double getter -- now implemented in
// gamemain_gui.cpp and declared in gamemain.h); the project has no absolute
// `jmp XXXh` precedent in any __asm block, so this stays a documented no-op
// stub.  Named after the thunk (the `Jmp<X>` convention of JmpLHAllocAligned /
// JmpLHFreeAligned) because the target now owns the plain GetTickRate name.
static int JmpGetTickRate(void *impl) { (void)impl; return 0; }

// GetBehaviourGroups (0x6F0D20 - 0x6F143C) -- the "GetBehaviourGroups" world builtin (out of scope): no-op stub.
static int GetBehaviourGroups(void *impl) { (void)impl; return 0; }

// SetupUpdateZones (0x6F8450 - 0x6F87B9) -- the "SetupUpdateZones" world builtin (out of scope): no-op stub.
static int SetupUpdateZones(void *impl) { (void)impl; return 0; }

// IsEntityToCallFunction (0x6F4C90 - 0x6F4DEA) -- the "IsEntityToCallFunction" world builtin (out of scope): no-op stub.
static int IsEntityToCallFunction(void *impl) { (void)impl; return 0; }

// ActivateCamera (0x6EECE0 - 0x6EED02) -- the "ActivateCamera" world builtin (out of scope): no-op stub.
static int ActivateCamera(void *impl) { (void)impl; return 0; }

// GetCurrentCamera (0x6F03E0 - 0x6F0406) -- the "GetCurrentCamera" world builtin (out of scope): no-op stub.
static int GetCurrentCamera(void *impl) { (void)impl; return 0; }

// LogAIBehaviourEvent (0x6EEB60 - 0x6EEB7C) -- the "LogAIBehaviourEvent" world builtin (out of scope): no-op stub.
static int LogAIBehaviourEvent(void *impl) { (void)impl; return 0; }

// LogEvent (0x6EEB80 - 0x6EEB9C) -- the "LogEvent" world builtin (out of scope): no-op stub.
static int LogEvent(void *impl) { (void)impl; return 0; }

// PutEntityInLimbo (0x6F4E60 - 0x6F4FF1) -- the "PutEntityInLimbo" world builtin (out of scope): no-op stub.
static int PutEntityInLimbo(void *impl) { (void)impl; return 0; }

// CreateEntityFromLimbo (0x6F6360 - 0x6F65C5) -- the "CreateEntityFromLimbo" world builtin (out of scope): no-op stub.
static int CreateEntityFromLimbo(void *impl) { (void)impl; return 0; }

// IsEntityUnloaded (0x6F65D0 - 0x6F6753) -- the "IsEntityUnloaded" world builtin (out of scope): no-op stub.
static int IsEntityUnloaded(void *impl) { (void)impl; return 0; }

// IsTagValid (0x6EEC80 - 0x6EECA9) -- the "IsTagValid" world builtin (out of scope): no-op stub.
static int IsTagValid(void *impl) { (void)impl; return 0; }

// IsTagValidGroup (0x6EECB0 - 0x6EECD9) -- the "IsTagValidGroup" world builtin (out of scope): no-op stub.
static int IsTagValidGroup(void *impl) { (void)impl; return 0; }

// GetNumberOfLinesInTextGroup (0x6F5DB0 - 0x6F5E65) -- the "GetNumberOfLinesInTextGroup" world builtin (out of scope): no-op stub.
static int GetNumberOfLinesInTextGroup(void *impl) { (void)impl; return 0; }

// FormatTextTagHash (0x6EF5A0 - 0x6EF687) -- the "FormatTextTagHash" world builtin (out of scope): no-op stub.
static int FormatTextTagHash(void *impl) { (void)impl; return 0; }

// IsToStartGameflowBuiltin (0x6EEBF0 - 0x6EEC22) -- the "IsToStartGameflow" world builtin (sub_615D60 already owns the IsToStartGameflow name -- the engine-Lua bool-get registered by RegisterEngineLuaFunctions) (out of scope): no-op stub.
static int IsToStartGameflowBuiltin(void *impl) { (void)impl; return 0; }

// SetStartupGameflowPosition (0x6F0240 - 0x6F0349) -- the "SetStartupGameflowPosition" world builtin (out of scope): no-op stub.
static int SetStartupGameflowPosition(void *impl) { (void)impl; return 0; }

// WorldNoop_6EEDD0 (0x6EEDD0 - 0x6EEDD3) -- argument-popping thunk (nullsub_24, the "StartMGSProfiler" target: pops 0x10, `retn 10h` + int3, 3 bytes).  Byte-identical.
static int __declspec(naked) WorldNoop_6EEDD0(void *impl)
{
    (void)impl;
    __asm
    {
        retn 0x10
    }
}

// WorldNoop_6EEDE0 (0x6EEDE0 - 0x6EEDE3) -- argument-popping thunk (nullsub_25, the "StopMGSProfiler" target: pops 4, `retn 4` + int3, 3 bytes).  Byte-identical.
static int __declspec(naked) WorldNoop_6EEDE0(void *impl)
{
    (void)impl;
    __asm
    {
        retn 0x4
    }
}

// WorldNoop_6EEFB0 (0x6EEFB0 - 0x6EEFB3) -- argument-popping thunk (nullsub_26, the "AddConsoleKeyShortcut" target: pops 8, `retn 8` + int3, 3 bytes).  Byte-identical.
static int __declspec(naked) WorldNoop_6EEFB0(void *impl)
{
    (void)impl;
    __asm
    {
        retn 0x8
    }
}

// CGuiMaybeCoreValue (0x659320 - 0x659339) -- the "GetWorldFrame" int-get target (the real CGuiMaybeCoreValue is static in engine/gamemain_gui.cpp; the original 0x6F92EA pushes 0x659320 into EngineLuaRegisterIntGet).  Out of scope here: no-op stub.
static int CGuiMaybeCoreValue(void *impl) { (void)impl; return 0; }

// ----------------------------------------------------------------
//  The 47 upvalue marshalling functions
// ----------------------------------------------------------------
//  Each registration's closure embeds one upvalue function (the maker's
//  KoreRegisterBuiltinClosure argument): the argument marshaller the
//  builtin's closure calls before its target.  All 47 open identically --
//  read the top VM stack cell (*(*(*vm+32)-8)): tag 7 (table) -> its +0x10/
//  +0x14 data pair, tag 2 (string) -> its +0x00/+0x04 data pair, otherwise
//  the global nil pair (g_dword_1DBCFE0 / g_dword_1DBCFE4) -- and 18 of
//  them convert through a per-family converter (sub_6FC3F0 / sub_6FCAE0 /
//  sub_702600 / sub_702730 / ...);  the rest marshal extra arguments
//  (KoreGetNumberArg / KoreGetArgStringBytes / KoreGetArgSlot /
//  KoreFormatValue + SetSharedSlot / ReleaseSharedSlot) and push either a
//  {result, tag 1} pair or a tag-3 float, advancing the cursor at vm+28
//  by 8.  VM-internal -- out of scope; each is a documented no-op stub
//  keeping its IDA address.  (KoreRegisterBuiltinClosure is a no-op stub
//  in this build, so the upvalue pointer is discarded and the stubs lose
//  no observable behaviour.)
// DrawTextUpvalue (0x6FBEE0 - 0x6FBF1F) -- shared by the sub_7002E0 family (maker sub_6FE6F0: DrawText / DrawLine / DrawCircle / RemoveCircle / RemoveAllCircles / Draw3DText / AddLuaDebugKeyFunc / SetQuestUpdateFunction / SetQuestConnectedToServerFunction / SetQuestOnLevelUnloadFunction / SetGeneralScriptManager / SetAIManager / Lerp / GetBehaviourGroups / SetupUpdateZones) and the sub_700350 family (maker sub_6FE770: GetNearestHero / GetNearestHeroAndSqDistance / IsEntityHandle / ActivateCamera / FormatTextTagHash).  No-op stub.
static int DrawTextUpvalue(void *vm) { (void)vm; return 0; }

// CreateEntityAtUpvalue (0x701080 - 0x7010DC) -- the sub_705890 family (maker sub_7035D0: CreateEntityAt / CreateEntityAtPosition).  No-op stub.
static int CreateEntityAtUpvalue(void *vm) { (void)vm; return 0; }

// CreateEntityAtEntitysPositionUpvalue (0x7010E0 - 0x70113C) -- the sub_705900 family (maker sub_703650: CreateEntityAtEntitysPosition).  No-op stub.
static int CreateEntityAtEntitysPositionUpvalue(void *vm) { (void)vm; return 0; }

// CreateEntityAtPositionWithFacingVectorUpvalue (0x701140 - 0x70119C) -- the sub_705970 family (maker sub_7036D0: CreateEntityAtPositionWithFacingVector).  No-op stub.
static int CreateEntityAtPositionWithFacingVectorUpvalue(void *vm) { (void)vm; return 0; }

// CreateDogAtUpvalue (0x7011A0 - 0x70122B) -- the sub_7059E0 family (maker sub_703750: CreateDogAt).  No-op stub.
static int CreateDogAtUpvalue(void *vm) { (void)vm; return 0; }

// ReloadAIUpvalue (0x701230 - 0x701272) -- the sub_705A50 family (maker sub_7037D0: ReloadAI / ReloadQuestScripts / ReloadCameras / QuitCurrentGameComponent / ReloadGDB / StartPVPGame / LeavePVPGame / SetStartupGameflowPosition).  No-op stub.
static int ReloadAIUpvalue(void *vm) { (void)vm; return 0; }

// IsMultiplayerGameUpvalue (0x701280 - 0x7012C7) -- the sub_705AC0 family (maker sub_703850: IsMultiplayerGame / IsToStartGameflow) + the inline IsReloadingAI / IsLoadedFromSaveGame blocks (maker sub_703850).  No-op stub.
static int IsMultiplayerGameUpvalue(void *vm) { (void)vm; return 0; }

// ErrorUpvalue (0x7012D0 - 0x701338) -- the sub_705B30 family (maker sub_7038D0: Error / AddAIScriptFile / AddQuestScriptFile / AddCameraScriptFile) + the inline StopMGSProfiler block (maker sub_7038D0).  No-op stub.
static int ErrorUpvalue(void *vm) { (void)vm; return 0; }

// SetDrawBehaviourNamesUpvalue (0x701340 - 0x7013AF) -- the sub_705BA0 family (maker sub_703950: SetDrawBehaviourNames / SetDrawCombatGroupDebug / SetUpdateGeneralScripts / SetUpdateAIScripts / SetUpdateQuestScripts).  No-op stub.
static int SetDrawBehaviourNamesUpvalue(void *vm) { (void)vm; return 0; }

// GetDrawBehaviourNamesUpvalue (0x7013B0 - 0x7013F7) -- the inline GetDrawBehaviourNames / GetDrawCombatGroupDebug blocks (maker sub_7039D0).  No-op stub.
static int GetDrawBehaviourNamesUpvalue(void *vm) { (void)vm; return 0; }

// AddConsoleKeyShortcutUpvalue (0x701400 - 0x70148A) -- the inline AddConsoleKeyShortcut block (maker sub_703A50).  No-op stub.
static int AddConsoleKeyShortcutUpvalue(void *vm) { (void)vm; return 0; }

// GetWorldMapInstanceUpvalue (0x701490 - 0x7014CE) -- the sub_705CF0 family (maker sub_703AD0: GetWorldMapInstance).  No-op stub.
static int GetWorldMapInstanceUpvalue(void *vm) { (void)vm; return 0; }

// StartMGSProfilerUpvalue (0x7014D0 - 0x70152C) -- the inline StartMGSProfiler block (maker sub_703B50).  No-op stub.
static int StartMGSProfilerUpvalue(void *vm) { (void)vm; return 0; }

// CreateEntityFromIDAtUpvalue (0x701530 - 0x70158C) -- the sub_705DD0 family (maker sub_703BD0: CreateEntityFromIDAt / CreateEntityFromIDAtPosition).  No-op stub.
static int CreateEntityFromIDAtUpvalue(void *vm) { (void)vm; return 0; }

// GetRandomNumberUpvalue (0x701590 - 0x701609) -- the sub_705E40 family (maker sub_703C50: GetRandomNumber).  No-op stub.
static int GetRandomNumberUpvalue(void *vm) { (void)vm; return 0; }

// GetRandomFloatUpvalue (0x701610 - 0x70168A) -- the sub_705EB0 family (maker sub_703CD0: GetRandomFloat).  No-op stub.
static int GetRandomFloatUpvalue(void *vm) { (void)vm; return 0; }

// RunScriptUpvalue (0x701690 - 0x7016F8) -- the sub_705F20 family (maker sub_703D50: RunScript).  No-op stub.
static int RunScriptUpvalue(void *vm) { (void)vm; return 0; }

// GetCurrentWorldFrameUpvalue (0x701700 - 0x70174E) -- the sub_705F90 family (maker sub_703DD0: GetCurrentWorldFrame).  No-op stub.
static int GetCurrentWorldFrameUpvalue(void *vm) { (void)vm; return 0; }

// IsPlayerUpvalue (0x701750 - 0x7017C4) -- the sub_706000 family (maker sub_703E50: IsPlayer / IsHeroGameOwner / IsDog).  No-op stub.
static int IsPlayerUpvalue(void *vm) { (void)vm; return 0; }

// GetLocalHeroUpvalue (0x7017D0 - 0x701810) -- the sub_706070 family (maker sub_703ED0: GetLocalHero / GetRemoteHero / GetGameOwningHero / GetGameOwningHeroFromGameWorld / GetLocalHeroDog / GetRemoteHeroDog / GetBreadcrumbEntity).  No-op stub.
static int GetLocalHeroUpvalue(void *vm) { (void)vm; return 0; }

// GetDogUpvalue (0x701810 - 0x70187D) -- the sub_7060E0 family (maker sub_703F50: GetDog).  No-op stub.
static int GetDogUpvalue(void *vm) { (void)vm; return 0; }

// GetEntityWithEditorIDUpvalue (0x701880 - 0x7018F9) -- the sub_706150 family (maker sub_703FD0: GetEntityWithEditorID).  No-op stub.
static int GetEntityWithEditorIDUpvalue(void *vm) { (void)vm; return 0; }

// GetLandscapeHeightAtUpvalue (0x701900 - 0x70197B) -- the sub_7061C0 family (maker sub_704050: GetLandscapeHeightAt / GetWaterDepthAt).  No-op stub.
static int GetLandscapeHeightAtUpvalue(void *vm) { (void)vm; return 0; }

// FNVHashUpvalue (0x701980 - 0x7019DC) -- the sub_706230 family (maker sub_7040D0: FNVHash).  No-op stub.
static int FNVHashUpvalue(void *vm) { (void)vm; return 0; }

// IsDemoModeActiveUpvalue (0x7019E0 - 0x701A49) -- the inline IsDemoModeActive block (maker sub_704150).  No-op stub.
static int IsDemoModeActiveUpvalue(void *vm) { (void)vm; return 0; }

// IsDistanceBetweenThingsUnderUpvalue (0x701A50 - 0x701AAC) -- the sub_706310 family (maker sub_7041D0: IsDistanceBetweenThingsUnder / IsDistanceBetweenThingsOver / IsThingAlmostFacingThing).  No-op stub.
static int IsDistanceBetweenThingsUnderUpvalue(void *vm) { (void)vm; return 0; }

// IsDistanceBetweenThingAndPositionUnderUpvalue (0x701AB0 - 0x701B0C) -- the sub_706380 family (maker sub_704250: IsDistanceBetweenThingAndPositionUnder / IsDistanceBetweenThingAndPositionUnder2D / IsDistanceBetweenThingAndPositionOver / IsThingAlmostFacingPosition / IsThingAlmostFacingDirection).  No-op stub.
static int IsDistanceBetweenThingAndPositionUnderUpvalue(void *vm) { (void)vm; return 0; }

// GetSquaredDistanceBetweenEntitiesUpvalue (0x701B10 - 0x701B6C) -- the sub_7063F0 family (maker sub_7042D0: GetSquaredDistanceBetweenEntities / GetDistanceBetweenEntities / GetDistanceBetweenEntities2D).  No-op stub.
static int GetSquaredDistanceBetweenEntitiesUpvalue(void *vm) { (void)vm; return 0; }

// GetSquaredDistanceBetweenEntityAndPositionUpvalue (0x701B70 - 0x701BCC) -- the sub_706460 family (maker sub_704350: GetSquaredDistanceBetweenEntityAndPosition / GetDistanceBetweenEntityAndPosition / GetDistanceBetweenEntityAndPosition2D).  No-op stub.
static int GetSquaredDistanceBetweenEntityAndPositionUpvalue(void *vm) { (void)vm; return 0; }

// GetSquaredDistanceBetweenPositionsUpvalue (0x701BD0 - 0x701C2C) -- the inline GetSquaredDistanceBetweenPositions / GetDistanceBetweenPositions / GetDistanceBetweenPositions2D blocks (maker sub_7043D0).  No-op stub.
static int GetSquaredDistanceBetweenPositionsUpvalue(void *vm) { (void)vm; return 0; }

// IsEntityWithinDistanceOfLODCentreUpvalue (0x701C30 - 0x701CC0) -- the sub_706540 family (maker sub_704450: IsEntityWithinDistanceOfLODCentre).  No-op stub.
static int IsEntityWithinDistanceOfLODCentreUpvalue(void *vm) { (void)vm; return 0; }

// GetSquaredDistanceBetweenEntityAndLODCentreUpvalue (0x701CC0 - 0x701D3B) -- the sub_7065B0 family (maker sub_7044D0: GetSquaredDistanceBetweenEntityAndLODCentre).  No-op stub.
static int GetSquaredDistanceBetweenEntityAndLODCentreUpvalue(void *vm) { (void)vm; return 0; }

// GetSquaredDistanceBetweenPositionAndLODCentreUpvalue (0x701D40 - 0x701DBB) -- the sub_706620 family (maker sub_704550: GetSquaredDistanceBetweenPositionAndLODCentre).  No-op stub.
static int GetSquaredDistanceBetweenPositionAndLODCentreUpvalue(void *vm) { (void)vm; return 0; }

// IsItSafeToTeleportToPosUpvalue (0x701DC0 - 0x701E1C) -- the sub_706690 family (maker sub_7045D0: IsItSafeToTeleportToPos).  No-op stub.
static int IsItSafeToTeleportToPosUpvalue(void *vm) { (void)vm; return 0; }

// IsLineOfSightBetweenPositionsUpvalue (0x701E20 - 0x701E7C) -- the sub_706700 family (maker sub_704650: IsLineOfSightBetweenPositions).  No-op stub.
static int IsLineOfSightBetweenPositionsUpvalue(void *vm) { (void)vm; return 0; }

// GetTickRateUpvalue (0x701E80 - 0x701ED0) -- the sub_706770 family (maker sub_7046D0: GetTickRate).  No-op stub.
static int GetTickRateUpvalue(void *vm) { (void)vm; return 0; }

// IsEntityToCallFunctionUpvalue (0x701ED0 - 0x701F57) -- the sub_7067E0 family (maker sub_704750: IsEntityToCallFunction).  No-op stub.
static int IsEntityToCallFunctionUpvalue(void *vm) { (void)vm; return 0; }

// LogEventUpvalue (0x701F60 - 0x701FE4) -- the sub_706850 family (maker sub_7047D0: LogEvent).  No-op stub.
static int LogEventUpvalue(void *vm) { (void)vm; return 0; }

// PutEntityInLimboUpvalue (0x701FF0 - 0x702070) -- the sub_7068C0 family (maker sub_704850: PutEntityInLimbo).  No-op stub.
static int PutEntityInLimboUpvalue(void *vm) { (void)vm; return 0; }

// CreateEntityFromLimboUpvalue (0x702070 - 0x7020CC) -- the sub_706930 family (maker sub_7048D0: CreateEntityFromLimbo).  No-op stub.
static int CreateEntityFromLimboUpvalue(void *vm) { (void)vm; return 0; }

// IsEntityUnloadedUpvalue (0x7020D0 - 0x702143) -- the sub_7069A0 family (maker sub_704950: IsEntityUnloaded).  No-op stub.
static int IsEntityUnloadedUpvalue(void *vm) { (void)vm; return 0; }

// IsTagValidUpvalue (0x702150 - 0x7021D4) -- the sub_706A10 family (maker sub_7049D0: IsTagValid / IsTagValidGroup).  No-op stub.
static int IsTagValidUpvalue(void *vm) { (void)vm; return 0; }

// GetNumberOfLinesInTextGroupUpvalue (0x7021E0 - 0x702267) -- the sub_706A80 family (maker sub_704A50: GetNumberOfLinesInTextGroup).  No-op stub.
static int GetNumberOfLinesInTextGroupUpvalue(void *vm) { (void)vm; return 0; }

// SetCombatRegisterUpvalue (0x706EA0 - 0x706EFC) -- the sub_708DF0 family (maker sub_7077D0: SetCombatRegister / SetXPBonusTable).  No-op stub.
static int SetCombatRegisterUpvalue(void *vm) { (void)vm; return 0; }

// LoadFileAsStringUpvalue (0x706F00 - 0x706F5C) -- the sub_708E60 family (maker sub_707850: LoadFileAsString).  No-op stub.
static int LoadFileAsStringUpvalue(void *vm) { (void)vm; return 0; }

// GetCurrentCameraUpvalue (0x706F60 - 0x706FBC) -- the sub_708ED0 family (maker sub_7078D0: GetCurrentCamera).  No-op stub.
static int GetCurrentCameraUpvalue(void *vm) { (void)vm; return 0; }

// LogAIBehaviourEventUpvalue (0x706FC0 - 0x70701C) -- the sub_708F40 family (maker sub_707950: LogAIBehaviourEvent).  No-op stub.
static int LogAIBehaviourEventUpvalue(void *vm) { (void)vm; return 0; }

// ----------------------------------------------------------------
//  RegisterWorldBuiltin -- the one shared registration body
// ----------------------------------------------------------------
//  The original registers the 99 helper-reached builtins through 43
//  distinct 98-byte registration helpers (sub_7002E0 / sub_700350 /
//  sub_705890 ... sub_706A80 / sub_708DF0 / sub_708E60 / sub_708ED0 /
//  sub_708F40) and the 11 inline closure blocks through 7 distinct
//  116-byte closure makers (sub_703850 / sub_7038D0 / sub_7039D0 /
//  sub_703A50 / sub_703B50 / sub_704150 / sub_7043D0);  every helper is
//  a byte-shape clone differing only in which maker it calls, and every
//  maker differs only in which upvalue function it embeds.  Following
//  the in-repo EngineLuaRegisterNamedClosure precedent (the five 124-byte
//  RegisterEngineTest helpers collapsed into one shared body), the whole
//  family collapses into this one function -- each call site supplies its
//  own upvalue function pointer, and the original's per-site helper /
//  maker addresses are kept in the call-site comments below.
//
//  The body (verified against sub_705890 / sub_7035D0 and the inline
//  blocks): value = pair[0] (the {value, ctrl} context pair; bail when
//  null) -- the value-stack buffer object; cursor = buffer[+0x1C]; fetch
//  the builtin's value cell over the module's +0xCC global pair
//  (KoreGlobalGetByIntPair, sub_5DF650) into the cursor and advance the
//  cursor by 8; take the 8-byte value-array slot (KoreValueArraySlot,
//  sub_5DC450) and store {impl, fn} -- the object the closure's thiscall
//  receives plus the builtin target; install the builtin closure with the
//  upvalue (KoreRegisterBuiltinClosure, sub_5FD310, 1 upvalue); store the
//  name (EngineLuaStoreGlobalName, sub_67C540) and the builtin name
//  (KoreRegisterBuiltinName, sub_4076D0, -2); roll the cursor back;
//  return pair[0] (every caller discards it).
//
// [NOT byte-identical] -- the collapsed reconstruction of the 43 helper +
// 7 maker clones; the original's makers compile the {impl, fn} stores
// through memcpy_s, and the helper rolls the cursor back with
// `add dword ptr [esi+1Ch], -8` instead of writing the saved value.
static int RegisterWorldBuiltin(int *pair, const char *name, int impl, int fn, int upvalue)
{
    int value = pair[0];
    if (value != 0)
    {
        int *table = *(int **)value;          // the value-stack buffer object
        int  cursor = *(int *)(table + 0x1C);
        KoreGlobalGetByIntPair((int)table, (int)*(int **)table + 204,
                               pair[1], (int *)cursor);                    // sub_5DF650
        *(int *)(table + 0x1C) = cursor + 8;
        int *slot = (int *)KoreValueArraySlot(table, 8);                   // sub_5DC450
        slot[0] = impl;
        slot[1] = fn;
        KoreRegisterBuiltinClosure((int)table, upvalue, 1);                // sub_5FD310
        EngineLuaStoreGlobalName((DWORD *)pair, (DWORD *)table, name);     // sub_67C540
        KoreRegisterBuiltinName((int)table, -2, name);                     // sub_4076D0
        *(int *)(table + 0x1C) = cursor;                                   // roll back
    }
    return value;
}

//  CLuaManagerImplRegisterWorld  (0x6F87C0 - 0x6F9682)  -- the world/entity
//  registration pass of the serialise run.  Builds the "Debug" table pair
//  (EngineLuaDebugTable, sub_633E70), registers the 29 Debug-table builtins
//  over it, then the module's global pair (EngineLuaGlobalTable, sub_67C390
//  -- called mid-function at 0x6F8C27) and the 64 module-global builtins
//  over it, then the 7 subtables "Timing" / "AIManagerCFunctions" /
//  "CameraManager" (the g_slot_1DCA570 name) / "Logging" / "ScriptFunction" /
//  "Text" / "QuestTracker" (EngineLuaEnsureTable, sub_67C2B0) with their 17
//  builtin registrations + the "GetWorldFrame" int-get on the Timing table
//  (EngineLuaRegisterIntGet, sub_618590), and finally releases the nine
//  {value, ctrl} pairs.  The 110 builtin registrations are 99 registration
//  helper calls + 11 inline closure blocks -- all collapsed into
//  RegisterWorldBuiltin above (see its family comment).  thiscall (the impl
//  in ECX) + one stack arg (the impl's +0 word = the Lua module); sole
//  caller CLuaManagerImplInitialiseSerialise (0x6F9696).
//
//  int CLuaManagerImplRegisterWorld(void *impl, int luaModule)
//
// [NOT byte-identical] placement-dependent (the ~118 relative calls), it refs
// the high-VA .rdata name strings, and the original's ___security_cookie /
// __security_check_cookie prologue is not reproduced.  The original keeps the
// nine pairs as adjacent stack locals (var_4C .. var_C) and releases them in
// the order QuestTracker / Text / ScriptFunction / Logging / CameraManager /
// AIManagerCFunctions / Timing / _G / Debug, the compiler having merged each
// pair's zeroing into the NEXT block's prologue (not reproduced -- each
// release is followed by its own zeroing); the Debug pair is never zeroed and
// its ctrl supplies the return value.
static int CLuaManagerImplRegisterWorld(void *impl, int luaModule)
{
    // the two table pairs (the original's var_44 / var_4C stack locals)
    int debugPair[2];
    int globalPair[2];
    // the subtable pairs (the original's var_C .. var_14 stack locals)
    int timingPair[2];
    int aiManagerPair[2];
    int cameraManagerPair[2];
    int loggingPair[2];
    int scriptFunctionPair[2];
    int textPair[2];
    int questTrackerPair[2];

    // ---- the Debug-table builtins (0x6F87EE - 0x6F8C15) ----
    EngineLuaDebugTable((DWORD *)debugPair, luaModule);            // sub_633E70 (0x6F87E6)

    RegisterWorldBuiltin(debugPair, "CreateEntityAt", (int)impl, (int)CreateEntityAt, (int)CreateEntityAtUpvalue);   // sub_705890 (0x6F87FD)
    RegisterWorldBuiltin(debugPair, "CreateEntityAtPosition", (int)impl, (int)CreateEntityAtPosition, (int)CreateEntityAtUpvalue);   // sub_705890 (0x6F8811)
    RegisterWorldBuiltin(debugPair, "CreateEntityAtEntitysPosition", (int)impl, (int)CreateEntityAtEntitysPosition, (int)CreateEntityAtEntitysPositionUpvalue);   // sub_705900 (0x6F8825)
    RegisterWorldBuiltin(debugPair, "CreateEntityAtPositionWithFacingVector", (int)impl, (int)CreateEntityAtPositionWithFacingVector, (int)CreateEntityAtPositionWithFacingVectorUpvalue);   // sub_705970 (0x6F8839)
    RegisterWorldBuiltin(debugPair, "CreateDogAt", (int)impl, (int)CreateDogAt, (int)CreateDogAtUpvalue);   // sub_7059E0 (0x6F884D)
    RegisterWorldBuiltin(debugPair, "ReloadAI", (int)impl, (int)ReloadAI, (int)ReloadAIUpvalue);   // sub_705A50 (0x6F8861)
    RegisterWorldBuiltin(debugPair, "IsReloadingAI", (int)impl, (int)IsReloadingAI, (int)IsMultiplayerGameUpvalue);   // inline block (maker sub_703850, 0x6F88A5)
    RegisterWorldBuiltin(debugPair, "ReloadQuestScripts", (int)impl, (int)ReloadQuestScripts, (int)ReloadAIUpvalue);   // sub_705A50 (0x6F88E0)
    RegisterWorldBuiltin(debugPair, "ReloadCameras", (int)impl, (int)ReloadCameras, (int)ReloadAIUpvalue);   // sub_705A50 (0x6F88F4)
    RegisterWorldBuiltin(debugPair, "DrawText", (int)impl, (int)DrawTextBuiltin, (int)DrawTextUpvalue);   // sub_7002E0 (0x6F8908)
    RegisterWorldBuiltin(debugPair, "DrawLine", (int)impl, (int)DrawLine, (int)DrawTextUpvalue);   // sub_7002E0 (0x6F891C)
    RegisterWorldBuiltin(debugPair, "DrawCircle", (int)impl, (int)DrawCircle, (int)DrawTextUpvalue);   // sub_7002E0 (0x6F8930)
    RegisterWorldBuiltin(debugPair, "RemoveCircle", (int)impl, (int)RemoveCircle, (int)DrawTextUpvalue);   // sub_7002E0 (0x6F8944)
    RegisterWorldBuiltin(debugPair, "RemoveAllCircles", (int)impl, (int)RemoveAllCircles, (int)DrawTextUpvalue);   // sub_7002E0 (0x6F8958)
    RegisterWorldBuiltin(debugPair, "Draw3DText", (int)impl, (int)Draw3DText, (int)DrawTextUpvalue);   // sub_7002E0 (0x6F896C)
    RegisterWorldBuiltin(debugPair, "Error", (int)impl, (int)Error, (int)ErrorUpvalue);   // sub_705B30 (0x6F8980)
    RegisterWorldBuiltin(debugPair, "SetDrawBehaviourNames", (int)impl, (int)SetDrawBehaviourNames, (int)SetDrawBehaviourNamesUpvalue);   // sub_705BA0 (0x6F8994)
    RegisterWorldBuiltin(debugPair, "SetDrawCombatGroupDebug", (int)impl, (int)SetDrawCombatGroupDebug, (int)SetDrawBehaviourNamesUpvalue);   // sub_705BA0 (0x6F89A8)
    RegisterWorldBuiltin(debugPair, "GetDrawBehaviourNames", (int)impl, (int)GetDrawBehaviourNames, (int)GetDrawBehaviourNamesUpvalue);   // inline block (maker sub_7039D0, 0x6F89E9)
    RegisterWorldBuiltin(debugPair, "GetDrawCombatGroupDebug", (int)impl, (int)GetDrawCombatGroupDebug, (int)GetDrawBehaviourNamesUpvalue);   // inline block (maker sub_7039D0, 0x6F8A4B)
    RegisterWorldBuiltin(debugPair, "AddLuaDebugKeyFunc", (int)impl, (int)AddLuaDebugKeyFunc, (int)DrawTextUpvalue);   // sub_7002E0 (0x6F8A86)
    RegisterWorldBuiltin(debugPair, "QuitCurrentGameComponent", (int)impl, (int)QuitCurrentGameComponent, (int)ReloadAIUpvalue);   // sub_705A50 (0x6F8A9A)
    RegisterWorldBuiltin(debugPair, "AddConsoleKeyShortcut", (int)impl, (int)WorldNoop_6EEFB0, (int)AddConsoleKeyShortcutUpvalue);   // inline block (maker sub_703A50, 0x6F8AD7)
    RegisterWorldBuiltin(debugPair, "SetUpdateGeneralScripts", (int)impl, (int)SetUpdateGeneralScripts, (int)SetDrawBehaviourNamesUpvalue);   // sub_705BA0 (0x6F8B12)
    RegisterWorldBuiltin(debugPair, "SetUpdateAIScripts", (int)impl, (int)SetUpdateAIScripts, (int)SetDrawBehaviourNamesUpvalue);   // sub_705BA0 (0x6F8B26)
    RegisterWorldBuiltin(debugPair, "SetUpdateQuestScripts", (int)impl, (int)SetUpdateQuestScripts, (int)SetDrawBehaviourNamesUpvalue);   // sub_705BA0 (0x6F8B3A)
    RegisterWorldBuiltin(debugPair, "GetWorldMapInstance", (int)impl, (int)GetWorldMapInstance, (int)GetWorldMapInstanceUpvalue);   // sub_705CF0 (0x6F8B4E)
    RegisterWorldBuiltin(debugPair, "StartMGSProfiler", (int)impl, (int)WorldNoop_6EEDD0, (int)StartMGSProfilerUpvalue);   // inline block (maker sub_703B50, 0x6F8B8F)
    RegisterWorldBuiltin(debugPair, "StopMGSProfiler", (int)impl, (int)WorldNoop_6EEDE0, (int)ErrorUpvalue);   // inline block (maker sub_7038D0, 0x6F8BF1)
    // ---- the module-global builtins (0x6F8C27 - 0x6F92BE) ----
    EngineLuaGlobalTable(globalPair, luaModule);                   // sub_67C390 (0x6F8C27)

    RegisterWorldBuiltin(globalPair, "CreateEntityFromIDAt", (int)impl, (int)CreateEntityFromIDAt, (int)CreateEntityFromIDAtUpvalue);   // sub_705DD0 (0x6F8C3E)
    RegisterWorldBuiltin(globalPair, "CreateEntityFromIDAtPosition", (int)impl, (int)CreateEntityFromIDAtPosition, (int)CreateEntityFromIDAtUpvalue);   // sub_705DD0 (0x6F8C52)
    RegisterWorldBuiltin(globalPair, "GetRandomNumber", (int)impl, (int)GetRandomNumber, (int)GetRandomNumberUpvalue);   // sub_705E40 (0x6F8C66)
    RegisterWorldBuiltin(globalPair, "GetRandomFloat", (int)impl, (int)GetRandomFloat, (int)GetRandomFloatUpvalue);   // sub_705EB0 (0x6F8C7A)
    RegisterWorldBuiltin(globalPair, "AddAIScriptFile", (int)impl, (int)AddAIScriptFile, (int)ErrorUpvalue);   // sub_705B30 (0x6F8C8E)
    RegisterWorldBuiltin(globalPair, "AddQuestScriptFile", (int)impl, (int)AddQuestScriptFile, (int)ErrorUpvalue);   // sub_705B30 (0x6F8CA2)
    RegisterWorldBuiltin(globalPair, "AddCameraScriptFile", (int)impl, (int)AddCameraScriptFile, (int)ErrorUpvalue);   // sub_705B30 (0x6F8CB6)
    RegisterWorldBuiltin(globalPair, "SetQuestUpdateFunction", (int)impl, (int)SetQuestUpdateFunction, (int)DrawTextUpvalue);   // sub_7002E0 (0x6F8CCA)
    RegisterWorldBuiltin(globalPair, "SetQuestConnectedToServerFunction", (int)impl, (int)SetQuestConnectedToServerFunction, (int)DrawTextUpvalue);   // sub_7002E0 (0x6F8CDE)
    RegisterWorldBuiltin(globalPair, "SetQuestOnLevelUnloadFunction", (int)impl, (int)SetQuestOnLevelUnloadFunction, (int)DrawTextUpvalue);   // sub_7002E0 (0x6F8CF2)
    RegisterWorldBuiltin(globalPair, "SetGeneralScriptManager", (int)impl, (int)SetGeneralScriptManager, (int)DrawTextUpvalue);   // sub_7002E0 (0x6F8D06)
    RegisterWorldBuiltin(globalPair, "RunScript", (int)impl, (int)RunScript, (int)RunScriptUpvalue);   // sub_705F20 (0x6F8D1A)
    RegisterWorldBuiltin(globalPair, "GetNearestHero", (int)impl, (int)GetNearestHero, (int)DrawTextUpvalue);   // sub_700350 (0x6F8D2E)
    RegisterWorldBuiltin(globalPair, "GetNearestHeroAndSqDistance", (int)impl, (int)GetNearestHeroAndSqDistance, (int)DrawTextUpvalue);   // sub_700350 (0x6F8D42)
    RegisterWorldBuiltin(globalPair, "SetAIManager", (int)impl, (int)SetAIManager, (int)DrawTextUpvalue);   // sub_7002E0 (0x6F8D56)
    RegisterWorldBuiltin(globalPair, "GetCurrentWorldFrame", (int)impl, (int)J_CGuiMaybeCoreValue, (int)GetCurrentWorldFrameUpvalue);   // sub_705F90 (0x6F8D6A)
    RegisterWorldBuiltin(globalPair, "IsPlayer", (int)impl, (int)IsPlayer, (int)IsPlayerUpvalue);   // sub_706000 (0x6F8D7E)
    RegisterWorldBuiltin(globalPair, "IsHeroGameOwner", (int)impl, (int)IsHeroGameOwner, (int)IsPlayerUpvalue);   // sub_706000 (0x6F8D92)
    RegisterWorldBuiltin(globalPair, "IsDog", (int)impl, (int)IsDog, (int)IsPlayerUpvalue);   // sub_706000 (0x6F8DA6)
    RegisterWorldBuiltin(globalPair, "GetLocalHero", (int)impl, (int)GetLocalHero, (int)GetLocalHeroUpvalue);   // sub_706070 (0x6F8DBA)
    RegisterWorldBuiltin(globalPair, "GetRemoteHero", (int)impl, (int)GetRemoteHero, (int)GetLocalHeroUpvalue);   // sub_706070 (0x6F8DCE)
    RegisterWorldBuiltin(globalPair, "GetGameOwningHero", (int)impl, (int)GetGameOwningHero, (int)GetLocalHeroUpvalue);   // sub_706070 (0x6F8DE2)
    RegisterWorldBuiltin(globalPair, "GetGameOwningHeroFromGameWorld", (int)impl, (int)GetGameOwningHeroFromGameWorld, (int)GetLocalHeroUpvalue);   // sub_706070 (0x6F8DF6)
    RegisterWorldBuiltin(globalPair, "GetDog", (int)impl, (int)GetDog, (int)GetDogUpvalue);   // sub_7060E0 (0x6F8E0A)
    RegisterWorldBuiltin(globalPair, "GetLocalHeroDog", (int)impl, (int)GetLocalHeroDog, (int)GetLocalHeroUpvalue);   // sub_706070 (0x6F8E1E)
    RegisterWorldBuiltin(globalPair, "GetRemoteHeroDog", (int)impl, (int)GetRemoteHeroDog, (int)GetLocalHeroUpvalue);   // sub_706070 (0x6F8E32)
    RegisterWorldBuiltin(globalPair, "GetBreadcrumbEntity", (int)impl, (int)GetBreadcrumbEntity, (int)GetLocalHeroUpvalue);   // sub_706070 (0x6F8E46)
    RegisterWorldBuiltin(globalPair, "GetEntityWithEditorID", (int)impl, (int)GetEntityWithEditorID, (int)GetEntityWithEditorIDUpvalue);   // sub_706150 (0x6F8E5A)
    RegisterWorldBuiltin(globalPair, "GetLandscapeHeightAt", (int)impl, (int)GetLandscapeHeightAt, (int)GetLandscapeHeightAtUpvalue);   // sub_7061C0 (0x6F8E6E)
    RegisterWorldBuiltin(globalPair, "GetWaterDepthAt", (int)impl, (int)GetWaterDepthAt, (int)GetLandscapeHeightAtUpvalue);   // sub_7061C0 (0x6F8E82)
    RegisterWorldBuiltin(globalPair, "SetCombatRegister", (int)impl, (int)SetCombatRegister, (int)SetCombatRegisterUpvalue);   // sub_708DF0 (0x6F8E96)
    RegisterWorldBuiltin(globalPair, "SetXPBonusTable", (int)impl, (int)SetXPBonusTable, (int)SetCombatRegisterUpvalue);   // sub_708DF0 (0x6F8EAA)
    RegisterWorldBuiltin(globalPair, "FNVHash", (int)impl, (int)FNVHash, (int)FNVHashUpvalue);   // sub_706230 (0x6F8EBE)
    RegisterWorldBuiltin(globalPair, "IsLoadedFromSaveGame", (int)impl, (int)IsLoadedFromSaveGame, (int)IsMultiplayerGameUpvalue);   // inline block (maker sub_703850, 0x6F8EFB)
    RegisterWorldBuiltin(globalPair, "IsMultiplayerGame", (int)impl, (int)IsMultiplayerGame, (int)IsMultiplayerGameUpvalue);   // sub_705AC0 (0x6F8F36)
    RegisterWorldBuiltin(globalPair, "IsDemoModeActive", (int)impl, (int)IsDemoModeActive, (int)IsDemoModeActiveUpvalue);   // inline block (maker sub_704150, 0x6F8F73)
    RegisterWorldBuiltin(globalPair, "IsDistanceBetweenThingsUnder", (int)impl, (int)IsDistanceBetweenThingsUnder, (int)IsDistanceBetweenThingsUnderUpvalue);   // sub_706310 (0x6F8FAE)
    RegisterWorldBuiltin(globalPair, "IsDistanceBetweenThingsOver", (int)impl, (int)IsDistanceBetweenThingsOver, (int)IsDistanceBetweenThingsUnderUpvalue);   // sub_706310 (0x6F8FC2)
    RegisterWorldBuiltin(globalPair, "IsDistanceBetweenThingAndPositionUnder", (int)impl, (int)IsDistanceBetweenThingAndPositionUnder, (int)IsDistanceBetweenThingAndPositionUnderUpvalue);   // sub_706380 (0x6F8FD6)
    RegisterWorldBuiltin(globalPair, "IsDistanceBetweenThingAndPositionUnder2D", (int)impl, (int)IsDistanceBetweenThingAndPositionUnder2D, (int)IsDistanceBetweenThingAndPositionUnderUpvalue);   // sub_706380 (0x6F8FEA)
    RegisterWorldBuiltin(globalPair, "IsDistanceBetweenThingAndPositionOver", (int)impl, (int)IsDistanceBetweenThingAndPositionOver, (int)IsDistanceBetweenThingAndPositionUnderUpvalue);   // sub_706380 (0x6F8FFE)
    RegisterWorldBuiltin(globalPair, "GetSquaredDistanceBetweenEntities", (int)impl, (int)GetSquaredDistanceBetweenEntities, (int)GetSquaredDistanceBetweenEntitiesUpvalue);   // sub_7063F0 (0x6F9012)
    RegisterWorldBuiltin(globalPair, "GetDistanceBetweenEntities", (int)impl, (int)GetDistanceBetweenEntities, (int)GetSquaredDistanceBetweenEntitiesUpvalue);   // sub_7063F0 (0x6F9026)
    RegisterWorldBuiltin(globalPair, "GetDistanceBetweenEntities2D", (int)impl, (int)GetDistanceBetweenEntities2D, (int)GetSquaredDistanceBetweenEntitiesUpvalue);   // sub_7063F0 (0x6F903A)
    RegisterWorldBuiltin(globalPair, "GetSquaredDistanceBetweenEntityAndPosition", (int)impl, (int)GetSquaredDistanceBetweenEntityAndPosition, (int)GetSquaredDistanceBetweenEntityAndPositionUpvalue);   // sub_706460 (0x6F904E)
    RegisterWorldBuiltin(globalPair, "GetDistanceBetweenEntityAndPosition", (int)impl, (int)GetDistanceBetweenEntityAndPosition, (int)GetSquaredDistanceBetweenEntityAndPositionUpvalue);   // sub_706460 (0x6F9062)
    RegisterWorldBuiltin(globalPair, "GetDistanceBetweenEntityAndPosition2D", (int)impl, (int)GetDistanceBetweenEntityAndPosition2D, (int)GetSquaredDistanceBetweenEntityAndPositionUpvalue);   // sub_706460 (0x6F9076)
    RegisterWorldBuiltin(globalPair, "GetSquaredDistanceBetweenPositions", (int)impl, (int)GetSquaredDistanceBetweenPositions, (int)GetSquaredDistanceBetweenPositionsUpvalue);   // inline block (maker sub_7043D0, 0x6F90B7)
    RegisterWorldBuiltin(globalPair, "GetDistanceBetweenPositions", (int)impl, (int)GetDistanceBetweenPositions, (int)GetSquaredDistanceBetweenPositionsUpvalue);   // inline block (maker sub_7043D0, 0x6F911D)
    RegisterWorldBuiltin(globalPair, "GetDistanceBetweenPositions2D", (int)impl, (int)GetDistanceBetweenPositions2D, (int)GetSquaredDistanceBetweenPositionsUpvalue);   // inline block (maker sub_7043D0, 0x6F917F)
    RegisterWorldBuiltin(globalPair, "IsEntityWithinDistanceOfLODCentre", (int)impl, (int)IsEntityWithinDistanceOfLODCentre, (int)IsEntityWithinDistanceOfLODCentreUpvalue);   // sub_706540 (0x6F91BA)
    RegisterWorldBuiltin(globalPair, "GetSquaredDistanceBetweenEntityAndLODCentre", (int)impl, (int)GetSquaredDistanceBetweenEntityAndLODCentre, (int)GetSquaredDistanceBetweenEntityAndLODCentreUpvalue);   // sub_7065B0 (0x6F91CE)
    RegisterWorldBuiltin(globalPair, "GetSquaredDistanceBetweenPositionAndLODCentre", (int)impl, (int)GetSquaredDistanceBetweenPositionAndLODCentre, (int)GetSquaredDistanceBetweenPositionAndLODCentreUpvalue);   // sub_706620 (0x6F91E2)
    RegisterWorldBuiltin(globalPair, "IsItSafeToTeleportToPos", (int)impl, (int)IsItSafeToTeleportToPos, (int)IsItSafeToTeleportToPosUpvalue);   // sub_706690 (0x6F91F6)
    RegisterWorldBuiltin(globalPair, "IsLineOfSightBetweenPositions", (int)impl, (int)IsLineOfSightBetweenPositions, (int)IsLineOfSightBetweenPositionsUpvalue);   // sub_706700 (0x6F920A)
    RegisterWorldBuiltin(globalPair, "IsThingAlmostFacingThing", (int)impl, (int)IsThingAlmostFacingThing, (int)IsDistanceBetweenThingsUnderUpvalue);   // sub_706310 (0x6F921E)
    RegisterWorldBuiltin(globalPair, "IsThingAlmostFacingPosition", (int)impl, (int)IsThingAlmostFacingPosition, (int)IsDistanceBetweenThingAndPositionUnderUpvalue);   // sub_706380 (0x6F9232)
    RegisterWorldBuiltin(globalPair, "IsThingAlmostFacingDirection", (int)impl, (int)IsThingAlmostFacingDirection, (int)IsDistanceBetweenThingAndPositionUnderUpvalue);   // sub_706380 (0x6F9246)
    RegisterWorldBuiltin(globalPair, "Lerp", (int)impl, (int)Lerp, (int)DrawTextUpvalue);   // sub_7002E0 (0x6F925A)
    RegisterWorldBuiltin(globalPair, "IsEntityHandle", (int)impl, (int)IsEntityHandle, (int)DrawTextUpvalue);   // sub_700350 (0x6F926E)
    RegisterWorldBuiltin(globalPair, "LoadFileAsString", (int)impl, (int)LoadFileAsString, (int)LoadFileAsStringUpvalue);   // sub_708E60 (0x6F9282)
    RegisterWorldBuiltin(globalPair, "ReloadGDB", (int)impl, (int)ReloadGDB, (int)ReloadAIUpvalue);   // sub_705A50 (0x6F9296)
    RegisterWorldBuiltin(globalPair, "StartPVPGame", (int)impl, (int)StartPVPGame, (int)ReloadAIUpvalue);   // sub_705A50 (0x6F92AA)
    RegisterWorldBuiltin(globalPair, "LeavePVPGame", (int)impl, (int)LeavePVPGame, (int)ReloadAIUpvalue);   // sub_705A50 (0x6F92BE)
    // ---- the subtables (0x6F92C3 - 0x6F94B2) ----
    EngineLuaEnsureTable((DWORD *)globalPair, (DWORD *)&timingPair, "Timing");   // sub_67C2B0 (0x6F92D1)
    RegisterWorldBuiltin(timingPair, "GetTickRate", (int)impl, (int)JmpGetTickRate, (int)GetTickRateUpvalue);   // sub_706770 (0x6F92E5)
    EngineLuaRegisterIntGet(timingPair, "GetWorldFrame", (void *)CGuiMaybeCoreValue);   // sub_618590 (0x6F92F8 -- pushes 0x659320, not the j_CGuiMaybeCoreValue thunk)
    EngineLuaEnsureTable((DWORD *)globalPair, (DWORD *)&aiManagerPair, "AIManagerCFunctions");   // sub_67C2B0 (0x6F930B)
    RegisterWorldBuiltin(aiManagerPair, "GetBehaviourGroups", (int)impl, (int)GetBehaviourGroups, (int)DrawTextUpvalue);   // sub_7002E0 (0x6F931F)
    RegisterWorldBuiltin(aiManagerPair, "SetupUpdateZones", (int)impl, (int)SetupUpdateZones, (int)DrawTextUpvalue);   // sub_7002E0 (0x6F9333)
    RegisterWorldBuiltin(aiManagerPair, "IsEntityToCallFunction", (int)impl, (int)IsEntityToCallFunction, (int)IsEntityToCallFunctionUpvalue);   // sub_7067E0 (0x6F9347)
    EngineLuaEnsureTable((DWORD *)globalPair, (DWORD *)&cameraManagerPair, GetSlotString(&g_slot_1DCA570));   // sub_67C2B0 (0x6F935E -- the name via the sub_856C20 / g_slot_1DCA570 slot)
    RegisterWorldBuiltin(cameraManagerPair, "ActivateCamera", (int)impl, (int)ActivateCamera, (int)DrawTextUpvalue);   // sub_700350 (0x6F9376)
    RegisterWorldBuiltin(cameraManagerPair, "GetCurrentCamera", (int)impl, (int)GetCurrentCamera, (int)GetCurrentCameraUpvalue);   // sub_708ED0 (0x6F938A)
    EngineLuaEnsureTable((DWORD *)globalPair, (DWORD *)&loggingPair, "Logging");   // sub_67C2B0 (0x6F939D)
    RegisterWorldBuiltin(loggingPair, "LogAIBehaviourEvent", (int)impl, (int)LogAIBehaviourEvent, (int)LogAIBehaviourEventUpvalue);   // sub_708F40 (0x6F93B1)
    RegisterWorldBuiltin(loggingPair, "LogEvent", (int)impl, (int)LogEvent, (int)LogEventUpvalue);   // sub_706850 (0x6F93C5)
    EngineLuaEnsureTable((DWORD *)globalPair, (DWORD *)&scriptFunctionPair, "ScriptFunction");   // sub_67C2B0 (0x6F93D8)
    RegisterWorldBuiltin(scriptFunctionPair, "PutEntityInLimbo", (int)impl, (int)PutEntityInLimbo, (int)PutEntityInLimboUpvalue);   // sub_7068C0 (0x6F93EC)
    RegisterWorldBuiltin(scriptFunctionPair, "CreateEntityFromLimbo", (int)impl, (int)CreateEntityFromLimbo, (int)CreateEntityFromLimboUpvalue);   // sub_706930 (0x6F9400)
    RegisterWorldBuiltin(scriptFunctionPair, "IsEntityUnloaded", (int)impl, (int)IsEntityUnloaded, (int)IsEntityUnloadedUpvalue);   // sub_7069A0 (0x6F9414)
    EngineLuaEnsureTable((DWORD *)globalPair, (DWORD *)&textPair, "Text");   // sub_67C2B0 (0x6F9427)
    RegisterWorldBuiltin(textPair, "IsTagValid", (int)impl, (int)IsTagValid, (int)IsTagValidUpvalue);   // sub_706A10 (0x6F943B)
    RegisterWorldBuiltin(textPair, "IsTagValidGroup", (int)impl, (int)IsTagValidGroup, (int)IsTagValidUpvalue);   // sub_706A10 (0x6F944F)
    RegisterWorldBuiltin(textPair, "GetNumberOfLinesInTextGroup", (int)impl, (int)GetNumberOfLinesInTextGroup, (int)GetNumberOfLinesInTextGroupUpvalue);   // sub_706A80 (0x6F9463)
    RegisterWorldBuiltin(textPair, "FormatTextTagHash", (int)impl, (int)FormatTextTagHash, (int)DrawTextUpvalue);   // sub_700350 (0x6F9477)
    EngineLuaEnsureTable((DWORD *)globalPair, (DWORD *)&questTrackerPair, "QuestTracker");   // sub_67C2B0 (0x6F948A)
    RegisterWorldBuiltin(questTrackerPair, "IsToStartGameflow", (int)impl, (int)IsToStartGameflowBuiltin, (int)IsMultiplayerGameUpvalue);   // sub_705AC0 (0x6F949E)
    RegisterWorldBuiltin(questTrackerPair, "SetStartupGameflowPosition", (int)impl, (int)SetStartupGameflowPosition, (int)ReloadAIUpvalue);   // sub_705A50 (0x6F94B2)

    // ---- the epilogue: release the nine pairs (0x6F94B7 - 0x6F967F) ----
    // (each release is the ctrl block's own InterlockedDecrement / dispatch /
    // LHFree -- ReleaseLookupCtrl; the original merged each pair's zeroing
    // into the NEXT block's prologue, which is not reproduced)
    ReleaseLookupCtrl(questTrackerPair[1]);
    questTrackerPair[0] = 0;
    questTrackerPair[1] = 0;

    ReleaseLookupCtrl(textPair[1]);
    textPair[0] = 0;
    textPair[1] = 0;

    ReleaseLookupCtrl(scriptFunctionPair[1]);
    scriptFunctionPair[0] = 0;
    scriptFunctionPair[1] = 0;

    ReleaseLookupCtrl(loggingPair[1]);
    loggingPair[0] = 0;
    loggingPair[1] = 0;

    ReleaseLookupCtrl(cameraManagerPair[1]);
    cameraManagerPair[0] = 0;
    cameraManagerPair[1] = 0;

    ReleaseLookupCtrl(aiManagerPair[1]);
    aiManagerPair[0] = 0;
    aiManagerPair[1] = 0;

    ReleaseLookupCtrl(timingPair[1]);
    timingPair[0] = 0;
    timingPair[1] = 0;

    ReleaseLookupCtrl(globalPair[1]);
    globalPair[0] = 0;
    globalPair[1] = 0;

    // the Debug pair: never zeroed -- its ctrl release result is the return
    // value (the original's final InterlockedDecrement / LHFree eax; the
    // caller discards it, and LHFree is void in this build).
    {
        int result = debugPair[1];
        if (result != 0)
        {
            result = InterlockedDecrement((volatile LONG *)debugPair[1]);
            if (result == 0)
            {
                DWORD *b = (DWORD *)debugPair[1];
                ((void (*)(DWORD))b[1])(b[2]);
                LHFree(b);
            }
        }
        return result;
    }
}

// ---- the CLuaManagerImplRegisterGdb pieces --------------------------------
//  The four "GDB"-table builtin targets and the two upvalue marshallers they
//  are registered with.  As with the 110 world/entity builtins above, the
//  registration machinery is real and the bodies are documented no-op stubs
//  (each keeps its IDA address and Lua name), except GdbGetHashFromString
//  whose body is small and self-contained and is implemented.

// EngineLuaFnUpvalue (0x67B940 - 0x67B96F) -- the upvalue marshaller
// sub_67C6E0 hands KoreRegisterBuiltinClosure for GetRecord /
// RecordExists / RecordExistsInGlobalDatabase: resolve the upvalue's value
// cell over the closure context (the cell at *(ctx+0x20) - 8), read its
// {tag, data} pair (data+0x10 / data+0xC) and -- for tag 7 dispatch
// data's vt[1] (+4), for tag 2 vt[0], else the null pointer -- run the
// resolved function pointer.  No-op stub (the VM value-cell chain is out
// of scope here).
static int EngineLuaFnUpvalue(void *ctx) { (void)ctx; return 0; }

// EngineLuaInvokeFnWithArgString (0xE61210 - 0xE61284) -- the value-
// marshalling thunk of the GDB upvalue marshallers.  cdecl, three stack
// arguments (the resolved target fn, the VM core / closure context, the
// argument index): pull the idx-th VM argument's formatted byte string off
// the stack (KoreGetArgStringBytes, sub_407370), wrap it in a shared slot
// (SetSharedSlot / ReleaseSharedSlot, size -1 = auto), call the target as
// fn(out, slot) -- the GdbGetHashFromString (int *out, F3SharedBuffer **slot)
// shape -- dereference the returned out word as the int result, release the
// slot, and push the {result, tag 2} pair onto the VM value stack (the
// cursor at ctx + 0x1C, advanced by 8).  Returns 1.  The only real caller
// is EngineLuaHashFnUpvalue (sub_E61A60, which always passes idx = 1); a
// jmp thunk at 0xE61780 also targets it.
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  KoreGetArgStringBytes / SetSharedSlot / ReleaseSharedSlot, the indirect
//  call through the target pointer, and the __security_cookie frame).
static const char *KoreGetArgStringBytes(int vm, int idx);   // sub_407370 (defined below)
static int EngineLuaInvokeFnWithArgString(int fn, int ctx, int idx)
{
    const char *bytes = KoreGetArgStringBytes(ctx, idx);
    F3SharedBuffer *slot = 0;
    SetSharedSlot(&slot, bytes, -1);                          // sub_1A01CC0
    int out = 0;
    int *(*fnTarget)(int *, F3SharedBuffer **) =
        (int *(*)(int *, F3SharedBuffer **))fn;
    int *ret = fnTarget(&out, &slot);
    ReleaseSharedSlot(&slot);                                 // sub_1A01320
    int result = *ret;
    int *cursor = *(int **)((char *)ctx + 0x1C);
    cursor[0] = result;
    cursor[1] = 2;
    *(int **)((char *)ctx + 0x1C) = cursor + 2;
    return 1;
}

// EngineLuaHashFnUpvalue (0xE61A60 - 0xE61AB0) -- the same shape for
// GetHashFromString, except the resolved pointer (the value cell's
// data word, or MEMORY[0] for an unknown tag) is run through
// EngineLuaInvokeFnWithArgString(fn, ctx, 1) -- the value-marshalling
// thunk (implemented above).
// No-op stub.
static int EngineLuaHashFnUpvalue(void *ctx) { (void)ctx; return 0; }

// GdbGetRecord (0xE60730 - 0xE6087A) -- the "GetRecord" GDB builtin: over
// the closure's argument cell, format the record name (KoreFormatValue /
// sub_85F340), look it up through the GdbRecordSlotFromName (sub_85F370) /
// CGuiWideSlotBuffer (sub_85F310) / sub_85F410 record-chain and push the
// result (sub_6E7C90).  Out of scope (the record chain helpers are
// VM-internal): no-op stub.
static int GdbGetRecord(void *ctx) { (void)ctx; return 0; }

// GdbRecordExists (0xE5FC40 - 0xE5FD98) -- the "RecordExists" GDB builtin:
// the tag-2 path tests the record ID through GdbReaderRecordFind (sub_1A197C0),
// the tag-4 path formats the name and tests it through the
// SpeechBankPrefixTest / GdbRecordIdFromName (sub_1A196B0) chain, pushing the
// boolean.  Out of scope: no-op stub.
static int GdbRecordExists(void *ctx) { (void)ctx; return 0; }

// GdbRecordExistsInGlobalDatabase (0xE5FDA0 - 0xE5FE4E) -- the
// "RecordExistsInGlobalDatabase" GDB builtin: the tag-2 path tests the
// record ID through sub_1A19700 (the global-database variant), else pushes
// 0.  Out of scope: no-op stub.
static int GdbRecordExistsInGlobalDatabase(void *ctx) { (void)ctx; return 0; }

// GdbGetHashFromString (0xE5FE50 - 0xE5FE7F) -- the "GetHashFromString"
// GDB builtin: the FNV-1a 32-bit hash (the 0x811C9DC5 offset basis, the
// 16777619 prime -- h = c ^ (prime * h) per byte) over the shared slot's
// string, written to *out; returns out (the original's eax).
static int GdbGetHashFromString(int *out, F3SharedBuffer **slot)
{
    unsigned int hash = 0x811C9DC5u;
    const char  *s    = GetSlotString(slot);
    for (; *s != 0; ++s)
        hash = (unsigned char)*s ^ (16777619u * hash);
    *out = (int)hash;
    return (int)(size_t)out;
}

// ----------------------------------------------------------------
//  RegisterFnBuiltin -- the shared registration body
// ----------------------------------------------------------------
//  The original registers the GDB builtins through two 124-byte helpers:
//  sub_67C6E0 (0x67C6E0 - 0x67C75C -- the shared table-pair registration
//  helper, used by ~140 call sites across the sibling register passes) for
//  GetRecord / RecordExists / RecordExistsInGlobalDatabase with the
//  EngineLuaFnUpvalue maker, and sub_E62660 (0xE62660 - 0xE626DC -- the
//  hash variant, used only here) for GetHashFromString with the
//  EngineLuaHashFnUpvalue maker.  The two bodies are byte-shape clones
//  differing only in which maker they embed, so -- following the
//  RegisterWorldBuiltin precedent above -- they collapse into this one
//  function; each call site supplies its own maker pointer.
//
//  The body (verified against sub_67C6E0 / sub_E62660): value = pair[0]
//  (the {value, ctrl} context pair; bail when null) -- the value-stack
//  buffer object; cursor = buffer[+0x1C]; fetch the builtin's value cell
//  over the module's +0xCC global pair (KoreGlobalGetByIntPair, sub_5DF650)
//  into the cursor and advance the cursor by 8; take the 4-byte value-array
//  slot (KoreValueArraySlot, sub_5DC450) and store the builtin target fn
//  (the single-word slot -- the difference from the 8-byte {impl, fn}
//  RegisterWorldBuiltin slot); install the builtin closure with the upvalue
//  (KoreRegisterBuiltinClosure, sub_5FD310, 1 upvalue); store the name
//  (EngineLuaStoreGlobalName, sub_67C540) and the builtin name
//  (KoreRegisterBuiltinName, sub_4076D0, -2); roll the cursor back; return
//  pair[0] (every caller discards it).
//
// [NOT byte-identical] -- the collapsed reconstruction of the two clones;
// the original's helper stores the target through memcpy_s and rolls the
// cursor back with `sub [esi+1Ch], 8`.
static int RegisterFnBuiltin(int *pair, const char *name, int fn, int maker)
{
    int value = pair[0];
    if (value != 0)
    {
        int *table = *(int **)value;          // the value-stack buffer object
        int  cursor = *(int *)(table + 0x1C);
        KoreGlobalGetByIntPair((int)table, (int)*(int **)table + 204,
                               pair[1], (int *)cursor);                    // sub_5DF650
        *(int *)(table + 0x1C) = cursor + 8;
        int *slot = (int *)KoreValueArraySlot(table, 4);                   // sub_5DC450
        slot[0] = fn;
        KoreRegisterBuiltinClosure((int)table, maker, 1);                  // sub_5FD310
        EngineLuaStoreGlobalName((DWORD *)pair, (DWORD *)table, name);     // sub_67C540
        KoreRegisterBuiltinName((int)table, -2, name);                     // sub_4076D0
        *(int *)(table + 0x1C) = cursor;                                   // roll back
    }
    return value;
}

//  CLuaManagerImplRegisterGdb  (0xE60EB0 - 0xE60FA8)  -- the "GDB" table
//  registration pass of the serialise run.  Builds the module's global pair
//  (EngineLuaGlobalTable, sub_67C390), ensures the "GDB" subtable pair over
//  it (EngineLuaEnsureTable, sub_67C2B0) and registers its four builtins
//  (RegisterFnBuiltin: "GetRecord" / "RecordExists" /
//  "RecordExistsInGlobalDatabase" over the EngineLuaFnUpvalue maker and
//  "GetHashFromString" over the EngineLuaHashFnUpvalue maker), then
//  releases the two pairs.  cdecl, one stack argument (the impl's +0 word =
//  the Lua module); sole caller CLuaManagerImplInitialiseSerialise
//  (0x6F969E).
//
//  int CLuaManagerImplRegisterGdb(int luaModule)
//
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// EngineLuaGlobalTable / EngineLuaEnsureTable / RegisterFnBuiltin /
// ReleaseLookupCtrl / InterlockedDecrement / LHFree), it refs the high-VA
// .rdata name strings ("GDB" / "GetRecord" / "RecordExists" /
// "RecordExistsInGlobalDatabase" / "GetHashFromString") and the builtin
// target / maker addresses, and the original's ___security_cookie /
// __security_check_cookie prologue is not reproduced.
//
// The original keeps the two pairs as adjacent stack locals (the GDB pair at
// var_14 / var_10, the global pair at var_C / var_8) and releases them in
// the order GDB / global: each release is the ctrl word's InterlockedDecrement
// and -- at zero -- the value block's release callback (block+4) dispatched
// with its context (block+8) and the block LHFree'd (ReleaseLookupCtrl);
// the GDB pair is zeroed after its release and the global pair's ctrl
// supplies the return value (the caller discards it).
static int CLuaManagerImplRegisterGdb(int luaModule)
{
    int gdbPair[2];      // var_14 / var_10: the "GDB" subtable {value, ctrl} pair
    int globalPair[2];   // var_C  / var_8:  the module-global {value, ctrl} pair

    EngineLuaGlobalTable(globalPair, luaModule);                                // sub_67C390 (0xE60EC9)
    EngineLuaEnsureTable((DWORD *)globalPair, (DWORD *)gdbPair, "GDB");         // sub_67C2B0 (0xE60EDF)

    RegisterFnBuiltin(gdbPair, "GetRecord", (int)GdbGetRecord, (int)EngineLuaFnUpvalue);                      // sub_67C6E0 (0xE60EF2)
    RegisterFnBuiltin(gdbPair, "RecordExists", (int)GdbRecordExists, (int)EngineLuaFnUpvalue);                // sub_67C6E0 (0xE60F05)
    RegisterFnBuiltin(gdbPair, "RecordExistsInGlobalDatabase", (int)GdbRecordExistsInGlobalDatabase, (int)EngineLuaFnUpvalue);  // sub_67C6E0 (0xE60F18)
    RegisterFnBuiltin(gdbPair, "GetHashFromString", (int)GdbGetHashFromString, (int)EngineLuaHashFnUpvalue);  // sub_E62660 (0xE60F2B)

    // ---- the epilogue: release the two pairs (0xE60F30 - 0xE60F95) ----
    ReleaseLookupCtrl((DWORD)gdbPair[1]);       // the GDB pair (block = the ctrl word)
    gdbPair[0] = 0;
    gdbPair[1] = 0;

    // the global pair: never zeroed -- its ctrl release result is the return
    // value (the original's final InterlockedDecrement / LHFree eax; the
    // caller discards it, and LHFree is void in this build).
    {
        int result = globalPair[1];
        if (result != 0)
        {
            result = InterlockedDecrement((volatile LONG *)globalPair[1]);
            if (result == 0)
            {
                DWORD *b = (DWORD *)globalPair[1];
                ((void (*)(DWORD))b[1])(b[2]);
                LHFree(b);
            }
        }
        return result;
    }
}

// ----------------------------------------------------------------
//  CLuaManagerImplRegisterVector2 -- the CTypes metatable family
// ----------------------------------------------------------------
//  Forward declarations for the pieces defined further down this file.
static int    KorePushEmptyTable(int mod, int a2, int a3);                        // sub_5DEC20 (0x5DEC20 - 0x5DEC4D)
static int    KoreLookupSlotByIndex(int mod, int a2);                             // sub_5E18A0 (0x5E18A0 - 0x5E18F3)
static void   KoreBuiltinValueCtrlBlock(DWORD *buffer, const char *name, DWORD *temp, DWORD newCellBase, DWORD tag);   // sub_67C090 (0x67C090 - 0x67C104)

// ----------------------------------------------------------------
//  The CTypes type-table chain (sub_628820 / sub_61A2A0 / sub_6F0230 /
//  sub_6EF3E0) -- how a register pass selects one of the engine's five
//  serialised C types (CI32Vector2 / CVector3 / CVector4 / C2DBoxI /
//  COrientation) and pushes its metatable onto the module value stack.
// ----------------------------------------------------------------

// GetGameEngine is declared in engine/gameengine.h, which this translation
// unit does not include; the compatible prototype keeps the type chain local.
void *GetGameEngine(void);

// CGameEngineGetSerialiseTypesOwner (0x61A2A0 - 0x61A2A7) -- the game engine's
// +0xC0 word (the object that owns the serialise type tables).  thiscall, one
// argument (the engine); 7 bytes in the original (`mov eax,[ecx+0C0h]; retn`).
static void *CGameEngineGetSerialiseTypesOwner(void *obj)
{
    return ((void **)obj)[48];
}

// EngineLuaSerialiseTypePush (0x6EF3E0 - 0x6EF4F1) -- select serialise type
// `kind` out of the type table and push its metatable cell.  thiscall (the
// type-table object in ECX) + two stack arguments (the kind, the module).
// Kinds above 0x13 push an empty {0, tag 0} cell (the cursor steps 8 with the
// tag word zeroed).  Otherwise the table slot at +0x274 + 4*kind is read; a
// -2 sentinel means "not built yet": an empty table is pushed (KorePushEmptyTable,
// sub_5DEC20), the pushed cell is duplicated down one cell, it is named
// "__index" (KoreRegisterBuiltinName, sub_4076D0, -2), the slot is resolved
// (KoreLookupSlotByIndex, sub_5E18A0, 0xFFFFD8F0) and cached back into the
// table.  Finally the module global pair (the module's +0xCC cell) is fetched
// through the slot (KoreGlobalGetByIntPair, sub_5DF650) over the cursor and
// the cursor advances 8.
static int EngineLuaSerialiseTypePush(int *types, int kind, int luaModule)
{
    int *buffer = (int *)luaModule;
    if (kind > 0x13)
    {
        int *cursor = (int *)buffer[7];
        cursor[1] = 0;
        buffer[7] = (int)((char *)cursor + 8);
        return (int)cursor;
    }

    int slot = types[157 + kind];
    if (slot == -2)
    {
        KorePushEmptyTable(luaModule, 0, 0);                          // sub_5DEC20
        int *cursor = (int *)buffer[7];
        cursor[0] = cursor[-2];                                       // duplicate the pushed cell
        cursor[1] = cursor[-1];
        buffer[7] = (int)((char *)cursor + 8);
        KoreRegisterBuiltinName(luaModule, -2, "__index");            // sub_4076D0
        slot = KoreLookupSlotByIndex(luaModule, 0xFFFFD8F0);          // sub_5E18A0
        types[157 + kind] = slot;
    }

    int *cursor = (int *)buffer[7];
    KoreGlobalGetByIntPair(luaModule, buffer[0] + 204, slot, cursor);
    buffer[7] = (int)((char *)cursor + 8);
    return (int)cursor;
}

// SerialiseTypesOwnerTableRef (0x6F0230 - 0x6F0238) -- the tail thunk the type
// chain goes through: ECX = the +0xC0 owner object, so the type table is
// owner[+4] (`mov ecx,[ecx+4]; jmp sub_6EF3E0`, 8 bytes in the original).
static int SerialiseTypesOwnerTableRef(void *owner, int kind, int luaModule)
{
    return EngineLuaSerialiseTypePush((int *)*(int **)owner, kind, luaModule);
}

// EngineLuaSelectSerialiseType (0x628820 - 0x62883E) -- the register-pass
// entry point: fetch the engine, take its +0xC0 serialise-types owner and run
// the sub_6F0230 thunk over the requested kind.  cdecl, two stack arguments
// (the kind, the module); 93 callers across the register passes.
static int EngineLuaSelectSerialiseType(int kind, int luaModule)
{
    void *owner = CGameEngineGetSerialiseTypesOwner(GetGameEngine());
    return SerialiseTypesOwnerTableRef(owner, kind, luaModule);
}

// ----------------------------------------------------------------
//  EngineLuaRegisterPersistFunctions (sub_67BF50)
// ----------------------------------------------------------------
//  The per-type "__persist" registration: name the module's
//  "CTypesSerialiseFunctions" builtin (KoreRegisterBuiltinName2, sub_407760),
//  and -- when the pushed cell is live (>= the value-stack base and tagged 5
//  or 12) -- intern the "<Type>Persist" name over the new cell, run the
//  builtin string op over the {name, tag} pair, stamp the resulting string
//  cell, shift the two top cells down, push the type's own metatable cell over
//  the metatable pair's context (KoreGlobalGetByIntPair, sub_5DF650, over the
//  module's +0xCC cell), swap the two top cells and name the top one
//  "__persist" (KoreRegisterBuiltinName, sub_4076D0, -2).  On the fail path
//  the cursor is simply rolled back 8.  cdecl, three stack arguments (the
//  module, the metatable {value, ctrl} pair, the persist name); 19 callers
//  (one per type in each of the register passes).
//
//  The cell shuffles are transcribed instruction for instruction (the
//  original reads every word before writing any of them), so the ordering
//  below is load-bearing.
static int EngineLuaRegisterPersistFunctions(int luaModule, int *metatablePair, const char *persistName)
{
    int *buffer = (int *)luaModule;
    KoreRegisterBuiltinName2(luaModule, "CTypesSerialiseFunctions");             // sub_407760

    int  cursor = buffer[7];
    int *cell   = (int *)((char *)cursor - 8);
    if ((unsigned int)((char *)cursor - 8) < (unsigned int)buffer[8]
        || (cell[1] != 5 && cell[1] != 12))
    {
        buffer[7] = cursor - 8;                                                  // the fail path: roll back 8
        return cursor - 8;
    }

    int  value = cell[0];
    int  tag   = cell[1];

    // the "<Type>Persist" name cell (the cursor already sits above it)
    int *nameCell = (int *)cursor;
    if (persistName != NULL)
        (void)KoreAppendString(luaModule, persistName, (int)strlen(persistName)); // sub_407070
    else
    {
        nameCell[1] = 0;
        buffer[7] = cursor + 8;
    }

    // the builtin string op over the {name, tag} pair, then the result cell
    int a4 = nameCell[0];
    int a5 = nameCell[1];
    __int64 string = KoreBuiltinStringOp(luaModule, value, tag, a4, a5);         // sub_5E4EE0
    buffer[7] = cursor;
    nameCell[0] = (int)string;
    nameCell[1] = (int)(string >> 32);                                            // the original stores edx (the result's type word)
    buffer[7] = cursor + 8;

    // the two-cell down-shift (p[-4..-3] <- p[-2..-1], p[-2..-1] <- p[0..1])
    // and the cursor step back
    int *p = (int *)buffer[7];
    int w0 = p[-2];
    int w1 = p[-1];
    p[-4] = w0;
    p[-3] = w1;
    int w2 = p[0];
    int w3 = p[1];
    p[-2] = w2;
    p[-1] = w3;
    buffer[7] = (int)((char *)p - 8);

    // the type's own metatable cell over the pair's context
    if (metatablePair[0] != 0)
    {
        int *out = (int *)buffer[7];
        (void)KoreGlobalGetByIntPair(luaModule, buffer[0] + 204, ((int *)metatablePair[0])[1], out);
        buffer[7] = (int)((char *)out + 8);
    }

    // the final two-cell swap, then the "__persist" name
    int *q = (int *)buffer[7];
    int x0 = q[-4];
    int x1 = q[-3];
    int x2 = q[-2];
    int x3 = q[-1];
    q[-2] = x0;
    q[-1] = x1;
    q[-4] = x2;
    q[-3] = x3;
    buffer[7] = (int)q;
    KoreRegisterBuiltinName(luaModule, -2, "__persist");                         // sub_4076D0
    return (int)q;
}

// ----------------------------------------------------------------
//  The 28 metatable thunks (the closure upvalue makers)
// ----------------------------------------------------------------
//  Every registration above goes through one of the 28 124-byte registration
//  helpers (sub_62F580 / sub_62F600 / ... / sub_62EE50) plus the shared
//  sub_67C6E0 (RegisterFnBuiltin, already collapsed above).  All 29 bodies are
//  byte-shape clones -- `this` is the metatable {value, ctrl} pair, the
//  cursor is fetched over the buffer object's +0xCC global pair, the 4-byte
//  value-array slot takes the builtin target, the closure is installed with
//  the maker, and the name is stored twice -- differing only in WHICH maker
//  they push, so -- following the RegisterWorldBuiltin / RegisterFnBuiltin
//  precedent -- they all collapse into RegisterFnBuiltin with the maker as an
//  argument.
//
//  Each maker resolves the metatable object's vtable slot (slot +4 for the
//  tag-7 wrapper, slot +0 for the tag-2 object, null otherwise), pulls `self`
//  through sub_62D700 and runs the method; the result is pushed back as a
//  value cell.  The VM value-cell chain is out of scope for this pass, so
//  each is a documented no-op stub keeping its IDA address.

// ---- the thunks that resolve vt[+4] / vt[+0] and push a numeric cell ----
// CI32Vector2GetThunk (0x62E4A0 - 0x62E4F8) -- the CI32Vector2 "GetX" / "GetY" thunk: the resolved method's
// integer result is pushed as an 8-byte {value, tag 3} float cell; returns 1.  No-op stub.
static int CI32Vector2GetThunk(void *buffer) { (void)buffer; return 0; }
// Vector3GetThunk (0x62E500 - 0x62E55A) -- the CVector3 zero-arg getter thunk ("GetX" / "GetY" / "GetZ" / "GetLength" / ...):
// the resolved method's float result is pushed as a {value, tag 3} cell; returns 1.  No-op stub.
static int Vector3GetThunk(void *buffer) { (void)buffer; return 0; }
// Vector3NormaliseThunk (0x62E5E0 - 0x62E63A) -- the CVector3 "Normalise" / "NormaliseXY" thunk (the same
// {value, tag 3} float-cell push shape as Vector3GetThunk).  No-op stub.
static int Vector3NormaliseThunk(void *buffer) { (void)buffer; return 0; }
// Vector3IsNonZeroThunk (0x62E640 - 0x62E691) -- the CVector3 "IsNonZero" thunk: the resolved method's byte
// result is pushed as a 2-word {value, tag 1} cell; returns 1.  No-op stub.
static int Vector3IsNonZeroThunk(void *buffer) { (void)buffer; return 0; }
// Vector4GetThunk (0x62E6A0 - 0x62E6FA) -- the CVector4 zero-arg getter thunk ("GetX" / "GetY" / "GetZ" / "GetW"):
// the {value, tag 3} float-cell push.  No-op stub.
static int Vector4GetThunk(void *buffer) { (void)buffer; return 0; }
// Box2DGetThunk (0x62E780 - 0x62E7DA) -- the C2DBoxI "GetTLX" / "GetTLY" / "GetBRX" / "GetBRY" thunk: the
// {value, tag 3} float-cell push.  No-op stub.
static int Box2DGetThunk(void *buffer) { (void)buffer; return 0; }

// ---- the thunks that resolve vt[+16] / vt[+0] and hand off to a marshaller ----
// CI32Vector2ToStringThunk (0x62FC00 - 0x62FC41) -- the CI32Vector2 "__tostring" thunk: the resolved
// method's result goes through sub_62E980 (the value-marshalling thunk).  No-op stub.
static int CI32Vector2ToStringThunk(void *buffer) { (void)buffer; return 0; }
// Vector3ToStringThunk (0x62FC50 - 0x62FC91) -- the CVector3 "__tostring" thunk (the sub_62E980 hand-off).  No-op stub.
static int Vector3ToStringThunk(void *buffer) { (void)buffer; return 0; }
// Vector4ToStringThunk (0x62FCA0 - 0x62FCE1) -- the CVector4 "__tostring" thunk (the sub_62E980 hand-off).  No-op stub.
static int Vector4ToStringThunk(void *buffer) { (void)buffer; return 0; }
// Box2DToStringThunk (0x62FCF0 - 0x62FD31) -- the C2DBoxI "__tostring" thunk (the sub_62E980 hand-off).  No-op stub.
static int Box2DToStringThunk(void *buffer) { (void)buffer; return 0; }
// OrientationToStringThunk (0x62FD40 - 0x62FD81) -- the COrientation "__tostring" thunk (the sub_62E980 hand-off).  No-op stub.
static int OrientationToStringThunk(void *buffer) { (void)buffer; return 0; }
// Vector3AddSubThunk (0x62F0D0 - 0x62F111) -- the CVector3 "__add" / "__sub" / "GetCross" thunk: the
// resolved method runs through sub_62DE60 with the extra argument 2.  No-op stub.
static int Vector3AddSubThunk(void *buffer) { (void)buffer; return 0; }
// Vector3MulDivThunk (0x62F120 - 0x62F161) -- the CVector3 "__mul" / "__div" thunk (sub_62DEE0, extra arg 2).  No-op stub.
static int Vector3MulDivThunk(void *buffer) { (void)buffer; return 0; }
// Vector4AddSubThunk (0x62F3C0 - 0x62F401) -- the CVector4 "__add" / "__sub" thunk (sub_62E070, extra arg 2).  No-op stub.
static int Vector4AddSubThunk(void *buffer) { (void)buffer; return 0; }
// Vector4MulDivThunk (0x62F410 - 0x62F451) -- the CVector4 "__mul" / "__div" thunk (sub_62E0F0, extra arg 2).  No-op stub.
static int Vector4MulDivThunk(void *buffer) { (void)buffer; return 0; }
// OrientationGetThunk (0x62F4E0 - 0x62F521) -- the COrientation "GetForward" / "GetUp" / "GetRight" thunk
// (sub_62E1B0, no extra argument).  No-op stub.
static int OrientationGetThunk(void *buffer) { (void)buffer; return 0; }

// ---- the "__viz" thunks: run the resolved method with the buffer as the
// second argument (the null-vtable path calls MEMORY[0]) ----
// CI32Vector2VizThunk (0x62DB00 - 0x62DB5E) -- the CI32Vector2 "__viz" thunk.  No-op stub.
static int CI32Vector2VizThunk(void *buffer) { (void)buffer; return 0; }
// Vector3VizThunk (0x62DB60 - 0x62DBBE) -- the CVector3 "__viz" thunk.  No-op stub.
static int Vector3VizThunk(void *buffer) { (void)buffer; return 0; }
// Vector4VizThunk (0x62DBC0 - 0x62DC1E) -- the CVector4 "__viz" thunk.  No-op stub.
static int Vector4VizThunk(void *buffer) { (void)buffer; return 0; }
// Box2DVizThunk (0x62DC20 - 0x62DC7E) -- the C2DBoxI "__viz" thunk.  No-op stub.
static int Box2DVizThunk(void *buffer) { (void)buffer; return 0; }
// OrientationVizThunk (0x62DC80 - 0x62DCDE) -- the COrientation "__viz" thunk.  No-op stub.
static int OrientationVizThunk(void *buffer) { (void)buffer; return 0; }

// ---- the arithmetic / comparison thunks (the two-argument metatables) ----
// Vector3SetThunk (0x62E560 - 0x62E5D8) -- the CVector3 "SetX" / "SetY" / "SetZ" thunk: the resolved
// setter runs with the next stack cell's float argument (0.0 when the stack is
// exhausted); returns 0.  No-op stub.
static int Vector3SetThunk(void *buffer) { (void)buffer; return 0; }
// Vector4SetThunk (0x62E700 - 0x62E778) -- the CVector4 "SetX" / "SetY" / "SetZ" / "SetW" thunk (the
// same next-cell float-argument shape).  No-op stub.
static int Vector4SetThunk(void *buffer) { (void)buffer; return 0; }
// Vector3EqThunk (0x62F170 - 0x62F1EF) -- the CVector3 "__eq" thunk: the resolved comparison runs with
// the next stack cell's resolved slot, and its result is pushed as a {value,
// tag 1} cell; returns 1.  No-op stub.
static int Vector3EqThunk(void *buffer) { (void)buffer; return 0; }
// Vector4EqThunk (0x62F460 - 0x62F4DF) -- the CVector4 "__eq" thunk (the same {value, tag 1} push).  No-op stub.
static int Vector4EqThunk(void *buffer) { (void)buffer; return 0; }
// Vector3DotThunk (0x62F1F0 - 0x62F272) -- the CVector3 "GetDot" / "GetAngleTo" thunk: the resolved
// method runs with the next stack cell's resolved slot and the result is pushed
// as a {value, tag 3} float cell; returns 1.  No-op stub.
static int Vector3DotThunk(void *buffer) { (void)buffer; return 0; }
// Vector3RotateThunk (0x62F280 - 0x62F314) -- the CVector3 "RotateAroundDirectionByAngle" thunk: the
// resolved method runs with KoreGetNumberArg(buffer, 3) and the next cell's
// resolved slot; returns 0.  No-op stub.
static int Vector3RotateThunk(void *buffer) { (void)buffer; return 0; }
// Vector3RotateTowardsThunk (0x62F320 - 0x62F3B2) -- the CVector3 "RotateTowardsXY" thunk (the
// KoreGetNumberArg + next-cell shape, pushing a {value, tag 3} float cell);
// returns 1.  No-op stub.
static int Vector3RotateTowardsThunk(void *buffer) { (void)buffer; return 0; }

// ----------------------------------------------------------------
//  The 66 CTypes builtin bodies (the closure target pointers)
// ----------------------------------------------------------------
//  Every member / constructor / finaliser body below is a VM-internal
//  vector / box / orientation method whose dependencies (the float math
//  helpers, the record chain, the string builders) are out of scope for this
//  pass, so each is a documented no-op stub keeping its IDA address and Lua
//  name.

// ---- CI32Vector2 ----
// CI32Vector2GetX (0x62AEB0 - 0x62AEB3) -- the "GetX" member (a bare `retn`-shaped 4-byte accessor).  No-op stub.
static int CI32Vector2GetX(void *buffer) { (void)buffer; return 0; }
// CI32Vector2GetY (0x62AEC0 - 0x62AEC4) -- the "GetY" member.  No-op stub.
static int CI32Vector2GetY(void *buffer) { (void)buffer; return 0; }
// CI32Vector2ToString (0x62AEF0 - 0x62AF1B) -- the "__tostring" member.  No-op stub.
static int CI32Vector2ToString(void *buffer) { (void)buffer; return 0; }
// CI32Vector2Viz (0x62BBB0 - 0x62BCB3) -- the "__viz" member (the debug visualiser).  No-op stub.
static int CI32Vector2Viz(void *buffer) { (void)buffer; return 0; }
// CI32Vector2GC (0x62D9C0 - 0x62D9FE) -- the "__gc" finaliser.  No-op stub.
static int CI32Vector2GC(void *buffer) { (void)buffer; return 0; }
// CI32Vector2Constructor (0x62B7C0 - 0x62B835) -- the "CI32Vector2" module-global constructor.  No-op stub.
static int CI32Vector2Constructor(void *buffer) { (void)buffer; return 0; }

// ---- CVector3 ----
// Vector3GetX (0x62B350 - 0x62B380) -- the "GetX" member.  No-op stub.
static int Vector3GetX(void *buffer) { (void)buffer; return 0; }
// Vector3GetY (0x62B380 - 0x62B3B4) -- the "GetY" member.  No-op stub.
static int Vector3GetY(void *buffer) { (void)buffer; return 0; }
// Vector3GetZ (0x62B3C0 - 0x62B3F4) -- the "GetZ" member.  No-op stub.
static int Vector3GetZ(void *buffer) { (void)buffer; return 0; }
// Vector3SetX (0x62BCC0 - 0x62BCF5) -- the "SetX" member.  No-op stub.
static int Vector3SetX(void *buffer) { (void)buffer; return 0; }
// Vector3SetY (0x62BD00 - 0x62BD2B) -- the "SetY" member.  No-op stub.
static int Vector3SetY(void *buffer) { (void)buffer; return 0; }
// Vector3SetZ (0x62BD30 - 0x62BD5B) -- the "SetZ" member.  No-op stub.
static int Vector3SetZ(void *buffer) { (void)buffer; return 0; }
// Vector3Add (0x62BD60 - 0x62BD7E) -- the "__add" operator.  No-op stub.
static int Vector3Add(void *buffer) { (void)buffer; return 0; }
// Vector3Sub (0x62BD80 - 0x62BD9E) -- the "__sub" operator.  No-op stub.
static int Vector3Sub(void *buffer) { (void)buffer; return 0; }
// Vector3Mul (0x62BDA0 - 0x62BDC1) -- the "__mul" operator.  No-op stub.
static int Vector3Mul(void *buffer) { (void)buffer; return 0; }
// Vector3Div (0x62BDD0 - 0x62BDF9) -- the "__div" operator.  No-op stub.
static int Vector3Div(void *buffer) { (void)buffer; return 0; }
// Vector3Eq (0x62C620 - 0x62C66A) -- the "__eq" operator.  No-op stub.
static int Vector3Eq(void *buffer) { (void)buffer; return 0; }
// Vector3ToString (0x62B400 - 0x62B476) -- the "__tostring" member.  No-op stub.
static int Vector3ToString(void *buffer) { (void)buffer; return 0; }
// Vector3GetLength (0x62C670 - 0x62C67D) -- the "GetLength" member.  No-op stub.
static int Vector3GetLength(void *buffer) { (void)buffer; return 0; }
// Vector3GetLengthXY (0x62BE60 - 0x62BEA3) -- the "GetLengthXY" member.  No-op stub.
static int Vector3GetLengthXY(void *buffer) { (void)buffer; return 0; }
// Vector3GetSquaredLength (0x62C680 - 0x62C68B) -- the "GetSquaredLength" member.  No-op stub.
static int Vector3GetSquaredLength(void *buffer) { (void)buffer; return 0; }
// Vector3GetSquaredLengthXY (0x62BEB0 - 0x62BEF1) -- the "GetSquaredLengthXY" member.  No-op stub.
static int Vector3GetSquaredLengthXY(void *buffer) { (void)buffer; return 0; }
// Vector3Normalise (0x62C690 - 0x62C6A4) -- the "Normalise" member.  No-op stub.
static int Vector3Normalise(void *buffer) { (void)buffer; return 0; }
// Vector3NormaliseXY (0x62BF00 - 0x62BF3A) -- the "NormaliseXY" member.  No-op stub.
static int Vector3NormaliseXY(void *buffer) { (void)buffer; return 0; }
// Vector3IsNonZero (0x62C6B0 - 0x62C6D3) -- the "IsNonZero" member.  No-op stub.
static int Vector3IsNonZero(void *buffer) { (void)buffer; return 0; }
// Vector3GetDot (0x62BE00 - 0x62BE11) -- the "GetDot" member.  No-op stub.
static int Vector3GetDot(void *buffer) { (void)buffer; return 0; }
// Vector3GetCross (0x62BE20 - 0x62BE5D) -- the "GetCross" member.  No-op stub.
static int Vector3GetCross(void *buffer) { (void)buffer; return 0; }
// Vector3GetAngleXY (0x62BF40 - 0x62BFC6) -- the "GetAngleXY" member.  No-op stub.
static int Vector3GetAngleXY(void *buffer) { (void)buffer; return 0; }
// Vector3GetAngleTo (0x62C7A0 - 0x62C7F2) -- the "GetAngleTo" member.  No-op stub.
static int Vector3GetAngleTo(void *buffer) { (void)buffer; return 0; }
// Vector3RotateAroundDirectionByAngle (0x62C6E0 - 0x62C794) -- the "RotateAroundDirectionByAngle" member.  No-op stub.
static int Vector3RotateAroundDirectionByAngle(void *buffer) { (void)buffer; return 0; }
// Vector3RotateTowardsXY (0x62AF60 - 0x62AF79) -- the "RotateTowardsXY" member.  No-op stub.
static int Vector3RotateTowardsXY(void *buffer) { (void)buffer; return 0; }
// Vector3Viz (0x62BFD0 - 0x62C125) -- the "__viz" member.  No-op stub.
static int Vector3Viz(void *buffer) { (void)buffer; return 0; }
// Vector3GC (0x62DA00 - 0x62DA3E) -- the "__gc" finaliser.  No-op stub.
static int Vector3GC(void *buffer) { (void)buffer; return 0; }
// Vector3Constructor (0x62B840 - 0x62B94D) -- the "CVector3" module-global constructor.  No-op stub.
static int Vector3Constructor(void *buffer) { (void)buffer; return 0; }

// ---- CVector4 ----
// Vector4GetX (0x62B4C0 - 0x62B4F0) -- the "GetX" member.  No-op stub.
static int Vector4GetX(void *buffer) { (void)buffer; return 0; }
// Vector4GetY (0x62B4F0 - 0x62B524) -- the "GetY" member.  No-op stub.
static int Vector4GetY(void *buffer) { (void)buffer; return 0; }
// Vector4GetZ (0x62B530 - 0x62B564) -- the "GetZ" member.  No-op stub.
static int Vector4GetZ(void *buffer) { (void)buffer; return 0; }
// Vector4GetW (0x62B570 - 0x62B5A4) -- the "GetW" member.  No-op stub.
static int Vector4GetW(void *buffer) { (void)buffer; return 0; }
// Vector4SetX (0x62C130 - 0x62C165) -- the "SetX" member.  No-op stub.
static int Vector4SetX(void *buffer) { (void)buffer; return 0; }
// Vector4SetY (0x62C170 - 0x62C19B) -- the "SetY" member.  No-op stub.
static int Vector4SetY(void *buffer) { (void)buffer; return 0; }
// Vector4SetZ (0x62C1A0 - 0x62C1CB) -- the "SetZ" member.  No-op stub.
static int Vector4SetZ(void *buffer) { (void)buffer; return 0; }
// Vector4SetW (0x62C1D0 - 0x62C1FB) -- the "SetW" member.  No-op stub.
static int Vector4SetW(void *buffer) { (void)buffer; return 0; }
// Vector4Add (0x62C200 - 0x62C21E) -- the "__add" operator.  No-op stub.
static int Vector4Add(void *buffer) { (void)buffer; return 0; }
// Vector4Sub (0x62C220 - 0x62C23E) -- the "__sub" operator.  No-op stub.
static int Vector4Sub(void *buffer) { (void)buffer; return 0; }
// Vector4Mul (0x62C240 - 0x62C261) -- the "__mul" operator.  No-op stub.
static int Vector4Mul(void *buffer) { (void)buffer; return 0; }
// Vector4Div (0x62C270 - 0x62C299) -- the "__div" operator.  No-op stub.
static int Vector4Div(void *buffer) { (void)buffer; return 0; }
// Vector4Eq (0x62C2A0 - 0x62C314) -- the "__eq" operator.  No-op stub.
static int Vector4Eq(void *buffer) { (void)buffer; return 0; }
// Vector4ToString (0x62B5B0 - 0x62B637) -- the "__tostring" member.  No-op stub.
static int Vector4ToString(void *buffer) { (void)buffer; return 0; }
// Vector4Viz (0x62C320 - 0x62C4A9) -- the "__viz" member.  No-op stub.
static int Vector4Viz(void *buffer) { (void)buffer; return 0; }
// Vector4GC (0x62DA40 - 0x62DA7E) -- the "__gc" finaliser.  No-op stub.
static int Vector4GC(void *buffer) { (void)buffer; return 0; }
// Vector4Constructor (0x62B950 - 0x62BA6C) -- the "CVector4" module-global constructor.  No-op stub.
static int Vector4Constructor(void *buffer) { (void)buffer; return 0; }

// ---- C2DBoxI ----
// Box2DGetTLX (0x62B010 - 0x62B013) -- the "GetTLX" member (a bare `retn`-shaped 4-byte accessor).  No-op stub.
static int Box2DGetTLX(void *buffer) { (void)buffer; return 0; }
// Box2DGetTLY (0x62B020 - 0x62B024) -- the "GetTLY" member.  No-op stub.
static int Box2DGetTLY(void *buffer) { (void)buffer; return 0; }
// Box2DGetBRX (0x62B030 - 0x62B034) -- the "GetBRX" member.  No-op stub.
static int Box2DGetBRX(void *buffer) { (void)buffer; return 0; }
// Box2DGetBRY (0x62B040 - 0x62B044) -- the "GetBRY" member.  No-op stub.
static int Box2DGetBRY(void *buffer) { (void)buffer; return 0; }
// Box2DToString (0x62B070 - 0x62B0A3) -- the "__tostring" member.  No-op stub.
static int Box2DToString(void *buffer) { (void)buffer; return 0; }
// Box2DViz (0x62C4B0 - 0x62C611) -- the "__viz" member.  No-op stub.
static int Box2DViz(void *buffer) { (void)buffer; return 0; }
// Box2DGC (0x62DA80 - 0x62DABE) -- the "__gc" finaliser.  No-op stub.
static int Box2DGC(void *buffer) { (void)buffer; return 0; }
// Box2DConstructor (0x62BA70 - 0x62BBAB) -- the "C2DBoxI" module-global constructor.  No-op stub.
static int Box2DConstructor(void *buffer) { (void)buffer; return 0; }

// ---- COrientation ----
// OrientationGetForward (0x62C800 - 0x62C847) -- the "GetForward" member.  No-op stub.
static int OrientationGetForward(void *buffer) { (void)buffer; return 0; }
// OrientationGetUp (0x62C850 - 0x62C897) -- the "GetUp" member.  No-op stub.
static int OrientationGetUp(void *buffer) { (void)buffer; return 0; }
// OrientationGetRight (0x62C8A0 - 0x62C8E3) -- the "GetRight" member.  No-op stub.
static int OrientationGetRight(void *buffer) { (void)buffer; return 0; }
// OrientationToString (0x62C8F0 - 0x62CA0A) -- the "__tostring" member.  No-op stub.
static int OrientationToString(void *buffer) { (void)buffer; return 0; }
// OrientationViz (0x62CBD0 - 0x62CD49) -- the "__viz" member.  No-op stub.
static int OrientationViz(void *buffer) { (void)buffer; return 0; }
// OrientationGC (0x62DAC0 - 0x62DAFE) -- the "__gc" finaliser.  No-op stub.
static int OrientationGC(void *buffer) { (void)buffer; return 0; }
// OrientationConstructor (0x62B100 - 0x62B2C7) -- the "COrientation" module-global constructor.  No-op stub.
static int OrientationConstructor(void *buffer) { (void)buffer; return 0; }

// ----------------------------------------------------------------
//  CLuaManagerImplRegisterVector2  (0x62CD50 - 0x62D471)  -- the five
//  CTypes metatable registration passes of the serialise run
//  (CI32Vector2 / CVector3 / CVector4 / C2DBoxI / COrientation).  Each
//  group is: select the type's table (EngineLuaSelectSerialiseType,
//  sub_628820), build the "<Type>Metatable" {value, ctrl} pair
//  (KoreBuiltinValueCtrlBlock, sub_67C090), register the metatable's
//  members (RegisterFnBuiltin -- the 29 byte-shape-clone registration
//  helpers collapse into it, the maker as an argument), build the
//  "<Type>Persist" pair (EngineLuaRegisterPersistFunctions, sub_67BF50),
//  and register the "<Type>" module-global constructor.  The module
//  global pair (EngineLuaGlobalTable, sub_67C390) is built once -- over the
//  CI32Vector2 group -- and shared by the four later constructors.  The
//  epilogue releases the six pairs in the order COrientation / C2DBoxI /
//  CVector4 / CVector3 / global / CI32Vector2, the last pair's ctrl
//  supplying the return value (the caller discards it).  cdecl, one stack
//  argument (the Lua module); sole caller CLuaManagerImplInitialiseSerialise
//  (0x6F96A6).
//
//  int CLuaManagerImplRegisterVector2(int luaModule)
//
// [NOT byte-identical] placement-dependent (the ~100 relative calls), it
// refs the high-VA .rdata name strings and the 94 builtin / maker target
// addresses, and the original's ___security_cookie / __security_check_cookie
// prologue (`and esp, -8; sub esp, 38h`) is not reproduced.  The original
// keeps the six pairs as adjacent stack locals (var_C .. var_8) and merges
// each pair's zeroing into the NEXT release block's prologue (not reproduced
// -- each release is followed by its own zeroing).
static int CLuaManagerImplRegisterVector2(int luaModule)
{
    int vector2Metatable[2];        // var_C  / var_8  -- the CI32Vector2Metatable pair
    int vector3Metatable[2];        // var_34 / var_30 -- the CVector3Metatable pair
    int vector4Metatable[2];        // var_2C / var_28 -- the CVector4Metatable pair
    int box2DMetatable[2];          // var_24 / var_20 -- the C2DBoxIMetatable pair
    int orientationMetatable[2];    // var_1C / var_18 -- the COrientationMetatable pair
    int globalPair[2];              // var_14 / var_10 -- the module-global pair

    // ---- CI32Vector2 (0x62CD69 - 0x62CE13) ----
    EngineLuaSelectSerialiseType(0, luaModule);                                        // sub_628820 (0x62CD6D)
    vector2Metatable[0] = 0;
    vector2Metatable[1] = 0;
    KoreBuiltinValueCtrlBlock((DWORD *)luaModule, "CI32Vector2Metatable",              // sub_67C090 (0x62CD7F)
                              (DWORD *)vector2Metatable,
                              (DWORD)(((int *)luaModule)[7] - 8),
                              (DWORD)((int *)((int *)luaModule)[7])[-1]);
    RegisterFnBuiltin(vector2Metatable, "GetX",       (int)CI32Vector2GetX,       (int)CI32Vector2GetThunk);      // sub_62F580 (0x62CD92)
    RegisterFnBuiltin(vector2Metatable, "GetY",       (int)CI32Vector2GetY,       (int)CI32Vector2GetThunk);      // sub_62F580 (0x62CDA5)
    RegisterFnBuiltin(vector2Metatable, "__tostring", (int)CI32Vector2ToString,   (int)CI32Vector2ToStringThunk); // sub_6303D0 (0x62CDB8)
    RegisterFnBuiltin(vector2Metatable, "__viz",      (int)CI32Vector2Viz,        (int)CI32Vector2VizThunk);      // sub_62EC50 (0x62CDCB)
    RegisterFnBuiltin(vector2Metatable, "__gc",       (int)CI32Vector2GC,         (int)EngineLuaFnUpvalue);       // sub_67C6E0 (0x62CDDE)
    EngineLuaRegisterPersistFunctions(luaModule, vector2Metatable, "CI32Vector2Persist");                        // sub_67BF50 (0x62CDEE)
    EngineLuaGlobalTable(globalPair, luaModule);                                        // sub_67C390 (0x62CDF9)
    RegisterFnBuiltin(globalPair, "CI32Vector2", (int)CI32Vector2Constructor, (int)EngineLuaFnUpvalue);          // sub_67C6E0 (0x62CE0F)

    // ---- CVector3 (0x62CE14 - 0x62D054) ----
    EngineLuaSelectSerialiseType(1, luaModule);                                        // sub_628820 (0x62CE17)
    vector3Metatable[0] = 0;
    vector3Metatable[1] = 0;
    KoreBuiltinValueCtrlBlock((DWORD *)luaModule, "CVector3Metatable",                 // sub_67C090 (0x62CE29)
                              (DWORD *)vector3Metatable,
                              (DWORD)(((int *)luaModule)[7] - 8),
                              (DWORD)((int *)((int *)luaModule)[7])[-1]);
    RegisterFnBuiltin(vector3Metatable, "GetX",       (int)Vector3GetX,       (int)Vector3GetThunk);      // sub_62F600 (0x62CE3C)
    RegisterFnBuiltin(vector3Metatable, "GetY",       (int)Vector3GetY,       (int)Vector3GetThunk);      // sub_62F600 (0x62CE4F)
    RegisterFnBuiltin(vector3Metatable, "GetZ",       (int)Vector3GetZ,       (int)Vector3GetThunk);      // sub_62F600 (0x62CE62)
    RegisterFnBuiltin(vector3Metatable, "SetX",       (int)Vector3SetX,       (int)Vector3SetThunk);      // sub_62F680 (0x62CE75)
    RegisterFnBuiltin(vector3Metatable, "SetY",       (int)Vector3SetY,       (int)Vector3SetThunk);      // sub_62F680 (0x62CE88)
    RegisterFnBuiltin(vector3Metatable, "SetZ",       (int)Vector3SetZ,       (int)Vector3SetThunk);      // sub_62F680 (0x62CE9B)
    RegisterFnBuiltin(vector3Metatable, "__add",      (int)Vector3Add,        (int)Vector3AddSubThunk);   // sub_62FD90 (0x62CEAE)
    RegisterFnBuiltin(vector3Metatable, "__sub",      (int)Vector3Sub,        (int)Vector3AddSubThunk);   // sub_62FD90 (0x62CEC1)
    RegisterFnBuiltin(vector3Metatable, "__mul",      (int)Vector3Mul,        (int)Vector3MulDivThunk);   // sub_62FE10 (0x62CED4)
    RegisterFnBuiltin(vector3Metatable, "__div",      (int)Vector3Div,        (int)Vector3MulDivThunk);   // sub_62FE10 (0x62CEE7)
    RegisterFnBuiltin(vector3Metatable, "__eq",       (int)Vector3Eq,         (int)Vector3EqThunk);       // sub_62FE90 (0x62CEFA)
    RegisterFnBuiltin(vector3Metatable, "__tostring", (int)Vector3ToString,   (int)Vector3ToStringThunk); // sub_630450 (0x62CF0D)
    RegisterFnBuiltin(vector3Metatable, "GetLength",  (int)Vector3GetLength,  (int)Vector3GetThunk);      // sub_62F600 (0x62CF20)
    RegisterFnBuiltin(vector3Metatable, "GetLengthXY",(int)Vector3GetLengthXY,(int)Vector3GetThunk);      // sub_62F600 (0x62CF33)
    RegisterFnBuiltin(vector3Metatable, "GetSquaredLength", (int)Vector3GetSquaredLength, (int)Vector3GetThunk);   // sub_62F600 (0x62CF46)
    RegisterFnBuiltin(vector3Metatable, "GetSquaredLengthXY", (int)Vector3GetSquaredLengthXY, (int)Vector3GetThunk);   // sub_62F600 (0x62CF59)
    RegisterFnBuiltin(vector3Metatable, "Normalise",  (int)Vector3Normalise,  (int)Vector3NormaliseThunk);   // sub_62F700 (0x62CF6C)
    RegisterFnBuiltin(vector3Metatable, "NormaliseXY",(int)Vector3NormaliseXY,(int)Vector3NormaliseThunk);   // sub_62F700 (0x62CF7F)
    RegisterFnBuiltin(vector3Metatable, "IsNonZero",  (int)Vector3IsNonZero,  (int)Vector3IsNonZeroThunk);   // sub_62F780 (0x62CF92)
    RegisterFnBuiltin(vector3Metatable, "GetDot",     (int)Vector3GetDot,     (int)Vector3DotThunk);      // sub_62FF10 (0x62CFA5)
    RegisterFnBuiltin(vector3Metatable, "GetCross",   (int)Vector3GetCross,   (int)Vector3AddSubThunk);   // sub_62FD90 (0x62CFB8)
    RegisterFnBuiltin(vector3Metatable, "GetAngleXY", (int)Vector3GetAngleXY, (int)Vector3GetThunk);      // sub_62F600 (0x62CFCB)
    RegisterFnBuiltin(vector3Metatable, "GetAngleTo", (int)Vector3GetAngleTo, (int)Vector3DotThunk);      // sub_62FF10 (0x62CFDE)
    RegisterFnBuiltin(vector3Metatable, "RotateAroundDirectionByAngle", (int)Vector3RotateAroundDirectionByAngle, (int)Vector3RotateThunk);   // sub_62FF90 (0x62CFF1)
    RegisterFnBuiltin(vector3Metatable, "RotateTowardsXY", (int)Vector3RotateTowardsXY, (int)Vector3RotateTowardsThunk);   // sub_630010 (0x62D004)
    RegisterFnBuiltin(vector3Metatable, "__viz",      (int)Vector3Viz,        (int)Vector3VizThunk);      // sub_62ECD0 (0x62D017)
    RegisterFnBuiltin(vector3Metatable, "__gc",       (int)Vector3GC,         (int)EngineLuaFnUpvalue);   // sub_67C6E0 (0x62D02A)
    EngineLuaRegisterPersistFunctions(luaModule, vector3Metatable, "CVector3Persist");                    // sub_67BF50 (0x62D03A)
    RegisterFnBuiltin(globalPair, "CVector3", (int)Vector3Constructor, (int)EngineLuaFnUpvalue);          // sub_67C6E0 (0x62D050)

    // ---- CVector4 (0x62D055 - 0x62D1C4) ----
    EngineLuaSelectSerialiseType(2, luaModule);                                        // sub_628820 (0x62D058)
    vector4Metatable[0] = 0;
    vector4Metatable[1] = 0;
    KoreBuiltinValueCtrlBlock((DWORD *)luaModule, "CVector4Metatable",                 // sub_67C090 (0x62D06A)
                              (DWORD *)vector4Metatable,
                              (DWORD)(((int *)luaModule)[7] - 8),
                              (DWORD)((int *)((int *)luaModule)[7])[-1]);
    RegisterFnBuiltin(vector4Metatable, "GetX", (int)Vector4GetX, (int)Vector4GetThunk);   // sub_62F800 (0x62D07D)
    RegisterFnBuiltin(vector4Metatable, "GetY", (int)Vector4GetY, (int)Vector4GetThunk);   // sub_62F800 (0x62D090)
    RegisterFnBuiltin(vector4Metatable, "GetZ", (int)Vector4GetZ, (int)Vector4GetThunk);   // sub_62F800 (0x62D0A3)
    RegisterFnBuiltin(vector4Metatable, "GetW", (int)Vector4GetW, (int)Vector4GetThunk);   // sub_62F800 (0x62D0B6)
    RegisterFnBuiltin(vector4Metatable, "SetX", (int)Vector4SetX, (int)Vector4SetThunk);   // sub_62F880 (0x62D0C9)
    RegisterFnBuiltin(vector4Metatable, "SetY", (int)Vector4SetY, (int)Vector4SetThunk);   // sub_62F880 (0x62D0DC)
    RegisterFnBuiltin(vector4Metatable, "SetZ", (int)Vector4SetZ, (int)Vector4SetThunk);   // sub_62F880 (0x62D0EB)
    RegisterFnBuiltin(vector4Metatable, "SetW", (int)Vector4SetW, (int)Vector4SetThunk);   // sub_62F880 (0x62D0FE)
    RegisterFnBuiltin(vector4Metatable, "__add", (int)Vector4Add, (int)Vector4AddSubThunk);   // sub_630090 (0x62D115)
    RegisterFnBuiltin(vector4Metatable, "__sub", (int)Vector4Sub, (int)Vector4AddSubThunk);   // sub_630090 (0x62D128)
    RegisterFnBuiltin(vector4Metatable, "__mul", (int)Vector4Mul, (int)Vector4MulDivThunk);   // sub_630110 (0x62D13B)
    RegisterFnBuiltin(vector4Metatable, "__div", (int)Vector4Div, (int)Vector4MulDivThunk);   // sub_630110 (0x62D14E)
    RegisterFnBuiltin(vector4Metatable, "__eq",  (int)Vector4Eq,  (int)Vector4EqThunk);       // sub_630190 (0x62D161)
    RegisterFnBuiltin(vector4Metatable, "__tostring", (int)Vector4ToString, (int)Vector4ToStringThunk);   // sub_6304D0 (0x62D174)
    RegisterFnBuiltin(vector4Metatable, "__viz", (int)Vector4Viz, (int)Vector4VizThunk);      // sub_62ED50 (0x62D187)
    RegisterFnBuiltin(vector4Metatable, "__gc",  (int)Vector4GC,  (int)EngineLuaFnUpvalue);   // sub_67C6E0 (0x62D19A)
    EngineLuaRegisterPersistFunctions(luaModule, vector4Metatable, "CVector4Persist");        // sub_67BF50 (0x62D1AA)
    RegisterFnBuiltin(globalPair, "CVector4", (int)Vector4Constructor, (int)EngineLuaFnUpvalue);   // sub_67C6E0 (0x62D1C0)

    // ---- C2DBoxI (0x62D1C5 - 0x62D289) ----
    EngineLuaSelectSerialiseType(3, luaModule);                                        // sub_628820 (0x62D1C8)
    box2DMetatable[0] = 0;
    box2DMetatable[1] = 0;
    KoreBuiltinValueCtrlBlock((DWORD *)luaModule, "C2DBoxIMetatable",                  // sub_67C090 (0x62D1DA)
                              (DWORD *)box2DMetatable,
                              (DWORD)(((int *)luaModule)[7] - 8),
                              (DWORD)((int *)((int *)luaModule)[7])[-1]);
    RegisterFnBuiltin(box2DMetatable, "GetTLX", (int)Box2DGetTLX, (int)Box2DGetThunk);      // sub_62F900 (0x62D1ED)
    RegisterFnBuiltin(box2DMetatable, "GetTLY", (int)Box2DGetTLY, (int)Box2DGetThunk);      // sub_62F900 (0x62D200)
    RegisterFnBuiltin(box2DMetatable, "GetBRX", (int)Box2DGetBRX, (int)Box2DGetThunk);      // sub_62F900 (0x62D213)
    RegisterFnBuiltin(box2DMetatable, "GetBRY", (int)Box2DGetBRY, (int)Box2DGetThunk);      // sub_62F900 (0x62D226)
    RegisterFnBuiltin(box2DMetatable, "__tostring", (int)Box2DToString, (int)Box2DToStringThunk);   // sub_630550 (0x62D239)
    RegisterFnBuiltin(box2DMetatable, "__viz", (int)Box2DViz, (int)Box2DVizThunk);          // sub_62EDD0 (0x62D24C)
    RegisterFnBuiltin(box2DMetatable, "__gc", (int)Box2DGC, (int)EngineLuaFnUpvalue);       // sub_67C6E0 (0x62D25F)
    EngineLuaRegisterPersistFunctions(luaModule, box2DMetatable, "C2DBoxIPersist");         // sub_67BF50 (0x62D26F)
    RegisterFnBuiltin(globalPair, "C2DBoxI", (int)Box2DConstructor, (int)EngineLuaFnUpvalue);   // sub_67C6E0 (0x62D285)

    // ---- COrientation (0x62D28A - 0x62D33B) ----
    EngineLuaSelectSerialiseType(4, luaModule);                                        // sub_628820 (0x62D28D)
    orientationMetatable[0] = 0;
    orientationMetatable[1] = 0;
    KoreBuiltinValueCtrlBlock((DWORD *)luaModule, "COrientationMetatable",             // sub_67C090 (0x62D29F)
                              (DWORD *)orientationMetatable,
                              (DWORD)(((int *)luaModule)[7] - 8),
                              (DWORD)((int *)((int *)luaModule)[7])[-1]);
    RegisterFnBuiltin(orientationMetatable, "GetForward", (int)OrientationGetForward, (int)OrientationGetThunk);   // sub_630210 (0x62D2B2)
    RegisterFnBuiltin(orientationMetatable, "GetUp", (int)OrientationGetUp, (int)OrientationGetThunk);   // sub_630210 (0x62D2C5)
    RegisterFnBuiltin(orientationMetatable, "GetRight", (int)OrientationGetRight, (int)OrientationGetThunk);   // sub_630210 (0x62D2D8)
    RegisterFnBuiltin(orientationMetatable, "__tostring", (int)OrientationToString, (int)OrientationToStringThunk);   // sub_6305D0 (0x62D2EB)
    RegisterFnBuiltin(orientationMetatable, "__viz", (int)OrientationViz, (int)OrientationVizThunk);   // sub_62EE50 (0x62D2FE)
    RegisterFnBuiltin(orientationMetatable, "__gc", (int)OrientationGC, (int)EngineLuaFnUpvalue);   // sub_67C6E0 (0x62D311)
    EngineLuaRegisterPersistFunctions(luaModule, orientationMetatable, "COrientationPersist");   // sub_67BF50 (0x62D321)
    RegisterFnBuiltin(globalPair, "COrientation", (int)OrientationConstructor, (int)EngineLuaFnUpvalue);   // sub_67C6E0 (0x62D337)

    // ---- the epilogue: release the six pairs (0x62D33C - 0x62D45D) ----
    // (each release is the ctrl block's own InterlockedDecrement / dispatch /
    // LHFree -- the original merged each pair's zeroing into the NEXT block's
    // prologue, which is not reproduced)
    ReleaseLookupCtrl(orientationMetatable[1]);
    orientationMetatable[0] = 0;
    orientationMetatable[1] = 0;

    ReleaseLookupCtrl(box2DMetatable[1]);
    box2DMetatable[0] = 0;
    box2DMetatable[1] = 0;

    ReleaseLookupCtrl(vector4Metatable[1]);
    vector4Metatable[0] = 0;
    vector4Metatable[1] = 0;

    ReleaseLookupCtrl(vector3Metatable[1]);
    vector3Metatable[0] = 0;
    vector3Metatable[1] = 0;

    ReleaseLookupCtrl(globalPair[1]);
    globalPair[0] = 0;
    globalPair[1] = 0;

    // the CI32Vector2 pair: never zeroed -- its ctrl release result is the
    // return value (the original's final InterlockedDecrement / LHFree eax;
    // the caller discards it, and LHFree is void in this build).
    {
        int result = vector2Metatable[1];
        if (result != 0)
        {
            result = InterlockedDecrement((volatile LONG *)vector2Metatable[1]);
            if (result == 0)
            {
                DWORD *b = (DWORD *)vector2Metatable[1];
                ((void (*)(DWORD))b[1])(b[2]);
                LHFree(b);
            }
        }
        return result;
    }
}
// ----------------------------------------------------------------
//  CLuaManagerImplRegisterPlatform -- the "Platform" enum table
// ----------------------------------------------------------------

// PlatformGetPlatform (0x6282F0 - 0x6282F5) -- the "GetPlatform" Lua builtin
// target: the engine's platform enum constant (2 = Win32 -- the same value
// the "Platform.Win32" cell carries below).  cdecl, no stack-arg cleanup.
// Byte-identical: __declspec(naked) inline asm of the original's exact 6
// bytes (mov eax,2 / retn) -- no calls, no jumps, no data refs, so the bytes
// match at any placement.
static int __declspec(naked) PlatformGetPlatform(void *impl)
{
    (void)impl;
    __asm
    {
        mov eax, 2
        retn
    }
}

// PlatformFormatMemoryStats (0x628850 - 0x628CE1) -- the Lua memory-stats
// formatter the "GetMemoryStats" builtin reads through: build the
// "Num user data / Num functions / Num tables / Num threads / Num protos /
// Num strings / Total stack depth" report (each counter formatted with "%d"
// through SharedSlotFormat and folded into the report with
// SharedSlotConcatLiteral / MakeSettingsFilePath / SharedSlotConcat /
// SharedSlotAppendSlot) from the 12-word stats block in ECX, into the out
// shared slot on the stack.  thiscall + `retn 4` (the stats block in ECX, the
// out slot on the stack); returns the out slot.
// [documented no-op stub] -- the 1169-byte formatter and its shared-slot
// string chain are VM-internal and out of scope here, so the out slot is only
// initialised (null) and the caller therefore takes its empty-string path.
static F3SharedBuffer **PlatformFormatMemoryStats(const int *stats, F3SharedBuffer **out)
{
    (void)stats;
    InitSharedSlot(out);
    return out;
}

// PlatformGetMemoryStats (0x629860 - 0x62990D) -- the "GetMemoryStats" Lua
// builtin target: stage a zeroed 12-word stats block plus an out shared slot
// on the frame, run the memory-stats formatter over it
// (PlatformFormatMemoryStats, sub_628850), then push the report onto the VM
// value stack: the slot's F3SharedBuffer->data string when there is one
// (KoreAppendString, sub_407070, over strlen(data)), else a nil cell stamped
// at the value-stack cursor (cursor+4 = 0, cursor += 8); release the slot and
// return 1.  cdecl (the value-stack buffer in arg_0).
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// PlatformFormatMemoryStats / KoreAppendString / ReleaseSharedSlot and the
// strlen inlined null-scan) and it refs the high-VA empty-string global
// (0x01BD4474), while the original's ___security_cookie /
// __security_check_cookie prologue is not reproduced.
static int PlatformGetMemoryStats(int *buffer)
{
    F3SharedBuffer *slot;                  // the out shared slot (var_38)
    int             stats[12];             // the 12-word stats block (var_34 .. var_8)
    F3SharedBuffer *block;
    const char     *text;
    int             i;

    for (i = 0; i < 12; ++i)
        stats[i] = 0;                                       // memset(&v5[1], 0, 48)

    PlatformFormatMemoryStats(stats, &slot);                // sub_628850 (0x6298AF)

    block = slot;                                          // the formatter's out slot
    text = (block != 0) ? block->data : 0;                 // Str1 (0x01BD4474) when null
    if (text != 0)
    {
        KoreAppendString((int)(size_t)buffer, text, (int)strlen(text));   // sub_407070 (0x6298D1)
    }
    else
    {
        int *cursor = (int *)(size_t)buffer[7];            // the value-stack cursor
        cursor[1] = 0;                                     // the nil tag word
        buffer[7] = (int)((size_t)cursor + 8);             // push the nil cell
    }

    ReleaseSharedSlot(&slot);                              // sub_1A01320 (0x6298DE)
    return 1;
}

// RegisterPlatformConstant -- the shared body of the three inline "Platform"
// enum blocks (0x629951 / 0x62999E / 0x6299ED): value = pair[0] (the
// {value, ctrl} context pair; bail when null); buffer = *value (the
// value-stack buffer object), key = value[1]; fetch the table cell over the
// buffer's +0xCC module cell (KoreGlobalGetByIntPair, sub_5DF650) into the
// cursor; stamp the constant as a float value cell at cursor+8 (the value at
// +8, the tag 3 = float at +0xC); advance the cursor past both cells
// (cursor + 0x10); register the builtin name (KoreRegisterBuiltinName,
// sub_4076D0, key -2); roll the cursor back 8 -- i.e. leave it on the new
// constant cell.  Following the RegisterWorldBuiltin / RegisterFnBuiltin
// precedent the three byte-shape clones collapse into this one function, each
// call site supplying its own constant and name.
// [NOT byte-identical] -- the collapsed reconstruction of the three inline
// blocks; the original stamps the floats through `movss` from the high-VA
// .rdata literals (dword_1AE4618 = 1.0f / dword_1AE4624 = 2.0f) and 0.0f
// through `xorps xmm0, xmm0`.
static void RegisterPlatformConstant(int *pair, const char *name, float value)
{
    int *context = (int *)(size_t)pair[0];
    if (context != 0)
    {
        int *buffer = *(int **)context;               // the value-stack buffer object
        int  key    = context[1];                     // the table cell's key
        int  cursor = *(int *)(buffer + 0x1C);        // the value-stack cursor

        KoreGlobalGetByIntPair((int)(size_t)buffer, (int)(*(int **)buffer) + 204, key,
                               (int *)(size_t)cursor);                       // sub_5DF650

        char *cell = (char *)(size_t)(cursor + 8);
        *(float *)(size_t)cell = value;               // movss [edi+8]
        *(int *)(size_t)(cell + 4) = 3;               // the float value tag
        *(int *)(buffer + 0x1C) = cursor + 0x10;      // past the new cell
        KoreRegisterBuiltinName((int)(size_t)buffer, -2, name);              // sub_4076D0
        *(int *)(buffer + 0x1C) = cursor + 8;         // roll the cursor back 8
    }
}

//  CLuaManagerImplRegisterPlatform  (0x629910 - 0x629ACD)  -- the "Platform"
//  registration pass of the serialise run.  Builds the module's global pair
//  (EngineLuaGlobalTable, sub_67C390), ensures the "Platform" subtable pair
//  over it (EngineLuaEnsureTable, sub_67C2B0), stamps the three platform enum
//  constants onto that table ("Unknown" = 0.0 / "Xbox360" = 1.0 / "Win32" =
//  2.0 -- RegisterPlatformConstant above), then registers the two module
//  globals "GetPlatform" (EngineLuaRegisterIntGet, sub_618590 over
//  PlatformGetPlatform sub_6282F0) and "GetMemoryStats" (the shared
//  RegisterFnBuiltin body over sub_67C6E0 + the EngineLuaFnUpvalue maker,
//  target PlatformGetMemoryStats sub_629860), and finally releases the two
//  pairs.  cdecl, one stack argument (the impl's +0 word = the Lua module);
//  sole caller CLuaManagerImplInitialiseSerialise (0x6F96AE).
//
//  int CLuaManagerImplRegisterPlatform(int luaModule)
//
// [NOT byte-identical] placement-dependent (the relative E8 calls into
// EngineLuaGlobalTable / EngineLuaEnsureTable / RegisterPlatformConstant /
// EngineLuaRegisterIntGet / RegisterFnBuiltin / ReleaseLookupCtrl /
// InterlockedDecrement / LHFree), it refs the high-VA .rdata name strings
// ("Platform" / "Unknown" / "Xbox360" / "Win32" / "GetPlatform" /
// "GetMemoryStats") and the builtin target addresses, and the original's
// ___security_cookie / __security_check_cookie prologue is not reproduced.
//
// The original keeps the two pairs as adjacent stack locals (the "Platform"
// pair at var_14 / var_10, the global pair at var_C / var_8) and releases them
// in the order Platform / global: each release is the ctrl word's
// InterlockedDecrement and -- at zero -- the value block's release callback
// (block+4) dispatched with its context (block+8) and the block LHFree'd
// (ReleaseLookupCtrl); the "Platform" pair is zeroed after its release and the
// global pair's ctrl supplies the return value (the caller discards it).
static int CLuaManagerImplRegisterPlatform(int luaModule)
{
    int platformPair[2];   // var_14 / var_10: the "Platform" subtable {value, ctrl} pair
    int globalPair[2];     // var_C  / var_8:  the module-global {value, ctrl} pair

    EngineLuaGlobalTable(globalPair, luaModule);                                      // sub_67C390 (0x62992A)
    EngineLuaEnsureTable((DWORD *)globalPair, (DWORD *)platformPair, "Platform");     // sub_67C2B0 (0x629940)

    // ---- the three platform enum constants on the "Platform" table ----
    RegisterPlatformConstant(platformPair, "Unknown", 0.0f);      // inline block (0x629951)
    RegisterPlatformConstant(platformPair, "Xbox360", 1.0f);      // inline block (0x62999E)
    RegisterPlatformConstant(platformPair, "Win32",   2.0f);      // inline block (0x6299ED)

    // ---- the two module globals (0x629A34 - 0x629A55) ----
    EngineLuaRegisterIntGet(globalPair, "GetPlatform", (void *)PlatformGetPlatform);       // sub_618590 (0x629A42)
    RegisterFnBuiltin(globalPair, "GetMemoryStats", (int)PlatformGetMemoryStats, (int)EngineLuaFnUpvalue);   // sub_67C6E0 (0x629A55)

    // ---- the epilogue: release the two pairs (0x629A5A - 0x629AC4) ----
    ReleaseLookupCtrl((DWORD)platformPair[1]);    // the "Platform" pair
    platformPair[0] = 0;
    platformPair[1] = 0;

    // the global pair: never zeroed -- its ctrl release result is the return
    // value (the original's final InterlockedDecrement / LHFree eax; the
    // caller discards it, and LHFree is void in this build).
    {
        int result = globalPair[1];
        if (result != 0)
        {
            result = InterlockedDecrement((volatile LONG *)globalPair[1]);
            if (result == 0)
            {
                DWORD *b = (DWORD *)globalPair[1];
                ((void (*)(DWORD))b[1])(b[2]);
                LHFree(b);
            }
        }
        return result;
    }
}

// sub_629AD0 (0x629AD0 - 0x629B65) -- CLuaManagerImplRegisterGarbageCollector: the garbage-collector setters:
// SetGarbageCollectorStepSize / SetToUseGarbageCollectorStepSize /
// SetMillisecondsForGarbageCollectorToTake.  Stub: returns 0.
static int CLuaManagerImplRegisterGarbageCollector(int size) { (void)size; return 0; }

// sub_637B20 (0x637B20 - 0x63A3C1) -- CLuaManagerImplRegisterConsoleScripts: the console-script / video-mode debug
// table: AddOptionalStartupConsoleScript / ReloadShaderBank /
// ResetShaderUsageRecorder / RunDetailSettingsBenchmark / SetVideoMode.
// Stub: returns 0.
static int CLuaManagerImplRegisterConsoleScripts(int size) { (void)size; return 0; }

// sub_6E9A10 (0x6E9A10 - 0x6E9DA5) -- CLuaManagerImplRegisterEntityMeta: the EntityMetatable: IsAlive / IsCorpse /
// IsManagedLocally / GetCorpse / GetPosition.  Stub: returns 0.
static int CLuaManagerImplRegisterEntityMeta(int size) { (void)size; return 0; }

// sub_EC4800 (0xEC4800 - 0xEC49D9) -- CLuaManagerImplRegisterInventoryItem: the InventoryItemPtrMetatable: GetRecord /
// GetOwner / GetCount / GetWeaponLevel / GetDamageEstimate.  Stub: returns 0.
static int CLuaManagerImplRegisterInventoryItem(int size) { (void)size; return 0; }

// sub_EC2D50 (0xEC2D50 - 0xEC3045) -- CLuaManagerImplRegisterAnimControl: the AnimControlSimpleMetatable: __gc /
// GetAnimDuration / GetDeltaMovementBetweenTimes / GetTotalMovementDistance /
// GetTotalRotationAngle.  Stub: returns 0.
static int CLuaManagerImplRegisterAnimControl(int size) { (void)size; return 0; }

// sub_7787A0 (0x7787A0 - 0x77891E) -- CLuaManagerImplRegisterSearchHandle: the SearchHandleMetatable: GetPersistData /
// __viz / __gc + the "SearchHandlePersist" pair.  Stub: returns 0.
static int CLuaManagerImplRegisterSearchHandle(int size) { (void)size; return 0; }

// sub_9FA4E0 (0x9FA4E0 - 0x9FA675) -- CLuaManagerImplRegisterMessageEvents: the "MessageEvents" table: PostMessage /
// IsMessagePosted / IsMessageSentBy / IsMessageSentTo.  Stub: returns 0.
static int CLuaManagerImplRegisterMessageEvents(int size) { (void)size; return 0; }

// sub_9F8230 (0x9F8230 - 0x9F83A9) -- CLuaManagerImplRegisterMessageEvent: the MessageEventMetatable: GetType /
// GetTypeName / GetPosition / GetExtraDataAsNumber / GetExtraDataAsID.
// Stub: returns 0.
static int CLuaManagerImplRegisterMessageEvent(int size) { (void)size; return 0; }

// sub_E60FB0 (0xE60FB0 - 0xE611D4) -- CLuaManagerImplRegisterRecord: the RecordPtrMetatable: IsNull / GetBoolean /
// GetU32 / GetS32 / GetFloat.  Stub: returns 0.
static int CLuaManagerImplRegisterRecord(int size) { (void)size; return 0; }

// sub_EC20D0 (0xEC20D0 - 0xEC2331) -- CLuaManagerImplRegisterDummyObjects: the "DummyObjects" table.  Stub: returns 0.
static int CLuaManagerImplRegisterDummyObjects(int size) { (void)size; return 0; }

// sub_EBD600 (0xEBD600 - 0xEBECE9) -- CLuaManagerImplRegisterGui: the "GUI" table (IsHero / SetHourGlassFillState /
// SetShowHourGlass / SetShowWorldMapKingdomCash).  Stub: returns 0.
static int CLuaManagerImplRegisterGui(int size) { (void)size; return 0; }

// sub_D48870 (0xD48870 - 0xD48B35) -- CLuaManagerImplRegisterSoundTools: the "SoundTools" table: PlayMusicAndAtmosForLevel /
// SetMusicAndAtmosToStartOnNextLevelLoad / PlayMainMusic / RestartMainMusic.
// Stub: returns 0.
static int CLuaManagerImplRegisterSoundTools(int size) { (void)size; return 0; }

// sub_EB27A0 (0xEB27A0 - 0xEB2915) -- CLuaManagerImplRegisterLookAtHandle: the LookAtHandleMetatable: IsValid / Clear /
// GetPersistData / __viz / __gc.  Stub: returns 0.
static int CLuaManagerImplRegisterLookAtHandle(int size) { (void)size; return 0; }

// sub_6C5D60 (0x6C5D60 - 0x6C6006) -- CLuaManagerImplRegisterEntityManager: the "EntityManager" table: GetEntityFromRecordID /
// E3BodgeReload / SetLayerToPreserve / SetAllowDeferECMessages.  Stub: returns 0.
static int CLuaManagerImplRegisterEntityManager(int size) { (void)size; return 0; }

// sub_D519C0 (0xD519C0 - 0xD51ADF) -- CLuaManagerImplRegisterCreature: the "Creature" table: PlaceNear / PlaceNearButNotTooNear /
// GetHollowManMoveDest / PlaceAllyNearHero.  Stub: returns 0.
static int CLuaManagerImplRegisterCreature(int size) { (void)size; return 0; }

// sub_EB1810 (0xEB1810 - 0xEB196B) -- CLuaManagerImplRegisterZoomer: the CZoomerMetatable: GetPosition / GetDestination /
// SetPosition / SetDestination.  Stub: returns 0.
static int CLuaManagerImplRegisterZoomer(int size) { (void)size; return 0; }

// sub_B6BF80 (0xB6BF80 - 0xB6C13B) -- CLuaManagerImplRegisterMusic: the "CrescendoMusic" table: StartMusic /
// VictoryMusicThenStop / StopMusic / SetMusicLevels.  Stub: returns 0.
static int CLuaManagerImplRegisterMusic(int size) { (void)size; return 0; }

// sub_ABCF30 (0xABCF30 - 0xABD024) -- CLuaManagerImplRegisterVisibility: the entity-visibility globals:
// IsEntityToUpdateWithFrequency / IsEntityVisibleOnScreen /
// StartRequestIsEntityVisibleOnRemoteScreen / IsPositionVisibleOnScreen /
// IsPositionInCameraFrustrum.  Stub: returns 0.
static int CLuaManagerImplRegisterVisibility(int size) { (void)size; return 0; }

// sub_BC2CD0 (0xBC2CD0 - 0xBC2DA2) -- CLuaManagerImplRegisterSleepMenu: the "SleepMenu" table: ShowSleepMenu /
// IsVisible.  Stub: returns 0.
static int CLuaManagerImplRegisterSleepMenu(int size) { (void)size; return 0; }

// sub_9C02F0 (0x9C02F0 - 0x9C0385) -- CLuaManagerImplRegisterDebugNav: the debug table: SetDrawNavGraph /
// SetDrawNavMesh / SetDrawBoundingBoxes.  Stub: returns 0.
static int CLuaManagerImplRegisterDebugNav(int size) { (void)size; return 0; }

// sub_825E60 (0x825E60 - 0x825F41) -- CLuaManagerImplRegisterDebugEntityNames: the debug table: SetDrawEntityNames /
// SetDrawEntityNamesFilter / SetDrawEntityNamesRadius / SetDrawEntityTypes /
// SetDrawEntityTypesFilter.  Stub: returns 0.
static int CLuaManagerImplRegisterDebugEntityNames(int size) { (void)size; return 0; }

// sub_EAA780 (0xEAA780 - 0xEAA7EF) -- CLuaManagerImplRegisterDebugLookAt: the debug table: SetEnableLookAt.  Stub: returns 0.
static int CLuaManagerImplRegisterDebugLookAt(int size) { (void)size; return 0; }

// sub_85B360 (0x85B360 - 0x85B6C2) -- CLuaManagerImplRegisterDebugFreeCamera: the debug table: SetUseFreeCamera /
// SetFreeCamController / GetUseFreeCamera / SetTrackedEntity / GetTrackedEntity.
// Stub: returns 0.
static int CLuaManagerImplRegisterDebugFreeCamera(int size) { (void)size; return 0; }

// sub_AC2730 (0xAC2730 - 0xAC27B2) -- CLuaManagerImplRegisterDebugNavPaths: the debug table: SetDrawNavPaths /
// SetDrawNavLines.  Stub: returns 0.
static int CLuaManagerImplRegisterDebugNavPaths(int size) { (void)size; return 0; }

// sub_E9AAA0 (0xE9AAA0 - 0xE9AB0F) -- CLuaManagerImplRegisterDebugLoco: the debug table: SetDrawLocoDebug.  Stub: returns 0.
static int CLuaManagerImplRegisterDebugLoco(int size) { (void)size; return 0; }

// sub_A13350 (0xA13350 - 0xA1361D) -- CLuaManagerImplRegisterWorldMap: the CWorldMapEntity / CWorldMapCharacter
// metatable registration (the "CWorldMapEntity" / "CWorldMapCharacterPersist" /
// CWorldMapCharacter pair).  Stub: returns 0.
static int CLuaManagerImplRegisterWorldMap(int size) { (void)size; return 0; }

// sub_6F9690 (0x6F9690 - 0x6F978B) -- CLuaManagerImplInitialiseSerialise:
// run the ~30 per-component serialise initialisers in sequence (sub_6F87C0,
// sub_E60EB0, sub_62CD50, sub_629910, sub_629AD0, sub_637B20, sub_6E9A10,
// sub_EC4800, sub_EC2D50, sub_7787A0, sub_9FA4E0, sub_9F8230, sub_E60FB0,
// sub_EC20D0, sub_EBD600, sub_D48870, sub_EB27A0, sub_6C5D60, sub_D519C0,
// sub_EB1810, sub_B6BF80, sub_ABCF30, sub_BC2CD0, sub_9C02F0, sub_825E60,
// sub_EAA780, sub_85B360, sub_AC2730, sub_E9AAA0, sub_A13350) over the impl's +0
// (the *impl word each callee takes); returns the last one's eax.
// thiscall (the impl in ECX).
// [NOT byte-identical] placement-dependent (the ~30 relative calls into the
// VM-internal registration helpers) and it reads the impl's +0 slot.  The
// callees that are still no-op stubs are documented below (each keeps its IDA
// address); CLuaManagerImplRegisterWorld sub_6F87C0, ...RegisterGdb sub_E60EB0,
// ...RegisterVector2 sub_62CD50 and ...RegisterPlatform sub_629910 are
// implemented.
//
//  int CLuaManagerImplInitialiseSerialise(void *impl)
static int CLuaManagerImplInitialiseSerialise(void *impl)
{
    int size = *(int *)impl;

    CLuaManagerImplRegisterWorld(impl, size);         // sub_6F87C0
    CLuaManagerImplRegisterGdb(size);                 // sub_E60EB0
    CLuaManagerImplRegisterVector2(size);             // sub_62CD50
    CLuaManagerImplRegisterPlatform(size);            // sub_629910
    CLuaManagerImplRegisterGarbageCollector(size);    // sub_629AD0
    CLuaManagerImplRegisterConsoleScripts(size);      // sub_637B20
    CLuaManagerImplRegisterEntityMeta(size);          // sub_6E9A10
    CLuaManagerImplRegisterInventoryItem(size);       // sub_EC4800
    CLuaManagerImplRegisterAnimControl(size);         // sub_EC2D50
    CLuaManagerImplRegisterSearchHandle(size);        // sub_7787A0
    CLuaManagerImplRegisterMessageEvents(size);       // sub_9FA4E0
    CLuaManagerImplRegisterMessageEvent(size);        // sub_9F8230
    CLuaManagerImplRegisterRecord(size);              // sub_E60FB0
    CLuaManagerImplRegisterDummyObjects(size);        // sub_EC20D0
    CLuaManagerImplRegisterGui(size);                 // sub_EBD600
    CLuaManagerImplRegisterSoundTools(size);          // sub_D48870
    CLuaManagerImplRegisterLookAtHandle(size);        // sub_EB27A0
    CLuaManagerImplRegisterEntityManager(size);       // sub_6C5D60
    CLuaManagerImplRegisterCreature(size);            // sub_D519C0
    CLuaManagerImplRegisterZoomer(size);              // sub_EB1810
    CLuaManagerImplRegisterMusic(size);               // sub_B6BF80
    CLuaManagerImplRegisterVisibility(size);          // sub_ABCF30
    CLuaManagerImplRegisterSleepMenu(size);           // sub_BC2CD0
    CLuaManagerImplRegisterDebugNav(size);            // sub_9C02F0
    CLuaManagerImplRegisterDebugEntityNames(size);    // sub_825E60
    CLuaManagerImplRegisterDebugLookAt(size);         // sub_EAA780
    CLuaManagerImplRegisterDebugFreeCamera(size);     // sub_85B360
    CLuaManagerImplRegisterDebugNavPaths(size);       // sub_AC2730
    CLuaManagerImplRegisterDebugLoco(size);           // sub_E9AAA0
    return CLuaManagerImplRegisterWorldMap(size);     // sub_A13350
}

//  KoreModulePacing globals (original IDs kept):
//  0x1C8B12C cached param-3 (KB) value, 0x1C8B100 the busy-wait tolerance
//  (seconds), 0x1C88FF4 the param-5 payload for the byte_1DBDB9D branch,
//  0x1DBDB9C/0x1DBDB9D the entry/mode bytes, 0x1DBDBA0 the stamped engine
//  time (int), 0x1DC4B40 the pacing critical section.  The first-time-init
//  flags / the critical section start zero (BSS).
static CRITICAL_SECTION g_stru_1DC4B40;                   // 0x1DC4B40
static int               g_stru_1DC4B40_inited = 0;
static unsigned char     g_byte_1DBDB9C = 0;              // 0x1DBDB9C
static unsigned char     g_byte_1DBDB9D = 0;              // 0x1DBDB9D
static float             g_dword_1C8B12C = 5120.0f;       // 0x1C8B12C
static double            g_dbl_1C8B100 = 0.002;           // 0x1C8B100
static int               g_dword_1C88FF4 = 180;           // 0x1C88FF4
static int               g_dword_1DBDBA0 = 0;             // 0x1DBDBA0

//  KoreModulePacing  (0x627FC0 - 0x6280FA)  -- pace / throttle a Kore module:
//  guard the pacing critical section (stru_1DC4B40), set byte_1DBDB9C = 1,
//  read param 3 via KoreModuleSetParam (the module is in esi, cdecl), and --
//  when the flag is set OR the param exceeds 1.1x the cached dword_1C8B12C --
//  stamp the engine time into dword_1DBDBA0 (x87 round-toward-zero fistp, i.e.
//  truncation toward zero) and reset params 2 / 0 / 3 (the new param 3, KB, is
//  cached back into dword_1C8B12C); otherwise, when byte_1DBDB9D != 0, set
//  param 5 (dword_1C88FF4 = 180) and param 0 = 0; else busy-wait with param 5
//  = 250 until GetEngineTime() + dbl_1C8B100 elapses, then set param 0 = 0.
//  Finally clear byte_1DBDB9C and release the guard (CsGuardRelease).
//  cdecl (the Kore module in a1, the flag in a2).  [NOT byte-identical]
//  placement-dependent (the relative calls to GetEngineTime / KoreModuleSetParam
//  and the Enter / Leave IAT slots) and reads the high-VA globals at their
//  original addresses.
static void KoreModulePacing(int koreModule, int flag)
{
    if (!g_stru_1DC4B40_inited)
    {
        InitializeCriticalSection(&g_stru_1DC4B40);
        g_stru_1DC4B40_inited = 1;
    }

    // CsGuardAcquire(&guard, &stru_1DC4B40, 0): unconditional enter, held = 1
    EnterCriticalSection(&g_stru_1DC4B40);
    g_byte_1DBDB9C = 1;

    float v2 = (float)KoreModuleSetParam(koreModule, 3, 0);

    if (flag != 0 || v2 > g_dword_1C8B12C * 1.1f)   // 0x1AE9F10 = 1.1f (rdata)
    {
        double t = GetEngineTime();
        // The original saves the x87 control word, sets rounding to chop and
        // fistp's the double into an int (truncation toward zero); engine
        // time is >= 0, so floor(t) == truncation toward zero.
        g_dword_1DBDBA0 = (int)floor(t);
        KoreModuleSetParam(koreModule, 2, 0);
        KoreModuleSetParam(koreModule, 0, 0);
        g_dword_1C8B12C = (float)KoreModuleSetParam(koreModule, 3, 0);
    }
    else if (g_byte_1DBDB9D != 0)
    {
        KoreModuleSetParam(koreModule, 5, g_dword_1C88FF4);
        KoreModuleSetParam(koreModule, 0, 0);
    }
    else
    {
        double v3 = GetEngineTime() + g_dbl_1C8B100;
        do
        {
            KoreModuleSetParam(koreModule, 5, 250);
        } while (v3 > GetEngineTime());
        KoreModuleSetParam(koreModule, 0, 0);
    }

    g_byte_1DBDB9C = 0;
    LeaveCriticalSection(&g_stru_1DC4B40);          // CsGuardReleased
}

// sub_6F9790 (0x6F9790 - 0x6F9875) -- CLuaManagerImplRunSerialiseScript:
// the impl method the CLuaManager::RunSerialiseScript wrapper (0x6F9880)
// forwards to -- the impl object is the CLuaManager's +4 slot (thiscall).  It
// builds the serialise-script path (SharedSlotConcat of the two serialise-
// script globals g_dword_1DBE2B0 / g_dword_1DC2680), converts it to wide
// (F3WStringFromAnsi), hashes it (GetWideStringHash, sub_56DFD0) and tests the
// hash for a recorded error (ScriptHashHasError, sub_180AF10); on an error it
// builds the message "Lua serialise script \"<path>\" has an error in it"
// (SharedSlotConcatLiteral + MakeSettingsFilePath) and logs it (LogScriptError,
// sub_629660, over *impl / the impl's +0 + the path slot + the message slot),
// releasing the two message slots.  It then finalises the run with
// CLuaManagerImplInitialisePermanents(impl) (sub_6F0BF0) /
// CLuaManagerImplInitialiseSerialise(impl) (sub_6F9690) /
// KoreModulePacing(*impl, 1) (sub_627FC0), frees the wide string's heap
// buffer (when it grew past the SSO), and releases the path slot -- the return
// value is that slot's new live-slot count (ReleaseSharedSlot's eax).  Sole
// caller: the CLuaManagerRunSerialiseScript wrapper (0x6F9883).
// [NOT byte-identical] placement-dependent (the relative calls to the shared-
// slot / wide-string / release helpers + the __security_check_cookie) and it
// reads the high-VA serialise-script globals; the three remaining
// VM-internal callees are the documented no-op stubs above (LogScriptError
// sub_629660 is now implemented -- see its row in the byte-identity table;
// the fifth, GetWideStringHash sub_56DFD0, is implemented in gamemain.cpp;
// CLuaManagerImplInitialiseSerialise sub_6F9690 is now implemented as the
// call-graph dispatcher over 30 no-op stub leaves).  KoreModulePacing
// (sub_627FC0) is now implemented -- see its row above.
//
//  int CLuaManagerImplRunSerialiseScript(void *impl)
static int CLuaManagerImplRunSerialiseScript(void *impl)
{
    F3SharedBuffer *pathSlot = 0;   // the serialise-script path (v12)
    F3SharedBuffer *litSlot  = 0;   // "Lua serialise script \"<path>"  (v9)
    F3SharedBuffer *msgSlot  = 0;   // the full error message          (v8)
    F3WString       wstr;           // the wide path, 36 bytes         (v10 / v11)

    // Build the serialise-script path from the two global slots.
    SharedSlotConcat(&pathSlot, &g_dword_1DBE2B0, &g_dword_1DC2680);
    const char *pathStr = GetSlotString(&pathSlot);

    // Convert to wide, hash it, and test the hash for a recorded error.
    F3WStringFromAnsi(&wstr, pathStr);
    int hash     = GetWideStringHash(&wstr);
    int hasError = ScriptHashHasError(hash);

    // Drop the wide string's heap buffer when it grew past the SSO.
    if (wstr.cap >= 8)
        LHFree((void *)wstr.u.ptr);

    // On an error, log "Lua serialise script \"<path>\" has an error in it".
    if (hasError != 0)
    {
        SharedSlotConcatLiteral(&litSlot, "Lua serialise script \"", &pathSlot);
        MakeSettingsFilePath(&msgSlot, &litSlot, "\" has an error in it");
        LogScriptError(*(int *)impl, &pathSlot, &msgSlot);
        ReleaseSharedSlot(&msgSlot);
        ReleaseSharedSlot(&litSlot);
    }

    // Finalise the run.
    CLuaManagerImplInitialisePermanents(impl);    // sub_6F0BF0
    CLuaManagerImplInitialiseSerialise(impl);     // sub_6F9690
    KoreModulePacing(*(int *)impl, 1);            // sub_627FC0

    // Release the path slot; return its new live-slot count.
    return (int)ReleaseSharedSlot(&pathSlot);
}

// sub_6F9880 (0x6F9880 - 0x6F9888) -- CLuaManagerRunSerialiseScript:
// the 8-byte CLuaManager wrapper (thiscall: the 8-byte wrapper in ECX) that
// forwards to the impl: `mov ecx, [ecx+4]; jmp sub_6F9790` -- i.e. tail-call
// CLuaManagerImplRunSerialiseScript on the CLuaManager's +4 impl slot and
// return its eax.  ReinitEngineLua (0x61A51A) is the sole caller (the return
// value is discarded).
// [NOT byte-identical] placement-dependent (the relative `jmp` to
// CLuaManagerImplRunSerialiseScript is a 32-bit displacement that depends on
// where the thunk lands).
//
//  int CLuaManagerRunSerialiseScript(void *obj)
static int CLuaManagerRunSerialiseScript(void *obj)
{ return CLuaManagerImplRunSerialiseScript(*(void **)((char *)obj + 4)); }

// ============================================================================
//  RegisterEngineLuaFunctions  (0x6169D0 - 0x6171A5) and its 100 engine Lua
//  builtin wrappers (0x615B30 - 0x6169C0)
//
//  RegisterEngineLuaFunctions(luaModule) -- called from ReinitEngineLua
//  (0x61A526) on the freshly built Lua module -- installs the 100 engine
//  Set*/Get* Lua builtins (SetApplicationName, SetScreenResolution,
//  SetInitialWorldName, ..., SpotCheckSuccessful_6) on the module's
//  global table.  It first builds a 2-dword "GlobalTable" accessor on the
//  caller's stack (EngineLuaGlobalTable, sub_67C390), then for every
//  builtin calls the signature-matched registration helper (one of the
//  11 sub_6182xx/618x.. variants below: 124 bytes each, identical except
//  for the upvalue-marshalling function sub_617AD0..sub_618790 handed to
//  KoreRegisterBuiltinClosure) with ("LuaName", wrapper-fn) -- each helper
//  reserves 8 bytes on the VM value stack, writes the wrapper pointer,
//  installs the builtin closure, stores the name in the global table
//  (EngineLuaStoreGlobalName, sub_67C540) and registers it with the builtin-name registry
//  (KoreRegisterBuiltinName, -2).  The tail releases the accessor's
//  refcounted control block (InterlockedDecrement; on zero, dispatch its
//  release callback + LHFree).  All the registration machinery is VM-
//  internal (Kore VM builtin-closure / global-table code) -- the helpers
//  are documented no-op stubs.  [NOT byte-identical] placement-dependent
//  (100+ relative calls) and it references the high-VA .rdata name
//  strings + the high-VA engine state globals below.
//
//  The 100 wrapper functions (0x615B30 - 0x6169C0) are the engine
//  implementations of the builtins: tiny C functions named for their Lua
//  name, backed by the engine Lua state globals 0x1DBD01C-0x1DBD118
//  (flags + shared-name slots) and 0x1C86BD5-0x1C86C58 (renderer /
//  spot-check state).  SetUseRetailFrontEnd / SetToCreateNewSaveFilePerSave
//  / SetFrontEndDemoMode register one-byte `retn` no-ops (nullsub_6 / 5 / 4).
//  SetLevelNameStartsWithACS (sub_6166C0) is also called from code
//  (sub_677010, 0x677151); AddAudioBank (sub_616910) likewise (sub_71A230,
//  0x71A33B).
// ============================================================================

// ---- the engine Lua builtin state globals -------------------------------
// 0x1DBD048-0x1DBD0D0: the engine Lua name slots (F3SharedBuffer*) --
// application/level/scenario/start-point names for the initial, GUI, PVP
// and front-end contexts, the hero / henchman setup, the script names and
// the gameflow state (shared with the frontend: gamemain.cpp keeps its own
// module-local copy of the 0x1DBD048 object).
// 0x1DBD048: ApplicationName -- the engine-wide shared slot (g_slot_1DBD048,
// defined in common/common.cpp). Shared with gamemain.cpp's window-title path
// so a name set here by SetApplicationName is visible to the worker window.
static F3SharedBuffer *g_slot_1DBD04C = 0;   // 0x1DBD04C: AIScriptName
static F3SharedBuffer *g_slot_1DBD050 = 0;   // 0x1DBD050: CameraScriptName
static F3SharedBuffer *g_slot_1DBD054 = 0;   // 0x1DBD054: QuestScriptName
static F3SharedBuffer *g_slot_1DBD058 = 0;   // 0x1DBD058: GeneralSetupScriptName
static F3SharedBuffer *g_slot_1DBD05C = 0;   // 0x1DBD05C: InitialWorldName
static F3SharedBuffer *g_slot_1DBD060 = 0;   // 0x1DBD060: InitialLevelName
static F3SharedBuffer *g_slot_1DBD064 = 0;   // 0x1DBD064: InitialScenarioName
static F3SharedBuffer *g_slot_1DBD068 = 0;   // 0x1DBD068: InitialStartPointName
static F3SharedBuffer *g_slot_1DBD06C = 0;   // 0x1DBD06C: InitialSaveGameName
static F3SharedBuffer *g_slot_1DBD070 = 0;   // 0x1DBD070: InitialClientSaveGameName
static F3SharedBuffer *g_slot_1DBD074 = 0;   // 0x1DBD074: GUIWorldName
static F3SharedBuffer *g_slot_1DBD078 = 0;   // 0x1DBD078: GUILevelName
static F3SharedBuffer *g_slot_1DBD07C = 0;   // 0x1DBD07C: GUIScenarioName
static F3SharedBuffer *g_slot_1DBD080 = 0;   // 0x1DBD080: GUIStartPointName
static F3SharedBuffer *g_slot_1DBD084 = 0;   // 0x1DBD084: PVPWorldName
static F3SharedBuffer *g_slot_1DBD088 = 0;   // 0x1DBD088: PVPLevelName
static F3SharedBuffer *g_slot_1DBD08C = 0;   // 0x1DBD08C: PVPScenarioName
static F3SharedBuffer *g_slot_1DBD090 = 0;   // 0x1DBD090: PVPStartPointName
static F3SharedBuffer *g_slot_1DBD094 = 0;   // 0x1DBD094: FrontEndWorldName
static F3SharedBuffer *g_slot_1DBD098 = 0;   // 0x1DBD098: FrontEndLevelName
static F3SharedBuffer *g_slot_1DBD09C = 0;   // 0x1DBD09C: FrontEndScenarioName
static F3SharedBuffer *g_slot_1DBD0A0 = 0;   // 0x1DBD0A0: FrontEndStartPointName
static F3SharedBuffer *g_unk_1DBD0A4 = 0;    // 0x1DBD0A4: ControlSystemRecordName
static F3SharedBuffer *g_slot_1DBD0A8 = 0;   // 0x1DBD0A8: InitialHeroEntityName
static F3SharedBuffer *g_slot_1DBD0AC = 0;   // 0x1DBD0AC: InitialHenchmanEntityName
static F3SharedBuffer *g_slot_1DBD0B0 = 0;   // 0x1DBD0B0: InitialHeroMeleeWeapon
static F3SharedBuffer *g_slot_1DBD0B4 = 0;   // 0x1DBD0B4: InitialHeroRangedWeapon
static F3SharedBuffer *g_slot_1DBD0B8 = 0;   // 0x1DBD0B8: InitialHenchmanMeleeWeapon
static F3SharedBuffer *g_slot_1DBD0BC = 0;   // 0x1DBD0BC: InitialHenchmanRangedWeapon
static F3SharedBuffer *g_slot_1DBD0C0 = 0;   // 0x1DBD0C0: InitialHeroScriptTypeIdentifier
static F3SharedBuffer *g_slot_1DBD0C4 = 0;   // 0x1DBD0C4: OverriddenDogCharacterRecordName
static F3SharedBuffer *g_slot_1DBD0C8 = 0;   // 0x1DBD0C8: OverriddenClientDogCharacterRecordName
static F3SharedBuffer *g_slot_1DBD0CC = 0;   // 0x1DBD0CC: GameflowScriptEnum
static F3SharedBuffer *g_slot_1DBD0D0 = 0;   // 0x1DBD0D0: GameflowScriptState
// 0x1DBD0EC: the level-name slot SetLevelNameStartsWithACS copies the arg
// slot over (the "ACS"-prefix level fallback name).
static F3SharedBuffer *g_slot_1DBD0EC = 0;   // 0x1DBD0EC: level name slot
// 0x1DBD104 / 0x1DBD118 / 0x1DBD11C: the optional-startup-script list
// (head node, tail node, tail's next pointer) appended by
// AddOptionalStartupScript (sub_55EAF0 list nodes, 12 bytes each).
static int g_list_1DBD104 = 0;   // 0x1DBD104: optional startup-script list head node
static int g_list_1DBD118 = 0;   // 0x1DBD118: list tail node
static int g_list_1DBD11C = 0;   // 0x1DBD11C: tail node's next pointer
// 0x1DBDD4C: the Kore VM core object SetLevelNameStartsWithACS probes
// (sub_673C50 returns it; 0 = no live VM).
static int g_dword_1DBDD4C = 0;   // 0x1DBDD4C: the Kore VM core object
// 0x1DBD0F0: the audio-bank registry AddAudioBank adds banks into
// (AudioBankRegistryAdd's this object).
static int g_unk_1DBD0F0[5] = { 0 };  // 0x1DBD0F0: the audio-bank registry object (5 dwords)

// 0x1C86BD5-0x1C86C58: the engine Lua renderer / gameplay flags and the
// SpotCheck expected/actual pairs.  (byte_1DBD02A / byte_1DBD02B live in
// the word g_word_1DBD02A already declared with the VM globals above.)
static unsigned char g_byte_1DBD019 = 0;    // 0x1DBD019: SetOpeningLoadingScreen
static unsigned char g_byte_1DBD01C = 0;    // 0x1DBD01C: SetAllowAllSkipStates
static unsigned char g_byte_1DBD01D = 0;    // 0x1DBD01D: IsToStartGameflow
static unsigned char g_byte_1DBD01E = 0;    // 0x1DBD01E: IsToStartPVPMode
static int           g_dword_1DBD020 = 0;   // 0x1DBD020: GetDemoMode
static unsigned char g_byte_1DBD036 = 0;    // 0x1DBD036: GetDifficultySetToHard
static unsigned char g_byte_1DBD03F = 0;    // 0x1DBD03F: (set/get)LiveFunctionalityDisabled
static unsigned char g_byte_1C86BD5 = 0;    // 0x1C86BD5: SetStartMusicAndAtmosOnLevelLoad
static unsigned char g_byte_1C86BD9 = 0;    // 0x1C86BD9: GetUseRetailFrontEnd
static unsigned char g_byte_1C86BDF = 0;    // 0x1C86BDF: SetVSync
static int           g_dword_1C86BE0 = 0;   // 0x1C86BE0: GetMillisecondsToWaitForLuaDebugger
static int           g_dword_1C86BF0 = 0;   // 0x1C86BF0: SetVSyncThreshold
static int           g_dword_1C86BF4 = 0;   // 0x1C86BF4: SetMSToShowLegalScreen
static int           g_dword_1C86C08 = 0;   // 0x1C86C08: SetPresentationInterval
static unsigned char g_byte_1C86C0F = 0;    // 0x1C86C0F: SetDoFinalMarketplaceOfferCheck
static unsigned char g_byte_1C86C15 = 0;    // 0x1C86C15: SetDevFrontendSignin
static unsigned char g_byte_1C86C16 = 0;    // 0x1C86C16: SetAllowMultiplayerJoining
static int           g_dword_1C86C18[12] = { 0 };  // 0x1C86C18-0x1C86C48: 6 SpotCheck expected/actual pairs
static int           g_dword_1C86C54 = 0;   // 0x1C86C54: screen width (Set/GetScreenResolution)
static int           g_dword_1C86C58 = 0;   // 0x1C86C58: screen height

// ----------------------------------------------------------------
//  The 11 builtin registration helpers (all 0x618290 + n*0x80, 124 bytes
//  each).  Shared body (thiscall on the 2-dword GlobalTable accessor,
//  ("LuaName", wrapper-fn) on the stack): when the accessor's +0 is set,
//  run the sub_5DF650 pair fetch over the buffer's +0xCC cell, take the
//  fresh value-array slot from sub_5DC450 (pushing the {slot, 7} cell --
//  the 8-byte reserve), memcpy the wrapper pointer in, and
//  KoreRegisterBuiltinClosure(vm, <upvalue fn>, 1)
//  (the upvalue fn sub_617AD0..sub_618790 marshals the Lua args -- a string
//  to a shared slot, a bool, a float, ... -- per the builtin's signature),
//  EngineLuaStoreGlobalName (sub_67C540; hash the name + store it in the global table),
//  KoreRegisterBuiltinName(vm, -2, name), then roll the stack back.  VM-
//  internal -- out of scope; no-op stubs (the 11 variants differ ONLY in
//  the upvalue-marshalling function they hand KoreRegisterBuiltinClosure).
// ----------------------------------------------------------------
// sub_67C390 (0x67C390 - 0x67C3D8) -- EngineLuaGlobalTable: append "_G" to
// the module string pool (KoreAppendString, sub_407070 -- it stamps the
// {entry, 4} intern cell over the new top value slot), resolve it through the
// gettable event (KoreGettableEvent, sub_5E4E10) over the module's +0x30/+0x34
// container pair, stamp the resulting {value, tag} qword back over the same
// value slot, and assemble the {value, ctrl} pair into OUT via
// KoreBuiltinValueCtrlBlock (sub_67C090, the "GlobalTable" name -- which
// zeroes OUT at entry, so the pair is {0, 0} on the fail path).  Returns OUT.
// cdecl, two stack args; 7 in-tree call sites.  [NOT byte-identical]
// placement-dependent (the relative E8 calls into KoreAppendString /
// KoreGettableEvent / KoreBuiltinValueCtrlBlock); the original's
// thiscall + `retn 8` form of sub_67C090 reads buffer[0x1C]-8 and the cell's
// tag word itself, while the reimplementation passes them as parameters.
int *EngineLuaGlobalTable(int *obj, int luaModule)
{
    int     *buf  = (int *)luaModule;
    int      cursor;
    int     *cell;
    __int64  q;

    (void)KoreAppendString(luaModule, "_G", 2);                       // sub_407070
    cursor = buf[7];                                                  // buffer[0x1C] -- the new top after the intern
    cell = (int *)(cursor - 8);
    q = KoreGettableEvent(luaModule, buf[12], buf[13], cursor - 8);   // sub_5E4E10
    cell[0] = (int)q;
    cell[1] = (int)(q >> 32);
    (void)KoreBuiltinValueCtrlBlock((DWORD *)luaModule, "GlobalTable", (DWORD *)obj,   // sub_67C090
                                    (DWORD)(cursor - 8), (DWORD)cell[1]);
    return obj;
}
static void   EngineLuaRegisterString(int *obj, const char *name, void *fn) { (void)obj; (void)name; (void)fn; }   // sub_618290 (upvalue sub_617AD0: one string arg)
static void   EngineLuaRegisterPair(int *obj, const char *name, void *fn) { (void)obj; (void)name; (void)fn; }     // sub_618310 (upvalue sub_617B40: two string args)
static void   EngineLuaRegisterBoolGet(int *obj, const char *name, void *fn) { (void)obj; (void)name; (void)fn; }  // sub_618390 (upvalue sub_617BC0: no args -> bool)
static void   EngineLuaRegisterNumGet(int *obj, const char *name, void *fn) { (void)obj; (void)name; (void)fn; }   // sub_618410 (upvalue sub_617C10: no args -> number)
static void   EngineLuaRegisterFlagSet(int *obj, const char *name, void *fn) { (void)obj; (void)name; (void)fn; }  // sub_618490 (upvalue sub_617C60: one bool/nil arg)
static void   EngineLuaRegisterPairGet(int *obj, const char *name, void *fn) { (void)obj; (void)name; (void)fn; }  // sub_618510 (upvalue sub_617CD0: no args -> two numbers)
static void   EngineLuaRegisterIntGet(int *obj, const char *name, void *fn) { (void)obj; (void)name; (void)fn; }   // sub_618590 (upvalue sub_617D40: no args -> number)
static void   EngineLuaRegisterNoopSet(int *obj, const char *name, void *fn) { (void)obj; (void)name; (void)fn; }  // sub_618610 (upvalue sub_617D90: one bool arg, no-op body)
static void   EngineLuaRegisterIntSet(int *obj, const char *name, void *fn) { (void)obj; (void)name; (void)fn; }   // sub_618690 (upvalue sub_617E00: one number arg)
static void   EngineLuaRegisterMultiSet(int *obj, const char *name, void *fn) { (void)obj; (void)name; (void)fn; } // sub_618710 (upvalue sub_617E70: several args)
static void   EngineLuaRegisterStringGet(int *obj, const char *name, void *fn) { (void)obj; (void)name; (void)fn; }// sub_6189D0 (upvalue sub_618790: no args -> string)

// ----------------------------------------------------------------
//  The 100 engine Lua builtin wrappers (named for their Lua function;
//  only referenced as the function pointers the registration list pushes).
// ----------------------------------------------------------------

// ---- 1-string-arg name setters: CopySharedSlot(&engineSlot, argSlot) ----
// sub_615B30 (0x615B30 - 0x615B40) -- SetApplicationName: copy the arg slot into the ApplicationName slot.
static F3SharedBuffer **SetApplicationName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD048, arg); }
// sub_615B80 (0x615B80 - 0x615B90) -- SetInitialWorldName.
static F3SharedBuffer **SetInitialWorldName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD05C, arg); }
// sub_615B90 (0x615B90 - 0x615BA0) -- SetInitialLevelName.
static F3SharedBuffer **SetInitialLevelName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD060, arg); }
// sub_615BA0 (0x615BA0 - 0x615BB0) -- SetInitialScenarioName.
static F3SharedBuffer **SetInitialScenarioName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD064, arg); }
// sub_615BB0 (0x615BB0 - 0x615BC0) -- SetInitialStartPointName.
static F3SharedBuffer **SetInitialStartPointName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD068, arg); }
// sub_615BC0 (0x615BC0 - 0x615BD0) -- SetInitialSaveGameName.
static F3SharedBuffer **SetInitialSaveGameName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD06C, arg); }
// sub_615BD0 (0x615BD0 - 0x615BE0) -- SetInitialClientSaveGameName.
static F3SharedBuffer **SetInitialClientSaveGameName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD070, arg); }
// sub_615BE0 (0x615BE0 - 0x615BF0) -- SetGameflowScriptEnum.
static F3SharedBuffer **SetGameflowScriptEnum(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD0CC, arg); }
// sub_615BF0 (0x615BF0 - 0x615C00) -- SetGameflowScriptState. Non-static:
// engine/gamethread.cpp's CStartupComponentImplRelease (0x71E630) round-trips
// an empty shared slot through it during the impl release/rebuild.
F3SharedBuffer **SetGameflowScriptState(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD0D0, arg); }
// sub_615C00 (0x615C00 - 0x615C10) -- SetGUIWorldName.
static F3SharedBuffer **SetGUIWorldName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD074, arg); }
// sub_615C10 (0x615C10 - 0x615C20) -- SetGUILevelName.
static F3SharedBuffer **SetGUILevelName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD078, arg); }
// sub_615C20 (0x615C20 - 0x615C30) -- SetGUIScenarioName.
static F3SharedBuffer **SetGUIScenarioName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD07C, arg); }
// sub_615C30 (0x615C30 - 0x615C40) -- SetGUIStartPointName.
static F3SharedBuffer **SetGUIStartPointName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD080, arg); }
// sub_615C40 (0x615C40 - 0x615C50) -- SetPVPWorldName.
static F3SharedBuffer **SetPVPWorldName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD084, arg); }
// sub_615C50 (0x615C50 - 0x615C60) -- SetPVPLevelName.
static F3SharedBuffer **SetPVPLevelName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD088, arg); }
// sub_615C60 (0x615C60 - 0x615C70) -- SetPVPScenarioName.
static F3SharedBuffer **SetPVPScenarioName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD08C, arg); }
// sub_615C70 (0x615C70 - 0x615C80) -- SetPVPStartPointName.
static F3SharedBuffer **SetPVPStartPointName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD090, arg); }
// sub_615C80 (0x615C80 - 0x615C90) -- SetFrontEndWorldName.
static F3SharedBuffer **SetFrontEndWorldName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD094, arg); }
// sub_615C90 (0x615C90 - 0x615CA0) -- SetFrontEndLevelName.
static F3SharedBuffer **SetFrontEndLevelName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD098, arg); }
// sub_615CA0 (0x615CA0 - 0x615CB0) -- SetFrontEndScenarioName.
static F3SharedBuffer **SetFrontEndScenarioName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD09C, arg); }
// sub_615CB0 (0x615CB0 - 0x615CC0) -- SetFrontEndStartPointName.
static F3SharedBuffer **SetFrontEndStartPointName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD0A0, arg); }
// sub_615FC0 (0x615FC0 - 0x615FD0) -- SetInitialHeroEntityName.
static F3SharedBuffer **SetInitialHeroEntityName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD0A8, arg); }
// sub_615FD0 (0x615FD0 - 0x615FE0) -- SetInitialHenchmanEntityName.
static F3SharedBuffer **SetInitialHenchmanEntityName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD0AC, arg); }
// sub_615FE0 (0x615FE0 - 0x615FF0) -- SetInitialHeroMeleeWeapon.
static F3SharedBuffer **SetInitialHeroMeleeWeapon(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD0B0, arg); }
// sub_615FF0 (0x615FF0 - 0x616000) -- SetInitialHeroRangedWeapon.
static F3SharedBuffer **SetInitialHeroRangedWeapon(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD0B4, arg); }
// sub_616000 (0x616000 - 0x616010) -- SetInitialHenchmanMeleeWeapon.
static F3SharedBuffer **SetInitialHenchmanMeleeWeapon(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD0B8, arg); }
// sub_616010 (0x616010 - 0x616020) -- SetInitialHenchmanRangedWeapon.
static F3SharedBuffer **SetInitialHenchmanRangedWeapon(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD0BC, arg); }
// sub_616020 (0x616020 - 0x616030) -- SetInitialHeroScriptTypeIdentifier.
static F3SharedBuffer **SetInitialHeroScriptTypeIdentifier(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD0C0, arg); }
// sub_616030 (0x616030 - 0x616040) -- SetOverriddenDogCharacterRecordName.
static F3SharedBuffer **SetOverriddenDogCharacterRecordName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD0C4, arg); }
// sub_616040 (0x616040 - 0x616050) -- SetOverriddenClientDogCharacterRecordName.
static F3SharedBuffer **SetOverriddenClientDogCharacterRecordName(F3SharedBuffer **arg) { return CopySharedSlot(&g_slot_1DBD0C8, arg); }
// sub_6166A0 (0x6166A0 - 0x6166B5) -- SetScreenResolution: store (width, height) from the 2-dword arg.
static void SetScreenResolution(int *out) { g_dword_1C86C54 = out[0]; g_dword_1C86C58 = out[1]; }

// ---- no-arg getters --------------------------------------------------------
// sub_615D60 (0x615D60 - 0x615D65) -- IsToStartGameflow: byte_1DBD01D.
static int IsToStartGameflow(void) { return (int)g_byte_1DBD01D; }
// sub_615D70 (0x615D70 - 0x615D75) -- IsToStartPVPMode: byte_1DBD01E.
static int IsToStartPVPMode(void) { return (int)g_byte_1DBD01E; }
// sub_615D90 (0x615D90 - 0x615D95) -- GetDemoMode: dword_1DBD020.
static int GetDemoMode(void) { return g_dword_1DBD020; }
// sub_616070 (0x616070 - 0x616075) -- GetApplicationName: the ApplicationName slot.
static F3SharedBuffer **GetApplicationName(void) { return &g_slot_1DBD048; }
// sub_616080 (0x616080 - 0x616085) -- GetScreenResolution: write (width, height) into the 2-dword arg.
static int *GetScreenResolution(int *out) { out[0] = g_dword_1C86C54; out[1] = g_dword_1C86C58; return out; }
// sub_6160A0 (0x6160A0 - 0x6160A5) -- GetAIScriptName.
static F3SharedBuffer **GetAIScriptName(void) { return &g_slot_1DBD04C; }
// sub_6160B0 (0x6160B0 - 0x6160B5) -- GetCameraScriptName.
static F3SharedBuffer **GetCameraScriptName(void) { return &g_slot_1DBD050; }
// sub_6160C0 (0x6160C0 - 0x6160C5) -- GetQuestScriptName.
static F3SharedBuffer **GetQuestScriptName(void) { return &g_slot_1DBD054; }
// sub_6160D0 (0x6160D0 - 0x6160D5) -- GetGeneralSetupScriptName.
static F3SharedBuffer **GetGeneralSetupScriptName(void) { return &g_slot_1DBD058; }
// sub_6160E0 (0x6160E0 - 0x6160E5) -- GetInitialWorldName.
static F3SharedBuffer **GetInitialWorldName(void) { return &g_slot_1DBD05C; }
// sub_6160F0 (0x6160F0 - 0x6160F5) -- GetInitialLevelName.
static F3SharedBuffer **GetInitialLevelName(void) { return &g_slot_1DBD060; }
// sub_616100 (0x616100 - 0x616105) -- GetInitialScenarioName.
static F3SharedBuffer **GetInitialScenarioName(void) { return &g_slot_1DBD064; }
// sub_616110 (0x616110 - 0x616115) -- GetInitialStartPointName.
static F3SharedBuffer **GetInitialStartPointName(void) { return &g_slot_1DBD068; }
// sub_616120 (0x616120 - 0x616125) -- GetInitialSaveGameName.
static F3SharedBuffer **GetInitialSaveGameName(void) { return &g_slot_1DBD06C; }
// sub_616130 (0x616130 - 0x616135) -- GetInitialClientSaveGameName.
static F3SharedBuffer **GetInitialClientSaveGameName(void) { return &g_slot_1DBD070; }
// sub_616140 (0x616140 - 0x616145) -- GetGameflowScriptEnum.
static F3SharedBuffer **GetGameflowScriptEnum(void) { return &g_slot_1DBD0CC; }
// sub_616150 (0x616150 - 0x616155) -- GetGameflowScriptState.
static F3SharedBuffer **GetGameflowScriptState(void) { return &g_slot_1DBD0D0; }
// sub_616160 (0x616160 - 0x616165) -- GetGUIWorldName.
static F3SharedBuffer **GetGUIWorldName(void) { return &g_slot_1DBD074; }
// sub_616170 (0x616170 - 0x616175) -- GetGUILevelName.
static F3SharedBuffer **GetGUILevelName(void) { return &g_slot_1DBD078; }
// sub_616180 (0x616180 - 0x616185) -- GetGUIScenarioName.
static F3SharedBuffer **GetGUIScenarioName(void) { return &g_slot_1DBD07C; }
// sub_616190 (0x616190 - 0x616195) -- GetGUIStartPointName.
static F3SharedBuffer **GetGUIStartPointName(void) { return &g_slot_1DBD080; }
// sub_6161A0 (0x6161A0 - 0x6161A5) -- GetPVPWorldName.
static F3SharedBuffer **GetPVPWorldName(void) { return &g_slot_1DBD084; }
// sub_6161B0 (0x6161B0 - 0x6161B5) -- GetPVPLevelName.
static F3SharedBuffer **GetPVPLevelName(void) { return &g_slot_1DBD088; }
// sub_6161C0 (0x6161C0 - 0x6161C5) -- GetPVPScenarioName.
static F3SharedBuffer **GetPVPScenarioName(void) { return &g_slot_1DBD08C; }
// sub_6161D0 (0x6161D0 - 0x6161D5) -- GetPVPStartPointName.
static F3SharedBuffer **GetPVPStartPointName(void) { return &g_slot_1DBD090; }
// sub_6161E0 (0x6161E0 - 0x6161E5) -- GetFrontEndWorldName.
static F3SharedBuffer **GetFrontEndWorldName(void) { return &g_slot_1DBD094; }
// sub_6161F0 (0x6161F0 - 0x6161F5) -- GetFrontEndLevelName.
static F3SharedBuffer **GetFrontEndLevelName(void) { return &g_slot_1DBD098; }
// sub_616200 (0x616200 - 0x616205) -- GetFrontEndScenarioName.
static F3SharedBuffer **GetFrontEndScenarioName(void) { return &g_slot_1DBD09C; }
// sub_616210 (0x616210 - 0x616215) -- GetFrontEndStartPointName.
static F3SharedBuffer **GetFrontEndStartPointName(void) { return &g_slot_1DBD0A0; }
// sub_616230 (0x616230 - 0x616235) -- GetControlSystemRecordName.
static F3SharedBuffer **GetControlSystemRecordName(void) { return &g_unk_1DBD0A4; }
// sub_616240 (0x616240 - 0x616245) -- GetInitialHeroEntityName.
static F3SharedBuffer **GetInitialHeroEntityName(void) { return &g_slot_1DBD0A8; }
// sub_616250 (0x616250 - 0x616255) -- GetInitialHenchmanEntityName.
static F3SharedBuffer **GetInitialHenchmanEntityName(void) { return &g_slot_1DBD0AC; }
// sub_616260 (0x616260 - 0x616265) -- GetInitialHeroMeleeWeapon.
static F3SharedBuffer **GetInitialHeroMeleeWeapon(void) { return &g_slot_1DBD0B0; }
// sub_616270 (0x616270 - 0x616275) -- GetInitialHeroRangedWeapon.
static F3SharedBuffer **GetInitialHeroRangedWeapon(void) { return &g_slot_1DBD0B4; }
// sub_616280 (0x616280 - 0x616285) -- GetInitialHenchmanMeleeWeapon.
static F3SharedBuffer **GetInitialHenchmanMeleeWeapon(void) { return &g_slot_1DBD0B8; }
// sub_616290 (0x616290 - 0x616295) -- GetInitialHenchmanRangedWeapon.
static F3SharedBuffer **GetInitialHenchmanRangedWeapon(void) { return &g_slot_1DBD0BC; }
// sub_6162A0 (0x6162A0 - 0x6162A5) -- GetInitialHeroScriptTypeIdentifier.
static F3SharedBuffer **GetInitialHeroScriptTypeIdentifier(void) { return &g_slot_1DBD0C0; }
// sub_6162B0 (0x6162B0 - 0x6162B5) -- GetOverriddenDogCharacterRecordName.
static F3SharedBuffer **GetOverriddenDogCharacterRecordName(void) { return &g_slot_1DBD0C4; }
// sub_6162C0 (0x6162C0 - 0x6162C5) -- GetOverriddenClientDogCharacterRecordName.
static F3SharedBuffer **GetOverriddenClientDogCharacterRecordName(void) { return &g_slot_1DBD0C8; }
// sub_6162D0 (0x6162D0 - 0x6162D5) -- GetMillisecondsToWaitForLuaDebugger.
static int GetMillisecondsToWaitForLuaDebugger(void) { return g_dword_1C86BE0; }
// sub_6162E0 (0x6162E0 - 0x6162E5) -- IsReleaseBuild: always 1 in this build.
static int IsReleaseBuild(void) { return 1; }
// sub_6162F0 (0x6162F0 - 0x6162F5) -- GetUseRetailFrontEnd: byte_1C86BD9.
static int GetUseRetailFrontEnd(void) { return (int)g_byte_1C86BD9; }
// sub_616640 (0x616640 - 0x616645) -- IsLiveFunctionalityDisabled: byte_1DBD03F.
static int IsLiveFunctionalityDisabled(void) { return (int)g_byte_1DBD03F; }
// sub_616550 (0x616550 - 0x616555) -- GetDifficultySetToHard: byte_1DBD036.
static int GetDifficultySetToHard(void) { return (int)g_byte_1DBD036; }

// ---- the six SpotCheck expected/actual comparisons (each 0x12 bytes) ----
// sub_616470 (0x616470 - 0x616482) -- SpotCheckSuccessful_1: dword_1C86C18 == dword_1C86C1C.
static int SpotCheckSuccessful_1(void) { return g_dword_1C86C18[0] == g_dword_1C86C18[1]; }
// sub_616490 (0x616490 - 0x6164A2) -- SpotCheckSuccessful_2: 0x1C86C20 == 0x1C86C24.
static int SpotCheckSuccessful_2(void) { return g_dword_1C86C18[2] == g_dword_1C86C18[3]; }
// sub_6164B0 (0x6164B0 - 0x6164C2) -- SpotCheckSuccessful_3: 0x1C86C28 == 0x1C86C2C.
static int SpotCheckSuccessful_3(void) { return g_dword_1C86C18[4] == g_dword_1C86C18[5]; }
// sub_6164D0 (0x6164D0 - 0x6164E2) -- SpotCheckSuccessful_4: 0x1C86C30 == 0x1C86C34.
static int SpotCheckSuccessful_4(void) { return g_dword_1C86C18[6] == g_dword_1C86C18[7]; }
// sub_6164F0 (0x6164F0 - 0x616502) -- SpotCheckSuccessful_5: 0x1C86C38 == 0x1C86C3C.
static int SpotCheckSuccessful_5(void) { return g_dword_1C86C18[8] == g_dword_1C86C18[9]; }
// sub_616510 (0x616510 - 0x616522) -- SpotCheckSuccessful_6: 0x1C86C40 == 0x1C86C44.
static int SpotCheckSuccessful_6(void) { return g_dword_1C86C18[10] == g_dword_1C86C18[11]; }

// ---- one-arg flag / number setters (store the arg byte, return it) -------
// sub_615DE0 (0x615DE0 - 0x615DE9) -- SetRunFromDVD: byte_1DBD02A (the low byte of word_1DBD02A).
static int SetRunFromDVD(int flag) { g_word_1DBD02A = (g_word_1DBD02A & 0xFFFFFF00) | (flag & 0xFF); return flag & 0xFF; }
// sub_615DF0 (0x615DF0 - 0x615DF9) -- SetIgnoreCheckLocalDLCVersionFile: byte_1DBD02B (the high byte of word_1DBD02A).
static int SetIgnoreCheckLocalDLCVersionFile(int flag) { g_word_1DBD02A = (g_word_1DBD02A & 0xFFFF00FF) | ((flag & 0xFF) << 8); return flag & 0xFF; }
// sub_616590 (0x616590 - 0x616599) -- SetDoFinalMarketplaceOfferCheck: byte_1C86C0F.
static int SetDoFinalMarketplaceOfferCheck(int flag) { g_byte_1C86C0F = (unsigned char)flag; return flag & 0xFF; }
// sub_616320 (0x616320 - 0x616329) -- SetOpeningLoadingScreen: byte_1DBD019.
static int SetOpeningLoadingScreen(int flag) { g_byte_1DBD019 = (unsigned char)flag; return flag & 0xFF; }
// sub_616390 (0x616390 - 0x616399) -- SetAllowAllSkipStates: byte_1DBD01C.
static int SetAllowAllSkipStates(int flag) { g_byte_1DBD01C = (unsigned char)flag; return flag & 0xFF; }
// sub_616300 (0x616300 - 0x616309) -- SetStartMusicAndAtmosOnLevelLoad: byte_1C86BD5.
static int SetStartMusicAndAtmosOnLevelLoad(int flag) { g_byte_1C86BD5 = (unsigned char)flag; return flag & 0xFF; }
// sub_616400 (0x616400 - 0x616409) -- SetVSync: byte_1C86BDF.
static int SetVSync(int flag) { g_byte_1C86BDF = (unsigned char)flag; return flag & 0xFF; }
// sub_616610 (0x616610 - 0x616619) -- SetDevFrontendSignin: byte_1C86C15.
static int SetDevFrontendSignin(int flag) { g_byte_1C86C15 = (unsigned char)flag; return flag & 0xFF; }
// sub_616620 (0x616620 - 0x616629) -- SetAllowMultiplayerJoining: byte_1C86C16.
static int SetAllowMultiplayerJoining(int flag) { g_byte_1C86C16 = (unsigned char)flag; return flag & 0xFF; }
// sub_616630 (0x616630 - 0x616639) -- SetDisableLiveFunctionality: byte_1DBD03F.
static int SetDisableLiveFunctionality(int flag) { g_byte_1DBD03F = (unsigned char)flag; return flag & 0xFF; }
// sub_616410 (0x616410 - 0x616415) -- SetVSyncThreshold: dword_1C86BF0.
static int SetVSyncThreshold(int v) { g_dword_1C86BF0 = v; return v; }
// sub_616440 (0x616440 - 0x616445) -- SetMSToShowLegalScreen: dword_1C86BF4.
static int SetMSToShowLegalScreen(int v) { g_dword_1C86BF4 = v; return v; }
// sub_616450 (0x616450 - 0x616455) -- SetPresentationInterval: dword_1C86C08.
static int SetPresentationInterval(int v) { g_dword_1C86C08 = v; return v; }

// ---- the three no-op builtin bodies (`retn` thunks) ----------------------
// nullsub_6 (0x616380 - 0x616381) -- the SetUseRetailFrontEnd no-op body.
static void EngineLuaNoop_616380(void) { }
// nullsub_5 (0x615F30 - 0x615F31) -- the SetToCreateNewSaveFilePerSave no-op body.
static void EngineLuaNoop_615F30(void) { }
// nullsub_4 (0x615DA0 - 0x615DA1) -- the SetFrontEndDemoMode no-op body.
static void EngineLuaNoop_615DA0(void) { }

// ---- the VM string-object probe (the VmCoreSlot1C + TopologyObjectGetId +
// VmStringProbeThunk / VmStringGlobalProbe chain) -----------------------------
// sub_673E80 (0x673E80 - 0x673E87) -- VmCoreSlot1C (thiscall): the +0x1C slot of
// the VM core's +0x0C sub-object (*(*(this + 0x0C) + 0x1C)) -- 7-byte thiscall
// getter.  The gamemain.cpp copy is static there; this is a local copy.
static int VmCoreSlot1C(int core)
{
    return (int)*(DWORD *)(*(DWORD *)(core + 0x0C) + 0x1C);
}
// sub_658EA0 (0x658EA0 - 0x658EA7) -- TopologyObjectGetId (thiscall): the +0x10
// word of the object at (this + 4) -- *(*(this + 4) + 16) -- 7-byte thiscall
// getter.  (the "VM string ctor" slot helper the probe drives; it and its 352
// sibling callers are left byte-unchanged in IDA.)
static int TopologyObjectGetId(int obj)
{
    return (int)*(DWORD *)(*(DWORD *)(obj + 4) + 16);
}
// sub_9BE4A0 (0x9BE4A0 - 0x9BE4AA) -- TopologyObjectSlotD0 (thiscall): the +0xD0
// word of the object at (this + 4) -- *(*(this + 4) + 208) -- 10-byte thiscall
// getter.
static int TopologyObjectSlotD0(int obj)
{
    return (int)*(DWORD *)(*(DWORD *)(obj + 4) + 208);
}
// ---- the deep VM-internal table leaves (documented no-op stubs) -------------
// sub_651860 (0x651860 - 0x651904) -- the 8-byte {table, id} out-buffer writer
// over the VM global-table context (this + 0x1C0).  The original walks the
// interned-string table (byte +21 flag, the *a3 >= v5[3] comparison and the
// tree descent) and writes {v8, v9} into the 8-byte out-buffer.  [STUB] the
// tree-descent is documented no-op: the out-buffer is left zeroed (the
// "empty table" case the probe falls out of).
static void VmStringGlobalLookup(int tableCtx, int outBuf[2], unsigned int hash)
{
    outBuf[0] = 0;
    outBuf[1] = 0;
    (void)tableCtx;
    (void)hash;
}
// sub_643BB0 (0x643BB0 - 0x643E0A) -- the +0x14 slot-concat + hash helper:
// RefSharedSlot the name slot, concat "\\" + the lower-cased concat over the
// slot and hash it.  [STUB] documented no-op.
static int VmStringSlotConcatHash(int thisPlus14, int slot)
{
    (void)thisPlus14;
    (void)slot;
    return 0;
}
// sub_655710 (0x655710 - 0x6557A8) -- the table-release step in the
// SetSharedSlot branch: writes the found id into the hash slot.  [STUB]
// documented no-op.
static void VmStringTableRelease(unsigned int *hashSlot, int v11, int tableCtx)
{
    (void)hashSlot;
    (void)v11;
    (void)tableCtx;
}
static int VmStringGlobalProbe(int thisObj, const char *name);
// sub_6477E0 (0x6477E0 - 0x6477E8) -- VmStringProbeThunk: the 8-byte thiscall
// thunk -- resolves the +4 word of the probe target and tail-calls the global
// table probe (sub_646560).
static int VmStringProbeThunk(int obj, const char *name)
{
    return VmStringGlobalProbe(*(int *)(obj + 4), name);
}
// sub_646560 (0x646560 - 0x64666B) -- VmStringGlobalProbe: the VM global-table
// string probe (269 bytes; thiscall, the string text on the stack as the a2
// argument; retn 4).  Returns 1 when the found leaf value equals the +0xD0 word
// of the object at the +0x38 pointer, 0 otherwise.  [NOT byte-identical]
// placement-dependent + the deep VM-internal table leaves above are documented
// no-op stubs (the FNV string hash, the [this + 0x38] null check and the
// branch/return structure are faithful).  The original's SEH / security-cookie
// prologue and the CRT abort guard are not represented here (no SEH support in
// this build) -- F3InvalidParam is the no-op stand-in for the original's
// __invalid_parameter_noinfo() call sites.
static int VmStringGlobalProbe(int thisObj, const char *name)
{
    int v15 = *(int *)(thisObj + 0x38);                 // [this + 0x38]
    if (v15 == 0)
        return 0;
    // the FNV-1-style string hash: seed 0x811C9DC5, prime 16777619,
    // hash = v5 ^ (prime * hash) per byte.
    unsigned int hash = 0x811C9DC5u;
    const unsigned char *p = (const unsigned char *)name;
    unsigned char v5 = p[0];
    if (v5 != 0)
    {
        do
        {
            ++p;
            hash = v5 ^ (16777619u * hash);
            v5 = p[0];
        } while (p[0] != 0);
    }
    // sub_651860 (0x651860): the 8-byte out-buffer writer over the VM
    // global-table context (this + 0x1C0).
    int outBuf[2] = { 0, 0 };
    VmStringGlobalLookup(thisObj + 0x1C0, outBuf, hash);
    int v8  = outBuf[0];                                 // the table header
    int v9  = outBuf[1];                                 // the table id
    int v16 = *(int *)(thisObj + 0x1D8);                 // [this + 0x1D8]
    int v10 = *(int *)(thisObj + 0x1C0);                 // [this + 0x1C0]
    if (v8 == 0 || v8 != v10)
        F3InvalidParam();                                // __invalid_parameter_noinfo (no-op here)
    int v11;
    if (v9 == v16)
    {
        // the SetSharedSlot branch: build a fresh shared slot for the name,
        // hash it over the +0x14 slot, release it, and write the result into
        // the hash slot.
        F3SharedBuffer *localSlot = 0;
        SetSharedSlot(&localSlot, name, 0xFFFFFFFF);
        v11 = VmStringSlotConcatHash(thisObj + 0x14, (int)(void *)localSlot);   // sub_643BB0
        ReleaseSharedSlot(&localSlot);
        VmStringTableRelease(&hash, v11, thisObj + 0x1C0);                      // sub_655710
    }
    else
    {
        if (v8 == 0)
            F3InvalidParam();
        else
            v8 = *(int *)v8;                             // *v8
        if (v9 == *(int *)(v8 + 0x18))
            F3InvalidParam();
        v11 = *(int *)(v9 + 16);                         // *(v9 + 0x10)
    }
    return (v11 == TopologyObjectSlotD0(v15)) ? 1 : 0;
}
// KoreVmStringOp -- the VM-internal string-object probe SetLevelNameStartsWithACS
// drives: build the string object for the arg text from the VM's string-ctor
// slot (*(vmcore + 0x0C) + 0x1C) and look it up in the VM global table.
// [NOT byte-identical] placement-dependent + the VM-internal table leaves are
// documented no-op stubs.
static int KoreVmStringOp(const char *name)
{
    int vmcore = KoreGetVMCore();
    if (vmcore == 0)
        return 0;
    int slot = VmCoreSlot1C(vmcore);      // the VM's string-ctor slot
    int id = TopologyObjectGetId(slot);   // the probe target object
    return VmStringProbeThunk(id, name);
}
// sub_6166C0 (0x6166C0 - 0x6166FB) -- SetLevelNameStartsWithACS: when the
// Kore VM is live (g_dword_1DBDD4C, sub_673C50), build the string object
// for the arg slot's text (VmCoreSlot1C + TopologyObjectGetId) and
// probe it against the global table (VmStringProbeThunk / VmStringGlobalProbe);
// when the probe fails (or there is no VM) copy the 0x1DBD0EC level-name
// slot over the arg.  Also called from code: sub_677010 (0x677151).
// [NOT byte-identical] placement-dependent + the VM-internal string /
// global-table helpers are documented no-op stubs.
static F3SharedBuffer **SetLevelNameStartsWithACS(F3SharedBuffer **slot)
{
    if (g_dword_1DBDD4C != 0)
    {
        const char *name = (slot[0] != 0) ? GetSlotString(slot) : "";   // Str1 = ""
        if (KoreVmStringOp(name) != 0)   // VmCoreSlot1C + TopologyObjectGetId + VmStringProbeThunk
            return slot;                // the probe passed: keep the arg slot as-is
    }
    return CopySharedSlot(slot, &g_slot_1DBD0EC);
}

// ---- the optional-startup-script list appenders (VM-internal stubs) ------
// sub_618960 (0x618960 - 0x6189AC) -- F3ListProbe: build the 8-byte
// (head, matched-or-tail) list probe over the optional-startup-script list.
// Walks the node chain from the tail's first link (the tail node's [0],
// i.e. the first appended node) back to the tail (the loop bound),
// comparing each node's +8 script block against the given slot's block --
// the same block (pointer equality) or a block with the same length +
// content (the generic byte-wise C-string compare, SpeechBankStrCompare) --
// and writes the probe {head node ptr, the matched node or the tail node}
// to the out buffer.  a2 / a4 are the same head node ptr (a4's value is
// read but never used by the walker -- the original's a4 only seeds the
// out[0] word); a3 is the tail node's first link (tail node[0]); a5 is the
// tail node ptr (the loop bound); a6 is the slot address (its block
// pointer, read via *a6, is the block every node is compared against).
// [NOT byte-identical] placement-dependent (the strcmp IAT slot + the
// F3InvalidParam stand-in for __invalid_parameter_noinfo) and it reads /
// walks the high-VA list globals (the caller passes them).
static int *F3ListProbe(int *out, int *headNodePtr, int tailPrevLink, int *headNodePtr2, int tailPtr, int slotAddr)
{
    (void)headNodePtr2;   // the original reads this as the head-node[0] word
                           // but never uses it (the walker's out[0] word is
                           // arg2's value, which both are).
    F3SharedBuffer *given = (F3SharedBuffer *)(size_t)*(int *)slotAddr;   // the given slot's block
    int node = tailPrevLink;   // the tail node's first link (tail node[0])
    while (node != tailPtr)    // the chain: first node -> prev links -> tail
    {
        F3SharedBuffer *nodeBlock = (F3SharedBuffer *)(size_t)((int *)node)[2];   // the node's +8 slot block
        if (nodeBlock == given
            || (nodeBlock != 0 && given != 0
                && nodeBlock->length == given->length
                && strcmp(nodeBlock->data, given->data) == 0))
            break;                                                          // the slot is present
        node = ((int *)node)[0];                // the node's prev link
    }
    out[0] = (int)(size_t)headNodePtr;          // the head node ptr (out[0])
    out[1] = node;                              // the matched node, or the tail node
    if (headNodePtr != (int *)out[0])
        F3InvalidParam();                       // __invalid_parameter_noinfo (never fires)
    return out;
}
// sub_55F1E0 (0x55F1E0 - 0x55F2F2) -- F3ListBump: the list append's size-word
// bump.  The original __userpurge routine computes the unsigned remainder
// 0x3FFFFFFF - *(obj + 0x18) (obj in ECX, the 0x1DBD104 container; the count
// at obj+0x18 is the list size global 0x1DBD11C), and when that remainder is
// smaller than the passed count (a stack arg), it builds std::length_error
// ("list<T> too long") -- the std::string construction (F3AStringAssign) +
// the length_error vftable + the dword_1DDCFC8 callback + std::_Throw -- and
// throws.  Otherwise it adds the count to the size word and returns the
// count in eax.  The default argument layout differs (the container address
// is passed as the size-word address here); the overflow path is unreachable
// for any real list, so the throw is emulated with a plain C++ throw.
// [NOT byte-identical] placement-dependent (the E8 calls to F3AStringAssign /
// sub_401BD0 / std::_Throw + the high-VA vftable / callback slots) and it
// reads / writes the high-VA size global.
static unsigned int F3ListBump(int sizeObj, int a2, unsigned int count)
{
    (void)a2;   // the original (ebx) is only used by the throw path's exception
                 // construction (&node->next, passed to the vftable slot)
    unsigned int *size = (unsigned int *)sizeObj;   // the list size word (0x1DBD11C)
    if (0x3FFFFFFFu - *size < count)
        throw 1;   // the original throws std::length_error("list<T> too long")
    *size += count;
    return count;
}
// sub_55EAF0 (0x55EAF0 - 0x55EF2A) -- F3ListAppend: append a shared slot to
// the (head, tail, next) list: LHAlloc(12) node { tail variable, old next,
// slot ref }, link it in and return the old next node.
static int F3ListAppend(int headVar, int tailVar, int slot)
{
    int   next  = *(int *)(tailVar + 4);   // the tail node's [1] word (the old next)
    int  *node  = (int *)LHAlloc(12);
    if (node == 0)
        return next;
    node[0]  = tailVar;
    node[1]  = next;
    RefSharedSlot((F3SharedBuffer **)&node[2], (F3SharedBuffer **)(size_t)slot);
    F3ListBump((int)(size_t)&g_list_1DBD11C, (int)(node + 1), 1);  // sub_55F1E0 (the +0x18 size word)
    *(int *)(tailVar + 4) = (int)node;
    if (node[1] != 0)
        *(int *)node[1] = (int)node;
    (void)headVar;                          // the head node ptr (the container's +0 field)
    return next;
}
// sub_6168A0 (0x6168A0 - 0x616904) -- AddOptionalStartupScript: probe the
// optional-startup-script list (F3ListProbe / sub_618960) and, when the
// probe reports the slot is not already present (the tail node), append the
// script slot (F3ListAppend / sub_55EAF0) -- the same block-or-content match
// the probe uses.  cdecl (the slot pointer as arg_0, retn 0).
// [NOT byte-identical] placement-dependent (the relative calls to
// F3ListProbe / F3ListAppend + the __invalid_parameter_noinfo stand-in) and
// it refs the high-VA list globals (g_list_1DBD104 / g_list_1DBD118).
static void AddOptionalStartupScript(F3SharedBuffer **slot)
{
    int probe[2] = { 0, 0 };   // the 8-byte list probe (var_8)
    F3ListProbe(probe,
                (int *)(size_t)g_list_1DBD104,      // a2: the head node ptr
                *(int *)(size_t)g_list_1DBD118,     // a3: the tail node's first link (tail node[0])
                (int *)(size_t)g_list_1DBD104,      // a4: the head node ptr (dead in the probe)
                g_list_1DBD118,                     // a5: the tail node ptr
                (int)(size_t)slot);                 // a6: the slot address
    if (probe[0] == 0 || probe[0] != g_list_1DBD104)
        F3InvalidParam();                          // __invalid_parameter_noinfo (never fires)
    if (probe[1] == g_list_1DBD118)
        F3ListAppend(g_list_1DBD104, g_list_1DBD118, (int)(size_t)slot);
}

// ===============================================================
//  AudioBankRegistryAdd  (0x619520 - 0x6195A2)  + its helpers.
//  The audio-bank registry (g_unk_1DBD0F0) is a 5-dword, 36-byte-slot-array
//  block:
//    +8  (this[2]) = the 36-byte-slots buffer base (start)
//    +12 (this[3]) = the first free slot (end)
//    +16 (this[4]) = the buffer end (capacity)
//  Each 36-byte slot is { base slot (+0), wide slot (+4), dword (+8),
//  internal buffer ptr (+20), internal buffer ptr (+24), internal buffer
//  end (+28), flag byte (+32), flag byte (+33) }.
//
//  AudioBankRegistryAdd drives one of two paths:
//  - non-full: copy the entry into the slot at `end` (AudioBankSlotCopy) and advance
//    the end by 36 -- the common registry-append case.
//  - full / first-insert: the resize path (AudioBankRegistryResizeInsert + AudioBankRegistryResizeBody) -- allocate
//    a fresh 36-byte-slots buffer, copy the old slots into it, append the new
//    entry at the new end, destroy + free the old block, and update the
//    registry (start / end / capacity).
//  The internal buffer in the entry is copied, not shared: the destination
//  slot owns its own freshly-allocated copy (sub_471FD0 + sub_4C3560); the
//  caller (AddAudioBank) frees the source buffer via extra[0] after the
//  insert. [NOT byte-identical] placement-dependent (relative calls to
//  RefSharedSlot / LHAlloc / LHFree / ReleaseSharedSlot).
// ===============================================================

// AudioBankVecAlloc  (0x4330B0 - 0x4330BA)  -- internal-buffer allocator:
// LHAlloc(4 * size); throws stdext::bad_alloc when the size overflows
// (0xFFFFFFFF / size < 4). Unreachable for registry-sized buffers; emulated
// with a plain C++ throw (the project's throw-1 pattern).
static int AudioBankVecAlloc(unsigned int size)
{
    if (size != 0 && 0xFFFFFFFFu / size < 4u)
        throw 1;   // the original throws stdext::bad_alloc
    return (int)LHAlloc(4u * size);
}

// sub_471FD0 (0x471FD0 - 0x471FCB) + sub_4C3560 (0x4C3560 - 0x4C356C) -- the
// internal-buffer region writer, called by the 36-byte slot copy. Zeroes
// +20/+24/+28, then (for a non-empty source span) allocates a 4 * size
// buffer and stores it as +20 / +24 (buffer) and +28 (buffer end); the
// SOURCE's internal buffer data is copied into the fresh buffer. The throw
// path is unreachable here.
static int AudioBankSlotCopy(int slot, int entry)
{
    F3SharedBuffer **dst = (F3SharedBuffer **)(size_t)slot;   // the 36-byte slot
    F3SharedBuffer **src = (F3SharedBuffer **)(size_t)entry;  // the 36-byte entry
    RefSharedSlot(dst, src);             // the base slot
    RefSharedSlot(dst + 1, src + 1);     // the wide slot
    *(int *)((char *)slot + 8) = *(int *)((char *)entry + 8);
    // sub_471FD0: zero the internal region; the entry's internal span is
    // (entry+24 - entry+20) >> 2 dwords.
    *(int *)((char *)slot + 20) = 0;
    *(int *)((char *)slot + 24) = 0;
    *(int *)((char *)slot + 28) = 0;
    int size = (*(int *)((char *)entry + 24) - *(int *)((char *)entry + 20)) >> 2;
    if (size != 0)
    {
        if (size > 0x3FFFFFFF)
            throw 1;   // the original throws std::length_error("myvector<T> too long")
        int v4 = AudioBankVecAlloc((unsigned int)size);
        *(int *)((char *)slot + 20) = v4;
        *(int *)((char *)slot + 24) = v4;
        *(int *)((char *)slot + 28) = v4 + 4 * size;
        // sub_4C3560: copy the source internal buffer into the fresh one
        // (the loop is a no-op when the source span is empty).
        int srcPtr = *(int *)((char *)entry + 20);
        int srcEnd = *(int *)((char *)entry + 24);
        int dstPtr = *(int *)((char *)slot + 20);
        int result = dstPtr;
        for (int i = srcPtr; i != srcEnd; ++result)
        {
            if (result != 0)
                *(int *)result = *(int *)i;
            ++i;
        }
        *(int *)((char *)slot + 24) = result;
    }
    ((unsigned char *)slot)[32] = ((unsigned char *)entry)[32];   // the flag byte
    ((unsigned char *)slot)[33] = ((unsigned char *)entry)[33];   // the flag byte
    return slot;
}

// AudioBankSlotCopyRange  (0x618F50 - 0x618F82)  -- copy slots [srcStart, srcEnd) from the
// old block into the new buffer `dst`; returns the new end.
static int AudioBankSlotCopyRange(int srcStart, int srcEnd, int dst)
{
    if (srcStart == srcEnd)
        return dst;
    int src = srcStart;
    int dest = dst;
    do
    {
        if (dest != 0)
            AudioBankSlotCopy(dest, src);
        src += 36;
        dest += 36;
    }
    while (src != srcEnd);
    return dest;
}

// AudioBankSlotAppend  (0x619180 - 0x6191A5)  -- append `count` slots (the local entry)
// into the buffer at `dst`; returns dst + 36 * count.
static int AudioBankSlotAppend(int dst, int count, int src)
{
    int v3 = dst;
    for (int i = count; i != 0; --i)
    {
        if (v3 != 0)
            AudioBankSlotCopy(v3, src);
        v3 += 36;
    }
    return dst + 36 * count;
}

// AudioBankSlotDestroy  (0x618C10 - 0x618C59)  -- destroy the old slots in [start, end):
// free the internal buffer when set, null the three dwords, and release the
// base + wide shared slots.
static void AudioBankSlotDestroy(int start, int end)
{
    if (start == end)
        return;
    int slot = start;
    while (slot != end)
    {
        int buf = *(int *)((char *)slot + 20);
        if (buf != 0)
            LHFree((void *)(size_t)buf);
        *(int *)((char *)slot + 20) = 0;
        *(int *)((char *)slot + 24) = 0;
        *(int *)((char *)slot + 28) = 0;
        ReleaseSharedSlot((F3SharedBuffer **)((char *)slot + 4));   // the wide slot
        ReleaseSharedSlot((F3SharedBuffer **)((char *)slot));       // the base slot
        slot += 36;
    }
}

// AudioBankRegistryResizeInsert + AudioBankRegistryResizeBody (0x619480/0x619220) -- the
// resize path (the first-insert / registry-full case): allocate a fresh
// 36-byte-slots buffer, copy the old slots into it, append the new entry at
// the new end, destroy + free the old block, update start/end/capacity, and
// release the local copy. Returns the new slot's address.
static int AudioBankRegistryResizeInsert(int *registry, int entry, int start, int end)
{
    // the resize-path prologue: copy the entry into a local 36-byte buffer.
    unsigned char v17[36];
    AudioBankSlotCopy((int)(size_t)v17, entry);   // AudioBankSlotCopy(&v17, entry)

    // v6 = *(registry + 2) (start) -- v7 = capacity in slots
    int capacity = (start != 0) ? (*(int *)((char *)registry + 16) - start) / 36 : 0;
    // v9 = (v8 - v6) / 36 -- the old slot count
    int count = (end - start) / 36;

    if (119304647 - count < 1)
        throw 1;   // the original throws std::length_error("myvector<T> too long")

    // the resize branch (capacity < count + 1 -- the live path for this insert)
    int v10 = (119304647 - (capacity >> 1) >= capacity) ? (capacity >> 1) + capacity : 0;
    if (v10 < count + 1)
        v10 = count + 1;

    // sub_6172F0: LHAlloc(36 * v10) with the overflow throw.
    if (v10 != 0 && 0xFFFFFFFFu / v10 < 36u)
        throw 1;   // the original throws stdext::bad_alloc
    int v16 = (int)LHAlloc(36u * (unsigned int)v10);

    int v11 = AudioBankSlotCopyRange(start, end, v16);   // copy the old slots in
    int v12 = AudioBankSlotAppend(v11, 1, (int)(size_t)v17);  // append the new entry
    (void)v12;
    // (the no-op AudioBankSlotCopyRange(end, end, v12) -- copies nothing since end == end)

    int v13 = start;   // the old start (this[2], unchanged)
    int v14 = (end - v13) / 36 + 1;
    if (v13 != 0)
    {
        AudioBankSlotDestroy(v13, end);   // the old slots
        LHFree((void *)(size_t)v13);       // the old 36-byte-slots buffer
    }
    *(int *)((char *)registry + 16) = v16 + 36 * v10;   // capacity end
    *(int *)((char *)registry + 12) = v16 + 36 * v14;   // end (the new first free slot)
    *(int *)((char *)registry + 8) = v16;              // start

    // the cleanup: free the local internal buffer (when set), null the
    // extra dwords, and release the local copy's base + wide slots.
    int buf = *(int *)((char *)&v17 + 20);
    if (buf != 0)
        LHFree((void *)(size_t)buf);
    *(int *)((char *)&v17 + 20) = 0;
    *(int *)((char *)&v17 + 24) = 0;
    *(int *)((char *)&v17 + 28) = 0;
    ReleaseSharedSlot((F3SharedBuffer **)((char *)&v17 + 4));   // the wide slot
    ReleaseSharedSlot((F3SharedBuffer **)((char *)&v17));       // the base slot

    // the return value: the new slot's address (v11)
    return v11;
}

// AudioBankRegistryAdd  (0x619520 - 0x6195A2)  -- the audio-bank registry insert
// insert the AddAudioBank wrapper drives (VM-internal). cdecl-style
// __thiscall: the registry object in ECX (a1), the 36-byte entry on the
// stack. Returns the new slot's address (ignored by the only caller).
static long   AudioBankRegistryAdd(int *registry, int *entry)
{
    int entryAddr = (int)(size_t)entry;   // the 36-byte entry address
    int start = *(int *)((char *)registry + 8);     // this[2]
    int cap = 0;
    if (start != 0)
        cap = (*(int *)((char *)registry + 16) - start) / 36;   // this[4]
    int end = *(int *)((char *)registry + 12);     // this[3]
    int used = (end - start) / 36;
    unsigned int result = (unsigned int)used;
    if (used >= cap)
    {
        // the resize path (AudioBankRegistryResizeInsert + AudioBankRegistryResizeBody)
        return (long)AudioBankRegistryResizeInsert(registry, entryAddr, start, end);
    }
    if (end != 0)
        result = (unsigned int)AudioBankSlotCopy(end, entryAddr);
    *(int *)((char *)registry + 12) = end + 36;
    return (long)result;
}

// sub_616910 (0x616910 - 0x6169C0) -- AddAudioBank: build the 32-byte bank
// entry { arg-2 slot, arg-1 slot, 12 pad, int[3], 2 flag bytes } on the
// caller's stack (the var_28 / var_24 slots), add the entry to the
// audio-bank registry (AudioBankRegistryAdd, over g_unk_1DBD0F0), free the payload
// the registry stashed in the entry (the first extra dword, when set), and
// release both slots (var_24 first, then var_28).  Also called from code:
// sub_71A230 (0x71A33B).
// [NOT byte-identical] placement-dependent + the registry insert is a VM-
// internal stub.
static long AddAudioBank(int bankSlot, int nameSlot, int a3, int a4)
{
    F3SharedBuffer *slots[2];   // +0x00: var_28 slot (arg 2), +0x04: var_24 slot (arg 1)
    char            pad[12];    // +0x08
    int             extra[3];   // +0x14
    unsigned char   bytes[2];   // +0x20
    (void)pad;
    InitSharedSlot(&slots[0]);   // var_28
    InitSharedSlot(&slots[1]);   // var_24
    extra[0] = extra[1] = extra[2] = 0;
    CopySharedSlot(&slots[1], (F3SharedBuffer **)(size_t)bankSlot);   // var_24 <- arg 1
    CopySharedSlot(&slots[0], (F3SharedBuffer **)(size_t)nameSlot);   // var_28 <- arg 2
    bytes[1] = (unsigned char)a4;   // arg 4 -> +0x21
    bytes[0] = (unsigned char)a3;   // arg 3 -> +0x20
    AudioBankRegistryAdd(g_unk_1DBD0F0, (int *)(size_t)slots);      // the registry insert
    if (extra[0] != 0)
        LHFree((void *)(size_t)extra[0]);
    extra[0] = extra[1] = extra[2] = 0;
    ReleaseSharedSlot(&slots[1]);   // var_24 first
    return ReleaseSharedSlot(&slots[0]);   // var_28 (the return value)
}

//  RegisterEngineLuaFunctions  (0x6169D0 - 0x6171A5)  -- register the 100
//  engine Set*/Get* Lua builtins on the Lua module (see the block header
//  above).  [NOT byte-identical] placement-dependent + high-VA .rdata name
//  strings.
//
//  void RegisterEngineLuaFunctions(int luaModule)
static void RegisterEngineLuaFunctions(int luaModule)
{
    if (luaModule == 0)
        return;

    int local[2] = { 0, 0 };   // var_C / var_8: the 2-dword GlobalTable accessor
    EngineLuaGlobalTable(local, luaModule);                          // sub_67C390

    EngineLuaRegisterString(local, "SetApplicationName", (void *)SetApplicationName);
    EngineLuaRegisterPair(local, "SetScreenResolution", (void *)SetScreenResolution);
    EngineLuaRegisterString(local, "SetInitialWorldName", (void *)SetInitialWorldName);
    EngineLuaRegisterString(local, "SetInitialLevelName", (void *)SetInitialLevelName);
    EngineLuaRegisterString(local, "SetInitialScenarioName", (void *)SetInitialScenarioName);
    EngineLuaRegisterString(local, "SetInitialStartPointName", (void *)SetInitialStartPointName);
    EngineLuaRegisterString(local, "SetInitialSaveGameName", (void *)SetInitialSaveGameName);
    EngineLuaRegisterString(local, "SetInitialClientSaveGameName", (void *)SetInitialClientSaveGameName);
    EngineLuaRegisterString(local, "SetGameflowScriptEnum", (void *)SetGameflowScriptEnum);
    EngineLuaRegisterString(local, "SetGameflowScriptState", (void *)SetGameflowScriptState);
    EngineLuaRegisterString(local, "SetGUIWorldName", (void *)SetGUIWorldName);
    EngineLuaRegisterString(local, "SetGUILevelName", (void *)SetGUILevelName);
    EngineLuaRegisterString(local, "SetGUIScenarioName", (void *)SetGUIScenarioName);
    EngineLuaRegisterString(local, "SetGUIStartPointName", (void *)SetGUIStartPointName);
    EngineLuaRegisterString(local, "SetPVPWorldName", (void *)SetPVPWorldName);
    EngineLuaRegisterString(local, "SetPVPLevelName", (void *)SetPVPLevelName);
    EngineLuaRegisterString(local, "SetPVPScenarioName", (void *)SetPVPScenarioName);
    EngineLuaRegisterString(local, "SetPVPStartPointName", (void *)SetPVPStartPointName);
    EngineLuaRegisterString(local, "SetFrontEndWorldName", (void *)SetFrontEndWorldName);
    EngineLuaRegisterString(local, "SetFrontEndLevelName", (void *)SetFrontEndLevelName);
    EngineLuaRegisterString(local, "SetFrontEndScenarioName", (void *)SetFrontEndScenarioName);
    EngineLuaRegisterString(local, "SetFrontEndStartPointName", (void *)SetFrontEndStartPointName);
    EngineLuaRegisterBoolGet(local, "IsToStartGameflow", (void *)IsToStartGameflow);
    EngineLuaRegisterBoolGet(local, "IsToStartPVPMode", (void *)IsToStartPVPMode);
    EngineLuaRegisterNumGet(local, "GetDemoMode", (void *)GetDemoMode);
    EngineLuaRegisterString(local, "SetInitialHeroEntityName", (void *)SetInitialHeroEntityName);
    EngineLuaRegisterString(local, "SetInitialHenchmanEntityName", (void *)SetInitialHenchmanEntityName);
    EngineLuaRegisterString(local, "SetInitialHeroMeleeWeapon", (void *)SetInitialHeroMeleeWeapon);
    EngineLuaRegisterString(local, "SetInitialHeroRangedWeapon", (void *)SetInitialHeroRangedWeapon);
    EngineLuaRegisterString(local, "SetInitialHenchmanMeleeWeapon", (void *)SetInitialHenchmanMeleeWeapon);
    EngineLuaRegisterString(local, "SetInitialHenchmanRangedWeapon", (void *)SetInitialHenchmanRangedWeapon);
    EngineLuaRegisterString(local, "SetInitialHeroScriptTypeIdentifier", (void *)SetInitialHeroScriptTypeIdentifier);
    EngineLuaRegisterString(local, "SetOverriddenDogCharacterRecordName", (void *)SetOverriddenDogCharacterRecordName);
    EngineLuaRegisterString(local, "SetOverriddenClientDogCharacterRecordName", (void *)SetOverriddenClientDogCharacterRecordName);
    EngineLuaRegisterString(local, "SetLevelNameStartsWithACS", (void *)SetLevelNameStartsWithACS);
    EngineLuaRegisterFlagSet(local, "SetOpeningLoadingScreen", (void *)SetOpeningLoadingScreen);
    EngineLuaRegisterStringGet(local, "GetApplicationName", (void *)GetApplicationName);
    EngineLuaRegisterPairGet(local, "GetScreenResolution", (void *)GetScreenResolution);
    EngineLuaRegisterStringGet(local, "GetAIScriptName", (void *)GetAIScriptName);
    EngineLuaRegisterStringGet(local, "GetCameraScriptName", (void *)GetCameraScriptName);
    EngineLuaRegisterStringGet(local, "GetQuestScriptName", (void *)GetQuestScriptName);
    EngineLuaRegisterStringGet(local, "GetGeneralSetupScriptName", (void *)GetGeneralSetupScriptName);
    EngineLuaRegisterStringGet(local, "GetInitialWorldName", (void *)GetInitialWorldName);
    EngineLuaRegisterStringGet(local, "GetInitialLevelName", (void *)GetInitialLevelName);
    EngineLuaRegisterStringGet(local, "GetInitialScenarioName", (void *)GetInitialScenarioName);
    EngineLuaRegisterStringGet(local, "GetInitialStartPointName", (void *)GetInitialStartPointName);
    EngineLuaRegisterStringGet(local, "GetInitialSaveGameName", (void *)GetInitialSaveGameName);
    EngineLuaRegisterStringGet(local, "GetInitialClientSaveGameName", (void *)GetInitialClientSaveGameName);
    EngineLuaRegisterStringGet(local, "GetGameflowScriptEnum", (void *)GetGameflowScriptEnum);
    EngineLuaRegisterStringGet(local, "GetGameflowScriptState", (void *)GetGameflowScriptState);
    EngineLuaRegisterStringGet(local, "GetGUIWorldName", (void *)GetGUIWorldName);
    EngineLuaRegisterStringGet(local, "GetGUILevelName", (void *)GetGUILevelName);
    EngineLuaRegisterStringGet(local, "GetGUIScenarioName", (void *)GetGUIScenarioName);
    EngineLuaRegisterStringGet(local, "GetGUIStartPointName", (void *)GetGUIStartPointName);
    EngineLuaRegisterStringGet(local, "GetPVPWorldName", (void *)GetPVPWorldName);
    EngineLuaRegisterStringGet(local, "GetPVPLevelName", (void *)GetPVPLevelName);
    EngineLuaRegisterStringGet(local, "GetPVPScenarioName", (void *)GetPVPScenarioName);
    EngineLuaRegisterStringGet(local, "GetPVPStartPointName", (void *)GetPVPStartPointName);
    EngineLuaRegisterStringGet(local, "GetFrontEndWorldName", (void *)GetFrontEndWorldName);
    EngineLuaRegisterStringGet(local, "GetFrontEndLevelName", (void *)GetFrontEndLevelName);
    EngineLuaRegisterStringGet(local, "GetFrontEndScenarioName", (void *)GetFrontEndScenarioName);
    EngineLuaRegisterStringGet(local, "GetFrontEndStartPointName", (void *)GetFrontEndStartPointName);
    EngineLuaRegisterStringGet(local, "GetControlSystemRecordName", (void *)GetControlSystemRecordName);
    EngineLuaRegisterStringGet(local, "GetInitialHeroEntityName", (void *)GetInitialHeroEntityName);
    EngineLuaRegisterStringGet(local, "GetInitialHenchmanEntityName", (void *)GetInitialHenchmanEntityName);
    EngineLuaRegisterStringGet(local, "GetInitialHeroMeleeWeapon", (void *)GetInitialHeroMeleeWeapon);
    EngineLuaRegisterStringGet(local, "GetInitialHeroRangedWeapon", (void *)GetInitialHeroRangedWeapon);
    EngineLuaRegisterStringGet(local, "GetInitialHenchmanMeleeWeapon", (void *)GetInitialHenchmanMeleeWeapon);
    EngineLuaRegisterStringGet(local, "GetInitialHenchmanRangedWeapon", (void *)GetInitialHenchmanRangedWeapon);
    EngineLuaRegisterStringGet(local, "GetInitialHeroScriptTypeIdentifier", (void *)GetInitialHeroScriptTypeIdentifier);
    EngineLuaRegisterStringGet(local, "GetOverriddenDogCharacterRecordName", (void *)GetOverriddenDogCharacterRecordName);
    EngineLuaRegisterStringGet(local, "GetOverriddenClientDogCharacterRecordName", (void *)GetOverriddenClientDogCharacterRecordName);
    EngineLuaRegisterIntGet(local, "GetMillisecondsToWaitForLuaDebugger", (void *)GetMillisecondsToWaitForLuaDebugger);
    EngineLuaRegisterBoolGet(local, "IsReleaseBuild", (void *)IsReleaseBuild);
    EngineLuaRegisterBoolGet(local, "GetUseRetailFrontEnd", (void *)GetUseRetailFrontEnd);
    EngineLuaRegisterString(local, "AddOptionalStartupScript", (void *)AddOptionalStartupScript);
    EngineLuaRegisterFlagSet(local, "SetRunFromDVD", (void *)SetRunFromDVD);
    EngineLuaRegisterFlagSet(local, "SetIgnoreCheckLocalDLCVersionFile", (void *)SetIgnoreCheckLocalDLCVersionFile);
    EngineLuaRegisterFlagSet(local, "SetDoFinalMarketplaceOfferCheck", (void *)SetDoFinalMarketplaceOfferCheck);
    EngineLuaRegisterFlagSet(local, "SetUseRetailFrontEnd", (void *)EngineLuaNoop_616380);   // nullsub_6
    EngineLuaRegisterFlagSet(local, "SetAllowAllSkipStates", (void *)SetAllowAllSkipStates);
    EngineLuaRegisterFlagSet(local, "SetToCreateNewSaveFilePerSave", (void *)EngineLuaNoop_615F30);   // nullsub_5
    EngineLuaRegisterNoopSet(local, "SetFrontEndDemoMode", (void *)EngineLuaNoop_615DA0);    // nullsub_4
    EngineLuaRegisterFlagSet(local, "SetStartMusicAndAtmosOnLevelLoad", (void *)SetStartMusicAndAtmosOnLevelLoad);
    EngineLuaRegisterFlagSet(local, "SetVSync", (void *)SetVSync);
    EngineLuaRegisterIntSet(local, "SetVSyncThreshold", (void *)SetVSyncThreshold);
    EngineLuaRegisterIntSet(local, "SetMSToShowLegalScreen", (void *)SetMSToShowLegalScreen);
    EngineLuaRegisterIntSet(local, "SetPresentationInterval", (void *)SetPresentationInterval);
    EngineLuaRegisterMultiSet(local, "AddAudioBank", (void *)AddAudioBank);
    EngineLuaRegisterFlagSet(local, "SetDevFrontendSignin", (void *)SetDevFrontendSignin);
    EngineLuaRegisterFlagSet(local, "SetAllowMultiplayerJoining", (void *)SetAllowMultiplayerJoining);
    EngineLuaRegisterFlagSet(local, "SetDisableLiveFunctionality", (void *)SetDisableLiveFunctionality);
    EngineLuaRegisterBoolGet(local, "IsLiveFunctionalityDisabled", (void *)IsLiveFunctionalityDisabled);
    EngineLuaRegisterBoolGet(local, "GetDifficultySetToHard", (void *)GetDifficultySetToHard);
    EngineLuaRegisterBoolGet(local, "SpotCheckSuccessful_1", (void *)SpotCheckSuccessful_1);
    EngineLuaRegisterBoolGet(local, "SpotCheckSuccessful_2", (void *)SpotCheckSuccessful_2);
    EngineLuaRegisterBoolGet(local, "SpotCheckSuccessful_3", (void *)SpotCheckSuccessful_3);
    EngineLuaRegisterBoolGet(local, "SpotCheckSuccessful_4", (void *)SpotCheckSuccessful_4);
    EngineLuaRegisterBoolGet(local, "SpotCheckSuccessful_5", (void *)SpotCheckSuccessful_5);
    EngineLuaRegisterBoolGet(local, "SpotCheckSuccessful_6", (void *)SpotCheckSuccessful_6);

    // Release the GlobalTable accessor's refcounted control block (local[1]).
    volatile LONG *ref = (volatile LONG *)local[1];
    if (ref != 0 && InterlockedDecrement(ref) == 0)
    {
        void (*cb)(int) = *(void (**)(int))(size_t)ref[1];   // the release callback
        cb((int)(size_t)ref[2]);                              // its context argument
        LHFree((void *)(size_t)ref);
    }
}

// sub_55F120 (0x55F120 - 0x55F192) -- ClearOptionalStartupScriptList: the
// thiscall list-clear RunLuaStartupScripts runs over the
// optional-startup-script container (the original `this` = &dword_1DBD104;
// the container's +20 / +24 words are the tail-node global 0x1DBD118 and
// the size global 0x1DBD11C).  It relinks the tail node to itself (P[0] =
// P[4] = P), zeroes the size, then walks the node chain (P[0] -> node[0] ->
// ... -> P) releasing each 12-byte node: its +8 shared slot (the
// InterlockedDecrement of the block's +12 refcount, SharedBufferFree on
// zero, the g_Addend drop per slot) and the node itself (LHFree, the heap
// table's +16 slot).  Returns the tail node.
// [NOT byte-identical] placement-dependent (the relative calls to
// SharedBufferFree / LHFree / the InterlockedDecrement IAT slots) and it
// refs the high-VA list globals.
static int ClearOptionalStartupScriptList(void)
{
    int *P     = (int *)(size_t)g_list_1DBD118;   // the tail node
    int *first = (int *)(size_t)P[0];             // P[0]: the first node
    P[0] = (int)(size_t)P;                        // P[0] = P (self-link)
    P[1] = (int)(size_t)P;                        // P[4] = P
    g_list_1DBD11C = 0;                           // the list size
    if (first != P)
    {
        int *prev = 0;
        do
        {
            prev = (int *)(size_t)first[0];       // the previous link
            if (first[2] != 0)
            {
                F3SharedBuffer *block = (F3SharedBuffer *)(size_t)first[2];
                if (InterlockedDecrement(&block->refcount) <= 0 && first[2] != 0)
                    SharedBufferFree(block);
                first[2] = 0;
            }
            InterlockedDecrement(&g_Addend);      // the live-slot count
            first[2] = 0;
            LHFree(first);                        // the 12-byte node
            first = prev;
        }
        while (prev != P);
    }
    return (int)(size_t)P;
}

// sub_616710 (0x616710 - 0x616894) -- RunLuaStartupScripts: report the
// broken-Lua-script marker files after the engine Lua environment rebuild.
// Build the 16-byte LHSFS::CLegacyFile (the LegacyFileCtor ctor + the
// CLegacyFileOpen open-setup) over the caller's
// startup-script path slot (the "Data\Scripts\Startup\" + "startup.lua"
// slot ReinitEngineLua concats) and, when that marker file opens
// (sub_17FDC30: the +8 file slot set), log "Lua startup script has an
// error in it" over the Lua module (SetSharedSlot + LogScriptError,
// sub_629660, + ReleaseSharedSlot), then walk the
// optional-startup-script list (the 0x1DBD104 / 0x1DBD118 container;
// each 12-byte node's +8 shared slot holds the script name): build
// "Data\Scripts\Startup\<name>" (SharedSlotConcat), open it, and -- when
// it opens too -- log
// "Optional startup script \"<name>\" has an error in it"
// (SharedSlotConcatLiteral + MakeSettingsFilePath + LogScriptError),
// finally clearing the list (sub_55F120).  Returns the main file
// object's dtor result (LegacyFileDtor -> ReleaseSharedSlot's new g_Addend
// count).  cdecl (the Lua module as arg 0, the path-slot address as
// arg 1); the sole caller is ReinitEngineLua (0x61A54E), which discards
// the result.
// [NOT byte-identical] placement-dependent (the relative calls to the
// shared-slot / file / logging helpers + the __security_check_cookie IAT
// slot) and it refs the high-VA list + path-prefix globals.  The log
// emitter (LogScriptError, sub_629660) is now implemented (see its row in
// the byte-identity table); the disk open typically fails (no marker
// files on disk in this build), so the error branch is not taken; the
// original's __invalid_parameter_noinfo list-iterator guards are
// unreachable for the same reason.
//
//  long RunLuaStartupScripts(int luaModule, F3SharedBuffer **scriptSlot)
static long RunLuaStartupScripts(int luaModule, F3SharedBuffer **scriptSlot)
{
    DWORD file[4];   // v14: the main startup-script marker file (CLegacyFile)

    LegacyFileCtor(file, scriptSlot, 1, 2);            // LegacyFileCtor
    if (LegacyFileHasData(file) != 0)                  // sub_17FDC30
    {
        F3SharedBuffer *msg  = 0;   // v12: the error message slot (reused per node)
        F3SharedBuffer *lit  = 0;   // v10: "Optional startup script \"<name>"
        F3SharedBuffer *full = 0;   // v11: the full error message
        SetSharedSlot(&msg, "Lua startup script has an error in it", -1);
        LogScriptError(luaModule, scriptSlot, &msg);   // sub_629660
        ReleaseSharedSlot(&msg);

        int *tail = (int *)(size_t)g_list_1DBD118;     // the tail node (P)
        int *head = (int *)(size_t)g_list_1DBD104;     // the head block (H)
        int *node = (int *)(size_t)tail[0];            // P[0]: the first node
        for (;;)
        {
            if (node == (int *)(size_t)g_list_1DBD118)   // it != end()
                break;
            // original: the MSVC list-iterator checks here (the head
            // liveness vs 0x1DBD104, the node != end() deref guard and
            // the increment guard, each via __invalid_parameter_noinfo);
            // the list is consistent in this build and the loop is
            // unreachable while the file-open stubs stay.
            (void)head;

            SharedSlotConcat(&msg, &g_unk_1DBE2B4, (F3SharedBuffer **)(node + 2));
            DWORD optFile[4];   // v13: the optional-script marker file
            LegacyFileCtor(optFile, &msg, 1, 2);       // LegacyFileCtor
            if (LegacyFileHasData(optFile) != 0)       // sub_17FDC30
            {
                SharedSlotConcatLiteral(&lit, "Optional startup script \"", &msg);
                MakeSettingsFilePath(&full, &lit, "\" has an error in it");
                LogScriptError(luaModule, &msg, &full);   // sub_629660
                ReleaseSharedSlot(&full);
                ReleaseSharedSlot(&lit);
            }
            LegacyFileDtor(optFile);                   // LegacyFileDtor
            ReleaseSharedSlot(&msg);
            node = (int *)(size_t)node[0];             // ++it
        }
        ClearOptionalStartupScriptList();              // sub_55F120
    }
    return LegacyFileDtor(file);                       // LegacyFileDtor
}

// sub_6ECE40 / sub_6ECEC0 (0x6ECE40-0x6ECEB4 / 0x6ECEC0-0x6ECF34) -- the
// "empty handle-map" owner-wrapper ctor: thiscall (this in ECX) + `retn 8`
// (two unused stack args).  The two are identical except the element size
// (0x50 = 80 bytes for sub_6ECE40, 0x1C = 28 bytes for sub_6ECEC0).  It
// allocates a 4-byte head node (node[0] = this) into this[0], then the
// element; the element is zeroed at +0/+4/+8, self-linked so it is an empty
// list head (elem[0] = elem[1] = elem[2] = elem), and its last two bytes are
// set to 1 (elem[size-4] = 1, elem[size-3] = 1).  The element is stored at
// this+0x18 (this[6]) with this+0x1C (this[7]) = 0.
// [NOT byte-identical] placement-dependent (relative call to LHAlloc).
static void *HandleMapEmptyInit(void *obj, unsigned int elemSize)
{
    DWORD *d    = (DWORD *)obj;
    DWORD *node = (DWORD *)LHAlloc(4);
    d[0] = (DWORD)node;
    if (node)
        node[0] = (DWORD)obj;                 // *node = this
    DWORD *elem = (DWORD *)LHAlloc(elemSize);
    if (elem)
    { elem[0] = 0; elem[1] = 0; elem[2] = 0; }
    BYTE *e = (BYTE *)elem;
    e[elemSize - 3] = 0;
    e[elemSize - 4] = 1;
    d[6] = (DWORD)elem;
    e[elemSize - 3] = 1;
    if (elem)
    { elem[1] = (DWORD)elem; elem[0] = (DWORD)elem; elem[2] = (DWORD)elem; }
    d[7] = 0;
    return obj;
}

// KorePushEmptyTable (0x5DEC20 - 0x5DEC4D) -- KorePushEmptyTable: allocate a
// fresh (empty) VM hash table (KoreAllocHashTable(mod, a2, a3)) and append
// the {table, 5} 8-byte record to the module value array at the cursor in the
// module word at +0x1C (a1[7]), then advance that cursor by 8.  cdecl.
// VM-internal.  [NOT byte-identical] placement-dependent (the relative E8
// call to KoreAllocHashTable).
static int KorePushEmptyTable(int mod, int a2, int a3)
{
    int result = KoreAllocHashTable(mod, a2, a3);
    int *modB = (int *)mod;
    int cursor = modB[7];              // a1[7] -- the module value-array cursor
    *(int *)(cursor + 4) = 5;          // the record's type word
    *(int *)cursor = result;           // the record's hash-table pointer
    modB[7] = cursor + 8;              // advance the cursor
    return result;
}


// ---- sub_607AD0 (0x607AD0 - 0x607AE6): the "meta" value set (+0) ----
// thiscall + retn 4.  *(this) = (arg != 0) ? (arg | 1) : 0.  The type-12
// value-pair write for the meta slot's +0 word; used by KoreValueArraySetCore
// for the empty-table (type 5) record when the second record is a type-12
// pair.  [NOT byte-identical] placement-dependent (thiscall + the stack-arg
// read).
static void KoreSetMetaSlotValue(int obj, int arg)
{
    if (arg != 0)
        *(int *)obj = arg | 1;
    else
        *(int *)obj = 0;
}

// ---- sub_606770 (0x606770 - 0x606788): the "meta" value set (+4) ----
// thiscall + retn 4.  *(this + 4) = (arg != 0) ? (arg | 1) : 0.  The type-12
// value-pair write for the meta slot's +4 word; used by KoreValueArraySetCore
// for the dense-table (type 7) record when the second record is a type-12
// pair.  [NOT byte-identical] placement-dependent (thiscall + the stack-arg
// read).
static void KoreSetMetaSlotValue4(int obj, int arg)
{
    if (arg != 0)
        *(int *)(obj + 4) = arg | 1;
    else
        *(int *)(obj + 4) = 0;
}

// ---- sub_5E3E50 (0x5E3E50 - 0x5E3EF6): the meta-slot write ----
// the type-12 ("meta") value-pair write, reached by KoreValueArraySetCore
// when the record's type word is 12.  thiscall + retn 8.  `this` = the
// record's backing-object pointer (the +0 word of the record the slot
// identifies); `Size` = the module (vmcore); `a3` = the value-pair slot.
//  1. When the backing object's +0x04 word is 0 it panics
//     ("Cannot set meta slot as it is not defined in structure '%s'.").
//  2. When the type word (a3[1]) is non-zero, the type-check byte at the
//     backing object's +0x04 (hash mask) + 0x2E is compared against the
//     type; a mismatch (or, for a type-12 mismatch, the name-word check at
//     mask + 0x2C) raises "Type check failed when setting meta slot on
//     instance of '%s':".
//  3. The write then stores the value: type 12 -> (value | 1), type 5 ->
//     value, anything else -> 0, into *(this + 8); the return value is the
//     value for type 12, else the record's type word.
//  [NOT byte-identical] placement-dependent (thiscall + the stack-arg read
//  + the two panic paths).
static int KoreSetMetaSlot(int table, int mod, int a3)
{
    int *t    = (int *)table;
    int mask  = t[1];                   // [this + 4]: the table's +4 word
    if (*(int *)(mask + 4) == 0)        // [mask + 4] == 0
        KoreTablePanic(mod,
                       "Cannot set meta slot as it is not defined in structure '%s'.",
                       (const char *)(*(int *)(mask + 0x14) + 8));
    int type = *(int *)(a3 + 4);        // a3[1]: the record's type word
    if (type != 0)
    {
        int v7 = *(unsigned char *)((char *)(mask) + 0x2E);
        if (v7 != 0 &&
            (type != v7 ||
             (v7 == 12 && *(unsigned short *)(*(int *)(*(int *)a3 + 4) + 16)
                               != *(unsigned short *)(mask + 0x2C))))
            KoreTypeCheckFail2(mod, mask + 0x28, a3,
                               "Type check failed when setting meta slot on instance of '%s':",
                               (const char *)(*(int *)(mask + 0x14) + 8));
    }
    if (type == 12)
    {
        int value = *(int *)a3 | 1;
        *(int *)(table + 8) = value;
        return value;
    }
    if (type == 5)
        *(int *)(table + 8) = *(int *)a3;
    else
        *(int *)(table + 8) = 0;
    return type;
}

// ---- sub_5F9E40 (0x5F9E40 - 0x5F9F61): the value-array slot write ----
// the tag-dispatching "write a value into the module value array at an
// offset" op.  cdecl.  `Size` = the module, `a2` = the record's slot,
// `a3` = the value-pair slot.  Switches on the record's type word (a2[1]):
//   case 5  (a2[1] == 5):  the empty-table record -- writes the second
//         record's value into the first record's backing object; for a
//         type-12 second record the meta-slot +0 writer is used.  Debug-
//         marks the first record's backing table when the host's +0x3C byte
//         is 1.
//   case 7  (a2[1] == 7):  the dense-table record -- the same for the
//         meta-slot +4 word (a2[1] == 7), with the type-12 path through the
//         meta-slot +4 writer.
//   case 12 (a2[1] == 12):  the meta-slot record -- writes through
//         KoreSetMetaSlot (sub_5E3E50).
//   default:  the record's type word is an opaque tag -- writes through
//         KoreTableSet into the registry table at the record's key.
//  [NOT byte-identical] placement-dependent (relative calls to the shared
//  helpers).
static void KoreValueArraySetCore(int mod, int a2, int a3)
{
    int *t = (int *)a2;
    int rec = t[1];                    // a2[1]: the record's type word
    if (rec == 5)
    {
        if (*(int *)(*(int *)mod + 60) == 1)   // [host + 0x3C]
            KoreDebugMarkDirty(*(int *)a2 - 8, a3);
        int v5 = *(int *)(a3 + 4);
        int rec1 = *(int *)a2;                 // the record 1's table pointer
        int rec2 = *(int *)a3;                 // the record 2's table pointer
        if (v5 == 5)
        {
            *(int *)rec1 = rec2;
        }
        else if (v5 == 12)
        {
            KoreSetMetaSlotValue(rec1, rec2);
        }
        else
        {
            *(int *)rec1 = 0;
        }
        return;
    }
    if (rec == 7)
    {
        if (*(int *)(*(int *)mod + 60) == 1)   // [host + 0x3C]
            KoreDebugMarkDirty(*(int *)a2 - 4, a3);
        int v4 = *(int *)(a3 + 4);
        int rec1 = *(int *)a2;                 // the record 1's table pointer
        int rec2 = *(int *)a3;                 // the record 2's table pointer
        if (v4 == 5)
        {
            *(int *)(rec1 + 4) = rec2;
        }
        else if (v4 == 12)
        {
            KoreSetMetaSlotValue4(rec1, rec2);
        }
        else
        {
            *(int *)(rec1 + 4) = 0;
        }
        return;
    }
    if (rec == 12)
    {
        if (*(int *)(*(int *)mod + 60) == 1)   // [host + 0x3C]
            KoreDebugMarkDirty(*(int *)a2 - 8, a3);
        (void)KoreSetMetaSlot(*(int *)a2, mod, a3);
        return;
    }
    // default: the record's type word is an opaque tag -- set the registry
    // table slot through KoreTableSet.
    int host = *(int *)mod;
    int table = *(int *)(host + 0xCC);
    int key = host + rec * 8 + 0x174;
    (void)KoreTableSet(table, mod, key, a3);
    if (*(int *)(host + 0x3C) == 1)
        KoreDebugMarkDirty(table - 8, a3);
}

// sub_5FC530 (0x5FC530 - 0x5FC54A) -- KoreValueArraySet: the thin wrapper
// over KoreValueArraySetCore -- a do-nothing cdecl that writes a record
// into the module value array.  VM-internal.  [NOT byte-identical]
// placement-dependent (the relative call to KoreValueArraySetCore).
static int KoreValueArraySet(int mod, int a2, int a3)
{
    KoreValueArraySetCore(mod, a2, a3);
    return 0;
}

// ---- sub_407970 (0x407970 - 0x4079FB) -- KoreSlotCellFor: resolve the
// cell for an index over a module using the same dispatch as
// KoreArgNumberValue.  [NOT byte-identical] cdecl.  VM-internal.
static int KoreSlotCellFor(int mod, int a2)
{
    int *vm = (int *)mod;
    if (a2 <= -10000)
    {
        if (a2 == -10000)
            return vm[0] + 204;
        if (a2 == -10002)
            return mod + 48;
        int base = vm[8];
        if (a2 == -10001)
        {
            vm[14] = *(int *)(base - 4);
            vm[15] = 5;
            return mod + 56;
        }
        return *(int *)(base - 8) - 8 * a2 - 80012;
    }
    if (a2 < 0)
        return vm[7] + 8 * a2;
    if (a2 > 0)
        return vm[8] + 8 * a2 - 8;
    return 0;
}

// ---- sub_407970 (0x407970 - 0x4079FB) -- KoreSlotPush: resolve / create
// a value-array slot for an index, then push the {payload, type} record at
// the module's cursor (modB[7]), advancing the cursor by 8.  cdecl.  VM-internal.
// The cell's +4 word selects between the type-5 (hash-table) path and the
// other paths (a freshly written type-5 record sees 0 from
// KorePopNumberValue, which is why the zero path is always taken for the
// original create-slot push).
static int KoreSlotPush(int mod, int a2, int payload)
{
    int *vm = (int *)mod;
    int cell = KoreSlotCellFor(mod, a2);
    int cursor = vm[7];
    int out[2] = { 0, 0 };
    KoreGlobalGetByIntPair(mod, cell, payload, out);
    *(int *)cursor = out[0];
    *(int *)(cursor + 4) = out[1];
    vm[7] = cursor + 8;
    return out[0];
}

// ---- sub_407A90 (0x407A90 - 0x407BB3) -- KoreSlotSet: resolve / create a
// value-array slot for an index and set the record at the OUT slot
// (modB[7] - 8), decrementing the cursor by 8.  cdecl.  VM-internal.
// The type-5 path goes straight through KoreArraySet; the other path lazily
// creates a backing table through KoreEnsureBackingTable first, then
// KoreArraySet.  NOTE: the cell is a {payload, type} *pair* -- sub_5E0630
// hands KoreArraySet / KoreEnsureBackingTable the payload word stored IN the
// cell (*a2), not the cell address; the cell address itself is only read for
// the type test.
static int KoreSlotSet(int mod, int a2, int payload)
{
    int *vm = (int *)mod;
    int cell = KoreSlotCellFor(mod, a2);
    int cursor = vm[7];
    int *cellp = (int *)cell;
    if (cellp[1] == 5)
    {
        KoreArraySet(cellp[0], mod, a2, cursor - 8);
    }
    else
    {
        int backing = KoreEnsureBackingTable(cellp[0], mod, 0, 0, a2);
        KoreArraySet(backing, mod, a2, cursor - 8);
    }
    vm[7] = cursor - 8;
    return 0;
}

// ---- sub_5E18A0 (0x5E18A0 - 0x5E1957) -- KoreLookupSlotByIndex: resolve /
// create a value-array slot addressed by a (negative) index over a module,
// and return the index.  cdecl.  VM-internal.
// The early-return path (top slot is a non-tagged empty hole) returns -1
// and restores the cursor; the resolve path pushes the type-5 record at the
// cursor, reads the freshly written cell (which returns 0 from
// KorePopNumberValue for the type-5 record), and takes the zero path.
static int KoreLookupSlotByIndex(int mod, int a2)
{
    int *vm = (int *)mod;
    int v2 = vm[7] - 8;
    if (v2 < vm[8] || *(int *)(v2 + 4) != 0)
    {
        int v4 = a2;
        (void)KoreSlotPush(mod, a2, 0);
        double v5 = 0.0;
        if (vm[7] - 8 >= vm[8])
            v5 = KorePopNumberValue(mod, vm[7] - 8);
        vm[7] -= 8;   // restore the cursor to the original value
        int v6 = (int)v5;
        if (v5 != 0)
        {
            v4 = (a2 >= 0xFFFFD8F1 || a2 == 0) ? a2 + ((vm[7] - vm[8]) >> 3) + 1 : a2;
            (void)KoreSlotPush(mod, v4, v6);
            (void)KoreSlotSet(mod, v4, 0);
            (void)KoreSlotSet(mod, v4, v6);
            return v6;
        }
        // zero path -- increment the cell's value and set the record
        int v7 = (int)KorePopNumberValue(mod, KoreSlotCellFor(mod, a2)) + 1;
        (void)KoreSlotSet(mod, a2, v7);
        return v7;
    }
    // early-return path -- the top slot is a non-tagged empty hole.
    vm[7] -= 8;
    return -1;
}


// sub_6E9620 (0x6E9620 - 0x6E96DF) -- CEntityScriptHandleManagerCtor: the
// 80-byte CEntityScriptHandleManager (0x50 bytes).  thiscall + `retn 4` (the
// Lua module is the single stack arg).  Builds: the CEntityScriptHandleManager
// vtable at +0, the two empty handle-map owner-wrappers (sub_6ECE40 at +4 with
// an 80-byte element, sub_6ECEC0 at +0x28 with a 28-byte element), +0x24 = 0,
// +0x48 = -2 and +0x4C = the Lua module, then a short run of VM-side
// registrations over that module: two empty-table pushes (KorePushEmptyTable,
// sub_5DEC20), the "v" intern (KoreAppendString, sub_407070), the "__mode"
// builtin name (KoreRegisterBuiltinName, sub_4076D0), a value-array trim
// (KoreValueArraySet, sub_5FC530) when the module's +0x1C used-counter is at
// or past its +0x20 capacity, and finally +0x48 = KoreLookupSlotByIndex
// (module, -10000) (sub_5E18A0).  Sole caller: ReinitEngineLua (0x61A5A7),
// which builds it into the engine's +0xC4.  [NOT byte-identical]
// placement-dependent (relative calls) and refs the high-VA
// CEntityScriptHandleManager::`vftable' plus the "v" / "__mode" rdata strings.
//
//  void *CEntityScriptHandleManagerCtor(void *obj, int luaModule)
static void *CEntityScriptHandleManagerCtor(void *obj, int luaModule)
{
    CBaseClassNonCopyableCtor(obj);
    *(void **)obj = g_CEntityScriptHandleManagerVtable;   // `vftable'
    HandleMapEmptyInit((char *)obj + 4,   0x50);          // sub_6ECE40
    *(DWORD *)((char *)obj + 0x24) = 0;
    HandleMapEmptyInit((char *)obj + 0x28, 0x1C);         // sub_6ECEC0
    *(DWORD *)((char *)obj + 0x48) = 0xFFFFFFFE;          // -2
    *(DWORD *)((char *)obj + 0x4C) = (DWORD)luaModule;
    int     mod    = luaModule;                           // = *(obj + 0x4C)
    DWORD *  modB  = (DWORD *)mod;                        // the module's words
    KorePushEmptyTable(mod, 0, 0);                         // sub_5DEC20(module, 0, 0)
    KorePushEmptyTable(mod, 0, 0);                         // sub_5DEC20(*(this+0x4C), 0, 0)
    KoreAppendString(mod, "v", 1);                         // sub_407070
    KoreRegisterBuiltinName(mod, -2, "__mode");            // sub_4076D0
    DWORD v4 = modB[0x1C / 4];                             // *(module + 0x1C)
    if ((v4 - 16) >= modB[0x20 / 4])                       // unsigned, cf. `jb'
    {
        KoreValueArraySet(mod, (int)(v4 - 16), (int)(v4 - 8));  // sub_5FC530
        modB[0x1C / 4] -= 8;                              // *(module + 0x1C) -= 8
    }
    *(DWORD *)((char *)obj + 0x48) = (DWORD)KoreLookupSlotByIndex(mod, 0xFFFFD8F0); // sub_5E18A0
    return obj;
}

// nullsub_27 (0x6EFF60 - 0x6EFF61) -- one-byte `retn` no-op thunk.
static void nullsub_27(void) { }

// ============================================================================
//  ResetEngineTest  (nullsub_28, 0x70DBB0 - 0x70DBB1) and
//  RegisterEngineTest  (sub_70DDB0, 0x70DDB0 - 0x70DEBA) -- the
//  "Debug.EngineTest" Lua module registration pair
//
//  RegisterEngineTest(luaModule) is called on the fresh Lua module from
//  ReinitEngineLua (0x61A57B, when `flag` is set) and from RunFrontEnd
//  (0x61D602), always immediately after the ResetEngineTest no-op.  It
//  builds the two table-handle pairs {value, ctrl} on the stack: the
//  "Debug" global table (EngineLuaDebugTable, sub_633E70 -- the table name
//  is the g_slot_1DBDC78 shared slot, "Debug" by default) and the
//  "EngineTest" subtable (EngineLuaEnsureTable, sub_67C2B0).  It then
//  registers the five EngineTest methods on that table -- AddMistInstance,
//  UpdateMaterialParameterFloat, UpdateMaterialParameterVec4,
//  GetSelectedPrimitiveResourceID, SetSelectedPrimitive -- each via the
//  124-byte registration helper (EngineLuaRegisterNamedClosure; five
//  address-identical variants, sub_640870 / sub_70E320 / sub_70E3A0 /
//  sub_70E420 / sub_70E530): the C wrapper pointer is stored in the
//  table's VM value array and a builtin closure is installed whose
//  upvalue-marshalling function (the 80-byte sub_70E0xx family / sub_63E1F0)
//  pulls the first Lua value off the VM stack and dispatches to the wrapper
//  with the converted arguments.  The epilogue drops the pair's refcounted
//  control blocks (InterlockedDecrement; at zero, dispatch the release
//  callback + LHFree) and zeroes the EngineTest pair.
//  [NOT byte-identical] placement-dependent (relative calls) and it
//  references the high-VA .rdata method-name strings.
// ============================================================================

// 0x1DBDC78: the Debug-class name slot ("Debug" by default; set by the
// sub_1A5C980 static initializer, released by the atexit handler sub_1AC2320).
static F3SharedBuffer *g_slot_1DBDC78 = 0;   // 0x1DBDC78: "Debug" class-name slot

// ----------------------------------------------------------------
//  VM-internal stubs the EngineTest registration reaches (Kore VM value-
//  stack / arg-marshalling machinery; out of scope; documented no-ops).
// ----------------------------------------------------------------
// sub_5DF650 (0x5DF650) -- the get-by-int pair fetch.  Implemented above
// as KoreGlobalGetByIntPair (the earlier "reserve 8 bytes" reading was
// wrong: the 8-byte reserve in the registration helpers is the sub_5DC450
// slot push).
// ---- sub_5DA940 + sub_5DC450 (0x5DC450 - 0x5DC49E) -- KoreValueArraySlot:
// reserve a fresh 4-byte value-array slot over the module's value array.
// cdecl (the table object in arg_0, the size in arg_4).  Returns the slot
// pointer + 16 (the caller writes the 4-byte record at +0).  [NOT
// byte-identical] placement-dependent (relative calls to KoreAllocVmMem).
//
//  sub_5DA940 stamps the 16-byte record the KoreAllocVmMem (sub_5DA410)
//  block returns: [0] the record payload (the row-base read at
//  *(table + 0x18) + 4 when the free-space diff (table + 0x0C minus table
//  + 0x04) is >= 16, else table + 0x30), [1] 0, [2] the module's +0xE0
//  word (then that word is overwritten with the new record), [3] the size.
//  The target then stores the record pointer in the current value cell
//  (table + 0x1C), stamps tag 7 in the cell, advances the cell by 8 bytes,
//  and -- for the case-3 host payload word (module + 0x3C) with a non-zero
//  word at module + 0xB4, or the case-4 host payload word -- clears the low
//  bit of the block header (the module-base word at slot - 4).  Returns
//  slot + 16.
static void *KoreValueArraySlot(void *table, int size)
{
    int *slot = (int *)KoreAllocVmMem((int)table, (unsigned int)size + 16);
    int mod = *(int *)table;

    int diff = *(int *)((char *)table + 0x0C) - *(int *)((char *)table + 0x04);
    if (diff >= 16)
        slot[0] = *(int *)(*(int *)((char *)table + 0x20 - 8) + 4);
    else
        slot[0] = *(int *)((char *)table + 0x30);
    slot[1] = 0;
    slot[2] = *(int *)(mod + 0xE0);
    *(int *)(mod + 0xE0) = (int)slot;
    slot[3] = size;

    int cursor = *(int *)((char *)table + 0x1C);
    *(int *)(cursor) = (int)slot;
    *(int *)(cursor + 4) = 7;
    *(int *)((char *)table + 0x1C) = cursor + 8;

    int edx = *(int *)(mod + 0x3C);
    if ((edx == 3 && *(int *)(mod + 0xB4) != 0) || edx == 4)
        *(int *)(slot - 1) &= ~1u;
    return (char *)slot + 16;
}
// ---- the builtin-value ctrl-block chain (sub_67C090 / sub_67B9E0 /
// sub_67C7F0 / sub_67C7B0 / sub_5E1960) ----

// sub_5E1960 (0x5E1960 - 0x5E19C4) -- KoreBuiltinValueMetaSlotWrite: write an
// integer result into the meta slot of a Lua module.  cdecl, three stack args
// (the module buffer, the slot index, the result).  VM-internal; every call
// site pushes the index 0xFFFFD8F0 (-10000) plus the object's {buffer, index}
// pair: the ctrl-block release callback KoreBuiltinValueCtrlBlockRelease
// (0x67C7C5), the three un-analysed releasing thunks at 0x67BA20 /
// 0x67C770 (the {buffer, index, slot} reset-then-ReleaseSharedSlot pair) and
// 0x9F6BD0 (the CLuaFunctionReference destructor), plus sub_5E1F50 /
// sub_604860 / sub_9F6BF0 / sub_19F5CC0 / sub_19F6100.
//
//  A negative result is a no-op (`test ebx, ebx` / `jl`, 0x5E1965).
//  Otherwise the index is re-based first: for every index in [-9999, 0] --
//  i.e. `(index + 0x270F) <= 0x270F` unsigned, which covers index 0 ("the
//  next free slot") and the negative from-the-top indices -- the relative
//  index becomes `index + ((cursor - base) >> 3) + 1`, an absolute
//  from-the-bottom slot; the -10000 / -10001 / -10002 / closure-payload
//  specials and the positive indices pass through untouched (the same re-base
//  as KoreLookupSlotByIndex, sub_5E18A0, at 0x5E191D).  Then:
//    1. push the slot's current record onto the value stack
//       (KoreSlotPush, sub_407970, payload 0);
//    2. write the result into the slot (KoreSlotSet, sub_407A90);
//    3. stamp a fresh number cell { float(result), tag 3 } over the cursor and
//       advance the cursor by 8 (the 0x5E199E `fild` / `fstp` + the tag-3
//       word + the +8 cursor bump);
//    4. write the slot again out of that cell (KoreSlotSet, payload 0).
//  The ctrl-block path this serves is unreachable in the engine test (the
//  fetched tag never reaches 5/12), but the body is now faithful.
//  [NOT byte-identical] placement-dependent (the three relative E8 calls into
//  KoreSlotPush / KoreSlotSet, the prologue's push/pop register shuffling and
//  the `fild`/`fstp` operand addressing).
static void KoreBuiltinValueMetaSlotWrite(int buffer, int constant, int result)
{
    if (result < 0)
        return;
    DWORD *vm = (DWORD *)buffer;
    int index = constant;
    if ((unsigned int)(constant + 0x270F) <= 0x270Fu)
        index = constant + ((int)(vm[7] - vm[8]) >> 3) + 1;
    (void)KoreSlotPush(buffer, index, 0);              // sub_407970(mod, index, 0)
    (void)KoreSlotSet(buffer, index, result);          // sub_407A90(mod, index, result)
    int cursor = (int)vm[7];
    *(float *)cursor = (float)result;                  // the pushed value cell
    *(int *)(cursor + 4) = 3;                          // tag 3 -- number
    vm[7] = (DWORD)(cursor + 8);
    (void)KoreSlotSet(buffer, index, 0);               // sub_407A90(mod, index, 0)
}

// sub_67C7B0 (0x67C7B0 - 0x67C7E5) -- KoreBuiltinValueCtrlBlockRelease: the
// ctrl-block release callback.  Run the meta-slot number write over the
// block's buffer, zero the context word, release the block's shared slot and
// LHFree the block.  cdecl, one arg (the block).  VM-internal.
static void KoreBuiltinValueCtrlBlockRelease(void *block)
{
    DWORD *b = (DWORD *)block;
    if (b == NULL)
        return;
    (void)KoreBuiltinValueMetaSlotWrite(b[0], 0xFFFFD8F0, b[1]);
    b[0] = 0;                                    // block[0] = 0
    ReleaseSharedSlot((F3SharedBuffer **)(b + 2));   // the +0x08 shared slot
    LHFree(b);
}

// sub_67B9E0 (0x67B9E0 - 0x67BA19) -- KoreBuiltinValueNewBlock: stamp the
// 16-byte new block over the caller's buffer.  +0 = the buffer, +4 = the result
// of KoreLookupSlotByIndex(buffer, 0xFFFFD8F0) (the pre-lookup word is -2),
// the +8 shared slot over the name (SetSharedSlot, size -1), +0x0C = 1.
// thiscall, one stack arg each (the buffer, the name).  VM-internal.
static DWORD *KoreBuiltinValueNewBlock(DWORD *buffer, const char *name)
{
    DWORD *block = (DWORD *)LHAlloc(16);
    if (block == NULL)
        return NULL;
    block[0] = (DWORD)buffer;
    block[1] = 0xFFFFFFFE;                       // -2 pre-lookup
    SetSharedSlot((F3SharedBuffer **)(block + 2), name, -1);
    block[3] = 1;                                // +0x0C = 1
    block[1] = (DWORD)KoreLookupSlotByIndex((int)buffer, 0xFFFFD8F0);   // sub_5E18A0
    return block;
}

// sub_67C7F0 (0x67C7F0 - 0x67C85B) -- KoreBuiltinValueWriteCtrlBlock: write the
// {block, ctrl} pair into the caller's temp block.  Release any superseded ctrl
// block (InterlockedDecrement + dispatch + LHFree at zero), store the new
// block, and when the new block is live allocate the 12-byte ctrl block
// (refcount 1, the release callback, the block context).  thiscall, one stack
// arg (the new block).  VM-internal.
static void KoreBuiltinValueWriteCtrlBlock(DWORD *temp, DWORD *newBlock)
{
    if (temp[1] != 0 && InterlockedDecrement((volatile LONG *)temp[1]) == 0)
    {
        DWORD *b = (DWORD *)temp[1];
        ((void (*)(DWORD))b[1])(b[2]);
        LHFree(b);
    }
    temp[1] = 0;
    temp[0] = (DWORD)newBlock;
    if (newBlock == NULL)
        return;
    DWORD *result = (DWORD *)LHAlloc(12);
    if (result == NULL)
    {
        temp[1] = 0;
        return;
    }
    DWORD context = temp[0];
    result[0] = 1;
    result[1] = (DWORD)KoreBuiltinValueCtrlBlockRelease;
    result[2] = context;
    temp[1] = (DWORD)result;
}

// sub_67C090 (0x67C090 - 0x67C104) -- KoreBuiltinValueCtrlBlock: the
// {value, ctrl} pair assembler.  The original zeroes the temp pair at entry
// (0x67C09D), so every caller may hand it an uninitialised local.  On the
// fast path the caller's new cell (the builtin string op's result) must be >=
// the value-stack base and carry tag 5 or 12: the new block is then stamped
// and the temp is written through KoreBuiltinValueWriteCtrlBlock.  Otherwise
// the buffer cursor is rolled back 8 and the temp stays {0, 0}.
static void KoreBuiltinValueCtrlBlock(DWORD *buffer, const char *name, DWORD *temp, DWORD newCellBase, DWORD tag)
{
    temp[0] = 0;
    temp[1] = 0;
    if ((unsigned int)newCellBase >= (unsigned int)buffer[8] && (tag == 5 || tag == 12))
    {
        DWORD *block = KoreBuiltinValueNewBlock(buffer, name);   // LHAlloc(16) + the init
        if (block != NULL)
            KoreBuiltinValueWriteCtrlBlock(temp, block);
        else
            KoreBuiltinValueWriteCtrlBlock(temp, NULL);          // the LHAlloc(16) failure path
        return;
    }
    // the fail path: roll the cursor back 8
    buffer[7] -= 8;
}

// sub_67C180 (0x67C180 - 0x67C2AD) -- KoreLookupBuiltinValue: intern/look up a
// builtin name on a module: push the name string on the module value stack,
// run the builtin string op, and write the {value, ctrl} pair to out ({0, 0}
// when the name is unregistered or the module context is empty).  thiscall
// (the {value, ctrl} pair in ECX); VM-internal.  [NOT byte-identical]
// placement-dependent (the relative calls + the __security_cookie prologue)
// and refs the two high-VA zero globals via KoreRegistryLookup /
// KoreLookupStringTable.
DWORD *KoreLookupBuiltinValue(DWORD *thisPair, DWORD *out, const char *name)
{
    DWORD value = thisPair[0];
    if (value == 0)
    {
        out[0] = 0;
        out[1] = 0;
        return out;
    }
    DWORD *table  = (DWORD *)value;
    DWORD *buffer = (DWORD *)table[0];

    // the pair fetch over the buffer's +0xCC cell
    DWORD cell[2];
    DWORD cursor = buffer[7];
    KoreGlobalGetByIntPair((int)buffer, (int)buffer[0] + 0xCC, (int)table[1], (int *)cell);
    DWORD fetchedValue = cell[0];
    DWORD fetchedTag   = cell[1];

    // the new cell (the interned {entry, 4})
    DWORD newCursor = cursor + 8;
    buffer[7] = (int)newCursor;
    DWORD *newCell = (DWORD *)(newCursor);

    if (name != NULL)
    {
        // the intern: KoreAppendString stamps the {entry, 4} pair at the new
        // cell and advances the cursor by 8.
        (void)KoreAppendString((int)buffer, name, (int)strlen(name));
    }
    else
    {
        // the null-name path: zero the new cell, advance the cursor by 16.
        newCell[0] = 0;
        newCell[1] = 0;
        buffer[7] = (int)newCursor + 8;
    }

    // the builtin string op: the {entry, tag} cell feeds the lookup
    __int64 string = KoreBuiltinStringOp((int)buffer, fetchedValue, fetchedTag, newCell[0], newCell[1]);

    // the rollback: buffer[0x1C] -= 8
    buffer[7] -= 8;
    newCell[0] = (int)string;
    newCell[1] = (int)(string >> 32);      // the original stores edx (the result's type word)
    DWORD tag = newCell[1];
    buffer[7] = (int)newCell + 8;

    // the success check: the new cell must be >= the value-stack base and
    // carry tag 5 or 12.
    if ((unsigned int)newCell >= (unsigned int)buffer[8] && (tag == 5 || tag == 12))
    {
        // the ctrl-block path
        DWORD temp[2];
        temp[0] = 0;
        temp[1] = 0;
        KoreBuiltinValueCtrlBlock(buffer, name, temp, (DWORD)newCell, tag);
        buffer[7] -= 8;   // the caller's rollback after the callee

        DWORD addend = temp[1];
        out[0] = temp[0];
        out[1] = temp[1];
        if (addend != 0)
            InterlockedIncrement((volatile LONG *)addend);
        // the release of the temp pair (sub_6179D0)
        if (addend != 0 && InterlockedDecrement((volatile LONG *)addend) == 0)
        {
            DWORD *b = (DWORD *)addend;
            ((void (*)(DWORD))b[1])(b[2]);
            LHFree(b);
        }
        temp[0] = 0;
        temp[1] = 0;
        return out;
    }

    // the fail path ({0, 0})
    buffer[7] -= 16;
    out[0] = 0;
    out[1] = 0;
    return out;
}

// sub_6179D0 (0x6179D0) -- release a KoreLookupBuiltinValue {value, ctrl}
// temp: InterlockedDecrement the ctrl block (dispatch its release callback +
// LHFree at zero) and zero the pair.  thiscall; VM-internal.  [NOT byte-identical]
// (the whole-pair release is inlined in the ctrl-block path; this stand-in is
// kept for the EngineLuaEnsureTable re-look-up call site).
void KoreReleaseLookupPair(DWORD *pair)
{
    if (pair[1] != 0 && InterlockedDecrement((volatile LONG *)pair[1]) == 0)
    {
        DWORD *b = (DWORD *)pair[1];
        ((void (*)(DWORD))b[1])(b[2]);
        LHFree(b);
    }
    pair[0] = 0;
    pair[1] = 0;
}

// ---- the 0x64Dxxx "function reference" family --------------------------
// The second callable-reference builder next to KoreLookupGlobalFunction
// (sub_700140): the same named-global-function lookup, but the slot binding
// and the object / control-block allocation are folded into one helper
// (sub_64D700) and the temporary triple is torn down through the
// sub_64D810 pair release instead of sub_6FF7A0.  Every helper here is
// VM-internal except KoreLookupFunctionRef itself.

// NScriptingTools::CLuaFunctionReference::`vftable' (0x1B0B1D0 -- slot 0
// 0x9F6C00 in the original).  High-VA .rdata, so it is a placeholder per the
// module's vtable convention (the g_CLuaManagerVtable / g_ScriptHandleTableVtable
// pattern above).
static void *g_CLuaFunctionReferenceVtable[1] = { 0 };

// sub_9F6B90 (0x9F6B90 - 0x9F6BC3, 51 B) -- CLuaFunctionReferenceCtor: build
// the 12-byte CLuaFunctionReference over an already-allocated block.
// thiscall (the block in ECX) + `retn 4` (the VM core / module on the stack):
// the NTools base-class ctor, the CLuaFunctionReference vftable, +4 = the
// module the reference belongs to, and +8 = the reference's own value-array
// slot (KoreLookupSlotByIndex over the module at the -10000 index -- the same
// slot index every ctrl-block release path pushes).  Fourteen call sites
// binary-wide (0x64D718 / 0x6F0463 / 0x6F04F3 / 0x6F0583 / 0x6FE488 /
// 0x6FE518 / 0x6FE5A8 / 0x6FE638 / 0x6FF668 / 0x6FF718 / 0x997A98 /
// 0xA09E28 / 0xA09ED8 / 0xE216A8).
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// CBaseClassNonCopyableCtor / KoreLookupSlotByIndex plus the high-VA vftable).
static void *CLuaFunctionReferenceCtor(void *obj, int vmcore)
{
    CBaseClassNonCopyableCtor(obj);
    *(void **)obj = g_CLuaFunctionReferenceVtable;
    *(int *)((char *)obj + 4) = vmcore;
    *(int *)((char *)obj + 8) = KoreLookupSlotByIndex(vmcore, -10000);
    return obj;
}

// sub_64A350 (0x64A350 - 0x64A361, 17 B) -- CLuaFunctionReferenceDeletingDtor:
// the function-reference control block's release callback -- the vtable-slot-0
// deleting-destructor dispatch `obj->vtable[0](obj, 1)`, the same idiom as the
// DisposeWorker (0x615880) / DisposeManager (0x615850) dispatchers.  cdecl, one
// arg (the callable object).  VM-internal.
// [NOT byte-identical] placement-dependent (the indirect vt[0] dispatch).
static int CLuaFunctionReferenceDeletingDtor(void *obj)
{
    if (obj == NULL)
        return 0;
    return (*(int (__thiscall **)(void *, int))(*(void **)obj))(obj, 1);
}

// sub_64D810 (0x64D810 - 0x64D854, 68 B) -- LookupPairSlotRelease: the
// {callable object, control block, name slot} triple destructor (thiscall, the
// triple in ECX, plain `retn`): ReleaseSharedSlot the +8 slot word, then the
// InterlockedDecrement / vt-release / LHFree refcount release of the +4 ctrl
// block, then the zeroing of both words.  Returns the decrement result (the
// callers ignore it).  Same body as gamemain_gui.cpp's identically-named copy
// and as sub_6FF7A0 (LuaFuncRefRelease); eighteen call sites binary-wide.
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// ReleaseSharedSlot / InterlockedDecrement / LHFree).
static long LookupPairSlotRelease(int *triple)
{
    ReleaseSharedSlot((F3SharedBuffer **)(triple + 2));
    long result = triple[1];
    if (result != 0)
    {
        result = InterlockedDecrement((volatile LONG *)triple[1]);
        if (result == 0)
        {
            int *b = (int *)triple[1];
            ((void (*)(int))b[1])(b[2]);
            LHFree((void *)b);
        }
    }
    triple[0] = 0;
    triple[1] = 0;
    return result;
}

// sub_64D700 (0x64D700 - 0x64D795, 149 B) -- KoreFunctionRefBuild: assemble the
// callable-reference triple in place.  thiscall (the out triple in ECX) +
// `retn 8` (the module and the key string on the stack): allocate the 12-byte
// CLuaFunctionReference over the module (CLuaFunctionReferenceCtor), wrap it in
// a fresh 12-byte { refcount 1, CLuaFunctionReferenceDeletingDtor, object }
// control block, and bind the key as the triple's own shared slot
// (SetSharedSlot, size -1).  Either allocation failing simply leaves that word
// null -- the triple stays well formed.  Sole caller: KoreLookupFunctionRef
// (0x64DF7F).
// [NOT byte-identical] placement-dependent (the relative E8 calls to LHAlloc /
// CLuaFunctionReferenceCtor / SetSharedSlot).
static F3LuaFuncRef *KoreFunctionRefBuild(F3LuaFuncRef *ref, int vmcore, const char *key)
{
    void *block = LHAlloc(12);
    ref->obj = (block != NULL) ? CLuaFunctionReferenceCtor(block, vmcore) : NULL;
    if (ref->obj != NULL)
    {
        DWORD *ctrl = (DWORD *)LHAlloc(12);
        if (ctrl != NULL)
        {
            ctrl[0] = 1;                                          // the refcount
            ctrl[1] = (DWORD)CLuaFunctionReferenceDeletingDtor;   // the release callback
            ctrl[2] = (DWORD)ref->obj;                            // its context
            ref->ctrl = (volatile LONG *)ctrl;
        }
        else
            ref->ctrl = 0;
    }
    else
        ref->ctrl = 0;
    (void)SetSharedSlot(&ref->slot, key, -1);
    return ref;
}

// sub_64DEB0 (0x64DEB0 - 0x64DFEE, 318 B) -- KoreLookupFunctionRef: resolve a
// named global function on a module's {value, ctrl} pair and build the 12-byte
// callable reference into the caller's out slot.  The 0x64Dxxx sibling of
// KoreLookupGlobalFunction (sub_700140, luavm.cpp above) -- same lookup, same
// tag gate -- except the key slot and the object / control-block allocation are
// done in one helper (KoreFunctionRefBuild, sub_64D700) and the temporary
// triple is released through sub_64D810 instead of sub_6FF7A0.
// thiscall (the {value, ctrl} pair in ECX) + `retn 0Ch`; the three stack args
// are (out, name, key) and the return (the out pointer) is dead at every call
// site.  Eighteen call sites binary-wide (0x644E76 / 0x6F1485 / 0x6F252B /
// 0x6F6201 / 0x7AF82F / 0x91AF96 / 0x9AC16C / 0xA13912 / 0xD32F5C / 0xDC77BE /
// 0xDD3E38 / 0x108F609 / 0x10EC137 / 0x10FBAEE / 0x1153261 / 0x1233AE5 /
// 0x1296DCA / 0x142FC4D) -- e.g. the "GetAvailableRegions" lookup at 0x644E76,
// the "GetCombatInfo" lookup over "CombatRegister:GetCombatInfo" at 0x142FC4D
// and the ".Create" script-call lookups at 0xDD3E38 / 0x108F609 (the
// engine/gamemain_gui.cpp FieldCreateScriptCall / OnActionUseCreateScriptCall
// callers).
//
//  F3LuaFuncRef *KoreLookupFunctionRef(int *thisPair, F3LuaFuncRef *out,
//                                      const char *name, const char *key)
//
// The original: bail to the failure path when the pair's value word is null;
// otherwise fetch the {value, tag} pair over the module's +0xCC global cell
// (KoreGlobalGetByIntPair, sub_5DF650) at the value-stack cursor and push the
// cursor by 8, intern `name` (KoreAppendString, sub_407070) -- or, with a null
// name, zero the new cell's TAG word only (its value word is left stale, as in
// the original) and push by 16 -- then run the builtin string op
// (KoreBuiltinStringOp, sub_5E4EE0) over the fetched pair plus the new cell,
// roll the cursor back 8 and re-stamp the {result, tag} cell over it.  The
// lookup succeeds only when the new cell is at or above the value-stack base
// (the module's +0x20) and carries tag 9 or 10; on success the callable
// reference is built (KoreFunctionRefBuild), the cursor is rolled back 8, the
// object / ctrl words are copied out with the ctrl block's refcount bumped
// (InterlockedIncrement) and the name slot RefSharedSlot-copied into out+8,
// and the temporary triple is released (LookupPairSlotRelease).  The failure
// path (and the null-pair path) rolls the cursor back 16 -- the null-pair path
// skipping that roll-back, exactly as the original branches -- and zeroes
// out+0 / out+4 plus InitSharedSlot of out+8.
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// KoreGlobalGetByIntPair / KoreAppendString / KoreBuiltinStringOp /
// KoreFunctionRefBuild / RefSharedSlot / InterlockedIncrement /
// LookupPairSlotRelease / InitSharedSlot, the __security_cookie prologue and
// the .rdata "Create"-style strings the callers push).
// IDA renamed sub_1_64DEA0 -> KoreLookupFunctionRef.
F3LuaFuncRef *KoreLookupFunctionRef(int *thisPair, F3LuaFuncRef *out,
                                    const char *name, const char *key)
{
    int *table = (int *)thisPair[0];
    if (table != NULL)
    {
        int   buffer = table[0];                     // the module / VM core
        int  *vm     = (int *)buffer;
        int   cursor = vm[7];                        // the value-stack cursor
        int  *cell   = (int *)cursor;                // the fetch lands AT the cursor
        (void)KoreGlobalGetByIntPair(buffer, vm[0] + 0xCC, table[1], cell);
        vm[7] = cursor + 8;

        int value = cell[0];                         // the fetched {value, tag} pair
        int tag   = cell[1];

        if (name != NULL)
            (void)KoreAppendString(buffer, name, (int)strlen(name));   // sub_407070
        else
        {
            cell[2] = 0;                             // the tag word only (sub_64DF0C)
            vm[7] = cursor + 16;
        }

        int  *nameCell = (int *)vm[7];               // cursor + 8 on both lanes
        __int64 result = KoreBuiltinStringOp(buffer, value, tag,
                                             nameCell[0], nameCell[1]);   // sub_5E4EE0
        vm[7] -= 8;
        int  *newCell = (int *)vm[7];
        newCell[0] = (int)result;
        newCell[1] = (int)(result >> 32);            // the original stores edx (the result's type word)
        vm[7] = (int)newCell + 8;

        if ((unsigned int)newCell >= (unsigned int)vm[8]
            && (newCell[1] == 9 || newCell[1] == 10))
        {
            F3LuaFuncRef temp;
            temp.obj  = 0;
            temp.ctrl = 0;
            temp.slot = 0;
            (void)KoreFunctionRefBuild(&temp, buffer, key);      // sub_64D700
            vm[7] -= 8;                        // the caller's roll-back after the callee

            out->obj  = temp.obj;
            out->ctrl = temp.ctrl;
            if (temp.ctrl != 0)
                InterlockedIncrement(temp.ctrl);
            (void)RefSharedSlot(&out->slot, &temp.slot);
            (void)LookupPairSlotRelease((int *)&temp);
            return out;
        }
        vm[7] -= 16;                             // the failed-lookup roll-back
    }
    // the null-pair lane reaches this tail without the roll-back, as in the
    // original (0x64DED9 branches straight past the sub_64DFBB cursor fix-up)
    out->obj  = 0;
    out->ctrl = 0;
    (void)InitSharedSlot(&out->slot);
    return out;
}

// Forward declarations -- the Save/Load table siblings (sub_67C3E0 / sub_67C490),
// the {value, ctrl} pair assemblers EngineLuaStoreGlobalName drives.  Both are
// implemented over the shared body below (the gettable event, KoreGettableEvent,
// sub_5E4E10, is reimplemented).
static void EngineLuaPermanentsSaveTable(DWORD *pair, DWORD *Size);
static void EngineLuaPermanentsLoadTable(DWORD *pair, DWORD *Size);

// sub_67C540 (0x67C540 - 0x67C6DC) -- hash a name and store it in the
// module's global table over a reserved value-array slot.  thiscall (the
// {value, ctrl} pair in ECX); 2643 callers; VM-internal.  [NOT byte-
// identical] placement-dependent (relative E8 calls into the VM-internal
// Save/Load siblings + KoreReleaseLookupPair + InterlockedDecrement + the
// __security_check_cookie prologue) and refs the high-VA .rdata strings.
//
// The original (0x67C540) gates on the byte at (pair[0]+12) != 0, runs the
// Save sibling (sub_67C3E0 -- the "PermanentsSaveTable" pair assembler over
// the module value stack) into the local {value, ctrl} save-pair, and -- when
// the value is live -- merges the name string (sub_1A02230), releases the
// temp pair (sub_1A01320), hashes the merged string (seed 0x811C9DC5, the
// FNV-ish edi = byte ^ (16777619 * edi) loop), fetches the {value, tag} pair
// over the module global table (sub_5DF650), writes the {hash, 2} cell over
// the cursor, snapshots the tag cell, runs the slot-write (sub_5E9150), rolls
// the cursor back, and runs the Load sibling (sub_67C490 -- the
// "PermanentsLoadTable" pair assembler); when the Load pair is live, the
// same cell is re-stamped and the slot-write re-run.  The addend (the Save
// sibling's ctrl block) is released in the epilogue (at zero: the release
// callback + LHFree) and the worker refcount is decremented (sub_1A01320).
//
// This build implements the flag check and the addend-release epilogue
// faithfully; the Save/Load siblings and every name-merge / hash / pair-fetch
// / slot-write helper are VM-internal and remain documented no-op stubs, so
// in this build the pair always fails ({0, 0}) and the epilogue is skipped.
static void EngineLuaStoreGlobalName(DWORD *pair, DWORD *Size, const char *Source)
{
    (void)Source;   // the name -- consumed by the documented merge stub below
    if (*(BYTE *)(pair[0] + 12) != 0)
    {
        // the Save sibling (sub_67C3E0): the {value, ctrl} pair assembler for
        // the name save.
        //
        // The Save sibling is implemented (the shared EngineLuaPermanentsTablePair
        // body below): with the configured name slot unset (g_dword_1DBE284 == 0)
        // it interns the empty-string fallback and runs the gettable event over
        // it.  The name-merge / hash / pair-fetch / cell write below is still
        // never reached in this build unless that lookup goes live.  See the
        // comment block above for the original's data flow.
        DWORD savePair[2] = { 0, 0 };
        EngineLuaPermanentsSaveTable(savePair, Size);

        // the addend epilogue -- REAL
        DWORD addend = savePair[1];
        if (addend != 0)
        {
            DWORD r = InterlockedDecrement((volatile LONG *)addend);
            if (r == 0)
            {
                DWORD *b = (DWORD *)addend;
                ((void (*)(DWORD))b[1])(b[2]);
                LHFree(b);
            }
        }
    }
    return;
}

// ---- the Permanents pair assemblers (sub_67C3E0 / sub_67C490): the two
// byte-shape clones differ only in the configured name slot (g_dword_1DBE284 /
// g_dword_1DBE288) and the ctrl-block name, so they collapse into one shared
// body (the EngineLuaRegisterWorldBuiltin precedent).
static char **g_dword_1DBE284 = 0;   // 0x1DBE284: the configured PermanentsSaveTable name (char **)
static char **g_dword_1DBE288 = 0;   // 0x1DBE288: the configured PermanentsLoadTable name (char **)

// The shared Permanents pair-assembly body.  Name source: when the configured
// slot is set and its char* is the EMPTY string, push the nil cell (the
// original zeroes only the tag word) and advance the cursor 8; otherwise
// (slot unset, or a non-empty name) intern the name -- the empty string at
// 0x1BD44D7 ("Str1") when the slot is unset -- via KoreAppendString.  Then
// resolve the cell through the gettable event (KoreGettableEvent) over the
// buffer's +0x30/+0x34 container pair, stamp the {value, tag} qword back over
// the cell, and assemble the {value, ctrl} pair via KoreBuiltinValueCtrlBlock.
// The sibling's original duplicates the ctrl block's own base/tag check inline
// (the fail path rolls the cursor back 8 and zeroes the pair); the single
// KoreBuiltinValueCtrlBlock call is the equivalent.  cdecl; VM-internal.
static void EngineLuaPermanentsTablePair(DWORD *pair, DWORD *size, char **nameSlot, const char *blockName)
{
    int    *buf = (int *)size;
    int    *cell;
    int     cursor;
    __int64 q;

    if (nameSlot != NULL && (*nameSlot)[0] == 0)
    {
        cursor = buf[7];
        buf[7] = cursor + 8;
        ((int *)cursor)[1] = 0;                   // the nil cell -- only the tag word is zeroed
    }
    else
    {
        const char *name = (nameSlot != NULL) ? *nameSlot : "";   // "" = Str1 (0x1BD44D7)
        (void)KoreAppendString((int)(size_t)size, name, (int)strlen(name));
    }

    cursor = buf[7];
    cell = (int *)(cursor - 8);
    q = KoreGettableEvent((int)(size_t)size, buf[12], buf[13], cursor - 8);
    cell[0] = (int)q;
    cell[1] = (int)(q >> 32);

    (void)KoreBuiltinValueCtrlBlock(size, blockName, pair,
                                    (DWORD)(buf[7] - 8), (DWORD)((int *)buf[7])[-1]);
}

// sub_67C3E0 (0x67C3E0 - 0x67C48B) -- EngineLuaPermanentsSaveTable: the
// "PermanentsSaveTable" table pair assembler (the sibling of sub_67C490).
// cdecl, two stack args (the pair, the Size/buffer).  VM-internal.
// [NOT byte-identical] placement-dependent (the relative E8 calls) -- see the
// shared body above.
static void EngineLuaPermanentsSaveTable(DWORD *pair, DWORD *Size)
{
    EngineLuaPermanentsTablePair(pair, Size, g_dword_1DBE284, "PermanentsSaveTable");
}

// sub_67C490 (0x67C490 - 0x67C517) -- EngineLuaPermanentsLoadTable: the
// "PermanentsLoadTable" table pair assembler (the sibling of sub_67C3E0).
// cdecl, two stack args (the pair, the Size/buffer).  VM-internal.
// [NOT byte-identical] placement-dependent -- see the shared body above.
static void EngineLuaPermanentsLoadTable(DWORD *pair, DWORD *Size)
{
    EngineLuaPermanentsTablePair(pair, Size, g_dword_1DBE288, "PermanentsLoadTable");
}
// sub_408200 (0x408200) -- pull the Nth Lua number argument off a VM stack.
// Implemented above as KoreGetNumberArg (the earlier 0.0f stub replaced).
// sub_4072D0 (0x4072D0 - 0x40736E) -- pull the Nth Lua argument (a value-slot
// pointer) off a VM stack.  3323 callers; VM-internal.  Positive idx counts
// from the frame base (arg 1 at the vmcore + 32 cell); negative idx from the
// top; the -10000 / -10001 / -10002 specials address the VM buffer's +0xCC
// cell, the callee function slot's type word staged at vmcore + 56/+60 as
// {type, 5} and aliased as a cell at vmcore + 56, and the vmcore + 48 cell
// respectively; any other -1000x value indexes the callee function object's
// payload (fn - 8*idx - 80012).  Returns 0 when the slot is absent or carries
// a tag neither 7 (table: data+16) nor 2 (string: data+0).  [NOT byte-
// identical] placement-dependent (the epilogue is a tag-dispatching tail of
// jumps rather than a straight-line body).
static void *KoreGetArgSlot(int vmcore, int idx)
{
    int *vm = (int *)vmcore;
    int *v2;
    if (idx <= -10000)
    {
        if (idx == -10000)
        {
            v2 = (int *)(*(int *)vmcore + 204);
        }
        else if (idx == -10002)
        {
            v2 = vm + 12;
        }
        else if (idx == -10001)
        {
            int base = vm[8];
            vm[14] = *(int *)(*(int *)(base - 8) + 4);
            vm[15] = 5;
            v2 = vm + 14;
        }
        else
        {
            int base = vm[8];
            v2 = (int *)(*(int *)(base - 8) - 8 * idx - 80012);
        }
    }
    else if (idx < 0)
    {
        int cell = vm[7] + 8 * idx;
        if ((unsigned int)cell < (unsigned int)vm[8])
            return 0;
        v2 = (int *)cell;
    }
    else if (idx > 0)
    {
        int cell = vm[8] + 8 * idx - 8;
        if ((unsigned int)cell >= (unsigned int)vm[7])
            return 0;
        v2 = (int *)cell;
    }
    else
    {
        return 0;
    }
    int tag = v2[1];
    if (tag == 7)
        return (void *)(int)(v2[0] + 16);
    if (tag != 2)
        return 0;
    return (void *)(int)v2[0];
}
// sub_407370 (0x407370 - 0x40742B) -- pull the Nth Lua string argument off
// a VM stack (raw byte pointer via KoreFormatValue).  cdecl, two stack args
// (the VM core, the index).  Computes the value-slot cell exactly like
// KoreGetArgSlot (sub_4072D0, implemented just above) -- positive idx counts
// from the frame base (arg 1 at the vmcore + 32 cell), negative idx from the
// top; the -10000 / -10001 / -10002 specials address the VM buffer's +0xCC
// cell, the callee function slot's type word staged at vmcore + 56/+60 as
// {type, 5} and aliased as a cell at vmcore + 56, and the vmcore + 48 cell
// respectively; any other -1000x value indexes the callee function object's
// payload (fn - 8*idx - 80012); out-of-range slots yield 0.  The cell is
// then handed to KoreFormatValue (sub_5EF090), which formats a float (tag 3)
// slot with "%0.14g" and interns it and returns the interned string's byte
// pointer, and for a string slot (tag 2) / other tags returns 0.
//  [NOT byte-identical] placement-dependent (the E8 calls to KoreFormatValue
//  and the tag-dispatching tail are not straight-line code).
static const char *KoreGetArgStringBytes(int vm, int idx)
{
    int *vmv = (int *)vm;
    if (idx <= -10000)
    {
        if (idx == -10000)
        {
            return (const char *)KoreFormatValue(vm, *(int *)vmv + 204, 0);
        }
        else if (idx == -10002)
        {
            return (const char *)KoreFormatValue(vm, (int)(vmv + 12), 0);
        }
        else
        {
            int base = vmv[8];
            if (idx == -10001)
            {
                vmv[14] = *(int *)(*(int *)(base - 8) + 4);
                vmv[15] = 5;
                return (const char *)KoreFormatValue(vm, (int)(vmv + 14), 0);
            }
            return (const char *)KoreFormatValue(vm, *(int *)(base - 8) - 8 * idx - 80012, 0);
        }
    }
    else
    {
        if (idx < 0)
        {
            int cell = vmv[7] + 8 * idx;
            if ((unsigned int)cell >= (unsigned int)vmv[8])
                return (const char *)KoreFormatValue(vm, cell, 0);
        }
        else if (idx > 0)
        {
            int cell = vmv[8] + 8 * idx - 8;
            if ((unsigned int)cell < (unsigned int)vmv[7])
                return (const char *)KoreFormatValue(vm, cell, 0);
        }
        return 0;
    }
}
// <KoreSlotToValue>  (0x62AF90 - 0x62AF93) -- convert a VM value slot to its
// scalar value.  thiscall (the slot in ECX); returns the slot unchanged.  229
// callers; VM-internal.  Byte-identical: __declspec(naked) inline asm of the
// original's exact 3 bytes (mov eax, ecx; retn) -- no calls, no jumps, no
// data refs, so the bytes match at any placement.
static int __declspec(naked) KoreSlotToValue(int obj)
{
    (void)obj;
    __asm
    {
        mov     eax, ecx
        ret
    }
}
// The thiscall dispatch (the slot in ECX) used at the direct call sites below.
typedef int (__thiscall *KoreSlotToValueFn)(int);
// <KoreSlotToInt>  (0x62AFF0 - 0x62AFF3) -- convert a VM value slot to its
// int value.  thiscall (the slot in ECX); returns the slot unchanged.  3
// callers; VM-internal.  Byte-identical: __declspec(naked) inline asm of the
// original's exact 3 bytes (mov eax, ecx; retn) -- no calls, no jumps, no
// data refs, so the bytes match at any placement.
static int __declspec(naked) KoreSlotToInt(int obj)
{
    (void)obj;
    __asm
    {
        mov     eax, ecx
        ret
    }
}
// The thiscall dispatch (the slot in ECX) used at the direct call site below.
typedef int (__thiscall *KoreSlotToIntFn)(int);
// sub_18982A0 (0x18982A0 - 0x18982B8) -- push a C string onto a VM value
// stack: the 24-byte thiscall (the scratch slot in ECX, SrcBuf on the stack,
// retn 4).  254 callers; VM-internal.  *this = hash(F3WString(SrcBuf));
// the string's own heap buffer is freed before the hash is stored.  The body
// is the sub_180B300 idiom: build the 36-byte F3WString from SrcBuf (F3WStringFromAnsi),
// hash it (sub_18A9880 -> GetWideStringHash), LHFree the heap buffer when the
// string is heap-allocated (cap >= 8), and return the hash; the caller then
// stores the hash into the scratch slot.  [NOT byte-identical] placement-dependent
// (relative E8 calls to the F3WStringFromAnsi / GetWideStringHash / LHFree
// callees).
static DWORD *KorePushString(DWORD *obj, const char *s)
{
    F3WString temp;
    F3WStringFromAnsi(&temp, s);                       // sub_4358A0
    int hash = GetWideStringHash(&temp);               // sub_18A9880
    if (temp.cap >= 8)                                 // the "if (cap >= 8) LHFree" idiom
        LHFree((void *)temp.u.ptr);
    *obj = (DWORD)hash;
    return obj;
}
// ============================================================
//  The worker command channel machinery (the dword_20B6BB8 ring buffers)
// ============================================================
//
//  A worker command channel is the object the 4 dword_20B6BB8 slots point at:
//  a single-producer / single-consumer ring buffer that carries the VM's
//  worker commands (the opcode 2..26 family emitted by the sub_19D06xx /
//  sub_19D0Cxx / sub_19D0Exx / sub_19D10xx emitters) across to the executor
//  sub_19D63F0 (the 25-case switch at 0x19D655D).  The field offsets used
//  below:
//
//    +0x04  the ring base pointer
//    +0x08  the ring capacity (bytes)
//    +0x14  the progress callback (called every +0x18 seconds of engine time)
//    +0x18  the progress callback interval (float, seconds)
//    +0x30  the producer write cursor (offset into the ring)
//    +0x34  the published read cursor (offset into the ring)
//    +0x38  the per-command record cursor (set by the emitters)
//    +0x3C  the per-command "command word" pointer (set by the emitters)
//    +0x44  the commit limit (the ring high-water the consumer must clear)
//    +0x4C  the consumer-side record cursor
//    +0x50  the consumer's mark cursor
//    +0x54  the consumer-side commit limit
//    +0x58  the embedded CRITICAL_SECTION guarding the cursor publish
//    +0x70  (112) the owning thread id (the WorkerWaitAndFlush / WorkerCommit walk)
//    +0x88  the 64-bit QPC counter of the allocator's wrap wait
//    +0x90  the 64-bit QPC counter of the cursor publish
//    +0x98  the "spinning / waiting" flag byte

//  WorkerChannelSync  (sub_19BFD20, 0x19BFD20 - 0x19BFDCA, 171 B)  -- the
//  worker command channel's cursor publish (usercall: the channel object in
//  ESI, no stack arguments).
//
//  void WorkerChannelSync(int channel)
//
//  Takes a QPC timestamp, enters the channel's embedded +0x58 critical
//  section, takes a second timestamp and accumulates the span into the +0x90
//  64-bit counter, then publishes the producer side to the consumer:
//  ch[+0x4C] = ch[+0x38] (the record cursor), ch[+0x34] = ch[+0x50] (the read
//  cursor from the consumer's mark) and ch[+0x54] = ch[+0x44] (the commit
//  limit).  When the consumer's +0x50 mark has fallen behind the producer's
//  +0x30 write cursor -- or runs past the +0x44 commit limit -- the +0x44 limit
//  is snapped to the +0x08 ring capacity; and when the +0x38 record cursor
//  equals the just-published +0x54 value the +0x4C cursor is reset to 0.
//  The publish is the only place the allocator's spin waits make progress.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  QueryPerformanceCounter / Enter+LeaveCriticalSection plus the
//  __security_cookie check) and the +0x58 embedded critical section.
//  IDA: sub_19BFD20 -> WorkerChannelSync.
static void WorkerChannelSync(int channel)
{
    char  *ch = (char *)channel;
    LARGE_INTEGER t0;
    LARGE_INTEGER t1;

    t0.QuadPart = 0;
    QueryPerformanceCounter(&t0);
    EnterCriticalSection((CRITICAL_SECTION *)(ch + 0x58));

    t1.QuadPart = 0;
    QueryPerformanceCounter(&t1);
    *(LONGLONG *)(ch + 0x90) += t1.QuadPart - t0.QuadPart;   // the +144/+148 span

    int recordCursor = *(int *)(ch + 0x38);      // +56: the producer record cursor
    int commitLimit  = *(int *)(ch + 0x44);      // +68: the producer commit limit
    int consumeMark  = *(int *)(ch + 0x50);      // +80: the consumer's mark cursor
    int behind       = (consumeMark < *(int *)(ch + 0x30));   // vs the +48 write cursor

    *(int *)(ch + 0x4C) = recordCursor;          // +76
    *(int *)(ch + 0x34) = consumeMark;           // +52: the published read cursor
    *(int *)(ch + 0x54) = commitLimit;           // +84

    if (behind || consumeMark > commitLimit)
        *(int *)(ch + 0x44) = *(int *)(ch + 0x08);   // snap the limit to the capacity

    if (recordCursor == *(int *)(ch + 0x54))
        *(int *)(ch + 0x4C) = 0;

    LeaveCriticalSection((CRITICAL_SECTION *)(ch + 0x58));
}

//  WorkerChannelAlloc  (sub_19C0020, 0x19C0020 - 0x19C01DC, 447 B)  -- the
//  worker command channel's ring-buffer slot allocator (userpurge: the channel
//  object in EAX, the alignment in ECX, the size on the stack; `retn 4`).
//
//  void *WorkerChannelAlloc(int channel, int alignment, int size)
//
//  Reserves `size` bytes, aligned up to `alignment`, out of the channel's +0x04
//  ring (the +0x08 capacity), advancing the +0x30 write cursor and returning
//  the reserved pointer.  Every emitter in the sub_19D06xx..sub_19D11xx family
//  builds its command word-by-word through this (the 4-byte opcode / argument
//  slots, the 16-byte vector slot, the WorkerChannelWriteString string slot).
//
//  Two spin waits keep the producer from running past the consumer:
//    - when the reservation would not fit in the ring the ring is wrapped: the
//      +0x68 commit limit takes the current write cursor and the +0x30 write
//      cursor resets to 0 -- but only after spinning until the consumer has
//      drained the ring (the +0x30 write cursor catches up with the +0x34 read
//      cursor); the QPC span of that wait goes into the +0x88 64-bit counter;
//    - when the reservation would straddle the +0x34 read cursor it spins until
//      the read cursor has moved clear, then adds the raw QPC value into the
//      +0x88 counter.
//  Both spins raise the +0x98 waiting flag around Sleep(0) +
//  WorkerChannelSync and call the +0x14 progress callback every +0x18 seconds
//  of engine time (the loading-screen tick).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the
//  WorkerChannelSync / GetEngineTime / QueryPerformanceCounter / Sleep
//  callees) and the x87 fld/fsub/fcomip sequence for the callback interval.
//  IDA: sub_19C0020 -> WorkerChannelAlloc.
static void *WorkerChannelAlloc(int channel, int alignment, int size)
{
    char *ch    = (char *)channel;
    int   used  = *(int *)(ch + 0x30);        // +48: the producer write cursor
    int   pad   = 0;
    int   total = size;
    int   mis   = used & (alignment - 1);

    if (mis > 0)
    {
        pad   = alignment - mis;
        total = pad + size;
    }

    if (used + total >= *(int *)(ch + 0x08))          // +8: the ring capacity
    {
        pad = 0;
        if (used < *(int *)(ch + 0x44))               // +68: the commit limit
        {
            // Wrap the ring: spin until the consumer has drained it.
            LARGE_INTEGER t0;
            LARGE_INTEGER t1;
            t0.QuadPart = 0;
            QueryPerformanceCounter(&t0);
            WorkerChannelSync(channel);
            double last = GetEngineTime();
            while (used < *(int *)(ch + 0x34))        // the +52 read cursor
            {
                *(ch + 0x98) = 1;                     // +152: the waiting flag
                Sleep(0);
                WorkerChannelSync(channel);
                double now = GetEngineTime();
                void (*cb)(void) = *(void (**)(void))(ch + 0x14);
                if (cb != 0 && now - last > (double)*(float *)(ch + 0x18))
                {
                    cb();
                    last = now;
                }
                *(ch + 0x98) = 0;
            }
            t1.QuadPart = 0;
            QueryPerformanceCounter(&t1);
            *(LONGLONG *)(ch + 0x88) += t1.QuadPart - t0.QuadPart;

            total = size;
            *(int *)(ch + 0x44) = *(int *)(ch + 0x30);   // the limit takes the cursor
            used  = 0;
            *(int *)(ch + 0x30) = 0;
        }
    }

    // The straddle wait: do not write over the consumer's read cursor.
    {
        int read = *(int *)(ch + 0x34);              // +52
        if (read >= used && used + total > read)
        {
            LARGE_INTEGER t;
            WorkerChannelSync(channel);
            double last = GetEngineTime();
            while (*(int *)(ch + 0x34) >= used && used + total > *(int *)(ch + 0x34))
            {
                *(ch + 0x98) = 1;                    // +152: the waiting flag
                Sleep(0);
                WorkerChannelSync(channel);
                double now = GetEngineTime();
                void (*cb)(void) = *(void (**)(void))(ch + 0x14);
                if (cb != 0 && now - last > (double)*(float *)(ch + 0x18))
                {
                    cb();
                    last = now;
                }
                *(ch + 0x98) = 0;
            }
            t.QuadPart = 0;
            QueryPerformanceCounter(&t);
            *(LONGLONG *)(ch + 0x88) += t.QuadPart;
        }
    }

    used = *(int *)(ch + 0x30);
    {
        void *result = (void *)(*(int *)(ch + 0x04) + used + pad);   // +4: the ring base
        *(int *)(ch + 0x30) = used + total;
        return result;
    }
}

// 0x20B6BB8 - the 4-slot worker-slot table (each slot is the pointer to a
// worker command channel object; all -1/0 in this build -- the original's
// BSS-poison contents; the original is all-0xFF, reproduced here as 0 handles
// so the walk degrades to "no match").  Only the first 4 entries are walked
// (the original loop exits at index 4).
static DWORD g_dword_20B6BB8[4] = { 0, 0, 0, 0 };    // 0x20B6BB8

//  WorkerChannelPostRelease  (sub_19D0C00, 0x19D0C00 - 0x19D0C64, 100 B)  --
//  post the worker command 4 ("release table entry N") onto worker command
//  channel N (usercall: the entry index in EDI, the channel index on the
//  stack).  Only caller: CGuiMaybeReleaseStep's a2 > 0 path (sub_19E2430).
//
//  void WorkerChannelPostRelease(int index, int channel)
//
//  index == -1 is the "already released" sentinel (the same -1 the CGUI
//  deferred-release queue uses) and posts nothing.  Otherwise the command is
//  written word-by-word into the channel's ring buffer:
//    - ch[+0x38] (the record cursor) is stamped with the current write cursor;
//    - the first ring word is the opcode 4;
//    - ch[+0x3C] (the command word pointer) is the second ring word;
//    - the third ring word is the entry index;
//    - the command word (+0x3C) is stamped with the final write cursor and
//      ch[+0x38] is stamped again.
//  The channel executor's opcode-4 case (0x19D67DC) then runs exactly the same
//  step as CGuiMaybeReleaseStep's a2 <= 0 path: bail on -1 / out of range, else
//  dispatch vtable[0](dword_20B685C[index], 1) -- the deferred release of the
//  +0xE4 container-walk table entry.  It is the same emitter shape as the whole
//  sub_19D0620..sub_19D1150 family (opcode 5/6/7/9/10/11/13/14/15/16/19/21/23
//  plus the 25/26 material-parameter paths), differing only in the opcode
//  constant and the argument words.
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  WorkerChannelAlloc) and the absolute dword_20B6BB8 base at 0x20B6BB8; and
//  the channel handle is null-guarded -- this build never creates the channels
//  (g_dword_20B6BB8 is all zero, the original's BSS poison), so the original's
//  unconditional ch[+0x38] store would fault here.  The guard makes the post a
//  documented no-op on an un-created channel.
//  IDA: sub_19D0C00 -> WorkerChannelPostRelease.
void WorkerChannelPostRelease(int index, int channel)
{
    if (index == -1)
        return;

    char *ch = (char *)g_dword_20B6BB8[channel];
    if (ch == 0)
        return;                                    // no channel created in this build

    *(int *)(ch + 0x38) = *(int *)(ch + 0x30);     // stamp the record cursor

    int *opcode = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    if (opcode != 0)
        *opcode = 4;                               // the command opcode

    int **commandWord = (int **)(ch + 0x3C);
    *commandWord = (int *)WorkerChannelAlloc((int)ch, 4, 4);

    int *arg = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    if (arg != 0)
        *arg = index;                              // the table entry index

    **commandWord = *(int *)(ch + 0x30);           // stamp the command word
    *(int *)(ch + 0x38) = *(int *)(ch + 0x30);     // stamp the record cursor again
}

//  WorkerChannelPostStep  (sub_19D0CE0, 0x19D0CE0 - 0x19D0D4D, 109 B)  --
//  post the worker command 6 ("apply a worker step") onto worker command
//  channel `channel` (usercall in the original: the value word and the channel
//  index on the stack, the vt[2] dispatch object in EDI).  Sole caller:
//  WorkerStepDispatch's a3 > 0 path (sub_19E24E0).
//
//  int WorkerChannelPostStep(int value, int channel, DWORD object)
//
//  The emitter body is the direct sibling of WorkerChannelPostRelease above
//  (the opcode-4 emitter) and of the whole sub_19D06xx..sub_19D11xx family:
//    - ch[+0x38] (the record cursor) is stamped with the current write cursor;
//    - the first ring word is the opcode 6;
//    - ch[+0x3C] (the command-word pointer) is the second ring word;
//    - the third ring word is `value` (the caller's a1 -- the worker index the
//      executor's opcode-6 case hands to WorkerStepApply);
//    - the vt[2] thiscall dispatch runs on `object` (this = object, the single
//      argument = the channel object) -- the emitter's inline half, run before
//      the closing stamps;
//    - the command word (+0x3C) is stamped with the final write cursor and
//      ch[+0x38] is stamped again, leaving the command-word pointer in EAX
//      (the return value WorkerStepDispatch hands back to its caller).
//  The channel executor's opcode-6 case (0x19D6A50) reads the ring words back
//  and calls WorkerStepApply (sub_19D5C50) with them.
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  WorkerChannelAlloc / the vt[2] dispatch) and the absolute dword_20B6BB8 base
//  at 0x20B6BB8; and the channel handle is null-guarded -- this build never
//  creates the channels (g_dword_20B6BB8 is all zero, the original's BSS
//  poison), so the original's unconditional ch[+0x38] store would fault here.
//  The guard makes the post a documented no-op on an un-created channel (the
//  same degradation WorkerChannelPostRelease documents).
//  IDA: sub_19D0CE0 -> WorkerChannelPostStep.
int WorkerChannelPostStep(int value, int channel, DWORD object)
{
    char *ch = (char *)g_dword_20B6BB8[channel];
    if (ch == 0)
        return 0;                                    // no channel created in this build

    *(int *)(ch + 0x38) = *(int *)(ch + 0x30);       // stamp the record cursor

    int *opcode = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    if (opcode != 0)
        *opcode = 6;                                 // the command opcode

    int **commandWord = (int **)(ch + 0x3C);
    *commandWord = (int *)WorkerChannelAlloc((int)ch, 4, 4);

    int *arg = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    if (arg != 0)
        *arg = value;                                // the command word's payload

    // The emitter's inline half: object->vt[2](object, channel).
    (*(void (__thiscall **)(DWORD, char *))(*(DWORD *)object + 8))(object, ch);

    int *result = *commandWord;                      // read it back after the dispatch
    *result = *(int *)(ch + 0x30);                   // stamp the command word
    *(int *)(ch + 0x38) = *(int *)(ch + 0x30);       // stamp the record cursor again
    return (int)result;
}

// 0x20B681C / 0x20B6820: the worker-step table pair -- the two cells the
// SetSharedSlot(0x20B681C, ..., -1) block (sub_1A4E930) publishes, the same
// base/end shape as g_unk_20B685C / g_unk_20B6860 above.  The element count is
// (end - begin) / 4; both are zero here (BSS), so WorkerStepApply's walk is
// empty in this build.
static int *g_dword_20B681C = 0;     // 0x20B681C: the worker-step table base
static int *g_dword_20B6820 = 0;     // 0x20B6820: the worker-step table end

// sub_1959690  (0x1959690 - 0x1959778)  -- the worker-step owner's follow-up
// (usercall in the original: ECX = the owner sub-object -- the step element's
// +0x14 owner + 0x51C -- the step element on the stack): the sub_194CB40
// release gate, the element +0x3C / the owner +0xB8/+0xB9 byte compares, the
// owner +0x1C44 read, the +0xB0 word flag set (bit 1 vs bit 2 on the +0x2D0
// compare) and the sub_1957C30 / sub_1A13310 / sub_19590C0 tail.
// [remaining stub] the deep chain (sub_194CB40 / sub_1957F50 / sub_1957C30 /
// sub_1A13310 / sub_19590C0) is not implemented in this build.
static int sub_1959690(int owner, int element)
{ (void)owner; (void)element; return 0; }
// ============================================================
//  The owner tracking-deque family (the sub_4D91xx / sub_4DCA80 / sub_4DD1xx /
//  sub_4DA1xx chain behind WorkerOwnerTrackElement): the paged pointer
//  container the step owner's +0xB4 / +0xD4 members are -- a map array of
//  16-byte blocks (four pointer slots each) at +0x10, the map size at +0x14,
//  the back-filling cursor at +0x18 and the pushed count at +0x1C (the +0x00
//  word is the pair base the iterators expose).  The "deque<T> too long"
//  throw (sub_1_4DB590) marks the MSVC std::deque lineage.  All static: the
//  only consumer in this build is WorkerOwnerTrackElement (the sibling
//  remover sub_1_1A1CBF0 -- a [remaining stub] -- shares DequeFindIn).
// ============================================================

//  ThrowDequeTooLong  (sub_1_4DB590, 0x4DB5A0 - 0x4DB629)  -- the map grow's
//  length_error throw ("deque<T> too long").  noreturn in the original.
//  [NOT byte-identical] placement-dependent (the F3AStringAssign /
//  AStringAssignRange / std::_Throw chain + the high-VA vftable slots);
//  emulated with the module's plain-throw pattern.
static void ThrowDequeTooLong()
{
    throw 1;   // the original throws std::length_error("deque<T> too long")
}

//  DequeGrowMap  (sub_1_4DA1B0, 0x4DA1C0 - 0x4DA34D)  -- grow the map array:
//  the 0xFFFFFFF size guard (ThrowDequeTooLong), the max(size / 2, 8) growth
//  delta (clamped to 1 when size would overflow the 0xFFFFFFF bound), the
//  fresh (size + delta) entry buffer through the bad_alloc-checked allocator
//  (sub_1_4DCD50 -- the usercall twin of AudioBankVecAlloc, 0x4330B0, so the
//  allocation routes through it), the [cursorNode, size) preserve copy, the
//  wrapped-region re-placement (the cursorNode > delta split copy + the gap
//  zero-fill, else the tail copy + the delta / cursorNode zero-fills), the
//  old-buffer free (the dword_2075AE4 slot-4 dispatch = LHFree) and the size
//  / map re-bind.  The cursor word (+0x18) is not touched.
//  [NOT byte-identical] placement-dependent (the _memmove_s / rep stosd /
//  LHAlloc / heap-free-dispatch calls).
static void DequeGrowMap(int *list)
{
    if ((unsigned int)(0xFFFFFFFu - (unsigned int)list[5]) < 1u)
        ThrowDequeTooLong();
    unsigned int growth = (unsigned int)list[5] >> 1;
    if (growth < 8u)
        growth = 8u;
    unsigned int delta = 1u;
    if ((unsigned int)list[5] <= 0xFFFFFFFu - growth)
        delta = growth;
    unsigned int cursorNode = (unsigned int)list[6] >> 2;   // the write node index
    char *newMap = (char *)AudioBankVecAlloc((unsigned int)list[5] + delta);
    int *oldMap = (int *)list[4];
    int count = (int)list[5] - (int)cursorNode;             // the preserved span
    if (count != 0)
        memmove_s(newMap + 4 * cursorNode, 4u * (unsigned int)count,
                  oldMap + cursorNode, 4u * (unsigned int)count);
    if (cursorNode > delta) {
        // the wrapped region straddles the delta boundary: old[0, delta) goes
        // to the new tail, old[delta, cursorNode) to the new head, and the
        // [cursorNode - delta, cursorNode) gap is zero-filled.
        memmove_s(newMap + 4u * (unsigned int)list[5], 4u * delta, oldMap, 4u * delta);
        unsigned int head = cursorNode - delta;
        memmove_s(newMap, 4u * head, oldMap + delta, 4u * head);
        memset(newMap + 4u * head, 0, 4u * delta);
    } else {
        memmove_s(newMap + 4u * (unsigned int)list[5], 4u * cursorNode, oldMap, 4u * cursorNode);
        if (delta != cursorNode)
            memset(newMap + 4u * (unsigned int)list[5] + 4u * cursorNode, 0,
                   4u * (delta - cursorNode));
        if (cursorNode != 0)
            memset(newMap, 0, 4u * cursorNode);
    }
    if (oldMap != 0)
        LHFree(oldMap);          // the original: the dword_2075AE4 slot-4 free dispatch
    list[5] = (int)((unsigned int)list[5] + delta);
    list[4] = (int)newMap;
}

//  DequeElemAt  (sub_1_4DD7F0, 0x4DD800 - 0x4DD883)  -- the pair dereference:
//  {X, index} -> the slot pointer.  Y = X[0]; the index must be < Y[6] + Y[7]
//  (F3InvalidParam otherwise); the node index wraps by Y[5] once it reaches
//  it; the result is Y[4][nodeIdx] + 4 * (index & 3).  The null-X path reads
//  the low-memory dwords at 0x1C / 0x18 / 0x14 / 0x10 exactly as the
//  original's null-iterator guards do (the original re-derives Y = X[0],
//  null-guarded, for each check; the reloads are side-effect-free, so one
//  value suffices here).
//  [NOT byte-identical] placement-dependent (the F3InvalidParam no-ops +
//  the low-memory reads).
static int *DequeElemAt(int *pair)
{
    unsigned int idx = (unsigned int)pair[1];
    unsigned int off = idx & 3u;
    unsigned int nodeIdx = idx >> 2;
    int *X = (int *)pair[0];
    if (X == 0)
        F3InvalidParam();                       // __invalid_parameter_noinfo
    int *Y = (X != 0) ? *(int **)X : 0;
    unsigned int y6 = (Y != 0) ? (unsigned int)Y[6] : *(unsigned int *)0x18;
    unsigned int y7 = (Y != 0) ? (unsigned int)Y[7] : *(unsigned int *)0x1C;
    if (idx >= y6 + y7)
        F3InvalidParam();
    unsigned int y5 = (Y != 0) ? (unsigned int)Y[5] : *(unsigned int *)0x14;
    if (y5 <= nodeIdx)
        nodeIdx -= y5;
    int *arr = (X != 0) ? (int *)Y[4] : *(int **)0x10;
    return (int *)((char *)arr[nodeIdx] + 4u * off);   // the block ptr + 4 * (index & 3)
}

//  DequeFindScan  (sub_1_4DD1A0, 0x4DD1B0 - 0x4DD1DF)  -- the scan: advance
//  start over [start, end) until *DequeElemAt({base, start}) == *keyPtr, then
//  write {base, start} into out.  The a5 argument is dead (the original
//  passes it through unread).
//  [NOT byte-identical] placement-dependent (the E8 call to DequeElemAt).
static int *DequeFindScan(int *out, int *keyPtr, int base, int start,
                          int dead, int end)
{
    (void)dead;
    while (start != end)
    {
        int pair[2];
        pair[0] = base;
        pair[1] = start;
        if (*DequeElemAt(pair) == *keyPtr)
            break;
        ++start;
    }
    out[0] = base;
    out[1] = start;
    return out;
}

//  DequeFindIn  (sub_1_4DCA80, 0x4DCA90 - 0x4DCAF2)  -- the range find: the
//  scan base is [start] (the original dereferences the b word), the scan runs
//  over [start, end) through DequeFindScan until *slot == *keyPtr (the hidden
//  EDI key register in the original), then the b == scan-base check
//  (F3InvalidParam otherwise) and the {b, foundIndex} publish.  b2 is dead
//  (it feeds the scan's unused a5 slot; the original still reads through it,
//  [0] when b2 = 0).
//  [NOT byte-identical] placement-dependent (the E8 calls + the
//  F3InvalidParam no-op + the low-memory reads).
static int *DequeFindIn(int *out, int *keyPtr, int b, int start,
                        int b2, int end)
{
    int *t = (b2 != 0) ? *(int **)b2 : 0;
    int dead = *t;                          // the original's unused a5 (reads [0] when b2 = 0)
    int scanBase = *(int *)(size_t)start;   // [start] -- the original's a3[0]
    int scanOut[2];
    DequeFindScan(scanOut, keyPtr, scanBase, start, dead, end);
    if (b != scanOut[0])
        F3InvalidParam();
    out[0] = b;
    out[1] = scanOut[1];
    return out;
}

//  DequeEndPair  (sub_1_4D9130, 0x4D9140 - 0x4D916B)  -- the end pair:
//  out = {list[0], list[6] + list[7]} (the F3InvalidParam wrap guard; the
//  original's pre-zero of out[0] is overwritten below, as there).
//  [NOT byte-identical] placement-dependent (the F3InvalidParam call).
static int *DequeEndPair(int *out, int *list)
{
    unsigned int c6 = (unsigned int)list[6];
    unsigned int endVal = c6 + (unsigned int)list[7];
    out[0] = 0;
    if (c6 > endVal)
        F3InvalidParam();
    out[1] = (int)endVal;
    out[0] = list[0];
    return out;
}

//  DequeCurPair  (sub_1_4D9100, 0x4D9110 - 0x4D913B)  -- the cursor pair:
//  out = {list[0], list[6]} (the same F3InvalidParam wrap guard).
//  [NOT byte-identical] placement-dependent (the F3InvalidParam call).
static int *DequeCurPair(int *out, int *list)
{
    unsigned int c6 = (unsigned int)list[6];
    unsigned int endVal = c6 + (unsigned int)list[7];
    out[0] = 0;
    if (c6 > endVal)
        F3InvalidParam();
    out[1] = (int)c6;
    out[0] = list[0];
    return out;
}

//  DequePush  (sub_1_4D91E0, 0x4D91F0 - 0x4D925E)  -- push *valuePtr: the map
//  grow when the cursor sits on a node boundary and the map is short
//  ((cursor & 3) == 0 && size <= (count + 4) / 4), then the back-filling slot
//  write -- a zero cursor means "4 * map size" -- allocating the missing
//  16-byte block through LHAlloc, storing *valuePtr into the slot (skipped
//  when the slot pointer itself is null), the count bump and the cursor
//  publish.  Returns the slot pointer.
//  [NOT byte-identical] placement-dependent (the E8 calls to DequeGrowMap /
//  LHAlloc).
static int *DequePush(int *list, int *valuePtr)
{
    if (((unsigned int)list[6] & 3u) == 0u &&
        (unsigned int)list[5] <= ((unsigned int)list[7] + 4u) >> 2)
        DequeGrowMap(list);

    unsigned int cursor = (unsigned int)list[6];
    if (cursor == 0u)
        cursor = 4u * (unsigned int)list[5];
    unsigned int pos = cursor - 1u;
    unsigned int nodeIdx = pos >> 2;
    int **map = (int **)list[4];
    if (map[nodeIdx] == 0)
        map[nodeIdx] = (int *)LHAlloc(16);
    int *slot = map[nodeIdx] + (pos & 3u);
    if (slot != 0)
        *slot = *valuePtr;
    list[7] = (int)((unsigned int)list[7] + 1u);
    list[6] = (int)pos;
    return slot;
}

//  WorkerOwnerTrackElement  (sub_1A1BFD0, 0x1A1BFD0 - 0x1A1C0C1, 241 B)  --
//  the worker-step owner's second follow-up (stdcall retn 8: a1 = the owner
//  sub-object -- the step element's +0x14 owner + 0x52C -- a2 = the step
//  element): registers the element in the owner's tracking deque when it is
//  not already tracked.
//
//  The type gate on element[+4]: 8 / 9 -> the +0xB4 deque, but only when the
//  element[+0x297] flag byte is set; 2..5 / 34 -> the +0xD4 deque; anything
//  else exits.  element[+8] bit 18 (0x40000) set -> exit.
//
//  The find / push: the 8/9 path builds the end pair {list[0], list[6] +
//  list[7]} and the cursor pair {list[0], list[6]} in two distinct stack
//  slots and scans [cursor, end) for the element; the 2..5/34 path builds
//  both pairs into one slot (the cursor pair overwrites the end pair), so
//  its scan range [cursor, cursor] is empty and the push fires whenever the
//  count word is 0.  Both paths then re-read the end pair, run the found
//  base == end base guard (F3InvalidParam) and push the element (DequePush)
//  when the found index equals the end index (not found).
//
//  [NOT byte-identical] placement-dependent (the E8 calls through the deque
//  chain + the F3InvalidParam no-ops + the stack-cookie prologue).
//  IDA: sub_1A1BFD0 -> WorkerOwnerTrackElement.
static void WorkerOwnerTrackElement(int owner, int element)
{
    int type = *(int *)(element + 4);
    if ((unsigned int)(type - 8) > 1u)
    {
        if (type < 2 || (type > 5 && type != 34))
            return;
    }
    else if (*(unsigned char *)((char *)(element) + 0x297) == 0)
        return;
    if (*(int *)(element + 8) & 0x40000)
        return;

    int *list = ((unsigned int)(type - 8) > 1u)
        ? (int *)(owner + 0xD4) : (int *)(owner + 0xB4);

    int pairSlot1[2];
    int pairSlot2[2];
    int *curPair, *endPair;
    if ((unsigned int)(type - 8) > 1u)
    {
        // the +0xD4 path: one shared slot -- the end pair, then the cursor
        // pair overwrites it (both end up {list[0], list[6]}).
        curPair = pairSlot1;
        endPair = pairSlot1;
        DequeEndPair(curPair, list);
        DequeCurPair(curPair, list);
    }
    else
    {
        // the +0xB4 path: two distinct slots.
        endPair = pairSlot2;
        DequeEndPair(endPair, list);
        curPair = pairSlot1;
        DequeCurPair(curPair, list);
    }

    int found[2];
    DequeFindIn(found, &element, curPair[0], curPair[1], endPair[0], endPair[1]);

    int endCheck[2];
    DequeEndPair(endCheck, list);
    if (found[0] == 0 || found[0] != endCheck[0])
        F3InvalidParam();
    if (found[1] == endCheck[1])
        DequePush(list, &element);
}

//  WorkerStepApply  (sub_19D5C50, 0x19D5C50 - 0x19D5CFA, 170 B)  -- run a
//  worker step inline against the worker-step table (usercall in the original:
//  EAX = the step object, ECX = the table index, the double on the stack).
//  2 callers: the channel executor's opcode-6 case (0x19D6C05, which reads the
//  posted command words back out of the ring) and WorkerStepDispatch's a3 <= 0
//  path (sub_19E24E0, which passes the -1.0 sentinel).
//
//  void WorkerStepApply(int index, DWORD object, double time)
//
//  time == -1.0 is the "now" sentinel: the incoming double is discarded and
//  GetEngineTime() is used instead (the x87 fld / fld st / fld const / fxch /
//  fucomip / lahf / test ah,44h / jp flag dance -- the sentinel test; `jp`
//  falls through only on the FUCOMIP equality (masked 0x40 = an odd number of
//  set bits = PF clear), so -1.0 is the value that pulls GetEngineTime()).
//  Then, when 0 <= index < ((dword_20B6820 - dword_20B681C) >> 2) -- the
//  original's `sub ecx, eax` + `sar ecx, 2` element count, gated by a signed
//  `cmp esi, ecx` / `jnb` after the `test esi, esi` / `jl` guard -- and the
//  element is non-null:
//    - element->vt[4](element, object, time) -- the step itself (vtable slot 4,
//      offset 0x10, a thiscall carrying the object and the double);
//    - when element[+0x3C] is set, object->vt[1](object) (vtable slot 1, offset
//      4) is read and, when it answers 1 / 2 / 3 / 5 / 6 / 9, the owner chain
//      runs: sub_1959690(owner + 0x51C, element) [remaining stub] then
//      WorkerOwnerTrackElement(owner + 0x52C, element) (sub_1A1BFD0 -- now
//      implemented; see its row) with owner = element[+0x14].
//  [NOT byte-identical] placement-dependent (the E8 calls to GetEngineTime /
//  sub_1959690 (a remaining stub) / WorkerOwnerTrackElement, the x87 flag
//  dance for the sentinel test) and the high-VA globals at their original VAs.
//  IDA: sub_19D5C50 -> WorkerStepApply.
void WorkerStepApply(int index, DWORD object, double time)
{
    if (time == -1.0)
        time = GetEngineTime();                      // the "now" sentinel

    if (index < 0)                                   // test esi, esi / jl exit
        return;

    // The original divides the byte span by 4 (`sar ecx, 2`) to get the element
    // count and compares the index against it with a signed `cmp` / `jnb`.
    int count = (g_dword_20B6820 - g_dword_20B681C) >> 2;   // the element count
    if (index < count)
    {
        char *element = (char *)g_dword_20B681C[index];
        if (element != 0)
        {
            // element->vt[4](element, object, time)
            (*(void (__thiscall **)(char *, DWORD, double))(*(DWORD *)element + 0x10))
                (element, object, time);

            if (*(DWORD *)(element + 0x3C) != 0)
            {
                // object->vt[1](object) -- the step's completion state
                int state = (*(int (__thiscall **)(char *))(*(DWORD *)object + 4))((char *)object);
                if (state == 1 || state == 2 || state == 3 ||
                    state == 5 || state == 6 || state == 9)
                {
                    char *owner = *(char **)(element + 0x14);
                    sub_1959690((int)(owner + 0x51C), (int)element);
                    WorkerOwnerTrackElement((int)(owner + 0x52C), (int)element);
                }
            }
        }
    }
}
// 0x1E2E7B8 - the per-slot captured pending flag (byte; written from
// slot[0x48] by the wait/flush step -- each slot captures its own flag).
static BYTE  g_byte_1E2E7B8[4] = { 0, 0, 0, 0 };     // 0x1E2E7B8
// 0x1E2E798 - the 4-slot per-worker double (the argument handed to the WorkerChannelFlush
// dispatch; raw contents in the original are 0xFFFFFFFFFFFFFFFF -- uninitialized
// garbage -- and carry 0.0 here, the same convention as unk_1E2E7C0).
static const double g_dbl_1E2E798[4] = { 0.0, 0.0, 0.0, 0.0 };   // 0x1E2E798
// 0x1E2E7D0 - the "not this thread" marker (compared against
// GetCurrentThreadId(); -1 so every real thread id mismatches, which keeps
// the wait/flush step on the walk path).
static DWORD g_dword_1E2E7D0 = 0xFFFFFFFF;          // 0x1E2E7D0
// 0x20FC930: the current-thread-marker read critical section (zeroed in a
// fresh process; lazily initialized before the first Enter).
static CRITICAL_SECTION g_cs_20FC930;
static int g_cs_20FC930Init = 0;
// 0x20B68B0: the worker-slot dispatch critical section (read on every exit
// path of WorkerWaitAndFlush; lazily initialized before the first Enter).
static CRITICAL_SECTION g_cs_20B68B0;
static int g_cs_20B68B0Init = 0;

//  WorkerChannelResume  (sub_1_19C0650, 0x19C0660 - 0x19C06B2, 82 B)  --
//  resume the worker command channel (thiscall in the original: the channel
//  object in ECX, no stack arguments): posts the opcode-2 ("resume") command
//  { opcode 2, command word = write cursor } with the +0x38 record-cursor
//  stamps around it, clears the +0x48 flushed flag, InterlockedIncrement's the
//  +0x0C pending count and publishes via WorkerChannelSync.  4 callers: the
//  WorkerWaitAndFlush slot walk, WorkerSyncWait, sub_19D1650's resume wrapper
//  (0x19D1650) and sub_19E1D40.  [NOT byte-identical] placement-dependent (the
//  relative E8 calls to WorkerChannelAlloc / InterlockedIncrement /
//  WorkerChannelSync).
//  IDA: sub_19C0650 -> WorkerChannelResume.
static void WorkerChannelResume(int channel)
{
    char *ch = (char *)channel;
    *(int *)(ch + 0x38) = *(int *)(ch + 0x30);     // stamp the record cursor
    int *opcode = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    if (opcode != 0)
        *opcode = 2;                               // the resume opcode
    int **cmdWord = (int **)(ch + 0x3C);
    *cmdWord = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    **(cmdWord) = *(int *)(ch + 0x30);             // stamp the command word
    *(int *)(ch + 0x38) = *(int *)(ch + 0x30);     // stamp the record cursor again
    *(ch + 0x48) = 0;                              // clear the flushed flag
    InterlockedIncrement((LONG *)(ch + 0x0C));     // the +12 pending count
    WorkerChannelSync(channel);
}
// sub_19D63F0  (0x19D63F0 - 0x19D8317 area)  -- the dispatch step.  [remaining
// stub] the 7592-byte VM-internal dispatch is not implemented in this build.
static int sub_19D63F0(int a1, int a2, double a3)
{
    (void)a1; (void)a2; (void)a3;
    return 0;
}
// The 132-byte worker sync record posted by WorkerChannelPostSyncEvent:
// the 128-byte name buffer (empty in both call paths) + the sync event
// handle.  Laid out exactly as the original's stack local (the name buffer
// first, the handle at +0x80).
typedef struct
{
    char   name[128];
    HANDLE hEvent;
} F3WorkerSyncInfo;

// forward decl: WorkerChannelFlush is defined below this block (the
// sub_19C0400 slot in this module).
static int WorkerChannelFlush(int channel, double a2);

//  WorkerChannelPostNameRecord  (sub_1_431EC0, 0x431ED0 - 0x431F75, 165 B)  --
//  post the 0xF0F0F0F0-marked name/handle record onto the worker command
//  channel (userpurge in the original: the channel in EDI, the record source
//  on the stack, `retn 4`).  Sole caller: WorkerChannelPostSyncEvent.
//
//  void *WorkerChannelPostNameRecord(int channel, const char *name)
//
//  Writes the ring-buffer word sequence { 0xF0F0F0F0 marker, opcode 4,
//  132-byte record }: the marker word is later overwritten with the channel's
//  +0x30 write cursor (a length/offset stamp), the opcode-4 word follows it,
//  and the 132-byte record (the 128-byte name copied with strcpy_s plus the
//  source handle at name+0x80 duplicated with DuplicateHandle(DUPLICATE_SAME_ACCESS)
//  into record+0x80) is the payload.  Returns the record pointer (0 when the
//  132-byte allocation failed).  [NOT byte-identical] placement-dependent (the
//  relative E8 calls to WorkerChannelAlloc / GetCurrentProcess /
//  DuplicateHandle / strcpy_s).
//  IDA: sub_431EC0 -> WorkerChannelPostNameRecord.
static void *WorkerChannelPostNameRecord(int channel, const char *name)
{
    char *ch = (char *)channel;
    int *marker = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    *marker = (int)0xF0F0F0F0;                     // the marker word (stamped below)
    int *opcode = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    if (opcode != 0)
        *opcode = 4;
    char *record = (char *)WorkerChannelAlloc((int)ch, 4, 0x84);
    if (record != 0)
    {
        DuplicateHandle(GetCurrentProcess(), *(HANDLE *)(name + 0x80),
                        GetCurrentProcess(), (HANDLE *)(record + 0x80),
                        0, TRUE, 2 /* DUPLICATE_SAME_ACCESS */);
        strcpy_s(record, 0x80, name);
    }
    *marker = *(int *)(ch + 0x30);                 // the marker takes the write cursor
    return (void *)record;
}

//  WorkerChannelPostSyncEvent  (sub_1_19D1130, 0x19D1140 - 0x19D11AB, 107 B)  --
//  arm a fresh manual-reset sync event and post the opcode-0x11 sync command
//  onto worker command channel `index` (the original passes the 132-byte
//  record in ESI and the channel index on the stack).  Sole caller:
//  WorkerSyncWait.
//
//  int WorkerChannelPostSyncEvent(F3WorkerSyncInfo *info, int index)
//
//  Steps: info->name[0] = 0 (the empty name); info->hEvent =
//  CreateEventA(NULL, manual-reset, non-signaled); then the emitter chain on
//  dword_20B6BB8[index]: the +0x38 record-cursor stamp, the opcode-0x11 word,
//  the +0x3C command-word slot, WorkerChannelPostNameRecord(info) (the
//  0xF0F0F0F0 / opcode-4 / 132-byte record carrying the event handle), and
//  the closing command-word / record-cursor stamps.  Returns the info pointer
//  (the original's EAX).  The channel is null-guarded -- this build never
//  creates the channels (g_dword_20B6BB8 is all zero), so the post is a
//  documented no-op on an un-created channel (the same degradation
//  WorkerChannelPostRelease documents).  [NOT byte-identical]
//  placement-dependent (the relative E8 calls and the absolute dword_20B6BB8
//  base at 0x20B6BB8).
//  IDA: sub_19D1130 -> WorkerChannelPostSyncEvent.
static int WorkerChannelPostSyncEvent(F3WorkerSyncInfo *info, int index)
{
    info->name[0] = 0;
    info->hEvent = CreateEventA(0, TRUE, FALSE, 0);

    char *ch = (char *)g_dword_20B6BB8[index];
    if (ch == 0)
        return (int)info;                          // no channel created in this build

    *(int *)(ch + 0x38) = *(int *)(ch + 0x30);     // stamp the record cursor
    int *opcode = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    if (opcode != 0)
        *opcode = 0x11;                            // the sync opcode
    int **cmdWord = (int **)(ch + 0x3C);
    *cmdWord = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    WorkerChannelPostNameRecord((int)ch, (const char *)info);
    **(cmdWord) = *(int *)(ch + 0x30);             // stamp the command word
    *(int *)(ch + 0x38) = *(int *)(ch + 0x30);     // stamp the record cursor again
    return (int)info;
}

//  WorkerSyncWait  (sub_1_19D1560, 0x19D1570 - 0x19D164A, 218 B)  -- the
//  per-slot wait/poll follow step: flush the worker command channel when it
//  is not flushed, post the opcode-0x11 sync command carrying a fresh
//  manual-reset event, resume the channel, then pump-wait in 1-second slices
//  until the worker signals the event, flush again when the channel started
//  un-flushed, and close the event.  2 callers: WorkerWaitAndFlush (the
//  non-owner-thread path) and WorkerChannelSyncWait (sub_19E1D20,
//  gamemain_gui.cpp's forward).
//
//  BOOL WorkerSyncWait(int index)
//
//  Steps on dword_20B6BB8[index]:
//    - wasSynced = ch[+0x48]; when 0, WorkerChannelFlush(ch, dbl_1E2E798[index]);
//    - WorkerChannelPostSyncEvent(&info, index) -- the event + the opcode-0x11
//      / 0xF0F0F0F0 / opcode-4 command chain;
//    - WorkerChannelResume(dword_20B6BB8[index]) -- the channel is reloaded;
//    - the wait pump: WaitForSingleObjectEx(info.hEvent, 1000, FALSE) in a
//      loop; WAIT_OBJECT_0 / WAIT_ABANDONED / 0xC0 break, WAIT_TIMEOUT clears
//      the original's wait-flag local and keeps pumping, any other result
//      breaks only when the wait-flag is non-zero.  The original reads that
//      flag from an uninitialized 4-byte stack slot below the name buffer
//      (reachable only on WAIT_FAILED for a valid event, so 0 here is
//      behaviorally identical);
//    - when wasSynced == 0: WorkerChannelFlush again (the channel and the
//      double are reloaded from the globals);
//    - return CloseHandle(info.hEvent).
//  The channel is null-guarded at entry -- this build never creates the
//  channels (g_dword_20B6BB8 is all zero), so the step is a documented no-op
//  returning 0 on an un-created channel.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls to the flush / post / resume
//  chain and the WaitForSingleObjectEx / CloseHandle imports, the x87 fld of
//  the per-slot double, and the absolute dword_20B6BB8 / dbl_1E2E798 bases).
//  IDA: sub_19D1560 -> WorkerSyncWait.
int WorkerSyncWait(int index)
{
    char *ch = (char *)g_dword_20B6BB8[index];
    if (ch == 0)
        return 0;                                  // no channel created in this build

    char wasSynced = *(char *)(ch + 0x48);
    if (wasSynced == 0)
        WorkerChannelFlush((int)ch, g_dbl_1E2E798[index]);

    F3WorkerSyncInfo info;
    WorkerChannelPostSyncEvent(&info, index);

    WorkerChannelResume((int)g_dword_20B6BB8[index]);   // the channel is reloaded

    HANDLE hEvent = info.hEvent;
    DWORD  waitFlag = 0;                          // the original's uninit stack slot
    for (;;)
    {
        DWORD r = WaitForSingleObjectEx(hEvent, 1000, FALSE);
        if (r == 0x102)                           // WAIT_TIMEOUT: keep pumping
        {
            waitFlag = 0;
            continue;
        }
        if (r == 0 || r == 0x80 || r == 0xC0)     // signaled / abandoned
            break;
        if (waitFlag != 0)
            break;
    }

    if (wasSynced == 0)
        WorkerChannelFlush((int)g_dword_20B6BB8[index], g_dbl_1E2E798[index]);
    return CloseHandle(hEvent) ? 1 : 0;
}

//  WorkerChannelFlushedFlag  (sub_1_19E1AC0, 0x19E1AD0 - 0x19E1ADE, 14 B)  --
//  the worker command channel's +0x48 flushed/synced flag read by channel
//  index (cdecl, plain retn): the original loads dword_20B6BB8[index] and
//  returns the byte at channel +0x48 -- the same flag WorkerSyncWait reads as
//  wasSynced, WorkerChannelResume clears and WorkerChannelFlush sets.  The
//  engine-lock worker-join step (gamemain_gui.cpp's EngineLockWorkerJoin)
//  gates its channel-1 resume / re-stamp pair on it.  Channel is
//  null-guarded -- this build never creates the channels (g_dword_20B6BB8 is
//  all zero), so the flag reads 0 on an un-created channel (the same
//  degradation WorkerSyncWait documents; the original's unguarded [0+0x48]
//  read would fault below the image base).  [NOT byte-identical]
//  placement-dependent (the absolute dword_20B6BB8 base at 0x20B6BB8).
//  IDA: sub_19E1AC0 -> WorkerChannelFlushedFlag.
char WorkerChannelFlushedFlag(int index)
{
    char *ch = (char *)g_dword_20B6BB8[index];
    if (ch == 0)
        return 0;                                  // no channel created in this build
    return *(char *)(ch + 0x48);
}

//  WorkerChannelResumeIndex  (sub_1_19E1D30, 0x19E1D40 - 0x19E1D4B, 11 B)  --
//  the resume-by-index wrapper: loads dword_20B6BB8[index] and tail-jumps to
//  WorkerChannelResume (the thiscall channel reload).  The engine-lock
//  worker-join step (gamemain_gui.cpp's EngineLockWorkerJoin) calls it on
//  channel 1 when the +0x48 flushed flag is set, before its join wait.  The
//  channel is null-guarded -- this build never creates the channels
//  (g_dword_20B6BB8 is all zero), so the resume is a documented no-op on an
//  un-created channel (the same degradation WorkerSyncWait documents).
//  [NOT byte-identical] placement-dependent (the relative E8 call and the
//  absolute dword_20B6BB8 base at 0x20B6BB8).
//  IDA: sub_19E1D30 -> WorkerChannelResumeIndex.
void WorkerChannelResumeIndex(int index)
{
    char *ch = (char *)g_dword_20B6BB8[index];
    if (ch != 0)
        WorkerChannelResume((int)ch);
}

//  WorkerChannelFlushIndex  (sub_1_19E1B90, 0x19E1BA0 - 0x19E1BC1, 33 B)  --
//  the flush-by-index wrapper: loads dword_20B6BB8[index] into ECX and calls
//  WorkerChannelFlush(channel, time) with the double on the stack (the
//  original re-stacks the frame around the x87 value -- an MSVC frame-pointer
//  artifact).  The engine-lock worker-join step (gamemain_gui.cpp's
//  EngineLockWorkerJoin) re-stamps channel 1 with a fresh GetEngineTime()
//  after its join wait when the +0x48 flushed flag was set.  The channel is
//  null-guarded -- this build never creates the channels (g_dword_20B6BB8 is
//  all zero), so the flush is a documented no-op on an un-created channel
//  (the same degradation WorkerSyncWait documents).  [NOT byte-identical]
//  placement-dependent (the relative E8 call, the x87 fld/fstp re-stack and
//  the absolute dword_20B6BB8 base at 0x20B6BB8).
//  IDA: sub_19E1B90 -> WorkerChannelFlushIndex.
int WorkerChannelFlushIndex(int index, double time)
{
    char *ch = (char *)g_dword_20B6BB8[index];
    if (ch == 0)
        return 0;                                  // no channel created in this build
    return WorkerChannelFlush((int)ch, time);
}
//  WorkerChannelFlush  (sub_1_19C03F0, 0x19C0400 - 0x19C0512, 274 B)  -- the
//  worker command channel's drain-flush + opcode-1 ("flush") emitter
//  (thiscall in the original: the channel object in ECX, the per-channel
//  double on the stack, `retn 8`).  5 callers: sub_19D0620, WorkerCommit, the
//  two flush points of WorkerSyncWait, and sub_19E1BB0.
//
//  int WorkerChannelFlush(int channel, double a2)
//
//  Drain wait: while the +0x0C pending count has reached the +0x10 limit,
//  raise the +0x98 waiting flag around Sleep(1) + GetEngineTime, reset the
//  30-second base timer (the x87 fld/fsubr/fcomip dance) and call the +0x14
//  progress callback every +0x18 seconds of engine time.  Then reset the
//  +0x88..+0x94 QPC span counters, set the +0x48 flushed flag, publish via
//  WorkerChannelSync, and post the opcode-1 command { opcode 1, command word =
//  write cursor, 8-byte double payload = a2 } with the +0x38 record-cursor
//  stamps around it.  Returns the final +0x30 write cursor.  [NOT
//  byte-identical] placement-dependent (the relative E8 calls to
//  WorkerChannelSync / GetEngineTime / Sleep / WorkerChannelAlloc, the x87
//  sequences and the __security_cookie check).
//  IDA: sub_19C03F0 -> WorkerChannelFlush.
static int WorkerChannelFlush(int channel, double a2)
{
    char *ch = (char *)channel;
    if (*(int *)(ch + 0x0C) >= *(int *)(ch + 0x10))
    {
        WorkerChannelSync(channel);
        double baseTime = GetEngineTime();
        double lastCb   = baseTime;
        while (*(int *)(ch + 0x0C) >= *(int *)(ch + 0x10))
        {
            *(ch + 0x98) = 1;                     // the waiting flag
            Sleep(1);
            double now = GetEngineTime();
            if (now - baseTime > 30.0)
                baseTime = now;                   // the 30-second base reset
            void (*cb)(void) = *(void (**)(void))(ch + 0x14);
            if (cb != 0 && now - lastCb > (double)*(float *)(ch + 0x18))
            {
                cb();
                lastCb = now;
            }
            *(ch + 0x98) = 0;
        }
    }
    *(int *)(ch + 0x88) = 0;                      // the +0x88..+0x94 counter reset
    *(int *)(ch + 0x8C) = 0;
    *(int *)(ch + 0x90) = 0;
    *(int *)(ch + 0x94) = 0;
    *(ch + 0x48) = 1;                             // the flushed flag
    WorkerChannelSync(channel);
    *(int *)(ch + 0x38) = *(int *)(ch + 0x30);    // stamp the record cursor
    int *opcode = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    if (opcode != 0)
        *opcode = 1;                              // the flush opcode
    int **cmdWord = (int **)(ch + 0x3C);
    *cmdWord = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    double *payload = (double *)WorkerChannelAlloc((int)ch, 8, 8);
    if (payload != 0)
        *payload = a2;                            // the per-channel double
    **(cmdWord) = *(int *)(ch + 0x30);            // stamp the command word
    int result = *(int *)(ch + 0x30);
    *(int *)(ch + 0x38) = result;                 // stamp the record cursor again
    return result;
}
// WorkerWaitAndFlush  (0x19D8250 - 0x19D8317)  -- the a5<=0 path's wait/flush
// step (GetCurrentThreadId + the dword_20B6BB8 walk -- the thread-id match +
// the byte_1E2E7B8 capture + WorkerChannelResume -- the 0x20B68B0 lock + the dispatch
// (sub_19D63F0) or the GetEngineTime / WorkerSyncWait follow).  Calls no callees
// itself beyond the dispatch / flush chain, so this is [NOT byte-identical]
// (placement-dependent).  The exit paths:
//   tid == dword_1E2E7D0  -> skip the walk, EnterCriticalSection(0x20B68B0)
//   no slot matches       -> EnterCriticalSection(0x20B68B0)
//   a slot matches:
//     - capture byte_1E2E7B8[slot] = slot[0x48]; if slot[0x48] != 0 -> WorkerChannelResume(slot)
//     - EnterCriticalSection(0x20FC930); marker = dword_1E2ED70; LeaveCriticalSection(0x20FC930)
//     - if marker == tid: EnterCriticalSection(0x20B68B0); sub_19D63F0(slot, 1, 0.0); return
//     - else: GetEngineTime(); WorkerSyncWait(slot); EnterCriticalSection(0x20B68B0)
// so 0x20B68B0 is entered on every path.  WorkerChannelResume / WorkerSyncWait
// are implemented above; sub_19D63F0 (the 7592-byte dispatch) stays a
// documented no-op in this build.
void WorkerWaitAndFlush(void)
{
    DWORD tid = GetCurrentThreadId();
    if (tid != g_dword_1E2E7D0)
    {
        int idx = 0;
        int slot = 0;
        for (;;)
        {
            slot = (int)g_dword_20B6BB8[idx];
            if (slot != 0 && *(DWORD *)(slot + 112) == tid)
                break;
            if (++idx >= 4)
                goto done;
        }
        g_byte_1E2E7B8[idx] = *(BYTE *)(slot + 72);
        if (*(BYTE *)(slot + 72) != 0)
            WorkerChannelResume(slot);
        if (g_cs_20FC930Init == 0)
        {
            InitializeCriticalSection(&g_cs_20FC930);
            g_cs_20FC930Init = 1;
        }
        EnterCriticalSection(&g_cs_20FC930);
        long marker = g_dword_1E2ED70;
        LeaveCriticalSection(&g_cs_20FC930);
        if (marker == (long)tid)
        {
            if (g_cs_20B68B0Init == 0)
            {
                InitializeCriticalSection(&g_cs_20B68B0);
                g_cs_20B68B0Init = 1;
            }
            EnterCriticalSection(&g_cs_20B68B0);
            sub_19D63F0(idx, 1, 0.0);
            return;
        }
        GetEngineTime();
        WorkerSyncWait(idx);
    }
done:
    if (g_cs_20B68B0Init == 0)
    {
        InitializeCriticalSection(&g_cs_20B68B0);
        g_cs_20B68B0Init = 1;
    }
    EnterCriticalSection(&g_cs_20B68B0);
}
// ============================================================
//  The resource-context / CResourceInfoMesh cluster -- the deep VM callee
//  chain behind ResourceInfoMeshAcquire (0x19C1690).  The context manager
//  keeps a keyed tree of resource contexts (the std::map-style head at
//  0x20B7548 and the current-node global at 0x20B74F0); the acquire step
//  resolves the key's context and either builds a fresh
//  NEngine::CResourceInfoMesh (224 bytes, vftable 0x1BE52EC) for the
//  current context or reuses the context's cached current mesh
//  (the +0x10 refcounted slot).  The map's red-black internals are ported
//  (the ResourceContextMap* cluster below), but the tree-builder side (the
//  0x449100 / 0x44B6F0 leaf-reset family) still is not, so the globals stay
//  null and the tree walk / the map re-select stay dormant in this build.
// ============================================================

// 0x20B74F0 -- the resource-context "current node" global: every tree-find
// result carries it as the pair's +0 word, and the acquire paths assert the
// selected pair's +0 equals it.  It doubles as the resource-context MAP's
// +0x00 head / iterator-tag word (see g_dword_20B7508 below).  Written only by
// the (unimplemented) tree builder, so it stays null in this build.
static int *g_dword_20B74F0 = 0;

// 0x20B7548 -- the resource-context tree head (the std::map-style sentinel:
// head+4 is the root / first node; the leaf flag lives at node+0x15 and the
// node's key at node+0xC).  Written only by the (unimplemented) tree
// builder, so it stays null in this build.
static int *g_dword_20B7548 = 0;

// 0x20B7508 -- the resource-context MAP's sentinel node pointer.  The map is
// the 0x20B74F0 block itself, carrying engine/banktree's 24-byte tree-object
// layout: +0x00 the head / iterator tag word (g_dword_20B74F0 above), +0x18
// the sentinel node pointer and +0x1C the node count (g_dword_20B750C below).
// Written only by the (unimplemented) tree init at 0x44B6F0, so it stays null
// in this build.
static int *g_dword_20B7508 = 0;

// 0x20B750C -- the resource-context map's node count (its +0x1C word).
// Bumped by ResourceContextMapInsertNode; only ever reset by the
// (unimplemented) 0x44B6F0 tree init, so it stays 0 in this build.
static unsigned int g_dword_20B750C = 0;

//  ElementDtorLoop  (0x401620 - 0x401652)  -- run a thiscall element
//  destructor over `count` slots at `stride` bytes apart, starting at `p`
//  (the vector-cleanup init helper -- 182 call sites; the two mesh-vector
//  inits pass (buf, 4, 3, dtor)).  count == 0 skips the loop.
//  [BYTE-IDENTICAL] no E8 call / no E9 jmp / no 0F 8x long conditional /
//  no global refs -- the count-down loop with the indirect `call ebx`
//  (FF D3) and the stdcall `retn 10h` cleanup, emitted in MASM
//  (engine/luavm_asm.asm, _ElementDtorLoop@10) so the bytes match the
//  original exactly -- including the 7-byte `lea esp,[esp+0]` frame-align
//  nop (raw bytes; ml normalizes the zero-displacement lea otherwise).
extern "C" void __stdcall ElementDtorLoop(void *p, int stride, int count,
                                          void (__thiscall *dtor)(void *));

//  CountedPointeeBaseInit  (0x4EB840 - 0x4EB886)  -- the counted-pointee base
//  init shared by the 0x19xxxxx resource objects (9 call sites): installs the
//  NTools::CIVCountedPointeeBase vftable (0x1B07D9C) with refcount = 1, then
//  overwrites it with the NEngine::CPrimitiveInstanceRegistry vftable
//  (0x1BE5A98), allocates the 4-byte self-box (LHAlloc(4); the box's +0
//  points back at obj+8) and stores it at obj+8, and zeroes obj+0x14 /
//  +0x18 / +0x1C, sets the obj+0x20 word to 0xFFFF and zeroes obj+0x24.
//  Returns obj.  [NOT byte-identical] placement-dependent (the relative E8
//  call to LHAlloc).
static void *CountedPointeeBaseInit(void *obj)
{
    char *o = (char *)obj;
    *(void **)o = (void *)0x1B07D9C;              // CIVCountedPointeeBase vftable
    *(int *)(o + 4) = 1;                          // refcount = 1
    *(void **)o = (void *)0x1BE5A98;              // CPrimitiveInstanceRegistry vftable
    void *box = LHAlloc(4);
    if (box != 0)
        *(void **)box = o + 8;                    // the self-box points back
    *(void **)(o + 8) = box;
    *(int *)(o + 0x14) = 0;
    *(int *)(o + 0x18) = 0;
    *(int *)(o + 0x1C) = 0;
    *(unsigned short *)(o + 0x20) = 0xFFFF;
    *(int *)(o + 0x24) = 0;
    return obj;
}

//  ResourceBoundsInitFull  (0x1A15DD0 - 0x1A15E6F)  -- the full 0x78-byte
//  resource-bounds init (the SSE zero/blend chain reduces to plain stores:
//  zero the whole 0x78 bytes, then the +0x70 flag byte = 1 and the +0x74
//  float = flt_3_1BD15EC (0x02000020 = 2.3877319e-38)).  2 call sites
//  (ResourceBoundsInit + the sub_19285E0 caller of the acquire chain).
//  [NOT byte-identical] placement-dependent (the SSE movaps/movss stores +
//  the CRT stack-cookie prologue collapse to plain C stores).
static void ResourceBoundsInitFull(void *m)
{
    char *b = (char *)m;
    memset(b, 0, 0x78);
    b[0x70] = 1;
    *(float *)(b + 0x74) = 2.387731868417943e-38f;    // flt_3_1BD15EC
}

//  ResourceBoundsInit  (0x1A16010 - 0x1A1607C)  -- the partial resource-bounds
//  init used by the mesh ctors (3 call sites): zeroes the +0x00..+0x0B dwords,
//  the +0x10..+0x1F xmm row, the +0x60..+0x6F floats, the +0x54/+0x58 dwords
//  and the +0x5C..+0x5F bytes, sets the +0x70 flag byte = 1 and the +0x74
//  float, then tail-calls ResourceBoundsInitFull over the same buffer (which
//  re-does every store, so the net effect is the full init).  [NOT
//  byte-identical] placement-dependent (the E8 call + the SSE stores).
static void ResourceBoundsInit(void *m)
{
    char *b = (char *)m;
    int *d = (int *)b;
    d[0] = 0; d[1] = 0; d[2] = 0;                    // +0x00..+0x0B
    d[4] = 0; d[5] = 0; d[6] = 0; d[7] = 0;          // +0x10..+0x1F
    *(float *)(b + 0x60) = 0; *(float *)(b + 0x64) = 0;
    *(float *)(b + 0x68) = 0; *(float *)(b + 0x6C) = 0;
    d[0x15] = 0; d[0x16] = 0;                        // +0x54, +0x58
    b[0x5C] = 0; b[0x5D] = 0; b[0x5E] = 0; b[0x5F] = 0;
    b[0x70] = 1;
    *(float *)(b + 0x74) = 2.387731868417943e-38f;   // flt_3_1BD15EC
    ResourceBoundsInitFull(m);
}

// ----------------------------------------------------------------
//  StreamBufferRead (0x1891540 - 0x189162D) -- module-private copy of the
//  gamemain_gui.cpp static (the internal stream-buffer reader over the
//  40-byte NFile::CFileDataInputStream object); MeshFileHeaderDecode needs
//  it in this translation unit.  See the gamemain_gui.cpp definition for
//  the full behaviour note (the refill loop / the empty-window stop).
//  [NOT byte-identical] placement-dependent (the E8 memcpy / vtable
//  dispatches / the recursion).
// ----------------------------------------------------------------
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

    // vt[7]/vt[8]/vt[9] (0x1891260 / 0x1891040 / 0x1891230) are WINAPI
    // (stdcall) and take the object as their first argument, so they are
    // dispatched with stdcall pointers here (as in the gamemain_gui.cpp copy).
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
                    // [deviation] the original spins forever on an empty
                    // refill; stop instead (see the gamemain_gui.cpp copy).
                    o[4] = o[1];                             // +0x10 = +0x04
                    result = a3;
                    break;
                }
                if (*v10 > (int)o[5])
                {
                    // the recursive consume (dead path in this layout).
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

//  MeshFileHeaderDecode  (0x197F550 - 0x197FB23)  -- the NEngine::CResourceInfoMesh
//  file-header decode over an open NFile::CMemoryDataInputStream (the
//  "sub_197F540 decode" the ResourceInfoMeshLoadData note referred to; the
//  second caller is the lazy-load twin sub_1_197FE90, 0x197FEA0, itself a
//  [remaining stub]).  Fastcall in the original (the mesh in ECX, the stream
//  in EDX; returns the success byte in AL).  Reads the stream tell through
//  the stream vtable slot 2 (offset 8), pulls the 8-byte file tag through the
//  stream window (the inline +0x0C/+0x14/+0x04 drain when the window holds
//  8+ bytes, else StreamBufferRead), then:
//    - "DefMeshF" -> the "Mesh was not built correctly, using default file:
//      #<key>" warning (the +0x28 key through SharedSlotFormat "#%08X") and
//      FALLS THROUGH to the version check;
//    - "MeshFile" -> continue;
//    - anything else -> the "Mesh has unknown file header: #<key>" warning,
//      return 0.
//  Then the 4-byte version word (byte-swapped on the stream's +0x18 flag):
//  outside [46, 47] it builds the chained "Invalid mesh file version: <v>
//  Should be at least 46 and at most 47 Mesh: #<key>" message over the
//  RefSharedSlot / CopySharedSlot / AppendSharedSlot / SharedSlotAppendSlot
//  slot chain (each temporary released through the InterlockedDecrement /
//  SharedBufferFree + g_Addend idiom) and returns 0.  On success it stores
//  the version at mesh+0xB0, reads the 4-byte data-offset word (same window
//  read + swap), stores dataOffset + (tellNow - startTell) at mesh+0xB4,
//  re-runs ResourceBoundsInit over the mesh+0x30 bounds block (the original's
//  second argument is ignored), zeroes the mesh+0x8E byte and clamps the
//  mesh+0x70 dword to at most 3 (the original's `(3-x) & ((3-x) >> 31)` add),
//  returning 1.
//  [NOT byte-identical] placement-dependent (the relative E8 calls into the
//  shared-slot cluster / StreamBufferRead, the high-VA g_Addend global and
//  the lock-prefixed refcount idiom).
static char MeshFileHeaderDecode(char *mesh, char *stream)
{
    DWORD *s = (DWORD *)(size_t)stream;
    void **vt = (void **)(size_t)s[0];                      // the stream vtable
    char *m = mesh;
    int startTell = ((int (__thiscall *)(char *))vt[2])(stream);   // vtable slot 2 (offset 8): the tell

    // The 8-byte file tag (the trailing zero byte keeps the strcmp in bounds).
    DWORD tag[3];
    tag[0] = 0;
    tag[1] = 0;
    tag[2] = 0;
    if ((int)s[5] < 8)
    {
        StreamBufferRead(stream, tag, 8);
    }
    else
    {
        DWORD *p = (DWORD *)(size_t)s[3];                   // +0x0C: the window pointer
        tag[0] = p[0];
        tag[1] = p[1];
        s[1] += 8;                                          // +0x04: the counter
        s[3] = (DWORD)((BYTE *)(size_t)p + 8);              // +0x0C: advance
        s[5] -= 8;                                          // +0x14: drain
    }

    if (strcmp((char *)tag, "DefMeshF") == 0)
    {
        // "Mesh was not built correctly, using default file: #<key>" -- and
        // the version check still runs.
        F3SharedBuffer *fmtSlot = 0;
        F3SharedBuffer *msg = 0;
        InterlockedIncrement(&g_Addend);
        SharedSlotFormat(&fmtSlot, "#%08X", *(int *)(m + 0x28));
        SetSharedSlot(&msg, "Mesh was not built correctly, using default file: ", -1);
        SharedSlotAppendSlot(&msg, &fmtSlot);
        if (fmtSlot != 0 && InterlockedDecrement(&fmtSlot->refcount) <= 0)
            SharedBufferFree(fmtSlot);
        InterlockedDecrement(&g_Addend);
        if (msg != 0 && InterlockedDecrement(&msg->refcount) <= 0)
            SharedBufferFree(msg);
        InterlockedDecrement(&g_Addend);
    }
    else if (strcmp((char *)tag, "MeshFile") != 0)
    {
        // "Mesh has unknown file header: #<key>" -- fail.
        F3SharedBuffer *fmtSlot = 0;
        F3SharedBuffer *msg = 0;
        InterlockedIncrement(&g_Addend);
        SharedSlotFormat(&fmtSlot, "#%08X", *(int *)(m + 0x28));
        SetSharedSlot(&msg, "Mesh has unknown file header: ", -1);
        SharedSlotAppendSlot(&msg, &fmtSlot);
        ReleaseSharedSlot(&fmtSlot);
        ReleaseSharedSlot(&msg);
        return 0;
    }

    // The 4-byte version word (byte-swapped on the stream's +0x18 flag).
    int ver;
    if ((int)s[5] < 4)
    {
        StreamBufferRead(stream, &ver, 4);
    }
    else
    {
        DWORD *p = (DWORD *)(size_t)s[3];
        ver = (int)p[0];
        s[1] += 4;
        s[3] = (DWORD)((BYTE *)(size_t)p + 4);
        s[5] -= 4;
    }
    if ((BYTE)s[24] != 0)
        ver = (int)_byteswap_ulong((unsigned int)ver);

    if (ver < 46 || ver > 47)
    {
        // "Invalid mesh file version: <v> Should be at least 46 and at most
        //  47 Mesh: #<key>" over the incremental slot chain.
        F3SharedBuffer *slotKey = 0;   // "#<key>"
        F3SharedBuffer *slot47  = 0;   // "47"
        F3SharedBuffer *slot46  = 0;   // "46"
        F3SharedBuffer *slotVer = 0;   // "<ver>"
        F3SharedBuffer *msg     = 0;   // "Invalid mesh file version: <ver>"
        F3SharedBuffer *chain1  = 0;   // ... " Should be at least"
        F3SharedBuffer *chain2  = 0;   // ... "46"
        F3SharedBuffer *chain3  = 0;   // ... " and at most"
        F3SharedBuffer *chain4  = 0;   // ... "47"
        F3SharedBuffer *tail    = 0;   // ... " Mesh:"
        F3SharedBuffer *final   = 0;   // ... "#<key>"
        InterlockedIncrement(&g_Addend);
        SharedSlotFormat(&slotKey, "#%08X", *(int *)(m + 0x28));
        InterlockedIncrement(&g_Addend);
        SharedSlotFormat(&slot47, "%d", 47);
        InterlockedIncrement(&g_Addend);
        SharedSlotFormat(&slot46, "%d", 46);
        InterlockedIncrement(&g_Addend);
        SharedSlotFormat(&slotVer, "%d", ver);
        SetSharedSlot(&msg, "Invalid mesh file version: ", -1);
        SharedSlotAppendSlot(&msg, &slotVer);
        RefSharedSlot(&chain1, &msg);
        AppendSharedSlot(&chain1, " Should be at least ");
        InterlockedIncrement(&g_Addend);
        CopySharedSlot(&chain2, &chain1);
        SharedSlotAppendSlot(&chain2, &slot46);
        RefSharedSlot(&chain3, &chain2);
        AppendSharedSlot(&chain3, " and at most ");
        InterlockedIncrement(&g_Addend);
        CopySharedSlot(&chain4, &chain3);
        SharedSlotAppendSlot(&chain4, &slot47);
        RefSharedSlot(&tail, &chain4);
        AppendSharedSlot(&tail, " Mesh: ");
        InterlockedIncrement(&g_Addend);
        CopySharedSlot(&final, &tail);
        SharedSlotAppendSlot(&final, &slotKey);
        // Release the chain (the original's order), each dropping g_Addend.
        if (tail  != 0 && InterlockedDecrement(&tail->refcount)  <= 0) SharedBufferFree(tail);
        InterlockedDecrement(&g_Addend);
        if (chain4 != 0 && InterlockedDecrement(&chain4->refcount) <= 0) SharedBufferFree(chain4);
        InterlockedDecrement(&g_Addend);
        if (chain3 != 0 && InterlockedDecrement(&chain3->refcount) <= 0) SharedBufferFree(chain3);
        InterlockedDecrement(&g_Addend);
        if (chain2 != 0 && InterlockedDecrement(&chain2->refcount) <= 0) SharedBufferFree(chain2);
        InterlockedDecrement(&g_Addend);
        if (chain1 != 0 && InterlockedDecrement(&chain1->refcount) <= 0) SharedBufferFree(chain1);
        InterlockedDecrement(&g_Addend);
        if (msg   != 0 && InterlockedDecrement(&msg->refcount)   <= 0) SharedBufferFree(msg);
        InterlockedDecrement(&g_Addend);
        if (slotVer != 0 && InterlockedDecrement(&slotVer->refcount) <= 0) SharedBufferFree(slotVer);
        InterlockedDecrement(&g_Addend);
        if (slot46 != 0 && InterlockedDecrement(&slot46->refcount) <= 0) SharedBufferFree(slot46);
        InterlockedDecrement(&g_Addend);
        if (slot47 != 0 && InterlockedDecrement(&slot47->refcount) <= 0) SharedBufferFree(slot47);
        InterlockedDecrement(&g_Addend);
        if (slotKey != 0 && InterlockedDecrement(&slotKey->refcount) <= 0) SharedBufferFree(slotKey);
        InterlockedDecrement(&g_Addend);
        if (final != 0 && InterlockedDecrement(&final->refcount) <= 0) SharedBufferFree(final);
        InterlockedDecrement(&g_Addend);
        return 0;
    }

    *(int *)(m + 0xB0) = ver;                               // mesh+0xB0: the file version

    // The 4-byte data-offset word (same window read + swap).
    int dataOffset;
    if ((int)s[5] < 4)
    {
        StreamBufferRead(stream, &dataOffset, 4);
    }
    else
    {
        DWORD *p = (DWORD *)(size_t)s[3];
        dataOffset = (int)p[0];
        s[1] += 4;
        s[3] = (DWORD)((BYTE *)(size_t)p + 4);
        s[5] -= 4;
    }
    if ((BYTE)s[24] != 0)
        dataOffset = (int)_byteswap_ulong((unsigned int)dataOffset);

    int tellNow = ((int (__thiscall *)(char *))vt[2])(stream);
    *(int *)(m + 0xB4) = dataOffset + tellNow - startTell;  // mesh+0xB4: the data offset
    ResourceBoundsInit(m + 0x30);                           // the bounds block re-init (version arg ignored)
    m[0x8E] = 0;
    // mesh+0x70: clamp to at most 3 (the original's `(3-x) & ((3-x) >> 31)` add).
    {
        int x = *(int *)(m + 0x70);
        int d = 3 - x;
        *(int *)(m + 0x70) = x + (d & (d >> 31));
    }
    return 1;
}

//  ResourceInfoMeshLoadData  (0x197FB30 - 0x197FC1B)  -- the mesh-data load
//  step at the tail of the mesh ctor (the sub_180AE00 stream open + the
//  CMemoryDataInputStream build + the MeshFileHeaderDecode (0x197F550) decode,
//  now implemented above).  [remaining stub] the ctor-side load itself is
//  still a documented no-op in this build, so the ctor leaves the mesh at its
//  zeroed init state.
static int ResourceInfoMeshLoadData(void *obj) { (void)obj; return 0; }

//  ResourceInfoMeshCtor  (0x197FE10 - 0x197FE91)  -- the
//  NEngine::CResourceInfoMesh ctor (1 call site: the acquire path).
//  __userpurge in the original (the object in EAX, the key pointer on the
//  stack, `retn 4`): runs CountedPointeeBaseInit, installs the
//  CResourceInfoMesh vftable (0x1BE52EC), stores the key at +0x28, inits the
//  +0x30 bounds block (ResourceBoundsInit), zeroes +0xB0/+0xB4, runs the two
//  3-element vector-dtor-loop inits over +0xB8 / +0xC4 (stride 4, element
//  dtors 0x486E00 / 0x4602F0), zeroes +0xD0/+0xD4, sets +0xD8 = -1 and the
//  +0xDC byte = 0, then tail-calls ResourceInfoMeshLoadData.  Returns obj.
//  [NOT byte-identical] placement-dependent (the relative E8 calls).
static void *ResourceInfoMeshCtor(void *obj, int *keyPtr)
{
    char *o = (char *)obj;
    CountedPointeeBaseInit(o);
    *(void **)o = (void *)0x1BE52EC;                 // CResourceInfoMesh vftable
    *(int *)(o + 0x28) = *keyPtr;
    ResourceBoundsInit(o + 0x30);
    *(int *)(o + 0xB0) = 0;
    *(int *)(o + 0xB4) = 0;
    ElementDtorLoop(o + 0xB8, 4, 3, (void (__thiscall *)(void *))0x486E00);
    ElementDtorLoop(o + 0xC4, 4, 3, (void (__thiscall *)(void *))0x4602F0);
    *(int *)(o + 0xD0) = 0;
    *(int *)(o + 0xD4) = 0;
    *(int *)(o + 0xD8) = -1;
    *(char *)(o + 0xDC) = 0;
    ResourceInfoMeshLoadData(o);
    return obj;
}

//  RefSlotRelease4  (0x449DB0 - 0x449E02)  -- release the refcounted pointer
//  stored at slot+4 (5 call sites in the 0x44xxxx context cluster): the
//  _InterlockedDecrement(slot[1]+4) idiom -- on 0 the thiscall vtable[1]
//  release runs -- then nulls the slot.  [NOT byte-identical]
//  placement-dependent (the InterlockedDecrement IAT call + the indirect
//  vtable dispatch).
static void RefSlotRelease4(void **slot)
{
    void *p = slot[1];
    if (p != 0)
    {
        if (InterlockedDecrement((volatile LONG *)((char *)p + 4)) == 0)
            ((void (__thiscall **)(void *))*(void **)p)[1](p);   // vtable[1] (the original's [vt+4])
        slot[1] = 0;
    }
}

// ============================================================
//  The resource-context map's red-black tree internals -- the 0x44Axxx /
//  0x44Bxxx / 0x44Cxxx / 0x44Dxxx cluster behind ResourceContextMapReselect
//  (below).  Same 24-byte RB node and 24-byte tree-object layout as
//  engine/banktree's bank tree (node: +0x00 left / +0x04 parent / +0x08 right
//  / +0x0C key / +0x10 value / +0x14 colour (0 = red) / +0x15 sentinel flag;
//  map object: +0x00 the head tag, +0x18 the sentinel node, +0x1C the node
//  count), with one structural difference: the map object is a fixed global
//  here, so every helper reads g_dword_20B74F0 / g_dword_20B7508 /
//  g_dword_20B750C instead of taking an obj argument.  The value word (+0x10)
//  is a refcounted pointer, so the node build AddRefs it.
// ============================================================

//  The original's "map/set<T> too long" refusal routes through
//  F3AStringAssign / AStringAssignRange / the dword_4_1DDCF88 report hook /
//  the vftable slot-+8 dtor / std::_Throw; the count never approaches
//  0x1FFFFFFE in this build, so a plain throw stands in (the module's
//  HandleTreeTooLong precedent).
static __declspec(noreturn) void ResourceContextMapTooLong(void)
{
    throw 1;   // the original throws std::length_error("map/set<T> too long")
}

//  ResourceContextMapRotateLeft  (sub_1_44A520, 0x44A530 - 0x44A573) -- the
//  MSVC _Rb_tree single left rotation over the resource-context map.
//  thiscall (the node in ECX, plain retn): promotes the node's right child,
//  relinks the sentinel's root word / the parent's child slot and re-parents.
//  Returns the promoted node.  [NOT byte-identical] placement-dependent (the
//  high-VA 0x20B7508 sentinel global ref).
//  IDA renamed sub_1_44A520 -> ResourceContextMapRotateLeft.
static char *ResourceContextMapRotateLeft(char *x)
{
    char *y = *(char **)(x + 8);                       // y = x->right
    *(char **)(x + 8) = *(char **)y;                   // x->right = y->left
    if ((*(BYTE *)(*(char *)y + 0x15)) == 0)
        *(char **)((*(char *)y) + 4) = x;              // y->left->parent = x
    *(char **)(y + 4) = *(char **)(x + 4);             // y->parent = x->parent
    if (x == *(char **)(*(char **)g_dword_20B7508 + 4))    // x was the root
    {
        *(char **)(*(char **)g_dword_20B7508 + 4) = y;
        *(char **)y = x;
        *(char **)(x + 4) = y;
    }
    else
    {
        char *p = *(char **)(x + 4);
        if (x == *(char **)p)
            *(char **)p = y;
        else
            *(char **)(p + 8) = y;
        *(char **)y = x;
        *(char **)(x + 4) = y;
    }
    return y;
}

//  ResourceContextMapRotateRight  (sub_1_44A5C0, 0x44A5E0 - 0x44A629) -- the
//  rotate-right twin of ResourceContextMapRotateLeft (y = x->left).
//  [NOT byte-identical] placement-dependent (the high-VA sentinel global ref).
//  IDA renamed sub_1_44A5C0 -> ResourceContextMapRotateRight.
static char *ResourceContextMapRotateRight(char *x)
{
    char *y = *(char **)x;                             // y = x->left
    *(char **)x = *(char **)(y + 8);                   // x->left = y->right
    if ((*(BYTE *)(*(char **)(y + 8) + 0x15)) == 0)
        *(char **)((*(char **)(y + 8)) + 4) = x;       // y->right->parent = x
    *(char **)(y + 4) = *(char **)(x + 4);             // y->parent = x->parent
    if (x == *(char **)(*(char **)g_dword_20B7508 + 4))    // x was the root
    {
        *(char **)(*(char **)g_dword_20B7508 + 4) = y;
        *(char **)(y + 8) = x;
        *(char **)(x + 4) = y;
    }
    else
    {
        char *p = *(char **)(x + 4);
        if (x == *(char **)(p + 8))
            *(char **)(p + 8) = y;
        else
            *(char **)p = y;
        *(char **)(y + 8) = x;
        *(char **)(x + 4) = y;
    }
    return y;
}

//  ResourceContextMapValueCopy  (sub_1_44D870, 0x44D890 - 0x44D8D8) -- the
//  map node's {key, value} slot copy (3 call sites): dst[0..1] <- src[0..1]
//  and the value's refcount (+4) bumped when non-null.
//  __usercall in the original (the dst in EDX, the src on the stack, `retn 4`);
//  result in EAX (= dst).  [NOT byte-identical] placement-dependent (the
//  InterlockedIncrement IAT call + the security-cookie prologue).
//  IDA renamed sub_1_44D870 -> ResourceContextMapValueCopy.
static void *ResourceContextMapValueCopy(void *dst, void *src)
{
    int *d = (int *)dst;
    int *s = (int *)src;
    int v;

    d[0] = s[0];
    v = s[1];
    d[1] = v;
    if (v != 0)
        InterlockedIncrement((volatile LONG *)((char *)v + 4));
    return dst;
}

//  ResourceContextMapInsertNode  (sub_1_44B730, 0x44B740 - 0x44B9C9, 649 B) --
//  the node build + link + red-black insert fix-up over the global map.
//  __userpurge in the original (the parent / link site in EAX, the out pair,
//  the side flag and the {key, value} pair on the stack, `retn 0Ch`).
//  Refuses at count >= 0x1FFFFFFE, LHAlloc's the 24-byte RED node (the
//  sentinel as both children, the {key, value} pair copied out of `pair` with
//  the value AddRef'd), bumps the count, and links the node: as the whole tree
//  when `parent` is the sentinel, otherwise as the parent's left child
//  (side != 0, refreshing the leftmost) or right child (side == 0, refreshing
//  the rightmost).  Then the MSVC insert fix-up: while the parent is red, the
//  inner-nephew rotation pair (the original's "i = parent" trick before each
//  rotate) or the all-red-uncle recolor + climb, and finally the forced root
//  black.  Writes {g_dword_20B74F0, node} to the out pair (returned).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to LHAlloc /
//  the rotations / the value copy and the security-cookie prologue).
//  IDA renamed sub_1_44B730 -> ResourceContextMapInsertNode.
static char **ResourceContextMapInsertNode(char *parent, char **out, int side,
                                           char **pair)
{
    char *sentinel = (char *)g_dword_20B7508;
    char *node;

    if (g_dword_20B750C >= 0x1FFFFFFEu)
        ResourceContextMapTooLong();                   // does not return

    node = (char *)LHAlloc(24);
    if (node != 0)
    {
        *(char **)node = sentinel;                     // left
        *(char **)(node + 4) = parent;                 // parent
        ResourceContextMapValueCopy(node + 0x0C, pair); // the {key, value} pair
        *(char **)(node + 8) = sentinel;               // right
        *(BYTE *)(node + 0x14) = 0;                    // red
        *(BYTE *)(node + 0x15) = 0;                    // not a sentinel
    }
    g_dword_20B750C += 1;                              // the count bump

    if (parent == sentinel)
    {
        *(char **)(sentinel + 4) = node;               // the new root
        *(char **)sentinel = node;                     // the new leftmost
        *(char **)(sentinel + 8) = node;               // the new rightmost
    }
    else if (side != 0)
    {
        *(char **)parent = node;                       // parent->left = node
        if (parent == *(char **)sentinel)              // parent was the leftmost
            *(char **)sentinel = node;
    }
    else
    {
        *(char **)(parent + 8) = node;                 // parent->right = node
        if (parent == *(char **)(sentinel + 8))        // parent was the rightmost
            *(char **)(sentinel + 8) = node;
    }

    // The MSVC insert fix-up: climb while the parent is red.  `i` tracks the
    // (possibly re-rotated) child; the original keeps the child pointer in a
    // register and re-reads the parent through i+4 after each rotation.
    {
        char *i = node;
        for (;;)
        {
            char *P = *(char **)(i + 4);               // the parent
            char *G;
            char *U;
            if (*(BYTE *)(P + 0x14) != 0)              // black (or the sentinel)
                break;
            G = *(char **)(P + 4);                     // the grandparent
            if (P == *(char **)G)                      // P is G's left child
            {
                U = *(char **)(G + 8);                 // the uncle
                if (*(BYTE *)(U + 0x14) != 0)          // the uncle is black
                {
                    if (i == *(char **)(P + 8))        // the right-left case
                    {
                        i = P;
                        ResourceContextMapRotateLeft(P);
                    }
                    {                                  // the parent is re-read
                        char *P2 = *(char **)(i + 4);
                        char *G2 = *(char **)(P2 + 4);
                        *(BYTE *)(P2 + 0x14) = 1;      // black
                        *(BYTE *)(G2 + 0x14) = 0;      // red
                        ResourceContextMapRotateRight(G2);
                    }
                    continue;
                }
            }
            else                                       // P is G's right child
            {
                U = *(char **)G;                       // G->left = the uncle
                if (*(BYTE *)(U + 0x14) != 0)
                {
                    if (i == *(char **)P)              // the left-right case
                    {
                        i = P;
                        ResourceContextMapRotateRight(P);
                    }
                    {                                  // the parent is re-read
                        char *P2 = *(char **)(i + 4);
                        char *G2 = *(char **)(P2 + 4);
                        *(BYTE *)(P2 + 0x14) = 1;      // black
                        *(BYTE *)(G2 + 0x14) = 0;      // red
                        ResourceContextMapRotateLeft(G2);
                    }
                    continue;
                }
            }
            // The all-red-uncle case: recolor and climb to the grandparent.
            *(BYTE *)(P + 0x14) = 1;
            *(BYTE *)(U + 0x14) = 1;
            *(BYTE *)(G + 0x14) = 0;
            i = G;
        }
        *(BYTE *)(*(char **)(*(char **)g_dword_20B7508 + 4) + 0x14) = 1;  // root black
    }

    *(char **)((char *)out + 4) = node;                // out[1] = the node
    *(char **)out = (char *)g_dword_20B74F0;           // out[0] = the head tag
    return out;
}

//  ResourceContextMapIterPrev  (sub_1_44D100, 0x44D120 - 0x44D197) -- step a
//  {tag, node} iterator back to its in-order predecessor (in place).
//  thiscall in the original (the iterator address in ESI, plain retn): the tag
//  (iter[0]) must be non-zero.  A sentinel node steps to the tree's rightmost;
//  a node with a real left child steps to the rightmost node of its left
//  subtree; otherwise the walk climbs the parent chain (+0x04) to the first
//  ancestor the node is not the left child of (the sentinel when the node was
//  the leftmost).
//  [NOT byte-identical] placement-dependent (the __invalid_parameter_noinfo
//  IAT-slot calls).
//  IDA renamed sub_1_44D100 -> ResourceContextMapIterPrev.
static void ResourceContextMapIterPrev(char **iter)
{
    char *node;

    if (*(char **)iter == 0)
        F3InvalidParam();
    node = iter[1];
    if (*(BYTE *)(node + 0x15) != 0)                   // the sentinel
    {
        node = *(char **)(node + 8);                   // the rightmost
        iter[1] = node;
        if (*(BYTE *)(node + 0x15) == 0)
            return;                                    // a real node
        F3InvalidParam();                              // the empty map
        return;
    }
    {
        char *left = *(char **)node;
        if (*(BYTE *)(left + 0x15) != 0)               // no left child: climb
        {
            char *cur = node;
            char *anc = *(char **)(node + 4);
            while (*(BYTE *)(anc + 0x15) == 0)
            {
                if (cur != *(char **)anc)              // cur is not anc->left
                    break;
                cur = anc;
                anc = *(char **)(anc + 4);
            }
            if (*(BYTE *)(cur + 0x15) != 0)
            {
                F3InvalidParam();
                return;                                // no store on this path
            }
            iter[1] = anc;
        }
        else                                           // the left subtree's rightmost
        {
            char *j = *(char **)(left + 8);
            while (*(BYTE *)(j + 0x15) == 0)
            {
                left = j;
                j = *(char **)(j + 8);
            }
            iter[1] = left;
        }
    }
}

//  ResourceContextMapIterNext  (sub_1_44C4B0, 0x44C4D0 - 0x44C531) -- advance
//  a {tag, node} iterator to its in-order successor (in place); the mirror of
//  ResourceContextMapIterPrev.  10 call sites across the 0x44xxxx / 0x19C1xxxx
//  clusters.  The tag (iter[0]) must be non-zero and the node (iter[1]) must
//  not be the sentinel; a real right child gives the leftmost node of that
//  right subtree, otherwise the parent chain is climbed.
//  [NOT byte-identical] placement-dependent (the __invalid_parameter_noinfo
//  IAT-slot calls).
//  IDA renamed sub_1_44C4B0 -> ResourceContextMapIterNext.
static void ResourceContextMapIterNext(char **iter)
{
    char *node;

    if (*(char **)iter == 0)
        F3InvalidParam();
    node = iter[1];
    if (*(BYTE *)(node + 0x15) != 0)                   // the sentinel
    {
        F3InvalidParam();
        return;
    }
    {
        char *right = *(char **)(node + 8);
        if (*(BYTE *)(right + 0x15) == 0)              // a real right child
        {
            char *cur = right;
            while (*(BYTE *)(*(char **)cur + 0x15) == 0)
                cur = *(char **)cur;
            iter[1] = cur;
        }
        else
        {
            char *anc = *(char **)(node + 4);
            for (;;)
            {
                if (*(BYTE *)(anc + 0x15) != 0)
                    break;                             // the ancestor is the sentinel
                if (iter[1] != *(char **)(anc + 8))
                    break;                             // the node is not the right child
                iter[1] = anc;
                anc = *(char **)(anc + 4);
            }
            iter[1] = anc;
        }
    }
}

//  ResourceContextMapIterEqual  (sub_1_44ABE0, 0x44AD00 - 0x44AD1D) -- compare
//  two {tag, node} iterators for node equality: the tag (a[0]) must be
//  non-zero and equal to b's tag; returns a[1] == b[1].  __usercall in the
//  original (a in EDI, b in ESI, the result in AL).
//  [NOT byte-identical] placement-dependent (the __invalid_parameter_noinfo
//  IAT-slot call).
//  IDA renamed sub_1_44ABE0 -> ResourceContextMapIterEqual.
static int ResourceContextMapIterEqual(char **a, char **b)
{
    if (*(char **)a == 0 || *(char **)a != *(char **)b)
        F3InvalidParam();
    return a[1] == b[1];
}

//  ResourceContextMapLowerBoundInsert  (sub_1_44B520, 0x44B540 - 0x44B60E) --
//  the lower-bound find-or-insert at the descent's landing node.
//  __userpurge in the original (the 12-byte out struct in EDI, the {key, value}
//  pair on the stack, `retn 4`; the result in EAX = the out struct).  The out
//  struct is {tag +0x00, node +0x04, inserted +0x08}.
//  Descends from the sentinel's root (left while the key is below the node's),
//  tracking the last real node and the last direction.  When the key sorts left
//  of the landing node's key: at the leftmost the node links in as its left
//  child; otherwise ResourceContextMapIterPrev steps back and, when the
//  predecessor's key already covers the key, the position is the predecessor
//  with inserted = 0.  Otherwise (the key sorts right, or the predecessor does
//  not cover it) the landing node's key test picks the position (inserted = 0)
//  or links the node under the landing node with the descent's own side.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the
//  insert / prev helpers + the security-cookie prologue).
//  IDA renamed sub_1_44B520 -> ResourceContextMapLowerBoundInsert.
static char **ResourceContextMapLowerBoundInsert(char **out, char **pair)
{
    char *sentinel = (char *)g_dword_20B7508;
    char *node = *(char **)(sentinel + 4);             // the root
    char *last = sentinel;
    int side = 1;
    unsigned int key = (unsigned int)((int *)pair)[0];

    if (*(BYTE *)(node + 0x15) == 0)                   // a non-empty map
    {
        do
        {
            last = node;
            side = (key < (unsigned int)((int *)node)[3]);
            node = side ? *(char **)node : *(char **)(node + 8);
        } while (*(BYTE *)(node + 0x15) == 0);
    }
    if (side != 0)
    {
        char *leftmost = *(char **)sentinel;
        char *owner = (char *)g_dword_20B74F0;
        if (owner == 0)
            F3InvalidParam();
        if (last != leftmost)                          // not the leftmost
        {
            char *it[2];
            it[0] = owner;
            it[1] = last;
            ResourceContextMapIterPrev(it);             // it[1] = the predecessor
            if ((unsigned int)((int *)it[1])[3] >= key) // it already covers the key
            {
                *(char **)out = owner;
                *(char **)((char *)out + 4) = it[1];
                *(BYTE *)((char *)out + 8) = 0;
                return out;
            }
        }
    }
    else if ((unsigned int)((int *)last)[3] >= key)
    {
        *(char **)out = (char *)g_dword_20B74F0;
        *(char **)((char *)out + 4) = last;
        *(BYTE *)((char *)out + 8) = 0;
        return out;
    }
    {
        char *scratch[2];
        char **r = ResourceContextMapInsertNode(last, scratch, side, pair);
        *(char **)out = *(char **)r;
        *(char **)((char *)out + 4) = *(char **)((char *)r + 4);
        *(BYTE *)((char *)out + 8) = 1;
        return out;
    }
}

//  ResourceContextMapReselect  (0x44A2C0 - 0x44A442)  -- the context-map
//  hinted-insert / lower-bound dispatcher behind ResourceContextMeshSlot
//  (1 call site).  stdcall `retn 10h` (four stack args, returns a1): a1 = the
//  8-byte out pair, a2 = the {key, value} source pair, a3 = the hint (the map
//  head tag, re-asserted on the interior-anchor path) and a4 = the anchor node
//  from the tree walk.  The empty map links the node at the sentinel; at the
//  leftmost the key either sorts right (the ResourceContextMapLowerBoundInsert
//  path) or links as the leftmost's left child; at the sentinel the rightmost
//  either covers the key (the lower-bound path) or takes the node as its right
//  child; on an interior anchor a key before the anchor's steps the iterator
//  back through ResourceContextMapIterPrev (the node links as the anchor's left
//  child, or as the predecessor's right child when the predecessor has no right
//  subtree, and a covering predecessor falls back to the anchor's own key test),
//  a key after the anchor's advances it through ResourceContextMapIterNext (the
//  node links as the anchor's right child, or as the successor's left child when
//  the anchor has a right subtree) and a key the anchor already covers hands
//  over to the lower-bound path.  Writes {g_dword_20B74F0, node} to the out
//  pair.  [NOT byte-identical] placement-dependent (the relative E8 calls into
//  the cluster + the F3InvalidParam no-op + the security-cookie prologue).
//  IDA renamed sub_44A2C0 -> ResourceContextMapReselect.
static int **ResourceContextMapReselect(int **outBuf, int **pair, int *px,
                                        int *py)
{
    char **out = (char **)outBuf;
    char *anchor = (char *)py;
    unsigned int key = (unsigned int)((int *)pair)[0];

    if (g_dword_20B750C == 0)                          // the empty map
    {
        ResourceContextMapInsertNode((char *)g_dword_20B7508, out, 1,
                                     (char **)pair);
        return outBuf;
    }
    if (px != 0 && px != (int *)g_dword_20B74F0)
        F3InvalidParam();                              // the hint must be the head
    if (anchor == *(char **)(*(char **)g_dword_20B7508))   // the leftmost
    {
        if (key >= (unsigned int)((int *)anchor)[3])
            goto lower_bound;
        ResourceContextMapInsertNode(anchor, out, 1, (char **)pair);
        return outBuf;
    }
    // The original re-checks the hint and re-reads the sentinel here.
    if (px != 0 && px != (int *)g_dword_20B74F0)
        F3InvalidParam();
    if (anchor == (char *)g_dword_20B7508)             // past the end
    {
        char *rightmost = *(char **)((char *)g_dword_20B7508 + 8);
        if ((unsigned int)((int *)rightmost)[3] >= key)
            goto lower_bound;
        ResourceContextMapInsertNode(rightmost, out, 0, (char **)pair);
        return outBuf;
    }
    if (key < (unsigned int)((int *)anchor)[3])
    {
        // The key sorts before the anchor: the predecessor decides.
        char *it[2];
        char *prev;
        it[0] = (char *)px;
        it[1] = anchor;
        ResourceContextMapIterPrev(it);
        prev = it[1];
        if ((unsigned int)((int *)prev)[3] < key)
        {
            if (*(BYTE *)(*(char **)(prev + 8) + 0x15) == 0)  // a real right child
            {
                ResourceContextMapInsertNode(anchor, out, 1, (char **)pair);
                return outBuf;
            }
            ResourceContextMapInsertNode(prev, out, 0, (char **)pair);
            return outBuf;
        }
        // The predecessor covers the key: fall through to the anchor's own key
        // test (the original merges the two paths here).
    }
    if (key >= (unsigned int)((int *)anchor)[3])
        goto lower_bound;
    {
        // The key sorts after the anchor: the successor decides.
        char *it[2];
        char *other[2];
        char *succ;
        it[0] = (char *)px;
        it[1] = anchor;
        ResourceContextMapIterNext(it);
        succ = it[1];
        other[0] = (char *)g_dword_20B74F0;
        other[1] = (char *)g_dword_20B7508;
        if (!ResourceContextMapIterEqual(other, it) &&
            key >= (unsigned int)((int *)succ)[3])
            goto lower_bound;
        if (*(BYTE *)(*(char **)(anchor + 8) + 0x15) != 0)  // the sentinel right child
        {
            ResourceContextMapInsertNode(anchor, out, 0, (char **)pair);
            return outBuf;
        }
        ResourceContextMapInsertNode(succ, out, 1, (char **)pair);
        return outBuf;
    }

lower_bound:
    {
        char *lb[3];
        ResourceContextMapLowerBoundInsert(lb, (char **)pair);
        outBuf[0] = (int *)lb[0];
        outBuf[1] = (int *)lb[1];
        return outBuf;
    }
}

//  ResourceContextTreeFind  (0x44A450 - 0x44A489)  -- descend the
//  resource-context tree for `keyPtr`: node = *(head+4), and while the node
//  is not a leaf (node+0x15 == 0) it steps left (node+0) when node+0xC >=
//  *keyPtr (remembering the node as `last`) or right (node+8) otherwise.
//  Writes {g_dword_20B74F0, last} to the out pair.  __userpurge in the
//  original (the out pair in EAX, the key pointer on the stack, `retn 4`);
//  2 call sites.  [NOT byte-identical] placement-dependent (the high-VA
//  0x20B74F0 / 0x20B7548 global refs and the original's per-iteration
//  `push esi` argument re-read).
static void ResourceContextTreeFind(int *keyPtr, int **outNode, int **outLast)
{
    int *head = g_dword_20B7548;
    int *node = *(int **)((char *)head + 4);
    int *last = head;
    unsigned int key = (unsigned int)*keyPtr;
    while (*(unsigned char *)((char *)node + 0x15) == 0)
    {
        if ((unsigned int)*(int *)((char *)node + 0xC) >= key)
        {
            last = node;
            node = *(int **)node;                    // left
        }
        else
            node = *(int **)((char *)node + 8);      // right
    }
    *outNode = g_dword_20B74F0;
    *outLast = last;
}

//  ResourceContextPairSelect  (0x449140 - 0x4491BC)  -- select the
//  {node, context} pair for `keyPtr`: run ResourceContextTreeFind, assert
//  the pair's +0 word (non-null and == g_dword_20B74F0, F3InvalidParam
//  otherwise), then fall back to the global pair {g_dword_20B74F0,
//  g_dword_20B7548} when the found context is the current one
//  (pair+4 == g_dword_20B7548) or when *keyPtr < (pair+4)->+0xC; otherwise
//  keep the found pair.  Writes the selected pair to the out words.
//  6 call sites in the 0x19C1xxx cluster.  [NOT byte-identical]
//  placement-dependent (the E8 calls + the F3InvalidParam no-op).
static void ResourceContextPairSelect(int *keyPtr, int **outX, int **outY)
{
    int *px;
    int *py;
    ResourceContextTreeFind(keyPtr, &px, &py);
    if (px == 0 || px != g_dword_20B74F0)
        F3InvalidParam();
    if (py == g_dword_20B7548 ||
        (unsigned int)*keyPtr < (unsigned int)*(int *)((char *)py + 0xC))
    {
        px = g_dword_20B74F0;
        py = g_dword_20B7548;
    }
    *outX = px;
    *outY = py;
}

//  ResourceContextMeshSlot  (0x448C50 - 0x448CF2)  -- the per-key current-mesh
//  slot getter (6 call sites in the 0x19C1xxx cluster): thiscall (the key
//  pointer in ECX).  Selects the context pair like ResourceContextPairSelect,
//  but when the global fallback applies it instead runs the deep
//  ResourceContextMapReselect over the {key, 0} pair (releasing the old pair
//  +4 slot via RefSlotRelease4), asserts the resulting +0 word (deref + the
//  +0x18 comparison, F3InvalidParam paths) and returns (pair+4) + 0x10 -- the
//  context's current-mesh slot.  [NOT byte-identical] placement-dependent
//  (the E8 calls; the out pair is pre-zeroed because the original's stack
//  scratch only matters on the assert paths).
static void *ResourceContextMeshSlot(int *keyPtr)
{
    int *px;
    int *py;
    ResourceContextTreeFind(keyPtr, &px, &py);
    if (px == 0 || px != g_dword_20B74F0)
        F3InvalidParam();
    if (py == g_dword_20B7548 ||
        (unsigned int)*keyPtr < (unsigned int)*(int *)((char *)py + 0xC))
    {
        int *outBuf[2];
        outBuf[0] = 0;                               // pre-zeroed (see above)
        outBuf[1] = 0;
        int *pairBuf[2];
        pairBuf[0] = (int *)*keyPtr;                 // the pair becomes {key, 0}
        pairBuf[1] = 0;
        int **r = ResourceContextMapReselect(outBuf, pairBuf, px, py);
        px = r[0];
        py = r[1];
        RefSlotRelease4((void **)pairBuf);
    }
    int *chk;
    if (px == 0) { F3InvalidParam(); chk = 0; }
    else chk = *(int **)px;
    if (py == (int *)(*(int *)((char *)chk + 0x18)))
        F3InvalidParam();
    return (char *)py + 0x10;
}

//  ResourceInfoMeshAcquire  (0x19C1690 - 0x19C1854)  -- the acquire step of
//  the VM material-callee chain (the target of this port; formerly sub_19C1690).
//  thiscall: the key pointer in ECX, the int** out slot on the stack; returns
//  the out slot.  The body: null the out slot; select the context pair
//  (ResourceContextPairSelect) and assert its +0 word; then --
//   * the key's context is the current one (pair+4 == g_dword_20B7548):
//     build a fresh CResourceInfoMesh -- LHAlloc(0xE0) and, on success,
//     ResourceInfoMeshCtor over it (the alloc result is the ctor's EAX
//     object, the key the stack argument); release the old out slot (the
//     _InterlockedDecrement(+4) / vtable[1] idiom; always null here since the
//     slot was just zeroed) and store the new mesh;
//     then update the context's current-mesh slot (ResourceContextMeshSlot):
//     release the old slot pointer on mismatch (same idiom, nulling the slot),
//     store the mesh and _InterlockedIncrement its +4 refcount;
//   * otherwise (a different context): assert through the pair's +0 deref
//     (the +0x18 comparison), then swap the out slot to the context's cached
//     current mesh (*(pair+4 + 0x10)) with the same release / AddRef idiom.
//  [NOT byte-identical] placement-dependent (the relative E8 calls into the
//  cluster + the F3InvalidParam no-op + the lock-prefixed refcount idiom).
//  IDA renamed sub_19C1690 -> ResourceInfoMeshAcquire.
static int **ResourceInfoMeshAcquire(int *keyPtr, int **outSlot)
{
    *outSlot = 0;
    int *px;
    int *py;
    ResourceContextPairSelect(keyPtr, &px, &py);
    int *cur = g_dword_20B7548;
    if (px == 0 || px != g_dword_20B74F0)
        F3InvalidParam();
    if (py == cur)
    {
        // the current context: build a fresh mesh and make it current
        void *mesh = 0;
        void *p = LHAlloc(0xE0);
        if (p != 0)
            mesh = ResourceInfoMeshCtor(p, keyPtr);
        void *old = *outSlot;                        // (always null here)
        if (old != 0)
        {
            if (InterlockedDecrement((volatile LONG *)((char *)old + 4)) == 0)
                ((void (__thiscall **)(void *))*(void **)old)[1](old);   // vtable[1] (the original's [vt+4])
            *outSlot = 0;
        }
        *outSlot = (int *)mesh;
        int **slot = (int **)ResourceContextMeshSlot(keyPtr);
        int *curMesh = *slot;
        if (curMesh != *outSlot)
        {
            if (curMesh != 0)
            {
                if (InterlockedDecrement((volatile LONG *)((char *)curMesh + 4)) == 0)
                    ((void (__thiscall **)(void *))*(void **)curMesh)[1](curMesh);   // vtable[1] (the original's [vt+4])
                *slot = 0;
            }
            *slot = (int *)mesh;
            if (mesh != 0)
                InterlockedIncrement((volatile LONG *)((char *)mesh + 4));
        }
    }
    else
    {
        // a different context: reuse its cached current mesh
        int *chk;
        if (px == 0) { F3InvalidParam(); chk = 0; }
        else chk = *(int **)px;
        if (py == (int *)(*(int *)((char *)chk + 0x18)))
            F3InvalidParam();
        int *curMesh = *outSlot;
        int *want = *(int **)((char *)py + 0x10);
        if (curMesh != want)
        {
            if (curMesh != 0)
            {
                if (InterlockedDecrement((volatile LONG *)((char *)curMesh + 4)) == 0)
                    ((void (__thiscall **)(void *))*(void **)curMesh)[1](curMesh);   // vtable[1] (the original's [vt+4])
                *outSlot = 0;
            }
            *outSlot = want;
            if (want != 0)
                InterlockedIncrement((volatile LONG *)((char *)want + 4));
        }
    }
    return outSlot;
}

// KoreMaterialFloatStore  (0x19D1CB0 - 0x19D1D54)  -- the a5<=0 path's
// variadic material-FLOAT store.  cdecl, variadic: (char a1, int a2, int a3,
// ...).  The body: va_start(va, a3); v6[1] = a3; sub_19C1690(&v6) (the
// shared-slot retain/swap: LHAlloc(224) + the sub_197FE10 allocator chain +
// the old-slot InterlockedDecrement / vtable-dispatch idiom); v3 = ResourceMeshSlotQuery(a1:
// 0, a2: v6[0], a3: 0) (the slot query over the 3-wide array at a2+184); the
// held result (v6[0]) gets the _InterlockedDecrement refcount idiom (on 0,
// thiscall vtable[1](v6[0])); then if (v3 != 0) return sub_431FF0(a2=a2,
// a2=va) (the string path: RefSharedSlot + SharedSlotCrc32 + sub_433360 /
// sub_433300 + the float-into-slot write) else return the result.
// The body is now wired to the real chain: sub_19C1690 is implemented as
// ResourceInfoMeshAcquire (above, thiscall with the key pointer in ECX) and
// sub_1980490 is implemented as ResourceMeshSlotQuery (below); the
// deep-chain tail (sub_431FF0) is implemented as KoreMaterialParamFloatStore
// (below, with the shared material-parameter store cluster).
// [NOT byte-identical] placement-dependent (relative E8
// calls into the VM callee chain) and the variadic tail.
//
// ============================================================
//  The mesh-slot query cluster behind the VM material-store chain
//  (KoreMaterialFloatStore -> sub_1980490).  ResourceMeshSlotQuery resolves a
//  CResourceInfoMesh's +0xB8 3-element slot array and returns the active
//  sub-object for a (clamped) index, lazily resolving the slot through
//  ResourceMeshSlotRef and falling back to a first-active scan.  The deep
//  populate/load helpers (ResourceMeshSlotPopulate / ResourceMeshSlotLoad /
//  MeshSubTableCopy184 / MeshSubTableCopy220) remain [remaining stubs] -- as
//  in the rest of the deep chain they are documented no-ops in this build.
// ============================================================

//  MeshField28Ref  (0x440C40 - 0x440C44)  -- the 2-instruction getter
//  `return [obj + 0x28]` (17 call sites; a generic field-0x28 accessor).
//  __usercall in the original (the object in EAX).  In ResourceMeshSlotQuery
//  its result is discarded (a pure getter).  [NOT byte-identical]
//  placement-dependent.
static int MeshField28Ref(int *obj)
{
    return *(int *)((char *)obj + 0x28);
}

//  MeshSubTableCopy184  (0x193BBC0 - 0x193BCAC)  -- the per-entry copy of a
//  184-byte sub-table element (ResourceMeshActivateFrom's first loop).
//  __stdcall (2 pointer args; `retn 8`).  [remaining stub] the deep chain is
//  not implemented in this build, so the copy is a documented no-op.
static int __stdcall MeshSubTableCopy184(int *dst, int *src)
{ (void)dst; (void)src; return 0; }

//  MeshSubTableCopy220  (0x193A020 - 0x193A119)  -- the per-entry copy of a
//  220-byte sub-table element (ResourceMeshActivateFrom's second loop).
//  __stdcall (2 pointer args; `retn 8`).  [remaining stub] the deep chain is
//  not implemented in this build, so the copy is a documented no-op.
static int __stdcall MeshSubTableCopy220(int *dst, int *src)
{ (void)dst; (void)src; return 0; }

//  ResourceMeshActivateFrom  (0x1981FD0 - 0x1982053)  -- activate `obj` (set
//  its +0x46 "active" byte) seeding its sub-tables from `other`: for each of
//  obj[44] 184-byte entries copy the matching `other` entry (found by the
//  entry's +176 index word) via MeshSubTableCopy184, then the same for obj[48]
//  220-byte entries (+216 index) via MeshSubTableCopy220.  __userpurge in the
//  original (obj in ESI, other on the stack).  The result (the last copy's
//  return) is unused by the caller.
//  [NOT byte-identical] placement-dependent (the E8 calls).
static int ResourceMeshActivateFrom(int *obj, int *other)
{
    int result = 0;
    if (other != 0 && *(unsigned char *)((char *)obj + 0x46) == 0)
    {
        if (obj != other)
        {
            char *base1 = (char *)*(int *)((char *)obj + 96);
            char *base2 = (char *)*(int *)((char *)other + 96);
            int count1 = *(int *)((char *)obj + 44);
            for (int i = 0; i < count1; i++)
            {
                int off = i * 184;
                int index = *(int *)(base1 + off + 176);
                result = MeshSubTableCopy184((int *)(base1 + off),
                                             (int *)(base2 + 184 * index));
            }
            char *q1 = (char *)*(int *)((char *)obj + 100);
            char *q2 = (char *)*(int *)((char *)other + 100);
            int count2 = *(int *)((char *)obj + 48);
            for (int j = 0; j < count2; j++)
            {
                int off = j * 220;
                int index = *(int *)(q1 + off + 216);
                result = MeshSubTableCopy220((int *)(q1 + off),
                                             (int *)(q2 + 220 * index));
            }
        }
        *(unsigned char *)((char *)obj + 0x46) = 1;
    }
    return result;
}

//  ResourceMeshForEachEntry  (0x1A0BBB0 - 0x1A0BC09)  -- iterate the pointer
//  vector at obj+0x14..obj+0x18 and, for each entry whose pointer's low bit
//  is clear (untagged), call its vtable[8] (offset 0x20).  The redundant
//  per-iteration bounds checks are the original's std::vector-style operator[]
//  guards (F3InvalidParam; never fire).  __usercall in the original (obj in
//  ESI).  [NOT byte-identical] placement-dependent.
static void ResourceMeshForEachEntry(int *obj)
{
    char *begin = (char *)*(int *)((char *)obj + 20);
    char *end = (char *)*(int *)((char *)obj + 24);
    unsigned int count = ((unsigned int)(end - begin)) >> 2;
    for (unsigned int i = 0; i < count; i++)
    {
        int *slotWord = (int *)(begin + i * 4);
        if ((*(unsigned char *)slotWord & 1) == 0)
        {
            int *elem = (int *)*slotWord;
            void (__thiscall *vt8)(void *) =
                *(void (__thiscall **)(void *))((*(int *)elem) + 0x20);
            vt8(elem);
        }
    }
}

//  ResourceMeshSlotPopulate  (0x197FC20 - 0x197FD88)  -- ResourceMeshSlotRef's
//  lazy populate step (the sub_180AE00 stream re-open over the +0x28 data
//  source + the sub_197EF30 / sub_44A700 reselect).  __userpurge in the
//  original (obj in ESI, index on the stack).  [remaining stub] the deep chain
//  is not implemented in this build, so the populate is a no-op.
static int ResourceMeshSlotPopulate(int *obj, int index)
{ (void)obj; (void)index; return 0; }

//  ResourceMeshSlotLoad  (0x197FF90 - 0x19802EB)  -- ResourceMeshSlotRef's
//  lazy load step (the LHAlloc(164) + sub_1982710 mesh-instance build over the
//  +0xB8 / +0xC4 sub-arrays, the vtable[3] gates and the trailing
//  ResourceMeshForEachEntry).  __thiscall in the original (obj in ECX, index +
//  flag on the stack).  [remaining stub] the deep chain is not implemented in
//  this build, so the load is a no-op.
static int ResourceMeshSlotLoad(int *obj, int index, int flag)
{ (void)obj; (void)index; (void)flag; return 0; }

//  ResourceMeshSlotReady  (0x197EE00 - 0x197EE3A)  -- the readiness probe
//  behind ResourceMeshSlotRef: true when obj[52] (the +0xD0 cache) or the
//  per-index obj[index*4+196] entry is non-null and its vtable[3] (offset 0xC)
//  returns 1.  __userpurge in the original (obj in ESI, index on the stack).
//  [NOT byte-identical] placement-dependent.
static int ResourceMeshSlotReady(int *obj, int index)
{
    int *p = *(int **)((char *)obj + 0xD0);
    if (p != 0)
    {
        int (__thiscall *vt3)(void *) =
            *(int (__thiscall **)(void *))((*(int *)p) + 0xC);
        if (vt3(p) == 1)
            return 1;
    }
    int *q = *(int **)((char *)obj + index * 4 + 196);
    if (q != 0)
    {
        int (__thiscall *vt3)(void *) =
            *(int (__thiscall **)(void *))((*(int *)q) + 0xC);
        if (vt3(q) == 1)
            return 1;
    }
    return 0;
}

//  ResourceMeshSlotRef  (0x1980360 - 0x198048B)  -- the lazy slot resolver
//  (the core of the mesh-slot query; formerly sub_1980350).  __thiscall
//  (obj in ECX, index + flag on the stack; `retn 8`): returns the address of
//  the index-th slot (obj + index*4 + 0xB8).  When that slot is empty and the
//  object's vtable[8] (offset 0x20) reports no lazy load (== 0):
//   * index <= 0 or obj[index*4+116] != 0: run the lazy-load chain --
//     ResourceMeshSlotPopulate when both obj[52] and obj[index*4+196] are
//     null, ResourceMeshSlotLoad(.., 0) when ResourceMeshSlotReady, and
//     ResourceMeshSlotLoad(.., 1) when flag == 1 and one of those two is set;
//   * otherwise (index > 0 and obj[index*4+116] == 0): inherit slot[index-1]
//     -- recurse, then the shared-ptr assign idiom (_InterlockedDecrement the
//     old + vtable[1] release on zero, store the inherited pointer,
//     _InterlockedIncrement its +4).
//  [NOT byte-identical] placement-dependent (the relative E8 calls, the
//  stack-cookie frame and the lock-prefixed refcount idiom).
//  IDA renamed sub_1980350 -> ResourceMeshSlotRef.
static int **ResourceMeshSlotRef(int *obj, int index, int flag)
{
    int **slotPtr = (int **)((char *)obj + index * 4 + 0xB8);
    int (__thiscall *vf8)(void *, int) =
        *(int (__thiscall **)(void *, int))((*(int *)obj) + 0x20);
    if (*slotPtr == 0 && vf8(obj, index) == 0)
    {
        if (index <= 0 || *(int *)((char *)obj + index * 4 + 116) != 0)
        {
            if (*(int *)((char *)obj + 0xD0) == 0 &&
                *(int *)((char *)obj + index * 4 + 196) == 0)
                ResourceMeshSlotPopulate(obj, index);
            if (ResourceMeshSlotReady(obj, index))
                ResourceMeshSlotLoad(obj, index, 0);
            if (flag == 1 &&
                (*(int *)((char *)obj + 0xD0) != 0 ||
                 *(int *)((char *)obj + index * 4 + 196) != 0))
                ResourceMeshSlotLoad(obj, index, 1);
        }
        else
        {
            int **prev = ResourceMeshSlotRef(obj, index - 1, flag);
            int *cur = *slotPtr;
            int *nxt = *prev;
            if (cur != nxt)
            {
                if (cur != 0)
                {
                    if (InterlockedDecrement((volatile LONG *)((char *)cur + 4)) == 0)
                        (*(void (__thiscall **)(void *))((*(int *)cur) + 4))(cur);
                    *slotPtr = 0;
                }
                *slotPtr = nxt;
                if (nxt != 0)
                    InterlockedIncrement((volatile LONG *)((char *)nxt + 4));
            }
        }
    }
    return slotPtr;
}

//  ResourceMeshSlotQuery  (0x1980490 - 0x198053D)  -- the mesh-slot query over
//  the CResourceInfoMesh's +0xB8 3-element slot array (the second call of the
//  material-store chain; formerly sub_1980490).  __userpurge (flag in ECX,
//  mesh in EDI, index on the stack; returns in EAX): clamp index into
//  [0, mesh[0x70]-1], resolve the slot via ResourceMeshSlotRef, and return the
//  active sub-object --
//   * slot present and active (+0x46 != 0): return it;
//   * slot present but inactive: resolve slot 0; if slot 0 is active, seed the
//     slot from it (ResourceMeshActivateFrom) + ResourceMeshForEachEntry, then
//     return the slot's object; else fall through;
//   * slot empty (or the fall-through): scan slots[0..2] for the first active
//     one and return it, else 0.
//  The three MeshField28Ref calls are the original's sub_1980490 ->
//  sub_440C30 calls (result discarded -- a pure getter).  [NOT byte-identical]
//  placement-dependent (the relative E8 calls).
//  IDA renamed sub_1980490 -> ResourceMeshSlotQuery.
static int ResourceMeshSlotQuery(int flag, int mesh, int index)
{
    int *mp = (int *)mesh;
    // clamp index into [0, size-1] (the original's sar/and/sub wraparound):
    //   base = max(index, 0);  clamped = base + min(size-1-base, 0)
    int size = *(int *)((char *)mp + 0x70);
    int base = index - (index & (index >> 31));          // max(index, 0)
    int w = size - 1 - base;
    int clamped = base + (w & (w >> 31));                // min(base, size-1)
    int **slot = ResourceMeshSlotRef(mp, clamped, flag);
    int *obj = *slot;
    if (obj != 0)
    {
        if (*(unsigned char *)((char *)obj + 0x46) != 0)  // active
        {
            (void)MeshField28Ref(obj);                     // (result discarded)
            return (int)obj;
        }
        (void)MeshField28Ref(obj);                         // (result discarded)
        int **slot0 = ResourceMeshSlotRef(mp, 0, flag);
        int *slot0obj = *slot0;
        if (slot0obj != 0)
        {
            ResourceMeshActivateFrom(obj, slot0obj);
            ResourceMeshForEachEntry(mp);
            (void)MeshField28Ref(obj);                     // (result discarded)
            return (int)obj;
        }
        // slot 0 empty -> fall through to the scan
    }
    // first-active scan over slots[0..2]
    for (int i = 0; i < 3; i++)
    {
        int *o = *(int **)((char *)mp + 0xB8 + i * 4);
        if (o != 0 && *(unsigned char *)((char *)o + 0x46) != 0)
        {
            (void)MeshField28Ref(o);                       // (result discarded)
            return (int)o;
        }
    }
    return 0;
}
// ============================================================
//  The material-parameter store cluster behind the VM material-store
//  chain (KoreMaterialFloatStore / KoreMaterialVec4Store -> sub_431FF0 /
//  sub_4320D0).  The chain: FNV-1a-hash the material key slot's C string
//  and find its registry entry (KoreEntryFindBySlotHash); take the entry's
//  vtable[6] parameter table; build the 16-byte parameter-name lookup key
//  (RefSharedSlot + the tail words zeroed + SharedSlotCrc32); look it up
//  in the table's bucket tree (ParamTreeDescend / ParamMapLookup); release
//  the key (ReleaseSharedSlot); and -- when the found node's descriptor
//  type word matches (1 = FLOAT, 7 = VEC4) -- write the value into the
//  entry at the descriptor's +12 offset.
// ============================================================

//  KoreEntryFindBySlotHash  (sub_1_19CE650, 0x19CE660 - 0x19CE67C, 28 B)
//  -- the registry lookup of the material-key chain.  usercall in the
//  original (the key slot in EAX, the context object on the stack).  Runs
//  the FNV-1 hash (offset basis 0x811C9DC5, prime 0x01000193) over the
//  key slot block's NUL-terminated C string (the empty string, Str1
//  0x1BD44D7, when the slot is unset) and scans the context's entry array
//  (the +0x5C pointer array, the +0x28 signed count; a non-positive count
//  returns 0 -- the original's negative-count sentinel branch through
//  dword_4_20BE328 is unreachable) for the first entry whose +4 word
//  equals the hash.  Returns the entry or 0.
//  [NOT byte-identical] placement-dependent (the relative calls and the
//  high-VA Str1 reference).
//  IDA renamed sub_1_19CE650 -> KoreEntryFindBySlotHash.
static int *KoreEntryFindBySlotHash(F3SharedBuffer **keySlot, int *ctx)
{
    const char *s = (*keySlot != 0) ? (*keySlot)->data : "";   // Str1 (0x1BD44D7)
    unsigned int h = 0x811C9DC5u;
    const char *p = s;
    for (; *p != 0; ++p)
        h = (h * 0x01000193u) ^ (unsigned char)*p;
    int count = ctx[0x28 / 4];                    // the +0x28 entry count
    if (count <= 0)
        return 0;
    int **entries = *(int ***)((char *)ctx + 0x5C);
    int i = 0;
    for (; i < count; i++)
    {
        int *e = entries[i];
        if ((unsigned int)e[1] == h)
            return e;
    }
    return 0;
}

//  ParamTreeDescend  (sub_1_433430, 0x433440 - 0x433473, 51 B)
//  -- the raw bucket-tree descent of the parameter map lookup.  userpurge
//  in the original (the 8-byte out pair in EAX, the table in ESI, the
//  16-byte key on the stack; `retn 4`).  Walks the table's bucket tree
//  (the +0x18 bucket header, the root at bucket[+4]) comparing the key's
//  +4 word (the CRC) against each node's +0x10 key word (going left on
//  >=, right otherwise) until a leaf node (the +0x1D flag byte) is
//  reached, then writes the pair {table[+0], last-internal-node (or the
//  bucket header when the root was a leaf)} into the out pair.
//  [NOT byte-identical] placement-dependent.
//  IDA renamed sub_1_433430 -> ParamTreeDescend.
static void ParamTreeDescend(int *out, int *table, int *key)
{
    int *bucket = (int *)(size_t)table[0x18 / 4];  // the +0x18 bucket header
    int *parent = bucket;
    int *node = (int *)(size_t)bucket[1];          // the root
    unsigned int search = (unsigned int)key[1];   // the key's CRC word
    while (*(unsigned char *)((char *)node + 0x1D) == 0)   // internal node
    {
        if ((unsigned int)node[0x10 / 4] >= search)        // node key >= CRC
        {
            parent = node;
            node = *(int **)node;                         // left child
        }
        else
            node = *(int **)((char *)node + 8);           // right child
    }
    out[0] = table[0];
    out[1] = (int)(size_t)parent;
}

//  ParamMapLookup  (sub_1_433350, 0x433360 - 0x4333DB, 126 B)
//  -- the parameter-map CRC lookup over the bucket tree.  thiscall in the
//  original (the table in ECX, the 8-byte out pair in EDI, the 16-byte key
//  on the stack; `retn 4`, returning the out pair).  Descends the tree
//  (ParamTreeDescend), asserts the out pair's +0 word against the table's
//  +0 word (the original's `test/jz` + `cmp/jz` pair fires the assert when
//  the word is null OR differs), and selects: the found node when it is not
//  the bucket header itself and the key's CRC is NOT below the node's +0x10
//  key word (`cmp ecx,[eax+10h] / jb default`), otherwise the default
//  {table[+0], bucket header} pair.  Since the descent only ever records the
//  parent on a left step (node key >= CRC), that test is the exact-match
//  check CRC == node key.  The selected pair is copied into the out pair
//  (through the caller's EDI slot) and returned.
//  [NOT byte-identical] placement-dependent.
//  IDA renamed sub_1_433350 -> ParamMapLookup.
static int *ParamMapLookup(int *table, int *out, int *key)
{
    int pair[2];
    ParamTreeDescend(pair, table, key);
    if (pair[0] == 0 || pair[0] != table[0])
        F3InvalidParam();                         // never fires (pair[0] == table[0])
    int def[2];
    int *sel = pair;
    if (pair[1] == table[0x18 / 4] ||             // the root was a leaf, or
        (unsigned int)key[1] < (unsigned int)(*(int **)((char *)(size_t)pair[1] + 0x10)))
    {
        // no hit: the default {table[+0], bucket header} pair
        def[0] = table[0];
        def[1] = table[0x18 / 4];
        sel = def;
    }
    out[0] = sel[0];
    out[1] = sel[1];
    return out;
}

//  ParamNodeDescriptor  (sub_1_4333D0, 0x4333E0 - 0x43340B, 43 B)
//  -- the descriptor resolver of the parameter-map pair.  usercall in the
//  original (the 8-byte out pair in ESI; returns in EAX).  Asserts the
//  pair's +0 word (the table base) is non-null and that the pair's +1
//  word (the node) differs from the base's first object's +0x18 word
//  (the bucket header), then returns node + 12 -- the parameter
//  descriptor the caller reads the +8 type word and the +0xC write
//  offset from.
//  [NOT byte-identical] placement-dependent.
//  IDA renamed sub_1_4333D0 -> ParamNodeDescriptor.
static int *ParamNodeDescriptor(int *pair)
{
    int *base = (int *)(size_t)pair[0];
    if (base == 0)
        F3InvalidParam();                         // the original re-reads (0 here)
    int *obj = (base != 0) ? *(int **)base : 0;
    int *node = (int *)(size_t)pair[1];
    if ((int)(size_t)node == *(int *)((char *)obj + 0x18))   // the node is the bucket header
        F3InvalidParam();
    return node + 3;                              // node + 12
}

//  KoreMaterialParamFloatStore  (sub_431FF0, 0x431FF0 - 0x4320C1, 209 B)
//  -- the string-path FLOAT store tail (the callee of KoreMaterialFloatStore's
//  guarded tail).  The original passes the material key slot on the stack,
//  the parameter-name key in EDX and the float's address on the stack, with
//  the mesh context in ECX (unused beyond the forward to the registry
//  lookup).  FNV-hashes the material key (KoreEntryFindBySlotHash over the
//  mesh context), takes the entry's vtable[6] parameter table, builds the
//  16-byte name key (RefSharedSlot + the zeroed tail words + SharedSlotCrc32),
//  looks it up (ParamMapLookup), releases the name key (ReleaseSharedSlot,
//  the original's byte-identical sub_433300 clone), and -- when the found
//  node's descriptor type word (+8) is 1 (FLOAT) -- stores *value into the
//  entry at the descriptor's +0xC offset (the original's x87 fld/fstp).
//  The return value (the original's EAX at the retn: the dst pointer on the
//  store path, placement residue elsewhere) is discarded by the caller.
//  [NOT byte-identical] placement-dependent (the relative E8 calls into the
//  cluster) and the x87 float store.
//  IDA renamed sub_431FF0 -> KoreMaterialParamFloatStore.
static int KoreMaterialParamFloatStore(int matKey, int meshCtx, int paramNameKey, float *value)
{
    int *entry = KoreEntryFindBySlotHash((F3SharedBuffer **)matKey, (int *)meshCtx);
    if (entry == 0)
        return 0;
    int *table = ((int *(__thiscall **)(int *))*(int **)entry)[6](entry);   // vtable[6]
    if (table == 0)
        return 0;
    F3SharedBuffer *nameKey[4];                   // the 16-byte lookup key
    RefSharedSlot(&nameKey[0], (F3SharedBuffer **)paramNameKey);
    nameKey[2] = 0;
    nameKey[3] = 0;
    nameKey[1] = (F3SharedBuffer *)SharedSlotCrc32(&nameKey[0], 0);
    int pair[2];
    ParamMapLookup(table, pair, (int *)nameKey);
    ReleaseSharedSlot(&nameKey[0]);               // sub_433300 (byte-identical clone)
    if (pair[0] == 0 || pair[0] != table[0])
        F3InvalidParam();
    if (pair[1] == table[0x18 / 4])
        return 0;                                 // no hit
    int *desc = ParamNodeDescriptor(pair);
    if (desc[0x8 / 4] == 1)                       // the FLOAT type word
        *(float *)((char *)entry + desc[0xC / 4]) = *value;
    return 0;
}

//  KoreMaterialParamVec4Store  (sub_4320D0, 0x4320D0 - 0x4321B0, 224 B)
//  -- the string-path VEC4 store tail (the callee of KoreMaterialVec4Store's
//  guarded tail).  The VEC4 twin of KoreMaterialParamFloatStore: identical
//  chain, except the descriptor type word (+8) must be 7 (VEC4) and the
//  value is the 16-byte block at the second stack argument (the original's
//  ECX/this argument of KoreMaterialVec4Store), copied dword-for-dword into
//  the entry at the descriptor's +0xC offset.  The return value is
//  discarded by the caller.
//  [NOT byte-identical] placement-dependent (the relative E8 calls into the
//  cluster).
//  IDA renamed sub_4320D0 -> KoreMaterialParamVec4Store.
static int KoreMaterialParamVec4Store(int matKey, int meshCtx, int paramNameKey, int *valueBlock)
{
    int *entry = KoreEntryFindBySlotHash((F3SharedBuffer **)matKey, (int *)meshCtx);
    if (entry == 0)
        return 0;
    int *table = ((int *(__thiscall **)(int *))*(int **)entry)[6](entry);   // vtable[6]
    if (table == 0)
        return 0;
    F3SharedBuffer *nameKey[4];                   // the 16-byte lookup key
    RefSharedSlot(&nameKey[0], (F3SharedBuffer **)paramNameKey);
    nameKey[2] = 0;
    nameKey[3] = 0;
    nameKey[1] = (F3SharedBuffer *)SharedSlotCrc32(&nameKey[0], 0);
    int pair[2];
    ParamMapLookup(table, pair, (int *)nameKey);
    ReleaseSharedSlot(&nameKey[0]);               // sub_433300 (byte-identical clone)
    if (pair[0] == 0 || pair[0] != table[0])
        F3InvalidParam();
    if (pair[1] == table[0x18 / 4])
        return 0;                                 // no hit
    int *desc = ParamNodeDescriptor(pair);
    if (desc[0x8 / 4] == 7)                       // the VEC4 type word
    {
        int *dst = (int *)((char *)entry + desc[0xC / 4]);
        dst[0] = valueBlock[0];
        dst[1] = valueBlock[1];
        dst[2] = valueBlock[2];
        dst[3] = valueBlock[3];
    }
    return 0;
}

static int KoreMaterialFloatStore(int a1, int a2, int a3, float a4)
{
    int *v6[2];
    v6[0] = 0;
    v6[1] = (int *)a3;                       // the original pre-stores a3 in the slot's +4
    int **r = ResourceInfoMeshAcquire(&a1, v6);   // thiscall: the key pointer in ECX
    int *mesh = r[0];
    int v3 = ResourceMeshSlotQuery(0, (int)mesh, 0);
    if (mesh != 0)
    {
        if (InterlockedDecrement((volatile LONG *)((char *)mesh + 4)) == 0)
            ((void (__thiscall **)(void *))*(void **)mesh)[1](mesh);   // vtable[1] (the original's [vt+4])
        v6[0] = 0;
    }
    if (v3 != 0)
        return KoreMaterialParamFloatStore(a2, v3, a3, &a4);
    return 0;
}
// WorkerCommit  (0x19D0DC0 - 0x19D0E27) -- the a5<=0 path's commit (LeaveCriticalSection
// + the dword_20B6BB8 thread walk + the byte_1E2E7B8 capture + the WorkerChannelFlush
// dispatch).  cdecl, no args: unconditional LeaveCriticalSection(0x20B68B0),
// then the current-thread-id walk over the 4 worker slots (a slot matches when
// *(slot+112) == tid); no match -> return the tid; a match -> if the slot's
// captured pending flag (byte_1E2E7B8[slot]) is set, dispatch the commit through
// WorkerChannelFlush with the slot's double argument, then clear the flag.  IDA renamed
// sub_19D0DC0 -> WorkerCommit.  [NOT byte-identical] placement-dependent
// (relative E8 calls to LeaveCriticalSection / GetCurrentThreadId / the
// WorkerChannelFlush chain).
//  Note: the original releases the 0x20B68B0 critical section unconditionally.
//  The only caller (the a5<=0 path's WorkerWaitAndFlush) always enters it on every
//  path, so it is held and initialized before WorkerCommit runs; the leave is
//  guarded on the init flag so a direct call on an un-initialized section is a
//  documented no-op rather than UB.
int WorkerCommit(void)
{
    if (g_cs_20B68B0Init != 0)
        LeaveCriticalSection(&g_cs_20B68B0);
    DWORD result = GetCurrentThreadId();
    if (result != g_dword_1E2E7D0)
    {
        int idx = 0;
        int slot = 0;
        for (;;)
        {
            slot = (int)g_dword_20B6BB8[idx];
            if (slot != 0 && *(DWORD *)(slot + 112) == result)
                break;
            if (++idx >= 4)
                return (int)result;
        }
        if (g_byte_1E2E7B8[idx] != 0)
            result = (DWORD)WorkerChannelFlush(slot, g_dbl_1E2E798[idx]);
        g_byte_1E2E7B8[idx] = 0;
    }
    return (int)result;
}
//  WorkerChannelPostMaterialFloat  (sub_19D1070, 0x19D1070 - 0x19D1103, 147 B)
//  -- post the worker command 25 ("material FLOAT parameter update") onto worker
//  command channel a5 (usercall in the original: slot2 in ESI, the stack args
//  (scratch, slot3, the float value, channel)).  Only caller: KoreMaterialUpdateFloat's
//  a5 > 0 path (sub_19E23D0, reached from the EngineTestUpdateMaterialParameterFloat
//  wrapper 0x70DBD0 and the sub_647B40 per-frame VM update, both with a5 = 1).
//
//  int WorkerChannelPostMaterialFloat(int a1, int a2, int a3, float a4, int a5)
//  -- a1 = the first argument's shared slot (emitted as string argument 1),
//     a2 = the second slot (the ESI argument; written into the command word),
//     a3 = the third slot (emitted as string argument 2),
//     a4 = the float payload, a5 = the channel index.
//
//  The float twin of WorkerChannelPostMaterialVec4 (sub_19D0FC0) -- identical
//  emitter shape, with the opcode-25 word and a single 4-byte float payload slot
//  instead of the 16-byte VEC4 payload:
//    - ch[+0x38] (the record cursor) is stamped with the current write cursor;
//    - the first ring word is the opcode 25;
//    - ch[+0x3C] (the command-word pointer) is the second ring word;
//    - the third ring word is `a2` (the slot2 word);
//    - two length-prefixed string arguments are emitted via
//      WorkerChannelWriteString (the a1 / a3 slots);
//    - a 4-byte slot is reserved and the float payload is written into it;
//    - the command word (+0x3C) is stamped with the final write cursor and
//      ch[+0x38] is stamped again; the final write cursor is returned.
//  The channel executor's opcode-25 case then applies the material FLOAT
//  parameter update (the a5 <= 0 synchronous store path is KoreMaterialFloatStore).
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  WorkerChannelAlloc / WorkerChannelWriteString) and the absolute
//  dword_20B6BB8 base at 0x20B6BB8; and the channel handle is null-guarded --
//  this build never creates the channels (g_dword_20B6BB8 is all zero, the
//  original's BSS poison), so the original's unconditional ch[+0x38] store
//  would fault here.  The guard makes the post a documented no-op on an
//  un-created channel (the same degradation WorkerChannelPostMaterialVec4
//  documents).
//  IDA: sub_1_19D1060 (0x19D1070) -> WorkerChannelPostMaterialFloat.
static void *WorkerChannelWriteString(int channel, F3SharedBuffer **slot);   // defined below
static int WorkerChannelPostMaterialFloat(int a1, int a2, int a3, float a4, int a5)
{
    char *ch = (char *)g_dword_20B6BB8[a5];
    if (ch == 0)
        return 0;                                    // no channel created in this build

    *(int *)(ch + 0x38) = *(int *)(ch + 0x30);       // stamp the record cursor

    int *opcode = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    if (opcode != 0)
        *opcode = 25;                                // the command opcode

    int **commandWord = (int **)(ch + 0x3C);
    *commandWord = (int *)WorkerChannelAlloc((int)ch, 4, 4);

    int *arg = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    if (arg != 0)
        *arg = a2;                                   // the slot2 command word

    WorkerChannelWriteString((int)ch, (F3SharedBuffer **)a1);   // string argument 1
    WorkerChannelWriteString((int)ch, (F3SharedBuffer **)a3);   // string argument 2

    float *value = (float *)WorkerChannelAlloc((int)ch, 4, 4);
    if (value != 0)
        *value = a4;                                 // the float payload

    int result = *(int *)(ch + 0x30);
    **commandWord = result;                          // stamp the command word
    *(int *)(ch + 0x38) = *(int *)(ch + 0x30);       // stamp the record cursor again
    return result;
}
// sub_19E23D0 (0x19E23D0 - 0x19E2427) -- the VM material-parameter-FLOAT update op
// (a1 = the string hash/scratch, a2 = slot2, a3 = slot3, a4 = the float value,
// a5 = the update flag; cdecl: int (int, int, int, float, int).  2 callers;
// VM-internal.  a5 > 0: esi = a2, the stack args (a1, a3, LODWORD(a4), a5) -- the
// WorkerChannelPostMaterialFloat (sub_19D1070) material-FLOAT path.  a5 <= 0:
// WorkerWaitAndFlush() (the wait/flush step), KoreMaterialFloatStore(a1, a2, a3,
// a4) (the variadic store path), then WorkerCommit() (the commit).  The a5 <= 0
// path's deep chain (KoreMaterialFloatStore -> KoreMaterialParamFloatStore) is
// implemented (see their rows below).
// [NOT byte-identical] placement-dependent (relative E8 calls into the VM callee
// chain) and the x87 fld/fstp sequence for the float argument.
static int KoreMaterialUpdateFloat(int a1, int a2, int a3, float a4, int a5)
{
    if (a5 > 0)
        return WorkerChannelPostMaterialFloat(a2, a1, a3, a4, a5);   // esi = a2; stack: a1, a3, a4, a5
    WorkerWaitAndFlush();
    KoreMaterialFloatStore(a1, a2, a3, a4);
    return WorkerCommit();
}
//  WorkerChannelWriteString  (sub_19C0350, 0x19C0350 - 0x19C03B6, 102 B)  --
//  the string-argument emitter shared by the sub_19D06xx..sub_19D11xx command
//  family (userpurge in the original: the channel object in EDI, the shared
//  slot on the stack; `retn 4`).  7 call sites: the opcode-26 material-VEC4
//  path (sub_19D0FC0), the opcode-25 material-FLOAT path (sub_19D1070) and
//  the sub_19D06A0 / sub_19D07B0 / sub_19D09E0 string-argument slots (the
//  latter are [remaining stubs] here).
//
//  void *WorkerChannelWriteString(int channel, F3SharedBuffer **slot)
//
//  Emits one length-prefixed string argument onto the channel's ring:
//    - len = (slot holds a block ? block->length : 0) + 1 (the NUL);
//    - a 4-byte length word is reserved (the first ring word of the argument)
//      and stamped with len;
//    - a 4-aligned character buffer of (len + 3) & ~3 bytes is reserved and
//      memcpy'd from the block's data -- or the empty string (Str1, 0x1BD44D7)
//      when the slot holds no block (the original copies 1 byte: just the NUL).
//  Returns the character-buffer pointer (the _memcpy result).
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  WorkerChannelAlloc / _memcpy), the __security_cookie-free retn-4 userpurge
//  shape, and the high-VA Str1 (0x1BD44D7) reference.
//  IDA: sub_1_19C0340 (0x19C0350) -> WorkerChannelWriteString.
static void *WorkerChannelWriteString(int channel, F3SharedBuffer **slot)
{
    F3SharedBuffer *block = *slot;
    unsigned int len = (block != 0 ? block->length : 0) + 1;   // the NUL byte
    const char *src = (block != 0) ? block->data : "";         // Str1 (0x1BD44D7)

    int *lenWord = (int *)WorkerChannelAlloc(channel, 4, 4);
    if (lenWord != 0)
        *lenWord = (int)len;

    char *dst = (char *)WorkerChannelAlloc(channel, 4, (int)((len + 3) & ~3u));
    memcpy(dst, src, (size_t)len);
    return dst;
}

//  WorkerChannelPostMaterialVec4  (sub_19D0FC0, 0x19D0FC0 - 0x19D1063, 163 B)
//  -- post the worker command 26 ("material VEC4 parameter update") onto worker
//  command channel a5 (usercall in the original: slot2 in ESI, the stack args
//  (scratch, slot3, slot4, channel)).  Only caller: KoreMaterialUpdateVec4's
//  a5 > 0 path (sub_19E2370, reached from the EngineTestUpdateMaterialParameter
//  Vec4 wrapper 0x70DC30 with a5 = 1).
//
//  int WorkerChannelPostMaterialVec4(int a1, int a2, int a3, int a4, int a5)
//  -- a1 = the first argument's shared slot (emitted as string argument 1),
//     a2 = the second slot (the ESI argument; written into the command word),
//     a3 = the third slot (emitted as string argument 2),
//     a4 = the 16-byte VEC4 payload block, a5 = the channel index.
//
//  Same emitter shape as WorkerChannelPostRelease / WorkerChannelPostStep:
//    - ch[+0x38] (the record cursor) is stamped with the current write cursor;
//    - the first ring word is the opcode 26;
//    - ch[+0x3C] (the command-word pointer) is the second ring word;
//    - the third ring word is `a2` (the slot2 word);
//    - two length-prefixed string arguments are emitted via
//      WorkerChannelWriteString (the a1 / a3 slots);
//    - a 16-byte slot is reserved and the 4-dword VEC4 payload is copied in;
//    - the command word (+0x3C) is stamped with the final write cursor and
//      ch[+0x38] is stamped again; the final write cursor is returned.
//  The channel executor's opcode-26 case then applies the material VEC4
//  parameter update (the a5 <= 0 synchronous store path is KoreMaterialVec4Store).
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  WorkerChannelAlloc / WorkerChannelWriteString) and the absolute
//  dword_20B6BB8 base at 0x20B6BB8; and the channel handle is null-guarded --
//  this build never creates the channels (g_dword_20B6BB8 is all zero, the
//  original's BSS poison), so the original's unconditional ch[+0x38] store
//  would fault here.  The guard makes the post a documented no-op on an
//  un-created channel (the same degradation WorkerChannelPostRelease documents).
//  IDA: sub_1_19D0FB0 (0x19D0FC0) -> WorkerChannelPostMaterialVec4.
static int WorkerChannelPostMaterialVec4(int a1, int a2, int a3, int a4, int a5)
{
    char *ch = (char *)g_dword_20B6BB8[a5];
    if (ch == 0)
        return 0;                                    // no channel created in this build

    *(int *)(ch + 0x38) = *(int *)(ch + 0x30);       // stamp the record cursor

    int *opcode = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    if (opcode != 0)
        *opcode = 26;                                // the command opcode

    int **commandWord = (int **)(ch + 0x3C);
    *commandWord = (int *)WorkerChannelAlloc((int)ch, 4, 4);

    int *arg = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    if (arg != 0)
        *arg = a2;                                   // the slot2 command word

    WorkerChannelWriteString((int)ch, (F3SharedBuffer **)a1);   // string argument 1
    WorkerChannelWriteString((int)ch, (F3SharedBuffer **)a3);   // string argument 2

    int *vec = (int *)WorkerChannelAlloc((int)ch, 16, 16);
    if (vec != 0)
    {
        const int *src = (const int *)a4;
        vec[0] = src[0];
        vec[1] = src[1];
        vec[2] = src[2];
        vec[3] = src[3];
    }

    int result = *(int *)(ch + 0x30);
    **commandWord = result;                          // stamp the command word
    *(int *)(ch + 0x38) = *(int *)(ch + 0x30);       // stamp the record cursor again
    return result;
}
// KoreMaterialVec4Store  (sub_19D1C00, 0x19D1C00 - 0x19D1CA9, 169 B)
//  -- the a5<=0 path's material-VEC4 store (the VEC4 twin of
//  KoreMaterialFloatStore).  The original is a thiscall-style hybrid: the
//  mesh key slot on the stack (its ADDRESS is the ResourceInfoMeshAcquire
//  key pointer), a2 (the material key slot) and a4 (the parameter-name key
//  slot) on the stack, and a3 (the 16-byte VEC4 value block) in ECX (the
//  original's `this`).  The body mirrors KoreMaterialFloatStore: the
//  shared-slot acquire (ResourceInfoMeshAcquire), the mesh-slot query
//  (ResourceMeshSlotQuery(0, mesh, 0)), the held mesh's InterlockedDecrement
//  / vtable[1] release idiom, then -- when the query result is non-null --
//  the guarded tail KoreMaterialParamVec4Store(a2, result, a4, a3) (the
//  string-path VEC4 store: the registry lookup + the parameter-map name
//  lookup + the 4-dword write); the result is discarded by the caller.
//  [NOT byte-identical] placement-dependent (relative E8 calls into the VM
//  callee chain).
//  IDA renamed sub_19D1C00 -> KoreMaterialVec4Store.
static int KoreMaterialVec4Store(int a1, int a2, int *a3, int a4)
{
    int *v6[2];
    v6[0] = 0;
    v6[1] = 0;                              // unused (the acquire writes the +0 slot)
    int **r = ResourceInfoMeshAcquire(&a1, v6);   // thiscall: the key pointer in ECX
    int *mesh = r[0];
    int v3 = ResourceMeshSlotQuery(0, (int)mesh, 0);
    if (mesh != 0)
    {
        if (InterlockedDecrement((volatile LONG *)((char *)mesh + 4)) == 0)
            ((void (__thiscall **)(void *))*(void **)mesh)[1](mesh);   // vtable[1] (the original's [vt+4])
        v6[0] = 0;
    }
    if (v3 != 0)
        return KoreMaterialParamVec4Store(a2, v3, a4, a3);
    return 0;
}
// sub_19E2370 (0x19E2370 - 0x19E23C1) -- the VM material-parameter-VEC4 update op
// (a1 = the string hash/scratch, a2 = slot2, a3 = the VEC4 value block on the
// a5<=0 path / slot3 on the a5>0 path, a4 = the parameter-name key on the
// a5<=0 path / the VEC4 payload block on the a5>0 path, a5 = the update flag;
// cdecl: int (int, int, int, int, int).  1 caller; VM-internal.
// a5 > 0: esi = a2, the stack args (a1, a3, a4, a5) -- the
// WorkerChannelPostMaterialVec4 (sub_19D0FC0) material-VEC4 path.  a5 <= 0:
// WorkerWaitAndFlush() (the wait/flush step), KoreMaterialVec4Store(a1, a2,
// a3, a4) (the store path), then WorkerCommit() (the commit).
// The a5 <= 0 path's deep chain (KoreMaterialVec4Store ->
// KoreMaterialParamVec4Store) is implemented (see their rows below).
// [NOT byte-identical] placement-dependent (relative E8 calls into the VM callee
// chain).
static int KoreMaterialUpdateVec4(int a1, int a2, int a3, int a4, int a5)
{
    if (a5 > 0)
        return WorkerChannelPostMaterialVec4(a2, a1, a3, a4, a5);   // esi = a2; stack: a1, a3, a4, a5
    WorkerWaitAndFlush();
    KoreMaterialVec4Store(a1, a2, (int *)a3, a4);
    return WorkerCommit();
}
// 0x20B6554: the selected-primitive read/write critical section (zeroed;
// lazily initialized by the read path).
static CRITICAL_SECTION g_cs_20B6554 = { 0 };
static DWORD g_cs_20B6554_inited = 0;
// 0x1DADB40: the selected-primitive table index (int; -1 = none selected).
static int g_dword_1DADB40 = 0;      // 0x1DADB40
// 0x20B685C / 0x20B6860: the two region cells -- the table base pointer / the
// table end pointer (both contents are zero in a fresh process; BSS).
int g_unk_20B685C = 0;        // 0x20B685C: the table base
int g_unk_20B6860 = 0;        // 0x20B6860: the table end

// sub_19DD840 (0x19DD840 - 0x19DD8BA) -- the selected-primitive read path
// (usercall in the original: ESI = the local pointer; *a1 is written in
// place and the pointer is returned).  1 caller (KoreReadSelectedPrimitiveID).
// VM-internal.  [NOT byte-identical] placement-dependent (relative calls to
// the EnterCriticalSection / LeaveCriticalSection callees and the 32-bit
// globals).
static int *KoreReadSelectedPrimitiveEntry(int *local)
{
    if (g_cs_20B6554_inited == 0)
    {
        InitializeCriticalSection(&g_cs_20B6554);
        g_cs_20B6554_inited = 1;
    }
    EnterCriticalSection(&g_cs_20B6554);
    int index = g_dword_1DADB40;
    if (index != -1 && index >= 0)
    {
        int count = (g_unk_20B6860 - g_unk_20B685C) >> 2;
        if (index < count)
        {
            int entry = *(int *)(g_unk_20B685C + 4 * index);
            if (entry != 0)
            {
                int v2 = *(int *)(entry + 4);
                if (v2 == 2 || v2 == 5 || v2 == 3)
                {
                    *local = *(int *)(*(int *)(entry + 560) + 40);
                    LeaveCriticalSection(&g_cs_20B6554);
                    return local;
                }
            }
        }
    }
    *local = 0;
    LeaveCriticalSection(&g_cs_20B6554);
    return local;
}
// sub_19DE1E0 (0x19DE1E0 - 0x19DE1EE) -- read the selected primitive's
// resource id into a 4-byte local (the caller re-reads the value from the
// local after the call; the original's return value is the local pointer).
// 1 caller; VM-internal.  [NOT byte-identical] placement-dependent (the
// relative E8 call into the read-path callee).
static int *KoreReadSelectedPrimitiveID(int *local)
{
    return KoreReadSelectedPrimitiveEntry(local);
}
// sub_19DD760 (0x19DD760 - 0x19DD7CB) -- the selected-primitive store
// helper: clear the 0x8000 flag on the currently-selected entry, store the
// new index into dword_1DADB40, then set the 0x8000 flag on the newly-
// selected entry (when the new index is in range and its entry is non-null).
// Returns the new entry pointer (the table base pointer when the new index
// is out of range / null).  3 callers; VM-internal.  [NOT byte-identical]
// placement-dependent (relative E8 calls into the EnterCriticalSection /
// LeaveCriticalSection callees and the 32-bit high-VA globals).
static int KoreStoreSelectedPrimitiveImpl(int a1)
{
    int old_index = g_dword_1DADB40;
    int result = g_unk_20B685C;
    if (old_index >= 0)
    {
        int count = (g_unk_20B6860 - g_unk_20B685C) >> 2;
        if (old_index < count)
        {
            int entry = *(int *)(g_unk_20B685C + 4 * old_index);
            if (entry != 0)
            {
                *(DWORD *)(entry + 8) &= ~0x8000u;
            }
        }
    }
    result = g_unk_20B685C;
    g_dword_1DADB40 = a1;
    if (a1 >= 0)
    {
        int count = (g_unk_20B6860 - result) >> 2;
        if (a1 < count)
        {
            int entry = *(int *)(result + 4 * a1);
            if (entry != 0)
            {
                *(DWORD *)(entry + 8) |= 0x8000u;
                result = entry;
            }
        }
    }
    return result;
}
// sub_19DE1B0 (0x19DE1B0 - 0x19DE1D2) -- store the selected primitive's
// resource id (the 34-byte VM op the SetSelectedPrimitive thunk jmps to):
// under the selected-primitive critical section, store the new index via
// the sub_19DD760 helper.  1 caller; VM-internal.  [NOT byte-identical]
// placement-dependent (relative E8 calls to the EnterCriticalSection /
// LeaveCriticalSection IAT slots and the sub_19DD760 callee, and the 32-bit
// globals).
static int KoreStoreSelectedPrimitive(int id)
{
    EnterCriticalSection(&g_cs_20B6554);
    int result = KoreStoreSelectedPrimitiveImpl(id);
    LeaveCriticalSection(&g_cs_20B6554);
    return result;
}
// 0x1BDAF8C -- the vector-4 init's first base float (50.0f, 0x42480000).
static float g_dword_1BDAF8C = 50.0f;
// 0x1BD83D0 -- the vector-4 init's second base float (20.0f, 0x41A00000).
static float g_dword_1BD83D0 = 20.0f;
// 0x1BD2A1C -- the vector-4 init's scalar-1.0f (0x3F800000).
static float g_dword_1BD2A1C = 1.0f;
// 0x1BD8624 -- the vector-4 init's 64.0f scalar (0x42800000).
static float g_dword_1BD8624 = 64.0f;
// 0x1BD6860 -- the vector-4 init's 0.2f scalar (0x3E4CCCCD).
static float g_dword_1BD6860 = 0.2f;
// 0x1DACE04 -- the vector-4 init's 0.7f scalar (0x3F333333).
static float g_dword_1DACE04 = 0.7f;
// 0x1BD6868 -- the vector-4 init's 0.5f scalar (0x3F000000).
static float g_dword_1BD6868 = 0.5f;
// 0x1BD2A24 -- the vector-4 init's 4.0f scalar (0x40800000).
static float g_dword_1BD2A24 = 4.0f;
// 0x1BF95A0 -- the vector-4 init's 0.125f scalar (0x3E000000).
static float g_dword_1BF95A0 = 0.125f;
// F3Vector4Init (0x4171A0 - 0x417277) -- the 112-byte engine vector-4 init
// (thiscall: the target in ECX; returns the target).  4 callers; engine-
// internal.  Fills the 112-byte struct: the 16-byte vector at +0x00
// ({50.0f, 50.0f, 20.0f, 0.0f} -- the unpacklo pair of the two base floats),
// a zeroed 16-byte vector at +0x10, the 0.2f / 64.0f / 64.0f / 0.2f / 1.0f
// scalars at +0x20 / +0x24 / +0x28 / +0x2C / +0x30, the 16-byte vector at
// +0x40 ({0.7f, 0.7f, 0.7f, 0.0f} -- the unpacklo triple of the 0.7f scalar),
// the 0.5f / 1.0f / 4.0f / 0.2f / 0.125f scalars at +0x50 / +0x54 / +0x58 /
// +0x5C / +0x60, a zero byte at +0x64, a zero float at +0x68 and a zero int
// at +0x6C.  [NOT byte-identical] placement-dependent (reads the nine high-
// VA globals dword_1BDAF8C / dword_1BD83D0 / dword_1BD2A1C / dword_1BD8624 /
// dword_1BD6860 / dword_1DACE04 / dword_1BD6868 / dword_1BD2A24 /
// dword_1BF95A0 at their original VAs, and the writes are movaps / movss
// rather than straight-line C++).
static void *F3Vector4Init(void *obj)
{
    unsigned char *p = (unsigned char *)obj;
    float *f = (float *)p;

    f[0] = g_dword_1BDAF8C;      // +0x00: the unpacklo pack of {50.0f, 50.0f}
    f[1] = g_dword_1BDAF8C;
    f[2] = g_dword_1BD83D0;      // +0x08: the second base float
    f[3] = 0.0f;
    f[4] = 0.0f;                 // +0x10: the zeroed __m128 at this + 1
    f[5] = 0.0f;
    f[6] = 0.0f;
    f[7] = 0.0f;
    f[8] = g_dword_1BD6860;      // +0x20
    f[9] = g_dword_1BD8624;      // +0x24
    f[10] = g_dword_1BD8624;     // +0x28
    f[11] = g_dword_1BD6860;     // +0x2C
    f[12] = g_dword_1BD2A1C;     // +0x30
    f[16] = g_dword_1DACE04;     // +0x40: the unpacklo triple of the 0.7f scalar
    f[17] = g_dword_1DACE04;
    f[18] = g_dword_1DACE04;
    f[19] = 0.0f;
    f[20] = g_dword_1BD6868;     // +0x50
    f[21] = g_dword_1BD2A1C;     // +0x54
    f[22] = g_dword_1BD2A24;     // +0x58
    f[23] = g_dword_1BD6860;     // +0x5C
    f[24] = g_dword_1BF95A0;     // +0x60
    *(unsigned char *)((char *)(p) + 0x64) = 0;   // +0x64: the zero byte
    *(float *)(p + 0x68) = 0.0f;        // +0x68
    *(int *)(p + 0x6C) = 0;             // +0x6C
    return obj;
}
// 0x1BE38CC -- the CEnginePrimitiveMist vftable (??_7 CEnginePrimitiveMist @
// NEngineInterface @@ 6B @@ -- a 10-slot vftable at this original VA).  The
// mist-instance record stores its address at [this+0].
static const DWORD kCEnginePrimitiveMistVftable = 0x01BE38CC;

// sub_4172B0 (0x4172B0 - 0x417345) -- the 112-byte engine-primitive
// direction-vector copy (usercall in the original: the destination in EAX,
// the source in ECX -- the caller does `lea eax, [esi+20h]` then `call`).
// Copies only the non-gap fields: 0x00..0x1F (eight dwords), 0x20..0x30
// (the 0x20 / 0x2C / 0x30 floats plus the 0x24 / 0x28 dwords), 0x40..0x4F
// (four dwords), 0x50..0x60 (the five 0x50 / 0x54 / 0x58 / 0x5C / 0x60
// floats), the 0x64 byte, the 0x68 float and the 0x6C dword -- the gap
// fields 0x34..0x3C / 0x65..0x67 / 0x69..0x6B are intentionally not copied.
// 3 callers; VM-internal.  [NOT byte-identical] the ad-hoc eax/ecx usercall
// ABI cannot be reproduced in a normal C++ translation unit (and the
// fld/fstp sequences are not straight-line code).
static void *KoreCopyDirectionVector(void *dest, const void *src)
{
    unsigned int       *d = (unsigned int *)dest;
    const unsigned int *s = (const unsigned int *)src;
    float               *df = (float *)dest;
    const float        *sf = (const float *)src;

    d[0]  = s[0];
    d[1]  = s[1];
    d[2]  = s[2];
    d[3]  = s[3];
    d[4]  = s[4];
    d[5]  = s[5];
    d[6]  = s[6];
    d[7]  = s[7];
    df[8]  = sf[8];      // +0x20
    d[9]  = s[9];        // +0x24
    d[10] = s[10];       // +0x28
    df[11] = sf[11];     // +0x2C
    df[12] = sf[12];     // +0x30
    d[16] = s[16];       // +0x40
    d[17] = s[17];       // +0x44
    d[18] = s[18];       // +0x48
    d[19] = s[19];       // +0x4C
    df[20] = sf[20];     // +0x50
    df[21] = sf[21];     // +0x54
    df[22] = sf[22];     // +0x58
    df[23] = sf[23];     // +0x5C
    df[24] = sf[24];     // +0x60
    ((unsigned char *)d)[100] = ((const unsigned char *)s)[100];   // +0x64
    df[26] = sf[26];     // +0x68
    d[27]  = s[27];      // +0x6C
    return dest;
}

// sub_19DD510 (0x19DD510 - 0x19DD539) -- begin the mist-instance VM record
// over a 156-byte engine buffer (thiscall: buffer in ECX; the stack args are
// a2 (the int stored at [this+4]) and a3 (the 112-byte direction vector --
// the 16-byte {50.0f, 50.0f, 20.0f, 0.0f} vector, zeroed 16-byte vector, the
// 0.2f/64.0f/64.0f/0.2f/1.0f scalars, the 0.7f 16-byte vector, the
// 0.5f/1.0f/4.0f/0.2f/0.125f scalars, the zero byte, the zero float and the
// zero int -- filled via F3Vector4Init and copied into the buffer at +0x20).
// 2 callers; VM-internal.  Stores the CEnginePrimitiveMist vftable address
// at [this+0], a2 at [this+4] and 0 at [this+8], copies the direction vector
// into the buffer at +0x20 via the copy helper, and returns the buffer
// pointer (this) -- the callers ignore the return value.
// [NOT byte-identical] placement-dependent (the relative E8 call into the
// direction-vector copy callee and the high-VA vftable global 0x1BE38CC at
// its original VA).
static void *KoreBeginMistInstance(void *buffer, int a2, const void *direction)
{
    unsigned char *buf = (unsigned char *)buffer;
    *(DWORD *)buf = kCEnginePrimitiveMistVftable;                  // [this+0]
    *(int *)(buf + 4) = a2;                                        // [this+4]
    *(int *)(buf + 8) = 0;                                         // [this+8]
    KoreCopyDirectionVector(buf + 0x20, direction);                // sub_4172B0
    return buffer;
}
// sub_673C50 (0x673C50) -- 6-byte getter of the Kore VM core object
// (g_dword_1DBDD4C; 0 = no live VM).  5963 callers.  Stub: the global.
int KoreGetVMCore(void)
{ return g_dword_1DBDD4C; }
// <KoreEngineStateQuery>  (0x7E2470 - 0x7E2476) -- the engine-state query.
// thiscall (the state object in ECX); returns [state+4] dereferenced (the
// value at the pointer stored in state+4).  83 callers; VM-internal.
// Byte-identical: __declspec(naked) inline asm of the original's exact 6
// bytes (mov eax, [ecx+4]; mov eax, [eax]; retn) -- no calls, no jumps, no
// data refs, so the bytes match at any placement.
static int __declspec(naked) KoreEngineStateQuery(int obj)
{
    (void)obj;
    __asm
    {
        mov     eax, [ecx+4]
        mov     eax, [eax]
        ret
    }
}
// The thiscall dispatch (the state object in ECX) used at the direct call site below.
typedef int (__thiscall *KoreEngineStateQueryFn)(int);
// 0x20B6848: the mist-finish table base -- a 32-bit dword table indexed by the
// caller's second argument; the IDA bytes are all 0xFFFFFFFF (-1) over at
// least 128 bytes.  0x1E2E7C0: the 64-bit double passed as the fifth argument
// of the a3<=0 path's store call (the IDA bytes are 0xFFFFFFFFFFFFFFFF,
// uninitialized garbage -- this build carries 0.0; no code path in this
// build reads the slot, the deep chain is a stub).
static const int g_unk_20B6848[32] = {
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };   // 0x20B6848
static const double g_unk_1E2E7C0 = 0.0;                                // 0x1E2E7C0

// 0x20B6A24: the per-index record-handle pool.  The object is a fixed inline
// array of 20-byte pool entries starting at 0x20B6A24 (the object head at
// 0x20B6A10 is only the array's base plus the shared free list / counter that
// sub_1A38600 uses); entry i's (begin, end) pair sits at entry + 8 / + 12, i.e.
// at 0x20B6A2C + 20 * i (the IDA name `dword_4_20B69EC`) and
// 0x20B6A30 + 20 * i (`dword_4_20B69F0`).  Every word of the original's BSS is
// 0xFF, so every pool starts empty here (null handles) and KoreHandlePoolRefill
// is the only thing that would ever fill one.  The original extent is unbounded
// (plain BSS); the index only ever reaches single digits on the observed paths.
struct KoreHandlePoolEntry          // 20 bytes; the (begin, end) pair at +8 / +12
{
    DWORD   field0;                 // +0
    DWORD   field4;                 // +4
    DWORD  *begin;                  // +8   == 0x20B6A2C + 20 * index
    DWORD  *end;                    // +12  == 0x20B6A30 + 20 * index
    DWORD   field12;                // +16
};
static KoreHandlePoolEntry g_koreHandlePool[16];   // the entry array at 0x20B6A24

// sub_1A38600 (0x1A38600 - 0x1A38745, 325 B) -- refill one pool entry of the
// object at 0x20B6A10 (cdecl: (pool, index); the same call shape
// PrimitiveInstanceRegister (sub_19D1AC0) makes with index 0).  Under the pool object's +0x8C critical section it takes
// up to 64 elements off the shared free list at pool + 0x6C / + 0x70 (the
// entry vector is resized first, then the tail of the free list is memcpy'd in
// and the free list is shrunk to what is left); when the free list is empty it
// instead appends 64 freshly generated ids taken from the pool + 0xA4 counter.
// 5 call sites (0x42CA06, 0x19D18F4, 0x19D19F9, 0x19D1B03, 0x19D4E98);
// VM-internal.  [remaining stub] the resize / append chain (sub_47E3D0 and the
// push-back dispatch) is not implemented in this build, so the refill leaves
// the entry empty and the pop below keeps its -1 sentinel.
static void KoreHandlePoolRefill(int pool, int index)
{ (void)pool; (void)index; }

// The two record-buffer vtable dispatches used below: vt[4] (offset 0x10) is
// the record's "has a live instance" query and vt[3] (offset 0x0C) is the
// emitter's inline half, run with the worker channel as its single argument.
typedef int  (__thiscall *KoreRecordLiveQueryFn)(char *);
typedef void (__thiscall *KoreRecordChannelDispatchFn)(char *, char *);

//  WorkerChannelPostPooledSlot  (sub_19D19C0 -> 0x19D19C0 - 0x19D1AB8)  --
//  take a record handle off the per-index handle pool and post worker command
//  **3** ("record slot" carry) onto worker command channel `poolIndex`.
//
//  int WorkerChannelPostPooledSlot(int poolIndex, int buffer, int value)
//
//  usercall in the original (the caller's third arg in EDI, the record buffer
//  and the state word on the stack); the single caller is KoreFinishMistInstance
//  (sub_19E2610) on its a3 > 0 path, which passes a3 as the pool index, the
//  record buffer and a2 -- and hands this function's return value back as the
//  new record handle.  Sole caller of the opcode-3 emitter; VM-internal.
//
//  Behaviour:
//    - the record buffer's vt[4] (offset 0x10) thiscall query decides whether a
//      handle is taken at all; when it does not fire the handle stays -1 (the
//      decompiled pseudocode's initial value);
//    - otherwise the pool entry `poolIndex`'s (begin, end) pair is popped: the
//      element count is (end - begin) >> 2, an empty entry is first refilled by
//      KoreHandlePoolRefill (sub_1A38600), the last element is the handle, and
//      a non-empty pair is popped back by one word (end -= 4);
//    - then the standard emitter body runs on the channel at
//      dword_20B6BB8[poolIndex]: the +0x38 record cursor is stamped with the
//      current write cursor, the first ring word is the opcode 3, +0x3C (the
//      command-word pointer) is the second ring word, the third ring word is
//      the pooled handle and the fourth is `value` (the caller's state word);
//    - the record buffer's vt[3] (offset 0x0C) thiscall dispatch then runs
//      (this = the buffer, the single argument = the channel object) -- the
//      emitter's inline half -- and only afterwards is the command word stamped
//      with the final write cursor and +0x38 stamped again;
//    - the pooled handle is returned (-1 when nothing was popped).
//  Same emitter shape as WorkerChannelPostRelease (opcode 4) /
//  WorkerChannelPostStep (opcode 6) and the whole sub_19D0620..sub_19D1150
//  family, differing in the opcode constant, the extra fourth payload word and
//  the handle pop that feeds it.
//  [NOT byte-identical] placement-dependent (the E8 calls to the four
//  WorkerChannelAlloc / KoreHandlePoolRefill calls and the two vtable
//  dispatches, plus the absolute dword_20B6BB8 base at 0x20B6BB8).
//  **Documented deviations:** (1) the channel handle is null-guarded -- this
//  build never creates the channels (g_dword_20B6BB8 is all zero, the
//  original's BSS poison), so the original's unconditional ch[+0x38] store
//  would fault here; the guard returns the popped handle without posting.
//  (2) the pop is count-guarded -- with KoreHandlePoolRefill stubbed the entry
//  stays empty and the original's unconditional begin[count-1] read would run
//  off the front of the (null) buffer, so an empty pool keeps the -1 sentinel.
//  IDA renamed sub_19D19C0 -> WorkerChannelPostPooledSlot.
static int WorkerChannelPostPooledSlot(int poolIndex, int buffer, int value)
{
    char *buf  = (char *)buffer;
    int   slot = -1;

    if ((*(KoreRecordLiveQueryFn)(*(DWORD *)buf + 0x10))(buf) != 0)
    {
        KoreHandlePoolEntry *entry = &g_koreHandlePool[poolIndex];
        int count = (int)(((char *)entry->end - (char *)entry->begin) >> 2);   // the element count (the original's byte math)

        if (count == 0)
        {
            KoreHandlePoolRefill((int)(void *)&g_koreHandlePool[0], poolIndex);   // sub_1A38600
            count = (int)(((char *)entry->end - (char *)entry->begin) >> 2);
        }
        if (count > 0)
            slot = (int)entry->begin[count - 1];        // the handle is the pool's last element
        if ((((char *)entry->end - (char *)entry->begin) & ~3) != 0)   // a non-empty pair
            entry->end -= 1;                            // pop the handle back off the pool
    }

    char *ch = (char *)g_dword_20B6BB8[poolIndex];
    if (ch == 0)
        return slot;                                    // no channel created in this build

    *(int *)(ch + 0x38) = *(int *)(ch + 0x30);          // stamp the record cursor

    int *opcode = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    if (opcode != 0)
        *opcode = 3;                                    // the command opcode

    int **commandWord = (int **)(ch + 0x3C);
    *commandWord = (int *)WorkerChannelAlloc((int)ch, 4, 4);

    int *slotWord = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    if (slotWord != 0)
        *slotWord = slot;                               // the pooled record handle

    int *valueWord = (int *)WorkerChannelAlloc((int)ch, 4, 4);
    if (valueWord != 0)
        *valueWord = value;                             // the caller's state word

    (*(KoreRecordChannelDispatchFn)(*(DWORD *)buf + 0x0C))(buf, ch);   // the emitter's inline half

    int *cmd = *commandWord;                            // read it back after the dispatch
    *cmd = *(int *)(ch + 0x30);                         // stamp the command word
    *(int *)(ch + 0x38) = *(int *)(ch + 0x30);          // stamp the record cursor again
    return slot;
}

// 0x20B6864: the primitive-instance table's capacity end -- the third cell of
// the std::vector<DWORD> whose begin / end cells are g_dword_20B681C /
// g_dword_20B6820 above (sub_1_42EAD0 reads it as `dword_4_20B6824` when it
// grows the table).  Zero here (BSS), exactly like the other two cells.
static int *g_dword_20B6824 = 0;     // 0x20B6864: the table capacity end

// 0x20B6B68 + 20 * group: the per-owner-group instance-index lists.  Five
// 20-byte records (groups -1 .. 3), each carrying a {begin, end, capEnd}
// std::vector<DWORD> at +8 / +12 / +16: group 0's vector is the
// 0x20B6B70 / 0x20B6B74 / 0x20B6B78 triple, groups 1..3 are the 0x20B6B84 /
// 0x20B6B98 / 0x20B6BAC triples (the twelve cells sub_1_1A4EF90 zeroes) and
// group -1 -- the 0x20B6B54 record -- is the 0x20B6B5C / 0x20B6B60 / 0x20B6B64
// triple (zeroed by sub_1_1A4EF20).  The four real groups are the four worker
// channels (the dword_20B6BB8 channel array / the g_byte_1E2E7B8 slot flags)
// and the caller's `group` argument picks one; sub_1_19D1650 (0x19D1660) is the
// release side -- it walks one group's list and runs the releasing thiscall
// (vt[0](element, 1)) over each listed table element -- and stays a
// [remaining stub] here.  The records' +0 / +4 words are read by nothing
// implemented in this build.
struct PrimitiveGroupList             // 20 bytes; the index-list vector at +8
{
    int   reserved0;                  // +0  (0x20B6B68 + 20 * group)
    int   reserved4;                  // +4
    int  *begin;                      // +8
    int  *end;                        // +12
    int  *capEnd;                     // +16
};
static PrimitiveGroupList g_primitiveGroups[5];   // row r == group (r - 1)

//  PrimitiveTableResize  (sub_1_42D590, IDA sub_1_42D590 -> 0x42D5A0,
//  0x42D5A0 - 0x42D611, 113 B) -- resize the primitive-instance table (the
//  std::vector<DWORD> at 0x20B685C whose three cells are g_dword_20B681C /
//  g_dword_20B6820 / g_dword_20B6824) so that it holds `count` slots.
//  __fastcall in the original (ECX = the count, EDX = the in/out pair): it
//  dispatches to sub_1_42EAD0 (the 483-byte grow-and-fill path -- the capacity
//  doubling, the realloc + element carry-over + old-block destroy, and the new
//  slots filled with *a2, which is 0 at this call site), to sub_1_42EA40 (the
//  76-byte erase path) or straight through when the two counts already match.
//  Implemented here as the plain grow / shrink of the three cells (LHAlloc for
//  the new block -- the same stand-in the element-vector families use),
//  returning the new element count; the out pair is dead at the single call
//  site (the caller seeds it with 0 and never reads it back).  VM-internal, one
//  call site (0x19D1B4E -- PrimitiveInstanceRegister).  [NOT byte-identical]
//  placement-dependent (the LHAlloc / LHFree calls and the three high-VA cells).
//  IDA renamed sub_1_42D590 -> PrimitiveTableResize.
static int PrimitiveTableResize(int count, int **out)
{
    int current = (g_dword_20B6820 - g_dword_20B681C) >> 2;

    if (count > current)
    {
        int capacity = (g_dword_20B681C != 0) ? ((g_dword_20B6824 - g_dword_20B681C) >> 2) : 0;
        if (capacity < count)
        {
            int grown = (capacity != 0) ? capacity * 2 : 4;      // the original doubles the capacity
            while (grown < count)
                grown *= 2;
            int *block = (int *)LHAlloc(4u * (unsigned int)grown);
            if (block == 0)
                return current;
            if (g_dword_20B681C != 0)
            {
                for (int i = 0; i < current; ++i)                // carry the live slots over
                    block[i] = g_dword_20B681C[i];
                LHFree((void *)g_dword_20B681C);
            }
            g_dword_20B681C = block;
            g_dword_20B6824 = block + grown;
        }
        for (int i = current; i < count; ++i)
            g_dword_20B681C[i] = 0;                              // the default the caller passes
        g_dword_20B6820 = g_dword_20B681C + count;
    }
    else if (count < current)
    {
        g_dword_20B6820 = g_dword_20B681C + count;               // sub_1_42EA40's erase path
    }

    if (out != 0)
    {
        out[0] = 0;                                              // the new slots' default value
        out[1] = (g_dword_20B681C != 0) ? (g_dword_20B681C + count) : 0;   // the first new slot's address
    }
    return (g_dword_20B6820 - g_dword_20B681C) >> 2;
}

//  DwordListPushBack  (sub_1_42D1B0, IDA sub_1_42D1B0 -> 0x42D1C0,
//  0x42D1C0 - 0x42D23B, 124 B) -- push one 32-bit value onto the
//  {begin, end, capEnd} dword list embedded at +8 of a record (thiscall +
//  retn 8: the record in ECX, the value's address on the stack).  The capacity
//  is (capEnd - begin) >> 2 -- zero for a null begin -- against the
//  (end - begin) >> 2 element count: at capacity the original runs the
//  sub_1_42E590 grow path (its {0, ...} out pair is dropped by the caller),
//  else it stores the value at the end cursor, advances the cursor by one word
//  and returns the value.  Implemented here as the plain realloc-and-push,
//  returning the pushed value.  14 IDA call sites (0x73C06D, 0x73CAC0,
//  0x73CFBB, 0x75288D, 0xD01048, 0xDD6343, 0xDD643D, 0xDD6571, 0xED38EE,
//  0x1917811, 0x1917A8F, 0x1917E17, 0x19D1B96, 0x19D1DE1) -- only the
//  PrimitiveInstanceRegister site (0x19D1B96) is implemented in this build, so
//  the module copy is specialised to that one record shape (the 20-byte group
//  list).  [NOT byte-identical] placement-dependent (the LHAlloc / LHFree calls
//  and the record's high-VA cells).
//  IDA renamed sub_1_42D1B0 -> DwordListPushBack.
static int DwordListPushBack(PrimitiveGroupList *list, int value)
{
    int  *begin    = list->begin;
    int  *cur      = list->end;
    int   capacity = (begin != 0) ? ((list->capEnd - begin) >> 2) : 0;
    int   count    = (cur - begin) >> 2;

    if (count >= capacity)
    {
        int grown = (capacity != 0) ? capacity * 2 : 4;
        while (grown < count + 1)
            grown *= 2;
        int *block = (int *)LHAlloc(4u * (unsigned int)grown);
        if (block == 0)
            return value;
        for (int i = 0; i < count; ++i)
            block[i] = begin[i];
        if (begin != 0)
            LHFree((void *)begin);
        list->begin  = block;
        list->end    = block + count;
        list->capEnd = block + grown;
        cur          = list->end;
    }

    *cur = value;
    list->end = cur + 1;
    return value;
}

// The three vtable dispatches PrimitiveInstanceRegister drives.
typedef char *(*PrimitiveCreateInstanceFn)(char *);       // descriptor vt[2], offset 0x08
typedef void  (*PrimitiveBindDescriptorFn)(char *, char *, double);   // instance vt[5], 0x14
typedef void  (*PrimitiveKeyedStepFn)(char *, int);       // instance vt[13], 0x34

//  PrimitiveInstanceRegister  (sub_19D1AC0 -> 0x19D1AC0 - 0x19D1BAD, 237 B)
//  -- build one NEngine::CPrimitiveInstance out of its descriptor and register
//  it in the primitive-instance table.
//
//  int PrimitiveInstanceRegister(char *descriptor, int a2, int index, int group, double time)
//
//  cdecl (the caller cleans the 0x18 bytes: four 32-bit arguments plus the
//  64-bit `time`); 22 call sites, all of them primitive / mist / GUI creation
//  paths (plus KoreFinishMistInstance's a3 <= 0 store path, which passes the
//  -1 allocate sentinel, group 0 and the unk_1E2E7C0 double).  VM-internal.
//
//  Behaviour:
//    - descriptor->vt[2](descriptor) (vtable slot 2, offset 0x08) is the
//      descriptor's CreateInstance step (the NEngineInterface::CEnginePrimitiveXXX
//      descriptors -- StaticMesh, OceanWater, ... -- each allocate their own
//      NEngine::CPrimitiveInstanceXXX); when it answers null the incoming index
//      is returned untouched and nothing else runs;
//    - index == -1 is the "allocate" sentinel: the handle is popped off the
//      global handle pool with exactly the entry-0 pop WorkerChannelPostPooledSlot
//      performs (the (begin, end) pair at 0x20B6A2C / 0x20B6A30 + 20 * i, an
//      empty entry refilled by KoreHandlePoolRefill, the last element is the
//      handle and a non-empty pair is popped back by one word);
//    - the table is grown (PrimitiveTableResize, sub_1_42D590) when the index
//      is at or past the current count -- an unsigned compare, so it also
//      "grows" for the -1 sentinel -- the instance pointer is then stored in the
//      slot and stamped into the instance itself at +0x10 (its own handle);
//    - instance->vt[5](instance, descriptor, time) (slot 5, offset 0x14) is the
//      bind-to-descriptor step (the CPrimitiveInstanceStaticMesh body reads the
//      descriptor's own vt[1] kind, swaps its resource-info reference and moves
//      its time window onto `time`), and instance->vt[13](instance, a2)
//      (slot 13, offset 0x34) is the a2-keyed follow-up;
//    - finally, when the descriptor's +0x04 flag byte carries bit 2, the new
//      index is appended to owner group `group`'s list (DwordListPushBack
//      over the 0x20B6B68 + 20 * group record) -- the list sub_1_19D1650 later
//      walks to release the group's instances;
//    - the (possibly newly popped) index is returned.
//  [NOT byte-identical] placement-dependent (the E8 calls to KoreHandlePoolRefill
//  / PrimitiveTableResize / DwordListPushBack and the three vtable
//  dispatches, plus the high-VA g_dword_20B681C / g_dword_20B6820 and
//  g_koreHandlePool cells).
//  **Documented deviations:** (1) the pool pop is count-guarded, so an empty
//  pool keeps the -1 sentinel instead of the original's unconditional
//  begin[count-1] read -- KoreHandlePoolRefill is still a [remaining stub], so
//  the pool is empty in this build and every registration here keeps -1; and
//  (2) the table store is guarded on 0 <= index < the new count for the same
//  reason (the original stores unconditionally and would run off the front of
//  the table with the -1 sentinel).  The handle stamp, the two dispatches and
//  the group append still run.
//  IDA renamed sub_19D1AB0 -> PrimitiveInstanceRegister.
static int PrimitiveInstanceRegister(char *descriptor, int a2, int index, int group, double time)
{
    char *instance = (*(PrimitiveCreateInstanceFn)(*(DWORD *)descriptor + 8))(descriptor);
    if (instance == 0)
        return index;                                      // no instance for this descriptor

    if (index == -1)
    {
        KoreHandlePoolEntry *entry = &g_koreHandlePool[0];  // pool entry 0 -- the global handle pool
        int count = (int)(((char *)entry->end - (char *)entry->begin) >> 2);   // the element count (the original's byte math)

        if (count == 0)
        {
            KoreHandlePoolRefill((int)(void *)&g_koreHandlePool[0], 0);
            count = (int)(((char *)entry->end - (char *)entry->begin) >> 2);
        }
        if (count > 0)
            index = (int)entry->begin[count - 1];          // the handle is the pool's last element
        if ((((char *)entry->end - (char *)entry->begin) & ~3) != 0)   // a non-empty pair
            entry->end -= 1;                               // pop the handle back off the pool
    }

    if (index >= 0)
    {
        int count = (g_dword_20B6820 - g_dword_20B681C) >> 2;
        if ((unsigned)index >= (unsigned)count)
        {
            int *outPair[2];
            outPair[0] = 0;                                // the new slots' default (the original's local)
            count = PrimitiveTableResize(index + 1, outPair);
        }
        if (index < count)
            g_dword_20B681C[index] = (int)instance;        // the primitive-instance table slot
    }
    *(int *)(instance + 0x10) = index;                     // the instance's own handle stamp

    (*(PrimitiveBindDescriptorFn)(*(DWORD *)instance + 0x14))(instance, descriptor, time);
    (*(PrimitiveKeyedStepFn)(*(DWORD *)instance + 0x34))(instance, a2);

    if (((*(BYTE *)(descriptor + 4)) & 4) != 0)
    {
        int row = group + 1;
        if ((unsigned)row < 5u)                            // groups -1 .. 3 are the only records
            DwordListPushBack(&g_primitiveGroups[row], index);
    }
    return index;
}

// sub_19E2610 (0x19E2610 - 0x19E2672) -- finish the mist-instance VM record
// over the 156-byte engine buffer (cdecl: (buffer, a2, a3)).  111 callers;
// VM-internal.  a3 > 0: the update path -- esi = the buffer, eax = the
// second arg, edi = the third arg (the usercall first arg); WorkerChannelPost-
// PooledSlot ("(a1@<edi>=a3, buffer, a2)", sub_19D19C0) and its return value.
// a3 <= 0:
// WorkerWaitAndFlush() (the wait/flush step), PrimitiveInstanceRegister(buffer,
// *(table + 4*a2), -1, 0, unk_1E2E7C0) (the store path) and WorkerCommit() (the
// commit), and the store path's result.  [NOT byte-identical] placement-
// dependent (E8 calls into the deep chains + the abs globals); the deep chains
// are [remaining stubs] in this build.
static int KoreFinishMistInstance(void *buffer, int a2, int a3)
{
    if (a3 > 0)
        return WorkerChannelPostPooledSlot(a3, (int)(void *)buffer, a2);   // a1@<edi> = a3 (the third arg)
    WorkerWaitAndFlush();                              // the wait/flush step
    int v4 = PrimitiveInstanceRegister((char *)buffer, g_unk_20B6848[a2], -1, 0, g_unk_1E2E7C0);  // the store path
    WorkerCommit();                              // the commit
    return v4;
}
// 0x19E19B0 (0x19E19B0 - 0x19E19B7) -- 7-byte thiscall that installs the
// NEngineInterface::CEnginePrimitive vftable (0x1AEEBAC) at [this+0].
// 130 callers; VM-internal.  Byte-identical: __declspec(naked) inline asm
// of the original's exact 7 bytes (mov dword ptr [ecx], 0x1AEEBAC; retn).
// The original writes only [ecx] and never touches eax, so the return value
// is whatever the caller's eax held at the call site (same as the original).
static __declspec(naked) int KoreCommitRecordBuffer(int obj)
{ (void)obj;
  __asm
  {
    mov     dword ptr [ecx], 0x1AEEBAC
    ret
  }
}
// The thiscall dispatch (the record buffer in ECX) used at the direct call site.
typedef int (__thiscall *KoreCommitRecordBufferFn)(int);
// sub_5D93D0 (0x5D93D0) -- the number-cell reader.  Implemented above as
// KorePopNumberValue (the earlier 0.0 stub replaced).

// ----------------------------------------------------------------
//  SharedSlotFormat (0x1A01670) -- module-private copy of the gamemain.cpp
//  static (vsprintf into a shared slot); the EngineTest
//  GetSelectedPrimitiveResourceID wrapper needs it in this translation unit.
// ----------------------------------------------------------------
static F3SharedBuffer **SharedSlotFormat(F3SharedBuffer **out, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);

    int flen = (int)strlen(fmt);
    unsigned char *raw = (unsigned char *)malloc((unsigned)(flen + 1032));
    if (raw != 0)
    {
        *(DWORD *)raw = 56797;
        char *buf = (char *)(raw + 2);
        int written = vsprintf_s(buf, (unsigned)(flen + 1024), fmt, ap);
        if (written <= flen + 1024)
        {
            F3SharedBuffer *nb = 0;
            if (buf != 0 && *buf != 0)
            {
                nb = (F3SharedBuffer *)LHAlloc(16);
                if (nb != 0)
                {
                    nb->data = 0;
                    nb->length = 0;
                    nb->capacity = 0;
                    unsigned int len = 0;
                    while (buf[len] != 0)
                        len++;
                    SharedBufferAssign(nb, buf, len);
                    nb->refcount = 1;
                }
            }
            if (*out != 0)
            {
                if (InterlockedDecrement(&(*out)->refcount) <= 0)
                    SharedBufferFree(*out);
                *out = 0;
            }
            if (nb != 0)
                *out = nb;
        }
        if (*(DWORD *)raw == 56797)
            free(raw);
    }
    va_end(ap);
    return out;
}

//  ReleaseLookupCtrl -- the {value, ctrl} pair epilogue shared by
//  EngineLuaDebugTable / RegisterEngineTest: drop one reference to the
//  refcounted control block; at zero, dispatch its release callback
//  (block+4 with the block+8 context) and LHFree the block.
static void ReleaseLookupCtrl(DWORD ctrl)
{
    if (ctrl != 0 && InterlockedDecrement((volatile LONG *)ctrl) == 0)
    {
        DWORD *b = (DWORD *)ctrl;
        ((void (*)(DWORD))b[1])(b[2]);
        LHFree((void *)b);
    }
}

// ----------------------------------------------------------------
//  The five EngineTest C wrappers (the function pointers the registration
//  stores in the "EngineTest" table value array; only referenced by address).
// ----------------------------------------------------------------

// sub_70DCE0 (0x70DCE0 - 0x70DDAE) -- AddMistInstance: build the 156-byte
// mist-instance record (the scalar at +0x30, the third vector at +0x58),
// run it through the VM record ops, and commit.  The direction-vector
// buffer is separate (the F3Vector4Init 112-byte init), as in the original
// (v9 vs v15).
static int EngineTestAddMistInstance(const void *a1, const void *a2, const void *a3, float a4)
{
    char buf[0x9C];                                // the 156-byte record buffer
    char dirbuf[0x70];                             // the 112-byte direction-vector buffer
    float  f   = *(float *)(buf + 0x30);
    float *vec = (float *)dirbuf;                  // direction = a2 - a1
    float *a3v = (float *)(buf + 0x58);            // the third vector
    int   i;

    F3Vector4Init(vec);                            // sub_4171A0
    for (i = 0; i < 4; i++)
        vec[i] = ((const float *)a2)[i] - ((const float *)a1)[i];
    for (i = 0; i < 4; i++)
        a3v[i] = ((const float *)a3)[i];
    f = a4;
    KoreBeginMistInstance(buf, 0, vec);            // sub_19DD510
    int core = KoreGetVMCore();                    // sub_673C50
    void **vt = (void **)(*(void **)(core));
    int x = ((int (__thiscall *)(int, int))vt[5])(core, 1);   // vtable +0x14, arg 1 (thiscall, this = core)
    int y = ((KoreEngineStateQueryFn)KoreEngineStateQuery)(x);   // sub_7E2470
    KoreFinishMistInstance(buf, y, 0);             // sub_19E2610 (a3 = 0 -> the store path)
    return ((KoreCommitRecordBufferFn)KoreCommitRecordBuffer)((int)(void *)buf);   // sub_19E19B0 (0x19E19B0 - 0x19E19B7)
}

// sub_70DBD0 (0x70DBD0 - 0x70DD28) -- UpdateMaterialParameterFloat: push the
// first slot's string onto the VM stack and run the material FLOAT update.
static F3SharedBuffer **EngineTestUpdateMaterialParameterFloat(F3SharedBuffer **slot1, F3SharedBuffer **slot2, F3SharedBuffer **slot3, float value)
{
    DWORD scratch;
    const char *s = GetSlotString(slot1);
    KorePushString(&scratch, s);                   // sub_18982A0
    return (F3SharedBuffer **)KoreMaterialUpdateFloat((int)scratch, (int)slot2, (int)slot3, value, 1);   // sub_19E23D0
}

// sub_70DC30 (0x70DC30 - 0x70DC87) -- UpdateMaterialParameterVec4: push the
// first slot's string onto the VM stack and run the material VEC4 update.
static F3SharedBuffer **EngineTestUpdateMaterialParameterVec4(F3SharedBuffer **slot1, F3SharedBuffer **slot2, F3SharedBuffer **slot3, F3SharedBuffer **slot4)
{
    DWORD scratch;
    const char *s = GetSlotString(slot1);
    KorePushString(&scratch, s);                   // sub_18982A0
    return (F3SharedBuffer **)KoreMaterialUpdateVec4((int)scratch, (int)slot2, (int)slot3, (int)slot4, 1);   // sub_19E2370
}

// sub_70DC90 (0x70DC90 - 0x70DCDD) -- GetSelectedPrimitiveResourceID: read
// the selected primitive's resource id and format it "%u" into the out slot.
static F3SharedBuffer **EngineTestGetSelectedPrimitiveResourceID(F3SharedBuffer **out)
{
    int v;
    KoreReadSelectedPrimitiveID(&v);               // KoreReadSelectedPrimitiveID (value re-read from the local)
    InitSharedSlot(out);
    SharedSlotFormat(out, "%u", v);
    return out;
}

// sub_70DB80 (0x70DB80 - 0x70DB84) -- SetSelectedPrimitive: the 5-byte jmp
// thunk to the VM store op.  [NOT byte-identical] placement-dependent
// (the relative `jmp` displacement depends on where the thunk lands).
static int EngineTestSetSelectedPrimitive(int id)
{ return KoreStoreSelectedPrimitive(id); }         // sub_19DE1B0

// ----------------------------------------------------------------
//  The five upvalue-marshalling functions (the builtin-closure C functions
//  handed to KoreRegisterBuiltinClosure: they pull the first Lua value off
//  the VM stack -- tag 7 = table (data+16), tag 2 = string (data+0), else
//  0 -- and dispatch to the wrapper with the converted arguments).
// ----------------------------------------------------------------

// sub_70DEC0 (0x70DEC0 - 0x70DE4F) -- the AddMistInstance dispatcher: pull
// the three remaining Lua arguments (converting each to a VM value) and call
// the wrapper with the first.
static int EngineTestDispatchSlotString(int fn, int vm, int base)
{
    KoreGetNumberArg(vm, base + 3);                // sub_408200 (discarded)
    void *s3 = KoreGetArgSlot(vm, base + 2);       // sub_4072D0
    ((KoreSlotToValueFn)KoreSlotToValue)(*(int *)s3);   // sub_62AF90
    void *s2 = KoreGetArgSlot(vm, base + 1);       // sub_4072D0
    ((KoreSlotToValueFn)KoreSlotToValue)(*(int *)s2);   // sub_62AF90
    void *s1 = KoreGetArgSlot(vm, base);           // sub_4072D0
    int v = ((KoreSlotToValueFn)KoreSlotToValue)(*(int *)s1);   // sub_62AF90
    ((void (*)(int))fn)(v);
    return 0;
}

// sub_70E0D0 (0x70E0D0 - 0x70E11F) -- AddMistInstance upvalue (80 bytes):
// pull the first Lua value and dispatch to EngineTestDispatchSlotString.
static int EngineTestAddMistInstanceUpvalue(int vm)
{
    int  sp   = *(int *)((char *)vm + 32);
    int  slot = *(int *)(sp - 8);
    int  tag  = *(int *)(slot + 16);
    int *data = (int *)(slot + 12);
    if (tag == 7)
        return EngineTestDispatchSlotString(data[4], vm, 1);
    if (tag == 2)
        return EngineTestDispatchSlotString(data[0], vm, 1);
    return EngineTestDispatchSlotString(0, vm, 1);
}

// sub_70DF40 (0x70DF40 - 0x70DFF0) -- the UpdateMaterialParameterFloat
// dispatcher: pull the number arg 4 + the three string args 1-3 (into fresh
// shared slots), call the wrapper, release the slots.
static int EngineTestDispatchFloatStrings(int fn, int vm, int base)
{
    float f = (float)KoreGetNumberArg(vm, base + 3);        // sub_408200
    F3SharedBuffer *s3 = 0, *s2 = 0, *s1 = 0;
    SetSharedSlot(&s3, KoreGetArgStringBytes(vm, base + 2), -1);  // sub_407370
    SetSharedSlot(&s2, KoreGetArgStringBytes(vm, base + 1), -1);
    SetSharedSlot(&s1, KoreGetArgStringBytes(vm, base), -1);
    ((void (*)(F3SharedBuffer **, F3SharedBuffer **, F3SharedBuffer **, float))fn)(&s1, &s2, &s3, f);
    ReleaseSharedSlot(&s1);
    ReleaseSharedSlot(&s2);
    ReleaseSharedSlot(&s3);
    return 0;
}

// sub_70E120 (0x70E120 - 0x70E16F) -- UpdateMaterialParameterFloat upvalue.
static int EngineTestUpdateMaterialParameterFloatUpvalue(int vm)
{
    int  sp   = *(int *)((char *)vm + 32);
    int  slot = *(int *)(sp - 8);
    int  tag  = *(int *)(slot + 16);
    int *data = (int *)(slot + 12);
    if (tag == 7)
        return EngineTestDispatchFloatStrings(data[4], vm, 1);
    if (tag == 2)
        return EngineTestDispatchFloatStrings(data[0], vm, 1);
    return EngineTestDispatchFloatStrings(0, vm, 1);
}

// sub_70DFF0 (0x70DFF0 - 0x70E0CF) -- the UpdateMaterialParameterVec4
// dispatcher: pull the int arg 4 + the three string args 1-3 (into fresh
// shared slots), call the wrapper, release the slots.
static int EngineTestDispatchIntStrings(int fn, int vm, int base)
{
    void *n = KoreGetArgSlot(vm, base + 3);                // sub_4072D0
    int i = ((KoreSlotToIntFn)KoreSlotToInt)(*(int *)n);   // sub_62AFF0
    F3SharedBuffer *s3 = 0, *s2 = 0, *s1 = 0;
    SetSharedSlot(&s3, KoreGetArgStringBytes(vm, base + 2), -1);  // sub_407370
    SetSharedSlot(&s2, KoreGetArgStringBytes(vm, base + 1), -1);
    SetSharedSlot(&s1, KoreGetArgStringBytes(vm, base), -1);
    ((void (*)(F3SharedBuffer **, F3SharedBuffer **, F3SharedBuffer **, int))fn)(&s1, &s2, &s3, i);
    ReleaseSharedSlot(&s1);
    ReleaseSharedSlot(&s2);
    ReleaseSharedSlot(&s3);
    return 0;
}

// sub_70E170 (0x70E170 - 0x70E1BF) -- UpdateMaterialParameterVec4 upvalue.
static int EngineTestUpdateMaterialParameterVec4Upvalue(int vm)
{
    int  sp   = *(int *)((char *)vm + 32);
    int  slot = *(int *)(sp - 8);
    int  tag  = *(int *)(slot + 16);
    int *data = (int *)(slot + 12);
    if (tag == 7)
        return EngineTestDispatchIntStrings(data[4], vm, 1);
    if (tag == 2)
        return EngineTestDispatchIntStrings(data[0], vm, 1);
    return EngineTestDispatchIntStrings(0, vm, 1);
}

// sub_70E1C0 (0x70E1C0 - 0x70E251) -- the GetSelectedPrimitiveResourceID
// dispatcher: call the wrapper into a temp slot, ref/release it, and append
// the block's C string to the VM value stack (KoreAppendString, sub_407070);
// an empty slot instead appends an 8-byte empty value-array record.
static int EngineTestDispatchReturnString(int fn, int vm)
{
    F3SharedBuffer *slot = 0;
    F3SharedBuffer *block = 0;
    ((void (*)(F3SharedBuffer **))fn)(&slot);
    RefSharedSlot(&block, &slot);               // thiscall (sub_1A012C0)
    ReleaseSharedSlot(&slot);
    if (block != 0)
    {
        const char *data = block->data;
        if (data != 0)
        {
            KoreAppendString(vm, data, (int)strlen(data));   // sub_407070
            ReleaseSharedSlot(&block);
            return 1;
        }
        int cursor = *(int *)((char *)vm + 0x1C);
        *(int *)(cursor + 4) = 0;
        *(int *)((char *)vm + 0x1C) = cursor + 8;
    }
    else
    {
        KoreAppendString(vm, "", 0);            // sub_407070 (the empty string)
    }
    ReleaseSharedSlot(&block);
    return 1;
}

// sub_70E4A0 (0x70E4A0 - 0x70E4EF) -- GetSelectedPrimitiveResourceID upvalue.
static int EngineTestGetSelectedPrimitiveResourceIDUpvalue(int vm)
{
    int  sp   = *(int *)((char *)vm + 32);
    int  slot = *(int *)(sp - 8);
    int  tag  = *(int *)(slot + 16);
    int *data = (int *)(slot + 12);
    if (tag == 7)
        return EngineTestDispatchReturnString(data[4], vm);
    if (tag == 2)
        return EngineTestDispatchReturnString(data[0], vm);
    return EngineTestDispatchReturnString(0, vm);
}

// sub_63E1F0 (0x63E1F0 - 0x63E26A) -- SetSelectedPrimitive upvalue (122
// bytes): pull the first Lua value (the stored C function pointer), pop the
// optional number argument (0.0 when the stack is empty), and call the
// function with it.
static int EngineTestSetSelectedPrimitiveUpvalue(int vm)
{
    int  sp   = *(int *)((char *)vm + 32);
    int  slot = *(int *)(sp - 8);
    int *data = (int *)(slot + 12);
    int  tag  = *(int *)(slot + 16);
    void *p;
    if (tag == 7)
        p = (void *)data[4];
    else if (tag == 2)
        p = (void *)data[0];
    else
        p = 0;
    void *fn = *(void **)p;
    double d = (sp < *(int *)((char *)vm + 28))
        ? KorePopNumberValue(vm, sp)             // sub_5D93D0
        : 0.0;
    ((void (*)(double))fn)(d);
    return 0;
}

// ----------------------------------------------------------------
//  EngineLuaDebugTable / EngineLuaEnsureTable / EngineLuaRegisterNamedClosure
//  -- the table-ensuring and method-registration ops.
// ----------------------------------------------------------------

// sub_67C2B0 (0x67C2B0 - 0x67C381) -- EngineLuaEnsureTable: intern/look up
// NAME on the module context (KoreLookupBuiltinValue, sub_67C180); when found
// (or the context is empty) copy the {value, ctrl} pair to OUT with a
// transient increment/decrement of its ctrl block; otherwise create the table
// for the name on the module value stack (the sub_5DF650 pair fetch over the
// buffer's +0xCC cell, the sub_5DC450 8-byte reserve, KorePushEmptyTable,
// KoreRegisterBuiltinName(-2), roll back), re-look-up into OUT and release
// the first temp.  thiscall + `retn 8` (the {value, ctrl} context pair in
// ECX, OUT and NAME on the stack).  VM-internal.
static DWORD *EngineLuaEnsureTable(DWORD *thisPair, DWORD *out, const char *name)
{
    DWORD pair[2];
    KoreLookupBuiltinValue(thisPair, pair, name);           // sub_67C180
    if (pair[0] != 0 || thisPair[0] == 0)
    {
        out[0] = pair[0];
        out[1] = pair[1];
        if (pair[1] != 0)
        {
            InterlockedIncrement((volatile LONG *)pair[1]);
            ReleaseLookupCtrl(pair[1]);   // decrement; dispatch + LHFree at 0
        }
    }
    else
    {
        DWORD *table = *(DWORD **)thisPair;   // the table object (thisPair[0])
        DWORD *buffer = *(DWORD **)table;     // its value-stack buffer object
        DWORD  cursor = *(DWORD *)(buffer + 0x1C);
        KoreGlobalGetByIntPair((int)buffer, (int)*(DWORD **)buffer + 204,
                               (int)*(DWORD *)(table + 4), (int *)cursor);   // sub_5DF650
        *(DWORD *)(buffer + 0x1C) = cursor + 8;
        KorePushEmptyTable((int)buffer, 0, 0);                // sub_5DEC20
        KoreRegisterBuiltinName((int)buffer, -2, name);       // sub_4076D0
        *(DWORD *)(buffer + 0x1C) = cursor;                   // roll back
        KoreLookupBuiltinValue(thisPair, out, name);          // sub_67C180 (re-look-up)
        KoreReleaseLookupPair(pair);                          // sub_6179D0
    }
    return out;
}

// sub_633E70 (0x633E70 - 0x633EE8) -- EngineLuaDebugTable: build the global-
// table context on the module (EngineLuaGlobalTable, sub_67C390), ensure the
// table named by the g_slot_1DBDC78 slot ("Debug") into OUT, drop the pair's
// ctrl block, and return OUT.  10+ callers (the module-registration family).
static DWORD *EngineLuaDebugTable(DWORD *out, int luaModule)
{
    EngineLuaGlobalTable((int *)out, luaModule);   // sub_67C390
    const char *name = GetSlotString(&g_slot_1DBDC78);
    EngineLuaEnsureTable(out, out, name);          // sub_67C2B0 (this = out = OUT)
    ReleaseLookupCtrl(out[1]);                     // the epilogue release
    return out;
}

// sub_640870 / sub_70E320 / sub_70E3A0 / sub_70E420 / sub_70E530 -- the five
// 124-byte registration helpers (identical except for the upvalue-marshalling
// function embedded in each body): when the {value, ctrl} context pair's
// value is set, run the sub_5DF650 pair fetch over the buffer's +0xCC cell
// (storing its result in the current top value cell), take the fresh value
// array slot from sub_5DC450 (the 8-byte reserve), store the C wrapper
// pointer in the slot, install the builtin closure (the upvalue fn, 1
// upvalue), store the name in the global table (EngineLuaStoreGlobalName),
// register the builtin name (KoreRegisterBuiltinName, -2), and roll the stack
// back.  thiscall + `retn 8` (the context pair in ECX, NAME and WRAPPER on
// the stack).  VM-internal.  (sub_640870 / sub_70E530 are shared with other
// module registrations; sub_70E320 / sub_70E3A0 / sub_70E420 are EngineTest-
// specific.)  One shared implementation here takes the upvalue as a parameter.
static DWORD EngineLuaRegisterNamedClosure(DWORD *pair, const char *name, int wrapper, int upvalue)
{
    DWORD value = pair[0];
    if (value != 0)
    {
        DWORD *table = *(DWORD **)value;   // the value-stack buffer object
        DWORD  cursor = *(DWORD *)(table + 0x1C);
        KoreGlobalGetByIntPair((int)table, (int)*(DWORD **)table + 204,
                               (int)*(DWORD *)(value + 4), (int *)cursor);   // sub_5DF650
        *(DWORD *)(table + 0x1C) = cursor + 8;
        DWORD *slot = (DWORD *)KoreValueArraySlot(table, 4);              // sub_5DC450
        *slot = (DWORD)wrapper;
        KoreRegisterBuiltinClosure((int)table, upvalue, 1);
        EngineLuaStoreGlobalName(pair, table, name);                      // EngineLuaStoreGlobalName (sub_67C540)
        KoreRegisterBuiltinName((int)table, -2, name);                    // sub_4076D0
        *(DWORD *)(table + 0x1C) = cursor;                                // roll back
    }
    return value;
}

// ResetEngineTest  (nullsub_28, 0x70DBB0 - 0x70DBB1) -- the one-byte `retn`
// no-op called immediately before RegisterEngineTest by ReinitEngineLua
// (0x61A56F, with the Lua module pushed) and RunFrontEnd (0x61D5F6, no
// argument).  Byte-identical: the single `retn`.
__declspec(naked)
void ResetEngineTest(int luaModule)
{
    (void)luaModule;
    __asm { retn }
}

// RegisterEngineTest  (sub_70DDB0, 0x70DDB0 - 0x70DEBA) -- register the
// "Debug.EngineTest" Lua module (see the section header above).  [NOT
// byte-identical] placement-dependent (relative calls) and it references
// the high-VA .rdata method-name strings.
void RegisterEngineTest(int luaModule)
{
    DWORD classPair[2];   // the "Debug" table pair {value, ctrl}
    DWORD testPair[2];    // the "EngineTest" table pair {value, ctrl}

    EngineLuaDebugTable(classPair, luaModule);                       // sub_633E70
    EngineLuaEnsureTable(classPair, testPair, "EngineTest");         // sub_67C2B0
    EngineLuaRegisterNamedClosure(testPair, "AddMistInstance",                 (int)EngineTestAddMistInstance,                  (int)EngineTestAddMistInstanceUpvalue);                  // sub_70E320
    EngineLuaRegisterNamedClosure(testPair, "UpdateMaterialParameterFloat",    (int)EngineTestUpdateMaterialParameterFloat,     (int)EngineTestUpdateMaterialParameterFloatUpvalue);   // sub_70E3A0
    EngineLuaRegisterNamedClosure(testPair, "UpdateMaterialParameterVec4",     (int)EngineTestUpdateMaterialParameterVec4,      (int)EngineTestUpdateMaterialParameterVec4Upvalue);    // sub_70E420
    EngineLuaRegisterNamedClosure(testPair, "GetSelectedPrimitiveResourceID",  (int)EngineTestGetSelectedPrimitiveResourceID,   (int)EngineTestGetSelectedPrimitiveResourceIDUpvalue); // sub_70E530
    EngineLuaRegisterNamedClosure(testPair, "SetSelectedPrimitive",            (int)EngineTestSetSelectedPrimitive,             (int)EngineTestSetSelectedPrimitiveUpvalue);       // sub_640870

    ReleaseLookupCtrl(testPair[1]);                                  // epilogue: release the EngineTest pair's ctrl
    testPair[0] = 0;
    testPair[1] = 0;
    ReleaseLookupCtrl(classPair[1]);                                 // release the Debug pair's ctrl
}

int ReinitEngineLua(void *obj, int flag)
{
    DWORD *dw = (DWORD *)obj;

    // 1. Release the old CLuaManager (+0xC0); remember if it was empty.
    int wasEmpty = (dw[0xC0 / 4] == 0);
    if (dw[0xC0 / 4] != 0)
    {
        void *old0C0 = (void *)dw[0xC0 / 4];
        void **vt    = (void **)*(void **)old0C0;
        ((void (*)(void *, int))vt[0])(old0C0, 1);   // deleting dtor
        dw[0xC0 / 4] = 0;
    }

    // 2. Clear the net manager's +0x1C sub-object list.
    CNetLuaEventManagerListReset(CNetManagerSlot1C(GetNetManager()));

    // 3. Release the old Lua module (+0xBC); build the fresh one.
    if (dw[0xBC / 4] != 0)
    {
        DestroyLuaModule((int)dw[0xBC / 4]);
        dw[0xBC / 4] = 0;
    }
    dw[0xBC / 4] = (DWORD)CreateLuaModule();

    // 4. Build the new CLuaManager (8 bytes) over the fresh Lua module +
    //    the engine's +0x98 sorted map.  (The original re-reads and
    //    re-releases +0xC0 here, but it is always 0 -- cleared in step 1
    //    -- so that branch is dead.)
    int luaMgr = 0;
    void *newMgr = LHAlloc(8);
    if (newMgr != 0)
        luaMgr = (int)CLuaManagerCtor(newMgr, (void *)dw[0xBC / 4], (void *)dw[0x98 / 4]);
    dw[0xC0 / 4] = (DWORD)luaMgr;

    CLuaManagerRunSerialiseScript((void *)luaMgr);
    RegisterEngineLuaFunctions((int)dw[0xBC / 4]);

    // 5. First-time init: build the startup-script path and run the
    //    Lua startup scripts.
    if (wasEmpty)
    {
        int startup = 0;
        SharedSlotConcat((F3SharedBuffer **)&startup, &g_unk_1DBE2B4, &g_unk_1DBDA6C);
        RunLuaStartupScripts((int)dw[0xBC / 4], (F3SharedBuffer **)&startup);
        ReleaseSharedSlot((F3SharedBuffer **)&startup);
    }

    // 6. Optional "EngineTest" module.
    if (flag != 0)
    {
        ResetEngineTest((int)dw[0xBC / 4]);
        RegisterEngineTest((int)dw[0xBC / 4]);
    }

    // 7. (The original calls the nullsub_27 no-op when +0xC0 is set.)
    if (dw[0xC0 / 4] != 0)
        nullsub_27();

    // 8. Build the CEntityScriptHandleManager (80 bytes) into +0xC4.
    int  esm    = 0;
    void *esmMem = LHAlloc(0x50);
    if (esmMem != 0)
        esm = (int)CEntityScriptHandleManagerCtor(esmMem, dw[0xBC / 4]);
    if (dw[0xC4 / 4] != 0)
    {
        void *old0C4 = (void *)dw[0xC4 / 4];
        void **vt    = (void **)*(void **)old0C4;
        ((void (*)(void *, int))vt[0])(old0C4, 1);   // deleting dtor
    }
    dw[0xC4 / 4] = (DWORD)esm;
    return esm;
}

// =============================================================
//  The "Character Interaction Setup" closure-registration chain
//  (sub_CB4BD0 / sub_CB4CF0 + the value-stack push helpers they run).
//  Exported to engine/gamemain_gui.cpp's CharacterInteractionSetup
//  (sub_CB2D00) through luavm.h.
// =============================================================

//  0x1DBDA98 -- the 0x100-byte "Slun" Destination scratch buffer (the
//  original's .data holds the -1 word pair; modelled zeroed here).
static char g_DestinationBuffer[0x100] = { 0 };
//  0x1DBDB97 -- the Slun-format success flag byte (the original's .data holds
//  the -1 word pair; IDA name byte_4_1DBDB57).
static unsigned char g_byte_1DBDB97 = 0xFF;

//  sub_628CF0  (sub_628CE0, 0x628CF0 - 0x628CF5) -- the Destination-buffer
//  getter: returns &Destination (0x1DBDA98).
static char *LuaSlunBuffer(void)
{
    return g_DestinationBuffer;
}

//  sub_628D00  (sub_628CF0, 0x628D00 - 0x628DAE, 173 bytes) -- the "Slun"
//  builtin closure body (cdecl, a1 = the KoreVM table): resolve frame 1's
//  index/info over the "Slun" name, then -- when the cursor-minus-8 cell is at
//  or above the value-stack end and KoreFormatValue formats it -- strncpy the
//  formatted value into the Destination buffer (clearing g_byte_1DBDB97);
//  otherwise zero the buffer's first byte.  Always returns 0.  Registered as
//  the builtin closure by CharacterInteractionClosure7 / 5 below.
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  strncpy_s CRT dispatch).
static int LuaSlunClosure(int *a1)
{
    int fr[142];                                   // the 568-byte frame record
    KoreResolveFrameIndex((int)a1, 1, fr);              // sub_5D9240
    KoreResolveFrameInfo((int)a1, "Slun", fr);          // sub_5E1520
    int *cell = (int *)(a1[7] - 8);                // the cursor-minus-8 cell
    if ((unsigned int)cell >= (unsigned int)a1[8])
    {
        const char *v2 = (const char *)KoreFormatValue((int)a1, (int)cell, 0);   // sub_5EF090
        if (v2 != 0)
        {
            strncpy_s(g_DestinationBuffer, 0x100, v2, 0xFF);
            g_byte_1DBDB97 = 0;
            return 0;
        }
    }
    g_DestinationBuffer[0] = 0;
    return 0;
}

//  EngineScriptHandleManager  (sub_61A2C0, 0x61A2C0 - 0x61A2C7, 7 bytes) -- the
//  engine's +0xC4 slot getter: thiscall `mov eax,[ecx+0C4h]; retn`.  The PDB
//  names the slot Concurrency::details::SchedulerProxy::
//  GetNumNestedThreadSubscriptions (the engine is typed as a PPL context), but
//  ReinitEngineLua (sub_61A470) stores the 80-byte CEntityScriptHandleManager
//  (sub_6E9620) here -- the same field gameengine.h models as member0xC4 -- so
//  the slot is the engine's entity-script-handle manager.  Sibling of
//  CGameEngineGetSerialiseTypesOwner (sub_61A2A0, +0xB8, above) and the
//  EngineSlotA0 / EngineNetSaveGame / EngineSlot28 getters in
//  engine/gamemain_gui.cpp.  [NOT byte-identical] the project keeps the trivial
//  getters as plain C++.
static int EngineScriptHandleManager(int engine)
{
    return *(DWORD *)(engine + 0xC4);
}

//  CoreScriptHandleManager  (sub_6E7F20, 0x6E7F20 - 0x6E7F2D, 13 bytes) -- the
//  VM-core thunk: `call KoreGetVMCore; mov ecx,[ecx+8]; jmp
//  EngineScriptHandleManager` -- the engine (the VM core's +8 slot) entity-
//  script-handle manager, exactly like CoreNetSaveGame (sub_673BD0).  The 29
//  callers binary-wide feed the result into the sub_6E8E80 value converter
//  (sub_6E8E90 -> ScriptValueConverter, implemented below) as its thiscall
//  receiver (e.g.
//  LuaStackPushConverted below, sub_630BC0 / sub_6F99F0, sub_C86FE0, ...).
//  [NOT byte-identical] placement-dependent (the relative E8 call / E9 tail jmp).
static int CoreScriptHandleManager(void)
{
    return EngineScriptHandleManager(*(int *)(KoreGetVMCore() + 8));
}

// =============================================================
//  The CEntityScriptHandleManager entry-map cluster: the sub_6E8E90
//  value converter (ScriptValueConverter) and the handle-tree /
//  handle-wrapper helpers it runs (sub_6E7FD0 .. sub_6EDCA0).
//
//  The manager's +4 object is the MSVC-style red-black entry map built by
//  CEntityScriptHandleManagerCtor's sub_6ECE40 (the self-cell head at +0,
//  the 80-byte tree header at +0x18, the size word at +0x1C): 80-byte nodes
//  {left +0, parent +4, right +8, 8-byte key +0xC, wrapper A +0x14, wrapper
//  B +0x2C, use-count +0x44, init-flag +0x48, colour +0x4C, sentinel flag
//  +0x4D}.  The query / value object (a2) carries the +0x18 8-byte key, the
//  +0x94 entry object, the +0x9C shared slot and the +0xAC flag byte.
//  ScriptValueConverter finds (or creates) the query's entry, bumps its
//  use-count, lazily initialises the entry's wrapper B over the query object
//  and returns the wrapper -- the pointer the LuaStackPushConverted
//  (sub_6F99F0 / sub_630BC0) value-array slot keeps.
// =============================================================

//  Module-local externs: the pause-debug node helpers (declared in
//  gamemain_internal.h, which this module does not include).
extern void PauseDebugDNameNodeCtor(DWORD *obj);
extern DWORD PauseDebugSharedNodeRef(DWORD *obj, DWORD a2);
extern DWORD PauseDebugSharedNodeRelease(DWORD *obj);
extern DWORD PauseDebugSharedNodeFinalize(DWORD *obj);

//  The NTools::CTrackingPointer<CEntity> vftable (0x1AEA788) -- the
//  module-local placeholder, the same modelling gamemain_gui.cpp uses.
static void *g_NToolsCTrackingPointerCEntityVtable[1] = { 0 };

//  EntryKeyLess  (0x77DCD0 - 0x77DD09) -- the 8-byte entry-key comparison
//  (module-local copy of the gamemain_gui.cpp static): 1 when a[0] < b[0],
//  or a[0] == b[0] and a[1] < b[1] -- word 0 dominates the ordering.
static int EntryKeyLess(int *a, int *b)
{
    if ((unsigned)a[0] < (unsigned)b[0])
        return 1;
    if ((unsigned)a[0] > (unsigned)b[0])
        return 0;
    return (unsigned)a[1] < (unsigned)b[1];
}

//  HandleWrapperInit  (sub_1_6E7FC0, 0x6E7FD0 - 0x6E805C) -- the 0x18-byte
//  handle-wrapper initialiser (thiscall): DNameNodeCtor, the CTrackingPointer
//  vftable store, the PauseDebugSharedNodeRef share, the 8-byte
//  _ReaderWriterLock (two-word zero), InitSharedSlot, the +0x14 flag clear
//  and the live-count bump; when src != 0 the lock takes src's +0x18/+0x1C
//  key pair, the slot copies src+0x9C and the flag latches when src's +0x94
//  entry reports type 2 (vtable slot 20) with a +0x18 word clear.  Returns
//  obj.  [NOT byte-identical] placement-dependent (the relative E8 calls +
//  the push esi/edi/ebp/ebx prologue).
static int *HandleWrapperInit(int *obj, int *src)
{
    PauseDebugDNameNodeCtor((DWORD *)obj);
    obj[0] = (int)g_NToolsCTrackingPointerCEntityVtable;
    PauseDebugSharedNodeRef((DWORD *)obj, (DWORD)src);
    obj[2] = 0;                                        // the lock ctor's zero
    obj[3] = 0;
    InitSharedSlot((F3SharedBuffer **)(obj + 4));
    *(unsigned char *)((char *)obj + 0x14) = 0;
    ++g_dword_1DC265C;
    if (src != 0)
    {
        obj[2] = src[6];                               // +0x18 key word 0
        obj[3] = src[7];                               // +0x1C key word 1
        CopySharedSlot((F3SharedBuffer **)(obj + 4), (F3SharedBuffer **)(src + 39));
        int entryObj = src[37];                        // +0x94 entry object
        if (entryObj != 0
            && ((int (__thiscall *)(int))(*(int *)entryObj + 0x50))(entryObj) == 2
            && *(unsigned char *)((char *)(entryObj) + 0x18) == 0)
            *(unsigned char *)((char *)obj + 0x14) = 1;
    }
    return obj;
}

//  HandleWrapperCopy  (sub_1_6E8050, 0x6E8060 - 0x6E80BF) -- the wrapper copy
//  ctor (thiscall): DNameNodeCtor + vftable + the node resolution (when the
//  source holder's node is live and its word nonzero, share that word; else
//  release the source node; else share null) + the lock pair copy + the
//  RefSharedSlot of the +0x10 slot + the flag copy + the live-count bump.
//  Returns obj.  [NOT byte-identical] placement-dependent.
static int *HandleWrapperCopy(int *obj, int *src)
{
    PauseDebugDNameNodeCtor((DWORD *)obj);
    obj[0] = (int)g_NToolsCTrackingPointerCEntityVtable;
    int *holder = (int *)src[1];
    if (holder != 0 && *holder != 0)
        holder = (int *)*holder;
    else
    {
        PauseDebugSharedNodeRelease((DWORD *)src);
        holder = 0;
    }
    PauseDebugSharedNodeRef((DWORD *)obj, (DWORD)holder);
    obj[2] = src[2];
    obj[3] = src[3];
    RefSharedSlot((F3SharedBuffer **)(obj + 4), (F3SharedBuffer **)(src + 4));
    *(unsigned char *)((char *)obj + 0x14) = *(unsigned char *)((char *)src + 0x14);
    ++g_dword_1DC265C;
    return obj;
}

//  HandleWrapperAssign  (sub_1_6EB910, 0x6EB920 - 0x6EB96E) -- the wrapper
//  assign (thiscall): the same node resolution + share + lock pair copy as
//  HandleWrapperCopy, but the +0x10 slot goes through CopySharedSlot (the
//  destination's own slot is replaced) and there is no live-count bump.
//  Returns obj.  [NOT byte-identical] placement-dependent.
static int *HandleWrapperAssign(int *obj, int *src)
{
    int *holder = (int *)src[1];
    if (holder != 0 && *holder != 0)
        holder = (int *)*holder;
    else
    {
        PauseDebugSharedNodeRelease((DWORD *)src);
        holder = 0;
    }
    PauseDebugSharedNodeRef((DWORD *)obj, (DWORD)holder);
    obj[2] = src[2];
    obj[3] = src[3];
    CopySharedSlot((F3SharedBuffer **)(obj + 4), (F3SharedBuffer **)(src + 4));
    *(unsigned char *)((char *)obj + 0x14) = *(unsigned char *)((char *)src + 0x14);
    return obj;
}

//  HandleTreeLowerBound  (sub_1_6EAAE0, 0x6EAAE0 - 0x6EAB19) -- the MSVC
//  _Rb_tree lower-bound descent over the 80-byte-node handle map: starting
//  at the root (*(obj + 0x18) + 4), while the node is internal (node + 0x4D
//  sentinel flag clear) it descends right when the node key is < the query
//  key and otherwise records the node as the last hit and descends left;
//  returns the last recorded node (the first node whose key is >= the query
//  key) or the header sentinel when no node qualifies.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls + the push esi/edi prologue).
static int *HandleTreeLowerBound(int *obj, int *query)
{
    int *header = (int *)obj[6];                       // obj + 0x18
    int *node = (int *)header[1];                      // header + 4 (the root)
    int *last = header;
    while ((*(unsigned char *)((char *)node + 0x4D)) == 0)
    {
        if (EntryKeyLess(node + 3, query))
            node = (int *)node[2];         // node key < query -> right
        else
        {
            last = node;
            node = (int *)node[0];         // node key >= query -> left
        }
    }
    return last;
}

//  HandleTreeFindExact  (sub_1_6ECA30, 0x6ECA40 - 0x6ECADA) -- the exact-key
//  find over the handle map: runs the lower-bound descent and, when the
//  landed node is the header sentinel or its key is strictly greater than the
//  query key, reports a miss by writing {obj[0], obj[0x18]} to the out pair;
//  on an exact hit it writes {obj[0], node}.  The container null /
//  empty-head traps are the original's _Stl_checked __invalid_parameter_noinfo
//  calls.  [NOT byte-identical] placement-dependent (the __security_cookie
//  prologue).
static int *HandleTreeFindExact(int *obj, int *out, int *key)
{
    int *node = HandleTreeLowerBound(obj, key);
    if (obj == 0)
        F3InvalidParam();
    int first = obj[0];
    int sentinel = obj[6];
    if (first == 0)
        F3InvalidParam();
    if (node == (int *)sentinel || EntryKeyLess(key, node + 3))
    {
        out[0] = first;
        out[1] = sentinel;
    }
    else
    {
        out[0] = first;
        out[1] = (int)node;
    }
    return out;
}

//  HandleEntryInit  (sub_1_6E8270, 0x6E8280 - 0x6E8338) -- the 0x38-byte
//  entry-holder ctor (thiscall): wrapper A via HandleWrapperInit over src,
//  then the wrapper B block (DNameNodeCtor + vftable + the lock ctor's
//  two-word zero + InitSharedSlot + the flag clear + the live-count bump),
//  the +0x30 use-count / +0x34 flag clears; and when src carries the +0xAC
//  bit-1 flag and its +0x94 entry reports type 2 with a +0x18 word clear, a
//  temp wrapper over src is assigned into wrapper B (the temp then released +
//  finalized).  Finally the +0x34 init-flag latches.  Returns obj.
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  __security_cookie-free push esi/edi/ebx prologue).
static int *HandleEntryInit(int *obj, int *src)
{
    HandleWrapperInit(obj, src);                       // wrapper A
    PauseDebugDNameNodeCtor((DWORD *)(obj + 6));       // wrapper B at +0x18
    obj[6] = (int)g_NToolsCTrackingPointerCEntityVtable;
    obj[8] = 0;                                        // the lock ctor's zero
    obj[9] = 0;
    InitSharedSlot((F3SharedBuffer **)(obj + 10));
    *(unsigned char *)((char *)obj + 0x2C) = 0;
    ++g_dword_1DC265C;
    obj[12] = 0;                                       // +0x30 use-count
    *(unsigned char *)((char *)obj + 0x34) = 0;
    if (src != 0 && (*(unsigned char *)((char *)src + 0xAC) & 2) != 0)
    {
        int entryObj = *(int *)(src + 0x94);
        if (entryObj != 0
            && ((int (__thiscall *)(int))(*(int *)entryObj + 0x50))(entryObj) == 2
            && *(unsigned char *)((char *)(entryObj) + 0x18) == 0)
        {
            int temp[6];                               // 0x18-byte scratch
            HandleWrapperInit(temp, src);
            HandleWrapperAssign(obj + 6, temp);
            --g_dword_1DC265C;
            ReleaseSharedSlot((F3SharedBuffer **)(temp + 4));
            PauseDebugSharedNodeFinalize((DWORD *)temp);
        }
    }
    *(unsigned char *)((char *)obj + 0x34) = 1;
    return obj;
}

//  HandleEntryMove  (sub_1_6EC8B0, 0x6EC8C0 - 0x6EC937) -- the holder move
//  (thiscall + plain retn): the holder's key pair goes into obj[0..1], its
//  two wrappers are copy-ctor'd into obj+8 / obj+0x20 (HandleWrapperCopy),
//  its +0x30 use-count and +0x34 flag copy over, and the holder's own
//  wrappers are then destroyed (ReleaseSharedSlot + PauseDebugSharedNode
//  Finalize, wrapper B first).  Returns obj.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls).
static int *HandleEntryMove(int *obj, int *holder, int key0, int key1)
{
    obj[0] = key0;
    obj[1] = key1;
    HandleWrapperCopy(obj + 2, holder);                // +0x08 <- holder+0
    HandleWrapperCopy(obj + 8, holder + 6);            // +0x20 <- holder+0x18
    obj[12] = holder[12];                              // +0x30 use-count
    *(unsigned char *)((char *)obj + 0x34) = *(unsigned char *)((char *)holder + 0x34);
    ReleaseSharedSlot((F3SharedBuffer **)(holder + 10));
    PauseDebugSharedNodeFinalize((DWORD *)(holder + 6));
    ReleaseSharedSlot((F3SharedBuffer **)(holder + 4));
    PauseDebugSharedNodeFinalize((DWORD *)holder);
    return obj;
}

//  HandleNodeInit  (sub_1_6ECBF0, 0x6ECC00 - 0x6ECC61) -- the 80-byte tree
//  node initialiser (thiscall): the {left, parent, right} links, the 8-byte
//  key from entry[0..1], the two payload wrappers copy-ctor'd from entry+8 /
//  entry+0x20 (HandleWrapperCopy), the +0x38 use-count / +0x3C flag copy,
//  the +0x4C colour and the +0x4D sentinel clear.  Returns obj.
//  [NOT byte-identical] placement-dependent (the relative E8 calls).
static int *HandleNodeInit(int *obj, int *left, int *parent, int *right,
                           int *entry, int color)
{
    obj[0] = (int)left;
    obj[1] = (int)parent;
    obj[2] = (int)right;
    obj[3] = *entry;
    obj[4] = entry[1];
    HandleWrapperCopy(obj + 5, entry + 2);             // +0x14 <- entry+0x08
    HandleWrapperCopy(obj + 11, entry + 8);            // +0x2C <- entry+0x20
    obj[0x11] = *(int *)((char *)entry + 0x38);        // +0x44 use-count
    *(unsigned char *)((char *)obj + 0x48) = *(unsigned char *)((char *)entry + 0x3C);
    *(unsigned char *)((char *)obj + 0x4C) = (unsigned char)color;
    *(unsigned char *)((char *)obj + 0x4D) = 0;
    return obj;
}

//  HandleTreeRotateLeft  (sub_1_6EA9A0, 0x6EA9B0 - 0x6EA9FE) -- the MSVC
//  _Rb_tree single left rotation over the handle map (thiscall: obj = the
//  map, a2 = the node): promotes the node's right child, relinks the
//  header's root word / the parent's child slot and re-parents.  Returns the
//  promoted node.  [NOT byte-identical] placement-dependent.
static int *HandleTreeRotateLeft(int *obj, int *x)
{
    int *y = (int *)x[2];
    x[2] = y[0];
    if ((*(unsigned char *)((char *)y[0] + 0x4D)) == 0)
        ((int *)y[0])[1] = (int)x;
    y[1] = x[1];
    int *header = (int *)obj[6];
    if (x == (int *)header[1])
    {
        header[1] = (int)y;
        y[0] = (int)x;
        x[1] = (int)y;
    }
    else
    {
        int *p = (int *)x[1];
        if (x == (int *)p[0])
            p[0] = (int)y;
        else
            p[2] = (int)y;
        y[0] = (int)x;
        x[1] = (int)y;
    }
    return y;
}

//  HandleTreeRotateRight  (sub_1_6E9F80, 0x6E9F90 - 0x6E9FE2) -- the single
//  right rotation (the mirror of HandleTreeRotateLeft).  Returns the
//  promoted node.  [NOT byte-identical] placement-dependent.
static int *HandleTreeRotateRight(int *obj, int *x)
{
    int *y = (int *)x[0];
    x[0] = y[2];
    if ((*(unsigned char *)((char *)y[2] + 0x4D)) == 0)
        ((int *)y[2])[1] = (int)x;
    y[1] = x[1];
    int *header = (int *)obj[6];
    if (x == (int *)header[1])
    {
        header[1] = (int)y;
        x[2] = (int)y;
        y[1] = (int)x;
    }
    else
    {
        int *p = (int *)x[1];
        if (x == (int *)p[0])
            p[0] = (int)y;
        else
            p[2] = (int)y;
        x[2] = (int)y;
        y[1] = (int)x;
    }
    return y;
}

//  HandleTreeTooLong  (the 0x6ED350 overflow throw) -- noreturn.
//  The original builds the std::length_error("map/set<T> too long") record
//  over the CRT source-string machinery (F3AStringAssign + AStringAssignRange
//  + the dword_1DDCF88 report hook + the vftable slot-+8 dtor + std::_Throw);
//  the count guard is never reached in this build, so a plain throw is
//  functionally equivalent.
static __declspec(noreturn) void HandleTreeTooLong(void)
{
    throw 1;
}

//  HandleTreeInsertNew  (sub_1_6ED330, 0x6ED340 - 0x6ED584) -- the workhorse
//  insert: allocate the 80-byte node (HandleNodeInit over the entry), link it
//  under `parent` (or rebuild the header triple when the tree was empty),
//  run the MSVC insert fix-up (uncle-red recolor + climb, else the rotate
//  pair with the original's "x = parent" trick before the first rotate),
//  force the root colour, and write {*obj, node} to the out pair.  Returns
//  out.  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  LHAlloc / HandleNodeInit / the rotate helpers / HandleTreeTooLong + the
//  __security_cookie prologue).
//
//  `hintLeft` picks the child slot when the parent is a real node (1 = left,
//  0 = right).
static int *HandleTreeInsertNew(int *obj, int *out, int hintLeft,
                                int *parent, int *entry)
{
    int *header = (int *)obj[6];
    if ((unsigned)obj[7] >= 0x3FFFFFEu)
        HandleTreeTooLong();                           // throws; does not return
    int *node = (int *)LHAlloc(80);
    if (node != 0)
        HandleNodeInit(node, header, parent, header, entry, 0);
    header = (int *)obj[6];
    obj[7] = obj[7] + 1;
    if (parent == header)
    {
        header[1] = (int)node;
        header[0] = (int)node;
        header[2] = (int)node;
    }
    else if (hintLeft != 0)
    {
        parent[0] = (int)node;
        if (parent == (int *)header[0])
            header[0] = (int)node;
    }
    else
    {
        parent[2] = (int)node;
        if (parent == (int *)header[2])
            header[2] = (int)node;
    }
    // ---- the insert fix-up (the disasm's rebalance loop) ----
    int *x = node;
    if ((*(unsigned char *)((char *)x[1] + 0x4C)) == 0)    // the parent is red
    {
        for (;;)
        {
            int *parent2 = (int *)x[1];
            int *gparent = (int *)parent2[1];
            int *uncle = (parent2 == (int *)gparent[0])
                ? (int *)gparent[2] : (int *)gparent[0];
            if ((*(unsigned char *)((char *)uncle + 0x4C)) != 0)   // uncle is black
            {
                if (parent2 == (int *)gparent[0])     // P == G->left
                {
                    if (x == (int *)parent2[2])       // x == P->right
                    {
                        x = parent2;                  // the original's trick
                        HandleTreeRotateLeft(obj, parent2);
                    }
                    int *gp = (int *)x[1];
                    (*(unsigned char *)((char *)gp + 0x4C)) = 1;
                    int *g2 = (int *)gp[1];
                    (*(unsigned char *)((char *)g2 + 0x4C)) = 0;
                    HandleTreeRotateRight(obj, g2);
                }
                else                                  // P == G->right
                {
                    if (x == (int *)parent2[0])       // x == P->left
                    {
                        x = parent2;
                        HandleTreeRotateRight(obj, parent2);
                    }
                    int *gp = (int *)x[1];
                    (*(unsigned char *)((char *)gp + 0x4C)) = 1;
                    int *g2 = (int *)gp[1];
                    (*(unsigned char *)((char *)g2 + 0x4C)) = 0;
                    HandleTreeRotateLeft(obj, g2);
                }
                break;
            }
            // uncle is red: recolor + climb
            (*(unsigned char *)((char *)parent2 + 0x4C)) = 1;
            (*(unsigned char *)((char *)uncle + 0x4C)) = 1;
            (*(unsigned char *)((char *)gparent + 0x4C)) = 0;
            x = gparent;
            if ((*(unsigned char *)((char *)x[1] + 0x4C)) != 0)    // black -> done
                break;
        }
    }
    (*(unsigned char *)((char *)header[1] + 0x4C)) = 1;   // the root is forced
    out[1] = (int)node;
    out[0] = obj[0];
    return out;
}

//  HandleTreeAdvanceLast  (sub_1_6EA410, 0x6EA420 - 0x6EA4A9) -- advance the
//  {first, last} pair's `last` node in place (thiscall over the pair): a
//  header-sentinel `last` becomes its right child (a sentinel right child is
//  the original's invalid trap); otherwise, when the node has an internal
//  left child the pair climbs the parent chain while `last` is the parent's
//  left child, and when the left child is the sentinel it walks the right
//  spine to its end.  [NOT byte-identical] placement-dependent (the
//  __invalid_parameter_noinfo IAT-slot calls).
static void HandleTreeAdvanceLast(int *obj)
{
    if (obj[0] == 0)
        F3InvalidParam();
    int *node = (int *)obj[1];
    if ((*(unsigned char *)((char *)node + 0x4D)) != 0)    // the node is the header sentinel
    {
        int *right = (int *)node[2];
        obj[1] = (int)right;
        if ((*(unsigned char *)((char *)right + 0x4D)) == 0)
            return;
        F3InvalidParam();
        return;
    }
    int *left = (int *)node[0];                        // node->left
    if ((*(unsigned char *)((char *)left + 0x4D)) != 0)    // left is internal: climb
    {
        int *i = (int *)node[1];
        while ((*(unsigned char *)((char *)i + 0x4D)) == 0)
        {
            if (obj[1] != i[0])
                break;
            obj[1] = i[0];
            i = (int *)i[1];
        }
        if ((*(unsigned char *)((char *)obj[1] + 0x4D)) != 0)
        {
            F3InvalidParam();
            return;
        }
        obj[1] = i[0];
    }
    else                                               // left is the sentinel
    {
        int *j = (int *)left[2];
        while ((*(unsigned char *)((char *)j + 0x4D)) == 0)
        {
            node = j;
            j = (int *)j[2];
        }
        obj[1] = (int)node;
    }
}

//  HandleTreeFindOrInsert  (sub_1_6EDC90, 0x6EDCA0 - 0x6EDD9C) -- the
//  find-or-insert walk (thiscall + retn 8: out, key): descends the tree
//  remembering the last internal node (going left while key < node key),
//  then -- on a landed-below hit -- either inserts a new node over the entry
//  (HandleTreeInsertNew, the hint flag from the descent) or, after advancing
//  the {first, last} pair, reports {first, last, 0}.  The out triple is
//  {node-pair word 0, node-pair word 1, found-flag byte}.  Returns out.
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  __security_cookie prologue).
static int *HandleTreeFindOrInsert(int *obj, int *out, int *key)
{
    int *header = (int *)obj[6];
    int *node = (int *)header[1];
    int *last = header;
    int found = 1;
    if ((*(unsigned char *)((char *)node + 0x4D)) == 0)
    {
        for (;;)
        {
            found = EntryKeyLess(key, node + 3);
            last = node;
            node = found ? (int *)node[0] : (int *)node[2];
            if ((*(unsigned char *)((char *)node + 0x4D)) != 0)
                break;
        }
    }
    int first = obj[0];
    int lastSaved = (int)last;
    if (found)
    {
        int *headLeft = (int *)header[0];
        if (first == 0)
            F3InvalidParam();
        if (last != (int *)headLeft)
        {
            int pair[2];
            pair[0] = first;
            pair[1] = lastSaved;
            HandleTreeAdvanceLast(pair);
            last = (int *)pair[1];
            if (EntryKeyLess(key, last + 3))
            {
                int res[2];
                HandleTreeInsertNew(obj, res, found, last, key);
                out[0] = res[0];
                out[1] = res[1];
                out[2] = 1;
                return out;
            }
            out[0] = pair[0];
            out[1] = (int)last;
            out[2] = 0;
            return out;
        }
        int res[2];
        HandleTreeInsertNew(obj, res, 1, last, key);
        out[0] = res[0];
        out[1] = res[1];
        out[2] = 1;
        return out;
    }
    if (EntryKeyLess(key, last + 3))
    {
        int res[2];
        HandleTreeInsertNew(obj, res, found, last, key);
        out[0] = res[0];
        out[1] = res[1];
        out[2] = 1;
        return out;
    }
    out[0] = first;
    out[1] = lastSaved;
    out[2] = 0;
    return out;
}

//  ScriptValueConverter  (sub_1_6E8E80, 0x6E8E90 - 0x6E90A6, 535 bytes) --
//  the value converter of the sub_6F99F0 / sub_630BC0 push helpers (thiscall
//  over the sub_6E7F10 result + the value argument): find-or-create the
//  value's entry in the manager's handle map, bump its use-count, lazily
//  initialise the entry's wrapper B over the value object and return the
//  wrapper (+0x2C).  On a map miss it builds a fresh entry holder over the
//  value (HandleEntryInit), moves it into a scratch entry (HandleEntryMove),
//  copy-ctors its two wrappers into a node-source record and runs the
//  find-or-insert walk (HandleTreeFindOrInsert), destroying the intermediates
//  (the four ReleaseSharedSlot / PauseDebugSharedNodeFinalize pairs over
//  g_dword_1DC265C) before the common tail.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls + the __security_cookie
//  prologue).
static int ScriptValueConverter(int obj, int value)
{
    int key0 = 0;
    int key1 = 0;
    if (value != 0)
    {
        key0 = *(int *)(value + 0x18);
        key1 = *(int *)(value + 0x1C);
    }
    int pair[2];
    HandleTreeFindExact((int *)obj + 4, pair, &key0);
    int head = pair[0];
    int node = pair[1];
    int header = *(int *)(obj + 4 + 0x18);
    if (head == 0)
        F3InvalidParam();
    else if (head != *(int *)(obj + 4))
        F3InvalidParam();
    if (node == header)
    {
        //  the map miss: build a fresh entry over the value and insert it
        int holder[14];                                // 0x38 bytes
        HandleEntryInit(holder, (int *)value);
        int moved[14];                                 // 0x38 bytes
        HandleEntryMove(moved, holder, key0, key1);
        int nodeSrc[16];                               // 0x40 bytes
        nodeSrc[0] = moved[0];
        nodeSrc[1] = moved[1];
        HandleWrapperCopy(nodeSrc + 2, moved + 2);     // wrapper A copy
        HandleWrapperCopy(nodeSrc + 8, moved + 8);     // wrapper B copy
        nodeSrc[14] = moved[12];                       // +0x38 <- +0x30
        *(unsigned char *)((char *)nodeSrc + 0x3C) =
            *(unsigned char *)((char *)moved + 0x34);
        int out8[3];
        HandleTreeFindOrInsert((int *)obj + 4, out8, nodeSrc);
        head = out8[0];
        node = out8[1];
        //  destroy the intermediates (wrapper B copies first)
        --g_dword_1DC265C;
        ReleaseSharedSlot((F3SharedBuffer **)(nodeSrc + 9));
        PauseDebugSharedNodeFinalize((DWORD *)(nodeSrc + 8));
        --g_dword_1DC265C;
        ReleaseSharedSlot((F3SharedBuffer **)(nodeSrc + 3));
        PauseDebugSharedNodeFinalize((DWORD *)(nodeSrc + 2));
        --g_dword_1DC265C;
        ReleaseSharedSlot((F3SharedBuffer **)(moved + 9));
        PauseDebugSharedNodeFinalize((DWORD *)(moved + 8));
        --g_dword_1DC265C;
        ReleaseSharedSlot((F3SharedBuffer **)(moved + 3));
        PauseDebugSharedNodeFinalize((DWORD *)(moved + 2));
    }
    if (head != 0)
        head = *(int *)head;
    else
        F3InvalidParam();
    if (node == *(int *)(head + 0x18))
        F3InvalidParam();
    ++*(int *)(node + 0x44);
    int entry = node + 0x14;
    if (value != 0 && (*(unsigned char *)((char *)value + 0xAC) & 2) != 0)
    {
        int entryObj = *(int *)(value + 0x94);
        if (entryObj != 0
            && ((int (__thiscall *)(int))(*(int *)entryObj + 0x50))(entryObj) == 2
            && *(unsigned char *)((char *)(entryObj) + 0x18) == 0)
        {
            if (*(unsigned char *)((char *)entry + 0x34) == 0)
            {
                int temp[6];                           // 0x18 bytes
                HandleWrapperInit(temp, (int *)value);
                HandleWrapperAssign((int *)entry + 6, temp);   // +0x14+0x18 = +0x2C
                --g_dword_1DC265C;
                ReleaseSharedSlot((F3SharedBuffer **)(temp + 4));
                PauseDebugSharedNodeFinalize((DWORD *)temp);
                *(unsigned char *)((char *)entry + 0x34) = 1;
            }
        }
    }
    return entry + 0x18;                               // +0x2C
}

//  sub_6F9A00 / sub_630BD0  (sub_6F99F0 / sub_630BC0 -- the 83-byte source-
//  identical twins at 0x6F9A00 - 0x6F9A52 / 0x630BD0 - 0x630B2F) -- the
//  converted-value stack push: the value-array slot (KoreValueArraySlot,
//  sub_5DC450) receives sub_6E8E80(sub_6E7F10(), value), the serialise type 16
//  is selected (EngineLuaSelectSerialiseType) and the +0x1C used-counter is
//  rolled back by 8 when it exceeds the +0x20 limit (KoreValueArraySet,
//  sub_5FC530).  One implementation serves both copies.
//  [NOT byte-identical] placement-dependent (the relative E8 calls).
static int LuaStackPushConverted(int table, int value)
{
    int *slot = (int *)KoreValueArraySlot((void *)table, 4);
    int ctx = CoreScriptHandleManager();
    *slot = ScriptValueConverter(ctx, value);
    EngineLuaSelectSerialiseType(16, table);
    int result = *(int *)(table + 28);
    if ((unsigned int)(result - 16) >= (unsigned int)*(int *)(table + 32))
    {
        result = KoreValueArraySet(table, result - 16, result - 8);
        *(int *)(table + 28) -= 8;
    }
    return result;
}

//  sub_62D810  (sub_62D800, 0x62D810 - 0x62D87A, 107 bytes) -- the 16-byte
//  heap-copy stack push: LHAlloc(16) copies the {key, object} pair (bumping
//  the live-wrapper counter g_dword_1DBDBA8, 0x1DBDBA8), the copy pointer goes
//  into the value-array slot, the serialise type 1 is selected and the
//  +0x1C used-counter is rolled back like LuaStackPushConverted.
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  high-VA g_dword_1DBDBA8 global).
static int LuaStackPushHeapCopy16(int table, int *pair)
{
    int *copy = (int *)LHAlloc(16);
    if (copy != 0)
    {
        copy[0] = pair[0];
        copy[1] = pair[1];
        ++g_dword_1DBDBA8;
    }
    *(int *)KoreValueArraySlot((void *)table, 4) = (int)copy;
    EngineLuaSelectSerialiseType(1, table);
    int result = *(int *)(table + 28);
    if ((unsigned int)(result - 16) >= (unsigned int)*(int *)(table + 32))
    {
        result = KoreValueArraySet(table, result - 16, result - 8);
        *(int *)(table + 28) -= 8;
    }
    return result;
}

//  sub_67BDC0  (sub_67BDB0, 0x67BDC0 - 0x67BDF0, 49 bytes) -- the global-value
//  pair push (thiscall over the {value, ctrl} pair, a2 = the module): when the
//  pair's value word is set, fetch the module global cell at +0xCC over the
//  value's +4 word (KoreGlobalGetByIntPair, sub_5DF650) at the +0x1C value-
//  stack cursor and advance the cursor by 8.
//  [NOT byte-identical] placement-dependent (the relative E8 call).
static int LuaPushGlobalValue(int *pair, int module)
{
    int result = *pair;
    if (*pair != 0)
    {
        int *cursor = (int *)*(int *)(module + 28);            // the +0x1C value-stack cursor
        KoreGlobalGetByIntPair(module, *(int *)module + 204, *(int *)(result + 4), cursor);
        *(int *)(module + 28) = (int)((char *)cursor + 8);
    }
    return result;
}

//  The shared body of CharacterInteractionClosure7 / 5: when the reference's
//  object word is set, register the "Slun" builtin closure over the object's
//  +4 VM module (KoreRegisterBuiltinClosure, sub_5FD310), fetch the module
//  global pair (KoreGlobalGetByIntPair + LuaPushGlobalValue), push the call
//  arguments (LuaStackPushConverted x2 + LuaStackPushHeapCopy16 x N), insert
//  the record (KoreHashTableInsert, sub_5EC960) and -- on a non-zero result --
//  build + release the throwaway shared slot (sub_628CE0 + SetSharedSlot +
//  ReleaseSharedSlot), rolling the cursor back 8 twice either way.
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  __security_cookie prologue).
static int CharacterInteractionClosureBody(int *funcRef, int a2, int a3,
                                           int *a4, int a5, int a6,
                                           int a7, int a8, int insertKey,
                                           int insertTag, int nHeapPushes)
{
    int result = *funcRef;
    if (result != 0)
    {
        int module = *(int *)(result + 4);
        KoreRegisterBuiltinClosure(module, (int)LuaSlunClosure, 0);
        int *cursor = (int *)*(int *)(module + 28);
        KoreGlobalGetByIntPair(module, *(int *)module + 204, *(int *)(result + 8), cursor);
        *(int *)(module + 28) = (int)((char *)cursor + 8);
        LuaPushGlobalValue((int *)a2, module);
        LuaStackPushConverted(module, a3);
        LuaStackPushConverted(module, *a4);
        for (int i = 0; i < nHeapPushes; ++i)
        {
            int arg = (i == 0) ? a5 : (i == 1) ? a6 : (i == 2) ? a7 : a8;
            LuaStackPushHeapCopy16(module, (int *)arg);
        }
        result = KoreHashTableInsert(module, insertKey, 0, insertTag);
        if (result != 0)
        {
            F3SharedBuffer *tmpSlot = 0;
            SetSharedSlot(&tmpSlot, LuaSlunBuffer(), -1);
            *(int *)(module + 28) -= 8;
            result = (int)ReleaseSharedSlot(&tmpSlot);
        }
        *(int *)(module + 28) -= 8;
    }
    return result;
}

//  int CharacterInteractionClosure7(int *funcRef, int a2, int a3, int *a4,
//                                   int a5, int a6, int a7, int a8)
//      (sub_CB4BE0, 0xCB4BE0 - 0xCB4CFD, 285 bytes) -- __thiscall (the
//  F3LuaFuncRef in ECX) + `retn 1Ch`: the 7-argument "Character Interaction
//  Setup" closure registration (KoreHashTableInsert key 7, tag -9; the four
//  heap-copy pushes a5..a8).
int CharacterInteractionClosure7(int *funcRef, int a2, int a3, int *a4,
                                 int a5, int a6, int a7, int a8)
{
    return CharacterInteractionClosureBody(funcRef, a2, a3, a4, a5, a6, a7,
                                           a8, 7, -9, 4);
}

//  int CharacterInteractionClosure5(int *funcRef, int a2, int a3, int *a4,
//                                   int a5, int a6)   (sub_CB4CF0,
//  0xCB4D00 - 0xCB4DF6, 246 bytes) -- __thiscall + `retn 14h`: the 5-argument
//  twin (KoreHashTableInsert key 5, tag -7; the two heap-copy pushes a5/a6).
int CharacterInteractionClosure5(int *funcRef, int a2, int a3, int *a4,
                                 int a5, int a6)
{
    return CharacterInteractionClosureBody(funcRef, a2, a3, a4, a5, a6, 0,
                                           0, 5, -7, 2);
}

//  LuaValueSlotAssign  (sub_1_630C80, 0x630C90 - 0x630CEB, 91 B) -- cdecl: the
//  Lua value-array assign helper.  LHAlloc's a 16-byte inner slot, reinit-
//  assigns it over the source, stores it through KoreValueArraySlot(mod, 4),
//  runs EngineLuaSelectSerialiseType(19, mod), then rolls the mod+0x1C value-stack
//  cursor back over KoreValueArraySet when it overflows mod+0x20.  Static -- only
//  LuaCreateEffectCall calls it.  [NOT byte-identical].
static int LuaValueSlotAssign(int mod, int src)
{
    int *v2 = (int *)LHAlloc(16);
    int *v3;
    if (v2 != 0)
    {
        GuiInnerSlotReinitAssign(v2, (const void *)src);
        v3 = v2;
    }
    else
        v3 = 0;
    *(int *)KoreValueArraySlot((void *)mod, 4) = (int)v3;
    EngineLuaSelectSerialiseType(19, mod);
    {
        int cursor = *(int *)(mod + 28);
        int lo = cursor - 16;
        if ((unsigned)lo >= (unsigned)(*(int *)(mod + 32)))
        {
            KoreValueArraySet(mod, lo, cursor - 8);
            *(int *)(mod + 28) -= 8;
        }
    }
    return 0;
}

//  LuaCreateEffectCall  (sub_1_929220, 0x929230 - 0x929301, 225 B) -- thiscall +
//  retn 10h (the 12-byte funcRef in ECX, four stack args).  When the funcRef's
//  object word is live, registers the Slun builtin closure over the object's +4
//  VM module, fetches the module global pair, pushes the call arguments and
//  KoreHashTableInsert key 4 / tag -6 (rolling the cursor back on a hit).  The
//  return is discarded by the caller.  In this build funcRef.obj is always 0
//  (KoreLookupGlobalFunction no-op), so the body is dead.  IDA renamed
//  sub_1_929220 -> LuaCreateEffectCall.  [NOT byte-identical].
int LuaCreateEffectCall(int this_, int a2, int a3, int a4, int a5)
{
    int result = *(int *)this_;
    if (result != 0)
    {
        int *v7 = *(int **)(result + 4);
        int *cursor;
        KoreRegisterBuiltinClosure((int)v7, (int)LuaSlunClosure, 0);
        cursor = (int *)v7[7];
        KoreGlobalGetByIntPair((int)v7, *v7 + 204, *(int *)(*(int *)this_ + 8), cursor);
        v7[7] = (int)((char *)cursor + 8);
        LuaPushGlobalValue(v7, a2);
        LuaPushGlobalValue(v7, a3);
        LuaValueSlotAssign((int)v7, a4);
        LuaStackPushConverted((int)v7, a5);
        result = KoreHashTableInsert((int)v7, 4, 0, -6);
        if (result != 0)
        {
            int v10 = a5;
            SetSharedSlot((F3SharedBuffer **)&v10, LuaSlunBuffer(), -1);
            v7[7] -= 8;
            result = ReleaseSharedSlot((F3SharedBuffer **)&v10);
        }
        v7[7] -= 8;
    }
    return result;
}

//  int LuaAddScriptCall(int funcRef, int a2, unsigned char *flagPtr)
//      (sub_1_6FAB60, 0x6FAB70 - 0x6FAC32, 194 bytes) -- __thiscall (the
//  F3LuaFuncRef in ECX) + `retn 8`: the "AddScript" record registration -- the
//  sibling of LuaCreateEffectCall / CharacterInteractionClosure5/7.  When the
//  funcRef's object word is live, register the Slun builtin closure over the
//  object's +4 VM module (KoreRegisterBuiltinClosure + sub_628D00), fetch the
//  module global pair (KoreGlobalGetByIntPair, then LuaPushGlobalValue over the
//  a2 pair), push the single tagged flag word {*flagPtr, tag 1}, and insert the
//  two-argument record (KoreHashTableInsert key 2 / tag -4), then roll the
//  mod+0x1C value-stack cursor back and -- on a non-zero insert -- build +
//  release the throwaway shared slot (LuaSlunBuffer + SetSharedSlot +
//  ReleaseSharedSlot).  Six call sites binary-wide (0x6EF4B9 / sub_1_6EFF60 /
//  sub_1_6F1AC0 / sub_1_9FFAD0 / sub_1_A11A00 / sub_1_D32200); the only
//  implemented one is GeneralScriptManagerAddScript (sub_1_6F1AC0), whose
//  funcRef.obj is always 0 in this build (KoreLookupGlobalFunction no-op), so
//  the body is dead here.  [NOT byte-identical] placement-dependent (the
//  relative E8 calls + the __security_cookie prologue).  IDA renamed
//  sub_1_6FAB60 -> LuaAddScriptCall.
int LuaAddScriptCall(int funcRef, int a2, unsigned char *flagPtr)
{
    int result = *(int *)funcRef;
    if (result != 0)
    {
        int module = *(int *)(result + 4);
        KoreRegisterBuiltinClosure(module, (int)LuaSlunClosure, 0);
        int *cursor = (int *)*(int *)(module + 28);
        KoreGlobalGetByIntPair(module, *(int *)module + 204, *(int *)(result + 8), cursor);
        *(int *)(module + 28) = (int)((char *)cursor + 8);
        LuaPushGlobalValue((int *)a2, module);
        cursor = (int *)*(int *)(module + 28);
        *cursor = (int)(*flagPtr);
        cursor[1] = 1;
        *(int *)(module + 28) = (int)((char *)cursor + 8);
        result = KoreHashTableInsert(module, 2, 0, -4);
        if (result != 0)
        {
            F3SharedBuffer *tmpSlot = 0;
            SetSharedSlot(&tmpSlot, LuaSlunBuffer(), -1);
            *(int *)(module + 28) -= 8;
            result = (int)ReleaseSharedSlot(&tmpSlot);
        }
        *(int *)(module + 28) -= 8;
    }
    return result;
}

//  LookupPairAssign  (sub_1_64C1D0, 0x64C1E0 - 0x64C234, 84 B) -- the counted-pair
//  assign (thiscall + `retn 4`: the destination {value, ctrl} pair in ECX, the
//  source pair on the stack).  When the destination's ctrl word differs from the
//  source's, release the old ctrl block (InterlockedDecrement + the b[1](b[2])
//  dispatch + LHFree at zero -- the LookupPairSlotRelease idiom), store the
//  source pair and InterlockedIncrement the new ctrl when live.  The binary-wide
//  pair-copy core of the {value, ctrl} family (the HeightfieldPairSwap /
//  GlobalPairStash shape in engine/gamemain.cpp); 62 call sites binary-wide,
//  the only implemented one LuaCreateScriptCall below.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls + the InterlockedDecrement /
//  InterlockedIncrement / LHFree IAT slots).  IDA renamed sub_1_64C1D0 ->
//  LookupPairAssign (the sub_53C190 family in engine/gamemain_gui.cpp already
//  carries the RefPairAssign name -- the same shape, the {block, lpAddend}
//  usercall variant).
static void LookupPairAssign(int *dst, int *src)
{
    int value = src[0];
    int block = src[1];
    int old = dst[1];
    if (old != block)
    {
        if (old != 0 && InterlockedDecrement((volatile LONG *)old) == 0)
        {
            DWORD *b = (DWORD *)old;
            ((void (*)(DWORD))b[1])(b[2]);
            LHFree((void *)b);
        }
        dst[0] = value;
        dst[1] = block;
        if (block != 0)
            InterlockedIncrement((volatile LONG *)block);
    }
}

//  LuaCreateScriptCall  (sub_1_DE0F10, 0xDE0F20 - 0xDE107D, 349 B) -- the
//  ".Create" script function-call step (thiscall + `retn 10h`: the F3LuaFuncRef
//  in ECX; the path pair / the name pair / the holder / the entity pointer on
//  the stack) -- the sibling of LuaAddScriptCall / LuaCreateEffectCall /
//  CharacterInteractionClosure5/7.  Zero-initialises the path pair (the
//  sub_67C080 ctor, the PDB's _ReaderWriterLock ctor); on a live funcRef.obj it
//  registers the Slun builtin closure over the callable object's +4 VM module
//  (KoreRegisterBuiltinClosure + LuaSlunClosure), fetches the module global pair
//  (KoreGlobalGetByIntPair + LuaPushGlobalValue over the name pair), pushes the
//  converted name pair + the dereferenced entity word (LuaStackPushConverted /
//  LuaStackPushConvertedTwin) and inserts the record (KoreHashTableInsert key 3
//  / tag -5).  On a non-zero insert the throwaway shared slot is built +
//  released (LuaSlunBuffer + SetSharedSlot + ReleaseSharedSlot); on a zero insert
//  the cursor-minus-8 cell is inspected -- when it is at or above the value-stack
//  base and tagged 5 / 12, the "ReturnFromFunction: " lane builds the
//  "ReturnFromFunction: <name>" string (SharedSlotConcatLiteral + GetSlotString
//  over the funcRef's +8 name slot), assembles the {block, ctrl} temp pair
//  (KoreBuiltinValueCtrlBlock), counted-assigns it into the path pair
//  (LookupPairAssign, sub_64C1D0), releases the temp pair (KoreReleaseLookupPair)
//  and releases the concat slot.  The holder argument is spilled but never read
//  (the original reuses its spill slot as the temp pair's storage).  Always
//  restores the saved value-stack depth (KoreValueStackSetDepth) and returns the
//  path pair (dead at both call sites -- 0xDD3E64 FieldCreateScriptCall /
//  0x1296DF6 sub_1_1296CD0).  Replaces the sub_DE0F20_stub in
//  engine/gamemain_gui.cpp.  [NOT byte-identical] placement-dependent (the
//  relative E8 calls + the __security_cookie prologue + the high-VA
//  "ReturnFromFunction: " .rdata string).  IDA renamed sub_1_DE0F10 ->
//  LuaCreateScriptCall.
int LuaCreateScriptCall(int funcRef, int pathPair, int namePair, int holder, int entity)
{
    (void)holder;   // spilled in the original, never read (see the comment above)

    //  the sub_67C080 pair zero-init over the path pair (the original's first
    //  step -- the PDB's _ReaderWriterLock ctor zeroes the two words)
    ((int *)pathPair)[0] = 0;
    ((int *)pathPair)[1] = 0;

    int obj = *(int *)funcRef;                       // the F3LuaFuncRef's object word
    if (obj == 0)
        return pathPair;                             // the null-obj lane (returns a1)

    int *module = *(int **)(obj + 4);                // the callable object's +4 VM module
    int savedDepth = (module[7] - module[8]) >> 3;
    KoreRegisterBuiltinClosure((int)module, (int)LuaSlunClosure, 0);             // sub_5FD310
    int *cursor = (int *)module[7];
    KoreGlobalGetByIntPair((int)module, module[0] + 204, *(int *)(obj + 8), cursor);  // sub_5DF650
    module[7] = (int)((char *)cursor + 8);
    LuaPushGlobalValue((int *)namePair, (int)module); // sub_67BDC0 (thiscall over the name pair)
    LuaStackPushConverted((int)module, namePair);    // sub_6F9A00
    LuaStackPushConverted((int)module, *(int *)entity);   // sub_630BD0 -- the converted twin
    if (KoreHashTableInsert((int)module, 3, 1, -5) != 0)  // sub_5EC960
    {
        //  the insert-hit lane: build + release the throwaway shared slot
        F3SharedBuffer *tmpSlot = 0;
        SetSharedSlot(&tmpSlot, LuaSlunBuffer(), -1);
        (void)ReleaseSharedSlot(&tmpSlot);
    }
    else
    {
        //  the "ReturnFromFunction: " lane: the cursor-minus-8 cell must be at or
        //  above the value-stack base and tagged 5 / 12 (the original re-reads
        //  the cursor inside sub_67C090 -- the slot helpers in between never move
        //  it, so the check-time values are faithful)
        int cellBase = module[7] - 8;
        if ((unsigned int)cellBase >= (unsigned int)module[8])
        {
            int tag = *(int *)(cellBase + 4);
            if (tag == 5 || tag == 12)
            {
                F3SharedBuffer *nameSlot = 0;
                F3SharedBuffer **concatDst = SharedSlotConcatLiteral(
                    &nameSlot, "ReturnFromFunction: ",
                    (F3SharedBuffer **)(funcRef + 2));              // sub_1A02200
                const char *nameStr = GetSlotString(concatDst);     // sub_1A00C20
                int tempPair[2];
                tempPair[0] = 0;
                tempPair[1] = 0;
                KoreBuiltinValueCtrlBlock((DWORD *)module, nameStr, (DWORD *)tempPair,
                                          (DWORD)cellBase, (DWORD)tag);   // sub_67C090 (0x67C090)
                LookupPairAssign((int *)pathPair, tempPair);           // sub_64C1D0
                (void)KoreReleaseLookupPair((DWORD *)tempPair);     // sub_6179D0
                (void)ReleaseSharedSlot(&nameSlot);                 // sub_1A01320
            }
        }
    }
    KoreValueStackSetDepth((int)module, savedDepth); // sub_407440
    return pathPair;
}
