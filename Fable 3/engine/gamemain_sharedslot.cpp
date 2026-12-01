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



// sub_4040C0 (0x4040C0 - 0x40413B): index of the highest set bit (floor log2).
static int TopBitIndex(unsigned int x)
{
    if (x == 0)
        return -1;
    if (x >= 0x80000000u)
        return 31;
    int r = 0;
    while (x >= 2) { x >>= 1; ++r; }
    return r;
}


// sub_403DB0 (0x403DB0 - 0x403E50) -- grow the buffer so it can hold `needed`
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc /
//  sub_4040C0 / memcpy_s / memset) and refs the high-VA heap table (0x02075B24).
//
//  If the block's usable capacity (the low 31 bits of F3SharedBuffer::capacity)
//  is already >= (needed+4) aligned, do nothing. Otherwise allocate a fresh
//  aligned buffer, zero the trailing padding, copy the current payload, free
//  the old payload through the heap table, and store the new pointer + the new
//  capacity (preserving the capacity field's sign bit, the "auto-grow" flag).
static void EnsureBufferCapacity(F3SharedBuffer *blk, unsigned int needed)
{
    unsigned int aligned = (needed + 4) & 0xFFFFFFFCu;
    unsigned int cap     = blk->capacity;
    if (aligned <= (cap & 0x7FFFFFFFu))
        return;

    unsigned int newsz;
    if ((cap & 0x80000000u) == 0)
        newsz = aligned;                                  // exact-fit capacity
    else if (aligned == 0)
        newsz = 0;
    else
    {
        unsigned int v = aligned * 2u - 1u;               // 2*aligned - 1 (32-bit wrap)
        newsz = 1u << TopBitIndex(v);                     // next power of two
    }

    char *newdata = (char *)LHAlloc(newsz);
    unsigned int len  = blk->length;
    unsigned int tail = len + 1;
    unsigned int pad  = ((len + 4) & 0xFFFFFFFCu) - tail; // align4(len+4) - (len+1)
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


// sub_403D10 (0x403D10 - 0x403D63) -- append (src, len) to the end of the buffer
//  [NOT byte-identical] placement-dependent (relative calls to sub_403DB0 /
//  memcpy_s / memset).
//
//  Grow the buffer to fit length+len, copy src's len bytes after the current
//  payload, null-terminate, bump the length, and zero the trailing padding.
extern void SharedBufferAppend(F3SharedBuffer *blk, const char *src, unsigned int len)
{
    EnsureBufferCapacity(blk, blk->length + len);
    char *dest = blk->data + blk->length;
    memcpy(dest, src, len);
    dest[len] = 0;
    blk->length += len;
    unsigned int newlen = blk->length;
    blk->data[newlen] = 0;
    unsigned int tail = newlen + 1;
    unsigned int pad  = ((newlen + 4) & 0xFFFFFFFCu) - tail; // align4(newlen+4) - (newlen+1)
    if (pad)
        memset(blk->data + tail, 0, pad);
}


// sub_1A01500 (0x1A01500 - 0x1A015BE) -- copy-on-write detach a shared slot
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc /
//  SharedBufferAssign / SharedBufferFree + the Interlocked IAT slots).
//
//  Make the slot own a PRIVATE copy of its block. A unique owner (refcount 1
//  before the check) is already private: the check-increment is undone and the
//  block is left in place. A shared block (refcount >= 2) is copied into a
//  fresh 16-byte control block, the old ref is dropped (freeing the old block
//  on zero), and the slot then points at the private copy.
extern void DetachSharedSlot(F3SharedBuffer **slot)
{
    F3SharedBuffer *blk = *slot;
    if (blk == 0)
        return;

    if (InterlockedIncrement(&blk->refcount) <= 2)
    {
        InterlockedDecrement(&blk->refcount);              // unique: undo the check
        return;
    }

    InterlockedDecrement(&blk->refcount);                  // shared: undo the check

    F3SharedBuffer *copy = 0;
    F3SharedBuffer *nb = (F3SharedBuffer *)LHAlloc(16);
    if (nb != 0)
    {
        nb->data = 0;
        nb->length = 0;
        nb->capacity = 0;
        unsigned int len = 0;
        if (blk->data != 0 && *blk->data != 0)
            do { ++len; } while (blk->data[len] != 0);
        SharedBufferAssign(nb, blk->data, len);
        nb->refcount = 1;
        copy = nb;
    }

    if (*slot != 0)
    {
        if (InterlockedDecrement(&(*slot)->refcount) <= 0 && *slot != 0)
            SharedBufferFree(*slot);
        *slot = 0;
    }
    *slot = copy;
}


// sub_1A01880 (0x1A01880 - 0x1A01934) -- append (or create) a string on a slot
//  [NOT byte-identical] placement-dependent (relative calls to DetachSharedSlot
//  / LHAlloc / SharedBufferAssign / SharedBufferFree + the Interlocked IAT).
//
//  Append src to the slot's current string: when the slot already holds a
//  block, DetachSharedSlot makes a private copy and SharedBufferAppend appends
//  src. When the slot is empty, a fresh counted buffer is created from src
//  (SharedBufferCreate, 0x1A01360) and any old block the slot holds is
//  released. The live-slot count (g_Addend) is the caller's responsibility
//  (InitSharedSlot / EngRefSharedSlot own it).
void AppendSharedSlot(F3SharedBuffer **slot, const char *src)
{
    if (*slot != 0)
    {
        DetachSharedSlot(slot);
        unsigned int len = 0;
        if (src != 0 && *src != 0)
            do { ++len; } while (src[len] != 0);
        SharedBufferAppend(*slot, src, len);
        return;
    }

    F3SharedBuffer *nb = 0;
    if (src != 0 && *src != 0)
        nb = SharedBufferCreate(src, -1);

    if (*slot != 0)
    {
        if (InterlockedDecrement(&(*slot)->refcount) <= 0 && *slot != 0)
            SharedBufferFree(*slot);
        *slot = 0;
    }
    if (nb != 0)
        *slot = nb;
}


// sub_1A02230 (0x1A02230 - 0x1A02251) -- build a path as (base slot + literal)
//  [NOT byte-identical] placement-dependent (relative calls to EngRefSharedSlot /
//  AppendSharedSlot).
//
//  Ref the base slot into dst (EngRefSharedSlot, 0x1A012C0), then append the
//  literal filename (AppendSharedSlot, 0x1A01880), so dst = base + name as a
//  shared string. Returns dst. dst / base are the addresses of the slot words
//  (typed F3SharedBuffer **); the original passes them as plain int*.
F3SharedBuffer **MakeSettingsFilePath(F3SharedBuffer **dst, F3SharedBuffer **base,
                                             const char *name)
{
    EngRefSharedSlot(dst, base);
    AppendSharedSlot(dst, name);
    return dst;
}


//  MakeVideoOptionsPath  (0x72F7B0 - 0x72F7CC)  -- settings dir + "VideoOptions.xml"
//  [NOT byte-identical] placement-dependent (relative call to MakeSettingsFilePath
//  + the high-VA string literal and the settings-directory global at 0x1DBE2F0).
//
//  Build the video-options settings-file path: ref the settings-directory
//  shared slot (g_dword_1DBE2F0) into obj and append the "VideoOptions.xml"
//  filename, then return obj. One of several identical builders in the
//  settings cluster (sub_67C910 "Controls\\",
//  MakeAbnormalShutdownPath "abnormal_shutdown.tmp", the
//  AccessibilitySettings.xml builders). obj is a fresh caller slot (the
//  RunFrontEnd v70 local); the caller ignores the returned pointer.
extern F3SharedBuffer **MakeVideoOptionsPath(F3SharedBuffer **obj)
{
    return MakeSettingsFilePath(obj, &g_dword_1DBE2F0, "VideoOptions.xml");
}


//  MakeAbnormalShutdownPath  (0x67C930 - 0x67C94C)  -- settings dir + "abnormal_shutdown.tmp"
//  [NOT byte-identical] placement-dependent (relative call to MakeSettingsFilePath
//  + the high-VA string literal and the settings-directory global at 0x1DBE2F0).
//
//  Build the abnormal-shutdown marker path: ref the settings-directory shared
//  slot (g_dword_1DBE2F0) into obj and append the "abnormal_shutdown.tmp"
//  filename, then return obj. One of several identical builders in the
//  settings cluster (MakeVideoOptionsPath "VideoOptions.xml", sub_67C910
//  "Controls\\", the AccessibilitySettings.xml builders). RunFrontEnd uses it
//  to report an existing marker file (info box); the worker WM_CLOSE path
//  uses it to delete the marker on a clean exit. Both callers ignore the
//  returned pointer. Declared in gamemain.h (the worker module calls it too).
F3SharedBuffer **MakeAbnormalShutdownPath(F3SharedBuffer **obj)
{
    return MakeSettingsFilePath(obj, &g_dword_1DBE2F0, "abnormal_shutdown.tmp");
}


// sub_487560 (0x487560 - 0x4875AE): fresh 24-byte copy node from the source
static F3OptionNode *AllocOptionCopyNode(F3OptionNode *parent, F3OptionNode *left,
                                         F3OptionNode *right, F3OptionNode *src,
                                         BYTE color)
{
    F3OptionNode *node = (F3OptionNode *)LHAlloc(24);
    node->link1 = left;
    node->link0 = parent;
    node->link2 = right;
    EngRefSharedSlot(&node->key, &src->key);   // sub_1A012C0(node+12, src+12)
    node->keyLen = src->keyLen;
    node->color = color;
    node->leaf = 0;
    return node;
}


// sub_487400 / sub_487470 / sub_4874E0: the recursive option subtree copy
static F3OptionNode *CopyOptionSubtree(F3OptionMap *obj, F3OptionNode *src, F3OptionNode *dst)
{
    F3OptionNode *root = obj->root;
    if (src->leaf != 0)
        return root;
    F3OptionNode *node = AllocOptionCopyNode(root, dst, root, src, src->color);
    if (root->leaf != 0)
        root = node;
    node->link0 = CopyOptionSubtree(obj, src->link0, node);
    node->link2 = CopyOptionSubtree(obj, src->link2, node);
    return root;
}


// sub_487270 / sub_4872F0 / sub_487370: copy the source map's tree into the
// destination map (a fresh sentinel), then re-link the sentinel's links
extern void CopyOptionTree(F3OptionMap *dst, const F3OptionMap *src)
{
    F3OptionNode *node = dst->root;
    node->link1 = CopyOptionSubtree(dst, (F3OptionNode *)src->root, node);
    dst->count = src->count;
    F3OptionNode *n = node->link1;
    if (n->leaf != 0)
    {
        node->link0 = node;
        node->link2 = node;
    }
    else
    {
        F3OptionNode *p = n->link0;
        while (p->leaf == 0)
            p = p->link0;
        node->link0 = p;
        F3OptionNode *last = node->link1->link2;
        while (last->leaf == 0)
            last = last->link2;
        node->link2 = last;
    }
}


// ========================================================================
//  InternXmlString (sub_17E4D10, 0x17E4D10 - 0x17E4DF8)
//
//  [NOT byte-identical] placement-dependent (relative calls to sub_17E4300 /
//  sub_17E49A0 / _memset / sub_17E4C30 / EnterCriticalSection /
//  LeaveCriticalSection) + the inter-section global table state, the
//  0x1D94C10 string pool, and the 0x1E2C738 / 0x1E2C740 historical table
//  count (never incremented by the original intern).
//
//  void InternXmlString(DWORD *outHandle, const char *src)
//
//  Intern a single string in the LHXML global string table and write the
//  32-bit handle to [outHandle]. The handle is (tableIndex << 24) | bucket:
//  the high byte is the index of the table struct in the global table-array
//  (the table grows by doubling when the load factor exceeds ~2/3) and the
//  low 24 bits are the bucket index inside that table. The string itself is
//  inserted into the table's buffer (linear probing, stricmp-matched); the
//  node is allocated from the LHXML string pool (sub_17E4BA0, for nodes
//  smaller than 0x200 bytes) or the LHXML heap (sub_17E63B0, for the large
//  path). The critical section guards the whole operation.
// ========================================================================

// 0x1E2C718: the LHXML intern-table critical section (one-shot init)
extern CRITICAL_SECTION g_stru_1E2C718 = { 0 };
