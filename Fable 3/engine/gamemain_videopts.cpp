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


extern void *g_CXMLReadStreamVtable[32]  = { 0 };

extern void *g_CXMLWriteStreamVtable[32] = { 0 };


// sub_17DC6D0 (defined below): the real vtable[1] slot (enter a section)
extern char FindXmlSection(F3XmlStream *obj, const char *name);

// sub_17DC680 / sub_17DC3A0 / sub_17DC470 (defined below): the real
// vtable[2] / [3] / [10] slots (check the current root element by name,
// advance to the next sibling, and read a named boolean attribute). These are
// the LHXML reader slots the VFS-config root reader (VfsLoadConfigRoot) uses.
extern char XmlCheckRootSection(F3XmlStream *obj, const char *name);

extern int  XmlAdvance(F3XmlStream *obj);

extern char XmlReadBoolAttr(F3XmlStream *obj, void *name, BYTE *out);

// sub_17DBE60 (defined below): the real vtable[8] slot (read the current
// element's value as an int64/hex word into *out)
extern void XmlReadAttrValue64(F3XmlStream *obj, DWORD *out);

// sub_17DC020 / sub_17DBE10 (defined below): the real vtable[5] / [9] slots
// (read the current element's value as a bool, and as an int)
extern void XmlReadBool(void);

extern void XmlReadInt(F3XmlStream *obj, int *out);

// sub_17DC4B0 (defined below): the real vtable[11] slot (intern the
// current element's named attribute value and hand back its handle)
extern char XmlReadAttrInterned(F3XmlStream *obj, const char *name, DWORD *outHandle);

// sub_17E6EF0 (defined below): find the named attribute's value string on a
// node (the attribute list at node+0x20)
extern const char *XmlFindAttrValue(DWORD *node, const char *name);

// sub_17E4D10 (defined below): intern an XML string in the global table
extern void InternXmlString(DWORD *outHandle, const char *src);


// ============================================================
//  LHXML report handler (off_1D94CA0)
//
//  The LHXML module forwards parser / reader errors to a single global
//  report handler (off_1D94CA0, type int (__cdecl *)(char *message)); the
//  report builder sub_17E4FA0 formats the message (vprintf + vsprintf_s into
//  a growing buffer) and calls it. The saved video-options loader installs a
//  silent no-op handler (nullsub_33) for the duration of the file read.
// ============================================================
typedef int (__cdecl *F3XmlReportHandler)(char *message);


// sub_40E6D0 / sub_40E780 / sub_40E830 (the three identical option-map
// ctors): the 4-byte wrapper { &obj } into obj+0x00, then the sentinel node.
static void InitOptionMapBase(F3OptionMap *obj, void *a2, void *a3)
{
    (void)a2;
    (void)a3;
    DWORD *w = (DWORD *)LHAlloc(4);
    if (w != 0)
        *w = (DWORD)obj;
    obj->wrapper = w;
    InitOptionMapRoot(obj);
}

extern void InitIntOptionMap(F3OptionMap *obj, void *a2, void *a3)    { InitOptionMapBase(obj, a2, a3); }   // sub_40E6D0

extern void InitFloatOptionMap(F3OptionMap *obj, void *a2, void *a3)  { InitOptionMapBase(obj, a2, a3); }   // sub_40E780

void InitDetailOptionMap(F3OptionMap *obj, void *a2, void *a3) { InitOptionMapBase(obj, a2, a3); }   // sub_40E830 (declared in gamemain.h for gamethread.cpp)


// sub_1A012C0 (0x1A012C0 - 0x1A0131C): take a ref of the source slot's block
F3SharedBuffer **EngRefSharedSlot(F3SharedBuffer **dst, F3SharedBuffer **src)   // xlip.h
{
    *dst = 0;
    InterlockedIncrement(&g_Addend);
    if (src != dst)
    {
        if (*dst != 0)
        {
            if (InterlockedDecrement(&(*dst)->refcount) <= 0 && *dst != 0)
                SharedBufferFree(*dst);
            *dst = 0;
        }
        if (*src != 0)
        {
            *dst = *src;
            InterlockedIncrement(&(*dst)->refcount);
        }
    }
    return dst;
}


// ============================================================
//  Shared-slot string-build cluster (the "settings file path" helpers that
//  RunFrontEnd and the settings subsystem drive). The game keeps the
//  settings-directory path in one global shared slot and builds concrete file
//  paths by taking a fresh ref of it and appending a literal filename.
//
//  g_dword_1DBE2F0 is the settings-directory shared-slot global (the IDA name
//  is "dword_1DBE2F0"): .bss (starts null), populated by the settings
//  subsystem before the paths below are built. It is also the base slot used
//  by sub_67C910 / MakeAbnormalShutdownPath / the AccessibilitySettings.xml
//  builders. Exposed to the worker module (SaveSettingsBeforeExit,
//  gamemain.h) which rebuilds the AccessibilitySettings.xml path.
// ============================================================
F3SharedBuffer *g_dword_1DBE2F0 = 0;   // 0x1DBE2F0: settings-directory path slot


// sub_776FD0 / sub_777050 / sub_7770D0 (the three identical map copy-ctors):
// fresh wrapper + sentinel in the destination, then the tree copy
static void CopyOptionMapBase(F3OptionMap *obj, const F3OptionMap *src)
{
    DWORD *w = (DWORD *)LHAlloc(4);
    if (w != 0)
        *w = (DWORD)obj;
    obj->wrapper = w;
    F3OptionNode *node = (F3OptionNode *)LHAlloc(24);
    if (node != 0)
    {
        node->link0 = 0;
        node->link1 = 0;
        node->link2 = 0;
    }
    node->color = 1;
    obj->root = node;
    node->leaf = 1;
    node->link1 = node;
    node->link0 = node;
    node->link2 = node;
    obj->count = 0;
    CopyOptionTree(obj, src);
}

static void CopyIntOptionMap(F3OptionMap *obj, const F3OptionMap *src)    { CopyOptionMapBase(obj, src); }   // sub_776FD0

static void CopyFloatOptionMap(F3OptionMap *obj, const F3OptionMap *src)  { CopyOptionMapBase(obj, src); }   // sub_777050

static void CopyDetailOptionMap(F3OptionMap *obj, const F3OptionMap *src) { CopyOptionMapBase(obj, src); }   // sub_7770D0


// sub_410AB0 / sub_410CC0 (the Int / Float recursive subtree destructions;
// the Detail variant sub_410ED0 skips the key release): for each non-leaf
// node, destroy the right subtree, drop the key ref (freeing it at 0), drop
// the live-slot counter, and free the node
static void DestroyOptionSubtree(F3OptionNode *node)
{
    for (F3OptionNode *n = node; n->leaf == 0; )
    {
        DestroyOptionSubtree(n->link2);
        F3SharedBuffer *key = n->key;
        F3OptionNode *next = n->link0;
        if (key != 0)
        {
            if (InterlockedDecrement(&key->refcount) <= 0 && key != 0)
                SharedBufferFree(key);
            n->key = 0;
        }
        InterlockedDecrement(&g_Addend);
        n->key = 0;
        LHFree(n);
        n = next;
    }
}


// sub_40ECC0 / sub_40EEE0 / sub_40F100 (the "find the sentinel node in the
// map" steps, each taking its identity branch here): destroy the sentinel's
// left subtree, reset the sentinel's links, and write the discarded 8-byte
// result. Then free the sentinel node and the wrapper via the game heap and
// null the object's fields.
static void DestroyOptionMap(F3OptionMap *obj)
{
    DestroyOptionSubtree(obj->root->link1);
    obj->root->link1 = obj->root;
    obj->count = 0;
    obj->root->link0 = obj->root;
    obj->root->link2 = obj->root;
    LHFree(obj->root);            // the sentinel node (dword_2075B24 + 16)
    obj->root = 0;
    obj->count = 0;
    LHFree(obj->wrapper);         // the 4-byte wrapper (dword_2075B24 + 16)
}


// sub_40E1F0 (0x40E1F0 - 0x40E320): destroy the three contiguous option maps
extern void DestroyOptionMaps(void *obj)
{
    F3OptionMap *base = (F3OptionMap *)obj;
    DestroyOptionMap(base + 2);   // the Detail map (+0x40, sub_40E3D0)
    DestroyOptionMap(base + 1);   // the Float map (+0x20, sub_40E350)
    DestroyOptionMap(base);       // the Int map (+0x00, the inline tail)
}


// sub_411D90 (0x411D90 - 0x411DC3, IDA sub_1_411D80) -- release the two
// shared slots at +0 / +4 of an 8-byte pair (a detail map node's +0x0C key
// pair): for each non-null block, drop the block refcount (free the block via
// SharedBufferFree at 0, zero the slot) and drop the live-slot counter
// g_Addend -- +4 first, then +0.  Local copy of the gamethread.cpp
// F3ReleaseSlotPair helper (the same sub_411D90 body).
static void F3ReleaseDetailKeyPair(void *p)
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


// sub_410ED0 (0x410ED0 - 0x410F33, IDA DestroyDetailOptionSubtree) -- the
// Detail variant of the recursive subtree destruction: the same post-order
// walk as DestroyOptionSubtree (sub_410AB0) but the node's 8-byte key pair
// (+0x0C) is released through F3ReleaseDetailKeyPair (sub_411D90) instead of
// the single-key release, and the node is freed through the game heap
// ([dword_2075AE4 + 0x10] slot -- modelled as LHFree).
static void DestroyDetailOptionSubtree(F3OptionNode *node)
{
    for (F3OptionNode *n = node; n->leaf == 0; )
    {
        DestroyDetailOptionSubtree(n->link2);
        F3OptionNode *next = n->link0;
        F3ReleaseDetailKeyPair((char *)n + 0x0C);
        LHFree(n);
        n = next;
    }
}


// ClearOptionMapInt / ClearOptionMapFloat / ClearOptionMapDetail
// (sub_40ECC0 0x40ECC0 / sub_40EED0 0x40EEE0 / sub_40F0F0 0x40F100) -- the
// three option-map CLEAR steps (the Int / Float / Detail variants are 226-byte
// clones differing only in the subtree destruction: the Float variant
// sub_40EED0 calls the byte-identical DestroyFloatOptionSubtree (sub_410CC0),
// so it shares the Int body; the Detail variant uses
// DestroyDetailOptionSubtree).  Each: destroy the sentinel's left subtree,
// reset the sentinel's links and the count, and write the discarded 8-byte
// {wrapper, root} result (every caller ignores it).  The slow "erase by
// iteration" branch (the a4 != root->link0 path with its
// __invalid_parameter_noinfo checks) is unreachable: every caller
// (CopyOptionMaps below and the DestroyOptionMaps family) derives all six
// arguments from the map itself, so the identity fast path always runs.
static void ClearOptionMapInt(F3OptionMap *obj)
{
    DestroyOptionSubtree(obj->root->link1);
    obj->root->link1 = obj->root;
    obj->count = 0;
    obj->root->link0 = obj->root;
    obj->root->link2 = obj->root;
}

static void ClearOptionMapFloat(F3OptionMap *obj)  { ClearOptionMapInt(obj); }   // sub_40EED0

static void ClearOptionMapDetail(F3OptionMap *obj)
{
    DestroyDetailOptionSubtree(obj->root->link1);
    obj->root->link1 = obj->root;
    obj->count = 0;
    obj->root->link0 = obj->root;
    obj->root->link2 = obj->root;
}


// CopyOptionMaps  (sub_1_487040, 0x487050 - 0x4870E4)  -- copy the source
// option-map triple into the destination triple: for each of the three maps
// (Int / Float / Detail), when the destination map differs from the source
// map, clear the destination tree (the ClearOptionMapInt / Float / Detail
// steps above) and deep-copy the source tree (CopyOptionTree, sub_487270 /
// sub_4872F0 / sub_487370).  Returns the destination in the original (unused
// at both CGameRendererApplySavedOptionsImpl call sites).
// [NOT byte-identical] placement-dependent (the relative E8 calls).
//
//  void CopyOptionMaps(F3OptionMap *dst, const F3OptionMap *src)
//
extern void CopyOptionMaps(F3OptionMap *dst, const F3OptionMap *src)
{
    if (dst != src)
    {
        ClearOptionMapInt(dst);
        CopyOptionTree(dst, src);
    }
    if (dst + 1 != src + 1)
    {
        ClearOptionMapFloat(dst + 1);
        CopyOptionTree(dst + 1, src + 1);
    }
    if (dst + 2 != src + 2)
    {
        ClearOptionMapDetail(dst + 2);
        CopyOptionTree(dst + 2, src + 2);
    }
}


// sub_1A00C20 (0x1A00C20 - 0x1A00C2F): the C string of a shared slot
const char *GetSlotString(F3SharedBuffer **slot)
{
    F3SharedBuffer *block = *slot;
    return (block != 0) ? block->data : "";   // Str1 (the empty string)
}


// SpeechBankStrCompare (0x403F10, formerly sub_403F10) - the generic byte-wise
// C string compare: 0 equal / -1 less / 1 greater (byte-wise signed compare of
// the two payloads, length not part of the comparison).  Static copy of the one
// in gamemain_banks.cpp (kept local so this module need not depend on the bank
// file).
static int F3OptionStrCompare(const char *a1, const char *a2)
{
    while (1)
    {
        char v4 = *a1;
        if (*a1 == 0 && *a2 == 0)
            return 0;
        if (v4 < *a2)
            return -1;
        if (v4 > *a2)
            break;
        ++a1;
        ++a2;
    }
    return 1;
}


//  F3OptionLookupKey  (0x4122E0 - 0x412332)  -- the option-tree key lookup
//
//  Descends the option-map red-black tree from the sentinel's left child
//  (root->link1, +0x04 of the sentinel node) toward the slot key.  At each
//  node the original dispatches:
//    - the node's key block == the slot's block  -> remember the node, descend
//      left (link0)
//    - the node's key block == null              -> descend right (link2)
//    - the slot's key block == null              -> remember the node, descend
//      left (link0)
//    - the node's key string >= the slot's        -> remember the node, descend
//      left (link0)
//    - otherwise                                 -> descend right (link2)
//  and loops until a leaf (leaf flag +0x15) is reached; returns the deepest
//  node remembered (the sentinel when no node matched).  No relative calls /
//  high-VA refs beyond the inlined F3OptionStrCompare, so this is byte-exact in
//  control flow.
static F3OptionNode *F3OptionLookupKey(F3OptionMap *obj, F3SharedBuffer **keySlot)
{
    F3OptionNode *sentinel = obj->root;                 // EAX = [this + 0x18]
    F3OptionNode *child = sentinel->link1;              // child = [sentinel + 0x04]
    if (child->leaf != 0)
        return sentinel;                                 // leaf child -- not found

    F3SharedBuffer *slotKey = *keySlot;                  // the slot's key block

    F3OptionNode *found = sentinel;
    for (;;)
    {
        F3SharedBuffer *childKey = child->key;          // node's key block (+0x0C)
        if (slotKey == childKey)
        {
            found = child;
            child = child->link0;                        // found: descend left
        }
        else if (childKey == 0)
        {
            child = child->link2;                        // descend right
        }
        else if (slotKey == 0)
        {
            found = child;
            child = child->link0;                        // found: descend left
        }
        else if (F3OptionStrCompare(childKey->data, slotKey->data) >= 0)
        {
            found = child;
            child = child->link0;                        // found: descend left
        }
        else
        {
            child = child->link2;                        // descend right
        }
        if (child->leaf != 0)
            break;
    }
    return found;
}


// IntOptionInsertHinted (sub_1_776BE0, 0x776BF0 - 0x776DD6 -- defined below
// with the option-tree insert machinery): the int map's hinted insert
// dispatcher, the insert half this reader drives with the lookup result as the
// hint.  Forward-declared here because this reader sits above the machinery.
static void IntOptionInsertHinted(F3OptionMap *obj, F3OptionPair *out,
                                  DWORD *wrapper, F3OptionNode *hint,
                                  F3SharedBuffer **slots);

// FloatOptionInsertHinted (sub_1_776DD0, 0x776DE0 - 0x776FC6 -- defined below
// with the option-tree insert machinery): the float map's hinted insert
// dispatcher -- the same forward-declaration arrangement for the float reader.
static void FloatOptionInsertHinted(F3OptionMap *obj, F3OptionPair *out,
                                    DWORD *wrapper, F3OptionNode *hint,
                                    F3SharedBuffer **slots);


//  FindIntOptionValue  (0x777150 - 0x777220)  -- find / insert the key in the Int map
//
//  The int-option map's get-or-insert.  Validates obj / wrapper, validates the
//  lookup (F3OptionLookupKey, 0x4122E0), and reads the tree's insertion
//  condition:
//    insert when the lookup returned the sentinel, OR the node's key differs
//    from the slot's key (and the slot's key is null, or the node's key string
//    is worse than the slot's -- compare < 0).
//  - found path: the result pair is the found node; the shared epilogue
//    returns its value word (node + 0x10) and keeps the sentinel case as the
//    invalid-parameter trap (never reachable there).
//  - insert path: copies the key into a fresh shared slot and nulls the
//    adjacent value word (the original's single RefSharedSlot + `v10 = 0` --
//    NO InitSharedSlot / second RefSharedSlot as the detail reader does, the
//    int map's value is a plain int rather than a shared slot), builds the new
//    node through IntOptionInsertHinted (0x776BF0, the int map's hinted
//    red-black insert -- OptionInsertHintedCore / OptionSearchInsertCore /
//    OptionInsertNodeCore below), releases the key slot and returns the fresh
//    node's value word through the same shared epilogue.
//  The __invalid_parameter_noinfo checks are reproduced as F3InvalidParam
//  (a no-op stand-in; the original never returns).  The security-cookie
//  prologue is not reproduced (project convention).  Note the original runs
//  the lookup before the obj-null check (the lookup would crash on a null obj
//  before the check fires); this implementation mirrors the safe order -- the
//  check first -- which is equivalent for every non-null obj.
//  Exported cross-TU (engine/gamemain_internal.h) for the engine test's Int
//  option-map insert probe, like FindDetailOptionValue.
DWORD *FindIntOptionValue(F3OptionMap *obj, F3SharedBuffer **keySlot)
{
    if (obj == 0)                                        // no map
    {
        F3InvalidParam();
        return 0;
    }

    F3OptionNode *node = F3OptionLookupKey(obj, keySlot);
    F3SharedBuffer *slotKey = *keySlot;                  // the slot's key block

    DWORD *wrapper = obj->wrapper;
    if (wrapper == 0)
    {
        F3InvalidParam();
        return 0;
    }

    F3OptionNode *sentinel = obj->root;                  // [this + 0x18]
    F3SharedBuffer *nodeKey = node->key;                 // [node + 0x0C]

    bool needInsert =
        (node == sentinel)
        || (nodeKey != slotKey
            && (slotKey == 0
                || (nodeKey != 0 && F3OptionStrCompare(slotKey->data, nodeKey->data) < 0)));

    F3OptionPair result;
    result.wrapper = 0;
    result.node = 0;

    if (needInsert)
    {
        // the original's two-slot dance: the key copy (RefSharedSlot over the
        // caller's slot, &v9) and a plain null value word (&v10) -- the
        // adjacent {key, value} pair the node builder reads, released after
        // the insert (the detail reader's InitSharedSlot + second
        // RefSharedSlot belong to its ref'd value cell, which the int map's
        // raw int value does not have).
        F3SharedBuffer *slots[2];
        slots[0] = 0;
        slots[1] = 0;
        RefSharedSlot(&slots[0], keySlot);               // &v9  -- the key copy
        F3OptionPair insertOut;
        insertOut.wrapper = 0;
        insertOut.node = 0;
        IntOptionInsertHinted(obj, &insertOut, wrapper, node, slots);
        ReleaseSharedSlot(&slots[0]);                    // &v9
        result = insertOut;
    }
    else
    {
        result.wrapper = wrapper;
        result.node = node;
    }

    // the original's shared epilogue: the wrapper block must be live and its
    // back-pointer's root must differ from the result node (the sentinel
    // trap); the int value lives at node + 0x10.
    if (result.wrapper == 0)
    {
        F3InvalidParam();
        return 0;
    }
    F3OptionMap *map = *(F3OptionMap **)result.wrapper;   // *wrapper = &obj
    if (result.node == map->root)
    {
        F3InvalidParam();
        return 0;
    }
    return (DWORD *)((BYTE *)result.node + 0x10);
}


//  FindFloatOptionValue  (0x777220 - 0x7772F1)  -- find / insert the key in the Float map
//
//  The float-option map's get-or-insert.  The original (sub_412360, identical in
//  logic to F3OptionLookupKey / 0x4122E0) descends the option-tree and returns the
//  deepest node remembered at the sentinel's leaf; the insertion condition is the
//  same as the Int map's:
//    insert when the lookup returned the sentinel, OR the node's key differs
//    from the slot's key (and the slot's key is null, or the node's key string
//    is worse than the slot's -- compare < 0).
//  - found path: returns the value slot (node + 0x10); the sentinel case is
//    kept as the invalid-parameter trap (never reachable there).
//  - insert path: the original copies the key into a fresh shared slot
//    (RefSharedSlot over the caller's slot into &v9, with the adjacent word
//    &v10 nulled as the value cell -- the adjacent {key, value} pair the node
//    builder reads) and builds the new node through sub_776DE0 (the float map's
//    hinted red-black insert -- `FloatOptionInsertHinted` 0x776DE0, whose trio
//    `FloatOptionInsertNode` 0x7766D0 / `FloatOptionSearchInsert` 0x776A90 is
//    ported below), releases the key slot, and runs the same shared epilogue as
//    the Int / Detail readers (the wrapper block live + its back-pointer's root
//    != the result node).
//  The original's __invalid_parameter_noinfo checks are reproduced as
//  F3InvalidParam (a no-op stand-in; the original never returns).  The
//  security-cookie prologue is not reproduced (project convention).  Note the
//  original runs the lookup before the obj-null check (the lookup would crash
//  on a null obj before the check fires); this implementation mirrors the Int
//  reader's safe order -- the check first -- which is equivalent for every
//  non-null obj.
//  Exported cross-TU (engine/gamemain_internal.h) for the engine test's option
//  insert probe, like FindIntOptionValue / FindDetailOptionValue.
extern DWORD *FindFloatOptionValue(F3OptionMap *obj, F3SharedBuffer **keySlot)
{
    if (obj == 0)
    {
        F3InvalidParam();
        return 0;
    }

    F3OptionNode *node = F3OptionLookupKey(obj, keySlot);
    F3SharedBuffer *slotKey = *keySlot;

    DWORD *wrapper = obj->wrapper;
    if (wrapper == 0)
    {
        F3InvalidParam();
        return 0;
    }

    F3OptionNode *sentinel = obj->root;                  // [this + 0x18]
    F3SharedBuffer *nodeKey = node->key;                 // [node + 0x0C]

    bool needInsert =
        (node == sentinel)
        || (nodeKey != slotKey
            && (slotKey == 0
                || (nodeKey != 0 && F3OptionStrCompare(slotKey->data, nodeKey->data) < 0)));

    F3OptionPair result;
    result.wrapper = 0;
    result.node = 0;

    if (needInsert)
    {
        // the original's single-slot dance: the key copy (RefSharedSlot over
        // the caller's slot, &v9) with the adjacent word (&v10) left null as
        // the value cell -- the {key, value} pair FloatOptionInsertNode reads
        // -- released after the insert (the float map's value is a plain float,
        // so no InitSharedSlot / second RefSharedSlot as the detail reader's).
        F3SharedBuffer *slots[2];
        slots[0] = 0;
        slots[1] = 0;
        RefSharedSlot(&slots[0], keySlot);               // &v9  -- the key copy
        F3OptionPair insertOut;
        insertOut.wrapper = 0;
        insertOut.node = 0;
        FloatOptionInsertHinted(obj, &insertOut, wrapper, node, slots);
        ReleaseSharedSlot(&slots[0]);                    // &v9
        result = insertOut;
    }
    else
    {
        // found path -- the float value lives at node + 0x10 (the float map's
        // value cell, formerly "keyLen" in the layout).
        result.wrapper = wrapper;
        result.node = node;
    }

    // the shared epilogue: the wrapper block must be live and its back-pointer's
    // root must differ from the result node (the sentinel trap).
    if (result.wrapper == 0)
    {
        F3InvalidParam();
        return 0;
    }
    F3OptionMap *map = *(F3OptionMap **)result.wrapper;   // *wrapper = &obj
    if (result.node == map->root)
    {
        F3InvalidParam();
        return 0;
    }
    return (DWORD *)((BYTE *)result.node + 0x10);
}


// ============================================================
//  The option-map insert machinery + the option-tree family's shared tree
//  helpers.  FindDetailOptionValue's / FindIntOptionValue's / the float
//  reader's insert paths drive their map's hinted insert dispatcher
//  (DetailOptionInsertHinted 0x75EE80 / IntOptionInsertHinted 0x776BF0 /
//  FloatOptionInsertHinted 0x776DE0), which splices the fresh node in through
//  its map's node builder (0x75C9D0 / 0x776470 / 0x7766D0) or falls back to
//  the generic descent search-insert (0x75DC10 / 0x776930 / 0x776A90).  The rotations
//  and the pair-walk helpers are shared with the option tree's other
//  machinery (the erase cluster sub_410250 and the named-map family call
//  sites), so they are module exports.  The insert trio itself comes in one copy per
//  option map (the detail map 0x75C9D0 / 0x75DC10 / 0x75EE80, the int map
//  0x776470 / 0x776930 / 0x776BF0, the float map 0x7766D0 / 0x776A90 /
//  0x776DE0), each copy calling that map's own byte-identical rotation /
//  predecessor / successor / pair-equality clones.  The bodies are the same
//  shape, so the three live here ONCE -- OptionInsertNodeCore (the node
//  builder, behind a `refValueCell` switch: the detail map RefSharedSlot's the
//  fresh node's +0x10 value cell out of the caller's slot pair, the int map
//  copies the word raw because its value is a plain int) /
//  OptionSearchInsertCore / OptionInsertHintedCore -- and each original
//  address keeps a thin named wrapper that binds its own map's builder /
//  fallback (the F3OptionInsertNodeFn / F3OptionSearchInsertFn pointers the
//  cores dispatch through, exactly the way each original trio calls its own
//  clones).  The float map's clone family (FloatOptionInsertNode 0x7766D0 /
//  FloatOptionSearchInsert 0x776A90 / FloatOptionInsertHinted 0x776DE0) is the
//  same shape and is ported too, so the family is complete: its pair-equality
//  clone (0x410970) is FloatOptionPairEqual, its successor clone
//  (sub_411490) FloatOptionPairSuccessor and its pair-predecessor clone
//  (sub_776200) FloatOptionPairPredecessor.
// ============================================================


//  The original's "map/set<T> too long" refusal (sub_75C9C0's count guard,
//  count >= 0x1FFFFFFE) routes through F3AStringAssign / AStringAssignRange /
//  g_dword_1DDCFC8 / std::_Throw; the count never approaches the guard in
//  this build, so a plain throw stands in (the MapTreeTooLong precedent in
//  banktree.cpp).
static __declspec(noreturn) void OptionTreeTooLong(void)
{
    throw std::length_error("map/set<T> too long");
}


//  OptionKeyLess  (0x412180 - 0x4121B8)  -- sub_1_412170
//
//  The option-tree family's shared "key block A sorts before key block B"
//  test over two slot-cell pointers (a shared-slot pair or a node's +0x0C
//  key field): equal blocks -> false; a null first block -> true (null
//  sorts first); a null second block -> false; otherwise
//  SpeechBankStrCompare(*a1, *a2) < 0.  66 call sites in the original (the
//  three option-map insert dispatchers among them).  The original is a
//  thiscall + `retn 8` (two stack args, callee-cleanup); declared
//  object-first per the project convention.
//  [NOT byte-identical] placement-dependent (the relative E8 call to
//  SpeechBankStrCompare).
char OptionKeyLess(F3SharedBuffer **a1, F3SharedBuffer **a2)
{
    F3SharedBuffer *block1 = *a1;
    F3SharedBuffer *block2 = *a2;
    if (block2 == block1)
        return 0;
    if (block1 == 0)
        return 1;
    if (block2 == 0)
        return 0;
    return SpeechBankStrCompare(block1->data, block2->data) < 0 ? 1 : 0;
}


//  OptionTreeRotateLeft  (0x410F20 - 0x410F6E)  -- sub_1_410F10
//
//  The option tree's left rotation: `node`'s right child rises into its
//  place (the risen child's left subtree becomes node's right child, the
//  risen child adopts node's parent link and re-hangs node beneath it), and
//  the map's root pointer (sentinel->link1) follows when node was the root.
//  In-order order is preserved, so the sentinel's min / max links (link0 /
//  link2) never move.  Returns the risen node.
//  [BYTE-IDENTICAL] no E8 / E9 / 0F 8x long conditional, no high-VA refs --
//  naked asm emits the original 78 bytes exactly:
//      mov edx, [esp+4]     ; edx = node
//      mov eax, [edx+8]     ; eax = s = node->link2 (the right child)
//      push esi
//      mov esi, [eax]       ; esi = s->link0
//      mov [edx+8], esi     ; node->link2 = s->link0
//      mov esi, [eax]       ; (the original reloads)
//      cmp byte ptr [esi+15h], 0
//      jnz   short skip     ; s->link0 is the leaf sentinel -> skip
//      mov [esi+4], edx     ; s->link0->link1 = node
//  skip:
//      mov esi, [edx+4]     ; node->link1 (the parent)
//      mov [eax+4], esi     ; s->link1 = the parent
//      mov ecx, [ecx+18h]   ; ecx = obj->root (the sentinel)
//      pop esi
//      cmp edx, [ecx+4]     ; node == sentinel->link1 (the root)?
//      jnz   short notRoot
//      mov [ecx+4], eax     ; sentinel->link1 = s
//      mov [eax], edx       ; s->link0 = node
//      mov [edx+4], eax     ; node->link1 = s
//      retn 4
//  notRoot:
//      mov ecx, [edx+4]     ; the parent
//      cmp edx, [ecx]       ; node == parent->link0?
//      jnz   short parentRight
//      mov [ecx], eax       ; parent->link0 = s
//      mov [eax], edx / mov [edx+4], eax / retn 4
//  parentRight:
//      mov [ecx+8], eax     ; parent->link2 = s
//      mov [eax], edx / mov [edx+4], eax / retn 4
//
//  thiscall (obj in ECX, node on the stack, callee-cleanup retn 4, the risen
//  node in EAX); declared object-first per the project convention -- C++
//  callers go through the F3OptionRotateFn __thiscall pointer cast (the
//  naked body keeps the original's thiscall layout, not the cdecl one the
//  plain declaration would compile calls with).
__declspec(naked) F3OptionNode *OptionTreeRotateLeft(F3OptionMap *obj, F3OptionNode *node)
{
    __asm {
        mov    edx, [esp+4]        ; node
        mov    eax, [edx+8]        ; s = node->link2
        push   esi
        mov    esi, [eax]
        mov    [edx+8], esi        ; node->link2 = s->link0
        mov    esi, [eax]
        cmp    byte ptr [esi+15h], 0
        jnz    rotlSkipParent
        mov    [esi+4], edx        ; s->link0->link1 = node
    rotlSkipParent:
        mov    esi, [edx+4]        ; the parent
        mov    [eax+4], esi        ; s->link1 = the parent
        mov    ecx, [ecx+18h]      ; ecx = obj->root (the sentinel)
        pop    esi
        cmp    edx, [ecx+4]        ; node == sentinel->link1 (the root)?
        jnz    rotlNotRoot
        mov    [ecx+4], eax        ; sentinel->link1 = s
        mov    [eax], edx          ; s->link0 = node
        mov    [edx+4], eax        ; node->link1 = s
        retn   4
    rotlNotRoot:
        mov    ecx, [edx+4]        ; the parent
        cmp    edx, [ecx]          ; node == parent->link0?
        jnz    rotlParentRight
        mov    [ecx], eax          ; parent->link0 = s
        mov    [eax], edx
        mov    [edx+4], eax
        retn   4
    rotlParentRight:
        mov    [ecx+8], eax        ; parent->link2 = s
        mov    [eax], edx
        mov    [edx+4], eax
        retn   4
    }
}


//  OptionTreeRotateRight  (0x410FB0 - 0x411002)  -- sub_1_410FA0
//
//  The option tree's right rotation -- the mirror of OptionTreeRotateLeft:
//  `node`'s LEFT child rises (its right subtree becomes node's left child),
//  the risen child adopts node's parent link and re-hangs node beneath it,
//  and the root pointer follows when node was the root.  Returns the risen
//  node.  [BYTE-IDENTICAL] no E8 / E9 / 0F 8x long conditional, no high-VA
//  refs -- naked asm emits the original 82 bytes exactly (the same shape as
//  OptionTreeRotateLeft with the link0 / link2 sides swapped:
//  `cmp edx, [ecx+8]` picks parent->link2 in the not-root branch).
//  thiscall (obj in ECX, node on the stack, callee-cleanup retn 4) -- C++
//  callers go through the F3OptionRotateFn __thiscall pointer cast.
__declspec(naked) F3OptionNode *OptionTreeRotateRight(F3OptionMap *obj, F3OptionNode *node)
{
    __asm {
        mov    edx, [esp+4]        ; node
        mov    eax, [edx]          ; s = node->link0
        push   esi
        mov    esi, [eax+8]
        mov    [edx], esi          ; node->link0 = s->link2
        mov    esi, [eax+8]
        cmp    byte ptr [esi+15h], 0
        jnz    rotrSkipParent
        mov    [esi+4], edx        ; s->link2->link1 = node
    rotrSkipParent:
        mov    esi, [edx+4]        ; the parent
        mov    [eax+4], esi        ; s->link1 = the parent
        mov    ecx, [ecx+18h]      ; ecx = obj->root (the sentinel)
        pop    esi
        cmp    edx, [ecx+4]        ; node == sentinel->link1 (the root)?
        jnz    rotrNotRoot
        mov    [ecx+4], eax        ; sentinel->link1 = s
        mov    [eax+8], edx        ; s->link2 = node
        mov    [edx+4], eax        ; node->link1 = s
        retn   4
    rotrNotRoot:
        mov    ecx, [edx+4]        ; the parent
        cmp    edx, [ecx+8]        ; node == parent->link2?
        jnz    rotrParentLeft
        mov    [ecx+8], eax        ; parent->link2 = s
        mov    [eax+8], edx
        mov    [edx+4], eax
        retn   4
    rotrParentLeft:
        mov    [ecx], eax          ; parent->link0 = s
        mov    [eax+8], edx
        mov    [edx+4], eax
        retn   4
    }
}


//  OptionPairPredecessorCore  (the in-place pair-predecessor body behind
//  OptionPairPredecessor 0x755CD0 / sub_1_755CC0, the int map's clone
//  sub_1_776170 0x776180 and FloatOptionPairPredecessor 0x776210 /
//  sub_1_776200)
//
//  The three originals are byte-identical clones (137 bytes each; the ONLY
//  differing bytes are the rel32 displacements of the
//  __invalid_parameter_noinfo call and of its tail-jmp, which differ because
//  each copy sits at its own address), so one body serves all three and each
//  original address keeps a thin named wrapper -- the same shape as the
//  OptionPairSuccessorCore / OptionPairEqualCore pairs below.
//
//  The in-place in-order predecessor of the {wrapper, node} pair's node: the
//  largest node sorting before it -- the max of its left subtree, else the
//  first ancestor climbed while the node hangs off the RIGHT side.  The
//  wrapper word is validated non-null only (the invalid-parameter call
//  returns and the walk continues, as in the original).  A leaf (sentinel)
//  node's predecessor is the tree's max node (sentinel->link2); a leaf max
//  is the invalid-parameter trap.  thiscall + plain `retn` in the original
//  (the pair pointer in ECX), declared object-first per the project
//  convention.  [NOT byte-identical] placement-dependent (the relative E8
//  calls to the invalid-parameter handler).
static void OptionPairPredecessorCore(F3OptionPair *pair)
{
    if (pair->wrapper == 0)
        F3InvalidParam();

    F3OptionNode *node = pair->node;
    if (node->leaf != 0)
    {
        // the sentinel: its predecessor is the tree's max node
        F3OptionNode *max = node->link2;
        pair->node = max;
        if (max->leaf == 0)
            return;
        F3InvalidParam();
        return;
    }

    F3OptionNode *left = node->link0;
    if (left->leaf != 0)
    {
        // no left child: climb to the first ancestor the node hangs off the
        // right side of (past the root this lands on the sentinel)
        F3OptionNode *climb = node->link1;
        while (climb->leaf == 0)
        {
            if (pair->node != climb->link0)
                break;
            pair->node = climb;
            climb = climb->link1;
        }
        if (pair->node->leaf != 0)
        {
            F3InvalidParam();
            return;
        }
        pair->node = climb;
    }
    else
    {
        // the max of the left subtree
        F3OptionNode *walk = left->link2;
        while (walk->leaf == 0)
        {
            left = walk;
            walk = walk->link2;
        }
        pair->node = left;
    }
}


//  OptionPairPredecessor  (0x755CD0 - 0x755D59)  -- sub_1_755CC0
//  The detail map's / the shared in-place pair-predecessor entry point --
//  OptionPairPredecessorCore over the shared body (the searched fallback and
//  the hinted insert dispatchers call it; the int map's clone sub_1_776170
//  0x776180 and the float map's FloatOptionPairPredecessor 0x776210 are the
//  two byte-identical siblings).
void OptionPairPredecessor(F3OptionPair *pair)
{
    OptionPairPredecessorCore(pair);
}


//  FloatOptionPairPredecessor  (0x776210 - 0x776299)  -- sub_1_776200
//  The float-option map's in-place pair-predecessor clone -- byte-identical
//  to OptionPairPredecessor 0x755CD0 (137 bytes each; the only differing
//  bytes the two invalid-parameter rel32 displacements) and to the int map's
//  sub_1_776170 0x776180, so it is a thin wrapper over the shared core.
//  Its callers are the float map's own insert machinery -- the searched
//  fallback FloatOptionSearchInsert (sub_1_776A80, 0x776A90) and the hinted
//  red-black insert FloatOptionInsertHinted (sub_1_776DD0, 0x776DE0) -- which
//  call it exactly where OptionSearchInsertCore / OptionInsertHintedCore call
//  OptionPairPredecessor (the "refine the candidate to the last node's
//  predecessor" step), so the shared cores reach it through the float map's
//  own clone.  thiscall + plain `retn` in the
//  original (the pair pointer in ECX), declared object-first per the project
//  convention.  [NOT byte-identical] placement-dependent (the relative E8
//  calls to the invalid-parameter handler).
static void FloatOptionPairPredecessor(F3OptionPair *pair)
{
    OptionPairPredecessorCore(pair);
}


//  OptionPairSuccessorCore  (the in-place pair-successor body behind
//  OptionPairSuccessor 0x411500 / sub_1_4114F0 and FloatOptionPairSuccessor
//  0x411490 / sub_1_411480)
//
//  The two originals are byte-identical (99 bytes each; the ONLY differing
//  bytes are the rel32 displacements of the two __invalid_parameter_noinfo
//  call / tail-jmp, which differ because each copy sits at its own address),
//  so one body serves both and each original address keeps a thin named
//  wrapper -- the same shape as the OptionPairEqualCore trio further below.
//
//  The in-place in-order successor of the pair's node -- the min of its
//  right subtree, else the first ancestor climbed while the node hangs off
//  the LEFT side (past the root this lands on the sentinel).  The wrapper
//  word is validated non-null; a leaf node is the invalid-parameter trap
//  (the pair is left untouched).  thiscall + plain `retn` in the original,
//  declared object-first per the project convention.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls to the invalid-parameter
//  handler).
static void OptionPairSuccessorCore(F3OptionPair *pair)
{
    if (pair->wrapper == 0)
        F3InvalidParam();

    F3OptionNode *node = pair->node;
    if (node->leaf != 0)
    {
        F3InvalidParam();
        return;
    }

    F3OptionNode *right = node->link2;
    if (right->leaf != 0)
    {
        // no right child: climb to the first ancestor the node hangs off the
        // left side of (past the root this lands on the sentinel)
        F3OptionNode *climb = node->link1;
        while (climb->leaf == 0)
        {
            if (pair->node != climb->link2)
                break;
            pair->node = climb;
            climb = climb->link1;
        }
        pair->node = climb;
    }
    else
    {
        // the min of the right subtree
        F3OptionNode *walk = right->link0;
        while (walk->leaf == 0)
        {
            right = walk;
            walk = walk->link0;
        }
        pair->node = right;
    }
}


//  OptionPairSuccessor  (0x411500 - 0x411563)  -- sub_1_4114F0
//  The detail map's / the shared in-place pair-successor entry point --
//  OptionPairSuccessorCore over the shared body (the hinted insert
//  dispatchers call it; the float map's byte-identical clone is the wrapper
//  FloatOptionPairSuccessor below).
void OptionPairSuccessor(F3OptionPair *pair)
{
    OptionPairSuccessorCore(pair);
}


//  FloatOptionPairSuccessor  (0x411490 - 0x4114F3)  -- sub_1_411480
//  The float-option map's in-place pair-successor clone -- byte-identical to
//  OptionPairSuccessor 0x411500 (99 bytes each, the only differing bytes the
//  two invalid-parameter rel32 displacements; the int map's third copy,
//  sub_1_411410 0x411420, stays unported per the RemainingFunctions note), so
//  it is a thin wrapper over the shared core.  Its callers are the float map's
//  erase cluster (sub_1_40EED0 0x40EEE0 / sub_1_40FDB0 0x40FDC0, both still
//  stubs) and the float map's hinted red-black insert FloatOptionInsertHinted
//  (sub_1_776DD0, 0x776DE0), which binds it as the dispatcher's successor walk.
//  thiscall + plain `retn` in the original (the pair pointer in ECX), declared
//  object-first per the project convention.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls to the invalid-parameter
//  handler).
static void FloatOptionPairSuccessor(F3OptionPair *pair)
{
    OptionPairSuccessorCore(pair);
}


//  OptionPairEqualCore  (the {wrapper, node} pair equality behind
//  DetailOptionPairEqual 0x410A20 - 0x410A49 / sub_1_410A10,
//  IntOptionPairEqual 0x4108C0 - 0x4108E9 / sub_1_4108B0 and
//  FloatOptionPairEqual 0x410970 - 0x410999 / sub_1_410960)
//
//  The three originals are byte-identical (41 bytes each; the ONLY differing
//  bytes are the rel32 E8 displacement into __invalid_parameter_noinfo, which
//  differs because each copy sits at its own address), so one body serves all
//  three and each map's hinted dispatcher calls its own clone -- the
//  F3OptionPairEqualFn pointer OptionInsertHintedCore dispatches through, the
//  same way it takes each map's node builder / searched fallback.
//
//  The {wrapper, node} pair equality: the first pair's wrapper must be
//  non-null and equal to the second pair's wrapper (the invalid-parameter
//  call returns and the comparison still runs, as in the original), and the
//  result is the node-word equality.  thiscall + `retn 4` in the original (the
//  first pair in ECX, the second on the stack); declared object-first per the
//  project convention.
//  [NOT byte-identical] placement-dependent (the relative E8 call to the
//  invalid-parameter handler).
static char OptionPairEqualCore(F3OptionPair *pair1, F3OptionPair *pair2)
{
    if (pair1->wrapper == 0 || pair1->wrapper != pair2->wrapper)
        F3InvalidParam();
    return pair1->node == pair2->node ? 1 : 0;
}


//  The three per-map pair-equality entry points (the F3OptionPairEqualFn
//  shape the hinted dispatcher dispatches through).  DetailOptionPairEqual
//  (0x410A20 - 0x410A49)  -- sub_1_410A10: the detail map's clone, the one
//  DetailOptionInsertHinted calls.
static char DetailOptionPairEqual(F3OptionPair *pair1, F3OptionPair *pair2)
{
    return OptionPairEqualCore(pair1, pair2);
}


//  IntOptionPairEqual  (0x4108C0 - 0x4108E9)  -- sub_1_4108B0
//  The int map's clone, the one IntOptionInsertHinted calls.
static char IntOptionPairEqual(F3OptionPair *pair1, F3OptionPair *pair2)
{
    return OptionPairEqualCore(pair1, pair2);
}


//  FloatOptionPairEqual  (0x410970 - 0x410999)  -- sub_1_410960
//  The float-option map's clone.  Its sole caller is the float map's hinted
//  red-black insert FloatOptionInsertHinted (sub_1_776DD0, 0x776DE0), which
//  runs it over the successor pair against the {obj->wrapper, obj->root}
//  anchor exactly like the two ported maps -- it is bound as
//  OptionInsertHintedCore's F3OptionPairEqualFn for the float map.
static char FloatOptionPairEqual(F3OptionPair *pair1, F3OptionPair *pair2)
{
    return OptionPairEqualCore(pair1, pair2);
}


//  OptionInsertNodeCore  (the node builder behind DetailOptionInsertNode
//  0x75C9D0 - 0x75CC38 / sub_1_75C9C0, IntOptionInsertNode 0x776470 -
//  0x7766CF / sub_1_776460 and FloatOptionInsertNode 0x7766D0 - 0x77692F /
//  sub_1_7766C0)
//
//  The three originals are byte-shape clones (616 / 607 / 607 bytes) whose only
//  real difference is the fresh node's +0x10 value cell: the detail map refs it
//  out of the caller's slot pair, the int and float maps copy the word raw
//  (the float copy is `fld` / `fstp` instead of two `mov`s -- the same 4-byte
//  word move; the int and float originals are instruction-for-instruction
//  identical, 199 instructions each) -- `refValueCell` selects which
//  (DetailOptionInsertNode / IntOptionInsertNode / FloatOptionInsertNode below
//  are the per-map named entry points; the search-insert fallback and the
//  hinted dispatcher take the caller's map's node builder as a function
//  pointer, the way each original map's trio calls its own clones).
//
//  The node builder: LHAlloc(24) the fresh node (both nil links
//  to the sentinel, the parent link to `parent`, the key and the value cell
//  reffed out of the caller's adjacent {key, value} slot pair via
//  RefSharedSlot, red, non-leaf), bump the count, splice it under `parent`
//  (`leftSide` != 0 -> the parent's LEFT child, else the right; the
//  sentinel's min / max links follow when the parent was the boundary node,
//  and an empty-tree parent == the sentinel sets root / min / max at once),
//  then run the CLRS red-black fixup over the parent chain -- uncle-red
//  recolor + climb, or the black-uncle straighten (rotate the parent) +
//  recolor + rotate x->link1->link1 -- painting the root
//  (sentinel->link1) black at the end.  out = {obj->wrapper, node}.
//  The count >= 0x1FFFFFFE guard throws (OptionTreeTooLong).  thiscall +
//  `retn 10h` in the original (obj in ECX, out / flag / parent / slots on
//  the stack); declared object-first per the project convention.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the
//  rotations / RefSharedSlot / the throw; the security-cookie prologue is
//  not reproduced).
static F3OptionPair *OptionInsertNodeCore(F3OptionMap *obj, F3OptionPair *out,
                                          char leftSide, F3OptionNode *parent,
                                          F3SharedBuffer **slots, char refValueCell)
{
    if ((unsigned int)obj->count >= 0x1FFFFFFE)
        OptionTreeTooLong();


    F3OptionNode *sentinel = obj->root;
    F3OptionNode *node = (F3OptionNode *)LHAlloc(24);
    if (node != 0)
    {
        node->link0 = sentinel;
        node->link2 = sentinel;
        node->link1 = parent;
        RefSharedSlot(&node->key, slots);                 // the key copy
        if (refValueCell != 0)
            RefSharedSlot((F3SharedBuffer **)&node->keyLen, slots + 1);   // the detail map's ref'd value slot
        else
            node->keyLen = (DWORD)slots[1];               // the int map's raw value word
        node->color = 0;                                  // red
        node->leaf = 0;
    }
    ++obj->count;

    if (parent == sentinel)
    {
        sentinel->link1 = node;                           // the root
        sentinel->link0 = node;                           // the min
        sentinel->link2 = node;                           // the max
    }
    else if (leftSide != 0)
    {
        parent->link0 = node;
        if (parent == sentinel->link0)
            sentinel->link0 = node;                       // the new min
    }
    else
    {
        parent->link2 = node;
        if (parent == sentinel->link2)
            sentinel->link2 = node;                       // the new max
    }

    // the CLRS insert fixup (the original's exact recolor / rotate order --
    // note the black-uncle branches recolor x->link1 black and
    // x->link1->link1 red and rotate x->link1->link1, re-read after the
    // case-2 straighten)
    F3OptionNode *x = node;
    while (x->link1->color == 0)                          // the parent is red
    {
        F3OptionNode *p = x->link1;
        F3OptionNode *g = p->link1;
        if (p == g->link0)                                // the parent is the left child
        {
            F3OptionNode *uncle = g->link2;
            if (uncle->color == 0)                        // case 1: the uncle is red
            {
                p->color = 1;
                uncle->color = 1;
                g->color = 0;
                x = g;
            }
            else                                          // cases 2 + 3: the uncle is black
            {
                if (x == p->link2)                        // case 2: straighten
                {
                    x = p;
                    ((F3OptionRotateFn)OptionTreeRotateLeft)(obj, p);
                }
                x->link1->color = 1;
                x->link1->link1->color = 0;
                ((F3OptionRotateFn)OptionTreeRotateRight)(obj, x->link1->link1);
            }
        }
        else                                              // the parent is the right child
        {
            F3OptionNode *uncle = g->link0;
            if (uncle->color == 0)
            {
                p->color = 1;
                uncle->color = 1;
                g->color = 0;
                x = g;
            }
            else
            {
                if (x == p->link0)
                {
                    x = p;
                    ((F3OptionRotateFn)OptionTreeRotateRight)(obj, p);
                }
                x->link1->color = 1;
                x->link1->link1->color = 0;
                ((F3OptionRotateFn)OptionTreeRotateLeft)(obj, x->link1->link1);   // inlined in the original
            }
        }
    }
    sentinel->link1->color = 1;                           // the root goes black

    out->wrapper = obj->wrapper;
    out->node = node;
    return out;
}


//  The per-map node-builder entry points (the F3OptionInsertNodeFn shape the
//  search-insert fallback and the hinted dispatcher dispatch through -- each
//  original map's trio calls its own clone, so the shared cores take the map's
//  builder as a pointer instead of hard-coding one).  F3OptionSearchInsertFn
//  is the same idea one level up: the hinted dispatcher calls its own map's
//  searched fallback (DetailOptionSearchInsert / IntOptionSearchInsert, both
//  defined at the end of this section).
typedef F3OptionPair *(*F3OptionInsertNodeFn)(F3OptionMap *obj, F3OptionPair *out,
                                              char leftSide, F3OptionNode *parent,
                                              F3SharedBuffer **slots);
typedef F3OptionInsertResult *(*F3OptionSearchInsertFn)(F3OptionMap *obj,
                                                        F3OptionInsertResult *out,
                                                        F3SharedBuffer **slots);
//  F3OptionPairEqualFn is the same idea one level down: the pair-equality
//  test the hinted dispatcher runs over the successor pair (each original map
//  calls its own clone -- DetailOptionPairEqual / IntOptionPairEqual /
//  FloatOptionPairEqual, all defined next to OptionPairEqualCore above).
typedef char (*F3OptionPairEqualFn)(F3OptionPair *pair1, F3OptionPair *pair2);

static F3OptionInsertResult *DetailOptionSearchInsert(F3OptionMap *obj,
                                                      F3OptionInsertResult *out,
                                                      F3SharedBuffer **slots);
static F3OptionInsertResult *IntOptionSearchInsert(F3OptionMap *obj,
                                                   F3OptionInsertResult *out,
                                                   F3SharedBuffer **slots);


//  DetailOptionInsertNode  (0x75C9D0 - 0x75CC38)  -- sub_1_75C9C0
//  The detail map's node builder: OptionInsertNodeCore with the +0x10 value
//  cell RefSharedSlot'd out of the caller's slot pair (the detail map's value
//  is a shared slot, like the string maps').
static F3OptionPair *DetailOptionInsertNode(F3OptionMap *obj, F3OptionPair *out,
                                            char leftSide, F3OptionNode *parent,
                                            F3SharedBuffer **slots)
{
    return OptionInsertNodeCore(obj, out, leftSide, parent, slots, 1);
}


//  IntOptionInsertNode  (0x776470 - 0x7766CF)  -- sub_1_776460
//  The int map's node builder: OptionInsertNodeCore with the +0x10 value word
//  copied RAW out of the caller's slot pair (the int map's value is a plain
//  int -- FindIntOptionValue hands the +0x10 word straight back as DWORD* and
//  ReadIntOptionSection stores into it).
static F3OptionPair *IntOptionInsertNode(F3OptionMap *obj, F3OptionPair *out,
                                         char leftSide, F3OptionNode *parent,
                                         F3SharedBuffer **slots)
{
    return OptionInsertNodeCore(obj, out, leftSide, parent, slots, 0);
}


//  FloatOptionInsertNode  (0x7766D0 - 0x77692F)  -- sub_1_7766C0
//  The float map's node builder: OptionInsertNodeCore with the +0x10 value
//  word copied RAW out of the caller's slot pair -- the float map's value is a
//  plain float (FindFloatOptionValue hands the +0x10 cell back as DWORD* and
//  ReadFloatOptionSection stores a float into it), so the copy is the int map's
//  raw word move re-typed.  Verified against the original: this function and
//  IntOptionInsertNode 0x776470 are instruction-for-instruction identical
//  (199 instructions, 607 bytes each) -- the only differing encodings are the
//  rel32 E8 displacements (placement + each map's own callee) and the value
//  copy itself, `fld dword ptr [edx+4]` / `fstp dword ptr [ebp+4]` here
//  against the int map's `mov eax, [edx+4]` / `mov [ebp+4], eax`.
//  The float map's own rotation clones (sub_1_410D40 0x410D50 / sub_1_410DD0
//  0x410DE0, called at 0x77685C / 0x77687B) are byte-identical to the shared
//  OptionTreeRotateLeft 0x410F20 / OptionTreeRotateRight 0x410FB0 (78 / 82
//  bytes, zero differing encodings -- the int map's sub_1_410B30 / sub_1_410BC0
//  are byte-identical too), which is why the shared core's rotation calls serve
//  this map unchanged.
static F3OptionPair *FloatOptionInsertNode(F3OptionMap *obj, F3OptionPair *out,
                                           char leftSide, F3OptionNode *parent,
                                           F3SharedBuffer **slots)
{
    return OptionInsertNodeCore(obj, out, leftSide, parent, slots, 0);
}


//  OptionSearchInsertCore  (the generic search-insert fallback behind
//  DetailOptionSearchInsert 0x75DC10 - 0x75DD6A / sub_1_75DC00,
//  IntOptionSearchInsert 0x776930 - 0x776A8A / sub_1_776920 and
//  FloatOptionSearchInsert 0x776A90 - 0x776BEA / sub_1_776A80)
//
//  The three originals are byte-identical (346 bytes each, the only differing
//  bytes being the rel32 E8 displacements into their own map's node builder /
//  predecessor clone), so one body serves all three and `buildNode` is the
//  caller's map's node builder (DetailOptionInsertNode / IntOptionInsertNode /
//  FloatOptionInsertNode).
//
//  The generic search-insert fallback (the original's sub_75EE70 LABEL_27
//  target): descend the tree toward the slot's key
//  (the descent test equal-blocks -> right, null slot -> left, otherwise
//  compare(slot, node) < 0 -> left), remembering the last internal node and
//  the last direction.  When the descent ended going LEFT, the candidate is
//  refined to that node's predecessor (the gap between the predecessor and
//  the node is where the key belongs); when the candidate's key block still
//  matches the slot's or sorts after it (null slot -> the candidate wins),
//  the candidate is returned as the hit (inserted = 0); otherwise the fresh
//  node is spliced under the last visited node on the last direction
//  (inserted = 1).  An empty tree (leaf root) inserts at the sentinel.
//  out = {wrapper, node, inserted}.  thiscall + `retn 8` in the original
//  (obj in ECX, out / slots on the stack); declared object-first per the
//  project convention.  [NOT byte-identical] placement-dependent (the
//  relative E8 calls to the compare / the insert / the predecessor walk).
static F3OptionInsertResult *OptionSearchInsertCore(F3OptionMap *obj,
                                                    F3OptionInsertResult *out,
                                                    F3SharedBuffer **slots,
                                                    F3OptionInsertNodeFn buildNode)
{
    F3OptionNode *sentinel = obj->root;
    F3OptionNode *child = sentinel->link1;                // the root
    F3OptionNode *last = sentinel;                        // the last internal node
    char wentLeft = 1;

    if (child->leaf == 0)
    {
        F3SharedBuffer *slotKey = *slots;
        for (;;)
        {
            F3SharedBuffer *nodeKey = child->key;
            last = child;
            wentLeft = (nodeKey == slotKey) ? 0
                     : (slotKey == 0
                        || (nodeKey != 0 && SpeechBankStrCompare(slotKey->data, nodeKey->data) < 0));
            child = (wentLeft != 0) ? child->link0 : child->link2;
            if (child->leaf != 0)
                break;
        }
    }

    DWORD *wrapper = obj->wrapper;
    F3OptionNode *candidate = last;

    if (wentLeft != 0)
    {
        if (wrapper == 0 || wrapper != obj->wrapper)
            F3InvalidParam();
        if (last == sentinel)
        {
            // empty tree -- splice at the sentinel
            buildNode(obj, (F3OptionPair *)out, 1, sentinel, slots);
            out->inserted = 1;
            return out;
        }
        // refine the candidate to the last node's predecessor
        F3OptionPair pair;
        pair.wrapper = wrapper;
        pair.node = last;
        OptionPairPredecessor(&pair);
        candidate = pair.node;
    }

    F3SharedBuffer *slotKey = *slots;
    F3SharedBuffer *candidateKey = candidate->key;
    if (slotKey == candidateKey
        || (candidateKey != 0
            && (slotKey == 0 || SpeechBankStrCompare(candidateKey->data, slotKey->data) >= 0)))
    {
        // the candidate hits (or sorts after the slot's key) -- return it
        out->wrapper = wrapper;
        out->node = candidate;
        out->inserted = 0;
    }
    else
    {
        // splice under the last visited node on the last direction
        buildNode(obj, (F3OptionPair *)out, wentLeft, last, slots);
        out->inserted = 1;
    }
    return out;
}


//  OptionInsertHintedCore  (the hinted insert dispatcher behind
//  DetailOptionInsertHinted 0x75EE80 - 0x75F066 / sub_1_75EE70,
//  IntOptionInsertHinted 0x776BF0 - 0x776DD6 / sub_1_776BE0 and
//  FloatOptionInsertHinted 0x776DE0 - 0x776FC6 / sub_1_776DD0)
//
//  The three originals are byte-identical (486 bytes each; the only differing
//  bytes are the rel32 E8 displacements into their own map's insert trio and
//  pair-walk clones), so one body serves all three -- `buildNode` /
//  `searchInsert` are the caller's map's node builder and searched fallback,
//  and `pairEqual` is the caller's map's pair-equality clone (DetailOptionPair
//  Equal 0x410A20 / IntOptionPairEqual 0x4108C0 / FloatOptionPairEqual
//  0x410970).
//
//  The hinted insert dispatcher -- the insert half that
//  FindDetailOptionValue / FindIntOptionValue drive with the lookup result as
//  the hint.  `wrapper` is the caller's obj->wrapper copy, re-validated
//  against the map's own at two points (the min-hint path validates once,
//  every other hint path twice -- the original's exact check placement).
//  `slots` is the adjacent {key, value} slot pair the new node copies from.
//  Writes {wrapper, node} to out.  The pair-equality check is the last
//  dispatchable clone: each original calls its own map's copy, so it arrives
//  as a function pointer too.  thiscall + `retn 10h` in the original (obj
//  in ECX, out / wrapper / hint / slots on the stack); declared object-first
//  per the project convention.
//
//  - empty tree            -> splice at the sentinel (left side)
//  - hint == the min node  -> slot < hint ? splice as hint's left child
//                            : the searched fallback
//  - hint == the sentinel  -> max < slot ? splice as max's right child
//                            : the searched fallback
//  - slot < hint:          pred = predecessor(hint); pred < slot ?
//                            pred's right child live ? splice as pred's
//                            right : splice as hint's left : the searched
//                            fallback (the re-test below fails)
//  - the re-test (hint < slot) fails -> the searched fallback; it succeeds
//    (the slot sorts after the hint) -> succ = successor(hint); unless the
//    pair check says succ is the sentinel (with the wrappers matching),
//    slot < succ is required; then hint's right child live ? splice as
//    hint's right : splice as succ's left
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the
//  compare / the insert trio / the pair walk; the security-cookie prologue
//  is not reproduced).
static void OptionInsertHintedCore(F3OptionMap *obj, F3OptionPair *out,
                                   DWORD *wrapper, F3OptionNode *hint,
                                   F3SharedBuffer **slots,
                                   F3OptionInsertNodeFn buildNode,
                                   F3OptionSearchInsertFn searchInsert,
                                   F3OptionPairEqualFn pairEqual)
{
    if (obj->count == 0)
    {
        buildNode(obj, out, 1, obj->root, slots);
        return;
    }

    if (wrapper == 0 || wrapper != obj->wrapper)
        F3InvalidParam();

    if (hint == obj->root->link0)                         // the min node
    {
        if (OptionKeyLess(slots, &hint->key))             // slot < hint
        {
            buildNode(obj, out, 1, hint, slots);
            return;
        }
    }
    else
    {
        if (wrapper == 0 || wrapper != obj->wrapper)
            F3InvalidParam();

        if (hint == obj->root)                            // the sentinel
        {
            F3OptionNode *max = obj->root->link2;
            if (OptionKeyLess(&max->key, slots))          // max < slot
            {
                buildNode(obj, out, 0, max, slots);
                return;
            }
        }
        else                                              // an inner hint
        {
            if (OptionKeyLess(slots, &hint->key))         // slot < hint
            {
                F3OptionPair pair;
                pair.wrapper = wrapper;
                pair.node = hint;
                OptionPairPredecessor(&pair);
                F3OptionNode *pred = pair.node;
                if (OptionKeyLess(&pred->key, slots))     // pred < slot
                {
                    if (pred->link2->leaf != 0)           // pred's right is live
                        buildNode(obj, out, 0, pred, slots);
                    else
                        buildNode(obj, out, 1, hint, slots);
                    return;
                }
                // pred >= slot: fall through to the re-test, which fails
            }
            if (OptionKeyLess(&hint->key, slots))         // hint < slot
            {
                F3OptionPair pair2;
                pair2.wrapper = wrapper;
                pair2.node = hint;
                OptionPairSuccessor(&pair2);
                F3OptionNode *succ = pair2.node;
                F3OptionPair anchor;
                anchor.wrapper = obj->wrapper;
                anchor.node = obj->root;
                char pairSame = pairEqual(&pair2, &anchor);
                if (pairSame || OptionKeyLess(slots, &succ->key))   // slot < succ
                {
                    if (hint->link2->leaf != 0)           // hint's right is live
                        buildNode(obj, out, 0, hint, slots);
                    else
                        buildNode(obj, out, 1, succ, slots);
                    return;
                }
            }
        }
    }

    // the searched fallback (the original's sub_75DC00 / sub_776920 call,
    // whose result's first two words are copied into out)
    {
        F3OptionInsertResult result;
        result.wrapper = 0;
        result.node = 0;
        result.inserted = 0;
        searchInsert(obj, &result, slots);
        out->wrapper = result.wrapper;
        out->node = result.node;
    }
}


// ============================================================
//  The per-map searched-fallback + hinted-dispatcher entry points.  Each
//  option map carries its own copy of the insert trio; the bodies above are
//  shared, so these thin named wrappers pin each original's address and bind
//  it to its own map's node builder:
//    Detail map  DetailOptionInsertNode    0x75C9D0  (ref'd value cell)
//                DetailOptionSearchInsert  0x75DC10
//                DetailOptionInsertHinted  0x75EE80
//                DetailOptionPairEqual     0x410A20
//    Int map     IntOptionInsertNode       0x776470  (raw int value word)
//                IntOptionSearchInsert     0x776930
//                IntOptionInsertHinted     0x776BF0
//                IntOptionPairEqual        0x4108C0
//    Float map   FloatOptionInsertNode     0x7766D0  (raw float value word)
//                FloatOptionSearchInsert   0x776A90
//                FloatOptionInsertHinted   0x776DE0
//                FloatOptionPairEqual      0x410970
//                FloatOptionPairSuccessor  0x411490
//                FloatOptionPairPredecessor 0x776210
//  (the int map's pair-predecessor clone sub_1_776170 0x776180 stays unported;
//  every other member of the float map's insert family is now ported.)
// ============================================================


//  DetailOptionSearchInsert  (0x75DC10 - 0x75DD6A)  -- sub_1_75DC00
//  The detail map's searched fallback (OptionSearchInsertCore over
//  DetailOptionInsertNode).
static F3OptionInsertResult *DetailOptionSearchInsert(F3OptionMap *obj,
                                                      F3OptionInsertResult *out,
                                                      F3SharedBuffer **slots)
{
    return OptionSearchInsertCore(obj, out, slots, DetailOptionInsertNode);
}


//  IntOptionSearchInsert  (0x776930 - 0x776A8A)  -- sub_1_776920
//  The int map's searched fallback (OptionSearchInsertCore over
//  IntOptionInsertNode).
static F3OptionInsertResult *IntOptionSearchInsert(F3OptionMap *obj,
                                                   F3OptionInsertResult *out,
                                                   F3SharedBuffer **slots)
{
    return OptionSearchInsertCore(obj, out, slots, IntOptionInsertNode);
}


//  FloatOptionSearchInsert  (0x776A90 - 0x776BEA)  -- sub_1_776A80
//  The float map's searched fallback (OptionSearchInsertCore over
//  FloatOptionInsertNode).  Its two FloatOptionInsertNode call sites
//  (0x776B53 / 0x776BB5) and its FloatOptionPairPredecessor call (0x776B68) sit
//  at exactly the offsets IntOptionSearchInsert's corresponding calls do.
static F3OptionInsertResult *FloatOptionSearchInsert(F3OptionMap *obj,
                                                     F3OptionInsertResult *out,
                                                     F3SharedBuffer **slots)
{
    return OptionSearchInsertCore(obj, out, slots, FloatOptionInsertNode);
}


//  DetailOptionInsertHinted  (0x75EE80 - 0x75F066)  -- sub_1_75EE70
//  The detail map's hinted insert dispatcher (OptionInsertHintedCore over the
//  detail map's node builder + searched fallback).
static void DetailOptionInsertHinted(F3OptionMap *obj, F3OptionPair *out,
                                     DWORD *wrapper, F3OptionNode *hint,
                                     F3SharedBuffer **slots)
{
    OptionInsertHintedCore(obj, out, wrapper, hint, slots,
                           DetailOptionInsertNode, DetailOptionSearchInsert,
                           DetailOptionPairEqual);
}


//  IntOptionInsertHinted  (0x776BF0 - 0x776DD6)  -- sub_1_776BE0
//  The int map's hinted insert dispatcher (OptionInsertHintedCore over the
//  int map's node builder + searched fallback) -- the insert half
//  FindIntOptionValue drives.
static void IntOptionInsertHinted(F3OptionMap *obj, F3OptionPair *out,
                                  DWORD *wrapper, F3OptionNode *hint,
                                  F3SharedBuffer **slots)
{
    OptionInsertHintedCore(obj, out, wrapper, hint, slots,
                           IntOptionInsertNode, IntOptionSearchInsert,
                           IntOptionPairEqual);
}


//  FloatOptionInsertHinted  (0x776DE0 - 0x776FC6)  -- sub_1_776DD0
//  The float map's hinted insert dispatcher (OptionInsertHintedCore over the
//  float map's node builder + searched fallback) -- the insert half
//  FindFloatOptionValue drives.  Its seven FloatOptionInsertNode call sites
//  (0x776E09 / 0x776E5A / 0x776EA6 / 0x776EF8 / 0x776F0A / 0x776F86 / 0x776F91),
//  its FloatOptionPairPredecessor / FloatOptionPairSuccessor /
//  FloatOptionPairEqual calls (0x776ECE / 0x776F46 / 0x776F54) and its
//  FloatOptionSearchInsert fallback call (0x776FA0) bind this map's own clones
//  exactly where OptionInsertHintedCore dispatches the three function pointers.
static void FloatOptionInsertHinted(F3OptionMap *obj, F3OptionPair *out,
                                    DWORD *wrapper, F3OptionNode *hint,
                                    F3SharedBuffer **slots)
{
    OptionInsertHintedCore(obj, out, wrapper, hint, slots,
                           FloatOptionInsertNode, FloatOptionSearchInsert,
                           FloatOptionPairEqual);
}


//  FindDetailOptionValue  (0x75FE80 - 0x75FF75)  -- find / insert the key in the Detail map
//
//  The detail-option map's get-or-insert.  The original (sub_4123E0, the Detail map's
//  inlined option-tree lookup, identical in logic to F3OptionLookupKey / 0x4122E0) descends the
//  option-tree from the sentinel's left child (root->link1) toward the slot key; the insertion
//  condition is the same as the Int / Float readers:
//    insert when the lookup returned the sentinel, OR the node's key differs from the slot's
//    key (and the slot's key is null, or the node's key string is worse than the slot's --
//    compare < 0).
//  - found path: returns the value slot (node + 0x10); the sentinel case is kept as the
//    invalid-parameter trap (never reachable there).  The value cell is a 4-byte slot cell
//    (holds a F3SharedBuffer *), which is what the Detail readers / SetSaveGamePath expect.
//  - insert path: the original null-inits a slot (InitSharedSlot, g_Addend++), copies the key
//    into a fresh slot (RefSharedSlot over the key, g_Addend++), copies the fresh null slot
//    into another slot (RefSharedSlot, g_Addend++), and then builds the new node through
//    DetailOptionInsertHinted (0x75EE80, the hinted red-black insert over the whole option
//    tree -- the machinery above), releases the three slots, and returns the fresh node's
//    value cell through the shared epilogue: the wrapper block must be live and its
//    back-pointer's root must differ from the result node (the sentinel trap).
//  The __invalid_parameter_noinfo checks are reproduced as F3InvalidParam (a no-op stand-in;
//  the original never returns).  The security-cookie prologue is not reproduced (project
//  convention).  Note the original runs the lookup before the obj-null check (the lookup
//  would crash on a null obj before the check fires); this implementation mirrors the Int
//  reader's safe order -- the check first -- which is equivalent for every non-null obj.
extern DWORD *FindDetailOptionValue(F3OptionMap *obj, F3SharedBuffer **keySlot)
{
    if (obj == 0)
    {
        F3InvalidParam();
        return 0;
    }

    F3OptionNode *node = F3OptionLookupKey(obj, keySlot);
    F3SharedBuffer *slotKey = *keySlot;

    DWORD *wrapper = obj->wrapper;
    if (wrapper == 0)
    {
        F3InvalidParam();
        return 0;
    }

    F3OptionNode *sentinel = obj->root;                  // [this + 0x18]
    F3SharedBuffer *nodeKey = node->key;                 // [node + 0x0C]

    bool needInsert =
        (node == sentinel)
        || (nodeKey != slotKey
            && (slotKey == 0
                || (nodeKey != 0 && F3OptionStrCompare(slotKey->data, nodeKey->data) < 0)));

    F3OptionPair result;
    result.wrapper = 0;
    result.node = 0;

    if (needInsert)
    {
        // the original's three-slot dance: the null slot (InitSharedSlot),
        // the key copy (RefSharedSlot over the caller's slot), and the copy
        // of the null slot -- the adjacent {key, value} pair the node builder
        // refs from, all released after the insert (the original's g_Addend /
        // refcount behavior).
        F3SharedBuffer *slotPair[2];
        slotPair[0] = 0;
        slotPair[1] = 0;
        F3SharedBuffer *nullSlot = 0;
        InitSharedSlot(&nullSlot);                       // &v11
        RefSharedSlot(&slotPair[0], keySlot);            // &v9  -- the key copy
        RefSharedSlot(&slotPair[1], &nullSlot);          // &v10 -- the null-slot copy
        F3OptionPair insertOut;
        insertOut.wrapper = 0;
        insertOut.node = 0;
        DetailOptionInsertHinted(obj, &insertOut, wrapper, node, slotPair);
        ReleaseSharedSlot(&slotPair[1]);                 // &v10
        ReleaseSharedSlot(&slotPair[0]);                 // &v9
        ReleaseSharedSlot(&nullSlot);                    // &v11
        result = insertOut;
    }
    else
    {
        // found path -- the value lives at node + 0x10 (the detail map's value
        // slot, a 4-byte slot cell like the sibling readers); the sentinel
        // case is the invalid-parameter trap in the original (never reachable
        // here).
        result.wrapper = wrapper;
        result.node = node;
    }

    // the original's shared epilogue: the wrapper block must be live and its
    // back-pointer's root must differ from the result node (the sentinel
    // trap); the value cell lives at node + 0x10.
    if (result.wrapper == 0)
    {
        F3InvalidParam();
        return 0;
    }
    F3OptionMap *map = *(F3OptionMap **)result.wrapper;   // *wrapper = &obj
    if (result.node == map->root)
    {
        F3InvalidParam();
        return 0;
    }
    return (DWORD *)((BYTE *)result.node + 0x10);
}


// sub_777360 (0x777360 - 0x77741A): read the IntSettings section's values
static void ReadIntOptionSection(void *stream, F3SharedBuffer *key, void *dest)
{
    const F3CXMLReadStreamVT *vt = (const F3CXMLReadStreamVT *)*(void **)stream;
    if (vt->enterElement(stream, GetSlotString((F3SharedBuffer **)&key)) != 0)
    {
        void *node = vt->currentNode(stream);
        while (node != 0)
        {
            int value = 0;
            vt->readInt(stream, &value);
            F3SharedBuffer *slot = 0;
            SetSharedSlot(&slot, (const char *)node, -1);   // the key = the node's bytes
            *FindIntOptionValue((F3OptionMap *)dest, &slot) = value;
            ReleaseSharedSlot(&slot);
            vt->nextSibling(stream);
            node = vt->currentNode(stream);
        }
        vt->nextSibling(stream);
    }
    ReleaseSharedSlot((F3SharedBuffer **)&key);
}


// sub_777420 (0x777420 - 0x7774DF): read the FloatSettings section's values
static void ReadFloatOptionSection(void *stream, F3SharedBuffer *key, void *dest)
{
    const F3CXMLReadStreamVT *vt = (const F3CXMLReadStreamVT *)*(void **)stream;
    if (vt->enterElement(stream, GetSlotString((F3SharedBuffer **)&key)) != 0)
    {
        void *node = vt->currentNode(stream);
        while (node != 0)
        {
            float value = 0.0f;
            vt->readFloat(stream, &value);
            F3SharedBuffer *slot = 0;
            SetSharedSlot(&slot, (const char *)node, -1);
            *(float *)FindFloatOptionValue((F3OptionMap *)dest, &slot) = value;
            ReleaseSharedSlot(&slot);
            vt->nextSibling(stream);
            node = vt->currentNode(stream);
        }
        vt->nextSibling(stream);
    }
    ReleaseSharedSlot((F3SharedBuffer **)&key);
}


// ============================================================
//  LoadVideoOptions  (0x00775EE0 - 0x00776012)  -- build the video-options
//  triple (Int / Float / Detail maps) from VideoOptionsConfig.xml
//  [NOT byte-identical] placement-dependent (relative calls to the option-
//  map ctors / copies, the LHXML helpers, the option readers, and the game-
//  heap free) plus the high-VA __security_cookie / __security_check_cookie.
//
//  void *LoadVideoOptions(void *obj)
//
//  Build the 96-byte option-map triple inside obj (the Int / Float / Detail
//  settings, at +0x00 / +0x20 / +0x40): the three 32-byte local maps are
//  constructed on the stack, the "ConfigSettings" section of
//  VideoOptionsConfig.xml is read into them (IntSettings / FloatSettings /
//  DetailSettings), and the locals are heap-copied into obj. The locals and
//  the 24-byte stack LHXML stream are destroyed, and obj is returned.
//  In this build the LHXML parse is a remaining stub, so the section search
//  finds nothing and the maps stay empty (exactly the original's behavior
//  when the file is missing); the map layout, the heap traffic, and the copy
//  / destroy paths are all reproduced.
//  Callers: RunFrontEnd (the 100-byte frontend object).
// ============================================================
extern void *LoadVideoOptions(void *obj)
{
    F3XmlStream   xml;         // the 24-byte CXMLReadStream (sub_775EE0's v7)
    F3OptionMap   maps[3];     // the three contiguous 32-byte local maps
    char          dummy = 0;   // the 1-byte v6 local (an unused ctor argument)

    InitIntOptionMap(&maps[0], &dummy, &dummy);          // sub_40E6D0
    InitFloatOptionMap(&maps[1], &dummy, &dummy);        // sub_40E780
    InitDetailOptionMap(&maps[2], &dummy, &dummy);       // sub_40E830
    CXMLReadStreamCtor(&xml);                            // sub_17DC290

    if (OpenXmlFile(&xml, "VideoOptionsConfig.xml") != 0        // sub_17DBD00
        && FindXmlSection(&xml, "ConfigSettings") != 0)         // sub_17DC6D0
    {
        F3SharedBuffer *intKey = 0;
        F3SharedBuffer *floatKey = 0;
        F3SharedBuffer *detailKey = 0;
        SetSharedSlot(&intKey, "IntSettings", -1);              // g_Addend++
        ReadIntOptionSection(&xml, intKey, &maps[0]);           // sub_777360 (g_Addend--)
        SetSharedSlot(&floatKey, "FloatSettings", -1);          // g_Addend++
        ReadFloatOptionSection(&xml, floatKey, &maps[1]);       // sub_777420 (g_Addend--)
        SetSharedSlot(&detailKey, "DetailSettings", -1);        // g_Addend++
        ReadDetailOptionSection(&xml, detailKey, &maps[2]);     // sub_775E10 (g_Addend--)
    }

    CopyIntOptionMap((F3OptionMap *)obj, &maps[0]);             // sub_776FD0
    CopyFloatOptionMap((F3OptionMap *)obj + 1, &maps[1]);       // sub_777050
    CopyDetailOptionMap((F3OptionMap *)obj + 2, &maps[2]);      // sub_7770D0
    CXMLReadStreamDtor(&xml);                                   // sub_17DC2B0
    DestroyOptionMaps(&maps[0]);                                // sub_40E1F0
    return obj;
}


//  InitVideoOptionsDefaults  (0x19E1380 - 0x19E13BF)  -- the 1280x720 defaults
//  [NOT byte-identical] the original is a bare store sequence (no calls);
//  the C++ form writes the same words / bytes to the same offsets, in order.
extern F3VideoOptions *InitVideoOptionsDefaults(F3VideoOptions *obj)
{
    obj->adapterOrdinal    = 0;
    obj->screenResolutionX = 1280;
    obj->screenResolutionY = 720;
    obj->calibrated        = 0;
    obj->fullscreen        = 1;
    obj->vsync             = 1;
    for (int i = 0; i < 8; ++i)
        obj->detail[i] = 2;
    return obj;
}


// sub_19E1920 (0x19E1920 - 0x19E1964): set the slot to the i-th detail name
static void SetDetailOptionSlotName(F3SharedBuffer **slot, int index)
{
    static const char *detailNames[8] = {
        "TextureDetail", "ModelDetail", "WaterDetail", "ShadowDetail",
        "EffectsDetail", "EnvironmentDetail", "TreeDetail", "DrawDistance"
    };
    SetSharedSlot(slot, detailNames[index], -1);
}


//  ReadVideoOptionsValues  (0x775A60 - 0x775D04)  -- read the "VideoOptions"
//  element's fields into the record
//  [NOT byte-identical] placement-dependent (relative calls to the shared-
//  slot helpers + the vtable dispatches; the /GS cookie refs high-VA data).
//
//  void ReadVideoOptionsValues(F3XmlStream *stream, F3VideoOptions *opts)
//
//  Enter the "VideoOptions" element; for each named child element found, read
//  its value into the matching record field and advance to the next sibling.
//  The 4-byte key slot is reused for every element (SetSharedSlot takes a ref
//  on each set; each ReleaseSharedSlot drops it). In this build the LHXML
//  parse is a remaining stub, so enterElement never finds the element and
//  the record keeps its defaults (exactly the original's behavior for a
//  missing / empty file).
static void ReadVideoOptionsValues(F3XmlStream *stream, F3VideoOptions *opts)
{
    const F3CXMLReadStreamVT *vt = (const F3CXMLReadStreamVT *)stream->vtable;
    if (vt->enterElement(stream, "VideoOptions") == 0)
        return;

    F3SharedBuffer *slot = 0;      // the one 4-byte slot, reused for every element
    int version = 3;               // the Version child (read into a local, unused)

    SetSharedSlot(&slot, "Version", -1);
    if (vt->enterElement(stream, GetSlotString(&slot)) != 0)
    {
        vt->readInt2(stream, &version);          // vt[8]
        vt->nextSibling(stream);                 // vt[3]
    }
    ReleaseSharedSlot(&slot);

    SetSharedSlot(&slot, "AdapterOrdinal", -1);
    if (vt->enterElement(stream, GetSlotString(&slot)) != 0)
    {
        vt->readInt2(stream, (int *)&opts->adapterOrdinal);   // vt[8]
        vt->nextSibling(stream);
    }
    ReleaseSharedSlot(&slot);

    SetSharedSlot(&slot, "ScreenResolutionX", -1);
    if (vt->enterElement(stream, GetSlotString(&slot)) != 0)
    {
        vt->readInt(stream, (int *)&opts->screenResolutionX); // vt[9]
        vt->nextSibling(stream);
    }
    ReleaseSharedSlot(&slot);

    SetSharedSlot(&slot, "ScreenResolutionY", -1);
    if (vt->enterElement(stream, GetSlotString(&slot)) != 0)
    {
        vt->readInt(stream, (int *)&opts->screenResolutionY); // vt[9]
        vt->nextSibling(stream);
    }
    ReleaseSharedSlot(&slot);

    SetSharedSlot(&slot, "Fullscreen", -1);
    if (vt->enterElement(stream, GetSlotString(&slot)) != 0)
    {
        vt->readBool(stream, &opts->fullscreen);  // vt[5]
        vt->nextSibling(stream);
    }
    ReleaseSharedSlot(&slot);

    SetSharedSlot(&slot, "VSync", -1);
    if (vt->enterElement(stream, GetSlotString(&slot)) != 0)
    {
        vt->readBool(stream, &opts->vsync);       // vt[5]
        vt->nextSibling(stream);
    }
    ReleaseSharedSlot(&slot);

    for (int i = 0; i < 8; ++i)
    {
        SetDetailOptionSlotName(&slot, i);        // sub_19E1920
        if (vt->enterElement(stream, GetSlotString(&slot)) != 0)
        {
            vt->readInt(stream, (int *)&opts->detail[i]);        // vt[9]
            vt->nextSibling(stream);
        }
        ReleaseSharedSlot(&slot);
    }

    SetSharedSlot(&slot, "Calibrated", -1);
    if (vt->enterElement(stream, GetSlotString(&slot)) != 0)
    {
        vt->readBool(stream, &opts->calibrated);  // vt[5]
        vt->nextSibling(stream);
    }
    ReleaseSharedSlot(&slot);
    vt->nextSibling(stream);                      // leave the "VideoOptions" element
}


//  LoadVideoOptionsValues  (0x775D10 - 0x775D9B)  -- load the saved values
//  [NOT byte-identical] placement-dependent (relative calls to the report-
//  handler get / set, the defaults init, the CXMLReadStream ctor / dtor, the
//  LHXML open, the values reader, and ReleaseSharedSlot; the /GS cookie and
//  the high-VA XmlReportNoop literal).
//
//  void *LoadVideoOptionsValues(void *obj, F3SharedBuffer **pathSlot)
//
//  Fill the 52-byte saved video-options record (obj) from the settings
//  VideoOptions.xml (the path in pathSlot): install the silent report
//  handler (sub_17E4F90(nullsub_33), the saved one from sub_17E4F80), write
//  the 1280x720 defaults (sub_19E1380), open the file in a 24-byte stack
//  CXMLReadStream (sub_17DC290 / sub_17DBD00), read the "VideoOptions"
//  element's values in (sub_775A60), restore the report handler, destroy the
//  stream (sub_17DC2B0), and release the path slot. The record pointer (obj)
//  is returned. Callers: RunFrontEnd (the v103..v106 frontend local).
extern void *LoadVideoOptionsValues(void *obj, F3SharedBuffer **pathSlot)
{
    F3XmlReportHandler saved = GetXmlReportHandler();     // sub_17E4F80
    SetXmlReportHandler(XmlReportNoop);                   // sub_17E4F90(nullsub_33)
    InitVideoOptionsDefaults((F3VideoOptions *)obj);      // sub_19E1380

    F3XmlStream xml;                                      // the 24-byte CXMLReadStream
    CXMLReadStreamCtor(&xml);                             // sub_17DC290
    if (OpenXmlFile(&xml, GetSlotString(pathSlot)) != 0)  // sub_17DBD00
        ReadVideoOptionsValues(&xml, (F3VideoOptions *)obj);   // sub_775A60
    SetXmlReportHandler(saved);                           // sub_17E4F90

    CXMLReadStreamDtor(&xml);                             // sub_17DC2B0
    ReleaseSharedSlot(pathSlot);
    return obj;
}


//  SaveVideoOptionsFile  (0x775DA0 - 0x775E09)  -- write the saved video options
//  to the settings file
//  [NOT byte-identical] placement-dependent (relative calls to the CXMLWriteStream
//  ctor / dtor, EnsureParentDirectory, ReadVideoOptionsValues, GetSlotString,
//  WriteXmlStreamToFile, ReleaseSharedSlot; the /GS cookie refs high-VA data).
//
//  long SaveVideoOptionsFile(F3VideoOptions *opts, F3SharedBuffer **pathSlot)
//
//  The write-side counterpart of LoadVideoOptionsValues: build a 24-byte stack
//  CXMLWriteStream (sub_17DB800), make sure the path's parent directory exists
//  (EnsureParentDirectory), write the "VideoOptions" element's fields from the
//  52-byte record into the stream (ReadVideoOptionsValues, 0x775A60 -- the same
//  generic element accessor used by the reader, dispatched through the write
//  stream's vtable), serialize the tree to the file (sub_17DB2C0), destroy the
//  stream (sub_17DB830), and release the path slot (the long slot count is
//  returned). In this build the LHXML serializer is a remaining stub, so the
//  element is never entered and only the XML prologue reaches the file (exactly
//  the original's behavior with no serializable content). Callers: RunFrontEnd
//  (re-saves the options when the cached resolution / adapter words change) and
//  sub_72F990 (a settings path-builder for VideoOptions.xml).
extern long SaveVideoOptionsFile(F3VideoOptions *opts, F3SharedBuffer **pathSlot)
{
    F3XmlStream xml;                                       // the 24-byte CXMLWriteStream
    CXMLWriteStreamCtor(&xml);                             // sub_17DB800
    EnsureParentDirectory(pathSlot);                       // 0x18B1360
    ReadVideoOptionsValues(&xml, opts);                    // 0x775A60
    WriteXmlStreamToFile(&xml, GetSlotString(pathSlot));   // sub_17DB2C0
    CXMLWriteStreamDtor(&xml);                             // sub_17DB830
    return ReleaseSharedSlot(pathSlot);                    // 0x1A01320
}


// ============================================================
//  Current-directory path cluster (0x18AE000-0x18C6000 helpers)
//
//  The engine keeps its "current directory" as a counted block of wide text
//  in a global slot (dword_2122DE4) with a live-wide-slot counter
//  (dword_2075C4C) sitting next to g_Addend (0x02075C48). The resolver chain
//  driven by sub_18B0F30 (sub_18AFB90 -> sub_18AF9D0 -> sub_18AEE10 /
//  sub_19FFAB0 / ResolvePathCore) initializes and consults that global. The
//  functions below reproduce its observable effects.
//
//  Block conventions: a "wide" block's length field holds the wide char
//  count (its data holds 2*length bytes); an "ANSI" block's length holds
//  the byte count. In the original, a few InterlockedDecrement(slot+12)
//  sites land in the caller's stack frame (saved register / argument cells
//  holding large values, never <= 0, so no free ever fires); those stack
//  writes are not reproduced.
// ============================================================
extern F3SharedBuffer *g_cwdBlock      = 0;  // 0x02122DE4: current dir (wide) block
