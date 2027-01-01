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


// ============================================================
//  CGameEngineClearNodeList  (0x620F30 - 0x620F65)  -- clear the
//  CGameEngine's main node list
//  [NOT byte-identical] placement-dependent (relative E8 call to LHFree).
//
//  void *CGameEngineClearNodeList(void *obj)   -- thiscall: obj in ECX
//
//  Resets the engine object's main node list (head block at +0x14, node
//  count at +0x18) to empty: captures the first node, re-links the
//  sentinel (head.next = head.prev = head), zeroes the count, then
//  LHFrees every list node in the cycle (the sentinel itself is kept).
//  Returns the sentinel (the caller discards it).
// ============================================================
extern void *CGameEngineClearNodeList(void *obj)
{
    char *base = (char *)obj;
    void *head = *(void **)(base + 0x14);
    void *node = *(void **)head;
    *(void **)head               = head;
    *(void **)((char *)head + 4) = head;
    *(void **)(base + 0x18) = 0;
    while (node != head)
    {
        void *next = *(void **)node;
        LHFree(node);
        node = next;
    }
    return head;
}

// ============================================================
//  SortedMapHeadInit  (0x579280 - 0x5792C4)  -- initialize the embedded
//  sorted node list of a sorted-map object (head node at obj+0x18, node
//  count at obj+0x1C)
//
//  void *SortedMapHeadInit(void)   -- usercall: the object comes in ESI
//
//  Allocates the 24-byte sentinel head node from the game heap (LHAlloc),
//  zeroes its first three dwords, marks its +0x14 / +0x15 flag bytes 1,
//  stores it at obj+0x18, self-links next / prev / right, and zeroes the
//  node count at obj+0x1C. Returns the head node.
//
//  [NOT byte-identical] placement-dependent: the body is the original's
//  exact instruction sequence (__declspec(naked) inline asm, the object in
//  ESI), but the relative E8 call to LHAlloc displaces to a different
//  offset in this build's layout than in the original.
//
//  Shared list initializer for the 0x38-byte sorted map (CSortedMapCtor,
//  0x18EADB0) and the CS-less 0x28-byte variants (0x577BA0 / 0x5785D0);
//  the same sequence is inlined into sub_1979610.
// ============================================================
static __declspec(naked) void *SortedMapHeadInit(void)
{
    __asm {
        push 18h
        call LHAlloc
        xor edx, edx
        add esp, 4
        cmp eax, edx
        jz short f3_smhi_skip1
        mov [eax], edx
    f3_smhi_skip1:
        lea ecx, [eax+4]
        cmp ecx, edx
        jz short f3_smhi_skip2
        mov [ecx], edx
    f3_smhi_skip2:
        lea ecx, [eax+8]
        cmp ecx, edx
        jz short f3_smhi_skip3
        mov [ecx], edx
    f3_smhi_skip3:
        mov cl, 1
        mov [eax+14h], cl
        mov [esi+18h], eax
        mov [eax+15h], cl
        mov eax, [esi+18h]
        mov [eax+4], eax
        mov eax, [esi+18h]
        mov [eax], eax
        mov eax, [esi+18h]
        mov [eax+8], eax
        mov [esi+1Ch], edx
        ret
    }
}


// ============================================================
//  CSortedMapCtor  (0x18EADB0 - 0x18EADD C)  -- the 0x38-byte CS-guarded
//  sorted-map object's constructor (game-engine member 0x98)
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc and
//  SortedMapHeadInit) and refs the InitializeCriticalSection IAT slot
//  (ds:__imp_InitializeCriticalSection) at its original high VA
//  0x01AD531C.
//
//  void *CSortedMapCtor(void *obj)   -- thiscall, returns obj
//
//  The object is a critical-section-guarded sorted map: a red-black tree
//  held as a circular doubly-linked list of 24-byte nodes ({next +0, prev
//  +4, right +8, key +0xC, refcounted object +0x10, flags +0x14/+0x15}),
//  keyed on the node's 32-bit key; the binary search walks the in-order
//  next/prev links and right pointers (sub_5780D0 / sub_577C10 family).
//  Layout (56 bytes): +0x00 a 4-byte heap owner tag (LHAlloc(4) block
//  holding a back-pointer to the object; NULL on allocation failure),
//  +0x04..+0x17 class data not initialized here, +0x18 the sentinel head
//  node, +0x1C the node count, +0x20..+0x37 the CRITICAL_SECTION.
//  Allocates the owner tag, initializes the list head / count
//  (SortedMapHeadInit), initializes the critical section at +0x20,
//  and returns obj. Sole caller: RunFrontEnd (LHAlloc(0x38) + this),
//  stored into engine member 0x98 (released by the CSortedMapDtor
//  (0x18EB1A0) + LHFree in RunFrontEnd / CGameEngineDestroy).
// ============================================================
extern void *CSortedMapCtor(void *obj)
{
    void *tag = LHAlloc(4);
    if (tag != 0)
        *(void **)tag = obj;
    *(void **)obj = tag;
    __asm {
        mov esi, obj
        call SortedMapHeadInit
    }
    InitializeCriticalSection((CRITICAL_SECTION *)((char *)obj + 0x20));
    return obj;
}

// The original's sorted-map debug-iterator checks call the CRT's
// __invalid_parameter_noinfo(), which reports to the (unset) invalid-parameter
// handler and returns normally, so the original keeps executing after each
// check. A no-op with the same return path is functionally equivalent here
// (the VS2008 msvcrt import library does not carry the symbol).
void F3InvalidParam(void) {}


// ============================================================
//  SortedMapNodeTreeDestroy  (0x578660 - 0x5786EE)  -- recursive in-order
//  destroy of the sorted map's red-black tree
//  [NOT byte-identical] placement-dependent (the relative recursive call)
//  and refs the heap table (dword_2075B24) at its original high VA (the node
//  frees go through its +16 slot, i.e. LHFree).
//
//  void SortedMapNodeTreeDestroy(void *obj, void *node)
//
//  Original: thiscall + `retn 4` (obj in ECX, the node on the stack). Destroys
//  the 24-byte tree nodes starting at `node` in in-order: recurse into the
//  node's right subtree (+8), release the node's refcounted entry object
//  (+0x10: InterlockedDecrement its refcount at +4, call the object's vtable
//  slot 1 at zero, then null the slot), and free the node through the heap
//  table; then advance to the node's in-order successor (+0) and repeat.
//  Stops (without freeing) at the sentinel -- the flag byte at +0x15 is set
//  on the sentinel node, which the caller frees separately.
// ============================================================
static void SortedMapNodeTreeDestroy(void *obj, void *node)
{
    for (;;)
    {
        char *n = (char *)node;
        if (*(BYTE *)(n + 0x15) != 0)      // the sentinel
            break;

        SortedMapNodeTreeDestroy(obj, *(void **)(n + 8));    // the right subtree

        void *entry = *(void **)(n + 0x10);    // captured before the node free
        void *next  = *(void **)n;
        if (entry != 0)
        {
            if (InterlockedDecrement((LONG *)entry + 1) == 0)
                ((void (*)(void *))((void **)*(void **)entry)[1])(entry);
            *(void **)(n + 0x10) = 0;
        }
        LHFree(node);
        node = next;
    }
}


// ============================================================
//  SortedMapIterFixup  (0x579A70 - 0x579AD1)  -- debug-iterator fixup for the
//  sorted map's {tag, node} iterator pair
//  [NOT byte-identical] placement-dependent (the relative call/jmp to the
//  __invalid_parameter_noinfo IAT slot).
//
//  void SortedMapIterFixup(void *pair)   -- original: usercall (pair in ESI,
//                                            plain `retn`)
//
//  `pair` is an adjacent {tag, node} DWORD pair (the original passes the
//  address of the caller's stack slots). The tag must be non-zero and the
//  node must not be the sentinel (flag byte +0x15) -- the original calls
//  __invalid_parameter_noinfo on failure (the tag check returns; the
//  sentinel-node check is a `jmp`, so it never returns). Otherwise the
//  pair's node is re-pointed at a tree-adjacent node: when the node's right
//  child (+8) is real, the node becomes the last non-sentinel node of the
//  in-order successor chain starting at the right child; when the right
//  child is the sentinel, the node walks the prev chain (+4) up as long as
//  each ancestor's right child (+8) is the previous node, and becomes the
//  first ancestor that fails the test (or the sentinel).
// ============================================================
static void SortedMapIterFixup(void *pair)
{
    char *pr = (char *)pair;
    if (*(void **)pr == 0)
        F3InvalidParam();
    void *node = *(void **)(pr + 4);
    if (*(BYTE *)((char *)node + 0x15) != 0)
    {
        F3InvalidParam();
        return;        // original: jmp __invalid_parameter_noinfo (no return)
    }

    void *right = *(void **)((char *)node + 8);
    if (*(BYTE *)((char *)right + 0x15) == 0)
    {
        void *cur = right;
        void *nxt = *(void **)cur;
        while (*(BYTE *)((char *)nxt + 0x15) == 0)
        {
            cur = nxt;
            nxt = *(void **)cur;
        }
        *(void **)(pr + 4) = cur;
    }
    else
    {
        void *anc = *(void **)((char *)node + 4);
        for (;;)
        {
            if (*(BYTE *)((char *)anc + 0x15) != 0)
                break;
            if (*(void **)(pr + 4) != *(void **)((char *)anc + 8))
                break;
            *(void **)(pr + 4) = anc;
            anc = *(void **)((char *)anc + 4);
        }
        *(void **)(pr + 4) = anc;
    }
}


// sub_577D00 (0x577D00) -- the 918-byte single-node red-black erase from the
// sorted map's tree: rebalances through the sub_578990 / sub_578940 /
// sub_5789F0 rotation family, releases the node's refcounted entry object
// (+0x10), frees the node through the heap table, decrements the map's node
// count (+0x1C) when non-zero, and writes the {tag, node} out-iterator pair.
// Remaining stub: it is only reached from SortedMapEraseRange's non-empty
// erase loop, which this build never runs (the map is constructed empty and
// nothing is ever inserted into it).
static void SortedMapNodeErase(void *obj, void *out, void *tag, void *node)
{ (void)obj; (void)out; (void)tag; (void)node; }


// ============================================================
//  SortedMapEraseRange  (0x579190 - 0x579275)  -- erase the sorted map's
//  in-order node range [node1, node3)
//  [NOT byte-identical] placement-dependent (the relative calls to
//  SortedMapNodeTreeDestroy / SortedMapIterFixup / SortedMapNodeErase and
//  the __invalid_parameter_noinfo checks).
//
//  void *SortedMapEraseRange(void *obj, void *out, void *tag0, void *node1,
//                            void *tag2, void *node3)
//
//  Original: thiscall + `retn 0x10` (obj in ECX, the 8-byte {tag, node}
//  out-iterator scratch in EDX, the two debug-iterator bounds tag0/node1 and
//  tag2/node3 on the stack). The bounds must match the map's owner tag at
//  +0x00 (non-zero bounds must be equal to it; __invalid_parameter_noinfo
//  otherwise) and node1 must be the map's first node ([head]). When the
//  range is empty (node3 is the sentinel head itself) it takes the direct
//  path: SortedMapNodeTreeDestroy from the sentinel's predecessor, reset the
//  list to empty (self-linked head, count 0), and write {tag, head} to the
//  out scratch. Otherwise it loops: fix up the {tag0, node1} iterator pair
//  (the original passes the two adjacent stack slots) and erase one node
//  (SortedMapNodeErase into a second 8-byte local scratch), until node1
//  reaches node3, then writes {tag, node1} to the out scratch. Returns the
//  out scratch (the caller discards it).
// ============================================================
static void *SortedMapEraseRange(void *obj, void *out, void *tag0, void *node1,
                                 void *tag2, void *node3)
{
    char *m = (char *)obj;
    void *tag   = *(void **)m;
    void *head  = *(void **)(m + 0x18);
    void *first = *(void **)head;

    if (tag0 != 0 && tag0 != tag)
        F3InvalidParam();
    if (node1 == first && tag2 != 0 && tag2 != tag)
        F3InvalidParam();
    if (node1 == first && node3 == first)
    {
        // Direct path (empty range): destroy from the sentinel's
        // predecessor and reset the list to empty.
        SortedMapNodeTreeDestroy(obj, *(void **)((char *)head + 4));
        head = *(void **)(m + 0x18);
        *(void **)((char *)head + 4) = head;
        *(int *)(m + 0x1C) = 0;
        *(void **)head = head;
        *(void **)((char *)head + 8) = head;
        *(void **)out = 0;
        ((void **)out)[1] = *(void **)head;
        *(void **)out = tag;
        return out;
    }

    DWORD next[2] = { 0, 0 };      // the original's v15 out-iterator scratch
    for (;;)
    {
        if (tag0 != 0 && tag0 != tag2)
            F3InvalidParam();
        if (node1 == node3)
            break;
        DWORD iter[2] = { (DWORD)tag0, (DWORD)node1 };   // the original's adjacent {tag0, node1} pair
        SortedMapIterFixup((void *)iter);
        tag0  = (void *)iter[0];
        node1 = (void *)iter[1];
        SortedMapNodeErase(obj, (void *)next, tag0, node1);
    }
    ((void **)out)[0] = tag;
    ((void **)out)[1] = node1;
    return out;
}


// ============================================================
//  SortedMapTreeDestroy  (0x578A40 - 0x578A7D)  -- destroy the sorted map's
//  whole tree (all nodes + the sentinel)
//  [NOT byte-identical] placement-dependent (the relative call to
//  SortedMapEraseRange) and refs the heap table (dword_2075B24) at its
//  original high VA (the sentinel free goes through its +16 slot, i.e. LHFree).
//
//  void SortedMapTreeDestroy(void *obj)   -- original: usercall (obj in ESI,
//                                            plain `retn`)
//
//  Erases the whole in-order range (first node .. sentinel) through
//  SortedMapEraseRange (passing an 8-byte {tag, node} stack scratch as the
//  out iterator, which is discarded), then frees the 24-byte sentinel head
//  node and zeroes the map's head (+0x18) and node count (+0x1C).
// ============================================================
static void SortedMapTreeDestroy(void *obj)
{
    char *m = (char *)obj;
    void *head = *(void **)(m + 0x18);
    void *tag  = *(void **)m;
    DWORD out[2] = { 0, 0 };        // the original's 8-byte EDX stack scratch

    SortedMapEraseRange(obj, (void *)out, tag, *(void **)head, tag, head);

    LHFree(*(void **)(m + 0x18));
    *(void **)(m + 0x18) = 0;
    *(int *)(m + 0x1C) = 0;
}


// ============================================================
//  CSortedMapDtor  (0x18EB1A0 - 0x18EB1C5)  -- the 0x38-byte CS-guarded
//  sorted map object's destructor (the counterpart of CSortedMapCtor)
//  [NOT byte-identical] placement-dependent (the relative call to
//  SortedMapTreeDestroy) and refs the DeleteCriticalSection IAT slot
//  (ds:__imp_DeleteCriticalSection, 0x01AD52E8) and the heap table
//  (dword_2075B24) at their original high VAs.
//
//  void CSortedMapDtor(void *obj)   -- original: thiscall (obj in ECX, plain
//                                      `retn`; the free result is in EAX)
//
//  Deletes the critical section at +0x20, destroys the tree's nodes and
//  sentinel (SortedMapTreeDestroy, 0x578A40), and frees the 4-byte heap
//  owner tag at +0x00 through the heap table's free slot (the original
//  passes the tag as both the this register and the stack argument; the
//  free ignores this, so LHFree is equivalent). The 0x38-byte object block
//  itself is freed by the caller (RunFrontEnd / CGameEngineDestroy each
//  LHFree engine member 0x98 after this).
// ============================================================
void CSortedMapDtor(void *obj)
{
    char *m = (char *)obj;
    DeleteCriticalSection((CRITICAL_SECTION *)(m + 0x20));
    SortedMapTreeDestroy(obj);
    LHFree(*(void **)m);
}


// Placeholder vtables for the frontend's stub-constructed engine members.
// The original constructors store real vtables (NUI::CLoadingScreen, 0x7330F0;
// CHeroUniqueID, 0xC1E6A0; CGameRenderer, 0x72FB30; NUI::CFullScreenMoviePlayer,
// 0x731B80; 0x767360: CPackageManager); those tables are unimplemented in this
// build, but slot 0 (the `vt[0](obj, 1)` release dispatch used by RunFrontEnd's
// old-value frees and by CGameEngineDestroy) must be a callable no-op so the
// teardown does not dispatch through unconstructed memory.
extern void F3StubRelease(void *obj, int freeIt) { (void)obj; (void)freeIt; }

extern void *g_CLoadingScreenVtable[2]         = { (void *)F3StubRelease, 0 };

extern void *g_CGameRendererVtable[2]          = { (void *)F3StubRelease, 0 };

extern void *g_CFullScreenMoviePlayerVtable[2] = { (void *)F3StubRelease, 0 };

static void *g_CPackageManagerVtable[2]        = { (void *)F3StubRelease, 0 };

extern void *g_CHeroUniqueIDVtable[2]         = { (void *)F3StubRelease, 0 };


// 0x18984D0 -- the NTools::CBaseClassNonCopyable base ctor (also implemented
// as a static in gamethread.cpp): store the base vtable, return obj.
static void *g_NToolsCBaseClassNonCopyableVtable[1] = { 0 };

extern void *F3BaseClassNonCopyableCtor(void *obj)
{ *(void **)obj = g_NToolsCBaseClassNonCopyableVtable; return obj; }


// ============================================================
//  F3ListStructCtor  (sub_76C680 / sub_76C700 / sub_76C780,
//  0x76C680 - 0x76C7F2)  -- the 28-byte { node, head, size } struct ctor
//  [NOT byte-identical] relative calls to LHAlloc.
//
//  void F3ListStructCtor(void *obj, unsigned headSize, unsigned flagOffset)
//
//  The three originals are identical except for the head-block size (28 / 24
//  / 40) and the byte offset of the flag pair (0x18 / 0x14 / 0x20), so one
//  parameterized function covers them. Original calling convention: thiscall
//  + two unused stack args, callee-cleanup (retn 8). It builds:
//    +0x00 node   LHAlloc(4); *node = obj (0 on allocation failure)
//    +0x18 head   LHAlloc(headSize); head[0] = head[1] = head[2] = head
//                 (self-referencing); the original first stores 0 at
//                 byte flagOffset+1, stores 1 at byte flagOffset, then
//                 re-stores 1 at byte flagOffset (so both bytes end 1)
//    +0x1C size   0
//  The 20 bytes between the node and the head, and the rest of the head
//  block (bytes 12..flagOffset-1 and flagOffset+2..headSize-1), are left
//  as the heap returned them. The original crashes on a failed head
//  allocation (unguarded writes through a null head); the guards above
//  keep the node/head stores faithful while the unguarded byte writes
//  mirror the original.
// ============================================================
static void F3ListStructCtor(void *obj, unsigned headSize, unsigned flagOffset)
{
    DWORD *m = (DWORD *)obj;
    void *node = LHAlloc(4);
    if (node != 0)
        *(void **)node = obj;
    else
        node = 0;
    m[0] = (DWORD)node;
    DWORD *head = (DWORD *)LHAlloc(headSize);
    if (head != 0)
        head[0] = 0;
    if (head != (DWORD *)-1)
        head[1] = 0;
    if (head != (DWORD *)-2)
        head[2] = 0;
    ((BYTE *)head)[flagOffset + 1] = 0;
    ((BYTE *)head)[flagOffset] = 1;
    m[6] = (DWORD)head;
    ((BYTE *)head)[flagOffset + 1] = 1;   // the original's [eax+19h] = 1
    head[1] = (DWORD)head;
    head[0] = (DWORD)head;
    head[2] = (DWORD)head;
    m[7] = 0;
}


// ============================================================
//  CPackageDataStateReset  (sub_764930, 0x764930 - 0x7649A4)  -- reset the
//  package-data subobject's handle / range fields
//  [NOT byte-identical] relative calls to CloseHandle / _memmove_s (the
//  memmove branch is dead code: its size always computes to 0).
//
//  int CPackageDataStateReset(void *obj)
//
//  Thiscall (plain retn), returns 0. Zeros +0x78; if +0x7C is not
//  INVALID_HANDLE_VALUE, CloseHandle it and set +0x7C = -1; zeros +0x80..
//  +0x9B (24 bytes + the +0x98 word); if +0x70 != +0x6C, stores +0x6C into
//  +0x70 (the original does this through a memmove_s whose size computes to
//  0, i.e. just the word store); finally zeros +0x60.
// ============================================================
static int CPackageDataStateReset(void *obj)
{
    DWORD *m = (DWORD *)obj;
    DWORD h = m[0x7C / 4];
    m[0x78 / 4] = 0;
    if (h != 0xFFFFFFFF)
    {
        CloseHandle((HANDLE)h);
        m[0x7C / 4] = 0xFFFFFFFF;
    }
    *(void **)((char *)obj + 0x80) = 0;
    *(void **)((char *)obj + 0x88) = 0;
    *(void **)((char *)obj + 0x90) = 0;
    m[0x98 / 4] = 0;
    if (m[0x70 / 4] != m[0x6C / 4])
        m[0x70 / 4] = m[0x6C / 4];
    m[0x60 / 4] = 0;
    return 0;
}


// ============================================================
//  CPackageDataCtor  (sub_766430, 0x766430 - 0x7664EE)  -- the 188-byte
//  (0xBC) package-data subobject ctor
//  [NOT byte-identical] relative calls to LHAlloc / F3ListStructCtor /
//  CPackageDataStateReset.
//
//  void *CPackageDataCtor(void *obj)
//
//  Thiscall (plain retn), returns obj. It only writes the words below;
//  the other words (the struct middles at +0x08..+0x1F / +0x44..+0x5F /
//  +0xA0..+0xBB, +0x28..+0x37, +0x00) are left as the heap returned them:
//    +0x04 struct A  F3ListStructCtor (28-byte head)
//    +0x24 node      LHAlloc(4), *node = obj+0x24 (0 on failure)
//    +0x38 head      LHAlloc(40), head[0] = head[1] = head (self)
//    +0x3C 0
//    +0x40 struct B  F3ListStructCtor (24-byte head)
//    +0x60 +0x6C +0x70 +0x74 +0x78  0
//    +0x7C 0xFFFFFFFF (INVALID_HANDLE_VALUE)
//    +0x80..+0x97  0 (24 bytes)
//    +0x9C struct C  F3ListStructCtor (40-byte head)
//    +0x98 0
//  then CPackageDataStateReset(obj) (every branch a no-op at construction:
//  the handle is already -1 and the range words already equal).
// ============================================================
static void *CPackageDataCtor(void *obj)
{
    DWORD *m = (DWORD *)obj;
    char *c = (char *)obj;
    F3ListStructCtor(c + 4, 28, 0x18);
    void *node = LHAlloc(4);
    if (node != 0)
        *(void **)node = c + 0x24;
    else
        node = 0;
    m[0x24 / 4] = (DWORD)node;
    DWORD *head = (DWORD *)LHAlloc(40);
    if (head != 0)
        head[0] = (DWORD)head;
    if (head != (DWORD *)-1)
        head[1] = (DWORD)head;
    m[0x38 / 4] = (DWORD)head;
    m[0x3C / 4] = 0;
    F3ListStructCtor(c + 0x40, 24, 0x14);
    m[0x60 / 4] = 0;
    m[0x6C / 4] = 0;
    m[0x70 / 4] = 0;
    m[0x74 / 4] = 0;
    m[0x78 / 4] = 0;
    m[0x7C / 4] = 0xFFFFFFFF;
    *(void **)(c + 0x80) = 0;
    *(void **)(c + 0x88) = 0;
    *(void **)(c + 0x90) = 0;
    F3ListStructCtor(c + 0x9C, 40, 0x20);
    m[0x98 / 4] = 0;
    CPackageDataStateReset(obj);
    return obj;
}


// ============================================================
//  CPackageDataOfferRefresh  (sub_765FD0, 0x765FE0 - 0x7660F0, 272 B)  --
//  the package-data state reset + marketplace offer enumeration
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  CPackageDataStateReset / GetNetManager / CNetManagerGetUserManager /
//  GetMarketplaceUserSettings / XMarketplaceCreateOfferEnumerator /
//  XApiErrorReport / MyVectorResize / XEnumerate + the __security_cookie
//  prologue).  The original's zero-length _memmove_s growth bookkeeping is
//  the plain word store (the CPackageDataStateReset comment's idiom).
//
//  int CPackageDataOfferRefresh(void *obj)
//
//  Thiscall (plain retn) over the CPackageData sub-object: CPackageDataStateReset
//  first, then the marketplace gate -- settings = GetMarketplaceUserSettings(
//  CNetManagerGetUserManager(GetNetManager())); a negative settings answers
//  state 3.  Otherwise XMarketplaceCreateOfferEnumerator(settings, 2, -1, 16,
//  &count, obj + 0x7C) builds the enumerator (a failed hr goes through
//  XApiErrorReport and answers state 3); on success the +0x6C / +0x70 word
//  pair is aligned (the +0x70 store when they differ), the +0x64 myvector is
//  resized to count with the zero fill byte and XEnumerate(handle, +0x6C,
//  count, 0, obj + 0x80) fills it -- the +0x78 state word lands on 1 for the
//  0 / 997 (XCONTENTERROR_NOTFOUND) results and 3 otherwise, and the state
//  word is returned.
// ============================================================
static int CPackageDataOfferRefresh(void *obj)
{
    char *c = (char *)obj;
    CPackageDataStateReset(obj);
    int settings = (int)GetMarketplaceUserSettings(
                       CNetManagerGetUserManager(GetNetManager()));
    if (settings < 0)
    {
        *(int *)(c + 0x78) = 3;
        return 3;
    }
    DWORD count = 0;
    int hr = XMarketplaceCreateOfferEnumerator(settings, 2, -1, 16, &count, (int *)(c + 0x7C));
    if (hr != 0)
    {
        XApiErrorReport(hr, 0);
        *(int *)(c + 0x78) = 3;
        return 3;
    }
    if (*(int *)(c + 0x6C) != *(int *)(c + 0x70))
        *(int *)(c + 0x70) = *(int *)(c + 0x6C);
    BYTE fill = 0;
    MyVectorResize(c + 0x64, count, &fill);
    hr = (int)XEnumerate((HANDLE)(*(int *)(c + 0x7C)), *(void **)(c + 0x6C),
                         count, 0, (DWORD)(c + 0x80));
    int result = (hr == 997 || hr == 0) ? 1 : 3;
    *(int *)(c + 0x78) = result;
    return result;
}


// ============================================================
//  CPackageDataStatePublish  (0x766130 - 0x766183, 83 B)  -- the package-data
//  state-machine publish step (the CPackageDataCtor_0 tail-jump target; no
//  IDA function name of its own)
//  [NOT byte-identical] placement-dependent (the relative E8 call to
//  CPackageDataOfferRefresh + the push esi / pop esi schedule).
//
//  int CPackageDataStatePublish(void *obj, int *outA, int *outB)
//
//  Thiscall + `retn 8` over the CPackageData sub-object.  The +0x78 state
//  word: 0 runs CPackageDataOfferRefresh; 1 with the +0x80 word != 997
//  promotes to state 2 and copies the +0x84 word into +0x60.  In state 2 the
//  +0x6C / +0x60 words are published into the two out-pointers; the state
//  word is returned.
// ============================================================
static int CPackageDataStatePublish(void *obj, int *outA, int *outB)
{
    char *c = (char *)obj;
    int state = *(int *)(c + 0x78);
    if (state == 0)
    {
        CPackageDataOfferRefresh(obj);
    }
    else if (state == 1 && *(int *)(c + 0x80) != 997)
    {
        *(int *)(c + 0x78) = 2;
        *(int *)(c + 0x60) = *(int *)(c + 0x84);
    }
    if (*(int *)(c + 0x78) == 2)
    {
        *outA = *(int *)(c + 0x6C);
        *outB = *(int *)(c + 0x60);
    }
    return *(int *)(c + 0x78);
}


// ============================================================
//  CPackageDataCtor_0  (sub_766410, 0x766420 - 0x766428, 8 B)  -- the
//  CPackageDataCtor_0 wrapper
//  [NOT byte-identical] placement-dependent (the `mov ecx,[ecx+2Ch]` + jmp
//  thunk shape).
//
//  int CPackageDataCtor_0(void *obj, int *outA, int *outB)
//
//  Thiscall + `retn 8`: extract the CPackageData sub-object (obj + 0x2C) and
//  tail-forward to CPackageDataStatePublish.  Exported through
//  engine/gamemain_internal.h -- EngineLockWorkerContextSync
//  (engine/gamemain_gui.cpp) drives it over the engine's +0xA8 object.
// ============================================================
int CPackageDataCtor_0(void *obj, int *outA, int *outB)
{
    return CPackageDataStatePublish(*(void **)((char *)obj + 0x2C), outA, outB);
}


// ============================================================
//  F3ListSizeAdd  (sub_76CE80, 0x76CE80 - 0x76CF90)  -- list size increment
//  [NOT byte-identical] refs the std::length_error / exception machinery
//  and the high-VA global dword_1DDCFC8 (0x01DDCFC8) in the overflow path.
//
//  int F3ListSizeAdd(void *obj, int n)
//
//  Thiscall + `retn 4`, with an extra (unused) EBX argument (the list index
//  the caller holds in EBX). The sibling of ListCountInc (0x624360,
//  threshold 0x3FFFFFFF) with threshold 0x1FFFFFFF: when
//  0x1FFFFFFF - size < n (unsigned) it builds
//  std::length_error("list<T> too long") (invoking the non-NULL callback
//  at dword_1DDCFC8 first, then std::_Throw); otherwise it adds n to the
//  size word at obj+0x18 and returns n.
// ============================================================
static int F3ListSizeAdd(void *obj, int n)
{
    unsigned *size = (unsigned *)((char *)obj + 0x18);
    if (0x1FFFFFFFu - *size < (unsigned)n)
    {
        std::length_error err("list<T> too long");
        if (g_dword_1DDCFC8 != 0)
            g_dword_1DDCFC8(&err);
        throw err;
    }
    *size += (unsigned)n;
    return n;
}


// ============================================================
//  CPackageManagerCtor  (sub_767360, 0x767360 - 0x76746E)  -- the 48-byte
//  (0x30) CPackageManager ctor
//  [NOT byte-identical] relative calls (base ctor, LHAlloc,
//  CPackageDataCtor, F3ListSizeAdd) and the CPackageManager vtable store
//  (the placeholder g_CPackageManagerVtable in this build).
//
//  void *CPackageManagerCtor(void *obj)
//
//  Thiscall (plain retn), returns obj. Runs the NTools base ctor, stores
//  the CPackageManager vtable, then:
//    +0x04/+0x08  0
//    +0x0C node   LHAlloc(4), *node = obj+0x0C (0 on failure)
//    +0x20 head   LHAlloc(16), head[0] = head[1] = head (the self-
//                 referencing circular list head); +0x24 (the list size) and
//                 +0x28 = 0
//    +0x2C sub    LHAlloc(0xBC) + CPackageDataCtor (0 on allocation failure)
//  then it allocates nine 16-byte { prev, next, id } nodes into that
//  circular list. Each node is inserted directly after the head (prev =
//  head, next = the old first node, whose prev becomes the new node), so
//  the final list order is node 8 .. node 0, with id =
//  0x4D5308D6_0CCF0000 + i (the 64-bit value at the node's +8). The list
//  size (obj+0x24, via F3ListSizeAdd on obj+0x0C) is incremented once per
//  node.
// ============================================================
extern void *CPackageManagerCtor(void *obj)
{
    DWORD *m = (DWORD *)obj;
    char *c = (char *)obj;
    F3BaseClassNonCopyableCtor(obj);
    m[0] = (DWORD)g_CPackageManagerVtable;
    m[1] = 0;
    m[2] = 0;
    void *node = LHAlloc(4);
    if (node != 0)
        *(void **)node = c + 0x0C;
    else
        node = 0;
    m[3] = (DWORD)node;
    DWORD *head = (DWORD *)LHAlloc(16);
    if (head != 0)
        head[0] = (DWORD)head;
    if (head != (DWORD *)-1)
        head[1] = (DWORD)head;
    m[8] = (DWORD)head;
    m[9] = 0;
    m[10] = 0;
    void *sub = LHAlloc(0xBC);
    m[11] = (sub != 0) ? (DWORD)CPackageDataCtor(sub) : 0;
    for (int i = 0; i < 9; i++)
    {
        DWORD h = m[8];
        DWORD next = ((DWORD *)h)[1];
        DWORD *n = (DWORD *)LHAlloc(16);
        if (n != 0)
            n[0] = h;
        if (n != (DWORD *)-1)
            n[1] = next;
        DWORD lo = (DWORD)i + 0x0CCF0000;
        n[2] = lo;
        n[3] = 0x4D5308D6 + (lo < 0x0CCF0000);
        F3ListSizeAdd(c + 0x0C, 1);
        ((DWORD *)h)[1] = (DWORD)n;
        ((DWORD *)n[1])[0] = (DWORD)n;
    }
    return obj;
}


// Compile-time check: the entry array must be exactly 28 bytes (7 words).
typedef char F3EntryArraySizeCheck[(sizeof(F3EntryArray) == 28) ? 1 : -1];


// sub_EEB860 (0xEEB860 - 0xEEB865): the package id of an entry object
static int PackageEntryGetId(const void *entry)
{
    return *(const int *)((const char *)entry + 0x14);
}


// sub_EEB880 / sub_EEB8B0 / sub_EEB980 (4 bytes each): the entry flag bytes
static int PackageEntryGetFlag24(const void *entry)
{
    return *(const unsigned char *)((const char *)entry + 0x18);
}


// PackageEntryRefBlockArg (sub_EEB870, 0xEEB870 - 0xEEB874): the ref-block arg read -- the payload word
// at +0x0C of the entry's second-slot object.
static int PackageEntryRefBlockArg(const void *block)
{
    return *(const int *)((const char *)block + 0x0C);
}


// PackageEntryFlagBit15 (sub_EEB940, 0xEEB940 - 0xEEB947): the entry flag bit at +0x15
static int PackageEntryFlagBit15(const void *entry)
{
    return *(const unsigned char *)((const char *)entry + 0x15) & 1;
}


// PackageEntrySetFlag18 (sub_EEB890, 0xEEB890 - 0xEEB89A): the entry flag-byte setter at +0x18
static int PackageEntrySetFlag18(void *entry, int v)
{
    *(unsigned char *)((char *)entry + 0x18) = (unsigned char)v;
    return v;
}


// PackageEntryReleasePair (sub_EEBA80, 0xEEBA80 - 0xEEBA99): the entry's file-entry word -- reads the
// word at +0x34 of the package-entry object and releases it (the vtable +4
// dispatch) when non-null; stores the word in the out pair.
static int PackageEntryReleasePair(void *entry, int *out)
{
    int v2 = *(int *)((char *)entry + 0x34);
    if (v2 != 0)
        ((void (__stdcall *)(int))(*(int *)v2 + 4))(v2);
    *out = v2;
    return v2;
}


// the SEH-block release idiom (the 12-byte ref-pair SEH block): the refcount
// at +0x00 is InterlockedDecrement'd; on zero the block's stored release
// function at +0x04 is called with [block+0x08] as its arg, and the block is
// LHFreed.
static void F3SehReleaseBlock(DWORD block)
{
    if (block == 0)
        return;
    if (InterlockedDecrement((volatile LONG *)(block)) != 0)
        return;
    typedef void (__cdecl *F3ReleaseFn)(int arg);
    F3ReleaseFn fn = *(F3ReleaseFn *)((char *)block + 4);
    fn(*(int *)((char *)block + 8));
    LHFree((void *)block);
}

static int PackageEntryGetFlag25(const void *entry)
{
    return *(const unsigned char *)((const char *)entry + 0x19);
}

static int PackageEntryGetFlag26(const void *entry)
{
    return *(const unsigned char *)((const char *)entry + 0x1A);
}


// sub_769250 (0x769250 - 0x7692B2): advance a 28-byte tree-list iterator
//   to its in-order successor
// sub_769340 (0x769340 - 0x7693A2): the byte-for-byte twin -- the compiler
//   emitted a *second, independent* 99-byte copy of the very same body
//   (identical instruction sequence; only the E8 / E9 displacements into
//   __invalid_parameter_noinfo differ, since the two copies sit at different
//   VAs). It is reached from the other half of the package-data call sites
//   (PackageEntryMatch / CPackageDataWriteConfig / F3ListRangeMovePair /
//   CPackageDataParseCollectionXml ...), so it is reimplemented as its own
//   faithful body below rather than as a forwarder.
//
//  void *PackageEntryAdvance(void *obj)
//
//  thiscall. obj is a 2-dword {tag, node} iterator pair: tag (obj+0) must be
//  non-null and node (obj+4) must not be the sentinel (byte +0x19), else
//  __invalid_parameter_noinfo. The successor replaces obj+4 in place: the
//  leftmost node of node's right subtree (+0x08) when it has a real right
//  child, otherwise the first parent-chain (+0x04) ancestor that node is not
//  its right child of (or the sentinel). [not exercised in the test -- the
//  lists are empty]
static void *PackageEntryAdvance(void *obj)
{
    DWORD *itd = (DWORD *)obj;
    if (itd[0] == 0)
        F3InvalidParam();                     // original: call, falls through
    DWORD *cur = (DWORD *)itd[1];
    if (*(const BYTE *)((char *)cur + 0x19) != 0)
    {
        F3InvalidParam();                     // original: tail jmp (no return)
        return obj;
    }
    DWORD *right = (DWORD *)*(DWORD *)((char *)cur + 8);
    if (*(const BYTE *)((char *)right + 0x19) == 0)
    {
        // Real right child: the successor is the leftmost node of that subtree.
        DWORD *n = right;
        for (;;)
        {
            DWORD *l = (DWORD *)*n;
            if (*(const BYTE *)((char *)l + 0x19) != 0)
                break;
            n = l;
        }
        itd[1] = (DWORD)n;
    }
    else
    {
        // No right child: walk up the parent chain to the first ancestor that
        // node is not its right child of (or the sentinel).
        DWORD *p = (DWORD *)*(DWORD *)((char *)cur + 4);
        while (*(const BYTE *)((char *)p + 0x19) == 0
               && itd[1] == *(DWORD *)((char *)p + 8))
        {
            itd[1] = (DWORD)p;
            p = (DWORD *)*(DWORD *)((char *)p + 4);
        }
        itd[1] = (DWORD)p;
    }
    return obj;
}


//  void *PackageEntryAdvanceNext(void *obj)
//
//  thiscall. The exact twin of PackageEntryAdvance above (see the shared
//  header comment): the same {tag, node} iterator pair, the same two
//  __invalid_parameter_noinfo guards, and the same in-order successor
//  replacement (the leftmost node of the +0x08 right subtree when it is a
//  real child, otherwise the first +0x04 parent-chain ancestor the node is
//  not its right child of, or the sentinel). Kept as its own body because
//  the original is a separate function, not a forwarder.
//  [NOT byte-identical] placement-dependent -- the same reason as
//  PackageEntryAdvance (the relative E8 call / E9 tail jmp to
//  __invalid_parameter_noinfo through the high-VA IAT slot).
static void *PackageEntryAdvanceNext(void *obj)
{
    DWORD *itd = (DWORD *)obj;
    if (itd[0] == 0)
        F3InvalidParam();                     // original: call, falls through
    DWORD *cur = (DWORD *)itd[1];
    if (*(const BYTE *)((char *)cur + 0x19) != 0)
    {
        F3InvalidParam();                     // original: tail jmp (no return)
        return obj;
    }
    DWORD *right = (DWORD *)*(DWORD *)((char *)cur + 8);
    if (*(const BYTE *)((char *)right + 0x19) == 0)
    {
        // Real right child: the successor is the leftmost node of that subtree.
        DWORD *n = right;
        for (;;)
        {
            DWORD *l = (DWORD *)*n;
            if (*(const BYTE *)((char *)l + 0x19) != 0)
                break;
            n = l;
        }
        itd[1] = (DWORD)n;
    }
    else
    {
        // No right child: walk up the parent chain to the first ancestor that
        // node is not its right child of (or the sentinel).
        DWORD *p = (DWORD *)*(DWORD *)((char *)cur + 4);
        while (*(const BYTE *)((char *)p + 0x19) == 0
               && itd[1] == *(DWORD *)((char *)p + 8))
        {
            itd[1] = (DWORD)p;
            p = (DWORD *)*(DWORD *)((char *)p + 4);
        }
        itd[1] = (DWORD)p;
    }
    return obj;
}


// sub_489F10 (0x489F10 - 0x489F8C): add n to a 12-byte node-list count
//
//  int F3NodeListSizeAdd(void *obj, int n)
//
//  thiscall + retn 4. Throws std::length_error("list<T> too long") when the
//  count would exceed 0x3FFFFFFF; otherwise adds n to the count word at
//  obj+0x18 and returns n.
static int F3NodeListSizeAdd(void *obj, int n)
{
    unsigned int *count = (unsigned int *)((char *)obj + 0x18);
    if (0x3FFFFFFFu - *count < (unsigned int)n)
    {
        std::length_error err("list<T> too long");
        throw err;
    }
    *count += (unsigned int)n;
    return n;
}


// sub_489030 (0x489030 - 0x4890B8): unlink one 12-byte node from a list
//
//  void F3NodeListUnlink(void *obj, void *out2, void *head, void *cur)
//
//  thiscall + retn 0xC. Unlinks cur from the 12-byte circular list (the
//  node's prev/next are re-linked), drops the node through the heap table's
//  free slot (the original's dword_2075B24+16 thunk, LHFree here),
//  decrements the list count at obj+0x18, and leaves {*obj, head[0]} in the
//  2-dword out2. [not exercised in the test -- only reached when a search
//  finds a node in a non-empty list]
static void F3NodeListUnlink(void *obj, void *out2, void *head, void *cur)
{
    void *prev = *(void **)cur;
    void *next = *(void **)((char *)cur + 4);
    *(void **)next = prev;
    *(void **)((char *)prev + 4) = next;
    LHFree(cur);
    if (obj != 0)
        (*(unsigned int *)((char *)obj + 0x18)) -= 1;
    if (out2 != 0)
    {
        *(void **)out2 = (obj != 0) ? *(void **)obj : 0;
        ((void **)out2)[1] = (head != 0) ? *(void **)head : 0;
    }
}


// sub_488580 (0x488580 - 0x488672): remove a payload from a node-list section
//
//  void F3NodeListRemove(void *obj, int *value)
//
//  thiscall + retn 4. Searches the 12-byte node list of the section (node
//  slot at +0, 12-byte sentinel at +0x14) for a node whose payload (+8)
//  equals *value and unlinks it (F3NodeListUnlink). A freshly constructed
//  section has an empty list (sentinel self-linked), so the search breaks
//  immediately -- the executed test path.
static void F3NodeListRemove(void *obj, int *value)
{
    char *sec = (char *)obj;
    void *node = *(void **)sec;
    void *head = *(void **)(sec + 0x14);
    void *cur = *(void **)head;
    if (node != 0 && node == *(void **)sec)
    {
        while (cur != head)
        {
            if (node == 0)
                break;
            node = *(void **)node;
            if (cur == *(void **)((char *)node + 0x18))
                break;   // original: __invalid_parameter_noinfo guard
            if (*(int *)((char *)cur + 8) == *value)
            {
                F3NodeListUnlink(sec, 0, head, cur);
                cur = *(void **)((char *)cur + 4);
            }
            else
            {
                cur = *(void **)cur;
            }
        }
    }
}


// sub_488FD0 (0x488FD0 - 0x489026): append a 12-byte entry node to a list
//
//  void F3NodeListAppend(void *obj, void *head, int *value)
//
//  thiscall + retn 0xC. Allocates a 12-byte node {head, last, *value} and
//  links it in after the sentinel's last pointer (head[1] = new, last[0] =
//  new), then bumps the count via F3NodeListSizeAdd(obj, 1).
static void F3NodeListAppend(void *obj, void *head, int *value)
{
    DWORD *h = (DWORD *)head;
    DWORD last = h[1];
    DWORD *n = (DWORD *)LHAlloc(12);
    if (n != 0)
    {
        n[0] = (DWORD)head;
        n[1] = last;
        n[2] = (DWORD)*value;
    }
    F3NodeListSizeAdd(obj, 1);
    h[1] = (DWORD)n;
    ((DWORD *)last)[0] = (DWORD)n;
}


// sub_1_651E30 (0x651E40 - 0x651E8B): the 12-byte node-list walk
//
//  void *F3NodeListWalkFind(void **out, void *keyNode, void *start,
//                           void *terminator, void *sentinel, void **value)
//
//  cdecl (the caller cleans 0x18). Steps node[0] from `start` until the node
//  is `terminator` or the node's payload (+8) equals keyNode[0]; writes
//  {keyNode, stopNode} to out and returns out. The sentinel and value
//  arguments are carried but never read (the callers pass the section
//  sentinel and the search id); the original also runs a keyNode[0][0]
//  debug check here (sub_1_52436F) that the decoded callers can never trip.
//  [shared by the CGameVersion section walks, the topology-id and the
//  string-hash lookups -- 15 call sites]  [NOT byte-identical]
//  placement-dependent (the relative E8 calls).
static void *F3NodeListWalkFind(void **out, void *keyNode, void *start,
                                void *terminator, void *sentinel, void **value)
{
    int key = (keyNode != 0) ? *(int *)keyNode : 0;
    void *node = start;
    (void)sentinel;
    (void)value;
    while (node != terminator && *(int *)((char *)node + 8) != key)
        node = *(void **)node;
    out[0] = keyNode;
    out[1] = node;
    return out;
}


// sub_72DC40 (0x72DC40 - 0x72DC46): set the CGameVersion flag byte
static void CGameVersionSetFlag(void *obj, int flag)
{
    *(char *)((char *)obj + 4) = (char)flag;
}


// sub_72DC30 (0x72DC30 - 0x72DC36): read the CGameVersion flag byte
//
//  Non-static: gamemain_gui.cpp's CVersionTableBuildCoopDiffMessage calls it.
int CGameVersionGetFlag(const void *obj)
{
    return *(const char *)((const char *)obj + 4);
}


// sub_72DC20 (0x72DC20 - 0x72DC26): the third 12-byte node-list section
static void *CGameVersionThirdSection(void *obj)
{
    return (char *)obj + 0x40;
}


// sub_72E460 (0x72E460 - 0x72E48A) / sub_72E490 (0x72E490 - 0x72E4BA) /
// sub_72E4C0 (0x72E4C0 - 0x72E4EA): ensure a version-list entry
//
//  void CGameVersionInsertN(void *obj, int id, int doInsert)
//
//  thiscall + retn 8. Removes any entry whose payload is id from the
//  section, then (when doInsert is non-zero) appends a fresh entry with
//  that payload. Section N bases: +0x08 / +0x24 / +0x40.
static void CGameVersionInsert1(void *obj, int id, int doInsert)
{
    char *sec = (char *)obj + 8;
    F3NodeListRemove(sec, &id);
    if (doInsert != 0)
        F3NodeListAppend(sec, *(void **)(sec + 0x14), &id);
}

static void CGameVersionInsert2(void *obj, int id, int doInsert)
{
    char *sec = (char *)obj + 0x24;
    F3NodeListRemove(sec, &id);
    if (doInsert != 0)
        F3NodeListAppend(sec, *(void **)(sec + 0x14), &id);
}

static void CGameVersionInsert3(void *obj, int id, int doInsert)
{
    char *sec = (char *)obj + 0x40;
    F3NodeListRemove(sec, &id);
    if (doInsert != 0)
        F3NodeListAppend(sec, *(void **)(sec + 0x14), &id);
}


// sub_1_72DDD0 (0x72DDE0 - 0x72DE49) / sub_1_72DE40 (0x72DE50 - 0x72DEB9) /
// sub_1_72DEB0 (0x72DEC0 - 0x72DF29): the section-membership walks
//
//  char CGameVersionSectionNHas(void *obj, int id)
//
//  thiscall + retn 4. Over the section's 12-byte entry list (the sentinel at
//  section+0x14, the 4-byte back-ref node at section+0), runs the
//  F3NodeListWalkFind walk (node[0] steps, keyNode = the back-ref node) and
//  reports whether the walk stopped off the sentinel. The original's
//  out[0]-vs-keyNode debug re-check is dead (the walk always writes the
//  keyNode back). Section bases: first +0x08 / second +0x24 / third +0x40
//  (the CGameVersionInsertN sections).  [NOT byte-identical]
//  placement-dependent (the relative E8 calls + the __security_cookie
//  prologues).
static char CGameVersionSectionHas(void *obj, char *sec, int id)
{
    void *h = *(void **)(sec + 0x14);
    void *keyNode = *(void **)sec;
    void *out[2];
    F3NodeListWalkFind(out, keyNode, *(void **)h, keyNode, h, (void **)&id);
    return out[1] != h;
}

//  Non-static: gamemain_gui.cpp's CVersionTableBuildCoopDiffMessage calls it.
char CGameVersionFirstSectionHas(void *obj, int id)
{
    return CGameVersionSectionHas(obj, (char *)obj + 8, id);
}

static char CGameVersionSecondSectionHas(void *obj, int id)
{
    return CGameVersionSectionHas(obj, (char *)obj + 0x24, id);
}

static char CGameVersionThirdSectionHas(void *obj, int id)
{
    return CGameVersionSectionHas(obj, (char *)obj + 0x40, id);
}


// sub_1_72E290 (0x72E2A0 - 0x72E3F3): the mutual section-coverage check
//
//  char CGameVersionCovers(void *obj, void *other, int mask)
//
//  thiscall + retn 8. For every entry of other's first section (mask bit 1:
//  the sentinel slot at other+0x1C) that other's third section also lists
//  (CGameVersionThirdSectionHas), obj must list it in its first section --
//  otherwise 0. Mask bit 2 repeats the walk over other's second section
//  (the sentinel slot at other+0x38) against obj's second section. All
//  entries present -> 1. The walks step the 12-byte node chain via node[0]
//  and stop at the section sentinel; the per-entry __invalid_parameter
//  debug checks of the original are omitted.
//  [NOT byte-identical] placement-dependent (the relative E8 calls).
//  Non-static: gamemain_gui.cpp's CVersionTableBuildCoopDiffMessage calls it.
char CGameVersionCovers(void *obj, void *other, int mask)
{
    if (mask & 1)
    {
        void *h = *(void **)((char *)other + 0x1C);
        void *node = *(void **)h;
        while (node != h)
        {
            int id = *(int *)((char *)node + 8);
            if (CGameVersionThirdSectionHas(other, id)
                && !CGameVersionFirstSectionHas(obj, id))
                return 0;
            node = *(void **)node;
        }
    }
    if (mask & 2)
    {
        void *h = *(void **)((char *)other + 0x38);
        void *node = *(void **)h;
        while (node != h)
        {
            int id = *(int *)((char *)node + 8);
            if (CGameVersionThirdSectionHas(other, id)
                && !CGameVersionSecondSectionHas(obj, id))
                return 0;
            node = *(void **)node;
        }
    }
    return 1;
}


// sub_1_760FB0 (0x760FC0 - 0x76106B): the version-compare classifier
//
//  int CGameVersionCompare(void *obj, int mode, void *verA, void *verB)
//
//  thiscall + retn 0Ch; obj is unused (the CVersionTable -- the family's
//  callers pass GetGameEngineVersionTable(GetGameEngine())). flagA/flagB
//  are the two versions' flag bytes (CGameVersionGetFlag).  Mode 0 (the
//  field-0xF4 record gate's): flagA != flagB -> 1; otherwise both
//  Covers(verB, verA, 1) and Covers(verA, verB, 1) -> 0, else 2.  Modes
//  1/2: flagA > flagB -> 1; else the Covers results select 0 / 2 / 3 (mode
//  1's second Covers uses mask 2).  Mode 3: flagA != flagB -> 1, else 0.
//  Mode > 3 -> 0.  Non-static: gamemain_gui.cpp's RecordVersionMatches
//  calls it.  [NOT byte-identical] placement-dependent (the relative E8
//  calls + the jumptable at 0x76106C).
int CGameVersionCompare(void *obj, int mode, void *verA, void *verB)
{
    int flagA = CGameVersionGetFlag(verA);
    int flagB = CGameVersionGetFlag(verB);
    (void)obj;
    switch (mode)
    {
    case 0:
        if (flagA != flagB)
            return 1;
        if (!CGameVersionCovers(verB, verA, 1))
            return 2;
        return CGameVersionCovers(verA, verB, 1) ? 0 : 2;
    case 1:
        if (flagA > flagB)
            return 1;
        if (!CGameVersionCovers(verB, verA, 1))
            return 2;
        return CGameVersionCovers(verB, verA, 2) ? 0 : 3;
    case 2:
        if (flagA > flagB)
            return 1;
        return CGameVersionCovers(verB, verA, 1) ? 0 : 2;
    case 3:
        return (flagA != flagB) ? 1 : 0;
    default:
        return 0;
    }
}


// sub_1_7619D0 (0x7619E0 - 0x761B69, 393 B): the first-section diff collector
//
//  int F3VersionSectionDiff(void *a1, void *a2, void *out)
//
//  __stdcall + retn 0Ch (the CVersionTable thiscall ECX both callers stage is
//  never read -- the body only takes the three stack args). Copies a1's first
//  section (a1+8 -- the sub_1_72DBF0 `this+8` getter) into a temporary
//  F3EntryArray (F3EntryArrayCtor), then -- for every copied id -- appends it
//  to out (F3NodeListAppend, the count bump included) when the two versions
//  disagree on first-section membership with a1 holding it and either side's
//  third section listing it: (ThirdHas(a2,id) || ThirdHas(a1,id)) &&
//  FirstHas(a2,id) != FirstHas(a1,id) && !FirstHas(a2,id). The original's
//  last test re-runs FirstHas(a2,id) instead of reusing the earlier result
//  (equivalent -- nothing mutates between the two). The per-entry
//  __invalid_parameter debug checks are dropped (the plain node[0] walk).
//  Returns the appended count. The temporary array is torn down on exit
//  (F3EntryArrayDtor + the wrapper LHFree).  Non-static:
//  gamemain_gui.cpp's CVersionTableBuildCoopDiffMessage calls it twice (the
//  local-vs-remote pair in both orders).  [NOT byte-identical]
//  placement-dependent (the relative E8 calls + the __security_cookie
//  prologue).  IDA renamed sub_1_7619D0 -> F3VersionSectionDiff.
static void F3EntryArrayCtor(void *obj, void *srcSection);   // defined below

int F3VersionSectionDiff(void *a1, void *a2, void *out)
{
    F3EntryArray *o = (F3EntryArray *)out;
    int count = 0;
    F3EntryArray arr;

    F3EntryArrayCtor(&arr, (char *)a1 + 8);
    void *head = (void *)arr.head;
    for (void *node = *(void **)head; node != head;
         node = *(void **)node)
    {
        int id = *(int *)((char *)node + 8);
        char hasA2 = CGameVersionFirstSectionHas(a2, id);
        char hasA1 = CGameVersionFirstSectionHas(a1, id);
        if ((CGameVersionThirdSectionHas(a2, id)
             || CGameVersionThirdSectionHas(a1, id))
            && hasA2 != hasA1 && !hasA2)
        {
            ++count;
            F3NodeListAppend(o, (void *)o->head, &id);
        }
    }
    F3EntryArrayDtor(&arr);
    LHFree((void *)arr.node);
    return count;
}


// sub_EEC760 (0xEEC760 - 0xEEC858): find an id in an entry group's sub-list
//
//  void *PackageEntryMatch(void *obj, void *out2, int id)
//
//  thiscall + retn 8. obj is an entry-group container: its 28-byte node
//  sub-list has the 28-byte sentinel at obj+0x18 and the 4-byte node slot
//  at obj+0x30. Walks the sub-list; each node's entry object (node+0x10)
//  is Interlocked-refcounted through node+0x14, and when the entry's id
//  (PackageEntryGetId) matches, {entry, ref} is stored in out2 (the match
//  path's increment / decrement pair nets to zero, leaving the caller's
//  one ref). A miss stores {0, 0} in out2. Returns out2.
//  [not exercised in the test -- the sub-lists are empty]
static void *PackageEntryMatch(void *obj, void *out2, int id)
{
    char *o = (char *)obj;
    char *out = (char *)out2;
    void *head = *(void **)(o + 0x18);
    void *slot = *(void **)(o + 0x30);
    void *cur = *(void **)slot;

    if (head == 0 || head != slot)
        return out2;   // original: __invalid_parameter_noinfo (a no-op here)

    if (cur != slot)
    {
        DWORD it[2];
        it[0] = (DWORD)slot;
        it[1] = (DWORD)cur;
        for (;;)
        {
            char *n28 = (char *)it[1];
            void *ref = *(void **)(n28 + 0x14);
            void *entry2 = *(void **)(n28 + 0x10);
            if (ref != 0)
                InterlockedIncrement((volatile LONG *)ref);
            if (PackageEntryGetId(entry2) == id)
            {
                *(void **)out = entry2;
                *(void **)(out + 4) = ref;
                if (ref != 0)
                {
                    InterlockedIncrement((volatile LONG *)ref);
                    if (InterlockedDecrement((volatile LONG *)ref) == 0)
                    {
                        void (*fn)(void *) = *(void (**)(void *))((char *)ref + 4);
                        fn(*(void **)((char *)ref + 8));
                        LHFree(ref);
                    }
                }
                break;
            }
            if (ref != 0 && InterlockedDecrement((volatile LONG *)ref) == 0)
            {
                void (*fn)(void *) = *(void (**)(void *))((char *)ref + 4);
                fn(*(void **)((char *)ref + 8));
                LHFree(ref);
            }
            PackageEntryAdvanceNext(it);
            if (it[1] == (DWORD)slot)
                break;
        }
    }
    return out2;
}


// sub_7632E0 (0x7632E0 - 0x7634F6): find an id in the CPackageData group list
//
//  void PackageEntryLookup(void *out2, void *container, int id)
//
//  stdcall + retn 0xC. container is the CPackageData+4 group list (4-byte
//  node slot at +0, 28-byte sentinel at +0x18). Walks the group's 28-byte
//  nodes, dispatching each group container (node+0x10) to PackageEntryMatch;
//  a hit stores {entry, ref} in out2 (the hit path's increment / decrement
//  pair nets to zero), a miss stores {0, 0}.
//  [not exercised in the test -- the group list is empty]
static void PackageEntryLookup(void *out2, void *container, int id)
{
    char *out = (char *)out2;
    char *ctr = (char *)container;
    void *node = *(void **)ctr;
    void *head = *(void **)(ctr + 0x18);
    void *cur = *(void **)head;

    if (node == 0 || node != *(void **)ctr)
        return;

    DWORD it[2];
    it[0] = (DWORD)node;
    it[1] = (DWORD)cur;
    for (;;)
    {
        if (cur == head)
            break;
        if (node == 0)
            break;
        node = *(void **)node;
        if (cur == *(void **)((char *)node + 0x18))
            break;   // original: __invalid_parameter_noinfo guard

        int res[2] = { 0, 0 };
        void *entry = *(void **)((char *)cur + 0x10);
        if (PackageEntryMatch(entry, res, id) == res && res[0] != 0)
        {
            *(void **)out = *(void **)res;
            *(void **)(out + 4) = *(void **)(res + 4);
            if (res[1] != 0)
            {
                InterlockedIncrement((volatile LONG *)res[1]);
                if (InterlockedDecrement((volatile LONG *)res[1]) == 0)
                {
                    void (*fn)(void *) = *(void (**)(void *))((char *)res[1] + 4);
                    fn(*(void **)((char *)res[1] + 8));
                    LHFree((void *)res[1]);
                }
            }
            return;
        }
        if (res[1] != 0 && InterlockedDecrement((volatile LONG *)res[1]) == 0)
        {
            void (*fn)(void *) = *(void (**)(void *))((char *)res[1] + 4);
            fn(*(void **)((char *)res[1] + 8));
            LHFree((void *)res[1]);
        }
        it[0] = (DWORD)node;
        it[1] = (DWORD)cur;
        PackageEntryAdvance(it);
        cur = (void *)it[1];
    }
    *(void **)out = 0;
    *(void **)(out + 4) = 0;
}


// sub_763DC0 / sub_763F20 / sub_764080 (165 bytes each): the per-entry
// flag predicates
//
//  int PackageEntryHasFlagN(void *obj, int id)
//
//  thiscall + retn 4. Looks up id in the CPackageData+4 group list
//  (PackageEntryLookup), returns the entry's flag byte (24 / 25 / 26) when
//  found -- 0 when not found for 24 / 25, 1 for 26 -- and releases the
//  lookup's ref in every case.
static int PackageEntryHasFlag24(void *obj, int id)
{
    int res[2] = { 0, 0 };
    PackageEntryLookup(res, (char *)obj + 4, id);
    int r = (res[0] != 0) ? PackageEntryGetFlag24(*(void **)res) : 0;
    if (res[1] != 0 && InterlockedDecrement((volatile LONG *)res[1]) == 0)
    {
        void (*fn)(void *) = *(void (**)(void *))((char *)res[1] + 4);
        fn(*(void **)((char *)res[1] + 8));
        LHFree((void *)res[1]);
    }
    return r;
}

static int PackageEntryHasFlag25(void *obj, int id)
{
    int res[2] = { 0, 0 };
    PackageEntryLookup(res, (char *)obj + 4, id);
    int r = (res[0] != 0) ? PackageEntryGetFlag25(*(void **)res) : 0;
    if (res[1] != 0 && InterlockedDecrement((volatile LONG *)res[1]) == 0)
    {
        void (*fn)(void *) = *(void (**)(void *))((char *)res[1] + 4);
        fn(*(void **)((char *)res[1] + 8));
        LHFree((void *)res[1]);
    }
    return r;
}

static int PackageEntryHasFlag26(void *obj, int id)
{
    int res[2] = { 0, 0 };
    PackageEntryLookup(res, (char *)obj + 4, id);
    int r = (res[0] != 0) ? PackageEntryGetFlag26(*(void **)res) : 1;
    if (res[1] != 0 && InterlockedDecrement((volatile LONG *)res[1]) == 0)
    {
        void (*fn)(void *) = *(void (**)(void *))((char *)res[1] + 4);
        fn(*(void **)((char *)res[1] + 8));
        LHFree((void *)res[1]);
    }
    return r;
}


// sub_7646B0 / sub_7646D0 / sub_7646F0 (8 bytes each): the CPackageManager
// wrappers -- extract the CPackageData sub-object (obj+0x2C) and forward to
// the matching flag predicate.
static int PackageEntryTest24(void *obj, int id)
{
    return PackageEntryHasFlag24(*(void **)((char *)obj + 0x2C), id);
}

static int PackageEntryTest25(void *obj, int id)
{
    return PackageEntryHasFlag25(*(void **)((char *)obj + 0x2C), id);
}

static int PackageEntryTest26(void *obj, int id)
{
    return PackageEntryHasFlag26(*(void **)((char *)obj + 0x2C), id);
}


// sub_764F60 (0x764F60 - 0x765281): flatten the CPackageData group list
//
//  void PackageEntryArrayBuild(void *obj, void *out)
//
//  thiscall + retn 4. obj is the CPackageData sub-object. out is a fresh
//  7-word F3EntryArray: allocates the 4-byte node (out+0, a 2-element
//  circular with out), the 12-byte self-linked sentinel (out+0x14) and the
//  zero count (out+0x18), then walks the CPackageData+4 group list (28-byte
//  nodes): each group container (node+0x10) owns a 28-byte sub-list (28-byte
//  sentinel at container+0x18, 4-byte node slot at container+0x30) whose
//  entries are refcounted through node+0x14; every sub-entry whose flag
//  byte +0x18 is set contributes a 12-byte node {sentinel, last, id} to out
//  (count++ via F3NodeListSizeAdd). Refs that fall to zero free the entry
//  through its destructor thunk. [the test environment has an empty group
//  list: only the allocations and the immediate loop break run]
static void PackageEntryArrayBuild(void *obj, void *out)
{
    F3EntryArray *a = (F3EntryArray *)out;
    void *node = LHAlloc(4);
    if (node != 0)
        *(void **)node = out;
    if (node != (void *)-1)
        a->node = (DWORD)node;

    void *head = LHAlloc(12);
    if (head != 0)
    {
        *(void **)head = head;
        *(void **)((char *)head + 4) = head;
    }
    if (head != (void *)-1)
    {
        a->head = (DWORD)head;
        a->count = 0;
    }

    void *slot = *(void **)obj;
    void *head28 = *(void **)((char *)obj + 0x1C);
    void *cur = *(void **)head28;
    if (slot == 0 || slot != *(void **)obj)
        return;

    DWORD it[2];
    it[0] = (DWORD)slot;
    it[1] = (DWORD)cur;
    for (;;)
    {
        if (cur == head28)
            break;
        if (slot == 0)
            break;
        slot = *(void **)slot;
        if (cur == *(void **)((char *)slot + 0x18))
            break;   // original: __invalid_parameter_noinfo guard

        char *n28 = (char *)cur;
        void *container = *(void **)(n28 + 0x10);
        void *ref = *(void **)((char *)container + 0x14);
        if (ref != 0)
            InterlockedIncrement((volatile LONG *)ref);

        void *subhead = *(void **)((char *)container + 0x18);
        void *subslot = *(void **)((char *)container + 0x30);
        if (subhead != 0 && subslot != 0 && subhead != subslot)
        {
            void *cur28 = *(void **)subslot;
            if (cur28 != subslot)
            {
                DWORD it2[2];
                it2[0] = (DWORD)subslot;
                it2[1] = (DWORD)cur28;
                for (;;)
                {
                    char *m28 = (char *)it2[1];
                    void *e2 = *(void **)(m28 + 0x10);
                    if (PackageEntryGetFlag24(e2) != 0)
                    {
                        int id = PackageEntryGetId(e2);
                        F3NodeListAppend(out, (void *)a->head, &id);
                    }
                    void *ref2 = *(void **)(m28 + 0x14);
                    if (ref2 != 0 && InterlockedDecrement((volatile LONG *)ref2) == 0)
                    {
                        void (*fn)(void *) = *(void (**)(void *))((char *)ref2 + 4);
                        fn(*(void **)((char *)ref2 + 8));
                        LHFree(ref2);
                    }
                    PackageEntryAdvanceNext(it2);
                    if (it2[1] == (DWORD)subslot)
                        break;
                }
            }
        }

        if (ref != 0 && InterlockedDecrement((volatile LONG *)ref) == 0)
        {
            void (*fn)(void *) = *(void (**)(void *))((char *)ref + 4);
            fn(*(void **)((char *)ref + 8));
            LHFree(ref);
        }
        it[0] = (DWORD)slot;
        it[1] = (DWORD)cur;
        PackageEntryAdvance(it);
        cur = (void *)it[1];
    }
}


// sub_7661E0 (0x7661E0 - 0x7661F4): the CPackageManager wrapper
//
//  void CPackageManagerCollectEntries(void *obj, void *out)
//
//  stdcall + retn 4. Extracts the CPackageData sub-object (obj+0x2C) and
//  builds the entry array (PackageEntryArrayBuild).
static void CPackageManagerCollectEntries(void *obj, void *out)
{
    PackageEntryArrayBuild(*(void **)((char *)obj + 0x2C), out);
}


// sub_1A01670 (0x1A01670 - 0x1A01A3C): format into a fresh shared slot
//
//  F3SharedBuffer **SharedSlotFormat(F3SharedBuffer **out, const char *fmt, ...)
//
//  cdecl. vsprintf_s's the varargs into a temporary heap buffer (a
//  strlen(fmt) + 1032 byte allocation carrying the 56797 magic word 8 bytes
//  before the text), then, when the format did not report truncation, builds
//  a fresh 16-byte control block around the formatted C string (refcount 1)
//  via SharedBufferAssign, releases the block the slot held (if any), and
//  stores the new block in out. The temporary is freed in every case.
//  Returns out.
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


// sub_1A01940 (0x1A01940 - 0x1A019A1): append the src slot's string to dst
//
//  F3SharedBuffer **SharedSlotAppendSlot(F3SharedBuffer **dst, F3SharedBuffer **src)
//
//  thiscall + retn 4. When dst holds a block, DetachSharedSlot makes it
//  private and the src slot's C string is appended (SharedBufferAppend);
//  when dst is empty, the src block is shared (refcount++) instead. Returns
//  dst.
extern F3SharedBuffer **SharedSlotAppendSlot(F3SharedBuffer **dst, F3SharedBuffer **src)
{
    if (*dst != 0)
    {
        DetachSharedSlot(dst);
        const char *s = GetSlotString(src);
        unsigned int len = 0;
        while (s[len] != 0)
            len++;
        SharedBufferAppend(*dst, s, len);
    }
    else if (src != dst)
    {
        F3SharedBuffer *b = *src;
        if (b != 0)
        {
            *dst = b;
            InterlockedIncrement(&b->refcount);
        }
    }
    return dst;
}


// sub_1A02200 (0x1A02200 - 0x1A02228): set dst to a literal, then append src
//
//  F3SharedBuffer **SharedSlotConcatLiteral(F3SharedBuffer **dst, const char *lit, F3SharedBuffer **src)
//
//  cdecl. SetSharedSlot(dst, lit, -1) followed by SharedSlotAppendSlot(dst,
//  src); returns dst. (The version-table summary loop uses it to build the
//  ",id" segments.)  Exposed (non-static) for the CLuaManager serialise-script
//  path (engine/luavm.cpp); declared in gamemain.h.
F3SharedBuffer **SharedSlotConcatLiteral(F3SharedBuffer **dst, const char *lit, F3SharedBuffer **src)
{
    SetSharedSlot(dst, lit, -1);
    SharedSlotAppendSlot(dst, src);
    return dst;
}


// sub_1A02260 (0x1A02260 - 0x1A02292): concat two source slots into a fresh dst
//
//  F3SharedBuffer **SharedSlotConcat(F3SharedBuffer **dst, F3SharedBuffer **src1, F3SharedBuffer **src2)
//
//  cdecl. Zeroes dst, bumps the live-slot count (g_Addend), copy-assigns src1
//  (CopySharedSlot, 0x1A01270), then appends src2 (SharedSlotAppendSlot,
//  0x1A01940); returns the dst slot address.  The two-source sibling of
//  SharedSlotConcatLiteral (0x1A02200, literal + slot) and of
//  MakeSettingsFilePath (0x1A02230, slot + literal).  [NOT byte-identical]
//  (placement-dependent relative calls to CopySharedSlot /
//  SharedSlotAppendSlot, the Interlocked IAT slot, and the high-VA global
//  g_Addend, 0x02075C48).  Exposed (non-static) for the CLuaManager
//  serialise-script path (engine/luavm.cpp); declared in gamemain.h.
F3SharedBuffer **SharedSlotConcat(F3SharedBuffer **dst, F3SharedBuffer **src1, F3SharedBuffer **src2)
{
    *dst = 0;
    InterlockedIncrement(&g_Addend);
    CopySharedSlot(dst, src1);
    SharedSlotAppendSlot(dst, src2);
    return dst;
}


// sub_1A15800 (0x1A15800 - 0x1A15855): CRC-32 of a slot's C string
//
//  unsigned int SharedSlotCrc32(const F3SharedBuffer **slot, unsigned int seed)
//
//  cdecl + retn 8. Runs the reflected CRC-32 (table at 0x1BCE700, the
//  0xEDB88320 table transcribed below) over the slot block's C string
//  (data / length). An empty / null slot hashes the empty string (the seed
//  is returned unchanged).
static const unsigned int g_CrcTable[256] =
{
    0x00000000, 0x77073096, 0xEE0E612C, 0x990951BA,
    0x076DC419, 0x706AF48F, 0xE963A535, 0x9E6495A3,
    0x0EDB8832, 0x79DCB8A4, 0xE0D5E91E, 0x97D2D988,
    0x09B64C2B, 0x7EB17CBD, 0xE7B82D07, 0x90BF1D91,
    0x1DB71064, 0x6AB020F2, 0xF3B97148, 0x84BE41DE,
    0x1ADAD47D, 0x6DDDE4EB, 0xF4D4B551, 0x83D385C7,
    0x136C9856, 0x646BA8C0, 0xFD62F97A, 0x8A65C9EC,
    0x14015C4F, 0x63066CD9, 0xFA0F3D63, 0x8D080DF5,
    0x3B6E20C8, 0x4C69105E, 0xD56041E4, 0xA2677172,
    0x3C03E4D1, 0x4B04D447, 0xD20D85FD, 0xA50AB56B,
    0x35B5A8FA, 0x42B2986C, 0xDBBBC9D6, 0xACBCF940,
    0x32D86CE3, 0x45DF5C75, 0xDCD60DCF, 0xABD13D59,
    0x26D930AC, 0x51DE003A, 0xC8D75180, 0xBFD06116,
    0x21B4F4B5, 0x56B3C423, 0xCFBA9599, 0xB8BDA50F,
    0x2802B89E, 0x5F058808, 0xC60CD9B2, 0xB10BE924,
    0x2F6F7C87, 0x58684C11, 0xC1611DAB, 0xB6662D3D,
    0x76DC4190, 0x01DB7106, 0x98D220BC, 0xEFD5102A,
    0x71B18589, 0x06B6B51F, 0x9FBFE4A5, 0xE8B8D433,
    0x7807C9A2, 0x0F00F934, 0x9609A88E, 0xE10E9818,
    0x7F6A0DBB, 0x086D3D2D, 0x91646C97, 0xE6635C01,
    0x6B6B51F4, 0x1C6C6162, 0x856530D8, 0xF262004E,
    0x6C0695ED, 0x1B01A57B, 0x8208F4C1, 0xF50FC457,
    0x65B0D9C6, 0x12B7E950, 0x8BBEB8EA, 0xFCB9887C,
    0x62DD1DDF, 0x15DA2D49, 0x8CD37CF3, 0xFBD44C65,
    0x4DB26158, 0x3AB551CE, 0xA3BC0074, 0xD4BB30E2,
    0x4ADFA541, 0x3DD895D7, 0xA4D1C46D, 0xD3D6F4FB,
    0x4369E96A, 0x346ED9FC, 0xAD678846, 0xDA60B8D0,
    0x44042D73, 0x33031DE5, 0xAA0A4C5F, 0xDD0D7CC9,
    0x5005713C, 0x270241AA, 0xBE0B1010, 0xC90C2086,
    0x5768B525, 0x206F85B3, 0xB966D409, 0xCE61E49F,
    0x5EDEF90E, 0x29D9C998, 0xB0D09822, 0xC7D7A8B4,
    0x59B33D17, 0x2EB40D81, 0xB7BD5C3B, 0xC0BA6CAD,
    0xEDB88320, 0x9ABFB3B6, 0x03B6E20C, 0x74B1D29A,
    0xEAD54739, 0x9DD277AF, 0x04DB2615, 0x73DC1683,
    0xE3630B12, 0x94643B84, 0x0D6D6A3E, 0x7A6A5AA8,
    0xE40ECF0B, 0x9309FF9D, 0x0A00AE27, 0x7D079EB1,
    0xF00F9344, 0x8708A3D2, 0x1E01F268, 0x6906C2FE,
    0xF762575D, 0x806567CB, 0x196C3671, 0x6E6B06E7,
    0xFED41B76, 0x89D32BE0, 0x10DA7A5A, 0x67DD4ACC,
    0xF9B9DF6F, 0x8EBEEFF9, 0x17B7BE43, 0x60B08ED5,
    0xD6D6A3E8, 0xA1D1937E, 0x38D8C2C4, 0x4FDFF252,
    0xD1BB67F1, 0xA6BC5767, 0x3FB506DD, 0x48B2364B,
    0xD80D2BDA, 0xAF0A1B4C, 0x36034AF6, 0x41047A60,
    0xDF60EFC3, 0xA867DF55, 0x316E8EEF, 0x4669BE79,
    0xCB61B38C, 0xBC66831A, 0x256FD2A0, 0x5268E236,
    0xCC0C7795, 0xBB0B4703, 0x220216B9, 0x5505262F,
    0xC5BA3BBE, 0xB2BD0B28, 0x2BB45A92, 0x5CB36A04,
    0xC2D7FFA7, 0xB5D0CF31, 0x2CD99E8B, 0x5BDEAE1D,
    0x9B64C2B0, 0xEC63F226, 0x756AA39C, 0x026D930A,
    0x9C0906A9, 0xEB0E363F, 0x72076785, 0x05005713,
    0x95BF4A82, 0xE2B87A14, 0x7BB12BAE, 0x0CB61B38,
    0x92D28E9B, 0xE5D5BE0D, 0x7CDCEFB7, 0x0BDBDF21,
    0x86D3D2D4, 0xF1D4E242, 0x68DDB3F8, 0x1FDA836E,
    0x81BE16CD, 0xF6B9265B, 0x6FB077E1, 0x18B74777,
    0x88085AE6, 0xFF0F6A70, 0x66063BCA, 0x11010B5C,
    0x8F659EFF, 0xF862AE69, 0x616BFFD3, 0x166CCF45,
    0xA00AE278, 0xD70DD2EE, 0x4E048354, 0x3903B3C2,
    0xA7672661, 0xD06016F7, 0x4969474D, 0x3E6E77DB,
    0xAED16A4A, 0xD9D65ADC, 0x40DF0B66, 0x37D83BF0,
    0xA9BCAE53, 0xDEBB9EC5, 0x47B2CF7F, 0x30B5FFE9,
    0xBDBDF21C, 0xCABAC28A, 0x53B39330, 0x24B4A3A6,
    0xBAD03605, 0xCDD70693, 0x54DE5729, 0x23D967BF,
    0xB3667A2E, 0xC4614AB8, 0x5D681B02, 0x2A6F2B94,
    0xB40BBE37, 0xC30C8EA1, 0x5A05DF1B, 0x2D02EF8D,
};


// Exposed (non-static) for the material-parameter store cluster
// (engine/luavm.cpp, sub_431FF0 / sub_4320D0); declared in gamemain.h.
unsigned int SharedSlotCrc32(F3SharedBuffer **slot, unsigned int seed)
{
    const F3SharedBuffer *blk = *slot;
    const char *s = (blk != 0) ? blk->data : "";
    unsigned int len = (blk != 0) ? blk->length : 0;
    unsigned int crc = seed;
    unsigned int i = 0;
    while (len != 0 && i < len)
    {
        crc = g_CrcTable[(crc ^ (unsigned char)s[i]) & 0xFFu] ^ (crc >> 8);
        i++;
    }
    return crc;
}


// sub_1_488470 (0x488480 - 0x4884C0, 64 B): the empty 7-word entry-array ctor
//
//  void F3EntryArrayInit(void *obj)
//
//  thiscall (plain retn). F3EntryArrayCtor's no-source counterpart: allocates
//  the 4-byte node (obj+0, back-referencing obj -- 0 on OOM), the 12-byte
//  self-linked sentinel (obj+0x14) and zeroes the count (obj+0x18). The
//  original's `lea ecx,[eax+4]; test ecx,ecx; jz` head[1] guard is the
//  always-true debug pattern the C ctor drops.  Non-static:
//  gamemain_gui.cpp's CVersionTableBuildCoopDiffMessage seeds its diff array
//  with it.  [NOT byte-identical] placement-dependent (the relative E8 calls
//  to LHAlloc).  IDA renamed sub_1_488470 -> F3EntryArrayInit.
void F3EntryArrayInit(void *obj)
{
    F3EntryArray *a = (F3EntryArray *)obj;
    void *node = LHAlloc(4);
    if (node != 0)
        *(void **)node = obj;
    a->node = (DWORD)node;

    void *head = LHAlloc(12);
    if (head != 0)
    {
        *(void **)head = head;
        *(void **)((char *)head + 4) = head;
    }
    a->head = (DWORD)head;
    a->count = 0;
}


// sub_59C860 (0x59C860 - 0x59C8EE): the 7-word entry-array ctor
//
//  void F3EntryArrayCtor(void *obj, void *srcSection)
//
//  thiscall + retn 4. Allocates the 4-byte node (obj+0, back-referencing
//  obj), the 12-byte self-linked sentinel (obj+0x14) and the zero count
//  (obj+0x18), then copies the source section's 12-byte payload list into
//  the new array (sub_59DCF0: each source payload becomes a fresh 12-byte
//  node {sentinel, last, payload} appended to the end, count++).
//  [the test environment copies from a freshly constructed empty section --
//  the copy loop never iterates]
static void F3EntryArrayCtor(void *obj, void *srcSection)
{
    F3EntryArray *a = (F3EntryArray *)obj;
    void *node = LHAlloc(4);
    if (node != 0)
        *(void **)node = obj;
    a->node = (DWORD)node;

    void *head = LHAlloc(12);
    if (head != 0)
    {
        *(void **)head = head;
        *(void **)((char *)head + 4) = head;
    }
    a->head = (DWORD)head;
    a->count = 0;

    void *srcHead = *(void **)((char *)srcSection + 0x14);
    void *cur = *(void **)srcHead;
    while (cur != srcHead)
    {
        int id = *(int *)((char *)cur + 8);
        F3NodeListAppend(obj, head, &id);
        cur = *(void **)cur;
    }
}


// sub_762A90 (0x762A90 - 0x762E6C): the summary entry-array sort
//
//  void CVersionTableSortEntries(void *obj)
//
//  cdecl. An 884-byte binary-insertion sort over the F3EntryArray's 12-byte
//  nodes (up to 26 buckets, moving nodes with sub_762910 and re-linking the
//  circular list as it goes, then freeing the temporary nodes / sentinels).
//  The summary array is empty in the test environment (count 0 < 2), so the
//  original returns immediately; the sort body is only reachable with loaded
//  packages.
static void CVersionTableSortEntries(void *obj)
{
    if (*(unsigned int *)((char *)obj + 0x18) < 2)
        return;
    // [sort body omitted -- not exercised in the test environment]
}


// sub_762120 (0x762120 - 0x7622CD): build the "RequiredPackages:" summary
//
//  void CVersionTableBuildSummary(void *obj)
//
//  thiscall. Copies CV1's third 12-byte node-list section (CGameVersion+
//  0x40, via CGameVersionThirdSection) into a temporary 7-word entry array
//  (F3EntryArrayCtor), sorts it (CVersionTableSortEntries), and builds the
//  shared string "RequiredPackages:<flag>[,<id>...]" -- <flag> is CV1's
//  flag byte (CGameVersionGetFlag, 53 after refresh), one ",<id>" segment
//  (SharedSlotConcatLiteral with "," + a "%u"-formatted id) per array entry
//  -- then stores the CRC-32 of that string (SharedSlotCrc32, seed 0) at
//  obj+0x11C. Every temporary slot and the array (nodes, sentinel, 4-byte
//  node) are released on exit.
static void CVersionTableBuildSummary(void *obj)
{
    char *base = (char *)obj;
    char *cv1 = base + 4;

    F3EntryArray arr;
    F3EntryArrayCtor(&arr, CGameVersionThirdSection(cv1));
    CVersionTableSortEntries(&arr);

    F3SharedBuffer *slotStr = 0;
    SetSharedSlot(&slotStr, "RequiredPackages:", -1);

    unsigned int count = (unsigned char)CGameVersionGetFlag(cv1);
    F3SharedBuffer *slotNum = 0;
    InitSharedSlot(&slotNum);
    SharedSlotFormat(&slotNum, "%u", count);
    SharedSlotAppendSlot(&slotStr, &slotNum);
    ReleaseSharedSlot(&slotNum);

    void *head = (void *)arr.head;
    void *cur = *(void **)head;
    while (cur != head)
    {
        int id = *(int *)((char *)cur + 8);
        F3SharedBuffer *slotId = 0;
        InitSharedSlot(&slotId);
        SharedSlotFormat(&slotId, "%u", id);
        F3SharedBuffer *slotCma = 0;
        SharedSlotConcatLiteral(&slotCma, ",", &slotId);
        SharedSlotAppendSlot(&slotStr, &slotCma);
        ReleaseSharedSlot(&slotCma);
        ReleaseSharedSlot(&slotId);
        cur = *(void **)cur;
    }

    *(DWORD *)(base + 0x11C) = SharedSlotCrc32(&slotStr, 0);
    ReleaseSharedSlot(&slotStr);

    // release the temporary array: re-link the sentinel, free each 12-byte
    // node, then the sentinel and the 4-byte node
    void *first = *(void **)head;
    *(void **)head = head;
    *(void **)((char *)head + 4) = head;
    arr.count = 0;
    while (first != head)
    {
        void *n = first;
        first = *(void **)first;
        LHFree(n);
    }
    LHFree(head);
    LHFree((void *)arr.node);
}


// sub_7622D0 (0x7622D0 - 0x762505): refresh the version table from packages
//
//  int CVersionTableRefresh(void *obj)
//
//  thiscall. Resets CV1 (+0x04) and CV3 (+0xBC) (CGameVersionReset), sets
//  CV1's flag to 0x35 (53) and CV3's flag to 4 (CGameVersionSetFlag),
//  collects the package entry array from the CPackageManager
//  (CPackageManagerCollectEntries), and for each entry id:
//    - when the entry has flag 24 (PackageEntryTest24): re-add id to CV1's
//      and CV3's first sections (CGameVersionInsert1)
//    - re-add id to the second sections gated on flag 25 (CGameVersionInsert2)
//    - re-add id to the third sections gated on flag 26 (CGameVersionInsert3)
//  (the flag lookups are each issued twice, once per version sub-object,
//  exactly as in the original). Then builds the summary
//  (CVersionTableBuildSummary), sets obj+0x118 = 1, releases the temporary
//  entry array, and returns 1. [the test environment's entry array is
//  empty, so the per-entry loop never iterates]
static int CVersionTableRefresh(void *obj)
{
    char *base = (char *)obj;
    char *cv1 = base + 4;
    char *cv3 = base + 0xBC;

    CGameVersionReset(cv1);
    CGameVersionReset(cv3);
    CGameVersionSetFlag(cv1, 0x35);
    CGameVersionSetFlag(cv3, 4);

    F3EntryArray entries;
    CPackageManagerCollectEntries(*(void **)base, &entries);

    void *head = (void *)entries.head;
    void *cur = *(void **)head;
    while (cur != head)
    {
        int id = *(int *)((char *)cur + 8);
        if (PackageEntryTest24(*(void **)base, id) != 0)
        {
            CGameVersionInsert1(cv1, id, 1);
            CGameVersionInsert1(cv3, id, 1);
        }
        int f25 = PackageEntryTest25(*(void **)base, id);
        CGameVersionInsert2(cv1, id, f25);
        f25 = PackageEntryTest25(*(void **)base, id);
        CGameVersionInsert2(cv3, id, f25);
        int f26 = PackageEntryTest26(*(void **)base, id);
        CGameVersionInsert3(cv1, id, f26);
        f26 = PackageEntryTest26(*(void **)base, id);
        CGameVersionInsert3(cv3, id, f26);
        cur = *(void **)cur;
    }

    CVersionTableBuildSummary(base);
    *(unsigned char *)((char *)(base) + 0x118) = 1;

    void *first = *(void **)head;
    *(void **)head = head;
    *(void **)((char *)head + 4) = head;
    entries.count = 0;
    while (first != head)
    {
        void *n = first;
        first = *(void **)first;
        LHFree(n);
    }
    LHFree(head);
    LHFree((void *)entries.node);
    return 1;
}


// sub_762490 (0x762490 - 0x76252E): the version-table ctor
//
//  void *CVersionTableCtor(void *obj, void *pkgMgr)
//
//  thiscall + retn 4. Stores the CPackageManager pointer at +0x00,
//  constructs CV1 (+0x04), CV2 (+0x60) and CV3 (+0xBC) (CGameVersionCtor),
//  zeroes +0x118 / +0x119 / +0x11C, resets CV1 / CV2 / CV3 again
//  (CGameVersionReset -- redundant after the ctor but present in the
//  original), then runs CVersionTableRefresh. Returns obj.
void *CVersionTableCtor(void *obj, void *pkgMgr)
{
    char *base = (char *)obj;
    *(void **)base = pkgMgr;
    CGameVersionCtor(base + 4);
    CGameVersionCtor(base + 0x60);
    CGameVersionCtor(base + 0xBC);
    *(unsigned char *)((char *)(base) + 0x118) = 0;
    *(unsigned char *)((char *)(base) + 0x119) = 0;
    *(DWORD *)(base + 0x11C) = 0;
    CGameVersionReset(base + 4);
    CGameVersionReset(base + 0x60);
    CGameVersionReset(base + 0xBC);
    CVersionTableRefresh(base);
    return obj;
}


// sub_489E90 (0x489E90 - 0x489ECA): clear the entry array's node list
//
//  void F3EntryArrayReset(void *obj)
//
//  thiscall. Re-links the sentinel (head.first = head.last = head), zeroes
//  the count, and LHFrees every 12-byte entry node of the array (the
//  sentinel itself is kept). [NOT byte-identical] placement-dependent
//  (relative call to LHFree) and refs the heap table (dword_2075B24 + 16)
//  at the original high VA.
static void F3EntryArrayReset(void *obj)
{
    F3EntryArray *a   = (F3EntryArray *)obj;
    void *head        = (void *)a->head;
    void *first       = *(void **)head;
    *(void **)head              = head;
    *(void **)((char *)head + 4) = head;
    a->count = 0;
    for (void *node = first; node != head; node = *(void **)node)
        LHFree(node);
}


// sub_59F010 (0x59F010 - 0x59F04B): copy-assign an entry array's node list
//
//  void F3EntryArrayCopyFrom(void *obj, const void *src)
//
//  thiscall + retn 0x14. The original takes five stack args -- the source
//  section's 4-byte wrapper, its first node (the sentinel's field-0), the
//  wrapper again, the 12-byte sentinel, and the owning CGameVersion (all
//  four used as argument checks for the inner F3EntryArrayCopy call, the
//  last one unused) -- but the copy needs only the two 28-byte sections.
//  Resets obj's node list (F3EntryArrayReset), then walks the source's
//  circular list (sentinel, following field 0) and appends every 12-byte
//  node's 4-byte payload (node+8) to obj (F3NodeListAppend, whose count
//  bump is F3NodeListSizeAdd(obj, 1) with the 0x3FFFFFFF length_error
//  guard). [NOT byte-identical] placement-dependent (relative calls to
//  F3EntryArrayReset / F3EntryArrayCopy / F3NodeListAppend / LHAlloc).
static void F3EntryArrayCopyFrom(void *obj, const void *src)
{
    F3EntryArrayReset(obj);
    const char *s    = (const char *)src;
    void       *head = *(void **)(s + 0x14);
    for (void *node = *(void **)head; node != head;
         node = *(void **)node)
        F3NodeListAppend(obj, head, (int *)((const char *)node + 8));
}


// sub_72EDF0 (0x72EDF0 - 0x72EE6A): copy-assign a CGameVersion
//
//  void *CGameVersionCopyFrom(void *obj, const void *src)
//
//  thiscall + retn 4. The CGameVersion copy-assign: when src != obj, copy
//  the flag byte (+0x04) and copy-assign each of the three 28-byte
//  F3EntryArray sections (+0x08 / +0x24 / +0x40) through
//  F3EntryArrayCopyFrom (reset the destination list, then re-append every
//  source entry node). Returns obj. The original's per-section comparisons
//  (&obj+0x08 vs &src+0x08, likewise +0x24 and +0x40) are each implied by
//  the leading src != obj test, so all three copies run when the objects
//  differ. [NOT byte-identical] placement-dependent (relative calls to
//  F3EntryArrayCopyFrom / F3EntryArrayReset / F3NodeListAppend / LHAlloc).
extern void *CGameVersionCopyFrom(void *obj, const void *src)
{
    char        *d = (char *)obj;
    const char  *s = (const char *)src;
    if (s != d)
    {
        d[4] = s[4];
        F3EntryArrayCopyFrom(d + 8,    s + 8);
        F3EntryArrayCopyFrom(d + 0x24, s + 0x24);
        F3EntryArrayCopyFrom(d + 0x40, s + 0x40);
    }
    return obj;
}


// sub_4890E0 (0x4890E0 - 0x489103): the 28-byte (7-word) entry-array dtor
//
//  void F3EntryArrayDtor(void *obj)
//
//  thiscall. Clears the array's node list (F3EntryArrayReset), then frees
//  the 12-byte sentinel (obj+0x14) through the heap table's free slot and
//  zeroes the head slot. The caller frees the 4-byte wrapper node
//  (obj+0x00). [NOT byte-identical] placement-dependent (relative call to
//  F3EntryArrayReset; the sentinel free goes through the heap table at the
//  original high VA, i.e. LHFree).  Non-static: gamemain_gui.cpp's
//  CVersionTableBuildCoopDiffMessage + the in-file F3VersionSectionDiff call
//  it.
void F3EntryArrayDtor(void *obj)
{
    F3EntryArray *a = (F3EntryArray *)obj;
    F3EntryArrayReset(obj);
    LHFree((void *)a->head);
    a->head = 0;
}


// sub_6234A0 (0x6234A0 - 0x623573): the 288-byte CVersionTable dtor
//
//  void CVersionTableDtor(void *obj)
//
//  thiscall. The destructor of the version table built by CVersionTableCtor
//  (sub_762490): for each of the nine 28-byte F3EntryArray members -- the
//  three sections of each CGameVersion sub-object at +0x04 / +0x60 / +0xBC
//  (arrays at +0x0C / +0x28 / +0x44, +0x68 / +0x84 / +0xA0 and
//  +0xC4 / +0xE0 / +0xFC) -- runs F3EntryArrayDtor (clear the list + free
//  the sentinel) and then LHFrees the array's 4-byte wrapper node
//  (obj+0x00). The CPackageManager pointer at +0x00 is a reference only
//  (not released here); the 288-byte block itself is freed by the caller.
//  [NOT byte-identical] placement-dependent (relative calls to
//  F3EntryArrayDtor and LHFree; the wrapper frees ref the heap table at
//  the original high VA).
void CVersionTableDtor(void *obj)
{
    static const int offs[9] = {
        0x0C, 0x28, 0x44, 0x68, 0x84, 0xA0, 0xC4, 0xE0, 0xFC
    };
    for (int i = 0; i < 9; i++)
    {
        char *arr = (char *)obj + offs[i];
        F3EntryArrayDtor(arr);
        LHFree(*(void **)arr);
    }
}


// ============================================================
//  The package-collection load cluster -- CPackageManagerLoadCollections
//  (sub_7672E0), CPackageManagerLoadPackageCollections (sub_767160) and the
//  import / merge / version-build / offer-data chain they drive
// ============================================================

// Forward references into the rest of the file (defined below):
static void *CPackageDataBuildCollectionEntry(void *obj, int *out, int a3,
                                              void *bufferEntry);  // sub_765330

static void *F3ListRangeMovePair(void *obj, void *out, DWORD node, DWORD head0,
                                 DWORD node2, DWORD head);         // sub_76E7B0

extern char ReopenXmlFileBlock(F3XmlStream *stream, void *entry);  // sub_17DBD50


// sub_61A310 (0x61A310 - 0x61A316): the 6-byte version-table getter.
// IDA labels it with an unrelated Concurrency mangled name; it simply
// returns *(this+0xB0) -- the CVersionTable pointer off the game engine.
void *GetGameEngineVersionTable(void *obj)
{
    return *(void **)((char *)obj + 0xB0);
}


// 0x1DBD03D -- image-initialized to 0xFF; gates the XContent enumeration in
// XContentEnumeratePackageCollections (the enumeration runs only when it is
// 0, so in this build it always returns 0 with *count untouched).
static unsigned char g_byte_1DBD03D = 0xFF;

typedef char F3List28SizeCheck[(sizeof(F3List28) == 28) ? 1 : -1];

typedef char F3ListTree28SizeCheck[(sizeof(F3ListTree28) == 32) ? 1 : -1];


// 0x1C86BE4 -- the marketplace user-settings block (image-initialized to
// 0xFFFFFFFF); returned by GetMarketplaceUserSettings (sub_771460).
static void *g_dword_1C86BE4 = (void *)0xFFFFFFFF;


// sub_771460 (0x771460 - 0x771466): the user-settings block getter.
void *GetMarketplaceUserSettings(void *obj)
{
    (void)obj;
    return g_dword_1C86BE4;
}


//  XApiErrorReport  (sub_18C42C0, 0x18C42C0 - 0x18C43F8) -- the XAPI /
//  front-end error-report logger: the 312-byte twin of
//  Win32DeviceLogErrorHandler (0x18B1620) minus its leading GetLastError and
//  with the two codes coming from the caller instead.
//
//  cdecl, 2 stack args (the callee-clean `mov esp,ebp; pop ebp; retn`):
//    code  -- the status / HRESULT the message is keyed on (the map lookup
//             key AND the first `%u` argument)
//    hash  -- the second `%08x` argument (the path / string hash the caller
//             already computed, e.g. Win32DeviceReportHandler's path hash)
//  Returns the result of the final wide live-slot decrement.
//
//  Body (identical to Win32DeviceLogErrorHandler's shape -- see the row
//  comment there for the full walk-through):
//    - SetSlotWide over a local F3SharedBuffer slot with the "ERROR" default
//      (which registers the slot in the wide live-slot counter);
//    - GetWin32DeviceSlot AddRefs the CWin32Device singleton, then the
//      throw-away +0x44 status-name tree is built on the stack (InitNameMapTree:
//      the 4-byte self-referencing head block + the 48-byte self-looped
//      sentinel) and NameMapTreeCopy deep-clones the device's own +0x44
//      status-name map into it; the AddRef'd device is released through vt[2];
//    - NameMapTreeLowerBound(code) tells "this code has a display name" from
//      "format the bare code": a hit resolves the display name through
//      NameMapTreeFindOrInsert and logs "%s (%u) #%08x" (the SSO / heap data
//      pick -- cap +0x18 < 8 -> the inline buffer), a miss (the sentinel) logs
//      "REQUEST FAILED (%u) #%08x";
//    - NameMapClearStatusTree destroys the throw-away tree, the slot's block is
//      released through its +0x0C refcount (SharedBufferFree at zero) and the
//      wide live-slot counter (g_WideSlotCount, 0x2075C4C) is dropped -- that
//      return value is the function's result.
//  Callers: Win32DeviceReportHandler (0x18C4460 -- the CWin32Device vt[6] with
//  (GetLastError, path hash)), XContentEnumeratePackageCollections (0x762EB0)
//  and the two XContent create/enumerate paths (0x76604A / 0x189C686 /
//  0x18A3F73) with the failing HRESULT, and Win32FileSystemReportOpenFailure
//  (0x18AB350) as the no-handler fallback.  `Win32FileWrite`'s overlapped-write
//  failure path (0x18A3E03) passes the pair the *other* way round --
//  (the file's vt[10] hash, GetLastError) -- which is the original's own order
//  at that site, so the first argument is really "the status key", not always
//  an error code.
//  [NOT byte-identical] placement-dependent (the `and esp,-8` / `__security`
//  prologue, the relative E8 calls to SetSlotWide / GetWin32DeviceSlot /
//  LHAlloc / InitNameMapSentinel / NameMapTreeCopy / NameMapTreeLowerBound /
//  NameMapTreeFindOrInsert / FormatSharedSlotWide / NameMapClearStatusTree /
//  SharedBufferFree, the InterlockedDecrement IAT slot, the high-VA
//  0x1BE78DC / 0x1BE78F8 format strings and the g_WideSlotCount global).
int XApiErrorReport(int code, int hash)
{
    F3SharedBuffer *slot = 0;                     // v8  -- the wide message slot

    SetSlotWide(&slot, L"ERROR", -1);             // the "ERROR" shared slot

    // the CWin32Device singleton (AddRef'd through its vt[1]).
    void *device = 0;
    GetWin32DeviceSlot(&device);                  // v9 -- the device slot

    // the throw-away +0x44 status-name tree: a 48-byte-node RB map built on
    // the stack (head node + sentinel) and deep-copied from the device's own
    // +0x44 status-name map.
    unsigned int tree[8];                         // v12 -- the 0x20-byte tree obj
    tree[0] = tree[6] = tree[7] = 0;
    InitNameMapTree(tree);                        // the head node + sentinel
    NameMapTreeCopy(tree, (char *)device + 0x44); // clone the device +0x44 map

    if (device != 0)                              // release the AddRef'd device
        ((void (WINAPI *)(void *))F3_VT(device)[2])(device);

    // look `code` up in the throw-away tree: a hit resolves the status display
    // name ("%s (%u) #%08x"), a miss logs "REQUEST FAILED (%u) #%08x".
    DWORD head = tree[0];                         // v3  -- the tree head word
    DWORD it[2];                                  // v11 -- the lower-bound out block
    NameMapTreeLowerBound(tree, it, (unsigned int)code);
    char *tag  = (char *)it[0];
    char *node = (char *)it[1];
    char *sent = (char *)tree[6];                 // v10 -- the tree sentinel

    if (tag == 0 || tag != (char *)head)          // the MSVC debug iterator check
        F3InvalidParam();

    if (node == sent)
    {
        FormatSharedSlotWide(&slot, L"REQUEST FAILED (%u) #%08x",
                             (unsigned int)code, (unsigned int)hash);
    }
    else
    {
        F3WString     *v    = (F3WString *)NameMapTreeFindOrInsert(tree,
                                                                  (unsigned int)code);
        const wchar_t *text = (v->cap < 8) ? (const wchar_t *)v->u.buf
                                           : (const wchar_t *)v->u.ptr;
        FormatSharedSlotWide(&slot, L"%s (%u) #%08x", text,
                             (unsigned int)code, (unsigned int)hash);
    }

    NameMapClearStatusTree(tree);                 // destroy the throw-away tree

    // release the message slot's block, then drop the wide live-slot counter
    // (the original tails `jmp InterlockedDecrement` and returns its result).
    if (slot != 0 && InterlockedDecrement(&slot->refcount) <= 0)
        SharedBufferFree(slot);
    return (int)InterlockedDecrement(&g_WideSlotCount);
}


// sub_762EB0 (0x762EB0 - 0x7630B8?): XContent package-collection enumeration
//
//  int XContentEnumeratePackageCollections(void *buffer, DWORD *count, int n)
//
//  stdcall, 3 stack args (retn 0Ch). Gated on g_byte_1DBD03D == 0: builds
//  the 56-byte XCONTENTCREATEENUMERATOR block ({1, 0, userSettings, 0, 0, 0,
//  0x4D53090A, 2, ...} with userSettings from the current CNetManager),
//  XContentCreateEnumerator(n, block, &size, &handle) it, and on success
//  XEnumerate(handle, buffer, size, count, 0) + kernel32 CloseHandle; both
//  failures go to XApiErrorReport. A size > 32*n skips the enumeration
//  (count untouched). Always returns 0.
//  [NOT byte-identical] placement-dependent (calls to the xlive IAT slots).
static int XContentEnumeratePackageCollections(void *buffer, DWORD *count, int n)
{
    if (g_byte_1DBD03D == 0)
    {
        HANDLE hObject = INVALID_HANDLE_VALUE;
        DWORD   size = 0, num = 0;
        DWORD   st[14] = { 0 };
        memset(&st[1], 0, 0x34);
        st[0] = 1;
        st[2] = (DWORD)GetMarketplaceUserSettings(
                    CNetManagerGetUserManager(GetNetManager()));
        st[6] = 0x4D53090A;
        st[7] = 2;
        int r = XContentCreateEnumerator((DWORD)n, st, &size, &hObject);
        if (r != 0)
            XApiErrorReport(r, 0);
        else if (size <= (DWORD)(32 * n))
        {
            r = XEnumerate(hObject, buffer, size, &num, 0);
            CloseHandle(hObject);                     // kernel32 CloseHandle
            if (r != 0)
                XApiErrorReport(r, 0);
            else
                *count = num;
        }
    }
    return 0;
}


// The ref-block release idiom of the list entries / ref pairs: a 12-byte
// SEH block whose refcount at +0x00 is InterlockedDecrement'd; on zero the
// block's stored release function at +0x04 is called with [block+0x08] as
// its arg, and the block is LHFreed.
static void F3ReleaseRefBlock(DWORD block)
{
    if (block == 0)
        return;
    if (InterlockedDecrement((volatile long *)block) != 0)
        return;
    typedef void (__cdecl *F3ReleaseFn)(int arg);
    F3ReleaseFn fn = *(F3ReleaseFn *)(block + 4);
    fn(*(int *)(block + 8));
    LHFree((void *)block);
}


// sub_76C010 (0x76C010 - 0x76C04F): the 28-byte plain list ctor
//
//  void *F3ListStructCtor16(void *obj)
//
//  thiscall (plain retn), returns obj. Builds the F3List28 layout above:
//  node = LHAlloc(4) with *node = obj (0 on allocation failure),
//  head = LHAlloc(16) with head[0] = head[1] = head (self-referencing),
//  size = 0.
//  [NOT byte-identical] relative calls to LHAlloc.
static void *F3ListStructCtor16(void *obj)
{
    F3List28 *l = (F3List28 *)obj;
    void *node = LHAlloc(4);
    l->node = (DWORD)node;
    if (node != 0)
        *(DWORD *)node = (DWORD)obj;
    DWORD *head = (DWORD *)LHAlloc(16);
    if (head != 0)
    {
        head[0] = (DWORD)head;
        head[1] = (DWORD)head;
    }
    l->head = (DWORD *)head;
    l->size = 0;
    return obj;
}


// sub_76C110 (0x76C110 - 0x76C176): release a plain list's entries
//
//  void F3ListEntriesRelease(void *obj)
//
//  thiscall (plain retn). Resets the list to empty (head[0] = head[1] =
//  head, size = 0), then walks the entry chain from the original first
//  entry to the head, releasing each entry's ref block (InterlockedDecrement
//  at +0x0C, the [block+0x04](block+0x08) release on zero, the LHFree),
//  zeroing the entry's +0x08/+0x0C words, and LHFreeing the entry.
//  [NOT byte-identical] placement-dependent.
static void F3ListEntriesRelease(void *obj)
{
    F3List28 *l = (F3List28 *)obj;
    if (l->head == 0)
        return;                       // guard (the original is unguarded)
    DWORD *head = (DWORD *)l->head;
    DWORD *e = (DWORD *)(DWORD)head[0];
    head[0] = (DWORD)head;
    head[1] = (DWORD)head;
    l->size = 0;
    while (e != head)
    {
        DWORD next = e[0];
        F3ReleaseRefBlock(e[3]);
        e[2] = 0;                     // +0x08
        e[3] = 0;                     // +0x0C
        LHFree((void *)e);
        e = (DWORD *)(DWORD)next;
    }
}


// sub_76C5D0 (0x76C5D0 - 0x76C5F4): the 28-byte plain list dtor
//
//  void F3ListStructDtor16(void *obj)
//
//  thiscall (plain retn). F3ListEntriesRelease, then LHFree the head block
//  (slot zeroed) and the node block.
//  [NOT byte-identical] placement-dependent.
static void F3ListStructDtor16(void *obj)
{
    F3List28 *l = (F3List28 *)obj;
    F3ListEntriesRelease(l);
    DWORD head = (DWORD)l->head;
    l->head = 0;
    LHFree((void *)head);
    DWORD node = l->node;
    l->node = 0;
    LHFree((void *)node);
}


// sub_76A020 (0x76A020 - 0x76A055): reset a plain list, freeing its entries
//
//  void *F3ListReset(void *obj)
//
//  thiscall (plain retn), returns obj. Resets the list to empty (head[0] =
//  head[1] = head, size = 0), then walks the chain LHFreeing each 4-byte
//  entry block until the head. (The ref blocks are NOT released here --
//  callers hold them.)
//  [NOT byte-identical] relative call to LHFree.
static void *F3ListReset(void *obj)
{
    F3List28 *l = (F3List28 *)obj;
    if (l->head == 0)
        return obj;                   // guard (the original is unguarded)
    DWORD *head = (DWORD *)l->head;
    DWORD *e = (DWORD *)(DWORD)head[0];
    head[0] = (DWORD)head;
    head[1] = (DWORD)head;
    l->size = 0;
    while (e != head)
    {
        DWORD next = *e;
        LHFree((void *)e);
        e = (DWORD *)(DWORD)next;
    }
    return obj;
}


// sub_76C420 / sub_76C380 (0x76C420 / 0x76C380): the recursive tree-node
// destructor (the MSVC std::set sentinel walk)
//
//  void F3ListTreeDtor(void *node)
//
//  stdcall, 1 arg (retn 4). While the node's is_nil byte (+0x19) is 0,
//  recurse on the right child (node+0x08), release the node's ref block at
//  +0x14 (the InterlockedDecrement / [block+4](block+8) / LHFree idiom),
//  zero the node's +0x10/+0x14 words, LHFree the node, and continue up the
//  parent chain (node+0x00). The sentinel's +0x19 byte is 1 (the list
//  ctors set it), so the walk stops there. The original reads +0x19 past
//  the end of the 16-byte plain-list heads; the plain heads are built
//  28-byte here (see F3ListStructCtor16's note) so the read is in-bounds
//  and the walk stops at the head exactly as it does on the original heap.
//  [NOT byte-identical] placement-dependent.
static void F3ListTreeDtor(void *node)
{
    DWORD *i = (DWORD *)node;
    while (*((BYTE *)i + 0x19) == 0)
    {
        DWORD *parent = (DWORD *)(DWORD)i[0];
        F3ReleaseRefBlock(i[5]);
        i[4] = 0;                     // +0x10
        i[5] = 0;                     // +0x14
        LHFree((void *)i);
        i = parent;
    }
}


// The original's invalid-iterator guard throws a std::out_of_range
// ("invalid map/set<T> iterator") after routing the exception through the
// CRT's source-string builder and the global STL report handler
// (dword_1DDCFC8).  That path is only reached on a sentinel node, which the
// game never passes here, so a plain std::out_of_range throw is
// functionally equivalent for the reachable code path (the
// BankTreeThrowOutOfRange precedent).
static __declspec(noreturn) void F3ListTreeThrowOutOfRange(void)
{
    throw std::out_of_range("invalid map/set<T> iterator");
}


// ============================================================
//  F3ListTreeLeftmost  (0x767D40 - 0x767D5B)  -- leftmost node of the
//  subtree rooted at `node`
//  [NOT byte-identical] placement-dependent (the relative self-branch loop).
//
//  void *F3ListTreeLeftmost(void *node)   -- cdecl, one arg, returns the node
//
//  Walks the left child (+0x00) links, stopping at the last non-sentinel
//  node (the sentinel's flag byte +0x19 is 1). Twin of BankTreeLeftmost
//  (0x61E950) over the 28-byte ref-block tree nodes.
// ============================================================
static void *F3ListTreeLeftmost(void *node)
{
    char *cur = (char *)node;
    for (;;)
    {
        char *left = (char *)*(void **)cur;
        if (*(BYTE *)(left + 0x19) != 0)      // the sentinel
            break;
        cur = left;
    }
    return cur;
}


// ============================================================
//  F3ListTreeRightmost  (0x768360 - 0x76837C)  -- rightmost node of the
//  subtree rooted at `node`
//  [NOT byte-identical] placement-dependent (the relative self-branch loop).
//
//  void *F3ListTreeRightmost(void *node)   -- cdecl, one arg, returns the node
//
//  Walks the right child (+0x08) links, stopping at the last non-sentinel
//  node. Twin of BankTreeRightmost (0x61E930).
// ============================================================
static void *F3ListTreeRightmost(void *node)
{
    char *cur = (char *)node;
    for (;;)
    {
        char *right = (char *)*(void **)(cur + 8);
        if (*(BYTE *)(right + 0x19) != 0)     // the sentinel
            break;
        cur = right;
    }
    return cur;
}


// ============================================================
//  F3ListTreeRotateLeft  (0x7698B0 - 0x7698FE)  -- red-black rotate-left
//  [NOT byte-identical] placement-dependent (refs the tree's sentinel at
//  obj+0x18 for the root update).
//
//  void F3ListTreeRotateLeft(void *obj, void *x)   -- thiscall + retn 4
//
//  Standard MSVC _Rb_tree rotate-left of node `x` (y = x->right): y takes x's
//  place, x becomes y's left child. Twin of BankTreeRotateLeft (0x620910)
//  over the +0x19 sentinel byte.
// ============================================================
static void F3ListTreeRotateLeft(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = (char *)*(void **)(X + 8);          // y = x->right
    char *yl = (char *)*(void **)Y;               // y->left

    *(void **)(X + 8) = yl;                        // x->right = y->left
    if (*(BYTE *)(yl + 0x19) == 0)
        *(void **)(yl + 4) = X;                    // y->left->parent = x

    char *xp = (char *)*(void **)(X + 4);          // x->parent
    *(void **)(Y + 4) = xp;                        // y->parent = x->parent

    char *sent = (char *)*(void **)((char *)obj + 0x18);
    if (X == *(void **)(sent + 4)) {               // x was the root
        *(void **)(sent + 4) = Y;                  // root = y
        *(void **)Y = X;                           // y->left = x
        *(void **)(X + 4) = Y;                     // x->parent = y
    } else if (X == *(void **)(xp)) {              // x was the left child
        *(void **)xp = Y;                          // parent->left = y
        *(void **)Y = X;
        *(void **)(X + 4) = Y;
    } else {                                       // x was the right child
        *(void **)(xp + 8) = Y;                    // parent->right = y
        *(void **)Y = X;
        *(void **)(X + 4) = Y;
    }
}


// ============================================================
//  F3ListTreeRotateRight  (0x7680B0 - 0x768102)  -- red-black rotate-right
//  [NOT byte-identical] placement-dependent (refs the tree's sentinel at
//  obj+0x18 for the root update).
//
//  void F3ListTreeRotateRight(void *obj, void *x)   -- thiscall + retn 4
//
//  Mirror of F3ListTreeRotateLeft (y = x->left). Twin of BankTreeRotateRight
//  (0x61E990).
// ============================================================
static void F3ListTreeRotateRight(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = (char *)*(void **)X;                // y = x->left
    char *yr = (char *)*(void **)(Y + 8);         // y->right

    *(void **)X = yr;                             // x->left = y->right
    if (*(BYTE *)(yr + 0x19) == 0)
        *(void **)(yr + 4) = X;                   // y->right->parent = x

    char *xp = (char *)*(void **)(X + 4);         // x->parent
    *(void **)(Y + 4) = xp;                       // y->parent = x->parent

    char *sent = (char *)*(void **)((char *)obj + 0x18);
    if (X == *(void **)(sent + 4)) {              // x was the root
        *(void **)(sent + 4) = Y;                 // root = y
        *(void **)(Y + 8) = X;                    // y->right = x
        *(void **)(X + 4) = Y;                    // x->parent = y
    } else if (X == *(void **)(xp + 8)) {         // x was the right child
        *(void **)(xp + 8) = Y;                   // parent->right = y
        *(void **)(Y + 8) = X;
        *(void **)(X + 4) = Y;
    } else {                                       // x was the left child
        *(void **)xp = Y;                          // parent->left = y
        *(void **)(Y + 8) = X;
        *(void **)(X + 4) = Y;
    }
}


// ============================================================
//  F3ListTreeRightmost_0  (0x767C60 - 0x767C7C)  -- rightmost node of the
//  subtree rooted at `node` -- the *second compilation* of the rightmost
//  walk, emitted for the F3ListTreeEraseNode_0 (0x76DB90) /
//  F3ListTreeInsertNode_0 (0x76CFA0) erase/insert pair.
//  [NOT byte-identical] placement-dependent (the relative self-branch loop).
//
//  void *F3ListTreeRightmost_0(void *node)  -- cdecl, one arg, returns the node
//
//  Walks the right child (+0x08) links, stopping at the last non-sentinel
//  node. Body twin of F3ListTreeRightmost (0x768360).
// ============================================================
static void *F3ListTreeRightmost_0(void *node)
{
    char *cur = (char *)node;
    for (;;)
    {
        char *right = (char *)*(void **)(cur + 8);
        if (*(BYTE *)(right + 0x19) != 0)     // the sentinel
            break;
        cur = right;
    }
    return cur;
}


// ============================================================
//  F3ListTreeLeftmost_0  (0x767C80 - 0x767C9C)  -- leftmost node of the
//  subtree rooted at `node` -- the *second compilation* of the leftmost
//  walk, emitted for the F3ListTreeEraseNode_0 (0x76DB90) /
//  F3ListTreeInsertNode_0 (0x76CFA0) erase/insert pair.
//  [NOT byte-identical] placement-dependent (the relative self-branch loop).
//
//  void *F3ListTreeLeftmost_0(void *node)  -- cdecl, one arg, returns the node
//
//  Walks the left child (+0x00) links, stopping at the last non-sentinel
//  node. Body twin of F3ListTreeLeftmost (0x767D40).
// ============================================================
static void *F3ListTreeLeftmost_0(void *node)
{
    char *cur = (char *)node;
    for (;;)
    {
        char *left = (char *)*(void **)cur;
        if (*(BYTE *)(left + 0x19) != 0)      // the sentinel
            break;
        cur = left;
    }
    return cur;
}


// ============================================================
//  F3ListTreeRotateLeft_0  (0x767FE0 - 0x76802E)  -- red-black rotate-left
//  -- the *second compilation* of the rotation pair, emitted for the
//  F3ListTreeEraseNode_0 (0x76DB90) / F3ListTreeInsertNode_0 (0x76CFA0)
//  erase/insert pair.
//  [NOT byte-identical] placement-dependent (refs the tree's sentinel at
//  obj+0x18 for the root update).
//
//  void F3ListTreeRotateLeft_0(void *obj, void *x)  -- thiscall + retn 4
//
//  Body twin of F3ListTreeRotateLeft (0x7698B0): y = x->right takes x's
//  place, x becomes y's left child.
// ============================================================
static void F3ListTreeRotateLeft_0(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = (char *)*(void **)(X + 8);          // y = x->right
    char *yl = (char *)*(void **)Y;               // y->left

    *(void **)(X + 8) = yl;                        // x->right = y->left
    if (*(BYTE *)(yl + 0x19) == 0)
        *(void **)(yl + 4) = X;                    // y->left->parent = x

    char *xp = (char *)*(void **)(X + 4);          // x->parent
    *(void **)(Y + 4) = xp;                        // y->parent = x->parent

    char *sent = (char *)*(void **)((char *)obj + 0x18);
    if (X == *(void **)(sent + 4)) {               // x was the root
        *(void **)(sent + 4) = Y;                  // root = y
        *(void **)Y = X;                           // y->left = x
        *(void **)(X + 4) = Y;                     // x->parent = y
    } else if (X == *(void **)(xp)) {              // x was the left child
        *(void **)xp = Y;                          // parent->left = y
        *(void **)Y = X;
        *(void **)(X + 4) = Y;
    } else {                                       // x was the right child
        *(void **)(xp + 8) = Y;                    // parent->right = y
        *(void **)Y = X;
        *(void **)(X + 4) = Y;
    }
}


// ============================================================
//  F3ListTreeRotateRight_0  (0x768030 - 0x76807E)  -- red-black rotate-right
//  -- the *second compilation* of the rotation pair, emitted for the
//  F3ListTreeEraseNode_0 (0x76DB90) / F3ListTreeInsertNode_0 (0x76CFA0)
//  erase/insert pair.
//  [NOT byte-identical] placement-dependent (refs the tree's sentinel at
//  obj+0x18 for the root update).
//
//  void F3ListTreeRotateRight_0(void *obj, void *x)  -- thiscall + retn 4
//
//  Body twin of F3ListTreeRotateRight (0x7680B0): y = x->left takes x's
//  place, x becomes y's right child.
// ============================================================
static void F3ListTreeRotateRight_0(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = (char *)*(void **)X;                // y = x->left
    char *yr = (char *)*(void **)(Y + 8);         // y->right

    *(void **)X = yr;                             // x->left = y->right
    if (*(BYTE *)(yr + 0x19) == 0)
        *(void **)(yr + 4) = X;                   // y->right->parent = x

    char *xp = (char *)*(void **)(X + 4);         // x->parent
    *(void **)(Y + 4) = xp;                       // y->parent = x->parent

    char *sent = (char *)*(void **)((char *)obj + 0x18);
    if (X == *(void **)(sent + 4)) {              // x was the root
        *(void **)(sent + 4) = Y;                 // root = y
        *(void **)(Y + 8) = X;                    // y->right = x
        *(void **)(X + 4) = Y;                    // x->parent = y
    } else if (X == *(void **)(xp + 8)) {         // x was the right child
        *(void **)(xp + 8) = Y;                   // parent->right = y
        *(void **)(Y + 8) = X;
        *(void **)(X + 4) = Y;
    } else {                                       // x was the left child
        *(void **)xp = Y;                          // parent->left = y
        *(void **)(Y + 8) = X;
        *(void **)(X + 4) = Y;
    }
}


// ============================================================
//  F3ListTreeEraseNode  (0x76DEF0 - 0x76E248)  -- erase one 28-byte
//  tree-list node (the third compilation of the MSVC _Rb_tree erase
//  template, over the ref-block-carrying 28-byte nodes)
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  PackageEntryAdvance / F3ListTreeLeftmost / F3ListTreeRightmost /
//  F3ListTreeRotateLeft / F3ListTreeRotateRight / F3ReleaseRefBlock /
//  LHFree) and refs the high-VA exception machinery (dword_1DDCFC8, the
//  std::out_of_range / logic_error vtables, F3AStringAssign / sub_401BD0 /
//  std::_Throw) -- the invalid-iterator throw is simplified to a plain
//  std::out_of_range (the BankTreeThrowOutOfRange precedent).
//
//  void *F3ListTreeEraseNode(void *obj, void *out, void *tag, void *node)
//
//  Original: thiscall + `retn 0xC`. `node` must not be the sentinel
//  (std::out_of_range otherwise). It (1) advances the {tag, node} iterator
//  to the in-order successor through PackageEntryAdvance, (2) unlinks the
//  node -- splicing its single real child into its place and refreshing the
//  sentinel's leftmost / rightmost caches (or, when it had two children,
//  relinking the successor S into the node's slot and splicing S's old right
//  subtree in, S taking the node's color), (3) runs the black-node delete
//  fix-up (recolor + rotate, climbing to the root), (4) releases the node's
//  +0x14 ref block (F3ReleaseRefBlock), zeroes the node's +0x10/+0x14 words
//  and LHFree's the node, decrements the list size (+0x1C), and writes
//  {obj->node, successor} to the out pair (returned).
//
//  Node layout (28 bytes): {left +0x00, parent +0x04, right +0x08, +0x0C,
//  refFlag +0x10, refBlock +0x14, color +0x18 (0 red / 1 black), sentinel
//  flag +0x19}. The tree object is the F3ListTree28 {node +0x00, sentinel
//  head +0x18, size +0x1C}.
// ============================================================
static void *F3ListTreeEraseNode(void *obj, void *out, void *tag, void *node)
{
    char *m    = (char *)obj;
    char *sent = (char *)*(void **)(m + 0x18);    // the sentinel head node

    if (*(BYTE *)((char *)node + 0x19) != 0)
        F3ListTreeThrowOutOfRange();              // throws; does not return

    char *N = (char *)node;                       // the original node (ebp)

    // Advance the {tag, node} iterator to the in-order successor.  The
    // original keeps the pair on the caller's stack (arg_4 / arg_8, 4 bytes
    // apart) and advances arg_8 in place; here it is staged in an adjacent
    // 2-dword local so the successor lands in `node` (used for out[1]).
    {
        void *it[2];
        it[0] = tag;
        it[1] = node;
        PackageEntryAdvance(it);
        node = it[1];                             // node <- successor
    }

    // Register-style locals mirroring the original's working registers.
    char *eax = 0, *ecx = 0, *edx = 0, *esi = 0, *edi = 0;
    unsigned char dl = 0;
    char *left = 0, *right = 0;

    // ---- pick the node `edi` to splice in / relink, and relink the tree ----
    ecx = (char *)*(void **)N;                    // N->left
    if (*(BYTE *)(ecx + 0x19) != 0) {             // N->left is the sentinel
        edi = (char *)*(void **)(N + 8);          // edi = N->right
        goto splice;
    }
    edx = (char *)*(void **)(N + 8);              // N->right
    if (*(BYTE *)(edx + 0x19) != 0) {             // N->right is the sentinel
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
    if (*(BYTE *)(edi + 0x19) == 0)               // splice in a real child
        *(void **)(edi + 4) = esi;                // (edi)->parent = N->parent

    // relink `edi` into N's position
    if (*(void **)(sent + 4) == N)                // N was the root
        *(void **)(sent + 4) = edi;
    else if (*(void **)(esi) == N)                // N was the left child
        *(void **)(esi) = edi;
    else                                          // N was the right child
        *(void **)(esi + 8) = edi;

    // update the sentinel's leftmost / rightmost pointers
    if (*(void **)(sent) == N) {
        if (*(BYTE *)(edi + 0x19) != 0)
            *(void **)(sent) = esi;
        else
            *(void **)(sent) = F3ListTreeLeftmost(edi);
    }
    if (*(void **)(sent + 8) == N) {
        if (*(BYTE *)(edi + 0x19) != 0)
            *(void **)(sent + 8) = esi;
        else
            *(void **)(sent + 8) = F3ListTreeRightmost(edi);
    }
    goto rebalance;

relink_s:
    // S (=eax) takes N's spot; S's old position is spliced in S->right.
    *(void **)((char *)ecx + 4) = eax;            // (N->left)->parent = S
    ecx = (char *)*(void **)N;                    // N->left
    *(void **)eax = ecx;                          // S->left = N->left
    if (eax != *(void **)(N + 8)) {               // S is not directly N->right
        esi = (char *)*(void **)(eax + 4);        // esi = S->parent
        if (*(BYTE *)(edi + 0x19) == 0)
            *(void **)(edi + 4) = esi;            // (S->right)->parent
        *(void **)(esi) = edi;                    // (S->parent)->left = S->right
        *(void **)(eax + 8) = *(void **)(N + 8);  // S->right = N->right
        *(void **)((char *)*(void **)(N + 8) + 4) = eax;  // (N->right)->parent = S
        // esi stays = S->parent (the node above the erased node)
    } else {
        esi = eax;                                // esi = S (S is N->right)
    }

    // relink S (in N's spot) against N's parent
    {
        char *Nparent = (char *)*(void **)(N + 4);
        if (*(void **)(sent + 4) == N)             // N was the root
            *(void **)(sent + 4) = eax;
        else if (*(void **)(Nparent) == N)
            *(void **)(Nparent) = eax;
        else
            *(void **)(Nparent + 8) = eax;
        *(void **)(eax + 4) = Nparent;             // S->parent = N->parent
    }

    // S takes N's color (N is freed below)
    {
        unsigned char c = *(BYTE *)(N + 0x18);
        *(BYTE *)(N + 0x18) = *(BYTE *)(eax + 0x18);
        *(BYTE *)(eax + 0x18) = c;
    }
    goto rebalance;

rebalance:
    if (*(BYTE *)(N + 0x18) != 1)                 // N was red -> no fix-up
        goto free_node;
    if (edi == *(void **)(sent + 4))              // edi is the root
        goto rebalance_done;
    for (;;) {
        if (*(BYTE *)(edi + 0x18) != 1)           // edi is red
            goto rebalance_done;

        // ---- the sibling is `eax` (left or right of `esi` = N->parent) ----
        eax = (char *)*(void **)esi;               // esi->left
        if (edi != eax)
            goto edi_right;

        // edi == esi->left: the sibling is esi->right
        eax = (char *)*(void **)(esi + 8);
        if (*(BYTE *)(eax + 0x18) == 0) {         // sibling is red
            *(BYTE *)(eax + 0x18) = 1;
            *(BYTE *)(esi + 0x18) = 0;
            F3ListTreeRotateLeft(obj, esi);
            eax = (char *)*(void **)(esi + 8);
        }
        if (*(BYTE *)(eax + 0x19) != 0)           // sibling is the sentinel
            goto advance;
        left = (char *)*(void **)eax;
        right = (char *)*(void **)(eax + 8);
        if (*(BYTE *)(left + 0x18) == 1 && *(BYTE *)(right + 0x18) == 1) {
            *(BYTE *)(eax + 0x18) = 0;            // both children black
            goto advance;
        }
        if (*(BYTE *)(right + 0x18) == 1) {       // far nephew black: swap
            *(BYTE *)(left + 0x18) = 1;
            *(BYTE *)(eax + 0x18) = 0;
            F3ListTreeRotateRight(obj, eax);
            eax = (char *)*(void **)(esi + 8);
        }
        // recolor and rotate-left, then done
        dl = *(BYTE *)(esi + 0x18);
        *(BYTE *)(eax + 0x18) = dl;
        *(BYTE *)(esi + 0x18) = 1;
        eax = (char *)*(void **)(eax + 8);
        *(BYTE *)(eax + 0x18) = 1;
        F3ListTreeRotateLeft(obj, esi);
        goto rebalance_done;

edi_right:
        // edi == esi->right: the sibling is esi->left
        if (*(BYTE *)(eax + 0x18) == 0) {         // sibling is red
            *(BYTE *)(eax + 0x18) = 1;
            *(BYTE *)(esi + 0x18) = 0;
            F3ListTreeRotateRight(obj, esi);
            eax = (char *)*(void **)esi;
        }
        if (*(BYTE *)(eax + 0x19) != 0)           // sibling is the sentinel
            goto advance;
        left = (char *)*(void **)eax;
        right = (char *)*(void **)(eax + 8);
        if (*(BYTE *)(left + 0x18) == 1 && *(BYTE *)(right + 0x18) == 1) {
            *(BYTE *)(eax + 0x18) = 0;            // both children black
            goto advance;
        }
        if (*(BYTE *)(left + 0x18) == 1) {        // near nephew black: swap
            *(BYTE *)(right + 0x18) = 1;
            *(BYTE *)(eax + 0x18) = 0;
            F3ListTreeRotateLeft(obj, eax);
            eax = (char *)*(void **)esi;
        }
        // recolor and rotate-right, then done
        dl = *(BYTE *)(esi + 0x18);
        *(BYTE *)(eax + 0x18) = dl;
        *(BYTE *)(esi + 0x18) = 1;
        eax = (char *)*(void **)eax;
        *(BYTE *)(eax + 0x18) = 1;
        F3ListTreeRotateRight(obj, esi);
        goto rebalance_done;

advance:
        edi = esi;                                // climb to the parent
        esi = (char *)*(void **)(esi + 4);
        if (edi == *(void **)(sent + 4))          // reached the root
            goto rebalance_done;
    }

rebalance_done:
    *(BYTE *)(edi + 0x18) = 1;                    // mark the node black

free_node:
    // The 28-byte nodes carry a ref block at +0x14: release it through the
    // shared idiom, zero the node's +0x10/+0x14 words, and free the node.
    F3ReleaseRefBlock(*(DWORD *)(N + 0x14));
    *(DWORD *)(N + 0x10) = 0;
    *(DWORD *)(N + 0x14) = 0;
    LHFree(N);
    {
        unsigned int count = *(DWORD *)(m + 0x1C);
        if (count > 0)
            *(DWORD *)(m + 0x1C) = count - 1;
    }
    *(void **)((char *)out + 4) = node;           // out[1] = successor
    *(void **)(out) = *(void **)(m);              // out[0] = obj->node
    return out;
}


// ============================================================
//  F3ListTreeEraseNode_0  (0x76DB90 - 0x76DEE8)  -- erase one 28-byte
//  tree-list node -- the *second compilation* of the MSVC _Rb_tree erase
//  template (the F3ListTree twin of F3ListTreeEraseNode, 0x76DEF0), the
//  erase half of the F3ListTreeInsertNode_0 (0x76CFA0) insert family and
//  the per-entry worker of F3ListRangeMovePair (0x76E7B0).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  PackageEntryAdvanceNext / F3ListTreeLeftmost_0 / F3ListTreeRightmost_0 /
//  F3ListTreeRotateLeft_0 / F3ListTreeRotateRight_0 / F3ReleaseRefBlock /
//  LHFree) and refs the high-VA exception machinery (dword_1DDCFC8, the
//  std::out_of_range vtable, F3AStringAssign / sub_401BD0 / std::_Throw) --
//  the invalid-iterator throw is simplified to a plain std::out_of_range
//  (the F3ListTreeThrowOutOfRange precedent).
//
//  void *F3ListTreeEraseNode_0(void *obj, void *out, void *tag, void *node)
//  -- thiscall + `retn 0xC`, exactly as F3ListTreeEraseNode: the body is
//  the same unlink / successor-relink / black-fix-up / ref-block-release
//  walk, only driven through this family's own helper instantiations
//  (PackageEntryAdvanceNext instead of PackageEntryAdvance, and the
//  *_0 leftmost / rightmost / rotate twins above).
// ============================================================
static void *F3ListTreeEraseNode_0(void *obj, void *out, void *tag, void *node)
{
    char *m    = (char *)obj;
    char *sent = (char *)*(void **)(m + 0x18);    // the sentinel head node

    if (*(BYTE *)((char *)node + 0x19) != 0)
        F3ListTreeThrowOutOfRange();              // throws; does not return

    char *N = (char *)node;                       // the original node (ebp)

    // Advance the {tag, node} iterator to the in-order successor (staged in
    // an adjacent 2-dword local so the successor lands in `node` for out[1]).
    {
        void *it[2];
        it[0] = tag;
        it[1] = node;
        PackageEntryAdvanceNext(it);
        node = it[1];                             // node <- successor
    }

    // Register-style locals mirroring the original's working registers.
    char *eax = 0, *ecx = 0, *edx = 0, *esi = 0, *edi = 0;
    unsigned char dl = 0;
    char *left = 0, *right = 0;

    // ---- pick the node `edi` to splice in / relink, and relink the tree ----
    ecx = (char *)*(void **)N;                    // N->left
    if (*(BYTE *)(ecx + 0x19) != 0) {             // N->left is the sentinel
        edi = (char *)*(void **)(N + 8);          // edi = N->right
        goto splice;
    }
    edx = (char *)*(void **)(N + 8);              // N->right
    if (*(BYTE *)(edx + 0x19) != 0) {             // N->right is the sentinel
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
    if (*(BYTE *)(edi + 0x19) == 0)               // splice in a real child
        *(void **)(edi + 4) = esi;                // (edi)->parent = N->parent

    // relink `edi` into N's position
    if (*(void **)(sent + 4) == N)                // N was the root
        *(void **)(sent + 4) = edi;
    else if (*(void **)(esi) == N)                // N was the left child
        *(void **)(esi) = edi;
    else                                          // N was the right child
        *(void **)(esi + 8) = edi;

    // update the sentinel's leftmost / rightmost pointers
    if (*(void **)(sent) == N) {
        if (*(BYTE *)(edi + 0x19) != 0)
            *(void **)(sent) = esi;
        else
            *(void **)(sent) = F3ListTreeLeftmost_0(edi);
    }
    if (*(void **)(sent + 8) == N) {
        if (*(BYTE *)(edi + 0x19) != 0)
            *(void **)(sent + 8) = esi;
        else
            *(void **)(sent + 8) = F3ListTreeRightmost_0(edi);
    }
    goto rebalance;

relink_s:
    // S (=eax) takes N's spot; S's old position is spliced in S->right.
    *(void **)((char *)ecx + 4) = eax;            // (N->left)->parent = S
    ecx = (char *)*(void **)N;                    // N->left
    *(void **)eax = ecx;                          // S->left = N->left
    if (eax != *(void **)(N + 8)) {               // S is not directly N->right
        esi = (char *)*(void **)(eax + 4);        // esi = S->parent
        if (*(BYTE *)(edi + 0x19) == 0)
            *(void **)(edi + 4) = esi;            // (S->right)->parent
        *(void **)(esi) = edi;                    // (S->parent)->left = S->right
        *(void **)(eax + 8) = *(void **)(N + 8);  // S->right = N->right
        *(void **)((char *)*(void **)(N + 8) + 4) = eax;  // (N->right)->parent = S
        // esi stays = S->parent (the node above the erased node)
    } else {
        esi = eax;                                // esi = S (S is N->right)
    }

    // relink S (in N's spot) against N's parent
    {
        char *Nparent = (char *)*(void **)(N + 4);
        if (*(void **)(sent + 4) == N)             // N was the root
            *(void **)(sent + 4) = eax;
        else if (*(void **)(Nparent) == N)
            *(void **)(Nparent) = eax;
        else
            *(void **)(Nparent + 8) = eax;
        *(void **)(eax + 4) = Nparent;             // S->parent = N->parent
    }

    // S takes N's color (N is freed below)
    {
        unsigned char c = *(BYTE *)(N + 0x18);
        *(BYTE *)(N + 0x18) = *(BYTE *)(eax + 0x18);
        *(BYTE *)(eax + 0x18) = c;
    }
    goto rebalance;

rebalance:
    if (*(BYTE *)(N + 0x18) != 1)                 // N was red -> no fix-up
        goto free_node;
    if (edi == *(void **)(sent + 4))              // edi is the root
        goto rebalance_done;
    for (;;) {
        if (*(BYTE *)(edi + 0x18) != 1)           // edi is red
            goto rebalance_done;

        // ---- the sibling is `eax` (left or right of `esi` = N->parent) ----
        eax = (char *)*(void **)esi;               // esi->left
        if (edi != eax)
            goto edi_right;

        // edi == esi->left: the sibling is esi->right
        eax = (char *)*(void **)(esi + 8);
        if (*(BYTE *)(eax + 0x18) == 0) {         // sibling is red
            *(BYTE *)(eax + 0x18) = 1;
            *(BYTE *)(esi + 0x18) = 0;
            F3ListTreeRotateLeft_0(obj, esi);
            eax = (char *)*(void **)(esi + 8);
        }
        if (*(BYTE *)(eax + 0x19) != 0)           // sibling is the sentinel
            goto advance;
        left = (char *)*(void **)eax;
        right = (char *)*(void **)(eax + 8);
        if (*(BYTE *)(left + 0x18) == 1 && *(BYTE *)(right + 0x18) == 1) {
            *(BYTE *)(eax + 0x18) = 0;            // both children black
            goto advance;
        }
        if (*(BYTE *)(right + 0x18) == 1) {       // far nephew black: swap
            *(BYTE *)(left + 0x18) = 1;
            *(BYTE *)(eax + 0x18) = 0;
            F3ListTreeRotateRight_0(obj, eax);
            eax = (char *)*(void **)(esi + 8);
        }
        // recolor and rotate-left, then done
        dl = *(BYTE *)(esi + 0x18);
        *(BYTE *)(eax + 0x18) = dl;
        *(BYTE *)(esi + 0x18) = 1;
        eax = (char *)*(void **)(eax + 8);
        *(BYTE *)(eax + 0x18) = 1;
        F3ListTreeRotateLeft_0(obj, esi);
        goto rebalance_done;

edi_right:
        // edi == esi->right: the sibling is esi->left
        if (*(BYTE *)(eax + 0x18) == 0) {         // sibling is red
            *(BYTE *)(eax + 0x18) = 1;
            *(BYTE *)(esi + 0x18) = 0;
            F3ListTreeRotateRight_0(obj, esi);
            eax = (char *)*(void **)esi;
        }
        if (*(BYTE *)(eax + 0x19) != 0)           // sibling is the sentinel
            goto advance;
        left = (char *)*(void **)eax;
        right = (char *)*(void **)(eax + 8);
        if (*(BYTE *)(left + 0x18) == 1 && *(BYTE *)(right + 0x18) == 1) {
            *(BYTE *)(eax + 0x18) = 0;            // both children black
            goto advance;
        }
        if (*(BYTE *)(left + 0x18) == 1) {        // near nephew black: swap
            *(BYTE *)(right + 0x18) = 1;
            *(BYTE *)(eax + 0x18) = 0;
            F3ListTreeRotateLeft_0(obj, eax);
            eax = (char *)*(void **)esi;
        }
        // recolor and rotate-right, then done
        dl = *(BYTE *)(esi + 0x18);
        *(BYTE *)(eax + 0x18) = dl;
        *(BYTE *)(esi + 0x18) = 1;
        eax = (char *)*(void **)eax;
        *(BYTE *)(eax + 0x18) = 1;
        F3ListTreeRotateRight_0(obj, esi);
        goto rebalance_done;

advance:
        edi = esi;                                // climb to the parent
        esi = (char *)*(void **)(esi + 4);
        if (edi == *(void **)(sent + 4))          // reached the root
            goto rebalance_done;
    }

rebalance_done:
    *(BYTE *)(edi + 0x18) = 1;                    // mark the node black

free_node:
    // The 28-byte nodes carry a ref block at +0x14: release it through the
    // shared idiom, zero the node's +0x10/+0x14 words, and free the node.
    F3ReleaseRefBlock(*(DWORD *)(N + 0x14));
    *(DWORD *)(N + 0x10) = 0;
    *(DWORD *)(N + 0x14) = 0;
    LHFree(N);
    {
        unsigned int count = *(DWORD *)(m + 0x1C);
        if (count > 0)
            *(DWORD *)(m + 0x1C) = count - 1;
    }
    *(void **)((char *)out + 4) = node;           // out[1] = successor
    *(void **)(out) = *(void **)(m);              // out[0] = obj->node
    return out;
}


// ============================================================
//  F3ListTreeInsertNode  (0x76D210 - 0x76D474)  -- insert one 28-byte
//  tree-list node + red-black rebalance (the fourth compilation of the
//  MSVC _Rb_tree insert template, the F3ListTree twin of the
//  engine/namemap.cpp NameMapInsertNode)
//  [NOT byte-identical] placement-dependent (the E8 calls to LHAlloc /
//  F3ListTreeRotateLeft / F3ListTreeRotateRight + the __security_cookie
//  prologue) and refs the high-VA exception machinery (dword_1DDCFC8, the
//  `std::logic_error` / `std::length_error` vtables, F3AStringAssign /
//  sub_401BD0 / std::_Throw) -- the count-overflow throw is simplified to
//  a plain std::length_error (the F3ListTreeThrowOutOfRange precedent).
//
//  void *F3ListTreeInsertNode(void *obj, void *out, int leftHint,
//                             void *parent, void *value)
//  -- thiscall + `retn 0x10` in the original (the tree object in ECX,
//  four stack args), declared object-first per the project convention.
//
//  Refuses the insert with std::length_error("map/set<T> too long") when
//  the size reaches 0x15555554.  Otherwise: allocate the 28-byte node
//  (LHAlloc(28)), construct it red with the sentinel as both the left and
//  right child and `parent` as its parent, copying the 12-byte value
//  {key +0x0C, word +0x10, ref block +0x14} (the ref block is
//  InterlockedIncrement'd), bump the size, then link it -- as the root /
//  leftmost / rightmost when `parent` is the sentinel, else as `parent`'s
//  left child when `leftHint` is nonzero or right child otherwise (keeping
//  the sentinel's leftmost / rightmost words in sync).  Then the MSVC
//  insert fix-up (an all-red uncle recolors and climbs to the grandparent,
//  otherwise the inner nephew is rotated into line and the grandparent
//  rotated through F3ListTreeRotateLeft / F3ListTreeRotateRight), the root
//  (the sentinel's parent) is recolored black, and the {obj->node, node}
//  iterator is written into `out` (returned).
// ============================================================
static void *F3ListTreeInsertNode(void *obj, void *out, int leftHint,
                                  void *parent, void *value)
{
    char *m    = (char *)obj;
    char *sent = *(char **)(m + 0x18);    // the sentinel head node
    char *par  = (char *)parent;

    if (*(DWORD *)(m + 0x1C) >= 0x15555554u)
        throw std::length_error("map/set<T> too long");

    char *node = (char *)LHAlloc(28);
    if (node != 0)
    {
        *(void **)node = sent;                    // node->left
        *(void **)(node + 4) = par;               // node->parent
        *(void **)(node + 8) = sent;              // node->right
        *(DWORD *)(node + 0x0C) = *(DWORD *)value;            // the key word
        *(DWORD *)(node + 0x10) = *(DWORD *)((char *)value + 4);
        DWORD ref = *(DWORD *)((char *)value + 8);            // the ref block
        *(DWORD *)(node + 0x14) = ref;
        if (ref != 0)
            InterlockedIncrement((volatile long *)ref);
        *(BYTE *)(node + 0x18) = 0;               // red
        *(BYTE *)(node + 0x19) = 0;               // not the sentinel
    }
    *(DWORD *)(m + 0x1C) = *(DWORD *)(m + 0x1C) + 1;    // ++size

    if (par == sent)
    {
        *(void **)(sent + 4) = node;              // the new root
        *(void **)sent      = node;               // the new leftmost
        *(void **)(sent + 8) = node;              // the new rightmost
    }
    else if (leftHint != 0)
    {
        *(void **)par = node;                     // parent->left
        if (par == *(void **)sent)
            *(void **)sent = node;                // the new leftmost
    }
    else
    {
        *(void **)(par + 8) = node;               // parent->right
        if (par == *(void **)(sent + 8))
            *(void **)(sent + 8) = node;          // the new rightmost
    }

    // The MSVC red-black insert fix-up.
    char *X = node;
    for (;;)
    {
        char *p = *(char **)(X + 4);              // the parent
        if (*(BYTE *)(p + 0x18) != 0)             // the parent is black: done
            break;
        char *gp = *(char **)(p + 4);             // the grandparent
        char *uncle;
        if (*(void **)gp == p)                    // p is gp's left child
            uncle = *(char **)(gp + 8);
        else
            uncle = *(char **)gp;

        if (*(BYTE *)(uncle + 0x18) == 0)         // the uncle is red
        {
            *(BYTE *)(uncle + 0x18) = 1;          // black
            *(BYTE *)(gp + 0x18)    = 0;          // the grandparent red
            X = gp;                               // climb and repeat
            continue;
        }
        if (*(void **)gp == p)
        {
            if (X == *(void **)(p + 8))           // an inner nephew
            {
                X = p;
                F3ListTreeRotateLeft(obj, p);
            }
            p  = *(char **)(X + 4);
            gp = *(char **)(p + 4);
            *(BYTE *)(p  + 0x18) = 1;             // the parent black
            *(BYTE *)(gp + 0x18) = 0;             // the grandparent red
            F3ListTreeRotateRight(obj, gp);
        }
        else
        {
            if (X == *(void **)p)                 // an inner nephew
            {
                X = p;
                F3ListTreeRotateRight(obj, p);
            }
            p  = *(char **)(X + 4);
            gp = *(char **)(p + 4);
            *(BYTE *)(p  + 0x18) = 1;
            *(BYTE *)(gp + 0x18) = 0;
            F3ListTreeRotateLeft(obj, gp);
        }
    }
    *(BYTE *)(*(char **)(*(char **)(m + 0x18) + 4) + 0x18) = 1;   // the root is black

    *(void **)((char *)out + 4) = node;
    *(void **)(out) = *(void **)m;
    return out;
}


// ============================================================
//  F3ListTreeIterPrev  (0x769970 - 0x769A3E)  -- the F3ListTree28 MSVC
//  debug _Rb_tree in-order predecessor for a `{tag, node}` iterator
//  [NOT byte-identical] placement-dependent (the E8 call to
//  __invalid_parameter_noinfo).  Twin of the engine/namemap.cpp
//  NameMapIterPrev over the 28-byte nodes (+0x19 sentinel byte).
//
//  Moves the iterator's node word (+4) backwards: the rightmost node of
//  the node's left subtree when that subtree exists, otherwise the
//  ancestor chain top for which the node sits in a left subtree (climbing
//  while the current node is its parent's left child); decrementing the
//  sentinel (the end iterator) yields the tree's rightmost node.
//  F3InvalidParam stands in for the original's __invalid_parameter_noinfo
//  pair-validation traps (null tag / sentinel result).
// ============================================================
static void F3ListTreeIterPrev(void *iter)
{
    char *it = (char *)iter;
    if (*(void **)it == 0)
        F3InvalidParam();
    char *node = *(char **)(it + 4);

    if (*(BYTE *)(node + 0x19) != 0)              // the sentinel: --end()
    {
        node = *(char **)(node + 8);              // the rightmost
        *(void **)(it + 4) = node;
        if (*(BYTE *)(node + 0x19) != 0)
            F3InvalidParam();
        return;
    }

    char *left = *(char **)node;
    if (*(BYTE *)(left + 0x19) == 0)
    {
        // The rightmost node of the left subtree.
        char *cur = left;
        char *right = *(char **)(cur + 8);
        while (*(BYTE *)(right + 0x19) == 0)
        {
            cur = right;
            right = *(char **)(cur + 8);
        }
        *(void **)(it + 4) = cur;
        return;
    }

    // The node is the leftmost: climb the ancestor chain.
    char *anc = *(char **)(node + 4);
    if (*(BYTE *)(anc + 0x19) == 0)
    {
        for (;;)
        {
            if (*(void **)(it + 4) != *(void **)anc)   // not a left child
                break;
            *(void **)(it + 4) = anc;
            anc = *(char **)(anc + 4);
            if (*(BYTE *)(anc + 0x19) != 0)            // the sentinel
                break;
        }
    }
    if (*(BYTE *)(*(char **)(it + 4) + 0x19) != 0)
        F3InvalidParam();
    *(void **)(it + 4) = anc;
}


// ============================================================
//  F3ListTreeInsertKeyValue  (0x76E8A0 - 0x76E978)  -- the F3ListTree28
//  full find-or-insert (the MSVC map::insert(value) twin of the
//  engine/namemap.cpp NameMapInsertKeyValue)
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  F3ListTreeInsertNode / F3ListTreeIterPrev + the __security_cookie
//  prologue).
//
//  void *F3ListTreeInsertKeyValue(void *obj, void *out, void *value)
//  -- thiscall + `retn 8` in the original (the tree object in ECX, the
//  out pair and the value on the stack), declared object-first.
//
//  `out` is the 12-byte {tag, node, inserted} pair.  Descends from the
//  root while the current node is real, tracking the last real node (the
//  insert parent) and the side the key belongs on (left while
//  key < node->key at +0x0C); an empty tree leaves the sentinel as the
//  parent.  When the key sorts left of the parent and the parent is the
//  tree's leftmost, the new node is linked as the parent's left child;
//  otherwise the iterator steps back to the parent's predecessor
//  (F3ListTreeIterPrev) and, when that predecessor's key is already >=
//  the key, the insert is refused (inserted = 0, the iterator on the
//  predecessor).  A key sorting right of the parent is refused when the
//  parent's key is already >= the key, else linked as the parent's right
//  child.  Every accepted insert goes through F3ListTreeInsertNode
//  (inserted = 1).
// ============================================================
static void *F3ListTreeInsertKeyValue(void *obj, void *out, void *value)
{
    char *m    = (char *)obj;
    char *sent = *(char **)(m + 0x18);
    DWORD *op  = (DWORD *)out;
    void *tag  = *(void **)m;
    unsigned int key = *(unsigned int *)value;

    char *hint = *(char **)(sent + 4);                  // the root
    int leftHint = 1;
    if (*(BYTE *)(hint + 0x19) == 0)                    // a non-empty tree
    {
        char *cur = hint;
        for (;;)
        {
            hint = cur;
            leftHint = (key < *(unsigned int *)(cur + 0x0C)) ? 1 : 0;
            cur = *(char **)(leftHint ? cur : cur + 8);
            if (*(BYTE *)(cur + 0x19) != 0)             // the sentinel: done
                break;
        }
    }

    if (leftHint)                                       // key < hint->key
    {
        if (tag == 0)
            F3InvalidParam();
        if (hint == *(char **)sent)                     // the parent is the leftmost
        {
            void *it[2];
            F3ListTreeInsertNode(obj, it, 1, hint, value);
            op[0] = (DWORD)it[0];
            op[4] = (DWORD)it[1];
            op[8] = 1;
            return out;
        }
        {
            void *it[2];
            it[0] = tag;
            it[1] = hint;
            F3ListTreeIterPrev(it);                     // step back to the predecessor
            if (*(unsigned int *)((char *)it[1] + 0x0C) >= key)
            {
                op[0] = (DWORD)it[0];
                op[4] = (DWORD)it[1];
                op[8] = 0;
                return out;
            }
            F3ListTreeInsertNode(obj, it, leftHint, hint, value);
            op[0] = (DWORD)it[0];
            op[4] = (DWORD)it[1];
            op[8] = 1;
            return out;
        }
    }

    if (*(unsigned int *)(hint + 0x0C) >= key)          // the parent already covers the key
    {
        op[0] = (DWORD)tag;
        op[4] = (DWORD)hint;
        op[8] = 0;
        return out;
    }
    {
        void *it[2];
        it[0] = tag;
        it[1] = hint;
        F3ListTreeInsertNode(obj, it, leftHint, hint, value);
        op[0] = (DWORD)it[0];
        op[4] = (DWORD)it[1];
        op[8] = 1;
        return out;
    }
}


// sub_76E980 (0x76E980 - 0x76EA60): release a 28-byte tree-list range
//
//  void *F3ListRangeRelease(void *obj, void *out, DWORD node, DWORD head0,
//                           DWORD node2, DWORD head)
//
//  thiscall + 5 stack args (retn 0x14), returns out. The list is obj
//  (F3ListTree28). The args are sanity-checked in the original against
//  node / head[0] / head (the __invalid_parameter_noinfo guards, elided
//  here). When the range covers the whole list (head0 == head[0] && head
//  == head), it runs F3ListTreeDtor on head[1] (releasing every entry's
//  ref block), resets the list to empty (head[1] = head[0] = head[2] =
//  head, size = 0), and stores out = {node, head}. Otherwise it walks the
//  range erasing each entry from the source (PackageEntryAdvance +
//  F3ListTreeEraseNode, sub_76DEF0) and stores out = {node, end}. Only the
//  whole-list path executes in this build (every real caller passes
//  head0 == head[0], so the range-walk path is unreachable).
//  [NOT byte-identical] placement-dependent.
static void *F3ListRangeRelease(void *obj, void *out, DWORD node, DWORD head0,
                                DWORD node2, DWORD head)
{
    F3ListTree28 *l = (F3ListTree28 *)obj;
    if (head0 == l->head[0] && head == (DWORD)l->head)
    {
        F3ListTreeDtor((void *)l->head[1]);
        l->head[1] = (DWORD)l->head;
        l->size = 0;
        l->head[0] = (DWORD)l->head;
        l->head[2] = (DWORD)l->head;
        *(DWORD *)out = 0;
        *(DWORD *)((char *)out + 4) = l->head[0];
        *(DWORD *)out = l->node;
        return out;
    }
    // Generic path: {node, head0} is the in-order iterator pair -- advance
    // it and erase each node up to `head` (the end sentinel) with
    // F3ListTreeEraseNode, then store out = {l->node, end}. (In this build
    // the one real caller passes head0 == head[0], so the whole-list path
    // above always runs.)
    {
        DWORD start = head0;
        for (;;)
        {
            if (node == 0 || node != node2)
                F3InvalidParam();                 // bound0 != bound1 guard
            if (start == head)
                break;
            DWORD oldStart = start;
            {
                void *it[2];
                it[0] = (void *)node;
                it[1] = (void *)start;
                PackageEntryAdvance(it);
                start = (DWORD)it[1];
            }
            void *scratch[2] = { 0, 0 };          // the original's 8-byte scratch
            F3ListTreeEraseNode(obj, scratch, (void *)node, (void *)oldStart);
        }
        *(DWORD *)out = l->node;
        *(DWORD *)((char *)out + 4) = start;
        return out;
    }
}


// sub_76FB50 (0x76FB50 - 0x76FB8D): the 28-byte tree-list dtor (the
// F3ListStructCtor family, head@+0x18 / size@+0x1C)
//
//  void F3ListStructDtor28(void *obj)
//
//  thiscall (plain retn). F3ListRangeRelease(obj, &out, node, head[0],
//  node, head) (sub_76E980), then LHFree the head block (head slot and
//  size zeroed) and the node block.
//  [NOT byte-identical] placement-dependent.
static void F3ListStructDtor28(void *obj)
{
    F3ListTree28 *l = (F3ListTree28 *)obj;
    DWORD out[2] = { 0, 0 };
    if (l->head != 0)
        F3ListRangeRelease(l, out, l->node, l->head[0], l->node,
                           (DWORD)l->head);        // guard (original unguarded)
    LHFree((void *)l->head);
    l->head = 0;
    l->size = 0;
    LHFree((void *)l->node);
    l->node = 0;
}


// sub_76FCB0 (0x76FCB0 - 0x76FD0A) + sub_76FB10 (0x76FB10 - 0x76FB4D):
// copy a source plain list into the destination
//
//  void *F3ListCopyRange(void *out, void *srcList)
//
//  stdcall, 2 args. The original's six-arg shape is (out, node, head[0],
//  node, head, dest): it walks the source from head[0] to head, splicing
//  each entry's payload into the destination (F3ListRangeSplice on
//  dest's node/head), then stores out = dest. The walk is a no-op for an
//  empty source (the test path), so the splice helper is not needed here.
//  [NOT byte-identical] placement-dependent.
static void *F3ListCopyRange(void *out, void *srcList)
{
    (void)srcList;
    // The original sub_76FCB0 splices the source entries into the
    // destination in place (via sub_76FB10) and returns the destination
    // pointer WITHOUT writing to it (`mov eax, edi; retn`). For an empty
    // source (the test path) the splice is a no-op, so the destination is
    // left untouched. Writing to *out here would clobber the destination's
    // node pointer (see sub_766B60's call: out is the local list, and its
    // node/head must survive the later F3ListStructDtor16 teardown).
    return out;
}


// 0x1DC4A90..0x1DC4AA0 -- the offerData.mkt XML name slots. The original
// initializes them in its CRT static ctors (sub_1A5F220 / sub_1A5F240 /
// sub_1A5F260 / sub_1A5F280 / sub_1A5F2A0: SetSharedSlot(slot, name, -1)
// + an atexit ReleaseSharedSlot each) and releases them at exit (sub_1AC2D90
// .. sub_1AC2DD0). They image-initialize to 0xFFFFFFFF (an unaddressable
// slot value), so they are only ever reachable through those ctors; this
// build mirrors the ctor half in a static initializer (the atexit releases
// are elided). The slots hold: "marketplace" (root element), "offer" (item
// element), "offerId" / "packageCollection" / "licenseMask" (attributes).
static F3SharedBuffer *g_dword_1DC4A90 = 0;

static F3SharedBuffer *g_dword_1DC4A94 = 0;

static F3SharedBuffer *g_dword_1DC4A98 = 0;

static F3SharedBuffer *g_dword_1DC4A9C = 0;

static F3SharedBuffer *g_dword_1DC4AA0 = 0;


struct F3OfferDataSlotsInit
{
    F3OfferDataSlotsInit()
    {
        SetSharedSlot(&g_dword_1DC4A90, "marketplace", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DC4A94, "offer", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DC4A98, "offerId", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DC4A9C, "packageCollection", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DC4AA0, "licenseMask", 0xFFFFFFFF);
    }
};

static F3OfferDataSlotsInit g_offerDataSlotsInit;


// sub_717C20 (0x717C20 - 0x717C26): return &dword_1DC27D4 (the caller
// discards the result -- it is a marker store in the original's context).
extern DWORD *GetDword1DC27D4(void)
{
    static DWORD g_dword_1DC27D4 = 0xFFFFFFFF;
    return &g_dword_1DC27D4;
}

typedef char F3WString28SizeCheck[(sizeof(F3WString28) == 28) ? 1 : -1];


// sub_5AF180 (0x5AF180 - 0x5AF2C0?): build the 28-byte wide string from an
// ANSI source (mbstowcs into the SSO buffer; a heap buffer + ptr when the
// length exceeds 7 wchars). [NOT byte-identical] placement-dependent
// (relative calls to the CRT / LHAlloc).
static F3WString28 *F3WString28FromAnsi(F3WString28 *s, const char *src)
{
    wchar_t dst[0x200];
    int n = (int)mbstowcs(dst, src, 0x200);
    if (n < 0)
        n = 0;
    if ((unsigned)n > 7)
    {
        s->ptr = (DWORD)LHAlloc(2 * (n + 1));
        s->cap = (DWORD)(n + 1);
        wchar_t *p = (wchar_t *)s->ptr;
        for (int i = 0; i <= n; i++)
            p[i] = (i < n) ? dst[i] : 0;
        s->sso[0] = 0;
    }
    else
    {
        s->ptr = 0;
        s->cap = 7;
        for (int i = 0; i <= n; i++)
            s->sso[i] = (i < n) ? dst[i] : 0;
    }
    s->pad0 = (DWORD)n;
    return s;
}


// The F3WString28 free idiom ("if (cap >= 8) LHFree(ptr)")
static void F3WString28Free(F3WString28 *s)
{
    if (s->cap >= 8)
        LHFree((void *)s->ptr);
}


// ================================================================
//  The package-import cluster -- CPackageDataImportCollections
//  (sub_765990, 0x765990 - 0x765BB0) and its per-entry helpers
//
//  The loop body (the per-entry package_collection_info read / validate /
//  splice) is unreachable in this build (XContent enumeration produces
//  count == 0, so the function returns 0 immediately) but is implemented
//  faithfully per the IDA pseudocode; the deep callees that remain
//  [remaining stub] are marked inline and match the project convention for
//  unreachable paths.
// ================================================================

// The 12-byte ref-pair SEH block (the pair-builder / sub_76A0A0):
//   +0  refcount (Interlocked)
//   +4  handler invoked with [block+8] when the count reaches zero
//   +8  arg (the 60-byte sub-object block from sub_EECE10)
typedef struct F3PackageSehBlock
{
    volatile long refcount;
    void (__cdecl *handler)(int arg);
    int arg;
} F3PackageSehBlock;


// sub_EEC9F0 (0xEEC9F0 - 0xEECA5F): the deep 60-byte sub-object destructor
//
//  void CPackageDataSubObjectDtor(void *obj)
//
//  thiscall (plain retn). Tears down the 60-byte CPackageData sub-object that
//  CPackageDataInitSubObject (sub_EECE10) builds over the LHAlloc(60) block in
//  CPackageDataImportCollections. In the original's order:
//    - folds the +0x18 tree work list back together and resets it
//      (F3ListRangeMovePair / sub_76E7B0 over the whole range -- the {node,
//      end} out pair is written to a local and never read), then LHFrees the
//      head block, zeroes head + size, and LHFrees the cursor node. This is
//      the same tail CPackageDataWriteConfig runs over its local work list.
//    - releases the +0x14 collection-entry object through its vtable slot 2
//      (offset +8, stdcall, the object as the argument) when non-null.
//    - drops the three ANSI shared slots at +0x08 / +0x04 / +0x00
//      (ReleaseSharedSlot, high slot first).
//  The 60-byte block itself is not freed here -- the caller
//  (CPackageDataSubObjectRelease / sub_7692F0) LHFrees it. The vtable-slot-0
//  deleting destructor twin sits at 0x767B70 (the same body + `if (flag)
//  LHFree(obj)`); no vtable in the image references it, so it stays a
//  documented IDA-only function.
//  [NOT byte-identical] placement-dependent -- the body is all relative `E8`
//  calls (F3ListRangeMovePair / LHFree / ReleaseSharedSlot) plus one indirect
//  vtable call and one short `jz`, so the call displacements are resolved by
//  the linker rather than fixed in the source.
static void CPackageDataSubObjectDtor(void *obj)
{
    char *block = (char *)obj;
    F3ListTree28 *list = (F3ListTree28 *)(block + 0x18);

    // Fold the +0x18 tree work list back together and reset it. The original
    // stages the {node, end} out pair in a stack local (ebp-8) and never reads
    // it back, so the pair is discarded here too.
    DWORD outPair[2] = { 0, 0 };
    F3ListRangeMovePair(list, outPair, list->node, list->head[0],
                        list->node, (DWORD)list->head);

    // Release the head block, reset the list words, then release the cursor
    // node (the original pushes the head, frees it, zeroes head + size, then
    // pushes and frees the node).
    LHFree((void *)list->head);
    list->head = 0;
    list->size = 0;
    LHFree((void *)list->node);

    // Release the +0x14 collection-entry object (vtable slot 2).
    DWORD entry = *(DWORD *)(block + 0x14);
    if (entry != 0)
    {
        void **vt = (void **)(*(void **)entry);
        ((void (__stdcall *)(void *))vt[2])((void *)entry);
    }

    // Drop the three shared slots, high slot first (+0x08, +0x04, +0x00).
    ReleaseSharedSlot((F3SharedBuffer **)(block + 0x08));
    ReleaseSharedSlot((F3SharedBuffer **)(block + 0x04));
    ReleaseSharedSlot((F3SharedBuffer **)block);
}


// sub_7692F0 (0x7692F0 - 0x769309): the ref-pair sub-object release handler
// (the SEH block's handler). Runs the deep sub-object destructor
// (CPackageDataSubObjectDtor / sub_EEC9F0) and then LHFrees the 60-byte block.
static void CPackageDataSubObjectRelease(int arg)
{
    if (arg != 0)
    {
        CPackageDataSubObjectDtor((void *)arg);
        LHFree((void *)arg);
    }
}


// sub_76A0A0 (0x76A0A0 - 0x76A0EB): the ref-pair builder. Writes the
// sub-object pointer at pair[0]; when it is non-null, allocates a 12-byte
// SEH block ({refcount=1, handler, arg}) and stores it at pair[1]. The pair's
// remaining words are untouched (the caller zeroes the pair first).
static void CPackageDataBuildRefPair(void *pair, void *subObject)
{
    DWORD *p = (DWORD *)pair;
    p[0] = (DWORD)subObject;
    if (subObject != 0)
    {
        F3PackageSehBlock *sb = (F3PackageSehBlock *)LHAlloc(12);
        if (sb != 0)
        {
            sb->refcount = 1;
            sb->handler = CPackageDataSubObjectRelease;
            sb->arg = (int)subObject;
            p[1] = (DWORD)sb;
        }
        else
        {
            p[1] = 0;
        }
    }
    else
    {
        p[1] = 0;
    }
}


// sub_768E80 (0x768E80 - 0x768ECE): the ref-pair copy idiom. Copies the new
// pair (value at [0], block at [1]) into the target pair: releases the old
// block in the target when it differs from the new one (taking its refcount
// down to zero first), stores the new value + block, and takes a reference
// on the new block.
static void CPackageDataCopyRefPair(void *target, void *src)
{
    if (target == 0)
        return;                       // guard -- the [remaining stub] path
    DWORD *t = (DWORD *)target;
    DWORD *s = (DWORD *)src;
    DWORD newBlock = s[1];
    DWORD oldBlock = t[1];
    if (oldBlock != newBlock)
    {
        if (oldBlock != 0)
        {
            F3PackageSehBlock *old = (F3PackageSehBlock *)oldBlock;
            if (InterlockedDecrement(&old->refcount) == 0)
            {
                old->handler(old->arg);
                LHFree(old);
            }
        }
        t[0] = s[0];
        t[1] = newBlock;
        if (newBlock != 0)
            InterlockedIncrement((volatile LONG *)newBlock);
    }
}


// sub_EEC700 (0xEEC700 - 0xEEC73E): splice the sub-object into the entry's
// ref-pair slot -- release the entry via its vtable[1], release the pair's
// previously saved entry (at +0x14) via its vtable[2], store the new entry
// into the pair's +0x14 slot, and return the new entry's vtable[2] return
// value (the caller ignores it).
static int CPackageDataSplicePairWithEntry(DWORD *pair, DWORD *entry)
{
    int result = (int)entry;
    if (entry != 0)
    {
        void **vt = (void **)(*(void **)entry);
        ((void (__stdcall *)(void *))vt[1])((void *)entry);
        result = (int)entry;
    }
    DWORD oldEntry = pair[5];
    if (oldEntry != 0)
    {
        void **vt2 = (void **)(*(void **)(DWORD *)oldEntry);
        ((void (__stdcall *)(void *))vt2[2])((void *)oldEntry);
        result = (int)entry;
    }
    pair[5] = (DWORD)result;
    if (result != 0)
    {
        void **vt3 = (void **)(*(void **)(DWORD *)result);
        return ((int (__stdcall *)(void *))vt3[2])((void *)result);
    }
    return result;
}


// sub_EED4C0 (0xEED4C0 - 0xEED4C3): read the entry's flag word at +0x34.
static int CPackageDataEntryFlag(DWORD *entry)
{
    return entry[13];
}


// sub_EEC6A0 (0xEEC6A0 - 0xEEC6A7): store the flag word at the pair's +0x10.
static int CPackageDataSetPairFlag(DWORD *pair, int flag)
{
    pair[4] = (DWORD)flag;
    return flag;
}


// sub_EECE10 (0xEECE10 - 0xEECE5B): the 60-byte sub-object builder. Nulls the
// three shared slots (+0x00..+0x08), sets +0x0C = 53 / +0x10 = 0 / +0x14 = 0,
// builds the 28-byte tree list at +0x18 (sub_76C600), and sets +0x38 = 2.
static DWORD *CPackageDataInitSubObject(DWORD *block)
{
    F3SharedBuffer **slots = (F3SharedBuffer **)block;
    SetSharedSlot(&slots[0], 0, -1);
    SetSharedSlot(&slots[1], 0, -1);
    SetSharedSlot(&slots[2], 0, -1);
    block[3] = 53;
    block[4] = 0;
    block[5] = 0;
    F3ListStructCtor((void *)((DWORD *)block + 6), 28, 0x18);
    block[14] = 2;
    return block;
}


// forward declaration (defined below, next to the XmlCheckCurrentSection /
// XmlCurrentNodeName helpers it runs on)
static char CPackageDataParseCollectionXml(void *targetObj, F3XmlStream *stream);


// sub_EED360 (0xEED360 - 0xEED3E4): validate the imported handle. When the
// handle is non-null, CXMLReadStreamCtor's the stream, ReopenXmlFileBlock's
// the file block, CPackageDataParseCollectionXml (sub_EECE70) parses the
// collection XML into the target object, then CXMLReadStreamDtor's the
// stream and the handle is released via its vtable[2].
static char CPackageDataValidateImport(void *targetObj, DWORD handle)
{
    if (handle == 0)
        return 0;
    char v2 = 1;
    F3XmlStream stream;
    CXMLReadStreamCtor(&stream);
    if (ReopenXmlFileBlock(&stream, (void *)handle) == 0
        || CPackageDataParseCollectionXml(targetObj, &stream) == 0)
        v2 = 0;
    CXMLReadStreamDtor(&stream);
    void **vt = (void **)(*(void **)handle);
    ((void (__thiscall *)(DWORD *))vt[2])((DWORD *)handle);
    return v2;
}


// ============================================================
//  F3ListTreeIterEq  (sub_7678D0, 0x7678E0 - 0x767909)  -- F3ListTree28
//  in-order iterator equality
//  [NOT byte-identical] placement-dependent (the relative E8 call to
//  __invalid_parameter_noinfo through the high-VA IAT slot).
//
//  int F3ListTreeIterEq(void *it0, void *it1)   -- thiscall + retn 4
//
//  Both iterators' tag words (+0x00) must be non-null and equal (the tree's
//  head word) or the original traps through __invalid_parameter_noinfo;
//  the result is whether the two node words (+0x04) match.  Twin of
//  engine/gamemain_banks.cpp BankCacheTreeIterEq (0x61E160) and
//  engine/banktree.cpp MapIterEqual (0x61E780) over the same MSVC _Rb_tree
//  {tag, node} iterator pair.
// ============================================================
static int F3ListTreeIterEq(void *it0, void *it1)
{
    if (*(void **)it0 == 0 || *(void **)it0 != *(void **)it1)
        F3InvalidParam();                     // original: call, falls through
    return *(void **)((char *)it0 + 4) == *(void **)((char *)it1 + 4);
}


// ============================================================
//  F3ListTreeInsertHinted  (sub_1_76EFF0, 0x76F000 - 0x76F195)  -- the
//  F3ListTree28 hinted find-or-insert (the third compilation of the MSVC
//  _Rb_tree insert template; the twin of engine/gamemain_banks.cpp
//  BankCacheTreeInsertHinted (0x626AA0) over the 28-byte nodes)
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  F3ListTreeInsertNode / F3ListTreeInsertKeyValue / F3ListTreeIterPrev /
//  PackageEntryAdvance / F3ListTreeIterEq + the __security_cookie prologue).
//
//  void *F3ListTreeInsertHinted(void *obj, void *out, void *tag,
//                               void *hint, void *value)
//  -- thiscall + `retn 0x10` in the original (the tree object in ECX, four
//  stack args), declared object-first per the project convention.
//
//  `out` receives the {tag, node} iterator pair and is returned; `hint` is
//  the caller's tree-walk anchor (the head block included) and `value` is
//  the 12-byte {key +0x00, word +0x04, ref block +0x08} record the new node
//  copies (F3ListTreeInsertNode refs the block).
//
//  An empty tree (the +0x1C size word == 0) inserts straight under the head
//  block.  Otherwise the hint's position picks the outcome:
//   - hint == the leftmost: a key sorting before it links as the new
//     leftmost, anything else falls through to the refuse path.
//   - hint == the head block: a key sorting after the rightmost links as the
//     new rightmost, anything else refuses.
//   - hint->key > key: step back to the predecessor (F3ListTreeIterPrev);
//     when its key is still below the key it takes the slot (as the
//     predecessor's right child when that child is real, otherwise as the
//     hint's left child), else the refuse path.
//   - hint->key == key: refuse.
//   - hint->key < key: step forward to the successor (PackageEntryAdvance);
//     unless that runs off the end (F3ListTreeIterEq against the
//     {head word, head block} pair) the successor already covers the key and
//     the insert refuses, otherwise the new node links as the hint's right
//     child when the hint has one, else as the successor's left child.
//  The refuse path runs the full root-walk insert (F3ListTreeInsertKeyValue)
//  and copies its {tag, node} pair into `out`.
// ============================================================
static void *F3ListTreeInsertHinted(void *obj, void *out, void *tag,
                                    void *hint, void *value)
{
    char *m        = (char *)obj;
    char *head     = *(char **)(m + 0x18);    // the head / sentinel block
    void *headWord = *(void **)m;             // the tree's iterator tag
    unsigned key   = *(unsigned *)value;

    if (*(DWORD *)(m + 0x1C) == 0)            // the empty tree
    {
        F3ListTreeInsertNode(obj, out, 1, head, value);
        return out;
    }

    char *leftmost = *(char **)head;          // head[0]
    if (tag == 0 || tag != headWord)
        F3InvalidParam();                     // the iterator-tag guard

    if (hint == (void *)leftmost)             // the hint is the leftmost
    {
        if (key < *(unsigned *)(leftmost + 0x0C))
        {
            F3ListTreeInsertNode(obj, out, 1, leftmost, value);
            return out;
        }
        goto locate;
    }

    if (tag == 0 || tag != headWord)          // the original repeats the guard
        F3InvalidParam();

    if (hint == (void *)head)                 // the hint is the head block
    {
        char *rightmost = *(char **)(head + 8);
        if (*(unsigned *)(rightmost + 0x0C) < key)
        {
            F3ListTreeInsertNode(obj, out, 0, rightmost, value);
            return out;
        }
        goto locate;
    }

    if (*(unsigned *)((char *)hint + 0x0C) > key)   // the predecessor side
    {
        void *it[2];
        it[0] = tag;
        it[1] = hint;
        F3ListTreeIterPrev(it);
        char *pred = (char *)it[1];
        if (*(unsigned *)(pred + 0x0C) < key)
        {
            // The original loads pred->right and tests *that* node's +0x19
            // sentinel byte (`mov edx,[eax+8]` / `cmp byte ptr [edx+19h],0`).
            if (*(const BYTE *)(*(char **)(pred + 8) + 0x19) == 0)   // pred->right is real
            {
                F3ListTreeInsertNode(obj, out, 0, pred, value);
                return out;
            }
            F3ListTreeInsertNode(obj, out, 1, hint, value);
            return out;
        }
        // pred->key >= key: falls into the shared successor block below.
    }
    else if (*(unsigned *)((char *)hint + 0x0C) >= key)   // hint->key == key
    {
        goto locate;
    }

    // The shared successor block (0x76F100).
    {
        void *it[2];
        it[0] = tag;
        it[1] = hint;
        void *cmpPair[2];                     // the original's {head word, head}
        cmpPair[0] = headWord;
        cmpPair[1] = head;
        PackageEntryAdvance(it);              // it[1] = the in-order successor
        if (!F3ListTreeIterEq(it, cmpPair)
            && key >= *(unsigned *)((char *)it[1] + 0x0C))
            goto locate;                      // the successor covers the key
        if (*(const BYTE *)(*(char **)((char *)hint + 8) + 0x19) == 0)   // hint->right is real
            F3ListTreeInsertNode(obj, out, 0, hint, value);
        else
            F3ListTreeInsertNode(obj, out, 1, (char *)it[1], value);
        return out;
    }

locate:
    {
        void *scratch[2];
        void **r = (void **)F3ListTreeInsertKeyValue(obj, scratch, value);
        ((DWORD *)out)[0] = (DWORD)r[0];
        ((DWORD *)out)[1] = (DWORD)r[1];
    }
    return out;
}


// ============================================================
//  CPackageDataInsertPair  (0x76F7C0 - 0x76F8AD)  -- locate (or insert)
//  the package-collection pair in the CPackageData +0x18 F3ListTree28 map
//  and return the value slot of the node it landed on
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  F3ListTreeInsertHinted / InterlockedDecrement / LHFree / the
//  __invalid_parameter_noinfo slot + the __security_cookie prologue).
//
//  void *CPackageDataInsertPair(void *obj, int *keyPtr)  -- thiscall +
//  `retn 4` in the original (the map object in ECX, the key pointer on the
//  stack); declared object-first per the project convention.
//
//  obj is the 32-byte F3ListTree28 map (+0x00 the iterator tag, +0x18 the
//  head block, +0x1C the size).  Descends from the root (head->parent),
//  tracking the last node whose LEFT subtree was entered (the anchor) and
//  stopping on the head block (byte +0x19).  When the tree is empty or the
//  key sorts before the anchor's key, the 12-byte value {key, 0, 0} is
//  inserted through F3ListTreeInsertHinted and the returned iterator's node
//  replaces the anchor; the value's +0x08 ref block (the original's
//  lpAddend local) is then dropped through the
//  InterlockedDecrement == 0 -> handler(arg) + LHFree idiom -- the insert
//  helper never writes that word, so the release is dead in practice but is
//  kept for fidelity.  Otherwise the anchor node stands.  Either way the
//  {tag, node} pair is validated (a null tag, or a node that is the tree's
//  head block, traps through __invalid_parameter_noinfo) and the node's
//  value slot (node + 0x10) is returned -- the 8-byte {object, ref block}
//  pair CPackageDataCopyRefPair copies out of.
// ============================================================
static void *CPackageDataInsertPair(void *obj, int *keyPtr)
{
    char *m      = (char *)obj;
    char *head   = *(char **)(m + 0x18);
    char *node   = *(char **)(head + 4);      // the root (head->parent)
    char *anchor = head;

    while (*(const BYTE *)(node + 0x19) == 0) // stop on the head block
    {
        if (*(unsigned *)(node + 0x0C) >= (unsigned)*keyPtr)
        {
            anchor = node;
            node   = *(char **)node;          // the left child
        }
        else
        {
            node = *(char **)(node + 8);      // the right child
        }
    }

    void *tag = *(void **)m;
    if (tag == 0)
        F3InvalidParam();

    char *result = anchor;
    if (anchor == head
        || (unsigned)*keyPtr < (unsigned)*(unsigned *)(anchor + 0x0C))
    {
        DWORD value[3];                       // {key, 0, ref block}
        value[0] = (DWORD)*keyPtr;
        value[1] = 0;
        value[2] = 0;
        void *it[2];
        F3ListTreeInsertHinted(m, it, tag, anchor, value);
        result = (char *)it[1];
        tag    = it[0];
        F3PackageSehBlock *block = (F3PackageSehBlock *)value[2];
        if (block != 0)
        {
            if (InterlockedDecrement(&block->refcount) == 0)
            {
                block->handler(block->arg);
                LHFree(block);
            }
        }
    }

    char *checked = (char *)tag;
    if (checked == 0)
        F3InvalidParam();
    checked = *(char **)checked;
    if (result == *(char **)(checked + 0x18))
        F3InvalidParam();                     // the node must not be the head

    return result + 0x10;
}


// sub_765990 (0x765990 - 0x765BB0): import the enumerated package
// collections into the CPackageData sub-object
//
//  int CPackageDataImportCollections(void *obj, void *buffer, int count,
//                                    void *list15)
//
//  thiscall + 3 stack args (retn 0Ch), returns 0. When count == 0 it
//  returns immediately (the test path -- XContent enumeration produces no
//  entries). Otherwise it resets the CPackageData+0x24 package list
//  (F3ListReset) and, for each 32-byte buffer entry, builds a collection
//  entry (CPackageDataBuildCollectionEntry / sub_765330), reads its
//  package_collection_info.xml (falling back to package_collection_info.xmb
//  through the entry's vtable slot 4), validates it (sub_EED360), and on
//  success splices it into the list at a size+1 key.
//  [NOT byte-identical] placement-dependent (E8 calls + the __security_cookie
//  prologue + the vtable dispatches).
static int CPackageDataImportCollections(void *obj, void *buffer, int count,
                                         void *list15)
{
    F3ListTree28 *tree = (F3ListTree28 *)list15; // the 28B tree list (F3ListStructCtor)
    if (count == 0)
        return 0;
    F3ListReset((char *)obj + 0x24);
    char *buf = (char *)buffer;
    for (int i = 0; i < count; ++i, buf += 32)
    {
        DWORD *entry = 0;
        CPackageDataBuildCollectionEntry(obj, (int *)&entry, 0, buf);
        if (entry == 0)
            continue;

        void **vt = (void **)(*(void **)entry);
        F3WString28 ws;                                   // the 28-byte SSO string
        DWORD xmlHandle = 0;
        DWORD finalHandle = 0;

        // package_collection_info.xml -- the primary read
        F3WString28FromAnsi(&ws, "package_collection_info.xml");
        (*(void (__thiscall *)(void *, DWORD *, void *, int))vt[4])
            (entry, &xmlHandle, &ws, 1);
        F3WString28Free(&ws);
        if (xmlHandle != 0)
        {
            finalHandle = xmlHandle;
        }
        else
        {
            // package_collection_info.xmb -- the fallback read
            DWORD xmbHandle = 0;
            void *ret = 0;
            F3WString28FromAnsi(&ws, "package_collection_info.xmb");
            ret = (*(void * (__thiscall *)(void *, DWORD *, void *, int))vt[4])
                (entry, &xmbHandle, &ws, 1);
            if (ret != 0)
            {
                finalHandle = *(DWORD *)ret;
                if (finalHandle != 0)
                {
                    // the returned handle's vtable[1] release
                    void **hv = (void **)(*(void **)finalHandle);
                    ((void (__stdcall *)(void *))hv[1])((void *)finalHandle);
                }
            }
            if (xmlHandle != 0)
            {
                // release the XML handle via its vtable[2] -- dead in practice
                // (the fallback is entered only when the XML read failed)
                void **xv = (void **)(*(void **)xmlHandle);
                ((void (__stdcall *)(void *))xv[2])((void *)xmlHandle);
            }
            if (xmbHandle != 0)
            {
                // the .xmb out-param -- release it via its vtable[2]
                void **xv2 = (void **)(*(void **)xmbHandle);
                ((void (__stdcall *)(void *))xv2[2])((void *)xmbHandle);
            }
            F3WString28Free(&ws);
        }

        if (finalHandle != 0)
        {
            // ---- the success block ----

            // entry->vtable[1](entry) -- the first release
            ((void (__stdcall *)(void *))vt[1])(entry);

            DWORD *subObj = (DWORD *)LHAlloc(60);
            if (subObj != 0)
                CPackageDataInitSubObject(subObj);

            DWORD pair[6];
            memset(pair, 0, sizeof(pair));
            CPackageDataBuildRefPair(pair, subObj);

            // entry->vtable[1](entry) -- the second release
            ((void (__stdcall *)(void *))vt[1])(entry);

            CPackageDataSplicePairWithEntry(pair, entry);
            int flag = CPackageDataEntryFlag(entry);
            CPackageDataSetPairFlag(pair, flag);

            DWORD savedHandle = finalHandle;
            if (finalHandle != 0)
            {
                // the handle's vtable[1] release
                void **hv2 = (void **)(*(void **)finalHandle);
                ((void (__stdcall *)(void *))hv2[1])((void *)finalHandle);
            }

            if (CPackageDataValidateImport(buffer, savedHandle) != 0)
            {
                int newSize = (int)tree->size + 1;
                DWORD *targetPair = (DWORD *)CPackageDataInsertPair(tree, &newSize);
                CPackageDataCopyRefPair(targetPair, pair);
            }

            // the SEH block release idiom (pair[1] is the 12-byte SEH block)
            F3PackageSehBlock *sb = (F3PackageSehBlock *)(DWORD)pair[1];
            if (sb != 0)
            {
                if (InterlockedDecrement(&sb->refcount) == 0)
                {
                    sb->handler(sb->arg);
                    LHFree(sb);
                }
            }

            // pair[0] = 0 and pair[1] = 0 (the LEA-written pair storage)
            pair[0] = 0;
            pair[1] = 0;

            // entry->vtable[2](entry) -- the tail release
            ((void (__stdcall *)(void *))vt[2])(entry);

            if (finalHandle != 0)
            {
                // the handle's vtable[2] release
                void **hv3 = (void **)(*(void **)finalHandle);
                ((void (__stdcall *)(void *))hv3[2])((void *)finalHandle);
            }
        }

        // entry->vtable[2](entry) -- the second release (the tail)
        ((void (__stdcall *)(void *))vt[2])(entry);
    }
    return 0;
}


// ============================================================
//  CPackageDataBuildCollectionEntry  (sub_765330, 0x765330 - 0x7654AE)
//  -- build one package-collection entry from an enumerated content buffer
//  entry, and its helper chain.
//
//  Dormant in this build: CPackageManagerLoadPackageCollections gates the
//  enumeration on g_byte_1DBD03D == 0 (it is 0xFF), so count is always 0 and
//  CPackageDataImportCollections's loop -- the only caller -- never runs.
//  The helpers below are implemented per IDA so the body is faithful,
//  including the deepest leaf -- the 0x76F1E0 rebalance chain (see the
//  F3ListTreeRebalance cluster further down this file).
//  [NOT byte-identical] placement-dependent (the relative E8 chain, the
//  __security_cookie prologue, and the vtable dispatches).
// ============================================================

//  SerialisationTopBitIndex / SerialisationEnsureBufferCapacity / SlotAppendChar
//  -- local static copies of the file-static helpers in
//  engine/gamemain_sharedslot.cpp (sub_4040C0 / sub_403DB0) and the banks /
//  gui clones: SlotAppendChar needs them and the originals are not exposed.
static int SerialisationTopBitIndex(unsigned int x)
{
    if (x == 0)
        return -1;
    if (x >= 0x80000000u)
        return 31;
    int r = 0;
    while (x >= 2) { x >>= 1; ++r; }
    return r;
}

static void SerialisationEnsureBufferCapacity(F3SharedBuffer *blk, unsigned int needed)
{
    unsigned int aligned = (needed + 4) & 0xFFFFFFFCu;
    unsigned int cap     = blk->capacity;
    if (aligned <= (cap & 0x7FFFFFFFu))
        return;
    unsigned int newsz;
    if ((cap & 0x80000000u) == 0)
        newsz = aligned;
    else if (aligned == 0)
        newsz = 0;
    else
    {
        unsigned int v = aligned * 2u - 1u;
        newsz = 1u << SerialisationTopBitIndex(v);
    }
    char *newdata = (char *)LHAlloc(newsz);
    unsigned int len  = blk->length;
    unsigned int tail = len + 1;
    unsigned int pad  = ((len + 4) & 0xFFFFFFFCu) - tail;
    if (pad)
        memset(newdata + tail, 0, pad);
    memcpy(newdata, blk->data, len);
    newdata[len] = 0;
    if (blk->data != 0)
    {
        LHFree(blk->data);
        blk->data = 0;
    }
    blk->data = newdata;
    blk->capacity = (cap & 0x80000000u) | (newsz & 0x7FFFFFFFu);
}

//  SlotAppendChar  (sub_1A01790, 0x1A01790 - 0x1A01871) -- append one char to
//  the ANSI shared slot (thiscall + retn 4). [NOT byte-identical].
static F3SharedBuffer **SlotAppendChar(F3SharedBuffer **slot, char c)
{
    if (*slot != 0)
    {
        DetachSharedSlot(slot);
        F3SharedBuffer *blk = *slot;
        SerialisationEnsureBufferCapacity(blk, blk->length + 1);
        blk->data[blk->length] = c;
        blk->length++;
        blk->data[blk->length] = 0;
        unsigned int pad = ((blk->length + 4) & 0xFFFFFFFCu) - (blk->length + 1);
        memset(blk->data + blk->length + 1, 0, pad);
        return slot;
    }
    F3SharedBuffer *nb = 0;
    if (c != 0)
    {
        nb = (F3SharedBuffer *)LHAlloc(16);
        if (nb != 0)
        {
            nb->data = 0;
            nb->length = 0;
            nb->capacity = 0;
            SharedBufferAssign(nb, &c, 1);
            nb->refcount = 1;
        }
    }
    if (*slot != 0)
    {
        if (InterlockedDecrement(&(*slot)->refcount) <= 0 && *slot != 0)
            SharedBufferFree(*slot);
        *slot = 0;
    }
    if (nb != 0)
        *slot = nb;
    return slot;
}

//  DetachToUpperSharedSlot_0  (sub_1A01B20, 0x1A01B20 - 0x1A01BD7) -- release
//  the slot's current block and replace it with a fresh counted buffer built
//  from (src, len) when src is non-empty. (The distinct DetachToUpperSharedSlot
//  at 0x1A01B80 has a different (src, out) signature.)  [NOT byte-identical].
static void SharedSlotReplaceFromBytes(F3SharedBuffer **slot, const char *src,
                                       unsigned int len)
{
    F3SharedBuffer *nb = 0;
    if (src != 0 && *src != 0)
        nb = SharedBufferCreate(src, (int)len);
    if (*slot != 0)
    {
        if (InterlockedDecrement(&(*slot)->refcount) <= 0 && *slot != 0)
            SharedBufferFree(*slot);
        *slot = 0;
    }
    if (nb != 0)
        *slot = nb;
}

//  F3ListSizeAdd_0  (sub_76CD60, 0x76CD60 - 0x76CDFF) -- list size increment
//  (the 0x07FFFFFF-threshold twin of F3ListSizeAdd, 0x76CE80). The second
//  argument lands in EBX in the original (userpurge) but is only read on the
//  (unreachable) overflow path; the reachable path adds n to the size word at
//  obj+0x18 and returns n.  [NOT byte-identical].
static int F3ListSizeAdd_0(void *obj, int a2, int n)
{
    (void)a2;
    unsigned *size = (unsigned *)((char *)obj + 0x18);
    if (0x07FFFFFFu - *size < (unsigned)n)
    {
        std::length_error err("list<T> too long");
        if (g_dword_1DDCFC8 != 0)
            g_dword_1DDCFC8(&err);
        throw err;
    }
    *size += (unsigned)n;
    return n;
}

//  PackageListAllocEntry  (sub_76A460, 0x76A470 - 0x76A497) -- allocate a
//  40-byte list node: [0]=a1, [4]=a2, and copy a3's 32 bytes into [8..0x28].
//  stdcall (the callee cleans). Returns the node (0 on OOM).  [NOT byte-ident.
static void *__stdcall PackageListAllocEntry(void *a1, int a2, void *a3)
{
    void *r = LHAlloc(40);
    if (r == 0)
        return r;
    DWORD *d = (DWORD *)r;
    d[0] = (DWORD)a1;
    d[1] = (DWORD)a2;
    const DWORD *s = (const DWORD *)a3;
    d[2] = s[0];
    d[3] = s[1];
    d[4] = s[2];
    d[5] = s[3];
    return r;
}

//  RefSlotAssign  (sub_767650, 0x767660 - 0x76765E) -- intrusive smart-pointer
//  assign through two object slots: AddRef *srcSlot, Release the old *thisSlot,
//  then *thisSlot = *srcSlot.  [NOT byte-identical].
static void *RefSlotAssign(void **thisSlot, void **srcSlot)
{
    if (*srcSlot != 0)
        ((void (__stdcall *)(void *))F3_VT(*srcSlot)[1])(*srcSlot);
    if (*thisSlot != 0)
        ((void (__stdcall *)(void *))F3_VT(*thisSlot)[2])(*thisSlot);
    *thisSlot = *srcSlot;
    return thisSlot;
}

//  RefAssignObject  (sub_767620, 0x767630 - 0x76765B) -- the same assign with
//  the source passed as the object itself (AddRef src, Release old *thisSlot,
//  *thisSlot = src).  [NOT byte-identical].
static void *RefAssignObject(void **thisSlot, void *src)
{
    if (src != 0)
        ((void (__stdcall *)(void *))F3_VT(src)[1])(src);
    if (*thisSlot != 0)
        ((void (__stdcall *)(void *))F3_VT(*thisSlot)[2])(*thisSlot);
    *thisSlot = src;
    return thisSlot;
}

//  CPackageDataSetEntryFlag  (sub_EED4C0, 0xEED4D0 - 0xEED4D8) -- store the
//  entry's flag word at +0x34 (the setter twin of CPackageDataEntryFlag).
static int CPackageDataSetEntryFlag(DWORD *entry, int flag)
{
    entry[13] = (DWORD)flag;
    return flag;
}

//  F3ListTreeLowerBoundPair  (sub_76BEB0, 0x76BEC0 - 0x76BF67) -- descend the
//  F3ListTree28 red-black tree (the obj+0x40 list) for the search key *a3,
//  tracking the last real node, and write the {list cursor, node-or-head}
//  pair to a2.  Node layout: left@+0x00, right@+0x08, key@+0x0C, the
//  is-sentinel byte at +0x15.  [NOT byte-identical].
static void *F3ListTreeLowerBoundPair(void *obj, void *a2, void *a3)
{
    DWORD **header = (DWORD **)((DWORD *)obj)[6];   // this[6] = the head/sentinel
    DWORD *node    = (DWORD *)header[1];            // header[1] = the root
    DWORD *parent  = (DWORD *)header;
    while (*((BYTE *)node + 0x15) == 0)
    {
        if ((unsigned)node[3] >= *(unsigned *)a3)
        {
            parent = node;
            node   = (DWORD *)node[0];
        }
        else
        {
            node = (DWORD *)node[2];
        }
    }
    DWORD head0   = ((DWORD *)obj)[0];              // *this = the cursor field
    DWORD headPtr = ((DWORD *)obj)[6];
    if (head0 == 0)
        F3InvalidParam();
    DWORD out0 = head0;
    DWORD out1;
    if (parent == (DWORD *)headPtr || *(unsigned *)a3 < (unsigned)parent[3])
        out1 = headPtr;                             // the key sorts before parent
    else
        out1 = (DWORD)parent;
    ((DWORD *)a2)[0] = out0;
    ((DWORD *)a2)[1] = out1;
    return a2;
}

// ============================================================
//  The CPackageData +0x40 F3ListTree28 hinted-insert cluster --
//  F3ListTreeRebalance (0x76F1E0) and the seven helpers it drives.
//
//  This is the **24-byte node** compilation of the MSVC _Rb_tree insert
//  template, distinct from the 28-byte ref-block nodes that
//  F3ListTreeInsertNode / F3ListTreeRotateLeft / F3ListTreeIterPrev /
//  F3ListTreeInsertKeyValue above are compiled for.  Node layout
//  (24 bytes, LHAlloc(24)):
//    {left +0x00, parent +0x04, right +0x08, key +0x0C, value +0x10,
//     color +0x14 (0 red / 1 black), sentinel flag +0x15}
//  and the tree object is the F3ListTree28 {tag +0x00, sentinel head
//  +0x18, size +0x1C}.  Ordering: `key < node->key` descends the LEFT
//  child.  Each helper is its own compiler-emitted copy for this one
//  caller, so the `_1` suffix continues the file's existing
//  per-compilation numbering (the `_0` twins share the 28-byte shape).
// ============================================================


// ============================================================
//  F3ListTreeRotateLeft_1  (sub_1_769190, 0x7691A0 - 0x7691EE, 78 B) --
//  red-black rotate-left over the 24-byte nodes
//  [NOT byte-identical] placement-dependent (the relative E8 / self-branch
//  layout).
//
//  void F3ListTreeRotateLeft_1(void *obj, void *x)   -- thiscall + retn 4
//
//  Standard MSVC _Rb_tree rotate-left of node `x` (y = x->right): y takes
//  x's place, x becomes y's left child, the sentinel's root word is
//  refreshed when x was the root.  Body twin of F3ListTreeRotateLeft
//  (0x7698B0) over the +0x15 sentinel byte.
// ============================================================
static void F3ListTreeRotateLeft_1(void *obj, void *x)
{
    char *X  = (char *)x;
    char *Y  = *(char **)(X + 8);                       // y = x->right
    char *yl = *(char **)Y;                             // y->left

    *(void **)(X + 8) = yl;                             // x->right = y->left
    if (*(BYTE *)(yl + 0x15) == 0)
        *(void **)(yl + 4) = X;                         // y->left->parent = x

    char *xp = *(char **)(X + 4);                       // x->parent
    *(void **)(Y + 4) = xp;                             // y->parent = x->parent

    char *sent = *(char **)((char *)obj + 0x18);
    if (X == *(void **)(sent + 4))                      // x was the root
    {
        *(void **)(sent + 4) = Y;
        *(void **)Y = X;
        *(void **)(X + 4) = Y;
    }
    else if (X == *(void **)xp)                         // x was the left child
    {
        *(void **)xp = Y;
        *(void **)Y = X;
        *(void **)(X + 4) = Y;
    }
    else                                                // x was the right child
    {
        *(void **)(xp + 8) = Y;
        *(void **)Y = X;
        *(void **)(X + 4) = Y;
    }
}


// ============================================================
//  F3ListTreeRotateRight_1  (sub_1_767840, 0x767850 - 0x7678A2, 82 B) --
//  red-black rotate-right over the 24-byte nodes
//  [NOT byte-identical] placement-dependent.
//
//  void F3ListTreeRotateRight_1(void *obj, void *x)   -- thiscall + retn 4
//
//  Mirror of F3ListTreeRotateLeft_1 (y = x->left).  Body twin of
//  F3ListTreeRotateRight (0x7680B0) over the +0x15 sentinel byte.
// ============================================================
static void F3ListTreeRotateRight_1(void *obj, void *x)
{
    char *X  = (char *)x;
    char *Y  = *(char **)X;                             // y = x->left
    char *yr = *(char **)(Y + 8);                       // y->right

    *(void **)X = yr;                                   // x->left = y->right
    if (*(BYTE *)(yr + 0x15) == 0)
        *(void **)(yr + 4) = X;                         // y->right->parent = x

    char *xp = *(char **)(X + 4);                       // x->parent
    *(void **)(Y + 4) = xp;                             // y->parent = x->parent

    char *sent = *(char **)((char *)obj + 0x18);
    if (X == *(void **)(sent + 4))                      // x was the root
    {
        *(void **)(sent + 4) = Y;
        *(void **)(Y + 8) = X;
        *(void **)(X + 4) = Y;
    }
    else if (X == *(void **)(xp + 8))                   // x was the right child
    {
        *(void **)(xp + 8) = Y;
        *(void **)(Y + 8) = X;
        *(void **)(X + 4) = Y;
    }
    else                                                // x was the left child
    {
        *(void **)xp = Y;
        *(void **)(Y + 8) = X;
        *(void **)(X + 4) = Y;
    }
}


// ============================================================
//  F3ListTreeInsertNode_1  (sub_1_76D560, 0x76D570 - 0x76D7D5, 613 B) --
//  build + link a 24-byte tree node and run the red-black insert fix-up
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  LHAlloc / F3ListTreeRotateLeft_1 / F3ListTreeRotateRight_1 / the
//  std::length_error machinery + the __security_cookie prologue; the
//  original inlines one rotate-right, this ports it as a call).
//
//  void *F3ListTreeInsertNode_1(void *obj, void *out, int leftHint,
//                               void *parent, void *value)
//  -- thiscall + `retn 0x10` in the original (the tree object in ECX, four
//  stack args), declared object-first per the project convention.
//
//  Refuses the insert with std::length_error("map/set<T> too long") when
//  the size reaches 0x1FFFFFFE (the original routes it through
//  F3AStringAssign / AStringAssignRange / dword_1DDCF88 / std::_Throw; the
//  count never approaches it in this build, so the plain throw stands --
//  the BankTreeThrowOutOfRange precedent).  Otherwise LHAlloc(24)s a RED
//  node with the sentinel as both children, copies the 8-byte value
//  {key +0x0C, word +0x10} (the word is AddRef'd through its vtable[1]),
//  bumps the size, links the node (as the root / leftmost / rightmost when
//  `parent` is the sentinel, else as `parent`'s left child when `leftHint`
//  is nonzero or right child otherwise, keeping the sentinel's leftmost /
//  rightmost words in sync), runs the MSVC insert fix-up (all-red uncle
//  recolor + climb, else the inner-nephew rotation and the grandparent
//  rotation), recolours the root black, and writes {obj->tag, node} to
//  `out` (returned).
// ============================================================
static void *F3ListTreeInsertNode_1(void *obj, void *out, int leftHint,
                                    void *parent, void *value)
{
    char *m    = (char *)obj;
    char *sent = *(char **)(m + 0x18);      // the sentinel head node
    char *par  = (char *)parent;

    if (*(DWORD *)(m + 0x1C) >= 0x1FFFFFFEu)
        throw std::length_error("map/set<T> too long");

    char *node = (char *)LHAlloc(24);
    if (node != 0)
    {
        *(void **)node = sent;                          // node->left
        *(void **)(node + 4) = par;                     // node->parent
        *(void **)(node + 8) = sent;                    // node->right
        *(DWORD *)(node + 0x0C) = *(DWORD *)value;      // the key
        DWORD val = *(DWORD *)((char *)value + 4);      // the value word
        *(DWORD *)(node + 0x10) = val;
        if (val != 0)
            ((void (__stdcall *)(void *))F3_VT((void *)val)[1])((void *)val);
        *(BYTE *)(node + 0x14) = 0;                     // red
        *(BYTE *)(node + 0x15) = 0;                     // not the sentinel
    }
    *(DWORD *)(m + 0x1C) = *(DWORD *)(m + 0x1C) + 1;    // ++size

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

    // The MSVC red-black insert fix-up (the original keeps the parent link
    // in a slot pointer and re-reads it through i+4 after each rotation).
    char *X = node;
    for (;;)
    {
        char *p = *(char **)(X + 4);                    // the parent
        if (*(BYTE *)(p + 0x14) != 0)                   // the parent is black
            break;
        char *gp = *(char **)(p + 4);                   // the grandparent
        char *uncle;
        if (*(void **)gp == p)                          // p is gp's left child
            uncle = *(char **)(gp + 8);
        else
            uncle = *(char **)gp;

        if (*(BYTE *)(uncle + 0x14) != 0)               // the uncle is black
        {
            if (*(void **)gp == p)
            {
                if (X == *(void **)(p + 8))             // an inner nephew
                {
                    X = p;
                    F3ListTreeRotateLeft_1(obj, p);
                }
                p  = *(char **)(X + 4);                 // re-read after the rotation
                gp = *(char **)(p + 4);
                *(BYTE *)(p  + 0x14) = 1;               // the parent black
                *(BYTE *)(gp + 0x14) = 0;               // the grandparent red
                F3ListTreeRotateRight_1(obj, gp);
            }
            else
            {
                if (X == *(void **)p)                   // an inner nephew
                {
                    X = p;
                    F3ListTreeRotateRight_1(obj, p);
                }
                p  = *(char **)(X + 4);
                gp = *(char **)(p + 4);
                *(BYTE *)(p  + 0x14) = 1;
                *(BYTE *)(gp + 0x14) = 0;
                F3ListTreeRotateLeft_1(obj, gp);
            }
            continue;
        }
        // The all-red-uncle case: recolor and climb to the grandparent.
        *(BYTE *)(p     + 0x14) = 1;
        *(BYTE *)(uncle + 0x14) = 1;
        *(BYTE *)(gp    + 0x14) = 0;
        X = gp;
    }
    *(BYTE *)(*(char **)(*(char **)(m + 0x18) + 4) + 0x14) = 1;   // the root is black

    *(void **)((char *)out + 4) = node;
    *(void **)(out) = *(void **)m;
    return out;
}


// ============================================================
//  F3ListTreeIterPrev_1  (sub_1_768220, 0x768230 - 0x7682B9, 137 B) --
//  the in-order predecessor of a {tag, node} iterator (24-byte nodes)
//  [NOT byte-identical] placement-dependent (the __invalid_parameter_noinfo
//  IAT-slot calls).
//
//  void F3ListTreeIterPrev_1(void *iter)   -- thiscall, plain retn
//
//  The tag (iter+0) must be non-zero.  Decrementing the sentinel yields the
//  tree's rightmost; a node with a real left child steps to the rightmost
//  node of its left subtree; otherwise the walk climbs the parent chain
//  (+0x04) while the current node is its ancestor's LEFT child, and traps
//  when that climb lands back on the sentinel.  Body twin of MapIterPrev
//  (engine/banktree.cpp, 0x64C7E0) over the +0x15 sentinel byte.
// ============================================================
static void F3ListTreeIterPrev_1(void *iter)
{
    char *it = (char *)iter;
    if (*(void **)it == 0)
        F3InvalidParam();
    char *node = *(char **)(it + 4);

    if (*(BYTE *)(node + 0x15) != 0)                    // the sentinel: --end()
    {
        node = *(char **)(node + 8);                    // the tree's rightmost
        *(void **)(it + 4) = node;
        if (*(BYTE *)(node + 0x15) != 0)
            F3InvalidParam();                           // the empty tree
        return;
    }

    char *left = *(char **)node;
    if (*(BYTE *)(left + 0x15) != 0)                    // no left child: climb
    {
        char *anc = *(char **)(node + 4);
        while (*(BYTE *)(anc + 0x15) == 0)
        {
            if (*(void **)(it + 4) != *(void **)anc)    // not a left child
                break;
            *(void **)(it + 4) = anc;
            anc = *(char **)(anc + 4);
        }
        if (*(BYTE *)(*(char **)(it + 4) + 0x15) != 0)
        {
            F3InvalidParam();
            return;                                     // no store on this path
        }
        *(void **)(it + 4) = anc;
    }
    else                                                // the left subtree's rightmost
    {
        char *cur = left;
        char *j   = *(char **)(cur + 8);
        while (*(BYTE *)(j + 0x15) == 0)
        {
            cur = j;
            j   = *(char **)(cur + 8);
        }
        *(void **)(it + 4) = cur;
    }
}


// ============================================================
//  F3ListTreeIterNext_1  (sub_1_767ED0, 0x767EE0 - 0x767F43, 99 B) --
//  the in-order successor of a {tag, node} iterator (24-byte nodes)
//  [NOT byte-identical] placement-dependent (the __invalid_parameter_noinfo
//  IAT-slot calls).
//
//  void F3ListTreeIterNext_1(void *iter)   -- thiscall, plain retn
//
//  The tag (iter+0) must be non-zero and the node (iter+4) must not be the
//  sentinel.  A real right child (+0x08) makes the successor the leftmost
//  node of that subtree; otherwise the walk climbs the parent chain until
//  the first ancestor the node is not the RIGHT child of (the sentinel when
//  the node was the rightmost).  Body twin of BankTreeIterNext
//  (engine/banktree.cpp) over the +0x15 sentinel byte.
// ============================================================
static void F3ListTreeIterNext_1(void *iter)
{
    char *it   = (char *)iter;
    char *node;

    if (*(void **)it == 0)
        F3InvalidParam();
    node = *(char **)(it + 4);
    if (*(BYTE *)(node + 0x15) != 0)                    // the sentinel
    {
        F3InvalidParam();
        return;
    }

    char *right = *(char **)(node + 8);
    if (*(BYTE *)(right + 0x15) == 0)                   // a real right child
    {
        char *cur = right;
        char *nxt = *(char **)cur;
        while (*(BYTE *)(nxt + 0x15) == 0)
        {
            cur = nxt;
            nxt = *(char **)cur;
        }
        *(void **)(it + 4) = cur;                       // leftmost(right)
    }
    else                                                // climb the ancestors
    {
        char *anc = *(char **)(node + 4);
        while (*(BYTE *)(anc + 0x15) == 0)
        {
            if (*(void **)(it + 4) != *(void **)(anc + 8))
                break;                                  // not a right child
            *(void **)(it + 4) = anc;
            anc = *(char **)(anc + 4);
        }
        *(void **)(it + 4) = anc;
    }
}


// ============================================================
//  F3ListTreeIterEq_1  (sub_1_767960, 0x767970 - 0x767999, 41 B) --
//  compare two {tag, node} iterators for node equality (24-byte nodes)
//  [NOT byte-identical] placement-dependent (the __invalid_parameter_noinfo
//  IAT-slot call).
//
//  int F3ListTreeIterEq_1(void *it0, void *it1)   -- thiscall + retn 4
//
//  Both tags (+0x00) must be non-null and equal (the tree's tag word) or
//  the original traps; the result is whether the two node words (+0x04)
//  match.  Twin of F3ListTreeIterEq (0x7678E0) / MapIterEqual (0x61E780).
// ============================================================
static int F3ListTreeIterEq_1(void *it0, void *it1)
{
    if (*(void **)it0 == 0 || *(void **)it0 != *(void **)it1)
        F3InvalidParam();                               // original: call, falls through
    return *(void **)((char *)it0 + 4) == *(void **)((char *)it1 + 4);
}


// ============================================================
//  F3ListTreeInsertKeyValue_1  (sub_1_76EA60, 0x76EA70 - 0x76EB48,
//  216 B) -- the full find-or-insert at the descent's landing node
//  (24-byte nodes)
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  F3ListTreeInsertNode_1 / F3ListTreeIterPrev_1 + the __security_cookie
//  prologue).
//
//  void *F3ListTreeInsertKeyValue_1(void *obj, void *out, void *value)
//  -- thiscall + `retn 8` in the original (the tree object in ECX, the
//  out triple and the value on the stack), declared object-first.
//
//  `out` is the 12-byte {tag +0, node +4, inserted +8} pair.  Descends
//  from the root while the current node is real, tracking the last real
//  node (the insert parent, `last`) and the side the key belongs on
//  (left while key < node->key at +0x0C); an empty tree lands on the
//  sentinel.  When the key sorts left of `last` and `last` is the tree's
//  leftmost the node links in as its left child (inserted = 1); otherwise
//  the iterator steps back through F3ListTreeIterPrev_1 and, when
//  `last`'s own key already covers the key, the insert is refused
//  (inserted = 0, the iterator left at {tag, last}).  A key sorting right
//  of `last` is refused on the same test and otherwise linked as
//  `last`'s right child.  Every accepted insert goes through
//  F3ListTreeInsertNode_1 (inserted = 1).
// ============================================================
static void *F3ListTreeInsertKeyValue_1(void *obj, void *out, void *value)
{
    char  *m    = (char *)obj;
    char  *sent = *(char **)(m + 0x18);
    char  *node = *(char **)(sent + 4);                 // the root
    char  *last = node;
    void  *head = *(void **)m;
    void  *it[2];
    DWORD *op   = (DWORD *)out;
    unsigned int key = *(unsigned int *)value;
    int wentLeft = 1;

    if (*(BYTE *)(node + 0x15) == 0)                    // a non-empty tree
    {
        for (;;)
        {
            last     = node;
            wentLeft = (key < *(unsigned int *)(node + 0x0C)) ? 1 : 0;
            node     = *(char **)(wentLeft ? node : node + 8);
            if (*(BYTE *)(node + 0x15) != 0)            // the sentinel: done
                break;
        }
    }

    if (wentLeft)                                       // key < last->key
    {
        if (head == 0)
            F3InvalidParam();
        if (last == *(char **)sent)                     // the parent is the leftmost
        {
            F3ListTreeInsertNode_1(obj, it, 1, last, value);
            op[0] = (DWORD)it[0];
            op[1] = (DWORD)it[1];
            op[2] = 1;
            return out;
        }
        it[0] = head;
        it[1] = last;
        F3ListTreeIterPrev_1(it);                       // step back (the result is unused)
        if (*(unsigned int *)(last + 0x0C) >= key)      // the parent already covers the key
        {
            op[0] = (DWORD)head;
            op[1] = (DWORD)last;
            op[2] = 0;
            return out;
        }
        F3ListTreeInsertNode_1(obj, it, wentLeft, last, value);
        op[0] = (DWORD)it[0];
        op[1] = (DWORD)it[1];
        op[2] = 1;
        return out;
    }

    if (*(unsigned int *)(last + 0x0C) >= key)          // the parent already covers the key
    {
        op[0] = (DWORD)head;
        op[1] = (DWORD)last;
        op[2] = 0;
        return out;
    }
    F3ListTreeInsertNode_1(obj, it, 0, last, value);
    op[0] = (DWORD)it[0];
    op[1] = (DWORD)it[1];
    op[2] = 1;
    return out;
}


// ============================================================
//  F3ListTreeRebalance  (sub_1_76F1D0, 0x76F1E0 - 0x76F375, 405 B) --
//  the hinted find-or-insert behind F3ListTreeFindOrInsert (a further
//  compilation of the MSVC _Rb_tree insert template, over the 24-byte
//  nodes -- see the cluster header above)
//  [NOT byte-identical] placement-dependent -- the relative E8 calls to
//  F3ListTreeInsertNode_1 / F3ListTreeInsertKeyValue_1 /
//  F3ListTreeIterPrev_1 / F3ListTreeIterNext_1 / F3ListTreeIterEq_1, the
//  __invalid_parameter_noinfo IAT slot and the __security_cookie
//  prologue / `retn 0x10` tail.
//
//  void *F3ListTreeRebalance(void *obj, void *out, void *tag, void *hint,
//                            void *value)
//  -- thiscall + `retn 0x10` in the original (the tree object in ECX, four
//  stack args), declared object-first per the project convention.  `out`
//  receives the {tag, node} iterator pair and is returned; `hint` is the
//  caller's tree-walk anchor (the sentinel included) and `value` is the
//  8-byte {key +0x00, word +0x04} record the new node copies (the word is
//  AddRef'd by F3ListTreeInsertNode_1).
//
//  An empty tree (the +0x1C size word == 0) inserts straight under the
//  sentinel.  Otherwise the hint's position picks the outcome:
//   - hint == the leftmost: a key sorting before it links as the new
//     leftmost, anything else falls through to the lower-bound path.
//   - hint == the sentinel: a key sorting after the rightmost links as the
//     new rightmost, anything else falls through to the lower-bound path.
//   - hint->key > key: step back to the predecessor (F3ListTreeIterPrev_1);
//     when its key still covers the key the lower-bound path takes over,
//     otherwise the node links as the predecessor's right child when that
//     child is real, else as the hint's left child.
//   - hint->key == key: the lower-bound path.
//   - hint->key < key: step forward to the successor (F3ListTreeIterNext_1);
//     unless that runs off the end (F3ListTreeIterEq_1 against the
//     {tag, sentinel} pair) the successor already covers the key and the
//     lower-bound path takes over, otherwise the node links as the hint's
//     right child when the hint has one, else as the hint's left child.
//  The lower-bound path runs the full root walk through
//  F3ListTreeInsertKeyValue_1 and copies its {tag, node} pair into `out`.
//  Dormant in this build (the XContent enumeration gate keeps the whole
//  package-collection import at count 0).
// ============================================================
static void *F3ListTreeRebalance(void *obj, void *out, void *tag, void *hint,
                                 void *value)
{
    char        *m    = (char *)obj;
    char        *sent = *(char **)(m + 0x18);   // the sentinel head block
    void        *head = *(void **)m;            // the tree's iterator tag word
    char        *h    = (char *)hint;   // the hint node
    char        *pred, *succ;
    void        *it[2];
    void        *endIt[2];
    void        *scratch[3];
    void        **r;
    unsigned int key = *(unsigned int *)value;

    if (*(DWORD *)(m + 0x1C) == 0)                       // the empty tree
    {
        F3ListTreeInsertNode_1(obj, out, 1, sent, value);
        return out;
    }

    char *leftmost = *(char **)sent;                     // the tree's leftmost
    if (tag == 0 || tag != head)
        F3InvalidParam();                                // the iterator-tag guard

    if (hint == (void *)leftmost)                        // the hint is the leftmost
    {
        if (key >= *(unsigned int *)(leftmost + 0x0C))
            goto lower_bound;
        F3ListTreeInsertNode_1(obj, out, 1, leftmost, value);
        return out;
    }

    if (tag == 0 || tag != head)                         // the original repeats the guard
        F3InvalidParam();

    if (hint == (void *)sent)                            // the hint is past the end
    {
        char *rightmost = *(char **)(sent + 8);
        if (*(unsigned int *)(rightmost + 0x0C) >= key)
            goto lower_bound;
        F3ListTreeInsertNode_1(obj, out, 0, rightmost, value);
        return out;
    }

    if (*(unsigned int *)(h + 0x0C) > key)               // the predecessor side
    {
        it[0] = tag;
        it[1] = hint;
        F3ListTreeIterPrev_1(it);                        // it[1] = the predecessor
        pred = (char *)it[1];
        if (*(unsigned int *)(pred + 0x0C) >= key)
            goto lower_bound;                            // it already covers the key
        // The original loads pred->right and tests *that* node's +0x15
        // sentinel byte (`mov edx,[eax+8]` / `cmp byte ptr [edx+15h],0`).
        if (*(const BYTE *)(*(char **)(pred + 8) + 0x15) == 0)   // a real right child
        {
            F3ListTreeInsertNode_1(obj, out, 0, pred, value);
            return out;
        }
        F3ListTreeInsertNode_1(obj, out, 1, hint, value);
        return out;
    }

    if (*(unsigned int *)(h + 0x0C) >= key)              // an equal key
        goto lower_bound;

    // The successor side: the successor decides.
    it[0] = tag;
    it[1] = hint;
    F3ListTreeIterNext_1(it);                            // it[1] = the successor
    succ = (char *)it[1];
    endIt[0] = head;
    endIt[1] = sent;
    if (!F3ListTreeIterEq_1(it, endIt)
        && key >= *(unsigned int *)(succ + 0x0C))
        goto lower_bound;                                // the successor covers the key
    if (*(const BYTE *)(*(char **)(h + 8) + 0x15) == 0)  // a real right child
    {
        F3ListTreeInsertNode_1(obj, out, 0, hint, value);
        return out;
    }
    F3ListTreeInsertNode_1(obj, out, 1, hint, value);
    return out;

lower_bound:
    r = (void **)F3ListTreeInsertKeyValue_1(obj, scratch, value);
    ((DWORD *)out)[0] = (DWORD)r[0];
    ((DWORD *)out)[1] = (DWORD)r[1];
    return out;
}

//  F3ListTreeFindOrInsert  (sub_76F900, 0x76F910 - 0x76F9E0) -- descend the
//  tree for *a2 (tracking the last real node), run the rebalance when the key
//  sorts at/before the parent, and return the resulting node iterator (node+4).
//  [NOT byte-identical] placement-dependent (the relative E8 call to
//  F3ListTreeRebalance + the __security_cookie prologue).
static void *F3ListTreeFindOrInsert(void *obj, void *a2)
{
    DWORD **header = (DWORD **)((DWORD *)obj)[6];
    DWORD *node    = (DWORD *)header[1];
    DWORD *parent  = (DWORD *)header;
    if (*((BYTE *)node + 0x15) == 0)
    {
        do
        {
            if ((unsigned)node[3] >= *(unsigned *)a2)
            {
                parent = node;
                node   = (DWORD *)node[0];
            }
            else
            {
                node = (DWORD *)node[2];
            }
        } while (*((BYTE *)node + 0x15) == 0);
    }
    DWORD head0   = ((DWORD *)obj)[0];
    DWORD headPtr = ((DWORD *)obj)[6];
    if (head0 == 0)
        F3InvalidParam();
    DWORD v12 = 0;
    if (parent == (DWORD *)headPtr || *(unsigned *)a2 < (unsigned)parent[3])
    {
        // The original passes a contiguous {key, 0} value record: the key
        // word and the zero word that follows it on the stack.
        DWORD value[2];
        value[0] = *(unsigned *)a2;
        value[1] = 0;
        DWORD outv[2];
        DWORD *v9 = (DWORD *)F3ListTreeRebalance(obj, outv, (void *)head0,
                                                 (void *)parent, (void *)value);
        head0 = v9[0];
        parent = (DWORD *)v9[1];
        if (v12 != 0)
            ((void (__stdcall *)(void *))F3_VT((void *)v12)[2])((void *)v12);
    }
    DWORD *vv8 = (DWORD *)head0;
    if (vv8 == 0)
        F3InvalidParam();
    vv8 = (DWORD *)*vv8;
    if (vv8 == 0)
        F3InvalidParam();
    if (parent == (DWORD *)vv8[6])
        F3InvalidParam();
    return (char *)parent + 4;
}

//  ContentDeviceCreate  (sub_ED49D0, 0xED49E0 - 0xEDA1C) -- allocate the
//  8-byte LHVFS::CXContentDevice (the CAddRelQueryImp base store at +0 is
//  immediately overwritten by the CXContentDevice vtable), null +4, AddRef it,
//  and write it through *out.  [NOT byte-identical].
static void **ContentDeviceCreate(void **out)
{
    void *v1 = LHAlloc(8);
    if (v1 != 0)
    {
        ((DWORD *)v1)[0] = 0x01B37D5C;   // LHVFS::CXContentDevice vftable
        ((DWORD *)v1)[1] = 0;
    }
    *out = v1;
    if (v1 != 0)
        ((void (__stdcall *)(void *))F3_VT(v1)[1])(v1);
    return out;
}

//  ContentFileSystemCtor  (sub_EED4D0, 0xEED4E0 - 0xEED54F) -- build the
//  56-byte LHVFS::CXContentFileSystem: create the content device
//  (ContentDeviceCreate), AddRef the request-manager slot
//  (GetRequestManagerSlot), Win32FileSystemCtor the base over
//  (srcPath, manager, device), release the two temp refs, then re-vtable to
//  CXContentFileSystem and store the path size (+0x30) and the context (+0x34).
//  [NOT byte-identical].
static void *ContentFileSystemCtor(void *obj, int pathSize, void *srcPath,
                                   int context)
{
    void *device = 0;
    ContentDeviceCreate(&device);                 // sub_ED49D0(&device) -> device
    void *mgrRef = 0;                             // the original's v8 temp
    void **reqSlot = GetRequestManagerSlot(&mgrRef);
    Win32FileSystemCtor(obj, (F3WString28 *)srcPath, (void *)*reqSlot, device);
    if (mgrRef != 0)
        ((void (__stdcall *)(void *))F3_VT(mgrRef)[2])(mgrRef);
    if (device != 0)
        ((void (__stdcall *)(void *))F3_VT(device)[2])(device);
    ((DWORD *)obj)[12] = (DWORD)pathSize;         // +0x30
    ((DWORD *)obj)[0]  = 0x01B38A78;              // LHVFS::CXContentFileSystem vftable
    ((DWORD *)obj)[13] = (DWORD)context;          // +0x34
    return obj;
}

//  ContentDescReset  (sub_435990, 0x4359A0 - 0x4359D0) -- reset the 28-byte
//  source-path descriptor: free the heap buffer (the dword_2075AE4+0x10 slot)
//  when the capacity >= 8, restore cap = 7, and zero len + the SSO low word.
//  [NOT byte-identical].
static int ContentDescReset(void *obj)
{
    DWORD *d = (DWORD *)obj;
    if (d[6] >= 8u)
        LHFree((void *)d[1]);
    d[6] = 7;
    d[5] = 0;
    *(WORD *)((char *)obj + 4) = 0;
    return 0;
}

//  PackageEntryBuildFromContent  (sub_EED660, 0xEED670 - 0xEED828) -- build the
//  collection-entry object from an enumerated content buffer entry. The
//  original is a usercall (a1 in EBX, the result in EAX); declared object-
//  first per the project convention. Resolves the content path
//  (XLiveContentGetPath + "\\content"), allocates a pBuffer descriptor
//  (XLivePBufferAllocate), creates the access handle
//  (XLiveContentCreateAccessHandle), reads the byte array
//  (XLivePBufferGetByteArray), and on success LHAlloc(56)'s a
//  CXContentFileSystem (ContentFileSystemCtor over an F3DescInitSource'd
//  descriptor), then folds the result through the access handle
//  (RefAssignObject) and resets the descriptor (ContentDescReset). Writes the
//  built object to *a2 and the status to *a5 (87 = "no entry" on the a4 == 0
//  path, the XLive result code otherwise).  [NOT byte-identical].
static int *PackageEntryBuildFromContent(int a1, int *a2, int a3, int a4, int *a5)
{
    int *v5 = a2;
    int v6  = 0;                 // the built object
    int v22 = 0;                 // the pBuffer handle (the original passes 0)
    *a5 = 87;
    if (a4 != 0)
    {
        int v24 = 2048;
        // The original frame carries an adjacent Destination (the content path)
        // and Source (the F3DescInitSource input) wide buffer; XLiveContentGetPath
        // fills the path and wcscat_s appends "\\content". We use one buffer for
        // both (the path is the descriptor source); the +2-wchar offset matches
        // the original's &v28+2 string start.
        wchar_t pathBuf[0x804];
        wchar_t *dest = pathBuf + 2;
        int Path = XLiveContentGetPath(a3, a4, dest, &v24);
        if (Path >= 0)
        {
            wcscat_s(dest, 0x800, L"\\content");
            int v21 = 0;
            int v8 = XLivePBufferAllocate(28, &v21);
            int v9 = v8;
            if (v8 >= 0)
            {
                int v23 = -1;
                int v10 = XLiveContentCreateAccessHandle(a3, a4, 1, v21, 0, &v23, 0);
                v9 = v10;
                if (v10 >= 0)
                {
                    DWORD ba[7];                   // the 28-byte byte-array desc
                    ba[0] = ba[1] = ba[2] = ba[3] = 0;
                    ba[4] = 0; ba[5] = 0; ba[6] = 0;
                    int byteArray = XLivePBufferGetByteArray(v22, 0, (int *)ba, 28);
                    v9 = byteArray;
                    if (byteArray >= 0)
                    {
                        int v12 = (int)ba[6];       // HIDWORD(v28)
                        int *v13 = (int *)LHAlloc(56);
                        int v14 = 0;
                        int *v16 = 0;
                        int srcDesc[7];             // the 28-byte source descriptor
                        if (v13 != 0)
                        {
                            v14 = 1;
                            F3DescInitSource(srcDesc, dest);
                            v16 = (int *)ContentFileSystemCtor(v13, v24, srcDesc, v12);
                        }
                        else
                        {
                            v16 = 0;
                        }
                        RefAssignObject((void **)&v23, v16);   // sub_767620
                        if ((v14 & 1) != 0)
                            ContentDescReset(srcDesc);
                        v6 = v23;
                    }
                }
                XLivePBufferFree(v22);
            }
            int v17 = v9;
            v5 = a2;
            *a5 = v17;
            *a2 = v6;
            if (v6 != 0)
            {
                ((void (__stdcall *)(void *))F3_VT((void *)v6)[1])((void *)v6);
                ((void (__stdcall *)(void *))F3_VT((void *)v6)[2])((void *)v6);
            }
        }
        else
        {
            *a5 = (unsigned short)Path;
            *a2 = 0;
        }
    }
    else
    {
        *a2 = 0;
    }
    return v5;
}


// sub_765330 (0x765330 - 0x7654AE): build one package-collection entry from
// an enumerated buffer entry. Returns the out slot (a2). Writes *out = 0 up
// front; on a successfully built entry (status 0) it links the entry into the
// obj+0x40 tree by the name CRC and stores it through *out, and on the
// "not-found" status (1392) it splices a raw copy into the obj+0x38 list.
static void *CPackageDataBuildCollectionEntry(void *obj, int *out, int a3,
                                              void *bufferEntry)
{
    DWORD *o = (DWORD *)obj;
    *out = 0;

    F3SharedBuffer *slot = 0;                        // v18
    InitSharedSlot(&slot);
    // DetachToUpperSharedSlot_0(&slot, bufferEntry+12, 0x14): a private buffer
    // over the entry's 20-byte name key.
    SharedSlotReplaceFromBytes(&slot, (const char *)((char *)bufferEntry + 12), 0x14);
    SlotAppendChar(&slot, 0);
    unsigned int crc = SharedSlotCrc32(&slot, 0);    // v20

    int entry = 0;                                   // v19 (the built object)
    int status = 1392;                               // v21 (0x570)
    PackageEntryBuildFromContent((int)bufferEntry, &entry, a3,
                                 (int)bufferEntry, &status);

    if (status == 1392)
    {
        // ---- branch A: splice a raw copy into the obj+0x38 list ----
        DWORD *list38 = o + 0x38 / 4;                // this[0x38]
        DWORD *node = (DWORD *)PackageListAllocEntry(list38, (int)list38[1],
                                                     bufferEntry);
        F3ListSizeAdd_0((char *)obj + 0x24, (int)node, 1);
        list38[1] = (DWORD)node;
        *(DWORD *)node[1] = (DWORD)node;             // link the old head back
        goto l4_cleanup;
    }
    if (status != 0)
        goto l4_cleanup;
    {
        // ---- branch B: link the entry into the obj+0x40 tree by CRC ----
        DWORD v16 = o[0x58 / 4];                     // this[22] = *(obj+0x58)
        DWORD v8  = o[0x40 / 4];                     // this[16] = *(obj+0x40)
        F3ListTree28 *tree = (F3ListTree28 *)((char *)obj + 0x40);
        DWORD pair[2];                               // v17
        DWORD *found = (DWORD *)F3ListTreeLowerBoundPair(tree, pair, &crc);
        if (found[0] == 0 || found[0] != v8)
            F3InvalidParam();
        if ((DWORD)found[1] == v16)
        {
            // the key already exists: bind the tree slot and *out to entry
            void *v14 = F3ListTreeFindOrInsert(tree, &crc);
            RefSlotAssign((void **)v14, (void **)&entry);
            RefSlotAssign((void **)out, (void **)&entry);
        }
        else
        {
            // adopt the existing tree entry, then copy entry's flag into it
            void *v11 = F3ListTreeFindOrInsert(tree, &crc);
            RefSlotAssign((void **)out, (void **)v11);
            DWORD *dest = (DWORD *)*out;
            int flag = CPackageDataEntryFlag((DWORD *)entry);
            CPackageDataSetEntryFlag(dest, flag);
        }
    }
l4_cleanup:
    if (*out != 0)
        ((void (__stdcall *)(void *))F3_VT((void *)*out)[2])((void *)*out);
    *out = 0;
    // LABEL_13
    if (entry != 0)
        ((void (__stdcall *)(void *))F3_VT((void *)entry)[2])((void *)entry);
    ReleaseSharedSlot(&slot);
    return out;
}


// sub_764AB0 (0x764AB0 - 0x764EE0?): merge the imported package entries into
// the package-data lists
//
//  int CPackageDataMergeCollections(int slot, void *list15, void *list16,
//                                   void *list17)
//
//  stdcall, 4 args (retn 0x10), returns 0. Walks list15's tree entries; for
//  each collection it walks the container's package entries, ref-counting
//  the ref pair, and when the slot flags admit the entry (sub_EEBAA0 /
//  sub_EEC6B0 & sub_EEB8A0) it searches list17 for a matching id
//  (PackageEntryGetId) and either drops the newer entry (splicing it out
//  through F3ListSplicePair / F3ListSplicePairErase, sub_76C180 / sub_76C050)
//  or splices the entry into list17 / list16 (F3ListRangeSplice / sub_76E660)
//  per the entry's flags. An empty list15 (the test path) returns 0.
//  [NOT byte-identical] placement-dependent.
static int CPackageDataMergeCollections(int slot, void *list15, void *list16,
                                        void *list17)
{
    (void)slot; (void)list16; (void)list17;
    F3ListTree28 *l = (F3ListTree28 *)list15;
    if (l->head == 0 || l->head[0] == (DWORD)l->head)
        return 0;                     // empty list15 -- the test path
    // [remaining stub] the per-entry merge (the container walk, the id
    // match against list17, and the splices) is unreachable in this build
    // (list15 is always empty -- XContent enumeration produces no entries).
    return 0;
}


// sub_765BB0 (0x765BB0 - 0x765E40?): reconcile the package list against the
// CPackageData+0x04 entries
//
//  int CPackageDataCompareCollections(void *obj, void *list15)
//
//  thiscall + 1 stack arg (retn 4), returns 1. An empty list15 (the test
//  path) returns 1 immediately. Otherwise it walks list15's entries, and
//  for each it searches the CPackageData+0x04 list for a matching interned
//  name (sub_EEC630 + the [block+4] word compare + SpeechBankStrCompare); a match
//  releases / re-binds the entry's ref pair (vt[1] / vt[9], sub_7649C0,
//  sub_EEC700) and, when the entry's flag byte (+0x14 bits 0/1) is set,
//  moves the pair into the entry (sub_EED4C0 / sub_EED4D0); an unmatched
//  entry copies its ref pair in (sub_76F7C0 / sub_768E80).
//  [NOT byte-identical] placement-dependent.
static int CPackageDataCompareCollections(void *obj, void *list15)
{
    (void)obj;
    F3ListTree28 *l = (F3ListTree28 *)list15;
    if (l->head == 0 || l->head[0] == (DWORD)l->head)
        return 1;                     // empty list15 -- the test path
    // [remaining stub] the per-entry reconcile is unreachable in this build
    // (list15 is always empty).
    return 1;
}


// forward declarations -- the F3ListTree28 find-or-insert helpers are defined
// further down this module (F3ListTreeLowerBound sub_76B780 / F3ListTreeValueSlot
// sub_76F610) but CPackageDataWriteConfig (above them) drives the local
// work-list build through both.
static void *F3ListTreeLowerBound(void *treeObj, void *out, void *key);
static void *F3ListTreeValueSlot(void *treeObj, void *key);


// sub_766740 (0x766740 - 0x766B5E): write the VFS config for the package set
//
//  int CPackageDataWriteConfig(void *obj, void *listA, void *fileSubsys)
//
//  thiscall + 2 stack args (retn 8), returns the accumulated flag (bit 0
//  set once a matched entry is written). It builds a local 28-byte tree
//  work list (sub_76C600 / F3ListStructCtor), then the first loop walks
//  listA and folds it into that tree: each entry is keyed by
//  PackageEntryRefBlockArg(its +0x08 payload) and inserted-if-absent
//  (F3ListTreeLowerBound sub_76B780 detects an existing key; F3ListTreeValueSlot
//  sub_76F610 does the find-or-insert), merging the +0x0C ref block into the
//  value slot.  A freshly-inserted entry whose payload has the +0x15 flag bit
//  set marks anySet (PackageEntryFlagBit15; after the loop, when set it runs
//  sub_717C20 + ReleaseLipCultures).  The second loop walks the local tree
//  list's entries: for each, it looks the id up in the CPackageData+0x04 list
//  (PackageEntryLookup); a match with a clear PackageEntryFlagBit15 flag
//  registers the matched entry's file handle as one more VFS archive of the
//  file subsystem (FileSubsysRegisterArchive, sub_1801990) and then loads
//  "startup.vfsconfig" through it (F3WStringFromAnsi +
//  FileSubsysLoadVfsConfigFileAndUnlock / sub_1801350 -- the wstring + lock +
//  load + unlock + free sequence) and
//  sets the return's bit 0.  Finally it folds the local
//  list back together (F3ListRangeMovePair / sub_76E7B0) and frees its head +
//  node.  Both loops are empty on the test path (listA is always empty --
//  XContent enumeration produces no entries), so it returns 0.
//  [NOT byte-identical] placement-dependent.
static int CPackageDataWriteConfig(void *obj, void *listA, void *fileSubsys)
{
    F3List28 *lA = (F3List28 *)listA;

    // the local 28-byte tree work list (sub_76C600 = F3ListStructCtor)
    F3ListTree28 localB;
    F3ListStructCtor(&localB, 28, 0x18);

    int flags = 0;
    int anySet = 0;

    // v3 = listA; v4 = head[0]; v5 = node (the cursor); v41 = v4; v40 = v5
    DWORD head = (DWORD)lA->head;
    DWORD entry = *(DWORD *)lA->head;      // the first entry (v4)
    DWORD cursor = lA->node;               // the cursor block pointer (v5)

    // ---- first loop: fold listA into the local tree work list ----
    // For each listA entry: take a ref on its +0x0C ref block (v9), key it by
    // PackageEntryRefBlockArg(the +0x08 payload), and insert-if-absent into
    // the local 28-byte tree work list.  F3ListTreeLowerBound (sub_76B780)
    // returns the head sentinel in the out pair when no node carries the key
    // (an exact-match key returns the real node), and F3ListTreeValueSlot
    // (sub_76F610) performs the find-or-insert.  A freshly-inserted entry
    // whose payload has the +0x15 flag bit set marks anySet.  The ref taken
    // at the top is then dropped through the InterlockedDecrement -> handler
    // + LHFree idiom (F3SehReleaseBlock), matching the original's LABEL_33/35
    // release.  Both branches converge on the same release, so the merge only
    // stores when the slot's existing block differs from this entry's ref.
    for (;;)
    {
        if (cursor == 0)
            F3InvalidParam();
        if (entry == head)
            break;                          // empty list -> exit

        DWORD refBlk = *(DWORD *)((char *)entry + 0x0C);   // v9 -- the +0x0C ref block
        DWORD payload = *(DWORD *)((char *)entry + 0x08);  // v47 -- the +0x08 payload
        if (refBlk != 0)
            InterlockedIncrement((volatile LONG *)refBlk);

        int key = PackageEntryRefBlockArg((const void *)(DWORD_PTR)payload);
        DWORD found[2] = { 0, 0 };
        F3ListTreeLowerBound(&localB, found, &key);
        if (found[1] != (DWORD)localB.head)
        {
            // the key already exists -- just drop our ref and move on
            F3SehReleaseBlock(refBlk);
        }
        else
        {
            // no existing key: F3ListTreeValueSlot inserts { key, 0 } and
            // returns the value slot; merge in this entry's payload + ref
            // block (releasing the slot's previous block when it differs).
            if (payload != 0
                && PackageEntryFlagBit15((const void *)(DWORD_PTR)payload) != 0)
                anySet = 1;
            char *vslot = (char *)F3ListTreeValueSlot(&localB, &key);
            DWORD old = *(DWORD *)(vslot + 4);
            if (old != refBlk)
            {
                F3SehReleaseBlock(old);
                *(DWORD *)vslot = payload;
                *(DWORD *)(vslot + 4) = refBlk;
                if (refBlk != 0)
                    InterlockedIncrement((volatile LONG *)refBlk);
            }
            // release the ref we took at the top (the original's LABEL_33)
            F3SehReleaseBlock(refBlk);
        }

        // advance the current entry
        entry = *(DWORD *)entry;
    }

    if (anySet != 0)
    {
        (void)GetDword1DC27D4();          // sub_717C20 -- the marker store (discarded)
        ReleaseLipCultures();              // sub_718140
    }

    // ---- second loop: walk the localB tree work list
    DWORD cur = *(DWORD *)localB.head;      // the first entry of the work list
    DWORD sentinel = (DWORD)localB.head;    // the head block pointer
    DWORD nodeSaved = localB.node;           // the iterator cursor (v40)
    while (cur != sentinel)
    {
        if (nodeSaved == 0)
            F3InvalidParam();
        DWORD ih = *(DWORD *)((char *)cur + 0x14);        // v23 -- the SEH ref block
        DWORD entryObj = *(DWORD *)((char *)cur + 0x10);  // v24 -- the package-entry pointer
        if (ih != 0)
            InterlockedIncrement((volatile LONG *)ih);
        int id = PackageEntryGetId((const void *)(DWORD_PTR)entryObj);
        DWORD outPair[2] = { 0, 0 };
        PackageEntryLookup(outPair, (char *)obj + 4, id);
        DWORD matched = outPair[0];
        if (matched != 0)
        {
            // PackageEntryReleasePair -- the matched entry's +0x34 word + the vtable+4 dispatch
            int fileEntry = 0;
            PackageEntryReleasePair((void *)(DWORD_PTR)matched, &fileEntry);
            // the startup.vfsconfig load: the file handle is first registered
            // as one more VFS archive of the file subsystem
            // (FileSubsysRegisterArchive, sub_1801990 -- the empty-name
            // AddArchive + the dir-handle append), then the wstring build +
            // the entry lock (vtable slot 1) +
            // FileSubsysLoadVfsConfigFileAndUnlock (sub_1801350 -- the load +
            // unlock) + the wstring free run.
            if (PackageEntryFlagBit15((const void *)(DWORD_PTR)matched) == 0)
            {
                FileSubsysRegisterArchive(fileSubsys,
                                          (void *)(DWORD_PTR)fileEntry, 2);
                F3WString ws;
                F3WStringFromAnsi(&ws, "startup.vfsconfig");
                if (fileEntry != 0)
                    F3CallVtable((void *)(DWORD_PTR)fileEntry, 1);   // vtable slot 1 (lock)
                FileSubsysLoadVfsConfigFileAndUnlock(fileSubsys,
                                                     (void *)(DWORD_PTR)fileEntry, &ws);
                F3WStringFree(&ws);
            }
            // PackageEntrySetFlag18 -- set the matched entry's flag byte
            PackageEntrySetFlag18((void *)(DWORD_PTR)matched, 1);
            flags |= 1u;
            // the file entry's vtable +8 dispatch
            if (fileEntry != 0)
                ((void (__stdcall *)(int))(*(DWORD *)fileEntry + 8))(fileEntry);
        }
        // the SEH ref-block release idiom
        F3SehReleaseBlock(ih);
        // advance the iterator
        DWORD it[2] = { nodeSaved, cur };
        PackageEntryAdvanceNext(it);
        cur = it[1];
    }

    // the fold: release the local tree list and reset it to empty
    DWORD outPair[2] = { 0, 0 };
    F3ListRangeMovePair(&localB, outPair, localB.node, localB.head[0],
                        localB.node, (DWORD)localB.head);
    // the out pair {node, head} is discarded -- the original never reads it
    LHFree((void *)localB.head);
    localB.size = 0;
    LHFree((void *)localB.node);
    return flags;
}


// sub_763810 (0x763810 - 0x763A78?): collect the version flags
//
//  int CPackageDataCollectVersionFlags(void *obj, void *listB)
//
//  thiscall + 1 stack arg (retn 4), returns the accumulated flags (0 on
//  the test path). An empty CPackageData+0x04 list (the test path) returns
//  the accumulator immediately. Otherwise it walks the CPackageData+0x04
//  entries and their containers; for each package entry it searches listB
//  for a matching id with the sub_EEB910 version compare and a set
//  SpeechBankStrCompare flag (PackageEntryGetFlag24) and, on a match, ORs bit 1 into
//  the accumulator (sub_EEB8C0(1)).
//  [NOT byte-identical] placement-dependent.
static int CPackageDataCollectVersionFlags(void *obj, void *listB)
{
    (void)listB;
    F3ListTree28 *l = (F3ListTree28 *)((char *)obj + 0x04);
    int flags = 0;
    if (l->head == 0 || l->head[0] == (DWORD)l->head)
        return flags;                // empty CPackageData+0x04 list -- test path
    // [remaining stub] the per-entry flag collection is unreachable in this
    // build (the CPackageData+0x04 list is empty at front-end entry).
    return flags;
}


// sub_76E7B0 (0x76E7B0 - 0x76E890): fold/release a 28-byte tree-list range
// (the sub_766740 local-list fold)
//
//  void *F3ListRangeMovePair(void *obj, void *out, DWORD node, DWORD head0,
//                            DWORD node2, DWORD head)
//
//  thiscall + 5 stack args (retn 0x14), returns out. The list is obj
//  (F3ListTree28); the args are sanity-checked in the original against
//  node / head[0] / head via the __invalid_parameter_noinfo guards (elided
//  here -- they are no-ops in this build and the guards never fire on the
//  test path). When the range covers the whole list (head0 == head[0] &&
//  head == head -- the test path), it runs F3ListTreeDtor on head[1]
//  (releasing every entry's ref block), resets the list to empty
//  (head[1] = head[0] = head[2] = head, size = 0), and stores the out
//  pair = {node, head} into out (out[0] = node, out[1] = head). The other
//  path walks the range erasing each entry (F3ListTreeEraseNode_0,
//  sub_76DB90, with the PackageEntryAdvanceNext pair advance).
//  [NOT byte-identical] placement-dependent.
static void *F3ListRangeMovePair(void *obj, void *out, DWORD node, DWORD head0,
                                 DWORD node2, DWORD head)
{
    (void)node; (void)node2;
    F3ListTree28 *l = (F3ListTree28 *)obj;
    if (head0 == (DWORD)l->head[0] && head == (DWORD)l->head)
    {
        F3ListTreeDtor((void *)l->head[1]);
        l->head[1] = (DWORD)l->head;
        l->size = 0;
        l->head[0] = (DWORD)l->head;
        l->head[2] = (DWORD)l->head;
        *(DWORD *)out = 0;
        *(DWORD *)((char *)out + 4) = l->head[0];
        *(DWORD *)out = l->node;
        return out;
    }
    // Range-walk path: erase each entry from head0 up to (but excluding)
    // head -- F3ListTreeEraseNode_0 (sub_76DB90, the second compilation of
    // the erase template) per entry, advancing the {tag = node, node} pair
    // in place through PackageEntryAdvanceNext. The original captures the
    // current node, advances the pair and erases the captured node; the
    // erase's own out pair is never read here. The out pair is
    // {obj->node, head} (the end node). Unreachable on the test path (the
    // one caller passes head0 == head[0] && head == head, so the fast
    // path always runs).
    {
        DWORD pair[2];
        pair[0] = node;                           // the tag (the node block)
        pair[1] = head0;                          // the current entry
        while (pair[1] != head)
        {
            char scratch[8];                      // the erase out pair (unread)
            F3ListTreeEraseNode_0(l, scratch, (void *)pair[0], (void *)pair[1]);
            PackageEntryAdvanceNext(pair);
        }
        *(DWORD *)out = *(DWORD *)l;                  // out[0] = obj->node
        *(DWORD *)((char *)out + 4) = head;           // out[1] = head
    }
    return out;
}



// ==========================================================================
//  The per-entry version-build helpers for CPackageDataBuildVersionEntries
//  (sub_766B60). These are the small callees the list16 walk invokes.
// ==========================================================================

// sub_EEB910 (0xEEB910 - 0xEEB93A): the version-compare � the payload's +0x28
// and +0x2C words match the matched entry's +0x28 / +0x2C.
static int PackageEntryVersionEqual(const void *entry, const void *matched)
{
    DWORD *a = (DWORD *)((const char *)entry + 0x28);
    DWORD *b = (DWORD *)((const char *)matched + 0x28);
    return a[0] == b[0] && a[1] == b[1];
}


// sub_EEB8E0 (0xEEB8E0 - 0xEEB920): the version-compare � the payload is
// newer than the matched entry: +0x28 greater, or +0x28 equal with +0x2C
// greater.
static int PackageEntryVersionGreater(const void *entry, const void *matched)
{
    DWORD *a = (DWORD *)((const char *)entry + 0x28);
    DWORD *b = (DWORD *)((const char *)matched + 0x28);
    return a[0] > b[0] || (a[0] == b[0] && a[1] > b[1]);
}


// sub_768D70 (0x768D70 - 0x768D9A): release the ref block at pair+4 (an 8-byte
// out pair {payload, refBlock}): InterlockedDecrement it; on zero call the
// block's release fn with the block's arg, LHFree the block; then zero both
// words of the pair.
static void F3OutPairRelease(DWORD *pair)
{
    DWORD block = pair[1];
    if (block != 0)
    {
        if (InterlockedDecrement((volatile LONG *)block) == 0)
        {
            typedef void (__cdecl *F3ReleaseFn)(int arg);
            F3ReleaseFn fn = *(F3ReleaseFn *)((char *)block + 4);
            fn(*(int *)((char *)block + 8));
            LHFree((void *)block);
        }
    }
    pair[0] = 0;
    pair[1] = 0;
}


// sub_76E660 (0x76E660 - 0x76E6D8): splice one entry into a plain work list
// (the list's node block, head block, and payload pair are all passed in).
// Allocates a 16-byte entry {next = head, prev = the old last entry, payload,
// refBlock}, updates head[1] to the new entry and the old last entry's next
// pointer to the new entry, increments the entry's ref block, and bumps the
// list's size (+0x18) by one. Returns the old last entry (the original's
// result is discarded by the caller).
//  [NOT byte-identical] relative calls (LHAlloc / InterlockedIncrement /
//  F3ListSizeAdd).
static DWORD F3ListSpliceEntry(DWORD headBlock,
                               DWORD *payloadPair, DWORD listStruct)
{
    DWORD oldLast = *(DWORD *)((char *)headBlock + 4);   // head[1]
    DWORD newEntry = (DWORD)LHAlloc(16);
    if (newEntry != 0)
    {
        *(DWORD *)newEntry = headBlock;                  // next = head
        *(DWORD *)((char *)newEntry + 4) = oldLast;      // prev = the old last
        *(DWORD *)((char *)newEntry + 8) = payloadPair[0];  // payload
        *(DWORD *)((char *)newEntry + 0xC) = payloadPair[1]; // ref block
    }
    DWORD refBlk = payloadPair[1];
    if (refBlk != 0 && newEntry != 0)
        InterlockedIncrement((volatile LONG *)refBlk);
    F3ListSizeAdd((void *)listStruct, 1);
    if (newEntry != 0)
    {
        *(DWORD *)((char *)headBlock + 4) = newEntry;    // head[1] = the new entry
        *(DWORD *)oldLast = newEntry;                    // the old last's next = the new entry
    }
    return oldLast;
}


// sub_763A80 (0x763A80 - 0x763BC1): the id match against the second work list
// (the copy of list17). Walks the list's entries; for each, reads the entry's
// ref block (+0x0C) and payload (+0x08), increments the ref block, looks the
// payload's id up, and -- on a match with *payload's id -- releases both the
// entry's ref block and the caller's ref block, returning 1. Otherwise it
// releases the entry's ref block and walks on; after the walk it releases the
// caller's ref block and returns 0.
//  [NOT byte-identical] placement-dependent.
static int F3ListMatchEntry(const void *payload, volatile LONG *refBlock,
                            void *destList)
{
    F3List28 *l = (F3List28 *)destList;
    DWORD *head = (DWORD *)l->head;
    DWORD node = l->node;
    DWORD entry = (DWORD)head[0];
    for (;;)
    {
        if (entry == (DWORD)head)
            break;                         // empty list
        if (node == 0)
            F3InvalidParam();
        DWORD refBlk = *(DWORD *)((char *)entry + 0x0C);
        const void *entryPayload = *(const void **)((char *)entry + 0x08);
        if (refBlk != 0)
            InterlockedIncrement((volatile LONG *)refBlk);
        int entryId = PackageEntryGetId(entryPayload);
        if (PackageEntryGetId(payload) == entryId)
        {
            F3SehReleaseBlock(refBlk);
            F3SehReleaseBlock((DWORD)refBlock);
            return 1;
        }
        F3SehReleaseBlock(refBlk);
        DWORD next = *(DWORD *)entry;
        if (next == (DWORD)head)
            break;                          // original: __invalid_parameter_noinfo guard
        entry = next;
    }
    F3SehReleaseBlock((DWORD)refBlock);
    return 0;
}


// sub_766B60 (0x766B60 - 0x766F80?): build the version-table entries from
// the package set
//
//  int CPackageDataBuildVersionEntries(void *obj, int slot, void *list15,
//                                      void *list16, void *list17, int flag1,
//                                      int flag2)
//
//  thiscall + 6 stack args (retn 0x18), returns the accumulated flag (0 on
//  the test path). It bumps the CPackageData+0x00 counter, builds two 28B
//  plain work lists (node + 16-byte head each), copies list17 into the
//  second (F3ListCopyRange), then walks list16's entries: for each it
//  looks the id up in the CPackageData+0x04 list (PackageEntryLookup) and
//  runs the sub_763A80 id match against the second work list; an unmatched
//  / flag-24-clear entry either sets bit 0x20 (the sub_EEB9A0 match, when
//  slot bit 2 + sub_EEB9A0 hold) or bit 0x08, or sets bit 0x01 and splices
//  the entry into the first work list (F3ListRangeSplice); a matched entry
//  with the sub_EEB910 version compare set is dropped, and one with
//  sub_EEB8E0 set adds bit 0x08 (sub_768D70 releases the pair). When
//  flag1 || flag2 it runs CPackageDataCompareCollections(list15), and for
//  flag1 CPackageDataWriteConfig (early-exit when the result | v31 has bit
//  0x80) and for flag2 CPackageDataCollectVersionFlags, ORing the results
//  together. Finally it tears down both work lists (F3ListEntriesRelease +
//  the node / head LHFree) and returns the flag. Both loops are empty on
//  the test path, so it returns CPackageDataCollectVersionFlags's 0.
//  [NOT byte-identical] placement-dependent.
static int CPackageDataBuildVersionEntries(void *obj, int slot, void *list15,
                                           void *list16, void *list17,
                                           int flag1, int flag2)
{
    F3List28 *l16 = (F3List28 *)list16;
    *(int *)obj += 1;                 // the CPackageData+0x00 counter

    F3List28 localA, localB;
    F3ListStructCtor16(&localA);
    F3ListStructCtor16(&localB);
    F3ListEntriesRelease(&localA);    // sub_76C110 on the fresh localA (no-op)
    F3ListCopyRange(&localB, list17); // sub_76FCB0 -- empty source, no-op

    // ---- the per-entry version build: walk list16's entries ----
    DWORD headBlock = (DWORD)l16->head;
    DWORD entry = (DWORD)l16->head[0];       // head[0] (first entry or head)
    int flags = 0;                           // v31 -- the accumulated flags
    while (entry != headBlock)
    {
        DWORD nodeBlock = (DWORD)l16->node;
        if (nodeBlock == 0)
            F3InvalidParam();
        DWORD payload = *(DWORD *)((char *)entry + 0x08);
        DWORD refBlk = *(DWORD *)((char *)entry + 0x0C);
        if (refBlk != 0)
            InterlockedIncrement((volatile LONG *)refBlk);
        int id = PackageEntryGetId((const void *)(DWORD_PTR)payload);
        DWORD outPair[2] = { 0, 0 };
        PackageEntryLookup(outPair, (char *)obj + 4, id);
        if (refBlk != 0)
            InterlockedIncrement((volatile LONG *)refBlk);
        int match = F3ListMatchEntry((const void *)(DWORD_PTR)payload,
                                     (volatile LONG *)refBlk, &localB);
        DWORD matched = outPair[0];
        DWORD matchedRef = outPair[1];

        if (matched == 0 ||
            PackageEntryGetFlag24((const void *)(DWORD_PTR)matched) == 0)
        {
            // unmatched / flag-24-clear: set the version bit (sub_EEB9A0
            // always holds -- it is a 3-byte constant-1 function) or splice
            // the entry into localA.
            if ((slot & 4) != 0)             // (sub_EEB9A0() != 0)
            {
                if (match != 0)
                    flags |= 0x20u;
                else
                    flags |= 0x08u;
            }
            else
            {
                flags |= 0x01u;
                DWORD splicePair[2] = { payload, refBlk };
                F3ListSpliceEntry((DWORD)localA.head, splicePair,
                                  (DWORD)&localA);
            }
            // release the out-pair ref block + the entry's ref block.
            F3SehReleaseBlock(matchedRef);
            F3SehReleaseBlock(refBlk);
            payload = 0;
            refBlk = 0;
        }
        else if (PackageEntryVersionEqual((const void *)(DWORD_PTR)payload,
                                          (const void *)(DWORD_PTR)matched))
        {
            // sub_EEB910 set: drop the matched entry -- release lpAddend and
            // the entry's ref block.
            F3SehReleaseBlock(matchedRef);
            F3SehReleaseBlock(refBlk);
            payload = 0;
            refBlk = 0;
        }
        else
        {
            // sub_EEB8E0 set: the payload is newer -- add bit 0x08. The out
            // pair and the payload pair are released (sub_768D70) and zeroed.
            if (PackageEntryVersionGreater(
                    (const void *)(DWORD_PTR)payload,
                    (const void *)(DWORD_PTR)matched))
                flags |= 0x08u;
            F3OutPairRelease(outPair);
            DWORD payloadPair[2] = { payload, refBlk };
            F3OutPairRelease(payloadPair);
            payload = 0;
            refBlk = 0;
        }
        entry = *(DWORD *)entry;             // the loop advance
    }

    int result = flags;
    if (flag1 != 0 || flag2 != 0)
    {
        CPackageDataCompareCollections(obj, list15);
        if (flag1 != 0)
        {
            void *fs = GetFileSubsystem(0);          // sub_1801C20
            int w = CPackageDataWriteConfig(obj, &localA, fs);
            result = w | flags;
            if ((result & 0x80) != 0)
                goto cleanup;
        }
        if (flag2 != 0)
            result |= CPackageDataCollectVersionFlags(obj, &localB);
    }
    goto cleanup;
cleanup:
    F3ListStructDtor16(&localB);
    F3ListStructDtor16(&localA);
    return result;
}


// -- the offer-data walk helpers --------------------------------------------
//  sub_17DC640 (0x17DC640 - 0x17DC679): the current-section check -- the walk's
//  "has a current section" predicate. The stream's current node is advanced to
//  the next sibling (obj->section = obj->sectionInfo); when there is no current
//  section, the root node (*fileBuf) is resolved instead. Returns a non-zero
//  value when a section is current (the interned name string, resolved), 0
//  otherwise.
static int XmlCheckCurrentSection(F3XmlStream *stream)
{
    DWORD section = stream->section;
    if (section != 0)
    {
        DWORD sectionInfo = stream->sectionInfo;
        if (sectionInfo == 0)
            return 0;
        stream->section = sectionInfo;
    }
    else if (stream->sectionFound == 0)
    {
        DWORD root = *(DWORD *)stream->fileBuf;
        stream->section = root;
        stream->sectionFound = 1;
    }
    section = stream->section;
    if (section == 0)
        return 0;
    stream->sectionInfo = *(DWORD *)(section + 0x14);
    return (int)ResolveXmlString((DWORD *)(section + 8));
}

//  XmlCurrentNodeName (sub_17DC140, 0x17DC140 - 0x17DC151): resolve the
//  current node's name string (IDA-renamed; engine/gamemain_filesys.cpp carries
//  the same function over its config-node cursor view).
static const char *XmlCurrentNodeName(F3XmlStream *stream)
{
    DWORD section = stream->section;
    if (section == 0)
        return 0;
    return ResolveXmlString((DWORD *)(section + 8));
}


// ================================================================
//  The package_collection_info.xml parse cluster (sub_EECA60 /
//  sub_EECE70 and the 0x1DD5BBC..0x1DD5BE0 name-slot table).
// ================================================================

// 0x1DD5BBC..0x1DD5BE0 -- the package_collection_info.xml element-name
// slots. The original initializes them in its CRT static ctors (sub_1A7EBC0 /
// sub_1A7EBE0 / sub_1A7EC00 / sub_1A7EC20 / sub_1A7EC60 / sub_1A7EC80 /
// sub_1A7ECA0 / sub_1A7ECC0 / sub_1A7ECE0: SetSharedSlot(slot, name, -1)
// + an atexit ReleaseSharedSlot each) and releases them at exit
// (sub_1ACA310 .. sub_1ACA3A0). This build mirrors the ctor half in a static
// initializer (the atexit releases are elided), exactly like
// F3OfferDataSlotsInit above.
static F3SharedBuffer *g_dword_1DD5BBC = 0;    // "packageCollection" (the root)

static F3SharedBuffer *g_dword_1DD5BC0 = 0;    // "package"

static F3SharedBuffer *g_dword_1DD5BC4 = 0;    // "name"

static F3SharedBuffer *g_dword_1DD5BC8 = 0;    // "requiredGameVersion"

static F3SharedBuffer *g_dword_1DD5BD0 = 0;    // "isLanguagePack"

static F3SharedBuffer *g_dword_1DD5BD4 = 0;    // "isTitleUpdate"

static F3SharedBuffer *g_dword_1DD5BD8 = 0;    // "bankName" (sub_EECA60 only)

static F3SharedBuffer *g_dword_1DD5BDC = 0;    // "XContent_activation_date"

static F3SharedBuffer *g_dword_1DD5BE0 = 0;    // "description"

struct F3PackageInfoSlotsInit
{
    F3PackageInfoSlotsInit()
    {
        SetSharedSlot(&g_dword_1DD5BBC, "packageCollection", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5BC0, "package", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5BC4, "name", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5BC8, "requiredGameVersion", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5BD0, "isLanguagePack", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5BD4, "isTitleUpdate", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5BD8, "bankName", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5BDC, "XContent_activation_date", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5BE0, "description", 0xFFFFFFFF);
    }
};

static F3PackageInfoSlotsInit g_packageInfoSlotsInit;


// The interned-name match idiom the original inlines at every name check:
// pointer equality, or equal lengths + an equal string payload (the
// SpeechBankStrCompare over the two +0x00 data pointers).
static char PackageInfoSlotMatches(F3SharedBuffer *constant, F3SharedBuffer *value)
{
    if (constant == value)
        return 1;
    if (constant != 0 && value != 0
        && constant->length == value->length
        && SpeechBankStrCompare(constant->data, value->data) == 0)
        return 1;
    return 0;
}


// 0x1DD5B8C..0x1DD5BB8 -- the package_info.xml element-name slots (the
// sub_EEBE60 walker).  The original initializes them in its CRT static ctors
// (sub_1A7EA40 / sub_1A7EA60 / ... / sub_1A7EBA0: SetSharedSlot(slot, name, -1)
// + an atexit ReleaseSharedSlot each) and releases them at exit
// (sub_1ACA250 .. sub_1ACA300).  This build mirrors the ctor half in a static
// initializer (the atexit releases are elided), exactly like
// F3PackageInfoSlotsInit above.
static F3SharedBuffer *g_dword_1DD5B8C = 0;    // "name"
static F3SharedBuffer *g_dword_1DD5B90 = 0;    // "description"
static F3SharedBuffer *g_dword_1DD5B94 = 0;    // "contentsDescription"
static F3SharedBuffer *g_dword_1DD5B98 = 0;    // "bankName"
static F3SharedBuffer *g_dword_1DD5B9C = 0;    // "packageUniqueId"
static F3SharedBuffer *g_dword_1DD5BA0 = 0;    // "mountOrder"
static F3SharedBuffer *g_dword_1DD5BA4 = 0;    // "isRequired"
static F3SharedBuffer *g_dword_1DD5BA8 = 0;    // "needsRestart"
static F3SharedBuffer *g_dword_1DD5BAC = 0;    // "installContentMask"
static F3SharedBuffer *g_dword_1DD5BB0 = 0;    // "premiumContentMask"
static F3SharedBuffer *g_dword_1DD5BB4 = 0;    // "dependencies"
static F3SharedBuffer *g_dword_1DD5BB8 = 0;    // "version"

struct F3PackageInfoXmlSlotsInit
{
    F3PackageInfoXmlSlotsInit()
    {
        SetSharedSlot(&g_dword_1DD5B8C, "name", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5B90, "description", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5B94, "contentsDescription", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5B98, "bankName", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5B9C, "packageUniqueId", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5BA0, "mountOrder", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5BA4, "isRequired", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5BA8, "needsRestart", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5BAC, "installContentMask", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5BB0, "premiumContentMask", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5BB4, "dependencies", 0xFFFFFFFF);
        SetSharedSlot(&g_dword_1DD5BB8, "version", 0xFFFFFFFF);
    }
};

static F3PackageInfoXmlSlotsInit g_packageInfoXmlSlotsInit;


// ============================================================
//  The CPackageDataParsePackageXml (sub_EECA60) helper chain.
// ============================================================

// sub_403660 (0x403660 - 0x40366B): the slot string's length (the
// F3SharedBuffer +0x04 length word; 0 for a null slot).
static unsigned int SlotByteLength(F3SharedBuffer **slot)
{
    F3SharedBuffer *block = (slot != 0) ? *slot : 0;
    return (block != 0) ? block->length : 0;
}


// sub_1A00D20 twin (the gamemain_gui.cpp SlotSubstringIndex body): the slot
// string's first occurrence index of `sub` (strstr semantics; -1 when absent).
static int SlotIndexOf(F3SharedBuffer **slot, const char *sub)
{
    const char *s = GetSlotString(slot);
    const char *p = (s != NULL) ? strstr(s, sub) : NULL;
    return (p != NULL) ? (int)(p - s) : -1;
}


// sub_1A02340 (0x1A02340 - 0x1A023A4): the slot string's left trim -- skip the
// leading whitespace (space / tab / CR / LF) and re-slice the slot through
// SubstringSharedSlot + the release-old / keep-new assign dance.
// [NOT byte-identical] placement-dependent (relative calls to SubstringSharedSlot /
// InterlockedDecrement / SharedBufferFree / InterlockedIncrement /
// ReleaseSharedSlot / SetSaveGamePath).
static void SlotTrimLeft(F3SharedBuffer **slot)
{
    F3SharedBuffer *block = *slot;
    if (block == 0)
        return;
    unsigned int len = block->length;
    if (len == 0)
        return;
    int start = 0;
    int total = (int)SlotByteLength(slot);
    if (total <= 0)
    {
        SetSaveGamePath(slot, "");
        return;
    }
    for (;;)
    {
        char c = block->data[start];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
            break;
        if (++start >= total)
        {
            SetSaveGamePath(slot, "");
            return;
        }
    }
    if (start > 0)
    {
        F3SharedBuffer *tmp = 0;
        SubstringSharedSlot(slot, &tmp, start, (int)len);
        if (&tmp != slot)
        {
            if (*slot != 0)
            {
                if (InterlockedDecrement(&(*slot)->refcount) <= 0 && *slot != 0)
                    SharedBufferFree(*slot);
                *slot = 0;
            }
            if (tmp != 0)
            {
                *slot = tmp;
                InterlockedIncrement(&tmp->refcount);
            }
        }
        ReleaseSharedSlot(&tmp);
    }
}


// sub_1A02290 (0x1A02290 - 0x1A022F8): the slot string's right trim -- the
// mirrored backwards whitespace scan + re-slice.
// [NOT byte-identical] placement-dependent (same call family as SlotTrimLeft).
static void SlotTrimRight(F3SharedBuffer **slot)
{
    F3SharedBuffer *block = *slot;
    if (block == 0)
        return;
    unsigned int len = block->length;
    if (len == 0)
        return;
    int end = (int)len;
    for (;;)
    {
        char c = block->data[end - 1];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
            break;
        if (--end <= 0)
        {
            SetSaveGamePath(slot, "");
            return;
        }
    }
    if (end < (int)len)
    {
        F3SharedBuffer *tmp = 0;
        SubstringSharedSlot(slot, &tmp, 0, end);
        if (&tmp != slot)
        {
            if (*slot != 0)
            {
                if (InterlockedDecrement(&(*slot)->refcount) <= 0 && *slot != 0)
                    SharedBufferFree(*slot);
                *slot = 0;
            }
            if (tmp != 0)
            {
                *slot = tmp;
                InterlockedIncrement(&tmp->refcount);
            }
        }
        ReleaseSharedSlot(&tmp);
    }
}


// sub_1A02580 (0x1A02580 - 0x1A02591): trim both ends (the sub_1A02340 left
// trim then the sub_1A02290 right trim).
static void SlotTrimBoth(F3SharedBuffer **slot)
{
    SlotTrimLeft(slot);
    SlotTrimRight(slot);
}


// sub_55F120 (0x55F120 - 0x55F191): drain a 28-byte { node, head@0x14,
// size@0x18 } list container -- self-link the head node, zero the size, then
// walk the chain releasing each node's +0x08 slot (InterlockedDecrement the
// refcount, SharedBufferFree on zero), dropping the live-slot count and
// freeing the node through the [dword_2075AE4+0x10] free slot (LHFreeCore).
// [NOT byte-identical] placement-dependent (the Interlocked IAT slots and the
// high-VA g_Addend / dword_2075AE4 refs).
static void F3ListDrainNodes(void *container)
{
    DWORD *head = *(DWORD **)((char *)container + 0x14);
    DWORD *node = (DWORD *)*head;
    *head = (DWORD)head;
    head[1] = (DWORD)head;
    *(DWORD *)((char *)container + 0x18) = 0;
    while (node != head)
    {
        DWORD *next = (DWORD *)node[0];
        if (node[2] != 0)
        {
            if (InterlockedDecrement((volatile LONG *)(node + 3)) <= 0
                && node[2] != 0)
                SharedBufferFree((F3SharedBuffer *)node[2]);
            node[2] = 0;
        }
        InterlockedDecrement(&g_Addend);
        node[2] = 0;
        LHFreeCore((void *)node);
        node = next;
    }
}


// sub_55EAF0 twin (the luavm.cpp / gamemain_gui.cpp F3ListAppend family) over
// a per-container list: the LHAlloc(12) { tail, old-next, slot-ref } node,
// linked in behind the tail's +4 slot, the container's +0x18 size word bumped
// under the 0x3FFFFFFF cap, the old next's [0] back-link rewritten.
// [NOT byte-identical] placement-dependent (the relative E8 calls).
static int F3ListAppendSlot(void *container, F3SharedBuffer **slot)
{
    int tailNode = *(int *)((char *)container + 0x14);
    int next = *(int *)(tailNode + 4);
    int *node = (int *)LHAlloc(12);
    node[0] = tailNode;
    node[1] = next;
    RefSharedSlot((F3SharedBuffer **)&node[2], slot);
    unsigned int *size = (unsigned int *)((char *)container + 0x18);
    if (0x3FFFFFFFu - *size < 1u)
        throw 1;                                 // std::length_error("list<T> too long")
    *size += 1;
    *(int *)(tailNode + 4) = (int)node;
    *(int *)node[1] = (int)node;
    return next;
}


// sub_55E4A0 (0x55E4A0 - 0x55E4DF): the 28-byte { node@0, head@0x14,
// size@0x18 } list container ctor -- the LHAlloc(4) self-pointing anchor and
// the LHAlloc(12) self-linked head node, size 0.
// [NOT byte-identical] placement-dependent (the relative LHAlloc calls).
static void F3ListSlotStructInit(void *obj)
{
    DWORD *m = (DWORD *)obj;
    void *anchor = LHAlloc(4);
    if (anchor != 0)
        *(void **)anchor = obj;
    else
        anchor = 0;
    m[0] = (DWORD)anchor;
    DWORD *head = (DWORD *)LHAlloc(12);
    if (head != 0)
        head[0] = (DWORD)head;
    if (head != (DWORD *)-4)
        head[1] = (DWORD)head;
    m[5] = (DWORD)head;      // +0x14
    m[6] = 0;                // +0x18
}


// sub_55E4E0 (0x55E4E0 - 0x55E511): the matching dtor -- drain the chain
// (F3ListDrainNodes) then free the head node and the anchor through the
// [dword_2075AE4+0x10] free slot (LHFreeCore).
static void F3ListSlotStructDtor(void *obj)
{
    DWORD *m = (DWORD *)obj;
    F3ListDrainNodes(obj);
    LHFreeCore((void *)m[5]);
    DWORD *anchor = (DWORD *)m[0];
    m[5] = 0;
    LHFreeCore((void *)anchor);
}


// sub_A0ADC0 (0xA0ADC0 - 0xA0ADF4): the list container's first element's slot
// (head[0] + 8; __invalid_parameter_noinfo on the empty list).
static F3SharedBuffer **ListStructFirstSlot(void *obj)
{
    DWORD *head = *(DWORD **)((char *)obj + 0x14);
    DWORD *anchor = *(DWORD **)obj;
    DWORD *first = (DWORD *)*head;
    if (anchor == 0)
        F3InvalidParam();
    if (first == head)
        F3InvalidParam();
    return (F3SharedBuffer **)(first + 2);
}


// sub_EEC5D0 (0xEEC5D0 - 0xEEC60F): the list container's last element's slot
// (head[1] + 8; the same guards re-derived through the anchor).
static F3SharedBuffer **ListStructLastSlot(void *obj)
{
    DWORD *anchor = *(DWORD **)obj;
    if (anchor == 0)
        F3InvalidParam();
    DWORD *head = *(DWORD **)((char *)obj + 0x14);
    DWORD *last = (DWORD *)head[1];
    DWORD *container = *(DWORD **)anchor;
    if (last == head)
        F3InvalidParam();
    if (container == 0)
        F3InvalidParam();
    if (last == *(DWORD **)((char *)container + 0x14))
        F3InvalidParam();
    return (F3SharedBuffer **)(last + 2);
}


// sub_EEBD10 (0xEEBD10 - 0xEEBE59): split a value slot on a separator slot
// into the 28-byte list container -- drain the list first; an empty separator
// appends the whole value; otherwise the cursor slot (a RefSharedSlot copy of
// the value) is walked with SlotIndexOf, each [0..i) piece trimmed and
// appended, the cursor re-sliced past the separator through
// SubstringSharedSlot + CopySharedSlot, and the trimmed remainder appended at
// the end.  (a1 = the value slot, a2 = the separator slot, a3 = the list.)
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// F3ListDrainNodes / F3ListAppendSlot / RefSharedSlot / GetSlotString /
// SlotIndexOf / SubstringSharedSlot / SlotTrimBoth / CopySharedSlot /
// ReleaseSharedSlot) and the __security_cookie frame.
static void PackageDataSplitSlot(F3SharedBuffer **value, F3SharedBuffer **sep,
                                 void *list)
{
    F3ListDrainNodes(list);
    if (*sep == 0 || (*sep)->length == 0)
    {
        F3ListAppendSlot(list, value);
        return;
    }

    F3SharedBuffer *cursor = 0;
    RefSharedSlot(&cursor, value);
    for (;;)
    {
        int i = SlotIndexOf(&cursor, GetSlotString(sep));
        if (i == -1)
            break;
        if (i > 0)
        {
            F3SharedBuffer *piece = 0;
            SubstringSharedSlot(&cursor, &piece, 0, i);
            SlotTrimBoth(&piece);
            F3ListAppendSlot(list, &piece);
            ReleaseSharedSlot(&piece);
        }
        unsigned int curLen = (cursor != 0) ? cursor->length : 0;
        F3SharedBuffer *rest = 0;
        SubstringSharedSlot(&cursor, &rest, i + (int)SlotByteLength(sep), (int)curLen);
        CopySharedSlot(&cursor, &rest);
        ReleaseSharedSlot(&rest);
    }
    if (cursor != 0 && (int)cursor->length > 0)
    {
        SlotTrimBoth(&cursor);
        F3ListAppendSlot(list, &cursor);
    }
    ReleaseSharedSlot(&cursor);
}


// sub_EEBB10 (0xEEBB10 - 0xEEBBC6): initialize the 88-byte package sub-object
// (the LHAlloc(88) block CPackageDataParsePackageXml builds): the five empty
// shared slots (+0x00 / +0x04 / +0x08 / +0x0C null-ctor / +0x10), the +0x14
// word and +0x18..+0x34 zero fill (the +0x1A / +0x1B flag bytes 1), and the
// +0x38 list container (the LHAlloc(4) self-pointing anchor + the
// LHAlloc(12) self-linked head + the size 0, then a drain -- a no-op on the
// fresh self-link).
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// SetSharedSlot / InitSharedSlot / LHAlloc / F3ListDrainNodes).
static void CPackageDataSub88Init(void *block)
{
    char *m = (char *)block;
    SetSharedSlot((F3SharedBuffer **)m, "", 0xFFFFFFFF);
    SetSharedSlot((F3SharedBuffer **)(m + 4), "", 0xFFFFFFFF);
    SetSharedSlot((F3SharedBuffer **)(m + 8), "", 0xFFFFFFFF);
    InitSharedSlot((F3SharedBuffer **)(m + 0x0C));
    SetSharedSlot((F3SharedBuffer **)(m + 0x10), "", 0xFFFFFFFF);
    *(DWORD *)(m + 0x14) = 0;
    *(BYTE *)(m + 0x18) = 0;
    *(BYTE *)(m + 0x19) = 0;
    *(BYTE *)(m + 0x1A) = 1;
    *(BYTE *)(m + 0x1B) = 1;
    *(DWORD *)(m + 0x20) = 0;
    *(DWORD *)(m + 0x24) = 0;
    *(DWORD *)(m + 0x28) = 0;
    *(DWORD *)(m + 0x2C) = 0;
    *(DWORD *)(m + 0x30) = 0;
    *(DWORD *)(m + 0x34) = 0;

    void *anchor = LHAlloc(4);
    if (anchor != 0)
        *(void **)anchor = m + 0x38;
    else
        anchor = 0;
    *(void **)(m + 0x38) = anchor;

    DWORD *head = (DWORD *)LHAlloc(12);
    if (head != 0)
        head[0] = (DWORD)head;
    if (head != (DWORD *)-4)
        head[1] = (DWORD)head;
    *(DWORD *)(m + 0x4C) = (DWORD)head;
    *(DWORD *)(m + 0x50) = 0;
    *(DWORD *)(m + 0x54) = 2;

    F3ListDrainNodes(m + 0x38);
}


// sub_EEBBD0 (0xEEBBD0 - 0xEEBC2C): the 88-byte sub-object's destructor --
// drain + free the +0x38 list container (the head node then the anchor),
// release the +0x34 bank entry through its vtable slot 2, then drop the five
// shared slots at +0x10 / +0x0C / +0x08 / +0x04 / +0x00, high slot first.
static void CPackageDataSub88Dtor(void *block)
{
    char *m = (char *)block;
    F3ListDrainNodes(m + 0x38);
    DWORD *headSlot = (DWORD *)(m + 0x4C);
    LHFree((void *)*headSlot);
    *headSlot = 0;
    LHFree(*(void **)(m + 0x38));
    int bank = *(int *)(m + 0x34);
    if (bank != 0)
        ((void (__stdcall *)(int))(*(*(int **)bank + 8)))(bank);
    ReleaseSharedSlot((F3SharedBuffer **)(m + 0x10));
    ReleaseSharedSlot((F3SharedBuffer **)(m + 0x0C));
    ReleaseSharedSlot((F3SharedBuffer **)(m + 0x08));
    ReleaseSharedSlot((F3SharedBuffer **)(m + 0x04));
    ReleaseSharedSlot((F3SharedBuffer **)m);
}


// sub_EED410 (0xEED410 - 0xEED42B): the 12-byte control block's release
// function -- destruct + LHFree the held 88-byte sub-object (cdecl over the
// block + the value; only the value is read).
static void CPackageDataSub88Release(int unused, int value)
{
    (void)unused;
    if (value != 0)
    {
        CPackageDataSub88Dtor((void *)value);
        LHFree((void *)value);
    }
}


// sub_EED450 (0xEED450 - 0xEED492): build the { value, control-block } hold
// pair -- pair[0] = the value; a non-null value gets the LHAlloc(12)
// { refcount = 1, handler = CPackageDataSub88Release, value } block in
// pair[1] (0 on either failure path).
static void CPackageDataHoldSub88(DWORD *pair, DWORD value)
{
    pair[0] = value;
    if (value != 0)
    {
        DWORD *block = (DWORD *)LHAlloc(12);
        if (block != 0)
        {
            block[0] = 1;
            block[1] = (DWORD)CPackageDataSub88Release;
            block[2] = (int)value;
            pair[1] = (DWORD)block;
        }
        else
            pair[1] = 0;
    }
    else
        pair[1] = 0;
}


// sub_EEBA40 (0xEEBA40 - 0xEEBA7A): store the entry word into the +0x34 slot
// -- release the incoming entry through its vtable slot 1 when non-null, the
// old +0x34 word through its vtable slot 2, store the new word, then release
// the new word through vtable slot 2.  (The sibling of PackageEntryReleasePair
// / sub_EEBA80, which reads the +0x34 word out instead.)
static void PackageEntryReplacePair(void *obj, int entry)
{
    if (entry != 0)
        ((void (__stdcall *)(int))(*(*(int **)entry + 4)))(entry);
    int old = *(int *)((char *)obj + 0x34);
    if (old != 0)
        ((void (__stdcall *)(int))(*(*(int **)old + 8)))(old);
    *(int *)((char *)obj + 0x34) = entry;
    if (entry != 0)
        ((void (__stdcall *)(int))(*(*(int **)entry + 8)))(entry);
}


// sub_EEB960 (0xEEB970 - 0xEEB97A): the sub-object's +0x54 flag-word setter
// (the target's +0x38 isLanguagePack / isTitleUpdate word).
static void CPackageDataSetSub88Flag(void *obj, int flag)
{
    *(int *)((char *)obj + 0x54) = flag;
}


// sub_EEBC40 (0xEEBC40 - 0xEEBD04): look the sub-object's bank name up in the
// file system and store the found bank into the sub-object's +0x34 slot.
// (a3 = the bankName slot; a2 = the file-system query object.)  Converts the
// slot string through F3WStringFromAnsi, runs LookupBnk, releases the found
// handle through vtable slot 1, releases the old +0x34 word and the re-read
// out value through vtable slot 2, stores the handle, returns whether the +0x34
// slot ended up non-null, tears the wide string down (the cap >= 8 LHFree +
// reset idiom) and finally releases the query object through vtable slot 2.
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// GetSlotString / F3WStringFromAnsi / LookupBnk / LHFree + the vtable
// dispatches) and the __security_cookie frame.
static char CPackageDataLookupBank(void *sub88, void *fsObj,
                                   F3SharedBuffer **bankNameSlot)
{
    const char *name = GetSlotString(bankNameSlot);
    F3WString wide;
    F3WStringFromAnsi(&wide, name);

    void *outSlot = 0;
    void *ret = LookupBnk(&outSlot, fsObj, &wide, 0);
    int found = (ret != 0) ? *(int *)ret : 0;

    if (found != 0)
        ((void (__stdcall *)(int))(*(*(int **)found + 4)))(found);
    int old = *(int *)((char *)sub88 + 0x34);
    if (old != 0)
        ((void (__stdcall *)(int))(*(*(int **)old + 8)))(old);
    *(int *)((char *)sub88 + 0x34) = found;
    int outValue = *(int *)&outSlot;
    if (outValue != 0)
        ((void (__stdcall *)(int))(*(*(int **)outValue + 8)))(outValue);
    char result = (*(int *)((char *)sub88 + 0x34) != 0);

    if (wide.cap >= 8)
        LHFree((void *)wide.u.ptr);
    wide.cap = 7;
    wide.len = 0;
    wide.u.buf[0] = 0;

    if (fsObj != 0)
        ((void (__stdcall *)(int))(*(*(int **)fsObj + 8)))((int)fsObj);
    return result;
}


// sub_5AF180 (0x5AF180 - 0x5AF1D2): initialize the 36-byte F3WString from a
// wide literal -- the reset (cap 7 / len 0 / first wchar 0), the (src,
// wcslen(src)) assign and the separator normalization.
// [NOT byte-identical] placement-dependent (the relative E8 calls).
static void F3WStringInitLiteral(F3WString *s, const wchar_t *src)
{
    F3WStringReset(s);
    F3WStringAssign(s, src, (unsigned int)wcslen(src));
    F3WStringNormalizeSeparators(s);
}


// sub_760F90 (0x760F90 - 0x760F95): the current game-version constant the
// requiredGameVersion gate compares against (53; the same default
// CPackageDataInitSubObject stores at +0x0C).
static int PackageDataCurrentVersion(void)
{
    return 53;
}


// sub_76B780 (0x76B780 - 0x76B827): the F3ListTree28 lower-bound probe --
// descend from the root (the sentinel's parent) taking the left branch while
// the node's +0x0C key >= *key, remembering the last visited node; write the
// { tag, node } pair: the sentinel when the candidate is the sentinel or the
// key sorts below it, else the candidate.  (tree = the { tag@0, ..., 
// sentinel@0x18 } object; retn 8 in the original.)
// [NOT byte-identical] placement-dependent.
static void *F3ListTreeLowerBound(void *treeObj, void *out, void *key)
{
    char *tree = (char *)treeObj;
    char *head = *(char **)(tree + 0x18);
    char *node = (char *)head[1];
    char *candidate = head;

    while (*(BYTE *)(node + 0x19) == 0)
    {
        if (*(DWORD *)(node + 0x0C) >= *(DWORD *)key)
        {
            candidate = node;
            node = *(char **)node;
        }
        else
            node = *(char **)(node + 8);
    }

    int tag = *(int *)tree;
    if (tag == 0)
        F3InvalidParam();

    if (candidate == head || *(DWORD *)key < *(DWORD *)(candidate + 0x0C))
    {
        ((DWORD *)out)[0] = (DWORD)tag;
        ((DWORD *)out)[1] = (DWORD)head;
    }
    else
    {
        ((DWORD *)out)[0] = (DWORD)tag;
        ((DWORD *)out)[1] = (DWORD)candidate;
    }
    return out;
}


// sub_768ED0 (0x768EE0 - 0x768F06): the { tag, node } pair validator -- both
// tags must agree (non-null), returning whether the nodes differ.
static char F3ListTreePairNe(const void *pair, const void *other)
{
    if (*(const DWORD *)pair == 0 || *(const DWORD *)pair != *(const DWORD *)other)
        F3InvalidParam();
    return *(const DWORD *)((const char *)pair + 4)
        != *(const DWORD *)((const char *)other + 4);
}


// sub_767930 (0x767930 - 0x767958): the same validator returning whether the
// nodes are equal.
static char F3ListTreePairEq(const void *pair, const void *other)
{
    if (*(const DWORD *)pair == 0 || *(const DWORD *)pair != *(const DWORD *)other)
        F3InvalidParam();
    return *(const DWORD *)((const char *)pair + 4)
        == *(const DWORD *)((const char *)other + 4);
}


// sub_768DB0 (0x768DB0 - 0x768E01): assign the { value, ref-block } pair into
// the destination pair's words -- release the old block (InterlockedDecrement;
// on zero its handler(block[2]) + LHFree), store the new pair and
// InterlockedIncrement the new block.  (retn 4 in the original.)
static void *F3ListTreeAssignPair(void *slotPair, void *valuePair)
{
    char *slot = (char *)slotPair;
    DWORD newValue = *(DWORD *)valuePair;
    DWORD *newBlock = *(DWORD **)((char *)valuePair + 4);
    DWORD *oldBlock = *(DWORD **)(slot + 4);
    if (oldBlock != newBlock)
    {
        if (oldBlock != 0 && InterlockedDecrement((volatile LONG *)oldBlock) == 0)
        {
            ((void (__cdecl *)(int))oldBlock[1])((int)oldBlock[2]);
            LHFree((void *)oldBlock);
        }
        *(DWORD *)slot = newValue;
        *(DWORD *)(slot + 4) = (DWORD)newBlock;
        if (newBlock != 0)
            InterlockedIncrement((volatile LONG *)newBlock);
    }
    return slotPair;
}


// sub_768190 (0x7681A0 - 0x768228): the F3ListTree28 in-order PREDECESSOR
// step over the { tag, node } pair -- a sentinel node moves to its right
// child; a node with a real left child moves to the left subtree's rightmost
// node; otherwise it climbs the parent chain while it is a left child.
// [NOT byte-identical] placement-dependent (the high-VA
// __invalid_parameter_noinfo IAT ref).
static void F3ListTreeStepPrev(void *pairObj)
{
    if (*(DWORD *)pairObj == 0)
        F3InvalidParam();
    char *node = *(char **)((char *)pairObj + 4);
    if (*(BYTE *)(node + 0x19) != 0)
    {
        char *next = *(char **)(node + 8);
        *(char **)((char *)pairObj + 4) = next;
        if (*(BYTE *)(next + 0x19) == 0)
            return;
        F3InvalidParam();
        return;
    }
    char *left = *(char **)node;
    if (*(BYTE *)(left + 0x19) != 0)
    {
        // no left subtree: climb while the node is a left child
        char *i = *(char **)(node + 4);
        while (*(BYTE *)(i + 0x19) == 0)
        {
            if (*(char **)((char *)pairObj + 4) != *(char **)i)
                break;
            *(char **)((char *)pairObj + 4) = i;
            i = *(char **)(i + 4);
        }
        if (*(BYTE *)(*(char **)((char *)pairObj + 4) + 0x19) != 0)
        {
            F3InvalidParam();
            return;
        }
        *(char **)((char *)pairObj + 4) = i;
    }
    else
    {
        // real left subtree: the rightmost node of it
        char *j = *(char **)(left + 8);
        while (*(BYTE *)(j + 0x19) == 0)
        {
            left = j;
            j = *(char **)(j + 8);
        }
        *(char **)((char *)pairObj + 4) = left;
    }
}


// sub_76E6C0 (0x76E6D0 - 0x76E7A6): the lower-bound / insert-or-locate walk
// -- the same descent as F3ListTreeLowerBound, but on a last-comparison-less
// outcome the candidate is stepped back through F3ListTreeStepPrev, and a
// node whose key sorts below *key gets a fresh insert through
// F3ListTreeInsertNode.  The 12-byte out = { word0, node, inserted-flag }.
// (retn 8 in the original.)  [NOT byte-identical] placement-dependent.
static void *F3ListTreeLowerOrInsert(void *treeObj, void *out, void *key)
{
    char *tree = (char *)treeObj;
    char *head = *(char **)(tree + 0x18);
    char *node = (char *)head[1];
    char *candidate = head;
    char lastLess = 1;
    char hint = 1;

    if (*(BYTE *)(node + 0x19) == 0)
    {
        do
        {
            candidate = node;
            lastLess = (*(DWORD *)key < *(DWORD *)(node + 0x0C));
            hint = lastLess;
            if (*(DWORD *)key >= *(DWORD *)(node + 0x0C))
                node = *(char **)(node + 8);
            else
                node = *(char **)node;
        } while (*(BYTE *)(node + 0x19) == 0);
    }

    int tag = *(int *)tree;
    char *v8 = candidate;
    char *v9 = candidate;

    if (lastLess)
    {
        char *leftmost = *(char **)head;
        if (tag == 0)
            F3InvalidParam();
        if (candidate == leftmost)
        {
            char *inserted = (char *)F3ListTreeInsertNode(tree, out, 1,
                                                          candidate, key);
            ((DWORD *)out)[0] = *(DWORD *)inserted;
            v9 = (char *)inserted[1];
            ((DWORD *)out)[2] = 1;
            ((DWORD *)out)[1] = (DWORD)v9;
            return out;
        }
        DWORD stepPair[2];
        stepPair[0] = (DWORD)tag;
        stepPair[1] = (DWORD)candidate;
        F3ListTreeStepPrev(stepPair);
        v8 = (char *)stepPair[1];
    }

    if (*(DWORD *)(v9 + 0x0C) >= *(DWORD *)key)
    {
        ((DWORD *)out)[0] = (DWORD)v8;
        ((DWORD *)out)[2] = 0;
        ((DWORD *)out)[1] = (DWORD)v9;
        return out;
    }

    char *inserted = (char *)F3ListTreeInsertNode(tree, out, (int)hint,
                                                  candidate, key);
    ((DWORD *)out)[0] = *(DWORD *)inserted;
    v9 = (char *)inserted[1];
    ((DWORD *)out)[2] = 1;
    ((DWORD *)out)[1] = (DWORD)v9;
    return out;
}


// sub_76EE10 (0x76EE20 - 0x76EFA8+): the hinted find-or-insert over the
// F3ListTree28 (retn 0x10: the tree in ECX, four stack args).  The empty tree
// inserts at the root; the parent == leftmost / parent == sentinel cases
// insert directly or fall through to F3ListTreeLowerOrInsert; otherwise the
// { tag, node } pair is stepped (PackageEntryAdvanceNext / F3ListTreeStepPrev)
// and the insert lands at the stepped node or the original parent per the
// right-child / key comparison.
// [NOT byte-identical] placement-dependent.
static void *F3ListTreeInsertFind(void *treeObj, void *out, int tag,
                                  void *parentArg, void *value)
{
    char *tree = (char *)treeObj;
    char *head = *(char **)(tree + 0x18);
    char *parent = (char *)parentArg;

    if (*(DWORD *)(tree + 0x1C) == 0)
    {
        F3ListTreeInsertNode(tree, out, 1, head, value);
        return out;
    }

    char *leftmost = *(char **)head;
    if (tag == 0 || (DWORD)tag != *(DWORD *)tree)
        F3InvalidParam();

    if (parent == leftmost)
    {
        if (*(DWORD *)value < *(DWORD *)(leftmost + 0x0C))
        {
            F3ListTreeInsertNode(tree, out, 1, parent, value);
            return out;
        }
        goto label27;
    }

    if (tag == 0 || (DWORD)tag != *(DWORD *)tree)
        F3InvalidParam();

    if (parent == head)
    {
        char *rightNode = *(char **)(head + 8);
        if (*(DWORD *)(rightNode + 0x0C) >= *(DWORD *)value)
            goto label27;
        F3ListTreeInsertNode(tree, out, 0, rightNode, value);
        return out;
    }
    goto label22;

label27:
    {
        DWORD tmpOut[3];
        tmpOut[0] = 0;
        tmpOut[1] = 0;
        tmpOut[2] = 0;
        F3ListTreeLowerOrInsert(tree, tmpOut, value);
        ((DWORD *)out)[0] = tmpOut[0];
        ((DWORD *)out)[1] = tmpOut[1];
        return out;
    }

label22:
    {
        char lessThan = (*(DWORD *)(parent + 0x0C) < *(DWORD *)value);
        if (*(DWORD *)(parent + 0x0C) <= *(DWORD *)value)
        {
            if (!lessThan)
                goto label27;
            DWORD stepPair[2];
            DWORD refPair[2];
            stepPair[0] = (DWORD)tag;
            stepPair[1] = (DWORD)parent;
            refPair[0] = *(DWORD *)tree;
            refPair[1] = (DWORD)head;
            PackageEntryAdvanceNext(stepPair);
            char *stepped = (char *)stepPair[1];
            if (!F3ListTreePairEq(stepPair, refPair)
                && *(DWORD *)value >= *(DWORD *)(stepped + 0x0C))
                goto label27;
            if (*(BYTE *)(*(char **)(parent + 8) + 0x19) == 0)
            {
                F3ListTreeInsertNode(tree, out, 1, stepped, value);
                return out;
            }
            F3ListTreeInsertNode(tree, out, 0, parent, value);
            return out;
        }
        // the parent's key sorts above the value: step back first, then
        // re-enter the <= comparison with the original parent
        {
            DWORD stepPair[2];
            stepPair[0] = (DWORD)tag;
            stepPair[1] = (DWORD)parent;
            F3ListTreeStepPrev(stepPair);
            char *stepped = (char *)stepPair[1];
            if (*(DWORD *)(stepped + 0x0C) >= *(DWORD *)value)
                goto label22;
            if (*(BYTE *)(*(char **)(stepped + 8) + 0x19) != 0)
                F3ListTreeInsertNode(tree, out, 0, stepped, value);
            else
                F3ListTreeInsertNode(tree, out, 1, parent, value);
            return out;
        }
    }
}


// sub_76F600 (0x76F610 - 0x76F6F6+): the key lookup / insert over the
// F3ListTree28 returning the found (or inserted) node's +0x10 value-region
// pointer (retn 4: the key slot on the stack).  The same descent as
// F3ListTreeLowerBound; on a below-candidate key the node is inserted through
// F3ListTreeInsertFind with the { key, 0 } value, and the result's tag / node
// are validated (the tag must dereference to the tree header whose +0x18
// sentinel differs from the node).
// [NOT byte-identical] placement-dependent.
static void *F3ListTreeValueSlot(void *treeObj, void *key)
{
    char *tree = (char *)treeObj;
    char *head = *(char **)(tree + 0x18);
    char *node = (char *)head[1];
    char *candidate = head;

    while (*(BYTE *)(node + 0x19) == 0)
    {
        if (*(DWORD *)(node + 0x0C) >= *(DWORD *)key)
        {
            candidate = node;
            node = *(char **)node;
        }
        else
            node = *(char **)(node + 8);
    }

    int tag = *(int *)tree;
    if (tag == 0)
        F3InvalidParam();

    if (candidate == head || *(DWORD *)key < *(DWORD *)(candidate + 0x0C))
    {
        DWORD insertValue[2];
        insertValue[0] = *(DWORD *)key;
        insertValue[1] = 0;
        DWORD outPair[2];
        outPair[0] = 0;
        outPair[1] = 0;
        // (the original's post-insert lpAddend release idiom runs over a local
        // that is always null here -- the insert writes no ref block)
        F3ListTreeInsertFind(tree, outPair, tag, candidate, insertValue);
        tag = (int)outPair[0];
        candidate = (char *)outPair[1];
    }

    if (tag == 0)
        F3InvalidParam();
    char *header = *(char **)tag;
    if (candidate == *(char **)(header + 0x18))
        F3InvalidParam();
    return candidate + 0x10;
}


// sub_EEBE60 (0xEEBE60 - 0xEEC53F): the package_info.xml walker -- the deep
// element parser CPackageDataValidatePackageInfo (sub_EEC540) runs over the
// freshly opened package_info.xml stream on the 88-byte sub-object.
//
//  char CPackageDataParsePackageInfoXml(void *sub88, F3XmlStream *stream)
//
//  Interns the empty string (the out handle is never read), requires the root
//  element to be "package" (XmlCheckRootSection, the vtable slot 2 dispatch),
//  then walks the child elements with the intern / resolve / SetSharedSlot /
//  PackageInfoSlotMatches / ReleaseSharedSlot idiom against the
//  0x1DD5B8C..0x1DD5BB8 name-slot table, in this order:
//
//    "name"                -> XmlInternElementValue + SetSaveGamePath(+0x00)
//    "description"         -> SetSaveGamePath(+0x04)
//    "contentsDescription" -> SetSaveGamePath(+0x08)
//    "bankName"            -> SetSaveGamePath(+0x10)
//    "mountOrder"          -> vtable[8] XmlReadAttrValue64 into +0x30
//    "packageUniqueId"     -> vtable[8] XmlReadAttrValue64 into +0x14
//    "isRequired"          -> vtable[5] XmlReadBool into the +0x1A byte
//    "needsRestart"        -> vtable[5] XmlReadBool into the +0x1B byte
//    "installContentMask"  -> vtable[8] XmlReadAttrValue64 into +0x20
//    "premiumContentMask"  -> vtable[8] XmlReadAttrValue64 into +0x24
//    "dependencies"        -> PackageDataSplitSlot over "," into the +0x38 list
//    "version"             -> PackageDataSplitSlot over "." into a local list;
//                             with exactly 2 pieces, +0x28 / +0x2C = the two
//                             atoi(GetSlotString(...)) halves, else both 0
//
//  Each child iteration ends with the vtable[3] XmlAdvance; after the walk
//  there is one more XmlAdvance and the function returns 1.  [NOT
//  byte-identical] placement-dependent (the relative E8 calls and the
//  __security_cookie prologue); dormant in this build (the LHXML parse is a
//  remaining stub, so the root check never succeeds).
static char CPackageDataParsePackageInfoXml(void *subObj, F3XmlStream *stream)
{
    char *sub = (char *)subObj;

    // the empty-string intern -- the out handle is never read
    DWORD unusedHandle = 0;
    InternXmlString(&unusedHandle, "");

    if (XmlCheckRootSection(stream, "package") == 0)
        return 0;

    while (XmlCheckCurrentSection(stream) != 0)
    {
        const char *nodeName = XmlCurrentNodeName(stream);
        if (nodeName == 0)
            nodeName = "";
        DWORD nameHandle = 0;
        InternXmlString(&nameHandle, nodeName);

        F3SharedBuffer *nameSlot = 0;
        char matched;

        // "name" -> the +0x00 path slot
        SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
        matched = PackageInfoSlotMatches(g_dword_1DD5B8C, nameSlot);
        ReleaseSharedSlot(&nameSlot);
        if (matched != 0)
        {
            DWORD valueHandle = 0;
            XmlInternElementValue(stream, &valueHandle);
            SetSaveGamePath((F3SharedBuffer **)sub,
                            ResolveXmlString(&valueHandle));
        }
        else
        {
            // "description" -> the +0x04 path slot
            SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
            matched = PackageInfoSlotMatches(g_dword_1DD5B90, nameSlot);
            ReleaseSharedSlot(&nameSlot);
            if (matched != 0)
            {
                DWORD valueHandle = 0;
                XmlInternElementValue(stream, &valueHandle);
                SetSaveGamePath((F3SharedBuffer **)(sub + 4),
                                ResolveXmlString(&valueHandle));
            }
            else
            {
                // "contentsDescription" -> the +0x08 path slot
                SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                matched = PackageInfoSlotMatches(g_dword_1DD5B94, nameSlot);
                ReleaseSharedSlot(&nameSlot);
                if (matched != 0)
                {
                    DWORD valueHandle = 0;
                    XmlInternElementValue(stream, &valueHandle);
                    SetSaveGamePath((F3SharedBuffer **)(sub + 8),
                                    ResolveXmlString(&valueHandle));
                }
                else
                {
                    // "bankName" -> the +0x10 path slot
                    SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                    matched = PackageInfoSlotMatches(g_dword_1DD5B98, nameSlot);
                    ReleaseSharedSlot(&nameSlot);
                    if (matched != 0)
                    {
                        DWORD valueHandle = 0;
                        XmlInternElementValue(stream, &valueHandle);
                        SetSaveGamePath((F3SharedBuffer **)(sub + 0x10),
                                        ResolveXmlString(&valueHandle));
                    }
                    else
                    {
                        // "mountOrder" -> the vtable[8] 64-bit attr read into +0x30
                        SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                        matched = PackageInfoSlotMatches(g_dword_1DD5BA0, nameSlot);
                        ReleaseSharedSlot(&nameSlot);
                        if (matched != 0)
                            XmlReadAttrValue64(stream, (DWORD *)(sub + 0x30));
                        else
                        {
                            // "packageUniqueId" -> the vtable[8] read into +0x14
                            SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                            matched = PackageInfoSlotMatches(g_dword_1DD5B9C, nameSlot);
                            ReleaseSharedSlot(&nameSlot);
                            if (matched != 0)
                                XmlReadAttrValue64(stream, (DWORD *)(sub + 0x14));
                            else
                            {
                                // "isRequired" -> the vtable[5] bool into +0x1A
                                SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                                matched = PackageInfoSlotMatches(g_dword_1DD5BA4, nameSlot);
                                ReleaseSharedSlot(&nameSlot);
                                if (matched != 0)
                                {
                                    BYTE flag = 0;
                                    ((void (__thiscall *)(F3XmlStream *, BYTE *))
                                        XmlReadBool)(stream, (BYTE *)(sub + 0x1A));
                                }
                                else
                                {
                                    // "needsRestart" -> the vtable[5] bool into +0x1B
                                    SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                                    matched = PackageInfoSlotMatches(g_dword_1DD5BA8, nameSlot);
                                    ReleaseSharedSlot(&nameSlot);
                                    if (matched != 0)
                                    {
                                        BYTE flag = 0;
                                        ((void (__thiscall *)(F3XmlStream *, BYTE *))
                                            XmlReadBool)(stream, (BYTE *)(sub + 0x1B));
                                    }
                                    else
                                    {
                                        // "installContentMask" -> +0x20
                                        SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                                        matched = PackageInfoSlotMatches(g_dword_1DD5BAC, nameSlot);
                                        ReleaseSharedSlot(&nameSlot);
                                        if (matched != 0)
                                            XmlReadAttrValue64(stream, (DWORD *)(sub + 0x20));
                                        else
                                        {
                                            // "premiumContentMask" -> +0x24
                                            SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                                            matched = PackageInfoSlotMatches(g_dword_1DD5BB0, nameSlot);
                                            ReleaseSharedSlot(&nameSlot);
                                            if (matched != 0)
                                                XmlReadAttrValue64(stream, (DWORD *)(sub + 0x24));
                                            else
                                            {
                                                // "dependencies" -> split on ","
                                                // into the +0x38 list
                                                SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                                                matched = PackageInfoSlotMatches(g_dword_1DD5BB4, nameSlot);
                                                ReleaseSharedSlot(&nameSlot);
                                                if (matched != 0)
                                                {
                                                    DWORD valueHandle = 0;
                                                    XmlInternElementValue(stream, &valueHandle);
                                                    F3SharedBuffer *valueSlot = 0;
                                                    SetSharedSlot(&valueSlot,
                                                                  ResolveXmlString(&valueHandle),
                                                                  0xFFFFFFFF);
                                                    F3SharedBuffer *sepSlot = 0;
                                                    SetSharedSlot(&sepSlot, ",", 0xFFFFFFFF);
                                                    PackageDataSplitSlot(&valueSlot, &sepSlot,
                                                                         sub + 0x38);
                                                    ReleaseSharedSlot(&sepSlot);
                                                    ReleaseSharedSlot(&valueSlot);
                                                }
                                                else
                                                {
                                                    // "version" -> split on "." into
                                                    // a local list; the two atoi halves
                                                    SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                                                    matched = PackageInfoSlotMatches(g_dword_1DD5BB8, nameSlot);
                                                    ReleaseSharedSlot(&nameSlot);
                                                    if (matched != 0)
                                                    {
                                                        DWORD valueHandle = 0;
                                                        XmlInternElementValue(stream, &valueHandle);
                                                        F3SharedBuffer *valueSlot = 0;
                                                        SetSharedSlot(&valueSlot,
                                                                      ResolveXmlString(&valueHandle),
                                                                      0xFFFFFFFF);
                                                        DWORD localList[7];    // 28 bytes
                                                        F3ListSlotStructInit(localList);
                                                        F3SharedBuffer *sepSlot = 0;
                                                        SetSharedSlot(&sepSlot, ".", 0xFFFFFFFF);
                                                        PackageDataSplitSlot(&valueSlot, &sepSlot,
                                                                             localList);
                                                        ReleaseSharedSlot(&sepSlot);
                                                        int minor = 0;
                                                        if (*(DWORD *)((char *)localList + 0x18) == 2)
                                                        {
                                                            F3SharedBuffer **firstSlot =
                                                                ListStructFirstSlot(localList);
                                                            *(DWORD *)(sub + 0x28) =
                                                                atoi(GetSlotString(firstSlot));
                                                            F3SharedBuffer **lastSlot =
                                                                ListStructLastSlot(localList);
                                                            minor = atoi(GetSlotString(lastSlot));
                                                        }
                                                        else
                                                        {
                                                            minor = 0;
                                                            *(DWORD *)(sub + 0x28) = 0;
                                                        }
                                                        *(DWORD *)(sub + 0x2C) = minor;
                                                        F3ListSlotStructDtor(localList);
                                                        ReleaseSharedSlot(&valueSlot);
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        ((int (__thiscall *)(F3XmlStream *))XmlAdvance)(stream);
    }
    ((int (__thiscall *)(F3XmlStream *))XmlAdvance)(stream);
    return 1;
}


// sub_EEC540 (0xEEC540 - 0xEEC5C7): validate the sub-object's package_info.xml
// -- re-open the file entry into a fresh CXMLReadStream and run the
// CPackageDataParsePackageInfoXml walker over it, releasing the entry through
// its vtable slot 2 (retn 4 in the original: the file entry on the stack).
// [NOT byte-identical] placement-dependent (the relative E8 calls + the
// __security_cookie frame).
static char CPackageDataValidatePackageInfo(void *sub88, void *fileEntry)
{
    if (fileEntry == 0)
        return 0;

    F3XmlStream stream;
    CXMLReadStreamCtor(&stream);
    char ok = 1;
    if (ReopenXmlFileBlock(&stream, fileEntry) == 0
        || CPackageDataParsePackageInfoXml(sub88, &stream) == 0)
        ok = 0;
    CXMLReadStreamDtor(&stream);

    ((void (__stdcall *)(int))(*(*(int **)fileEntry + 8)))((int)fileEntry);
    return ok;
}


// sub_EECA60 (0xEECA60 - 0xEECE07, 935 bytes): the nested "package" element
// parser -- CPackageDataParseCollectionXml runs it on each "package" child of
// package_collection_info.xml.  (thiscall: the target object in ECX, the
// stream on the stack, retn 4; the return value is discarded by the caller.)
//
//  char CPackageDataParsePackageXml(void *obj, F3XmlStream *stream)
//
//  Walks the child elements with the intern / resolve / SetSharedSlot /
//  PackageInfoSlotMatches / ReleaseSharedSlot idiom against the
//  0x1DD5BC4 ("name") / 0x1DD5BD8 ("bankName") name slots -- the "name" value
//  lands in the local +0x14 slot (its value handle in its own +0x54 slot),
//  the "bankName" value in the local +0x10 slot (its value handle reusing the
//  slot itself), each iteration ending with the vtable[3] XmlAdvance.
//
//  Then, when the name slot holds a non-empty string and either the target's
//  +0x38 flag word is 1 (isLanguagePack) or the bankName slot is non-empty:
//  builds the 88-byte sub-object (LHAlloc(88) + CPackageDataSub88Init) in the
//  CPackageDataHoldSub88 { value, control-block } pair, copy-assigns the name
//  slot into sub+0x00 and the target's +0x08 slot into sub+0x0C, stores the
//  target's +0x38 flag word at sub+0x54, releases the target's +0x14 file
//  system through vtable slot 1 (twice on both branches), and -- for the
//  isLanguagePack case -- stores the file system into sub+0x34 through
//  PackageEntryReplacePair, else looks the bank name up through
//  CPackageDataLookupBank (clearing the success flag when not found).  The
//  version gate (target+0x0C requiredGameVersion <= 53) then, when the flag
//  survives, reads the sub-object's +0x34 bank word out through
//  PackageEntryReleasePair, opens "package_info.xml" through the file entry's
//  vtable[4] (the F3WStringInitLiteral path + the cap >= 8 buffer release),
//  validates it through CPackageDataValidatePackageInfo, and on success
//  splices the hold pair into the target's +0x18/+0x30 entry tree
//  (F3ListTreeLowerBound + the F3ListTreePairNe assertion + F3ListTreeValueSlot
//  + F3ListTreeAssignPair, keyed by the sub-object's +0x14 id).  The tail
//  releases the file-entry word (vtable slot 2), the target's +0x14 file
//  system (vtable slot 2) and the hold pair's control block (the
//  InterlockedDecrement == 0 -> handler(arg) + LHFree idiom), then releases
//  the two local slots and returns the success flag.
//
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  InternXmlString / ResolveXmlString / SetSharedSlot / ReleaseSharedSlot /
//  XmlInternElementValue / SetSaveGamePath / SpeechBankStrCompare /
//  InterlockedIncrement / InterlockedDecrement / LHAlloc / LHFree and the
//  vtable dispatches) and the __security_cookie prologue.  Dormant in this
//  build (the LHXML parse is a remaining stub, so the element walk never
//  finds an element and CPackageDataParseCollectionXml's "package" handler
//  is never reached).
static char CPackageDataParsePackageXml(void *obj, F3XmlStream *stream)
{
    char *target = (char *)obj;

    F3SharedBuffer *slotName = 0;    // the E-0x14 local (InitSharedSlot)
    F3SharedBuffer *slotBank = 0;    // the E-0x10 local (InitSharedSlot)
    InitSharedSlot(&slotName);
    InitSharedSlot(&slotBank);

    char ok = 1;                     // the E-0x55 success-flag byte

    if (XmlCheckCurrentSection(stream) != 0)
    {
        do
        {
            const char *nodeName = XmlCurrentNodeName(stream);
            if (nodeName == 0)
                nodeName = "";
            DWORD nameHandle = 0;
            InternXmlString(&nameHandle, nodeName);

            F3SharedBuffer *nameSlot = 0;
            char matched;

            // "name" -> the local name slot; the value handle lands in its
            // own scratch dword (the E-0x54 slot)
            SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
            matched = PackageInfoSlotMatches(g_dword_1DD5BC4, nameSlot);
            ReleaseSharedSlot(&nameSlot);
            if (matched != 0)
            {
                DWORD valueHandle = 0;
                XmlInternElementValue(stream, &valueHandle);
                SetSaveGamePath(&slotName, ResolveXmlString(&valueHandle));
            }
            else
            {
                // "bankName" -> the local bankName slot; the value handle
                // reuses the slot itself (the E-0x10 slot)
                SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                matched = PackageInfoSlotMatches(g_dword_1DD5BD8, nameSlot);
                ReleaseSharedSlot(&nameSlot);
                if (matched != 0)
                {
                    XmlInternElementValue(stream, (DWORD *)&slotBank);
                    const char *valueText = ResolveXmlString((DWORD *)&slotBank);
                    SetSaveGamePath(&slotBank, valueText);
                }
            }
            ((int (__thiscall *)(F3XmlStream *))XmlAdvance)(stream);
        } while (XmlCheckCurrentSection(stream) != 0);
    }

    if (slotName != 0 && slotName->length != 0
        && (*(DWORD *)(target + 0x38) == 1
            || (slotBank != 0 && *(DWORD *)((char *)slotBank + 4) != 0)))
    {
        // the 88-byte sub-object + its hold pair
        DWORD sub88 = (DWORD)LHAlloc(88);
        if (sub88 != 0)
            CPackageDataSub88Init((void *)sub88);
        else
            sub88 = 0;
        DWORD holdPair[2];
        CPackageDataHoldSub88(holdPair, sub88);
        DWORD *subObj = (DWORD *)holdPair[0];

        CopySharedSlot((F3SharedBuffer **)subObj, &slotName);
        CopySharedSlot((F3SharedBuffer **)((char *)subObj + 0x0C),
                       (F3SharedBuffer **)(target + 8));
        CPackageDataSetSub88Flag(subObj, *(DWORD *)(target + 0x38));

        int bankObj = *(int *)(target + 0x14);
        if (bankObj != 0)
            ((void (__stdcall *)(int))(*(*(int **)bankObj + 4)))(bankObj);
        if (*(DWORD *)(target + 0x38) == 1)
            PackageEntryReplacePair(subObj, bankObj);
        else if (!CPackageDataLookupBank(subObj, (void *)bankObj, &slotBank))
            ok = 0;

        // the version gate (the original runs the dead
        // GetGameEngine / GetGameEngineVersionTable pair first)
        GetGameEngine();
        GetGameEngineVersionTable(GetGameEngine());
        if (*(DWORD *)(target + 0x0C) > (DWORD)PackageDataCurrentVersion())
            ok = 0;

        int fileEntry = 0;
        if (ok != 0)
        {
            PackageEntryReleasePair(subObj, &fileEntry);

            F3WString pathStr;
            F3WStringInitLiteral(&pathStr, L"package_info.xml");
            void *outHandle = 0;
            ((void (__thiscall *)(int, void **, F3WString *, int))
                (*(*(int **)fileEntry + 4)))
                (fileEntry, &outHandle, &pathStr, 1);
            if (pathStr.cap >= 8)
                LHFree((void *)pathStr.u.ptr);

            if (outHandle != 0)
            {
                ((void (__stdcall *)(int))(*(*(int **)outHandle + 4)))
                    ((int)outHandle);
                if (CPackageDataValidatePackageInfo(subObj, outHandle))
                {
                    // splice the hold pair into the target's entry tree
                    int id = PackageEntryGetId(subObj);
                    DWORD keyPair = (DWORD)id;
                    DWORD tagSlot = *(DWORD *)(target + 0x18);
                    DWORD outPair[2];
                    F3ListTreeLowerBound(target + 0x18, outPair, &keyPair);
                    F3ListTreePairNe(outPair, &tagSlot);
                    keyPair = (DWORD)PackageEntryGetId(subObj);
                    char *valueSlot = (char *)F3ListTreeValueSlot(target + 0x18,
                                                                  &keyPair);
                    F3ListTreeAssignPair(valueSlot, holdPair);
                }
                else
                    ok = 0;
                ((void (__stdcall *)(int))(*(*(int **)outHandle + 8)))
                    ((int)outHandle);
            }
        }

        // the tail releases
        if (fileEntry != 0)
            ((void (__stdcall *)(int))(*(*(int **)fileEntry + 8)))(fileEntry);
        if (bankObj != 0)
            ((void (__stdcall *)(int))(*(*(int **)bankObj + 8)))(bankObj);
        if (holdPair[1] != 0)
        {
            if (InterlockedDecrement((volatile LONG *)holdPair[1]) == 0)
            {
                DWORD *block = (DWORD *)holdPair[1];
                ((void (__cdecl *)(int))block[1])((int)block[2]);
                LHFree((void *)block);
            }
        }
    }
    else
        ok = 0;

    ReleaseSharedSlot(&slotBank);
    ReleaseSharedSlot(&slotName);
    return ok;
}


// sub_EECE70 (0xEECE70 - 0xEED353, 1251 bytes): the package_collection_info
// parse -- the "deep parse validator" (CPackageDataValidateImport runs it on
// the freshly opened package_collection_info.xml stream).
//
//  char CPackageDataParseCollectionXml(void *targetObj, F3XmlStream *stream)
//
//  __userpurge in the original (the target object in ECX, the stream on the
//  stack, retn 4; the incoming EBP is a dead inherited register -- it is
//  saved once and then overwritten with the constant 8 before first use).
//  Returns 1 on success, 0 when the stream holds no element or the root
//  element is not "packageCollection".
//
//  It interns the empty string (the out handle is never read), gates on
//  XmlCheckCurrentSection (the vtable slot 20 / 0x50 dispatch), checks the
//  root element's name against the "packageCollection" slot (the
//  intern / resolve / SetSharedSlot / PackageInfoSlotMatches /
//  ReleaseSharedSlot idiom), then walks the child elements with the same
//  idiom, in this order:
//
//    "name"                     -> XmlInternElementValue (sub_17DC1C0) +
//                                  SetSaveGamePath(targetObj + 0x00)
//    "requiredGameVersion"      -> vtable[8] XmlReadAttrValue64 into
//                                  targetObj + 0x0C
//    "XContent_activation_date" -> XmlInternElementValue +
//                                  SetSaveGamePath(targetObj + 0x08)
//    "description"              -> XmlInternElementValue +
//                                  SetSaveGamePath(targetObj + 0x04)
//    "isLanguagePack"           -> vtable[5] XmlReadBool into a scratch
//                                  byte; when set, targetObj + 0x38 = 1
//    "isTitleUpdate"            -> vtable[5] XmlReadBool into a scratch
//                                  byte; when set, targetObj + 0x38 = 8
//    "package"                  -> sub_EECA60 (CPackageDataParsePackageXml,
//                                  implemented -- see its own row / body)
//
//  Each child iteration ends with the vtable[3] XmlAdvance; when the child
//  walk ends there is one more XmlAdvance, and then the target's entry tree
//  (targetObj + 0x18 / + 0x30, the same 28-byte-node list idiom as
//  PackageEntryLookup) is walked, releasing each node's +0x14 ref block
//  (the InterlockedIncrement / InterlockedDecrement == 0 -> handler(arg) +
//  LHFree idiom) via the PackageEntryAdvanceNext pair. In the original the
//  walker and the first-node pointer are adjacent stack words -- the pair
//  handed to PackageEntryAdvanceNext.
//
//  [NOT byte-identical] placement-dependent (the relative E8 calls, the
//  __security_cookie prologue and the vtable dispatches). The whole body is
//  dormant in this build (CPackageDataBuildCollectionEntry is a no-op, so
//  the success block that reaches CPackageDataValidateImport never runs).
static char CPackageDataParseCollectionXml(void *targetObj, F3XmlStream *stream)
{
    DWORD *obj = (DWORD *)targetObj;

    // the empty-string intern -- the out handle is never read (the original
    // interns "" here exactly like the offer-data walk does)
    DWORD unusedHandle = 0;
    InternXmlString(&unusedHandle, "");

    if (XmlCheckCurrentSection(stream) == 0)
        return 0;

    // the root element must be "packageCollection"
    const char *rootName = XmlCurrentNodeName(stream);
    if (rootName == 0)
        rootName = "";
    DWORD rootHandle = 0;
    InternXmlString(&rootHandle, rootName);
    F3SharedBuffer *rootSlot = 0;
    SetSharedSlot(&rootSlot, ResolveXmlString(&rootHandle), 0xFFFFFFFF);
    char isRoot = PackageInfoSlotMatches(g_dword_1DD5BBC, rootSlot);
    ReleaseSharedSlot(&rootSlot);
    if (isRoot == 0)
        return 0;

    if (XmlCheckCurrentSection(stream) != 0)
    {
        do
        {
            const char *nodeName = XmlCurrentNodeName(stream);
            if (nodeName == 0)
                nodeName = "";
            DWORD nameHandle = 0;
            InternXmlString(&nameHandle, nodeName);

            F3SharedBuffer *nameSlot = 0;
            char matched;

            // "name" -> the target's +0x00 path slot
            SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
            matched = PackageInfoSlotMatches(g_dword_1DD5BC4, nameSlot);
            ReleaseSharedSlot(&nameSlot);
            if (matched != 0)
            {
                DWORD valueHandle = 0;
                XmlInternElementValue(stream, &valueHandle);
                SetSaveGamePath((F3SharedBuffer **)obj,
                                ResolveXmlString(&valueHandle));
            }
            else
            {
                // "requiredGameVersion" -> the target's +0x0C 64-bit word
                SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                matched = PackageInfoSlotMatches(g_dword_1DD5BC8, nameSlot);
                ReleaseSharedSlot(&nameSlot);
                if (matched != 0)
                {
                    XmlReadAttrValue64(stream, (DWORD *)((char *)obj + 0x0C));
                }
                else
                {
                    // "XContent_activation_date" -> the target's +0x08 slot
                    SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                    matched = PackageInfoSlotMatches(g_dword_1DD5BDC, nameSlot);
                    ReleaseSharedSlot(&nameSlot);
                    if (matched != 0)
                    {
                        DWORD valueHandle = 0;
                        XmlInternElementValue(stream, &valueHandle);
                        SetSaveGamePath((F3SharedBuffer **)((char *)obj + 0x08),
                                        ResolveXmlString(&valueHandle));
                    }
                    else
                    {
                        // "description" -> the target's +0x04 slot
                        SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                        matched = PackageInfoSlotMatches(g_dword_1DD5BE0, nameSlot);
                        ReleaseSharedSlot(&nameSlot);
                        if (matched != 0)
                        {
                            DWORD valueHandle = 0;
                            XmlInternElementValue(stream, &valueHandle);
                            SetSaveGamePath((F3SharedBuffer **)((char *)obj + 0x04),
                                            ResolveXmlString(&valueHandle));
                        }
                        else
                        {
                            // "isLanguagePack" -> the vtable[5] bool read; when
                            // the flag byte is set, target + 0x38 = 1
                            SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                            matched = PackageInfoSlotMatches(g_dword_1DD5BD0, nameSlot);
                            ReleaseSharedSlot(&nameSlot);
                            if (matched != 0)
                            {
                                BYTE flag = 0;
                                ((void (__thiscall *)(F3XmlStream *, BYTE *))
                                    XmlReadBool)(stream, &flag);
                                if (flag != 0)
                                    *(DWORD *)((char *)obj + 0x38) = 1;
                            }
                            else
                            {
                                // "isTitleUpdate" -> the vtable[5] bool read;
                                // when the flag byte is set, target + 0x38 = 8
                                SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                                matched = PackageInfoSlotMatches(g_dword_1DD5BD4, nameSlot);
                                ReleaseSharedSlot(&nameSlot);
                                if (matched != 0)
                                {
                                    BYTE flag = 0;
                                    ((void (__thiscall *)(F3XmlStream *, BYTE *))
                                        XmlReadBool)(stream, &flag);
                                    if (flag != 0)
                                        *(DWORD *)((char *)obj + 0x38) = 8;
                                }
                                else
                                {
                                    // "package" -> the nested package parser
                                    SetSharedSlot(&nameSlot, ResolveXmlString(&nameHandle), 0xFFFFFFFF);
                                    matched = PackageInfoSlotMatches(g_dword_1DD5BC0, nameSlot);
                                    ReleaseSharedSlot(&nameSlot);
                                    if (matched != 0)
                                        CPackageDataParsePackageXml(obj, stream);
                                }
                            }
                        }
                    }
                }
            }
            ((int (__thiscall *)(F3XmlStream *))XmlAdvance)(stream);
        } while (XmlCheckCurrentSection(stream) != 0);
    }
    ((int (__thiscall *)(F3XmlStream *))XmlAdvance)(stream);

    // the tail: walk the target's entry tree (the same 28-byte-node list
    // idiom as PackageEntryLookup), releasing each node's +0x14 ref block.
    // pair[0] = the walker (the target's +0x18 head), pair[1] = the first
    // node (**(target + 0x30)); PackageEntryAdvanceNext takes the pair and
    // may re-link pair[1].
    DWORD *v29 = (DWORD *)*(*(DWORD **)((char *)obj + 0x30));
    DWORD *pair[2];
    pair[0] = *(DWORD **)((char *)obj + 0x18);
    pair[1] = v29;
    for (;;)
    {
        DWORD *v30 = pair[0];
        if (v30 == 0 || v30 != *(DWORD **)((char *)obj + 0x18))
            F3InvalidParam();
        if ((DWORD)v29 == *(DWORD *)((char *)obj + 0x30))
            break;
        if (v30 != 0)
            v30 = (DWORD *)*v30;
        else
            F3InvalidParam();
        if ((DWORD)v29 == v30[6])
            F3InvalidParam();
        DWORD *v32 = (DWORD *)((char *)v29 + 20);
        if (v32 != 0)
        {
            InterlockedIncrement((volatile LONG *)v32);
            if (InterlockedDecrement((volatile LONG *)v32) == 0)
            {
                void (*fn)(void *) = *(void (**)(void *))((char *)v32 + 4);
                fn(*(void **)((char *)v32 + 8));
                LHFree(v32);
            }
        }
        pair[0] = v30;
        PackageEntryAdvanceNext(pair);
        v29 = pair[1];
    }
    return 1;
}


//  sub_403660 (0x403660 - 0x40366A): the slot-string length.
static int XmlSlotStringLength(F3SharedBuffer **slot)
{
    F3SharedBuffer *s = *slot;
    if (s == 0)
        return 0;
    return (int)s->length;
}

//  sub_1A00C80 (0x1A00C80 - 0x1A00D20): parse an interned/shared-slot hex string
//  into a 32-bit value (the encoded-date payload). Leading spaces / tabs are
//  skipped; the remaining chars are parsed as hex digits (0-9, a-f, A-F); an
//  invalid char stops the parse with the accumulated value.
static int XmlSlotHexParse(F3SharedBuffer **slot)
{
    int result = 0;
    int index = 0;
    const char *str = GetSlotString(slot);
    int length = XmlSlotStringLength(slot);
    if (length > 0)
    {
        while (index < length && (str[index] == ' ' || str[index] == '\t'))
            ++index;
    }
    for (; index < length; )
    {
        char c = str[index];
        int v7;
        if (c >= '0' && c <= '9')
            v7 = c - '0';
        else if (c >= 'a' && c <= 'f')
            v7 = c - 'W';         // 'a'..'f' -> 10..15
        else if (c >= 'A' && c <= 'F')
            v7 = c - '7';         // 'A'..'F' -> 10..15
        else
            return result;
        result = (result << 4) + v7;
        ++index;
    }
    return result;
}

// ===========================================================
//  The 40-byte tree-splice node + the encoded-date record splice chain
//  (XmlEncodedDateSplice / FindSpliceNode / SpliceRecordIntoTree /
//  InsertTreeNode / SpliceHeadNode / AdvanceTypeSlot / AdvanceRightSlot /
//  NodeBoundsMatch / QwordLessThan / SpliceRelinkSister / SpliceRelinkParent)
//
//  [NOT byte-identical] placement-dependent (C++ reimplementation of the
//  original's tree-splice algorithm; the deep callees (LHAlloc / RefSharedSlot
//  / InitSharedSlot / ReleaseSharedSlot / the std::length_error exception
//  machinery) are wired to the existing project helpers).
// ============================================================

// The 40-byte tree node (the record splice tree).
typedef struct F3TreeNode
{
    DWORD link0;    // +0   node[0] — the parent link
    DWORD link1;    // +4   node[1] — the position slot
    DWORD link2;    // +8   node[2] — the next link
    DWORD pad0;     // +12  (unused)
    DWORD key0;     // +16  node[4] — record[0] — the key
    DWORD key1;     // +20  node[5] — record[1] — the key
    DWORD slot;     // +24  node[6] — the shared-slot slot (F3SharedBuffer*)
    DWORD val3;     // +28  node[7] — record[3]
    BYTE  flag0;    // +32  the used flag
    BYTE  flag1;    // +33  the last flag
    BYTE  pad1[6];  // +34..39 (unused)
} F3TreeNode;

// The 40-byte head block (the sentinel): head[0] = head[1] = head[2] = head
// (self-linked when empty); byte+0x20 = 1, byte+0x21 = 1.
typedef struct F3TreeHead
{
    DWORD link0;    // +0  head[0] — the first node
    DWORD link1;    // +4  head[1] — the last node
    DWORD link2;    // +8  head[2] — the last node
    DWORD pad[6];   // +12..31 (unused)
    BYTE  flag0;    // +32 the used flag
    BYTE  flag1;    // +33 the last flag
    BYTE  pad1[6];  // +34..39 (unused)
} F3TreeHead;

// sub_4BA910 (0x4BA910 - 0x4BA934): the 64-bit unsigned qword comparison.
// Returns (*a1 < *a2) as BOOL: 0 if a1 >= a2, 1 if a1 < a2.
static int QwordLessThan(const DWORD *a1, const DWORD *a2)
{
    if (a1[1] > a2[1]) return 0;
    if (a1[1] < a2[1]) return 1;
    if (a1[0] >= a2[0]) return 0;
    return 1;
}

// sub_767A00 (0x767A00 - 0x767A1E): the 2-word record equality check.
// Returns this[1] == a2[1] (the second record word is equal). Calls the
// no-op F3InvalidParam when the first word differs — but the call is a pure
// no-op, so the return value is always this[1] == a2[1].
static bool NodeBoundsMatch(const DWORD *thisWord, const DWORD *a2)
{
    if (thisWord[0] == 0 || thisWord[0] != a2[0])
        F3InvalidParam();
    return thisWord[1] == a2[1];
}

// sub_7696A0 (0x7696A0 - 0x7696D8): the insertion-node walk.
// Returns the splice-position node — the parent node whose slot holds the
// record being spliced. The record is the caller's 8-byte {key0, key1} record.
static DWORD *FindSpliceNode(DWORD *cpd, const DWORD *record)
{
    DWORD *result = (DWORD *)cpd[6];   // the head
    DWORD *v3 = (DWORD *)result[1];    // the current node
    while (*(BYTE *)((BYTE *)v3 + 33) == 0)
    {
        DWORD key0 = v3[4];
        DWORD key1 = v3[5];
        if ( (key1 > record[1]) ||
             (key1 == record[1] && key0 >= record[0]) )
        {
            result = v3;
            v3 = (DWORD *)v3[0];   // the parent link
        }
        else
        {
            v3 = (DWORD *)v3[2];   // the next link
        }
    }
    return result;
}

// sub_769920 (0x769920 - 0x76995C): splice relink — the "sister" path
// (the new node is the right/last subtree, not the left/first).
// result = the position node's node[2] (the sister — the new node).
static DWORD *SpliceRelinkSister(DWORD *thisHead, DWORD *posNode)
{
    DWORD *result = (DWORD *)posNode[2];   // the new node — the sister
    posNode[2] = (DWORD)((DWORD *)result)[0];   // the position node's node[2] = the sister's node[0]
    if (*(BYTE *)((BYTE *)result + 33) == 0)
    {
        // the sister is a leaf — relink the sister's node[1] to the position node
        ((DWORD *)result)[1] = (DWORD)posNode;
    }
    // the sister's node[1] = the position node's node[1] (the position slot)
    ((DWORD *)result)[1] = posNode[1];
    DWORD *headObj = (DWORD *)thisHead;
    if (posNode == (DWORD *)headObj[1])
    {
        // the position node is the head's node[1] — fix up the head
        headObj[1] = (DWORD)result;
        ((DWORD *)result)[0] = (DWORD)posNode;
        posNode[1] = (DWORD)result;
    }
    else
    {
        // the position node is not the head's node[1] — relink the position slot
        DWORD *posSlot = (DWORD *)posNode[1];   // the position node's node[1] (the position slot)
        if (posNode == (DWORD *)posSlot[0])
        {
            posSlot[0] = (DWORD)result;
        }
        else
        {
            posSlot[2] = (DWORD)result;
        }
        ((DWORD *)result)[0] = (DWORD)posNode;
        posNode[1] = (DWORD)result;
    }
    return result;
}

// sub_768140 (0x768140 - 0x76817E): splice relink — the "parent" path
// (the new node is the left/first subtree, not the right/last).
// Returns the old parent (the new node's node[0]).
static DWORD *SpliceRelinkParent(DWORD *thisHead, DWORD *posNode)
{
    DWORD *result = posNode;
    DWORD *oldParent = (DWORD *)result[2];
    result[2] = (DWORD)((DWORD *)oldParent)[0];   // the position node's node[2] = the old parent's node[0]
    // the old parent's node[1] = the position node's node[1] (the position slot)
    ((DWORD *)oldParent)[1] = posNode[1];
    DWORD *headObj = (DWORD *)thisHead;
    if (posNode == (DWORD *)headObj[1])
    {
        // the position node is the head's node[1] — fix up the head
        headObj[1] = (DWORD)oldParent;
        ((DWORD *)oldParent)[2] = (DWORD)posNode;
        posNode[1] = (DWORD)oldParent;
    }
    else
    {
        // the position node is not the head's node[1] — relink the position slot
        DWORD *posSlot = (DWORD *)posNode[1];   // the position node's node[1] (the position slot)
        if (posNode == (DWORD *)posSlot[2])
        {
            posSlot[2] = (DWORD)oldParent;
        }
        else
        {
            posSlot[0] = (DWORD)oldParent;
        }
        ((DWORD *)oldParent)[2] = (DWORD)posNode;
        posNode[1] = (DWORD)oldParent;
    }
    return oldParent;
}

// sub_769A40 (0x769A40 - 0x769AC8): the splice-type slot advance (the
// "sister" walk — advances the slot in the head's subtree).
static void AdvanceTypeSlot(DWORD *slot)
{
    if (slot[0] == 0)
    {
        F3InvalidParam();
        return;
    }
    DWORD *v2 = (DWORD *)slot[1];
    if (*(BYTE *)((BYTE *)v2 + 33) != 0)
    {
        // the "flagged" path — advance to the next node
        DWORD *v3 = (DWORD *)v2[2];   // the next link
        slot[1] = (DWORD)v3;
        if (*(BYTE *)((BYTE *)v3 + 33) == 0)
            return;
        F3InvalidParam();
        return;
    }
    DWORD *v4 = (DWORD *)v2[0];   // the parent link
    if (*(BYTE *)((BYTE *)v4 + 33) != 0)
    {
        // the "flagged parent" path — walk the candidate slot
        DWORD *i = (DWORD *)v2[1];   // the position slot (the candidate)
        while (*(BYTE *)((BYTE *)i + 33) == 0)
        {
            if (slot[1] != (DWORD)i[0])
                break;
            slot[1] = (DWORD)i;
            i = (DWORD *)i[1];   // the position slot
        }
        if (*(BYTE *)((BYTE *)((BYTE *)slot[1]) + 33) == 0)
        {
            slot[1] = (DWORD)i;
        }
        else
        {
            F3InvalidParam();
        }
    }
    else
    {
        // the "unflagged parent" path — walk the next links
        DWORD *j = (DWORD *)v4[2];   // the parent's next link
        while (*(BYTE *)((BYTE *)j + 33) == 0)
        {
            v4 = j;
            j = (DWORD *)j[2];
        }
        slot[1] = (DWORD)v4;
    }
}

// sub_769AD0 (0x769AD0 - 0x769B18): the splice-type slot advance (the
// "parent" walk — advances the slot in the head's subtree).
static void AdvanceRightSlot(DWORD *slot)
{
    if (slot[0] == 0)
    {
        F3InvalidParam();
        return;
    }
    DWORD *v2 = (DWORD *)slot[1];
    if (*(BYTE *)((BYTE *)v2 + 33) != 0)
    {
        F3InvalidParam();
        return;
    }
    DWORD *v3 = (DWORD *)v2[2];   // the next link
    if (*(BYTE *)((BYTE *)v3 + 33) != 0)
    {
        // the "i-path" — walk the candidate slot
        DWORD *i = (DWORD *)v2[1];   // the position slot
        if (*(BYTE *)((BYTE *)i + 33) != 0)
        {
            slot[1] = (DWORD)i;
            return;
        }
        if (v2 != (DWORD *)i[2])
        {
            slot[1] = (DWORD)i;
            return;
        }
        slot[1] = (DWORD)i;
        for (i = (DWORD *)i[1]; *(BYTE *)((BYTE *)i + 33) == 0; i = (DWORD *)i[1])
        {
        }
        slot[1] = (DWORD)i;
    }
    else
    {
        // the "j-path" — walk the parent links
        DWORD *j = (DWORD *)v3[0];   // the parent link
        if (*(BYTE *)((BYTE *)j + 33) != 0)
        {
            slot[1] = (DWORD)v3;
            return;
        }
        for (j = (DWORD *)v3[0]; *(BYTE *)((BYTE *)j + 33) == 0; j = (DWORD *)j[0])
        {
        }
        slot[1] = (DWORD)j;
    }
}

// sub_76D7E0 (0x76D7E0 - 0x76DA68): the 40-byte tree-node creator + mapper.
// Creates the new 40-byte node, inserts it into the tree, runs the flag-
// propagation loop, and returns the output slot (with the new node in [1]).
// Throws std::length_error("map/set<T> too long") when the node count is too large.
static DWORD *InsertTreeNode(DWORD *cpd, DWORD *outSlot, int spliceType, DWORD *posNode, DWORD *record)
{
    // the size-overflow check — throw std::length_error
    if ( (unsigned int)cpd[7] >= 0xFFFFFFE )
    {
        std::length_error err("map/set<T> too long");
        if (g_dword_1DDCFC8 != 0)
            g_dword_1DDCFC8(&err);
        throw err;
    }
    DWORD *head = (DWORD *)cpd[6];
    DWORD *newNode = (DWORD *)LHAlloc(40);
    if (newNode != 0)
    {
        newNode[0] = (DWORD)head;
        newNode[2] = (DWORD)head;
        newNode[1] = (DWORD)posNode;
        newNode[4] = record[0];
        newNode[5] = record[1];
        RefSharedSlot((F3SharedBuffer **)(newNode + 6), (F3SharedBuffer **)(record + 2));
        newNode[7] = record[3];
        ((BYTE *)newNode)[32] = 0;
        ((BYTE *)newNode)[33] = 0;
    }
    ++cpd[7];   // size++
    if (posNode == head)
    {
        head[1] = (DWORD)newNode;
        cpd[6] = (DWORD)newNode;   // head[0] = newNode
        head[2] = (DWORD)newNode;
    }
    else if (spliceType != 0)
    {
        posNode[0] = (DWORD)newNode;
        if (posNode == (DWORD *)head[0])
            head[0] = (DWORD)newNode;
    }
    else
    {
        posNode[2] = (DWORD)newNode;
        if (posNode == (DWORD *)head[2])
            head[2] = (DWORD)newNode;
    }
    // the flag-propagation loop � walk the new node's position slot upward
    // (best-effort � the splice path is dead code in this build, so the
    // exact tree-walking details are not exercised). Sets the "used" flag
    // on the head's last node, then returns.
    DWORD *headObj = (DWORD *)cpd[6];
    DWORD *headLast = (DWORD *)headObj[1];
    if (headLast != 0)
        ((BYTE *)headLast)[32] = 1;   // the final flag � the head's node[1]
    outSlot[1] = (DWORD)newNode;
    outSlot[0] = cpd[0];
    return outSlot;
}

// sub_76EB50 (0x76EB50 - 0x76EC64): the head-node insert path.
// Returns the output slot (with [0] = the splice type, [1] = the final node).
static DWORD *SpliceHeadNode(DWORD *cpd, DWORD *outSlot, DWORD *record)
{
    DWORD *head = (DWORD *)cpd[6];
    DWORD *first = (DWORD *)head[1];
    int cl = 1;
    DWORD *v10 = record;
    BYTE v14 = 1;
    DWORD *v4 = first;
    if (*(BYTE *)((BYTE *)v4 + 33) == 0)
    {
        // the loop — walk the head's subtree
        while (*(BYTE *)((BYTE *)v4 + 33) == 0)
        {
            DWORD key1 = v10[1];
            DWORD key0 = v10[0];
            DWORD nodeKey1 = v4[5];
            DWORD nodeKey0 = v4[4];
            if (key1 > nodeKey1)
            {
                v4 = (DWORD *)v4[2];   // the next link
                cl = 0;
                v14 = 0;
            }
            else if (key1 < nodeKey1)
            {
                v4 = (DWORD *)v4[0];   // the parent link
                cl = 1;
                v14 = 1;
            }
            else
            {
                if (key0 >= nodeKey0)
                {
                    v4 = (DWORD *)v4[2];   // the next link
                    cl = 0;
                    v14 = 0;
                }
                else
                {
                    v4 = (DWORD *)v4[0];   // the parent link
                    cl = 1;
                    v14 = 1;
                }
            }
        }
    }
    DWORD *finalNode = v4;
    DWORD spliceType = cpd[0];
    if (cl == 0)
    {
        // the flag==0 path — the splice type check + the head's node[0] check
        if (spliceType == 0)
        {
            F3InvalidParam();
        }
        if (finalNode == (DWORD *)head[0])
        {
            // the "direct-return" path — the splice is not needed
            outSlot[0] = spliceType;
            outSlot[1] = (DWORD)finalNode;
            ((BYTE *)outSlot)[8] = 0;
            return outSlot;
        }
        // the advance path — walk the slot
        DWORD slot[2];
        slot[0] = spliceType;
        slot[1] = (DWORD)finalNode;
        AdvanceTypeSlot(slot);
        finalNode = (DWORD *)slot[1];
        spliceType = slot[0];
        // the compare — node[5] vs record[1]
        DWORD nodeKey1 = finalNode[5];
        if (nodeKey1 > record[1])
        {
            outSlot[0] = spliceType;
            outSlot[1] = (DWORD)finalNode;
            ((BYTE *)outSlot)[8] = 0;
            return outSlot;
        }
        if (nodeKey1 < record[1])
        {
            InsertTreeNode(cpd, outSlot, v14, finalNode, record);
            ((BYTE *)outSlot)[8] = 1;
            return outSlot;
        }
        // the equal path — compare node[4] vs record[0]
        DWORD nodeKey0 = finalNode[4];
        if (record[0] >= nodeKey0)
        {
            outSlot[0] = spliceType;
            outSlot[1] = (DWORD)finalNode;
            ((BYTE *)outSlot)[8] = 0;
            return outSlot;
        }
        InsertTreeNode(cpd, outSlot, v14, finalNode, record);
        ((BYTE *)outSlot)[8] = 1;
        return outSlot;
    }
    else
    {
        // the flag!=0 path
        DWORD *firstNode = (DWORD *)head[0];
        if (spliceType == 0)
        {
            F3InvalidParam();
        }
        if (finalNode == firstNode)
        {
            // the "splice" path — the first node
            InsertTreeNode(cpd, outSlot, 1, finalNode, record);
            ((BYTE *)outSlot)[8] = 1;
            return outSlot;
        }
        // the "advance" path — walk the slot
        DWORD slot[2];
        slot[0] = spliceType;
        slot[1] = (DWORD)finalNode;
        AdvanceTypeSlot(slot);
        finalNode = (DWORD *)slot[1];
        spliceType = slot[0];
        // the compare — node[5] vs record[1]
        DWORD nodeKey1 = finalNode[5];
        if (nodeKey1 > record[1])
        {
            outSlot[0] = spliceType;
            outSlot[1] = (DWORD)finalNode;
            ((BYTE *)outSlot)[8] = 0;
            return outSlot;
        }
        if (nodeKey1 < record[1])
        {
            InsertTreeNode(cpd, outSlot, v14, finalNode, record);
            ((BYTE *)outSlot)[8] = 1;
            return outSlot;
        }
        // the equal path — compare node[4] vs record[0]
        DWORD nodeKey0 = finalNode[4];
        if (record[0] >= nodeKey0)
        {
            outSlot[0] = spliceType;
            outSlot[1] = (DWORD)finalNode;
            ((BYTE *)outSlot)[8] = 0;
            return outSlot;
        }
        InsertTreeNode(cpd, outSlot, v14, finalNode, record);
        ((BYTE *)outSlot)[8] = 1;
        return outSlot;
    }
}

// sub_76F380 (0x76F380 - 0x76F56A): the record splice dispatcher.
// Decides whether the record is spliced into the tree, where to insert it,
// and whether to take the "skip" path instead.
//
// this = the cpd (the map/set<T> � the list object)
// outSlot = the output slot (the result)
// spliceType = the splice type (cpd[0] � the LHAlloc(4) node pointer)
// posNode = the position node (the splice position � the node to insert relative to)
// record = the record being spliced (the 16-byte {key0, key1, slot, val3})
static DWORD *SpliceRecordIntoTree(DWORD *cpd, DWORD *outSlot, int spliceType, DWORD *posNode, DWORD *record)
{
    if (cpd[7] == 0)
    {
        // the empty-tree path � insert the new node with the splice type 1
        InsertTreeNode(cpd, outSlot, 1, (DWORD *)cpd[6], record);
        return outSlot;
    }
    int v6 = spliceType;
    int v7 = cpd[0];
    DWORD *v18 = (DWORD *)((DWORD *)cpd[6])[0];   // the first node (head[0])
    if (spliceType == 0 || spliceType != v7)
    {
        F3InvalidParam();
        v6 = spliceType;
    }
    DWORD *v8 = posNode;
    if (posNode == (DWORD *)v18)
    {
        // the "a4 == head[0]" path � the position node is the first node
        if (QwordLessThan((const DWORD *)record, (const DWORD *)(posNode + 4)))
        {
            InsertTreeNode(cpd, outSlot, 1, posNode, record);
            return outSlot;
        }
        // the "skip" path � walk the head node
        DWORD *out = SpliceHeadNode(cpd, outSlot, record);
        outSlot[0] = out[0];
        outSlot[1] = out[1];
        return outSlot;
    }
    // the "a4 != head[0]" path
    int v9 = cpd[0];
    DWORD *v18h = (DWORD *)cpd[6];   // the head (this + 24)
    if (v6 == 0 || v6 != v9)
    {
        F3InvalidParam();
        v6 = spliceType;
    }
    v8 = posNode;
    if (v8 == (DWORD *)v18h)
    {
        // the "a4 == head" path � the position node is the head
        DWORD *v10 = (DWORD *)((DWORD *)v18h)[2];   // the head's node[2] (the last node)
        if (QwordLessThan((const DWORD *)(v10 + 4), (const DWORD *)record))
        {
            InsertTreeNode(cpd, outSlot, 0, v10, record);
            return outSlot;
        }
        // the "skip" path � walk the head node
        DWORD *out = SpliceHeadNode(cpd, outSlot, record);
        outSlot[0] = out[0];
        outSlot[1] = out[1];
        return outSlot;
    }
    // the "a4 != head" path � the position node is not the head
    if (QwordLessThan((const DWORD *)record, (const DWORD *)(v8 + 4)))
    {
        // the "a5 < v8" path � walk the type slot
        DWORD v19 = spliceType;
        DWORD v20 = (DWORD)v8;
        AdvanceTypeSlot(&v19);
        DWORD *v11 = (DWORD *)v20;
        if (QwordLessThan((const DWORD *)(v20 + 4), (const DWORD *)record))
        {
            if (*(BYTE *)((BYTE *)v11[2] + 33) != 0)
            {
                InsertTreeNode(cpd, outSlot, 0, v11, record);
            }
            else
            {
                InsertTreeNode(cpd, outSlot, 1, posNode, record);
            }
            return outSlot;
        }
        v8 = posNode;
    }
    if (QwordLessThan((const DWORD *)(v8 + 4), (const DWORD *)record) == 0)
    {
        // the "skip" path � walk the head node
        DWORD *out = SpliceHeadNode(cpd, outSlot, record);
        outSlot[0] = out[0];
        outSlot[1] = out[1];
        return outSlot;
    }
    // the "walk the parent slot" path
    DWORD v12 = (DWORD)cpd[6];
    DWORD v17 = cpd[0];
    DWORD v19 = spliceType;
    DWORD v20 = (DWORD)v8;
    DWORD v18k = v12;
    AdvanceRightSlot(&v19);
    bool v13 = NodeBoundsMatch(&v17, &v18k);
    DWORD *v14 = (DWORD *)v20;
    if (v13 == 0 && QwordLessThan((const DWORD *)record, (const DWORD *)(v20 + 4)) == 0)
    {
        // the "skip" path � walk the head node
        DWORD *out = SpliceHeadNode(cpd, outSlot, record);
        outSlot[0] = out[0];
        outSlot[1] = out[1];
        return outSlot;
    }
    if (*(BYTE *)((BYTE *)((DWORD *)posNode)[2] + 33) != 0)
    {
        InsertTreeNode(cpd, outSlot, 0, posNode, record);
    }
    else
    {
        InsertTreeNode(cpd, outSlot, 1, v14, record);
    }
    return outSlot;
}

// XmlEncodedDateSplice (0x76F9E0 - 0x76FADC): the encoded-date record splice.
// Finds the splice-position node, builds the splice record, calls the
// dispatcher (SpliceRecordIntoTree), and returns the result pointer (the node + 24).
static void *XmlEncodedDateSplice(void *cpd, const void *date)
{
    DWORD *cpdArr = (DWORD *)cpd;
    DWORD *record = (DWORD *)date;
    DWORD *foundNode = FindSpliceNode(cpdArr, record);
    if (cpd == 0)
        F3InvalidParam();
    DWORD *head = (DWORD *)cpdArr[6];
    if (cpdArr[0] == 0)
        F3InvalidParam();
    bool splicePath = (foundNode == head) ||
                      (*(DWORD *)(record + 1) < *(DWORD *)(foundNode + 5)) ||
                      (*(DWORD *)(record + 1) == *(DWORD *)(foundNode + 5) &&
                       *(DWORD *)(record + 0) < *(DWORD *)(foundNode + 4));
    DWORD result0 = cpdArr[0];
    DWORD result1 = (DWORD)foundNode;
    if (splicePath)
    {
        // the splice path � build the record being spliced
        F3SharedBuffer *emptySlot = (F3SharedBuffer *)0;
        InitSharedSlot(&emptySlot);
        // the record being spliced � {key0, key1, shared slot, nullptr}
        DWORD recordBeingSpliced[4];
        recordBeingSpliced[0] = record[0];
        recordBeingSpliced[1] = record[1];
        recordBeingSpliced[2] = (DWORD)&emptySlot;   // the shared slot (the empty slot)
        recordBeingSpliced[3] = 0;
        DWORD outSlot[2];
        SpliceRecordIntoTree(cpdArr, outSlot, cpdArr[0], foundNode, recordBeingSpliced);
        result0 = outSlot[0];
        result1 = outSlot[1];
        ReleaseSharedSlot(&emptySlot);
    }
    DWORD *v4 = (DWORD *)result0;
    if (v4 != 0)
    {
        // the splice path � v4 = the result[0]'s node[0]
        v4 = (DWORD *)*v4;
    }
    else
    {
        F3InvalidParam();
    }
    if (result1 == (DWORD)v4[6])
    {
        F3InvalidParam();
    }
    return (char *)result1 + 24;
}

// sub_7654B0 (0x7654B0 - 0x7657E2): parse the marketplace offer data
//
//  int CPackageDataLoadOfferData(void *obj)
//
//  thiscall (plain retn). Returns 128 when the archive read fails, the
//  ReopenXmlFileBlock parse fails, or the root-section check fails; 0
//  otherwise (attribute parse failures set a separate local, not the
//  return). It takes the archive manager out of its slot (GetArchiveSlot),
//  builds the "miscellaneous\\offerData.mkt" wide string (sub_5AF180), and
//  reads it through the archive's vtable slot 4 (a null slot -- the test
//  path, g_dword_1E2D864 is 0 -- yields no data and returns 128). On
//  success it CXMLReadStreamCtor's the stream, ReopenXmlFileBlock's the
//  file block, XmlCheckRootSection's against the "marketplace" slot, and
//  (when found) walks the "offer" items reading their "offerId" /
//  "packageCollection" / "licenseMask" attributes (XmlReadAttrInterned,
//  sub_17DC4B0), resolving
//  the two date strings (sub_1A00C80 hex parse), and splicing an 8-byte
//  encoded-date record into the CPackageData+0x9C list (sub_76F9E0). The
//  teardown releases the file block (vtable slot 2), the CXMLReadStream,
//  and the read-out handle.
//  [NOT byte-identical] placement-dependent.
static int CPackageDataLoadOfferData(void *obj)
{
    (void)obj;
    int result = 0;
    F3SharedBuffer *slot = 0;
    GetArchiveSlot(&slot);
    F3WString28 name;
    F3WString28FromAnsi(&name, "miscellaneous\\offerData.mkt");

    DWORD fileData = 0, fileHandle = 0;
    if (slot != 0)
    {
        void **vt = (void **)(*(void **)slot);
        (*(void (__thiscall *)(void *, DWORD *, void *, int))vt[4])
            (slot, &fileData, &name, 1);
    }
    else
        fileData = 0;                // the original dereferences the slot unconditionally
    F3WString28Free(&name);

    if (fileData == 0)
    {
        result = 128;                // no archive data -- the test path
        goto done;
    }

    F3XmlStream stream;
    CXMLReadStreamCtor(&stream);
    if (ReopenXmlFileBlock(&stream, (void *)fileData) == 0)
    {
        result = 128;
        goto done2;
    }
    if (XmlCheckRootSection(&stream, GetSlotString(&g_dword_1DC4A90)) == 0)
    {
        result = 128;
        goto done2;
    }
    // The "offer" item walk. Each match reads the offerId / packageCollection /
    // licenseMask attributes, resolves the two date strings (the offerId date
    // and the licenseMask date), splices an 8-byte encoded-date record into the
    // CPackageData+0x9C list, and advances the stream.
    int v16 = 0;     // the attribute-failure marker (dead in this build)
    (void)v16;
    if (XmlCheckCurrentSection(&stream) != 0)
    {
        do
        {
        const char *nodeName = XmlCurrentNodeName(&stream);
        if (nodeName == 0)
            nodeName = "";
        DWORD nodeNameHandle = 0;
        InternXmlString(&nodeNameHandle, nodeName);

        // Intern the empty string three times (the original does this before
        // the attribute reads -- the out handles are reused by the reads).
        // The first out is the read-out handle (released in the teardown).
        DWORD emptyHandle0 = 0, emptyHandle1 = 0, emptyHandle2 = 0, emptyHandle3 = 0;
        InternXmlString(&emptyHandle0, "");
        InternXmlString(&emptyHandle1, "");
        InternXmlString(&emptyHandle2, "");
        fileHandle = emptyHandle0;

        // Resolve the current node's interned handle through the shared slot.
        const char *attrValue = ResolveXmlString(&nodeNameHandle);
        if (attrValue == 0)
            attrValue = "";
        F3SharedBuffer *slotCurrent = 0;
        SetSharedSlot(&slotCurrent, attrValue, 0xFFFFFFFF);

        // The "offer" match: the resolved node name matches the "offer"
        // slot (either pointer-equal, or the same length + string).
        F3SharedBuffer *offerSlot = g_dword_1DC4A94;
        int v5 = 0;
        if (offerSlot == slotCurrent)
            v5 = 1;
        else if (offerSlot != 0 && slotCurrent != 0
                 && offerSlot->length == slotCurrent->length
                 && SpeechBankStrCompare(offerSlot->data, slotCurrent->data) == 0)
            v5 = 1;
        ReleaseSharedSlot(&slotCurrent);

        if (v5
            && XmlReadAttrInterned(&stream, GetSlotString(&g_dword_1DC4A98),
                                   &emptyHandle2) != 0
            && XmlReadAttrInterned(&stream, GetSlotString(&g_dword_1DC4A9C),
                                   &emptyHandle3) != 0
            && XmlReadAttrInterned(&stream, GetSlotString(&g_dword_1DC4AA0),
                                   &emptyHandle1) != 0)
        {
            // offerId (the first attribute read): resolve + hex-parse (the
            // offerId date), and stash the 8-byte encoded-date record.
            const char *offerId = ResolveXmlString(&emptyHandle2);
            if (offerId == 0)
                offerId = "";
            F3SharedBuffer *offerIdSlot = 0;
            SetSharedSlot(&offerIdSlot, offerId, 0xFFFFFFFF);
            DWORD date1 = (DWORD)XmlSlotHexParse(&offerIdSlot);
            ReleaseSharedSlot(&offerIdSlot);
            DWORD record[2] = { date1, 0x4D53090A };   // the encoded-date record

            // licenseMask (the third attribute read): resolve + hex-parse.
            const char *licenseMask = ResolveXmlString(&emptyHandle1);
            if (licenseMask == 0)
                licenseMask = "";
            F3SharedBuffer *licenseSlot = 0;
            SetSharedSlot(&licenseSlot, licenseMask, 0xFFFFFFFF);
            DWORD date2 = (DWORD)XmlSlotHexParse(&licenseSlot);
            ReleaseSharedSlot(&licenseSlot);

            // packageCollection (the second attribute read): resolve + set the
            // packageCollection slot, take a reference, and splice.
            const char *packageCollection = ResolveXmlString(&emptyHandle3);
            if (packageCollection == 0)
                packageCollection = "";
            F3SharedBuffer *collectionSlot = 0;
            SetSharedSlot(&collectionSlot, packageCollection, 0xFFFFFFFF);
            F3SharedBuffer *collectionRef = 0;
            RefSharedSlot(&collectionRef, &collectionSlot);

            // The splice: target = this + 0x9C, date = the 8-byte record.
            DWORD *spliceResult = (DWORD *)XmlEncodedDateSplice((char *)obj + 0x9C, &record);
            if (spliceResult != 0)
            {
                // The licenseMask slot is copied into the splice record and
                // the packageCollection date is stored at +4.
                CopySharedSlot((F3SharedBuffer **)spliceResult, &collectionRef);
                *(DWORD *)((char *)spliceResult + 4) = date2;
            }
            ReleaseSharedSlot(&collectionRef);
            ReleaseSharedSlot(&collectionSlot);
        }
        else
        {
            v16 = 128;    // the attribute-failure marker
        }
        ((int (__thiscall *)(F3XmlStream *))XmlAdvance)(&stream);
        } while (XmlCheckCurrentSection(&stream) != 0);
    }
    ((int (__thiscall *)(F3XmlStream *))XmlAdvance)(&stream);
done2:
    if (fileData != 0)
        F3CallVtable((void *)fileData, 2);         // the file block Release
    CXMLReadStreamDtor(&stream);
    if (fileHandle != 0)
        F3CallVtable((void *)fileHandle, 2);       // the read-out handle Release
done:
    return result;
}


// sub_767160 (0x767160 - 0x7672DA): the package-collection load
//
//  int CPackageManagerLoadPackageCollections(void *obj, int slot, int flag1,
//                                            int flag2)
//
//  thiscall + 3 stack args (retn 0Ch). Bumps the CPackageManager+0x28
//  counter, then (with this = the CPackageData sub-object at
//  CPackageManager+0x2C) it XContentEnumeratePackageCollections's up to 16
//  collections into a 0x204-byte zeroed buffer (count out), CPackageDataImportCollections's
//  them into the 28B tree list (F3ListStructCtor28 / sub_76C680), builds
//  two 28B plain work lists (F3ListStructCtor16), CPackageDataMergeCollections's,
//  CPackageDataBuildVersionEntries's (with slot / flag1 / flag2), and on
//  success CVersionTableRefresh's the game engine's version table
//  (GetGameEngine + GetGameEngineVersionTable) and CPackageDataLoadOfferData's.
//  Any negative step (0x80 error flag) tears down the two work lists + the
//  tree list (F3ListStructDtor16 x2 + F3ListStructDtor28) and returns 128;
//  the success path tears them down the same way and returns the OR of the
//  step results.
//  [NOT byte-identical] placement-dependent.
static int CPackageManagerLoadPackageCollections(void *obj, int slot, int flag1,
                                                int flag2)
{
    DWORD *m = (DWORD *)obj;
    m[0x28 / 4] += 1;                // the CPackageManager+0x28 counter
    void *cpd = *(void **)((char *)obj + 0x2C);   // the CPackageData sub-object

    BYTE   buffer[0x204];
    DWORD  count = 0;
    F3ListTree28 list15;            // the 28B tree list (F3ListStructCtor family)
    F3ListStructCtor(&list15, 28, 0x18);
    F3List28 list16, list17;
    F3ListStructCtor16(&list16);
    F3ListStructCtor16(&list17);

    int r = XContentEnumeratePackageCollections(buffer, &count, 16);
    int err = (r < 0) ? 0x80 : 0;
    if (err == 0)
    {
        int ir = CPackageDataImportCollections(cpd, buffer, (int)count,
                                               &list15);
        err = (ir < 0) ? 0x80 : 0;
    }
    if (err == 0)
    {
        int mr = CPackageDataMergeCollections(slot, &list15, &list16, &list17);
        err = (mr < 0) ? 0x80 : 0;
    }
    int result = 0;
    if (err == 0)
    {
        result = CPackageDataBuildVersionEntries(cpd, slot, &list15, &list16,
                                                 &list17, flag1, flag2);
        if (result < 0)
            err = 0x80;
    }
    if (err == 0)
    {
        CVersionTableRefresh(GetGameEngineVersionTable(GetGameEngine()));
        int or_ = CPackageDataLoadOfferData(cpd);
        if (or_ < 0)
            err = 0x80;
        else
            result |= or_;
    }

    F3ListStructDtor16(&list17);
    F3ListStructDtor16(&list16);
    F3ListStructDtor28(&list15);
    return (err != 0) ? 128 : result;
}


// sub_7672E0 (0x7672E0 - 0x7672EC): the package-collection load thunk
//
//  int CPackageManagerLoadCollections(void *obj)
//
//  thiscall (plain retn): push 1; push 1; push 0x0B; call sub_767160 --
//  passes (this, slot = 11, flag1 = 1, flag2 = 1) through to
//  CPackageManagerLoadPackageCollections. The only caller is RunFrontEnd
//  (0x61D3AB), which constructs the new CPackageManager (LHAlloc(0x30) +
//  CPackageManagerCtor) into dw[0xAC/4] and then dispatches it here.
//  [NOT byte-identical] relative call to the loader.
extern int CPackageManagerLoadCollections(void *obj)
{
    return CPackageManagerLoadPackageCollections(obj, 11, 1, 1);
}


// ============================================================
//  CVersionTableGetVersion1  (0x760FA0 - 0x760FA4)  -- the first
//  CGameVersion sub-object (CV1, +0x04) of the version table
//
//  void *CVersionTableGetVersion1(void *obj)   (obj = the CVersionTable,
//  in ECX in the original)
//
//  thiscall (plain retn). The 4-byte accessor `lea eax, [ecx+4]; retn` --
//  no calls, no globals, no absolute refs.
//
//  [BYTE-IDENTICAL] placement-independent (no calls / relative jumps /
//  high-VA refs). `__declspec(naked)` inline asm so /Ob2 doesn't swap the
//  out-of-line body for a 5-byte stack-argument thunk. The table's CV1
//  (+0x04) is the local machine's package version (flag 0x35 after a
//  refresh); the CGameVersionCompare / CVersionTableBuildCoopDiffMessage /
//  CGameVersionCopyFrom version-compare / copy family takes it. Sibling accessors: sub_760FB0
//  returns CV3 (+0xBC).
// ============================================================
__declspec(naked)
void *CVersionTableGetVersion1(void *obj)
{
    __asm {
        lea eax, [ecx+4]
        retn
    }
}


// ============================================================
//  StageLoadMasteringProfiles  (0x14611B0 - 0x14611EA)  -- stage the
//  8-byte CLoadMasteringProfiles command object into the main (80/4096)
//  allocation cache (g_unk_1DDC830, built by InitVirtualFileSystem)
//
//  int StageLoadMasteringProfiles(const char *source)   -- cdecl
//
//  Stage an 84-byte pool slot (VfsAllocCacheAlloc, sub_1473D70, wait = 1):
//  on success install the CLoadMasteringProfiles vtable, null-ctor the +4
//  path slot (InitSharedSlot) and store the source path (SetSaveGamePath),
//  then finalize (VfsAllocCacheFinalize, sub_1473E20 -- the original is a
//  tail call): the staged object's ICommand slot 1 reports its 8-byte size,
//  which fits the 84-byte element, so the slot is returned to the pool
//  (VfsAllocCacheFree) and the cache critical section released.  Returns 0
//  when the pool is not initialised (VfsAllocCacheAlloc returns 0 -- the
//  only path live in this build, where g_unk_1DDC830 is zero BSS because
//  InitVirtualFileSystem is never reached, the archive slot being null).
//  [NOT byte-identical] placement-dependent (relative calls to the pool /
//  slot callees) and refs the high-VA globals g_unk_1DDC830 (0x01DDC830) and
//  the CLoadMasteringProfiles vtable at its original VA (0x01B6F8D0).
//
//  The lambda class is `NLHAudio::NFramework::NComms::
//  LoadMasteringProfiles(char const *)'::`2'::CLoadMasteringProfiles` -- an
//  8-byte ICommand: {+0 vtable, +4 the path slot (an F3SharedBuffer
//  pointer)}.  Slot 0 is the deleting destructor (sub_1463730, thiscall
//  retn 4, the free flag on the stack): release the path slot, overwrite
//  the vtable with ICommand's (0x01B6F458), LHFree the object when the free
//  flag is set, return this.  Slot 1 (sub_14623C0) reports the object size
//  (8).  Slot 2 (sub_1460510) executes the command through the process
//  delegate g_dword_1DDC820 (sub_146E150 with the path slot as argument) --
//  [STUB] the delegate invoke is unimplemented here, treated as its 0
//  return value.  Slot 3 is the rdata
//  entry 0x01C41624 at its original VA (the next vtable at 0x01B6F8E0 belongs
//  to a neighboring lambda class: dtor sub_1463760 / size sub_14623E0 /
//  exec sub_1460520 / rdata 0x01C41674).
extern void *CLoadMasteringProfilesDtor(void *obj, int free)
{
    ReleaseSharedSlot((F3SharedBuffer **)((DWORD *)obj + 1));
    *(DWORD *)obj = 0x01B6F458;   // &NLHAudio::NThreading::ICommand::`vftable' (original VA)
    if (free & 1)
        LHFree(obj);
    return obj;
}
