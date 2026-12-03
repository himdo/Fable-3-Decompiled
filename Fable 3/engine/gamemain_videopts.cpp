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


// sub_1A00C20 (0x1A00C20 - 0x1A00C2F): the C string of a shared slot
const char *GetSlotString(F3SharedBuffer **slot)
{
    F3SharedBuffer *block = *slot;
    return (block != 0) ? block->data : "";   // Str1 (the empty string)
}


static DWORD g_stubIntOptionValue = 0;

static DWORD g_stubFloatOptionValue = 0;

static DWORD g_stubDetailValue = 0;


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


//  FindIntOptionValue  (0x777150 - 0x777220)  -- find / insert the key in the Int map
//
//  The int-option map's get-or-insert.  Validates obj / wrapper, validates the
//  lookup (F3OptionLookupKey, 0x4122E0), and reads the tree's insertion
//  condition:
//    insert when the lookup returned the sentinel, OR the node's key differs
//    from the slot's key (and the slot's key is null, or the node's key string
//    is worse than the slot's -- compare < 0).
//  - found path: returns the value slot (node + 0x10); the sentinel case is
//    kept as the invalid-parameter trap (never reachable there).
//  - insert path: copies the key into a fresh shared slot (the original's
//    RefSharedSlot / ReleaseSharedSlot around the insert) and would build a
//    new node through sub_776BF0 -- [remaining stub] the red-black insert
//    machinery (sub_776BF0 / sub_776930 / sub_776470 with its rotations and
//    rebalancing) is out of scope, so the value store lands in a static word
//    exactly like the sibling option readers.
//  The __invalid_parameter_noinfo checks are reproduced as F3InvalidParam
//  (a no-op stand-in; the original never returns).  The security-cookie
//  prologue is not reproduced (project convention).
static DWORD *FindIntOptionValue(F3OptionMap *obj, F3SharedBuffer **keySlot)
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

    if (!needInsert)
    {
        // found path -- the value lives at node + 0x10 (the int map's value
        // slot, formerly "keyLen" in the layout); the sentinel case is the
        // invalid-parameter trap in the original (never reachable here).
        if (node == sentinel)
        {
            F3InvalidParam();
            return 0;
        }
        return (DWORD *)((BYTE *)node + 0x10);
    }

    // insert path: the fresh shared-slot copy of the key (RefSharedSlot around
    // sub_776BF0 in the original) -- the actual node build is the remaining stub.
    F3SharedBuffer *tmpKey = 0;
    RefSharedSlot(&tmpKey, keySlot);
    ReleaseSharedSlot(&tmpKey);
    return &g_stubIntOptionValue;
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
//    (RefSharedSlot / ReleaseSharedSlot around the insert) and builds the new
//    node through sub_776DE0 (the float-map red-black insert).  [remaining stub]
//    the insert machinery (sub_776DE0 / sub_7766D0 / sub_412180 / sub_776210 /
//    sub_411490 / sub_410970 / sub_776A90) is out of scope, so -- as with
//    FindIntOptionValue -- the shared-slot copy happens and the value store lands
//    in a static word exactly like the sibling option readers.
//  The original's __invalid_parameter_noinfo checks are reproduced as
//  F3InvalidParam (a no-op stand-in; the original never returns).  The
//  security-cookie prologue is not reproduced (project convention).  Note the
//  original runs the lookup before the obj-null check (the lookup would crash
//  on a null obj before the check fires); this implementation mirrors the Int
//  reader's safe order -- the check first -- which is equivalent for every
//  non-null obj.
static DWORD *FindFloatOptionValue(F3OptionMap *obj, F3SharedBuffer **keySlot)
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

    if (!needInsert)
    {
        // found path -- the float value lives at node + 0x10 (the float map's value
        // slot, formerly "keyLen" in the layout); the sentinel case is the
        // invalid-parameter trap in the original (never reachable here).
        if (node == sentinel)
        {
            F3InvalidParam();
            return 0;
        }
        return (DWORD *)((BYTE *)node + 0x10);
    }

    // insert path: the fresh shared-slot copy of the key (RefSharedSlot around
    // sub_776DE0 in the original) -- the actual node build is the remaining stub.
    F3SharedBuffer *tmpKey = 0;
    RefSharedSlot(&tmpKey, keySlot);
    ReleaseSharedSlot(&tmpKey);
    return &g_stubFloatOptionValue;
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
//    sub_75EE80 (the seek-free red-black insert over the whole option tree).  [remaining stub]
//    the insert machinery (sub_75EE80 / sub_75C9D0 / sub_412180 / sub_75DC10 / sub_755CD0 /
//    sub_411500 / sub_410A20) is out of scope, so the three slots are created and released
//    exactly the way the original does (keeping the g_Addend accounting) and the value store
//    lands in a static word exactly like the sibling option readers.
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

    if (!needInsert)
    {
        // found path -- the value lives at node + 0x10 (the detail map's value slot, a
        // 4-byte slot cell like the sibling readers); the sentinel case is the
        // invalid-parameter trap in the original (never reachable here).
        if (node == sentinel)
        {
            F3InvalidParam();
            return 0;
        }
        return (DWORD *)((BYTE *)node + 0x10);
    }

    // insert path: the null-slot InitSharedSlot + the key copy (RefSharedSlot around the insert)
    // + the surrounding releases -- the actual node build is the remaining stub.
    F3SharedBuffer *slotA = 0;
    InitSharedSlot(&slotA);                   // &v11 -- null the slot, g_Addend++
    F3SharedBuffer *slotB = 0;
    RefSharedSlot(&slotB, keySlot);           // &v9  -- copy the key, g_Addend++
    F3SharedBuffer *slotC = 0;
    RefSharedSlot(&slotC, &slotA);            // &v10 -- copy the null slot, g_Addend++
    // sub_75EE80(this=obj, &v13, wrapper, node, &slotB) -- remaining stub: the
    // red-black insert machinery (sub_75EE80 / sub_75C9D0 / sub_412180 / sub_75DC10 /
    // sub_755CD0 / sub_411500 / sub_410A20) is out of scope.
    ReleaseSharedSlot(&slotC);                // &v10
    ReleaseSharedSlot(&slotB);                // &v9
    ReleaseSharedSlot(&slotA);                // &v11
    return &g_stubDetailValue;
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
