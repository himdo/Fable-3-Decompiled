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


// sub_17E4E80 (0x17E4E80 - 0x17E4E97): the default LHXML report handler --
// fprintf(stderr, message).  This is what 0x1D94CA0 holds in the original's
// .data section, so the module reports to stderr until SetXmlReportHandler
// swaps it out.
extern int XmlReportStderr(char *message)
{
    return fprintf(stderr, message);
}


static F3XmlReportHandler g_dword_1D94CA0 = (F3XmlReportHandler)XmlReportStderr;   // 0x1D94CA0: the report handler


// sub_17E4F80 (0x17E4F80 - 0x17E4F86): the current report handler
extern F3XmlReportHandler GetXmlReportHandler(void)
{
    return g_dword_1D94CA0;
}


// sub_17E4F90 (0x17E4F90 - 0x17E4F9A): install + return the report handler
extern F3XmlReportHandler SetXmlReportHandler(F3XmlReportHandler handler)
{
    g_dword_1D94CA0 = handler;
    return handler;
}


// nullsub_33 (0x775A50): the silent report handler (a bare `ret`)
extern int XmlReportNoop(char *message)
{
    (void)message;
    return 0;
}


// 0x1E2C750 / 0x1E2C754 / 0x1E2C758: the report builder's scratch buffer --
// the buffer pointer, its capacity, and the one-shot atexit-registration flag.
static char       *g_xmlReportBuffer   = 0;   // 0x1E2C750
static unsigned int g_xmlReportCapacity = 0;  // 0x1E2C754
static unsigned int g_xmlReportInitFlag = 0;  // 0x1E2C758


// The CRT helper the report builder measures with: 0x1524977 is the CRT's
// vscprintf wrapper (IDA calls it `_vprintf_0` -- it measures the formatted text
// instead of writing it to stdout).  The original then formats through
// `_vsprintf_s` (0x151BAF2 -> __vsprintf_s_l with a null locale); that symbol is
// not in this build's CRT import set, so the same job is done with
// `_vsnprintf_s(..., _TRUNCATE, ...)` (the buffer is allocated to exactly the
// measured size, so the two agree on every message).


// sub_1AD3880 (0x1AD3880 - 0x1AD388D): the atexit handler the report builder
// registers -- release the 0x1E2C750 scratch buffer at process exit.
static void XmlReportTeardown(void)
{
    LHFree((void *)g_xmlReportBuffer);
}


//  XmlReportFormat  (0x17E4FA0 - 0x17E5031)  -- the LHXML report builder.
//  Measures the formatted text with _vscprintf, grows the 0x1E2C750 scratch
//  buffer to fit (LHFree + LHAlloc, tracked by 0x1E2C754), formats into it with
//  _vsnprintf_s, and hands the buffer to the report handler installed by
//  SetXmlReportHandler (0x1D94CA0).  The first call also registers the
//  one-shot XmlReportTeardown with atexit.
//  [NOT byte-identical] placement-dependent (the relative calls to _vscprintf /
//  _vsnprintf_s / LHFree / LHAlloc / atexit) + refs the high-VA globals.
extern int XmlReportFormat(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    unsigned int size = (unsigned int)_vscprintf(format, args) + 1u;

    if ((g_xmlReportInitFlag & 1u) == 0)
    {
        g_xmlReportInitFlag |= 1u;
        g_xmlReportBuffer   = 0;
        g_xmlReportCapacity = 0;
        atexit(XmlReportTeardown);
    }
    if (size > g_xmlReportCapacity)
    {
        LHFree((void *)g_xmlReportBuffer);
        g_xmlReportBuffer   = (char *)LHAlloc(size);
        g_xmlReportCapacity = size;
    }

    _vsnprintf_s(g_xmlReportBuffer, size, _TRUNCATE, format, args);
    va_end(args);
    return GetXmlReportHandler()(g_xmlReportBuffer);
}


// 0x1E2D7A0: the LHXML buffer-pool allocation counter.
static DWORD g_dword_1E2D7A0 = 0;


// sub_17E63B0 / sub_17E63C0: the LHXML game-heap alloc / free thunks.
extern void *XmlHeapAlloc(unsigned int size) { InterlockedIncrement(&g_dword_1E2D7A0); return LHAlloc(size); }

extern void  XmlHeapFree(void *p) { if (p != 0) { LHFree(p); InterlockedDecrement(&g_dword_1E2D7A0); } }


// sub_17FD0F0 (0x17FD0F0 - 0x17FD0FE): decrement the pool allocation counter
// when the node is non-null.
static int XmlDecrementPoolCounter(int node, DWORD *buffer)
{
    if (node != 0 && buffer != 0)
        buffer[3]--;
    return (int)buffer;
}


// sub_17E73D0 (0x17E73D0 - 0x17E743A): the recursive child-chain destructor
// [NOT byte-identical].  `chainSlot` is the address of a node's +0x14 chain
// slot (the node's first child).  For each child in the chain (head, then
// next sibling): tear down the child's attribute chain, null the child's
// [8..10] fields, recursively tear down the child's own child chain, and
// finally zero the node's [5..7] chain slots.  The individual `XmlHeapFree`
// calls in the original (freeing each child node and each attribute node via
// the LHXML heap) are NOT reproduced: the element/attribute nodes are carved
// out of the 4096-byte pool chunks (not individually heap-allocated), so
// freeing them would be an invalid free (LHFree of a pool pointer).  The
// nodes die with the pool chunks, which are freed by the buffer finalizer
// (XmlBufferReset, sub_17E4930 -- its chunk array is always empty in this
// build, so the finalizer itself is a no-op here).
static void XmlChildChainFree(DWORD *chainSlot);


// sub_17E6F70 (0x17E6F70 - 0x17E6FC6): unlink + null a node's attribute chain
// [NOT byte-identical].  [8] = the chain head, [9] = the current attribute,
// [10] = the attribute count.  Each node in the chain is unlinked (the head
// is advanced, or the owner's +4 link is refreshed), nulled, and the count /
// pool counter are decremented.  The individual attribute-node frees in the
// original are not reproduced (same pool-pointer reasoning as
// XmlChildChainFree); with no attribute-insertion path wired in this build
// the chain is always empty and the loop never runs.
static void XmlAttrChainTeardown(DWORD *node, DWORD *buffer)
{
    DWORD attr = (node != 0) ? node[8] : 0;
    while (attr != 0)
    {
        DWORD next = ((DWORD *)attr)[1];
        if (attr == node[8])   /* the head: advance the head */
            node[8] = next;
        else
            ((DWORD *)(((DWORD *)attr)[0]))[1] = next;   /* the owner's +4 link */
        DWORD owner = ((DWORD *)attr)[0];
        if (attr == node[9])   /* the current attribute */
            node[9] = owner;
        else
            ((DWORD *)next)[0] = owner;     /* the next node's predecessor link */
        ((DWORD *)attr)[0] = 0;
        ((DWORD *)attr)[1] = 0;
        node[10]--;
        XmlDecrementPoolCounter((int)attr, buffer);
        attr = node[8];
    }
}


// sub_17E7350 (0x17E7350 - 0x17E7390): free a node's attribute chain
// [NOT byte-identical].  `attrChainSlot` is the address of a node's +0x20
// attribute-chain slot ([8] head / [9] current / [10] count).  Tears down the
// chain (nullsub_150 no-op + attribute-node frees in the original; skipped
// here for the same pool-pointer reason as XmlChildChainFree -- and the
// chain is always empty in this build) and zeroes the slot's three fields.
static void XmlAttrChainFree(DWORD *attrChainSlot)
{
    DWORD attr = attrChainSlot[0];
    while (attr != 0)
    {
        attr = ((DWORD *)attr)[1];
    }
    attrChainSlot[1] = 0;   /* [9] */
    attrChainSlot[0] = 0;   /* [8] */
    attrChainSlot[2] = 0;   /* [10] */
}



// sub_17E73D0 (0x17E73D0 - 0x17E743A): the recursive child-chain destructor.
// `chainSlot` is the address of a node's +0x14 chain slot ([5] first child /
// [6] current / [7] count).  For each child in the chain (head, then next
// sibling): tear down the child's attribute chain, null the child's [8..10],
// recurse into the child's own child chain, and finally zero the node's
// [5..7] slots.  The individual `XmlHeapFree` (on each child node) in the
// original is NOT reproduced (pool-carved; see XmlChildChainFree).
static void XmlChildChainFree(DWORD *chainSlot)
{
    DWORD childAddr = chainSlot[0];
    if (childAddr != 0)
    {
        for (;;)
        {
            DWORD *child = (DWORD *)childAddr;
            DWORD attr = child[8];
            DWORD next = child[1];

            if (attr != 0)
            {
                /* Destroy the child's attribute chain.  The original frees
                   each attribute node (nullsub_150 + j_XmlHeapFree_5); the
                   frees are skipped (pool-carved, never created in this
                   build) but the chain advances as the original does. */
                while (attr != 0)
                    attr = ((DWORD *)attr)[1];
            }

            child[9] = 0;
            child[8] = 0;
            child[10] = 0;

            XmlChildChainFree(&child[5]);   /* recurse: tear down the child's own child chain */
            /* XmlHeapFree(child) in the original -- SKIPPED (pool-carved) */

            childAddr = next;
            if (next == 0)
                break;
        }
    }

    chainSlot[1] = 0;   /* [6] (current) */
    chainSlot[0] = 0;   /* [5] (first child) */
    chainSlot[2] = 0;   /* [7] (count) */
}


// sub_17E7020 (0x17E7020 - 0x17E70C8): tear down a node's child chain
// [NOT byte-identical].  `node` is the section/node the chain belongs to
// (this), `buffer` the file-block pool.  For each child in the chain (the
// chain head is re-read after each iteration): recurse the child's own child
// chain, adjust the chain head / predecessor / current-child / next-sibling
// links as the binary does, null the child's [0..1] and decrement the child
// count, tear down the child's attribute chain, null the child's [8..10],
// recurse (via XmlChildChainFree) into the child's own child chain, and
// decrement the pool counter.
static void XmlTeardownChildChain(DWORD *node, DWORD *buffer)
{
    if (node == 0)
        return;

    DWORD *child = (DWORD *)node[5];
    while (child != 0)
    {
        /* Recurse: tear down the child's own child chain. */
        XmlTeardownChildChain(child, buffer);

        /* Chain fixups (mirroring the binary's cmp/branch sequence). */
        if (child == (DWORD *)node[5])   /* the current head: advance it */
        {
            node[5] = child[1];
        }
        else                             /* fix the predecessor's next-link */
        {
            *(DWORD *)(child[0] + 4) = child[1];
        }

        if (child == (DWORD *)node[6])   /* the current child: current = predecessor */
        {
            node[6] = child[0];
        }
        else                             /* fix the next sibling's predecessor link */
        {
            *((DWORD *)child[1]) = child[0];
        }

        child[0] = 0;
        child[1] = 0;
        node[7]--;

        /* Tear down the child's attribute chain.  The original also frees
           the child's attribute nodes (nullsub_150 + j_XmlHeapFree_5); the
           frees are skipped (pool-carved; the chain is always empty in this
           build).  The child's [8..10] are nulled here and again below. */
        XmlAttrChainTeardown(child, buffer);

        child[9] = 0;
        child[8] = 0;
        child[10] = 0;

        /* Recurse via the destructive destructor (the re-entry the binary makes). */
        XmlChildChainFree(&child[5]);

        if (buffer != 0)
            buffer[3]--;

        child = (DWORD *)node[5];
    }
}


// sub_17E70D0 (0x17E70D0 - 0x17E7103): tear down the tree stored in a file
// block.  [NOT byte-identical] placement-dependent.  Called with the block's
// [0] node and [1] pool buffer.  Tears down, in order: the node's child chain
// (XmlTeardownChildChain), the node's attribute chain
// (XmlAttrChainTeardown + XmlAttrChainFree), and the node's child chain via
// the recursive destructor (XmlChildChainFree), then decrements the pool
// counter.  The node's individual node frees in the original
// (sub_17E73D0's XmlHeapFree on each child) are skipped: the nodes are
// pool-carved and die with the pool chunk.
static int XmlBlockTeardown(DWORD *node, DWORD *buffer)
{
    if (node == 0)
        return 0;   /* the binary leaves eax undefined here; 0 is a sane stand-in */

    XmlTeardownChildChain(node, buffer);
    XmlAttrChainTeardown(node, buffer);
    XmlAttrChainFree(&node[8]);
    XmlChildChainFree(&node[5]);
    if (buffer != 0)
        buffer[3]--;
    return 0;
}


// sub_17E6620 (0x17E6620 - 0x17E66A8): fresh 8-byte {0, 4096-byte buffer} file block
extern DWORD *InitXmlFileBlock(DWORD *block)
{
    *block = 0;
    DWORD *buf = (DWORD *)XmlHeapAlloc(4096);
    if (buf != 0)
    {
        buf[0] = 4096;      // capacity
        buf[1] = 0;         // length
        buf[2] = -1;
        buf[3] = 0;
        buf[4] = 0;
        buf[5] = 0;
        buf[6] = 0;
    }
    block[1] = (DWORD)buf;
    return block;
}


// sub_17E4930 (0x17E4930 - 0x17E497B): reset a file block's string buffer --
// free every chunk pointer in the chunk array (buf[4] / buf[6]), free the
// array itself, then restore the fresh { capacity, 0, -1, 0, 0, 0, 0 } layout
// (the shape InitXmlFileBlock installs).
// [NOT byte-identical] placement-dependent (the relative XmlHeapFree calls).
extern void XmlBufferReset(DWORD *buffer)
{
    unsigned int chunks = buffer[6];
    for (unsigned int i = 0; i < chunks; ++i)
        XmlHeapFree((void *)((DWORD *)buffer[4])[i]);
    XmlHeapFree((void *)buffer[4]);
    buffer[4] = 0;
    buffer[5] = 0;
    buffer[6] = 0;
    buffer[1] = 0;
    buffer[3] = 0;
    buffer[2] = 0xFFFFFFFFu;
}


// sub_17E68F0 (0x17E68F0 - 0x17E6939): close the 8-byte file block
// [NOT byte-identical] placement-dependent (relative calls to XmlBlockTeardown,
// XmlBufferReset and XmlHeapFree).
extern void CloseXmlFileBlock(DWORD *block)
{
    // sub_17E70D0(*block, block[1]): tear down the tree in the block (a node
    // is stored in block[0] when the stream entered an element).
    XmlBlockTeardown((DWORD *)block[0], (DWORD *)block[1]);
    DWORD *buf = (DWORD *)block[1];
    if (buf != 0)
    {
        // sub_17E4930(buf): reset the buffer (free the chunk array -- empty in
        // this build, so the loop never runs -- and restore the fresh layout).
        XmlBufferReset(buf);
        XmlHeapFree((void *)buf[4]);    // the inner payload (already 0)
        buf[4] = 0;
        buf[5] = 0;
        buf[6] = 0;
        XmlHeapFree((void *)buf);
    }
}


// =============================================================
//  The LHXML CXMLParser / CXMLDocumentParser front end: the 28-byte
//  element-record vector teardown, the parser vftables, the string manager and
//  its hooks, the entry parse driver, and the file-block adopt that splices the
//  serialized tree into the caller's block.
// =============================================================


//  VecFree28A  (sub_17E0340) -- per-TU file-local copy (gamemain_filesys.cpp
//  owns the primary copy): free each record's F3AString heap buffer (cap >= 16)
//  and reset the SSO layout over [begin, end).  Needed here by the parser's
//  28-byte element-record vector block (VecBlockFree28A).
static void VecFree28A(void *begin, void *end)
{
    char *r = (char *)begin;
    while (r != (char *)end)
    {
        F3AString *rec = (F3AString *)r;
        if (rec->cap >= 16)
            LHFree((void *)rec->u.ptr);
        rec->cap = 15;
        rec->len = 0;
        rec->u.buf[0] = 0;
        r += 28;
    }
}


//  VecBlockFree28A  (sub_17E1260 - 0x17E12AD) -- per-TU file-local copy: the
//  28-byte record vector block teardown -- VecFree28A the [data, end) record
//  range, free the record buffer, zero the +0x0C / +0x10 / +0x14 data / end /
//  capacity-end slots and free the self-ref cell (+0x00).  thiscall in the
//  original (the vector block in ECX); declared object-first.  [NOT
//  byte-identical] placement-dependent (the VecFree28A / LHFree calls).
static void VecBlockFree28A(DWORD *vec)
{
    if (vec[3] != 0)
    {
        VecFree28A((void *)vec[3], (void *)vec[4]);
        LHFree((void *)vec[3]);
    }
    void *cell = (void *)vec[0];
    vec[3] = 0;
    vec[4] = 0;
    vec[5] = 0;
    LHFree(cell);
}


// 0x1BC5B80: LHXML::CXMLParser's vftable.  Its three slots are the bare-`ret`
// nullsubs sub_17E5880 / sub_17E5890 / sub_17E58A0; they are never dispatched
// in this build (the parser's vftable is replaced by the CXMLDocumentParser one
// before any parse), so the array is a placeholder.
static void *g_CXMLParserVtable[3] = { 0, 0, 0 };

// 0x1BC5C54: LHXML::CXMLDocumentParser's vftable (sub_17E64A0 / sub_17E6500 /
// sub_17E6510).  Same reasoning: a placeholder.
static void *g_CXMLDocumentParserVtable[3] = { 0, 0, 0 };

// 0x1D94C94: the LHXML memory-manager vftable handed to the string-manager
// ctor by XmlParserInitManager: { LHAlloc (0x1A035C0), sub_1A03580, LHFree
// (0x1A032C0), sub_17E4E80 (the stderr report handler) }.  Slots 1 / 3 are not
// implemented here, so they stay 0.
static void *g_LHXMLManagerVtable[4] = { (void *)LHAlloc, 0, (void *)LHFree, 0 };


// sub_17E4560 (0x17E4560 - 0x17E4573): intern `src` into the given handle slot
// and return the slot.  A thiscall + `retn 4` in the original (the handle in
// ECX, the string on the stack).  [NOT byte-identical] placement-dependent
// (the relative call to InternXmlString).
extern void *XmlSetCurrentName(DWORD *outHandle, const char *src)
{
    InternXmlString(outHandle, src);
    return outHandle;
}


// sub_17E4EB0 / sub_17E4EC0 (0x17E4EC0 - 0x17E4EC9 / 0x17E4ED0 - 0x17E4ED9):
// the manager's two +0x10 flag setters -- the parser's cdata / quote-mode byte
// (CXMLParserCtor clears it, and the pair is installed by XmlParserInitManager).
static void *XmlManagerSetFlagTrue(void *obj)
{
    ((BYTE *)obj)[16] = 1;
    return obj;
}

static void *XmlManagerSetFlagFalse(void *obj)
{
    ((BYTE *)obj)[16] = 0;
    return obj;
}


// sub_17E4F40 (0x17E4F40 - 0x17E4F70) -- the LHXML "is this text all
// whitespace?" predicate the element-insert hook uses to collapse a
// whitespace-only text node: returns 1 when every byte of [text, text + len)
// is a space / newline / carriage-return / tab (or len <= 0), else 0.  The
// original takes the length as a signed int (the `test / jle` empty check and
// the `cmp / jl` bound are both signed).  [NOT byte-identical]
// placement-dependent (the loop is a plain C for here).
static char XmlTextAllSpace(char *text, int len)
{
    int i;
    if (len <= 0)
        return 1;
    for (i = 0; i < len; i++)
    {
        char c = text[i];
        if (c != ' ' && c != '\n' && c != '\r' && c != '\t')
            return 0;
    }
    return 1;
}


// sub_17DD910 (0x17DD910 - 0x17DD94E) -- the 28-byte record vector's
// bounds-checked element accessor (the at[] twin of the Vec*28A family):
// returns &vec[index] (= vec[3] + 28 * index), firing F3InvalidParam (the CRT's
// __invalid_parameter_noinfo) when index >= (vec[4] - vec[3]) / 28.  thiscall
// in the original (the vector in ECX, the index on the stack, `retn 4`);
// declared object-first here.  [NOT byte-identical] placement-dependent (the
// relative E8 call to F3InvalidParam + the signed /28 magic).
static DWORD *VecAt28A(DWORD *vec, unsigned int index)
{
    unsigned int count = (vec[4] - vec[3]) / 28;
    if (index >= count)
        F3InvalidParam();
    return (DWORD *)(vec[3] + 28 * index);
}


// sub_17E52F0 (0x17E52F0 - 0x17E5366) -- the manager's element-insert hook:
// append the pending text run to the current (last) 28-byte record of the
// manager's +0x1C text vector.  cdecl (manager, Source, SourceSize): resolves
// the current element name (manager+0x0C) and, when it is non-empty, is a
// no-op that returns the name's length.  Otherwise (an anonymous / root text
// node) with a non-null Source it appends the text to the vector's back record
// -- collapsing an all-whitespace run to a single " " unless the manager's
// +0x10 cdata / quote flag is set -- and returns the appended string.  The
// back record is reached through VecAt28A (bounds-checked, so an empty vector
// fires F3InvalidParam) and the text is appended through F3AStringAppend.
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// ResolveXmlString / XmlTextAllSpace / VecAt28A / F3AStringAppend + the inline
// strlen).
static DWORD *XmlManagerInsertElement(char *manager, char *Source, unsigned int SourceSize)
{
    const char *name = ResolveXmlString((DWORD *)(manager + 12));
    unsigned int nameLen = (unsigned int)strlen(name);
    if (nameLen != 0 || Source == 0)
        return (DWORD *)nameLen;
    {
        const char *src;
        unsigned int len;
        if (XmlTextAllSpace(Source, (int)SourceSize) && ((BYTE *)manager)[16] == 0)
        {
            src = " ";
            len = 1;
        }
        else
        {
            src = Source;
            len = SourceSize;
        }
        DWORD *vec = (DWORD *)(manager + 28);
        unsigned int count = (vec[4] - vec[3]) / 28;
        F3AString *rec = (F3AString *)VecAt28A(vec, count - 1);
        return (DWORD *)F3AStringAppend(rec, src, len);
    }
}


// sub_17E53E0 (0x17E53E0 - 0x17E54D0) -- the manager's element-pop hook, the
// counterpart of XmlManagerPushElement: deliver the completed text record to the
// owner object, pop it off the +0x1C record vector and settle the enclosing
// element's name.  The manager's parse state handlers (sub_17F37E0 / sub_17F4B90
// / sub_17F4C90 / XmlParseChunkFeed) call the installed +0x34 hook as a plain cdecl
// with FOUR arguments -- (obj = manager->[0x90], the manager's +0x128 cursor,
// another bound / in-out pointer and &manager->[0x198]) -- and only the first two
// are read here: the third and fourth show up solely as the two dead stack args
// at the VecFree28A call site (the same pattern as VecBlockFree28A in
// gamemain_filesys.cpp), so they are dropped.  arg_0 carries the layout the rest
// of this hook family already addresses -- a +0x00 vtable, the +0x0C element-name
// handle, the +0x10 cdata / quote flag and the +0x1C 28-byte element-record
// vector (+0x28 data / +0x2C end) -- i.e. the block CXMLParserCtor builds.
//
// Body: reach the vector's back record through VecAt28A (the original inlines
// the same bounds check, so an empty vector fires __invalid_parameter_noinfo)
// and dispatch the object's vt[2] (+0x08) thiscall with the record's text
// pointer -- the +0x04 SSO buffer while cap < 16, the +0x04 heap pointer
// otherwise -- and its +0x14 length.  When the vector is non-empty, VecFree28A
// resets the popped record over [end - 28, end) and the vector's +0x2C end
// shrinks by one record.  Then: when the current element name (obj+0x0C)
// resolves non-empty, re-intern the cursor string and reset the name through
// XmlSetCurrentName ("") when the handle that produces is the one the name
// already holds; an empty current name instead dispatches the object's vt[1]
// (+0x04) thiscall with the cursor.  The hook has no explicit return -- the
// original just falls out of the last dispatched call (no caller reads it).
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// ResolveXmlString / VecAt28A / VecFree28A / InternXmlString / XmlSetCurrentName
// + the inlined strlen).
static int XmlManagerPopElement(char *manager, char *Source, char *Bound, char *OutPos)
{
    DWORD *vec = (DWORD *)(manager + 28);
    unsigned int count = (unsigned int)((vec[4] - vec[3]) / 28);
    typedef int (__thiscall *XmlPopTextFn)(void *, const char *, unsigned int);
    typedef int (__thiscall *XmlPopNameFn)(void *, char *);
    (void)Bound;
    (void)OutPos;
    {
        F3AString *rec = (F3AString *)VecAt28A(vec, count - 1);
        const char *text = (rec->cap >= 16) ? (const char *)rec->u.ptr : (const char *)rec->u.buf;
        ((XmlPopTextFn)F3_VT(manager)[2])(manager, text, rec->len);
    }
    if (count != 0)
    {
        VecFree28A((void *)(vec[4] - 28), (void *)vec[4]);   // the two dead args dropped
        vec[4] -= 28;
    }
    {
        DWORD *name = (DWORD *)(manager + 12);
        if (strlen(ResolveXmlString(name)) != 0)
        {
            DWORD handle;                     // the original keeps this in the arg_0 slot
            InternXmlString(&handle, Source);
            if (name[0] == handle)
                XmlSetCurrentName(name, "");
            return 0;
        }
        return ((XmlPopNameFn)F3_VT(manager)[1])(manager, Source);
    }
}


//  VecPush28A  (sub_17E2110) -- the 28-byte record vector's push_back.  The
//  primary definition is gamemain_filesys.cpp's per-module helper, now with
//  external linkage; this module declares it extern (shared rather than
//  duplicated like the VecFree28A / VecAt28A copies above) so
//  XmlManagerPushElement can push the fresh empty element record it opens each
//  element with.  The grow / fast paths and the VecGrow28A / AStringAssignRange
//  deps stay file-local in gamemain_filesys.cpp.
extern unsigned int VecPush28A(DWORD *vec, F3AString *rec);


// sub_17E54D0 (0x17E54D0 - 0x17E5552) -- the manager's element-push hook, the
// open-side counterpart of XmlManagerPopElement: start a new element by pushing
// a fresh empty 28-byte record onto the object's +0x1C element-record vector,
// then -- when the current element name (obj+0x0C) resolves empty (an anonymous
// / root element) -- dispatch the object's vt[0].  The manager's parse state
// handlers (sub_17F37E0 / sub_17F4B90 / sub_17F4C90 / XmlParseChunkFeed) call the
// installed +0x38 hook as a plain cdecl with THREE args -- (obj, the manager's
// +0x128 cursor, an out position) -- and the last two are forwarded straight to
// vt[0].  arg_0 carries the layout the rest of this hook family already
// addresses -- a +0x00 vtable, the +0x0C element-name handle, the +0x10 cdata /
// quote flag and the +0x1C 28-byte element-record vector (+0x28 data / +0x2C
// end) -- i.e. the block CXMLParserCtor builds.
//
// Body: reset a stack F3AString to the empty SSO layout (the original inlines
// the default ctor: cap 15 / len 0 / buf[0] 0, d0 untouched) and assign the
// empty string, then VecPush28A the record onto the vector -- the vector starts
// empty, so this grows the record buffer through VecGrow28A.  The record's
// scope-exit dtor idiom (if cap >= 16, LHFree the heap buffer) is a no-op here
// (the record is SSO).  Then resolve the current element name through
// ResolveXmlString: when it is non-empty the original's inlined strlen leaves
// the length in eax and the non-zero path tail-jumps the epilogue returning it;
// an empty name instead dispatches vt[0] (obj, cursor, outpos) and returns its
// result.
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// F3AStringAssign / VecPush28A / LHFree / ResolveXmlString + the inlined
// strlen).
static int XmlManagerPushElement(char *manager, char *arg2, char *arg3)
{
    typedef int (__thiscall *XmlPushNextFn)(void *, char *, char *);
    F3AString rec;
    unsigned int nameLen;

    rec.cap = 15;                       // the inlined default SSO ctor
    rec.len = 0;                        //   (F3AStringReset: cap 15 / len 0 /
    rec.u.buf[0] = 0;                   //    buf[0] 0, d0 untouched)
    F3AStringAssign(&rec, "", 0);
    VecPush28A((DWORD *)(manager + 28), &rec);
    F3AStringFree(&rec);                // the scope-exit dtor idiom (no-op: SSO)

    nameLen = (unsigned int)strlen(ResolveXmlString((DWORD *)(manager + 12)));
    if (nameLen != 0)
        return (int)nameLen;
    return ((XmlPushNextFn)F3_VT(manager)[0])(manager, arg2, arg3);
}


// sub_17F32A0 (0x17F32B0 - 0x17F32CC): publish the parser as the manager's
// owner.  The manager's +0x00 / +0x04 pair is { owner, owner-list }; the second
// word is only seeded when it still aliases the first (i.e. on first use).
static void *XmlManagerSetOwner(void *manager, void *owner)
{
    DWORD *pair = (DWORD *)manager;
    if (pair[1] == pair[0])
    {
        pair[0] = (DWORD)owner;
        pair[1] = (DWORD)owner;
    }
    else
    {
        pair[0] = (DWORD)owner;
    }
    return manager;
}


// sub_17F32F0 (0x17F3300 - 0x17F3313): install the manager's element pop /
// push hooks at +0x34 / +0x38.
static void *XmlManagerSetElementHooks(void *manager, void *popElement, void *pushElement)
{
    ((DWORD *)manager)[13] = (DWORD)popElement;   // +0x34
    ((DWORD *)manager)[14] = (DWORD)pushElement;  // +0x38
    return manager;
}


// sub_17F3330 (0x17F3340 - 0x17F334C): install the manager's element-insert
// hook at +0x3C (the original returns the hook, not the manager).
static void *XmlManagerSetInsertHook(void *manager, void *insertElement)
{
    ((DWORD *)manager)[15] = (DWORD)insertElement;   // +0x3C
    return insertElement;
}


// sub_17F3360 (0x17F3370 - 0x17F3383): install the manager's two flag setters
// at +0x48 (clear) / +0x4C (set).
static void *XmlManagerSetFlagHooks(void *manager, void *clearFlag, void *setFlag)
{
    ((DWORD *)manager)[18] = (DWORD)clearFlag;   // +0x48
    ((DWORD *)manager)[19] = (DWORD)setFlag;     // +0x4C
    return manager;
}


// The manager's release hook -- the third slot of the { alloc, realloc, free }
// triple the manager ctor installs at +0x0C / +0x10 / +0x14 (sub_17FCAC0).
// Every block the manager owns goes back through it.
typedef void (*XmlManagerFreeFn)(void *);


// Release `block` through the manager's +0x14 hook.
static void XmlManagerRelease(void *manager, void *block)
{
    ((XmlManagerFreeFn)((DWORD *)manager)[5])(block);
}


// The free slot ([2] = +0x08) of an allocator triple -- the { alloc, realloc,
// free } block the table sub-object's groups and chains hang off.  `triple` is
// the block's own address: manager+0x0C for the manager itself (the inline
// triple), and for the table sub-object's groups / the two block pairs the
// value stored in the +0x10 / +0x64 / +0x7C / +0x14 slot.
static XmlManagerFreeFn XmlManagerFreeSlot(void *triple)
{
    return (XmlManagerFreeFn)((DWORD *)triple)[2];
}


//  XmlManagerReleaseGroup  -- release one { array, count, allocator-triple }
//  group of the manager's table sub-object: free every element, then the array
//  itself, all through the group's own triple.  One of the five identical loops
//  sub_1_17F5810 opens at +0x00 / +0x84 / +0x14 / +0x28 / +0x3C.
static void XmlManagerReleaseGroup(char *table, unsigned int dataSlot,
                                   unsigned int countSlot, unsigned int hookSlot)
{
    DWORD **items = (DWORD **)*(DWORD **)(table + dataSlot);
    unsigned int count = *(DWORD *)(table + countSlot);
    XmlManagerFreeFn release = XmlManagerFreeSlot((void *)(*(DWORD *)(table + hookSlot)));
    unsigned int i;

    for (i = 0; i < count; ++i)
        release((void *)items[i]);
    release((void *)*(DWORD **)(table + dataSlot));
}


//  XmlManagerReleaseChain -- walk + release one singly-linked chain of the
//  table sub-object through the triple at `hookSlot` (node+0x00 = next).
static void XmlManagerReleaseChain(char *table, unsigned int headSlot, unsigned int hookSlot)
{
    void *node = *(void **)(table + headSlot);

    while (node != 0)
    {
        void *next = *(void **)node;
        XmlManagerFreeSlot((void *)(*(DWORD *)(table + hookSlot)))(node);
        node = next;
    }
}


// sub_1_17F5800 (0x17F5810 - 0x17F59FE, 494 B) -- release the manager's
// interned-string table sub-object (the block published at manager+0x164).
// __usercall in the original: the table in ESI, the "release the two trailing
// strings" flag (manager->[0x1DC] == 0) and the manager's own allocator triple
// (manager+0x0C) on the stack.  Releases the +0x14 / +0x1C node array's
// payloads, then five { array, count, triple } groups, then four chains, then
// (gated) the +0xB8 / +0xA4 trailing strings, and finally the table itself --
// every release through the group's / the manager's triple free slot.
// [NOT byte-identical] placement-dependent (the relative E8 calls to the two
// group / chain helpers below over the original's five inlined loops) + the
// indirect calls through each group's own allocator triple.
static void XmlManagerReleaseStringTable(char *table, int releaseTrailing, char *triple)
{
    //  `triple` is the manager's own +0x0C allocator triple; its free slot is
    //  the +0x14 hook the rest of the manager releases through.
    XmlManagerFreeFn release = XmlManagerFreeSlot(triple);
    DWORD **nodes;
    DWORD **nodeEnd;
    DWORD **cursor;

    // The +0x14 / +0x1C node array: every non-null node whose +0x10 flag is
    // set releases its +0x14 payload through the manager's triple.
    nodes = (DWORD **)*(DWORD **)(table + 0x14);
    nodeEnd = nodes + *(DWORD *)(table + 0x1C);
    for (cursor = nodes; cursor != nodeEnd; ++cursor)
    {
        DWORD *node = *cursor;
        if (node != 0 && node[4] != 0)
            release((void *)node[5]);
    }

    XmlManagerReleaseGroup(table, 0x00, 0x08, 0x10);
    XmlManagerReleaseGroup(table, 0x84, 0x8C, 0x94);
    XmlManagerReleaseGroup(table, 0x14, 0x1C, 0x24);
    XmlManagerReleaseGroup(table, 0x28, 0x30, 0x38);
    XmlManagerReleaseGroup(table, 0x3C, 0x44, 0x4C);

    XmlManagerReleaseChain(table, 0x50, 0x64);
    XmlManagerReleaseChain(table, 0x54, 0x64);
    XmlManagerReleaseChain(table, 0x68, 0x7C);
    XmlManagerReleaseChain(table, 0x6C, 0x7C);

    if (releaseTrailing != 0)
    {
        release(*(void **)(table + 0xB8));
        release(*(void **)(table + 0xA4));
    }
    release(table);
}


// sub_1_17F3200 (0x17F3210 - 0x17F323E, 46 B) -- drain one pending-node chain:
// every node carries its next link at +0x04 and a payload at +0x10, and both go
// back through the manager's +0x14 hook.  A register helper in the original
// (the chain head in EAX, the manager left in the caller's EBX) that re-reads
// the hook on every step.
static void XmlManagerFreePendingChain(void *manager, void *head)
{
    void *node = head;

    while (node != 0)
    {
        void *next = *(void **)((char *)node + 0x04);
        XmlManagerRelease(manager, *(void **)((char *)node + 0x10));
        XmlManagerRelease(manager, node);
        node = next;
    }
}


// sub_1_17F43E0 (0x17F43F0 - 0x17F4428, 56 B) -- release the two chains hung
// off a manager block pair.  The block is { chainA, chainB, ..., allocator
// triple } with the triple pointer at +0x14 and each chain's next link at
// +0x00.  The hook is re-read per element in the original, and a NULL chain
// head never touches it.
static void XmlManagerFreeBlockChains(void *block)
{
    char *cells = (char *)block;
    void *node;

    node = *(void **)(cells + 0x00);
    while (node != 0)
    {
        void *next = *(void **)node;
        XmlManagerFreeSlot((void *)(*(DWORD *)(cells + 0x14)))(node);
        node = next;
    }
    node = *(void **)(cells + 0x04);
    while (node != 0)
    {
        void *next = *(void **)node;
        XmlManagerFreeSlot((void *)(*(DWORD *)(cells + 0x14)))(node);
        node = next;
    }
}


// sub_17FCFA0 (0x17FCFA0 - 0x17FCFE6) -- create the LHXML string manager.
// [remaining stub] sub_17FCAC0 (0x17FCAC0 - 0x17FCCD1, 529 B) is the 496-byte
// manager ctor: it installs the { alloc, realloc, free } triple (the plain
// malloc / realloc / free triple, since no allocator is passed here) and builds
// the interned-string hash table, and sub_17F7140 (580 B) fills in the tables.
// Both are the LHXML core and out of scope here, so the block is allocated and
// zeroed instead: the manager exists (the hook slots XmlParserInitManager
// writes are writable), its +0xEC "ready" byte stays 0 so the original's
// sub_17F7140 re-init / re-destroy path is skipped exactly as it is for a
// manager whose table build failed, and XmlParseManagerDestroy releases it.
// The one part the ctor does here too is the triple install -- XmlParse-
// ManagerDestroy releases every block through the +0x14 free slot.
static void *XmlParseManagerCreate(void *owner, void *memoryHooks, void *parent)
{
    (void)owner; (void)parent;
    char *manager = (char *)XmlHeapAlloc(0x1F0);

    if (manager != 0)
    {
        DWORD *hooks = (DWORD *)memoryHooks;
        memset(manager, 0, 0x1F0);
        if (hooks != 0)
        {
            ((DWORD *)(manager + 0x0C))[0] = hooks[0];   // alloc
            ((DWORD *)(manager + 0x10))[0] = hooks[1];   // realloc
            ((DWORD *)(manager + 0x14))[0] = hooks[2];   // free
            // The two block pairs the destroy walks (+0x1A0 / +0x1B8) reach the
            // same triple through the +0x1B4 / +0x1CCh back-pointers the ctor
            // installs (sub_1_17FCAB0 stores manager+0x0C into both).
            ((DWORD *)(manager + 0x1B4))[0] = (DWORD)(manager + 0x0C);
            ((DWORD *)(manager + 0x1CC))[0] = (DWORD)(manager + 0x0C);
        }
    }
    return manager;
}


// sub_17F5EA0 (0x17F5EA0 - 0x17F6008, 360 B) -- destroy the manager.  Drains
// the two pending-node free lists (+0x16C / +0x170, each node { next +0x00,
// payload +0x24, record chain +0x2C } whose records are { next +0x04, payload
// +0x10 }) and the two pending-record free lists (+0x12C / +0x130, next at
// +0x08), releases the +0x178 / +0x174 pending chains and the +0x1A0 / +0x1B8
// block pairs, releases the +0x164 string table (gated on the +0x1E8 flag /
// the +0x1DC "keep" flag), then the manager's own six buffers (+0x188 / +0x1D0
// / +0x08 / +0x2C / +0x18C / +0xF0), the +0xFC release delegate over the
// +0xF4 block and finally the manager block itself.  Every release goes
// through the +0x14 hook.
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// XmlManagerFreePendingChain / XmlManagerFreeBlockChains /
// XmlManagerReleaseStringTable over the original's inlined loops) + the 6-byte
// `jz` null guard at the top.
static void XmlParseManagerDestroy(void *manager)
{
    char *mgr = (char *)manager;
    void *node;
    void (*releaseFn)(void *);

    if (mgr == 0)
        return;

    // The +0x16C / +0x170 pending-node free lists.  +0x170 is the overflow
    // list and is cleared before it is drained; when the +0x16C chain runs out
    // it is picked up the same way.
    node = *(void **)(mgr + 0x16C);
    for (;;)
    {
        void *next;

        if (node == 0)
        {
            node = *(void **)(mgr + 0x170);
            if (node == 0)
                break;
            *(DWORD *)(mgr + 0x170) = 0;
        }
        next = *(void **)node;
        XmlManagerRelease(mgr, *(void **)((char *)node + 0x24));
        for (;;)   // the node's +0x2C record chain
        {
            void *record = *(void **)((char *)node + 0x2C);
            void *nextRecord;

            if (record == 0)
                break;
            nextRecord = *(void **)((char *)record + 0x04);
            XmlManagerRelease(mgr, *(void **)((char *)record + 0x10));
            XmlManagerRelease(mgr, record);
            record = nextRecord;
        }
        XmlManagerRelease(mgr, node);
        node = next;
    }

    // The +0x12C / +0x130 pending-record free lists (+0x08 = next).
    node = *(void **)(mgr + 0x12C);
    for (;;)
    {
        void *next;

        if (node == 0)
        {
            node = *(void **)(mgr + 0x130);
            if (node == 0)
                break;
            *(DWORD *)(mgr + 0x130) = 0;
        }
        next = *(void **)((char *)node + 0x08);
        XmlManagerRelease(mgr, node);
        node = next;
    }

    XmlManagerFreePendingChain(mgr, *(void **)(mgr + 0x178));
    XmlManagerFreePendingChain(mgr, *(void **)(mgr + 0x174));
    XmlManagerFreeBlockChains(mgr + 0x1A0);
    XmlManagerFreeBlockChains(mgr + 0x1B8);

    if (((BYTE *)mgr)[0x1E8] == 0 && *(DWORD *)(mgr + 0x164) != 0)
        XmlManagerReleaseStringTable((char *)*(DWORD *)(mgr + 0x164),
                                     *(DWORD *)(mgr + 0x1DC) == 0,
                                     mgr + 0x0C);

    XmlManagerRelease(mgr, *(void **)(mgr + 0x188));
    XmlManagerRelease(mgr, *(void **)(mgr + 0x1D0));
    XmlManagerRelease(mgr, *(void **)(mgr + 0x008));
    XmlManagerRelease(mgr, *(void **)(mgr + 0x02C));
    XmlManagerRelease(mgr, *(void **)(mgr + 0x18C));
    XmlManagerRelease(mgr, *(void **)(mgr + 0x0F0));

    releaseFn = (void (*)(void *))*(DWORD *)((char *)mgr + 0x0FC);
    if (releaseFn != 0)
        releaseFn(*(void **)((char *)mgr + 0x0F4));

    XmlManagerRelease(mgr, mgr);
}


// sub_17E5560 (0x17E5560 - 0x17E55B4) -- create the parser's string manager and
// register its five hooks.  thiscall in the original (the parser in ECX);
// [NOT byte-identical] placement-dependent (the relative calls to
// XmlParseManagerCreate / the hook installers).
extern void XmlParserInitManager(F3XmlParser *parser)
{
    void *manager = XmlParseManagerCreate(0, (void *)g_LHXMLManagerVtable, 0);
    parser->manager = manager;
    XmlManagerSetOwner(manager, parser);
    XmlManagerSetElementHooks(manager, (void *)XmlManagerPopElement, (void *)XmlManagerPushElement);
    XmlManagerSetInsertHook(manager, (void *)XmlManagerInsertElement);
    XmlManagerSetFlagHooks(manager, (void *)XmlManagerSetFlagFalse, (void *)XmlManagerSetFlagTrue);
}


// 0x1D94E68: the Expat error-code -> message table the LHXML manager reports
// through.  38 entries; index 0 is unused (NULL) and codes outside 1..37 have no
// message, which is what sub_17F38E0 tests for.
static const char *g_xmlErrorTexts[38] =
{
    0,                                                 //  0: (unused)
    "out of memory",                                   //  1 (0x1BC61BC)
    "syntax error",                                    //  2 (0x1BC61AC)
    "no element found",                                //  3 (0x1BC6198)
    "not well-formed (invalid token)",                 //  4 (0x1BC6178)
    "unclosed token",                                  //  5 (0x1BC6168)
    "partial character",                               //  6 (0x1BC6154)
    "mismatched tag",                                  //  7 (0x1BC6144)
    "duplicate attribute",                             //  8 (0x1BC6130)
    "junk after document element",                     //  9 (0x1BC6114)
    "illegal parameter entity reference",              // 10 (0x1BC60F0)
    "undefined entity",                                // 11 (0x1BC60DC)
    "recursive entity reference",                      // 12 (0x1BC60C0)
    "asynchronous entity",                             // 13 (0x1BC60AC)
    "reference to invalid character number",           // 14 (0x1BC6084)
    "reference to binary entity",                      // 15 (0x1BC6068)
    "reference to external entity in attribute",       // 16 (0x1BC603C)
    "xml declaration not at start of external entity", // 17 (0x1BC600C)
    "unknown encoding",                                // 18 (0x1BC5FF8)
    "encoding specified in XML declaration is incorrect", // 19 (0x1BC5FC4)
    "unclosed CDATA section",                          // 20 (0x1BC5FAC)
    "error in processing external entity reference",   // 21 (0x1BC5F7C)
    "document is not standalone",                      // 22 (0x1BC5F60)
    "unexpected parser state - please send a bug report", // 23 (0x1BC5F2C)
    "entity declared in parameter entity",             // 24 (0x1BC5F08)
    "requested feature requires XML_DTD support in Expat", // 25 (0x1BC5ED4)
    "cannot change setting once parsing has begun",    // 26 (0x1BC5EA4)
    "unbound prefix",                                  // 27 (0x1BC5E94)
    "must not undeclare prefix",                       // 28 (0x1BC5E78)
    "incomplete markup in parameter entity",           // 29 (0x1BC5E50)
    "XML declaration not well-formed",                 // 30 (0x1BC5E30)
    "text declaration not well-formed",                // 31 (0x1BC5DE8)
    "illegal character(s) in public id",               // 32 (0x1BC5DD4)
    "parser suspended",                                // 33 (0x1BC5DBC)
    "parser not suspended",                            // 34 (0x1BC5DAC)
    "parsing aborted",                                 // 35 (0x1BC5D98)
    "parsing finished",                                // 36 (0x1BC5D6C)
    "cannot suspend in external parameter entity"      // 37 (0x1BC5D58)
};


// sub_17F38D0 (0x17F38E0 - 0x17F38F8): the Expat message for an error code.
// cdecl: the code in arg_0; codes outside 1..37 have no entry and give NULL.
static const char *XmlErrorText(int code)
{
    if (code <= 0 || (unsigned int)code >= 38)
        return 0;
    return g_xmlErrorTexts[code];
}


// sub_17F3750 (0x17F3760 - 0x17F376B): the manager's last error code --
// `[manager+0x11C]`, the slot every parse-state handler writes (XmlParseChunkFeed
// stores 36 / 33 for the suspended / finished states, the token handlers store the
// Expat code).  cdecl: the manager in arg_0.
static int XmlManagerErrorCode(char *manager)
{
    return *(int *)(manager + 284);   // +0x11C
}


// sub_17F3760 (0x17F3770 - 0x17F378A): the manager's absolute byte offset for the
// current parse position.  cdecl: the manager in arg_0.  The +0x120 line base is
// the accumulated offset of every line already consumed (0 before the first line,
// which reports -1); the live offset is `base + [manager+0x24] - [manager+0x28]`,
// the two word pair the buffer / cursor bookkeeping keeps.
static int XmlManagerParseOffset(char *manager)
{
    int base = *(int *)(manager + 288);   // +0x120
    if (base == 0)
        return -1;
    return *(int *)(manager + 36)         // +0x24
         - *(int *)(manager + 40)         // +0x28
         + base;
}


// sub_17F37D0 (0x17F37E0 - 0x17F3827): the manager's 1-based line number.  cdecl:
// the manager in arg_0.  When the +0x120 line base is set and has caught up with
// the +0x128 reported cursor, it asks the +0x90 owner object's vt[13] (+0x34) to
// recount the lines consumed between the two -- (obj, cursor, lineBase,
// &manager->[0x198]) -- and then publishes the line base as the new cursor.  The
// owner writes the line count into the +0x198 slot; the return value is that count
// plus one.  The manager this build creates is a zeroed block, so the +0x120 gate
// fails, the recount is skipped and the count stays 0 -> 1.
static int XmlManagerLineNumber(char *manager)
{
    typedef void (__thiscall *XmlLineNumberFn)(void *, int, int, int *);
    DWORD *lineBase = (DWORD *)(manager + 288);   // +0x120
    DWORD *reported = (DWORD *)(manager + 296);   // +0x128
    int   *lineSlot = (int *)(manager + 408);     // +0x198

    if (*lineBase != 0 && *lineBase >= *reported)
    {
        void *obj = *(void **)(manager + 144);    // +0x90
        ((XmlLineNumberFn)F3_VT(obj)[13])(obj, (int)*reported, (int)*lineBase, lineSlot);
    }
    *reported = *lineBase;
    return *lineSlot + 1;
}


//  XmlReportError  (sub_17E5030, 0x17E5040 - 0x17E50F0)  -- the parser error
//  report.  cdecl (varargs): the parser in arg_0 and the message format on the
//  stack.  Formats `format` into the same 0x1E2C750 report-builder scratch buffer
//  XmlReportFormat owns (growing it through LHFree / LHAlloc, the one-shot atexit
//  registration included), then hands that text to XmlReportFormat as
//  "%s line_number(%d) %s\n" together with the current element name
//  (ResolveXmlString(parser->name)) and XmlManagerLineNumber, and bumps the
//  parser's +0x14 error counter.  Note the original passes its own scratch buffer
//  as the third argument of the nested XmlReportFormat call -- so the nested
//  format reads (and the outer one may reallocate) the very buffer it writes
//  into; that aliasing is part of the original's behavior and is kept here.
//  [NOT byte-identical] placement-dependent (the relative calls to _vscprintf /
//  _vsnprintf_s / LHFree / LHAlloc / atexit / XmlManagerLineNumber /
//  ResolveXmlString / XmlReportFormat) + refs the high-VA 0x1E2C750 globals.
static int XmlReportError(F3XmlParser *parser, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    unsigned int size = (unsigned int)_vscprintf(format, args) + 1u;

    if ((g_xmlReportInitFlag & 1u) == 0)
    {
        g_xmlReportInitFlag |= 1u;
        g_xmlReportBuffer   = 0;
        g_xmlReportCapacity = 0;
        atexit(XmlReportTeardown);
    }
    if (size > g_xmlReportCapacity)
    {
        LHFree((void *)g_xmlReportBuffer);
        g_xmlReportBuffer   = (char *)LHAlloc(size);
        g_xmlReportCapacity = size;
    }

    _vsnprintf_s(g_xmlReportBuffer, size, _TRUNCATE, format, args);
    va_end(args);

    int line   = XmlManagerLineNumber((char *)parser->manager);
    int result = XmlReportFormat("%s line_number(%d) %s\n",
                                 ResolveXmlString(&parser->name), line, g_xmlReportBuffer);
    parser->errors++;
    return result;
}


// 0x1E2C778: the caret-marker scratch buffer -- a fixed 0x1000-byte .data block
// (it runs right up to the 0x1E2D778 scratch CRITICAL_SECTION) that XmlParseChunk
// copies the offending source line into.  The original indexes it with at most
// 4096 characters and then NUL-terminates at that count, so a full 4096-character
// line writes its terminator into the first byte of the following 0x1E2D778
// object; the extra element here keeps that write inside the array.
static char g_xmlCaretLine[4097] = { 0 };


//  XmlParseChunkFeed  (sub_1_17F6050, 0x17F6060 - 0x17F6187)  -- hand one read
//  chunk to the LHXML core.  cdecl: the manager, the chunk, its size and the
//  "last chunk" flag.
//  The state gate is kept: a manager parked in the state-2 (suspended) / state-3
//  (finished) token state answers with the "parsing finished" / "parser suspended"
//  error codes (36 / 33) without touching the data, and any other chunk first
//  stamps state 1 (parsing).
//  [remaining stub] the parse itself: the zero-length / final-chunk path drives the
//  manager's installed step function (+0x118, seeded with 0x17FBF10 by the manager
//  ctor sub_1_17FC7F0) over the manager's +0x18..+0x20 line buffer, and the
//  data-carrying path grows that buffer through sub_17F3560 (the 0x400-granule
//  doubling realloc) before feeding it through sub_17F4B80.  Both need the manager
//  the ctor really builds -- the block XmlParseManagerCreate zeroes has a NULL step
//  pointer and a NULL realloc hook -- so the chunk is dropped here and the caller
//  sees the state-1 "nothing parsed" outcome.
static int XmlParseChunkFeed(char *manager, char *data, unsigned int size, char final)
{
    (void)data;
    (void)size;
    (void)final;

    int state = *(int *)(manager + 480);   // +0x1E0: the token state
    if (state == 2)
    {
        *(int *)(manager + 284) = 36;      // +0x11C = "parsing finished"
        return 0;
    }
    if (state == 3)
    {
        *(int *)(manager + 284) = 33;      // +0x11C = "parser suspended"
        return 0;
    }
    *(int *)(manager + 480) = 1;           // state 1: parsing
    return 0;
}


//  XmlParseChunk  (0x17E51C0 - 0x17E52E1)  -- feed one read chunk to the parser
//  and, when the chunk fails, report the Expat error against the offending source
//  line.  thiscall + `retn 0Ch`: the parser in ECX, the chunk / its size / the
//  "last chunk" flag on the stack.
//  The chunk goes to XmlParseChunkFeed over the manager (parser+0x04).  A non-zero
//  answer is a success and is returned as-is.  On failure (0) the manager's error
//  code is looked up (XmlManagerErrorCode -> XmlErrorText) and reported against the
//  current element name (XmlReportError, which also bumps the parser's +0x14 error
//  counter), and then -- when XmlManagerParseOffset lands inside the chunk -- the
//  caret context is printed:
//    * walk backwards from the failure offset to the preceding line break ('\n' /
//      '\r') or the chunk start, counting the steps, then step over the break so the
//      cursor sits on the first character of the failing line;
//    * copy that line into the 0x1E2C778 scratch buffer (stopping at the next break,
//      a NUL, or 4096 characters), NUL-terminate it and report it;
//    * clamp the column count to 4094, overwrite the line's tabs with spaces up to
//      that column (a tab stays a tab), then stamp '^' at column count - 1 (0 when
//      the count is 0) with its NUL, and report the marker line.
//  The return value is XmlReportFormat's result on the caret path, otherwise the
//  failure offset XmlManagerParseOffset produced (the original returns it in EAX).
//  [NOT byte-identical] placement-dependent (the relative calls to
//  XmlParseChunkFeed / XmlManagerErrorCode / XmlErrorText / XmlReportError /
//  XmlManagerParseOffset / XmlReportFormat) + refs the high-VA 0x1E2C778 buffer.
static unsigned int XmlParseChunk(F3XmlParser *parser, char *data, unsigned int len, char final)
{
    int result = XmlParseChunkFeed((char *)parser->manager, data, len, final);
    if (result != 0)
        return (unsigned int)result;

    XmlReportError(parser, ResolveXmlString(&parser->name),
                   XmlErrorText(XmlManagerErrorCode((char *)parser->manager)));

    result = XmlManagerParseOffset((char *)parser->manager);
    if ((unsigned int)result < len)
    {
        char *cursor = data + result;
        unsigned int column = 0;

        // back up to the line break that opens the failing line
        while (cursor != data)
        {
            char c = *cursor;
            if (c == '\n' || c == '\r')
                break;
            --cursor;
            ++column;
        }
        if (*cursor != 0)
            ++cursor;                              // step over the break

        // copy the failing line into the caret scratch buffer and report it
        unsigned int count = 0;
        char c = *cursor;
        while (c != 0 && c != '\n' && c != '\r' && count < 4096)
        {
            g_xmlCaretLine[count] = c;
            c = *++cursor;
            ++count;
        }
        g_xmlCaretLine[count] = 0;
        XmlReportFormat("%s\n", g_xmlCaretLine);

        // overwrite the leading columns with spaces and stamp the caret
        if (column > 4094)
            column = 4094;
        unsigned int i = 0;
        while (i < column)
        {
            if (g_xmlCaretLine[i] != '\t')
                g_xmlCaretLine[i] = ' ';
            ++i;
        }
        if (i != 0)
            --i;
        g_xmlCaretLine[i]     = '^';
        g_xmlCaretLine[i + 1] = 0;
        result = XmlReportFormat("%s\n", g_xmlCaretLine);
    }

    parser->errors++;
    return (unsigned int)result;
}


//  XmlParseEntrySource  (0x17E56C0 - 0x17E57B7)  -- read a VFS entry into the
//  parser and feed it chunk by chunk.  thiscall + `retn 8`: the parser in ECX,
//  the entry + the chunk size (the stream's flags, 0x8000) on the stack.
//  A NULL entry reports "NULL file pointer. Aborting." and bumps the parser's
//  +0x14 error counter; otherwise the entry's vtable[7] (+0x1C) size is queried
//  and, when non-zero, the entry is read through vtable[3] (+0x0C) in
//  chunkSize-sized pieces -- each piece handed to XmlParseChunk with the
//  "last chunk" flag -- until the size is exhausted or a read fails (the
//  failure path reports "Failed to read from file. Aborting." and bumps the
//  counter).  Both the success and the empty-entry paths destroy the string
//  manager and free the chunk buffer.
//  [NOT byte-identical] placement-dependent (relative calls to XmlReportFormat /
//  XmlSetCurrentName / XmlParserInitManager / XmlHeapAlloc / XmlParseChunk /
//  XmlParseManagerDestroy / XmlHeapFree).
extern void *XmlParseEntrySource(F3XmlParser *parser, void *entry, unsigned int chunkSize)
{
    if (entry == 0)
    {
        XmlReportFormat("NULL file pointer. Aborting.\n");   // 0x1BC5BDC
        parser->errors++;
        return parser;
    }

    XmlSetCurrentName(&parser->name, "Unknown");             // sub_17E4560, 0x1BDFDA4
    XmlParserInitManager(parser);                            // sub_17E5560

    char *buffer = (char *)XmlHeapAlloc(chunkSize);
    // the entry's total size (vtable slot 7, +0x1C)
    unsigned int remaining = ((unsigned int (*)(void *))F3_VT(entry)[7])(entry);
    unsigned int offset = 0;
    char failed = 0;

    // Only a failed read leaves the loop early (the original's `jnz` to the
    // "Failed to read" report); exhausting the size falls out to the success
    // path below, exactly as the original's `test edi,edi / jnz` does.
    while (remaining != 0)
    {
        unsigned int chunk = (remaining < chunkSize) ? remaining : chunkSize;
        // read `chunk` bytes at `offset` into the { buffer, 0 } out pair
        // (the entry's vtable slot 3, +0x0C)
        DWORD out[2];
        out[0] = (DWORD)buffer;
        out[1] = 0;
        if (((int (*)(void *, DWORD *, unsigned int, unsigned int, unsigned int, unsigned int))
                F3_VT(entry)[3])(entry, out, offset, 0, chunk, 0) != 0)
        {
            failed = 1;
            break;
        }
        offset += chunk;
        remaining -= chunk;
        XmlParseChunk(parser, buffer, chunk, remaining == 0 ? 1 : 0);
    }

    if (failed)
    {
        XmlReportFormat("Failed to read from file. Aborting.\n");   // 0x1BC5B8C
        parser->errors++;
        return parser;
    }

    XmlParseManagerDestroy(parser->manager);                 // sub_17F5EA0
    XmlHeapFree(buffer);
    return parser;
}


//  XmlParseFileSource  (0x17E55C0 - 0x17E56B2)  -- open `fileName`, read it into
//  the parser, and feed it chunk by chunk.  thiscall + `retn 8`: the parser in
//  ECX, the file name + the chunk size (ElementCount -- the stream's flags,
//  0x8000) on the stack.  The file-based twin of XmlParseEntrySource: it
//  interms the file name as the current name, fopen("rb")s the file (a NULL
//  handle reports "XML data error, unable to open file %s" and bumps the +0x14
//  error counter), seeks to the end to learn the size (ftell) then back to the
//  start, allocates the chunk buffer and runs XmlParserInitManager, and -- when
//  the file is non-empty -- reads it in chunkSize-sized pieces through fread,
//  each piece handed to XmlParseChunk with the "last chunk" flag, until the
//  size is exhausted (success) or a read fails (reports "Failed to read from
//  file. Aborting." and bumps the counter).  Both the empty-file and the
//  exhausted-read paths close the file, destroy the string manager and free the
//  chunk buffer; the failed-read path returns early (matching the original's
//  leak of the buffer / file handle on that branch).
//  [NOT byte-identical] placement-dependent (relative calls to
//  XmlSetCurrentName / _fopen / _fseek / _ftell / XmlHeapAlloc /
//  XmlParserInitManager / _fread / XmlParseChunk / _fclose /
//  XmlParseManagerDestroy / XmlHeapFree / XmlReportFormat).
static void XmlParseFileSource(F3XmlParser *parser, const char *fileName, unsigned int chunkSize)
{
    XmlSetCurrentName(&parser->name, fileName);              // sub_17E4560

    FILE *file = fopen(fileName, "rb");
    if (file == 0)
    {
        XmlReportFormat("XML data error, unable to open file %s\n", fileName);   // 0x1BC5BB4
        parser->errors++;
        return;
    }

    fseek(file, 0, SEEK_END);
    unsigned int remaining = (unsigned int)ftell(file);
    fseek(file, 0, SEEK_SET);

    char *buffer = (char *)XmlHeapAlloc(chunkSize);
    XmlParserInitManager(parser);                            // sub_17E5560

    if (remaining != 0)
    {
        char failed = 0;
        while (1)
        {
            unsigned int chunk = (remaining < chunkSize) ? remaining : chunkSize;
            if (fread(buffer, 1, chunk, file) != chunk)
            {
                failed = 1;
                break;
            }
            remaining -= chunk;
            XmlParseChunk(parser, buffer, chunk, remaining == 0 ? 1 : 0);
            if (remaining == 0)
                break;                                       // success -> teardown
        }

        if (failed)
        {
            XmlReportFormat("Failed to read from file. Aborting.\n");   // 0x1BC5B8C
            parser->errors++;
            return;
        }
    }

    fclose(file);
    XmlParseManagerDestroy(parser->manager);                 // sub_17F5EA0
    XmlHeapFree(buffer);
}


// sub_17DB2E0 (0x17DB2E0 - 0x17DB2E4): the CXMLWriteStream's serialized-tree
// file block -- `[ecx+0x08]`, the stream's fileBuf slot.  NULL until the
// serializer has produced a tree (XmlSerializeTree populates it).
extern DWORD *GetXmlWriteStreamBlock(F3XmlStream *obj)
{
    return obj->fileBuf;
}


// sub_17E6940 (0x17E6940 - 0x17E699A): adopt the serialized tree held by
// `holder` (the write stream's file block) into the caller's freshly allocated
// 8-byte `block`.  thiscall + `retn 4`: the holder in ECX, the target block on
// the stack.  Tears the target's previous tree + buffer down (XmlBlockTeardown
// then XmlBufferReset + the two frees), moves the holder's node into block[0]
// and its buffer into block[1], and clears the holder so the write stream's dtor
// does not free what the target now owns.
// [NOT byte-identical] placement-dependent (the relative calls to
// XmlBlockTeardown / XmlBufferReset / XmlHeapFree).  The original returns the
// last free's eax; XmlHeapFree is void here, so the teardown result is returned.
extern int XmlFileBlockAdopt(DWORD *holder, DWORD *block)
{
    int result = XmlBlockTeardown((DWORD *)block[0], (DWORD *)block[1]);

    block[0]  = holder[0];
    holder[0] = 0;

    DWORD *buf = (DWORD *)block[1];
    if (buf != 0)
    {
        XmlBufferReset(buf);
        XmlHeapFree((void *)buf[4]);
        buf[4] = 0;
        buf[5] = 0;
        buf[6] = 0;
        XmlHeapFree((void *)buf);
    }

    block[1]  = holder[1];
    holder[1] = 0;
    return result;
}


//  XmlParseEntryBlock  (0x17E69D0 - 0x17E6A42)  -- parse an XML *entry* (the
//  VFS file-entry object ReopenXmlFileBlock hands over) into a freshly
//  allocated 8-byte file block through the LHXML CXMLDocumentParser.
//  thiscall + `retn 8`: the 8-byte file block in ECX, the entry + the stream
//  flags (obj->flags, 0x8000 for the CXMLReadStream ctors) on the stack.
//  Builds the two stack locals -- the 52-byte F3XmlParser (CXMLParserCtor
//  sub_17E5370 installs the 0x1BC5B80 LHXML::CXMLParser vftable and interns the
//  two empty-string name slots, then the vftable is overridden with 0x1BC5C54 =
//  LHXML::CXMLDocumentParser's) and the 24-byte CXMLWriteStream (sub_17DB800)
//  -- runs the parse driver XmlParseEntrySource (sub_17E56C0), and then, when
//  the parser recorded no error (parser->errors == 0) and a serialized tree
//  exists (GetXmlWriteStreamBlock, `[ecx+8]`), splices that tree into the target
//  block with XmlFileBlockAdopt (sub_17E6940) and returns 1; otherwise 0.  The
//  write stream and the parser's record vector block are torn down on the way
//  out (CXMLWriteStreamDtor sub_17DB830 / VecBlockFree28A sub_17E1260).
//  [remaining stub] the LHXML parse engine itself -- the string manager's table
//  build (sub_17FCAC0 / sub_17F7140), the chunk-feed core (XmlParseChunkFeed
//  sub_17F6050 behind XmlParseChunk) and the manager teardown (sub_17F5EA0) --
//  produces no tree,
//  so GetXmlWriteStreamBlock stays NULL and this reports no tree (0) for every
//  entry, exactly like OpenXmlFile's stubbed parse: the stream's section search
//  consequently finds nothing (see SearchXmlSection).
extern char XmlParseEntryBlock(void *block, void *entry, DWORD flags)
{
    F3XmlParser parser;      // the 52-byte CXMLDocumentParser (+ its record vector)
    F3XmlStream stream;      // the 24-byte CXMLWriteStream
    char result;

    CXMLParserCtor(&parser);                                    // sub_17E5370
    parser.vftable = (void *)g_CXMLDocumentParserVtable;        // 0x1BC5C54

    CXMLWriteStreamCtor(&stream);                               // sub_17DB800
    XmlParseEntrySource(&parser, entry, flags);                 // sub_17E56C0

    if (parser.errors != 0 || GetXmlWriteStreamBlock(&stream) == 0)
        result = 0;
    else
    {
        XmlFileBlockAdopt((DWORD *)stream.fileBuf, (DWORD *)block);   // sub_17E6940
        result = 1;
    }

    CXMLWriteStreamDtor(&stream);                               // sub_17DB830
    VecBlockFree28A(parser.records);                            // sub_17E1260
    return result;
}


//  XmlParseFileBlock  (0x17E6AD0 - 0x17E6B42)  -- parse an XML *file* (the path
//  handed to OpenXmlFile) into the freshly allocated 8-byte file block through
//  the LHXML CXMLDocumentParser.  thiscall + `retn 8`: the 8-byte file block in
//  ECX, the file name + the chunk size (obj->flags, 0x8000) on the stack.
//  Structurally identical to XmlParseEntryBlock (sub_17E69D0) -- it builds the
//  same 52-byte F3XmlParser (CXMLParserCtor sub_17E5370, then the vftable is
//  overridden with 0x1BC5C54 = LHXML::CXMLDocumentParser's) and the 24-byte
//  CXMLWriteStream (sub_17DB800), but runs the file parse driver XmlParseFileSource
//  (sub_17E55C0) instead of the entry one -- and then, when the parser recorded
//  no error (parser->errors == 0) and a serialized tree exists
//  (GetXmlWriteStreamBlock, `[ecx+8]`), splices that tree into the target block
//  with XmlFileBlockAdopt (sub_17E6940) and returns 1; otherwise 0.  The write
//  stream and the parser's record vector block are torn down on the way out
//  (CXMLWriteStreamDtor sub_17DB830 / VecBlockFree28A sub_17E1260).
//  [remaining stub] the LHXML parse engine itself is out of scope (see
//  XmlParseEntryBlock), so GetXmlWriteStreamBlock stays NULL and this reports no
//  tree (0); the section search consequently finds nothing.
//  [NOT byte-identical] placement-dependent (relative calls to CXMLParserCtor /
//  CXMLWriteStreamCtor / XmlParseFileSource / GetXmlWriteStreamBlock /
//  XmlFileBlockAdopt / CXMLWriteStreamDtor / VecBlockFree28A) + the 0x1BC5C54
//  vftable global ref.
extern char XmlParseFileBlock(void *block, const char *fileName, DWORD chunkSize)
{
    F3XmlParser parser;      // the 52-byte CXMLDocumentParser (+ its record vector)
    F3XmlStream stream;      // the 24-byte CXMLWriteStream
    char result;

    CXMLParserCtor(&parser);                                    // sub_17E5370
    parser.vftable = (void *)g_CXMLDocumentParserVtable;        // 0x1BC5C54

    CXMLWriteStreamCtor(&stream);                               // sub_17DB800
    XmlParseFileSource(&parser, fileName, chunkSize);           // sub_17E55C0

    if (parser.errors != 0 || GetXmlWriteStreamBlock(&stream) == 0)
        result = 0;
    else
    {
        XmlFileBlockAdopt((DWORD *)stream.fileBuf, (DWORD *)block);   // sub_17E6940
        result = 1;
    }

    CXMLWriteStreamDtor(&stream);                               // sub_17DB830
    VecBlockFree28A(parser.records);                            // sub_17E1260
    return result;
}


// sub_17E5370 (0x17E5370 - 0x17E53D7): the LHXML::CXMLParser ctor (thiscall).
// Installs the 0x1BC5B80 vftable, interns the empty string (byte_1BCE523) into
// both name handles, clears the +0x10 cdata flag / +0x14 error counter / +0x18
// spare word, and allocates the 4-byte self-ref cell that heads the +0x1C
// record vector (the cell points back at +0x1C); both the allocation-failed and
// the success path zero the vector's data / end / capacity-end words.
// [NOT byte-identical] placement-dependent (relative calls to InternXmlString /
// LHAlloc) + the 0x1BC5B80 vftable ref.
extern void *CXMLParserCtor(void *parserObj)
{
    F3XmlParser *parser = (F3XmlParser *)parserObj;

    parser->vftable = (void *)g_CXMLParserVtable;               // 0x1BC5B80
    InternXmlString(&parser->name,  "");                        // byte_1BCE523
    InternXmlString(&parser->name2, "");                        // byte_1BCE523
    parser->flag   = 0;
    parser->errors = 0;
    parser->spare  = 0;

    DWORD *cell = (DWORD *)LHAlloc(4);
    if (cell != 0)
    {
        *cell = (DWORD)&parser->records[0];
        parser->records[0] = (DWORD)cell;
    }
    else
    {
        parser->records[0] = 0;
    }
    parser->records[3] = 0;
    parser->records[4] = 0;
    parser->records[5] = 0;
    return parser;
}



// sub_17DAA00 + sub_17DC290 (0x17DC290 - 0x17DC2B0): the CXMLReadStream ctor
extern void CXMLReadStreamCtor(F3XmlStream *obj)
{
    obj->vtable = (void *)g_CXMLStreamVtable;   // the sub_17DAA00 base ctor
    obj->flags = 0x8000;
    // sub_17E42C0 / sub_17E6390: the one-shot LHXML static initializers (no-op)
    obj->fileBuf = 0;
    obj->section = 0;
    obj->sectionInfo = 0;
    obj->sectionFound = 0;
    obj->vtable = (void *)g_CXMLReadStreamVtable;   // the derived vtable
    if (g_CXMLReadStreamVtable[1] == 0)
        g_CXMLReadStreamVtable[1] = (void *)FindXmlSection;   // vt[1]: enter a section
    if (g_CXMLReadStreamVtable[2] == 0)
        g_CXMLReadStreamVtable[2] = (void *)XmlCheckRootSection;   // vt[2]
    if (g_CXMLReadStreamVtable[3] == 0)
        g_CXMLReadStreamVtable[3] = (void *)XmlAdvance;           // vt[3]
    if (g_CXMLReadStreamVtable[5] == 0)
        g_CXMLReadStreamVtable[5] = (void *)XmlReadBool;          // vt[5]: read a bool
    if (g_CXMLReadStreamVtable[8] == 0)
        g_CXMLReadStreamVtable[8] = (void *)XmlReadAttrValue64;   // vt[8]
    if (g_CXMLReadStreamVtable[9] == 0)
        g_CXMLReadStreamVtable[9] = (void *)XmlReadInt;           // vt[9]: read an int
    if (g_CXMLReadStreamVtable[10] == 0)
        g_CXMLReadStreamVtable[10] = (void *)XmlReadBoolAttr;     // vt[10]
    if (g_CXMLReadStreamVtable[11] == 0)
        g_CXMLReadStreamVtable[11] = (void *)XmlReadAttrInterned; // vt[11]
}


//  OpenXmlFile  (0x17DBD00 - 0x17DBD4C)  -- open + parse an XML file into the stream
extern char OpenXmlFile(F3XmlStream *obj, const char *fileName)
{
    DWORD *old = obj->fileBuf;
    if (old != 0)
    {
        CloseXmlFileBlock(old);          // sub_17E68F0
        XmlHeapFree(old);                // sub_17E65B0
    }
    DWORD *block = (DWORD *)XmlHeapAlloc(8);
    obj->fileBuf = (block != 0) ? InitXmlFileBlock(block) : 0;
    // sub_17E6AD0 (XmlParseFileBlock): open + read the file (obj->flags = 0x8000
    // = 32 KB chunks) through the CXMLDocumentParser and splice the resulting
    // tree into obj->fileBuf; returns 1 on success / 0 on failure.  The LHXML
    // parse engine is out of scope (see XmlParseFileBlock), so the tree is never
    // populated and the section search below finds nothing (see FindXmlSection).
    return XmlParseFileBlock(obj->fileBuf, fileName, obj->flags);
}


// sub_17E4350 (0x17E4350 - 0x17E438A): resolve an interned XML string handle
// (defined after the table-array globals and InternXmlString below)
extern const char *ResolveXmlString(DWORD *handle);


//  SearchXmlSection  (0x17DC2E0 - 0x17DC39C)  -- search a section / element
//  node by name, returning 1 on a match (obj->section / obj->sectionInfo /
//  obj->sectionFound updated) or 0 otherwise. The search starts at `step`
//  (the caller's entry node); with wrap != 0 and step == 0 the start is the
//  current section node's +0x14 field (this is the FindXmlSection /
//  XmlCheckRootSection path, which pass obj->sectionInfo as step). The loop
//  walks the sibling chain (node + 0x04); when the sibling is null it wraps
//  back to the current section node's +0x14 field (wrap != 0 only), and a
//  stop at the starting node returns 0. The root path (no current section)
//  checks the file-buffer root node (*fileBuf) instead, gated on
//  `wrap != 0 || sectionFound == 0` -- on a match it publishes the root node,
//  its +0x14 field as sectionInfo, and sets sectionFound.
static char SearchXmlSection(F3XmlStream *obj, const char *name, DWORD step, char wrap)
{
    DWORD *node = (DWORD *)obj->section;
    if (node == 0)
    {
        if (wrap == 0 && obj->sectionFound != 0)
            return 0;
        // The root node = *fileBuf[0]: the parse is a remaining stub, so the
        // buffer is always empty and the search never finds a section.
        DWORD root = (obj->fileBuf != 0) ? *obj->fileBuf : 0;
        if (root != 0
            && _mbscmp((const unsigned char *)ResolveXmlString((DWORD *)root + 2),
                       (const unsigned char *)name) == 0)
        {
            obj->section = root;
            obj->sectionInfo = ((DWORD *)root)[5];
            obj->sectionFound = 1;
            return 1;
        }
        return 0;
    }
    DWORD start;
    if (wrap != 0 && step == 0)
        start = ((DWORD *)obj->section)[5];
    else
        start = step;
    if (start == 0)
        return 0;
    DWORD *n = (DWORD *)start;
    for (;;)
    {
        if (_mbscmp((const unsigned char *)ResolveXmlString((DWORD *)n + 2),
                    (const unsigned char *)name) == 0)
        {
            obj->section = (DWORD)n;
            obj->sectionInfo = n[5];
            return 1;
        }
        n = (DWORD *)((DWORD *)n)[1];   // node + 0x04 (the sibling)
        if (n == 0)
        {
            if (wrap == 0)
                return 0;
            n = (DWORD *)((DWORD *)obj->section)[5];   // wrap back to the current section node
        }
        if (n == (DWORD *)start)
            return 0;
    }
}


// sub_17DC6D0 (0x17DC6D0 - 0x17DC6E3): enter the named section of the stream
extern char FindXmlSection(F3XmlStream *obj, const char *name)
{
    return SearchXmlSection(obj, name, obj->sectionInfo, 1);
}


//  XmlCheckRootSection  (0x17DC680 - 0x17DC693, 19 B)  -- check the stream's
//  current element for the named root: forward to SearchXmlSection with
//  step = obj->sectionInfo (+0x10) and wrap = 0 (no wrap-around). The
//  VFS-config root reader (VfsLoadConfigRoot) uses this as the CXMLReadStream
//  vtable[2] slot to test whether the current element is "VFSConfig",
//  CPackageDataParsePackageInfoXml reaches the same slot for its "package"
//  root, and CPackageDataLoadOfferData calls it directly for the
//  "marketplace" root.
//  [convention] the original is a thiscall + `retn 4` hybrid (the stream in ECX,
//  the name pushed on the stack, the callee pops 4); it is implemented here as a
//  plain cdecl free function -- the object is the first STACK argument -- so
//  every call site passes the stream explicitly: the vtable[2] install in
//  CXMLReadStreamCtor, VfsLoadConfigRoot's plain (NOT __thiscall) slot-2 cast
//  (see the convention note there -- a thiscall cast makes the callee read the
//  NAME slot as its object), and the two direct package-data calls.
//  [NOT byte-identical] placement-dependent (the relative E8 call to
//  SearchXmlSection (sub_17DC2E0), whose target moves with the emitted body)
//  plus the ECX-vs-stack object convention above.
//  [remaining stub] the LHXML parse never populates the tree, so no root is ever
//  matched and this returns 0.
extern char XmlCheckRootSection(F3XmlStream *obj, const char *name)
{
    return SearchXmlSection(obj, name, obj->sectionInfo, 0);
}


// sub_17DC3A0 (0x17DC3A0 - 0x17DC3B0): advance the stream to the next sibling
// element (vtable[3]).
//  [BYTE-IDENTICAL] __thiscall (the stream in ECX, plain `retn`); the body is
//  pure pointer arithmetic (no calls / long jumps / high-VA refs), so it is
//  emitted as naked asm matching the original 16 bytes exactly. It loads the
//  current node (obj->section, +0x0C), stores the node's +0x04 field into
//  obj->sectionInfo (+0x10), moves obj->section to the node's +0x10 field, and
//  returns that value. Dispatched as a __thiscall function (the nextSibling
//  member of F3CXMLReadStreamVT and the thiscall casts at the vtable[3] /
//  direct-call sites); the plain declaration below only carries the signature.
//  No element is ever current in this build (the LHXML parse is a remaining
//  stub), so it is never actually reached here.
__declspec(naked) int XmlAdvance(F3XmlStream *obj)
{
    __asm
    {
        mov     eax, [ecx+0Ch]   ; eax = obj->section (the current node)
        mov     edx, [eax+4]     ; edx = node->+0x04
        mov     [ecx+10h], edx   ; obj->sectionInfo = node->+0x04
        mov     eax, [eax+10h]   ; eax = node->+0x10
        mov     [ecx+0Ch], eax   ; obj->section = node->+0x10
        ret                      ; return node->+0x10
    }
}


// sub_17DAC80 (0x17DAC80 - 0x17DAC89): the write-stream advance -- the
// writer-side analogue of XmlAdvance (sub_17DC3A0). It loads the current
// node (obj->section, +0x0C), stores the node's +0x10 word back into
// obj->section and returns the previous node. Called by the write-stream
// paths that step past the element they just wrote (ApplyDisplaySettings,
// sub_BC9B50 and the other settings writers).
//  [NOT byte-identical] the original is thiscall (stream in ECX, plain ret);
//  this build declares it as a plain free function so it can be called from
//  the worker module (worker.cpp) -- the body is pure pointer arithmetic
//  either way.
int __fastcall  WriteXmlStreamAdvance(F3XmlStream *obj, int /*edx_unused*/)
{
    int result = obj->section;
    obj->section = *(DWORD *)((DWORD *)result + 4);   // node + 0x10
    return result;
}


// sub_17DC470 (0x17DC470 - 0x17DC4A8): read the named boolean attribute of
// the current element into *out (1 when the value is "true") (vtable[10]).
// [NOT byte-identical] placement-dependent (relative calls to
// XmlFindAttrValue and the __mbsicmp IAT slot) and refs the high-VA "true"
// rdata string (0x01BE6254) at its original address. Thiscall + retn 8 in
// the original (the stream in ECX, name + out on the stack), declared as a
// plain C function here (the stream first). Works on the current element
// (obj->section): look up the named attribute's value string through
// XmlFindAttrValue, compare it case-insensitively to "true" (_mbsicmp), and
// write 1 / 0 to *out. Returns 1 when the attribute is present, 0 when no
// element is current or the attribute is absent (leaving *out as is; the
// caller defaults the attribute to true). No element is ever current in this
// build (the LHXML parse is a remaining stub), so it returns 0 here, as the
// original does.
extern char XmlReadBoolAttr(F3XmlStream *obj, void *name, BYTE *out)
{
    DWORD section = obj->section;
    if (section == 0)
        return 0;
    const char *value = XmlFindAttrValue((DWORD *)section, (const char *)name);
    if (value == 0)
        return 0;
    *out = (_mbsicmp((const unsigned char *)value, (const unsigned char *)"true") == 0);
    return 1;
}


// ============================================================
//  int64 value reader (vtable[8] = XmlReadAttrValue64)
//
//  The value reader works on the current element (obj->section): it
//  resolves the element's "type" attribute (vtable[11] =
//  XmlReadAttrInterned -> XmlFindAttrValue over the node's attribute list,
//  interned through InternXmlString) into the 8-entry value-type index
//  (invalid/int/uint/float/string/bool/double/unknown), copies the
//  element's value string into the thread-shared scratch buffer (the
//  stru_1E2D778 critical section guards the dword_1E2D790 buffer, sized
//  through the g_dword_1E2D7A0 pool counter on the LH game heap), trims
//  the surrounding whitespace / quotes, and converts it to an int64
//  (decimal via _atoi64, or 0x-prefixed hex via XmlParseHex64). The low
//  32 bits are stored in *out. [NOT byte-identical] placement-dependent
//  (relative calls down the chain). In this build the LHXML parse is a
//  remaining stub, so no element is ever current (obj->section == 0) and
//  the value string is always "" -> *out = 0, exactly the original's
//  behavior here.
// ============================================================

// 0x1E2D778: the scratch-buffer lock (a CRITICAL_SECTION; ends at 0x1E2D790).
static CRITICAL_SECTION g_stru_1E2D778 = { 0 };

// 0x1E2D790 / 0x1E2D794: the thread-shared value scratch buffer + capacity.
static DWORD g_dword_1E2D790 = 0;

static DWORD g_dword_1E2D794 = 0;

// 0x1E2D798 / 0x1E2D799: the in-use / lock-initialized flag bytes.
static BYTE g_byte_1E2D798 = 0;

static BYTE g_byte_1E2D799 = 0;

// 0x1D816A0: the LHXML log/report object base (0x212E240 in the original);
// the hex-conversion error prints to the FILE embedded in the object at
// +0x40 (0x1D816E0).
static DWORD g_dword_1D816A0 = 0;

static FILE  g_file_1D816E0;


// sub_17E6340 (0x17E6340 - 0x17E636D): lazily initialize + enter the lock
static void XmlScratchLockEnter(void)
{
    if (g_byte_1E2D799 == 0)
    {
        InitializeCriticalSection(&g_stru_1E2D778);
        g_byte_1E2D799 = 1;
    }
    EnterCriticalSection(&g_stru_1E2D778);
}


// sub_17E6370 (0x17E6370 - 0x17E6383): leave the lock
static void XmlScratchLockLeave(void)
{
    g_byte_1E2D798 = 0;
    LeaveCriticalSection(&g_stru_1E2D778);
}


// sub_17E63A0 (0x17E63A0 - 0x17E63A6): the current scratch buffer
static DWORD XmlScratchGet(void)
{
    return g_dword_1E2D790;
}


// sub_17E6430 (0x17E6430 - 0x17E6473): grow the scratch buffer to size
// bytes (LHAlloc / LHFree through the pool counter) and return it
static DWORD XmlScratchEnsure(unsigned int size)
{
    DWORD buf = g_dword_1E2D790;
    if (buf != 0)
    {
        if (g_dword_1E2D794 >= size)
            return buf;
        LHFree((void *)buf);
        g_dword_1E2D7A0--;
    }
    g_dword_1E2D7A0++;
    buf = (DWORD)LHAlloc(size);
    g_dword_1E2D790 = buf;
    g_dword_1E2D794 = size;
    return buf;
}


// sub_17E7450 (0x17E7450 - 0x17E7488): the 8-entry value-type table
// (off_1BC5C68) -> index (case-insensitive; 7 = "unknown" on a miss)
static const char *g_xmlValueTypes[8] =
{
    "invalid", "int", "uint", "float", "string", "bool", "double", "unknown"
};

static int XmlValueTypeNameIndex(const char *name)
{
    for (int i = 0; i < 8; ++i)
    {
        if (_mbsicmp((const unsigned char *)name,
                     (const unsigned char *)g_xmlValueTypes[i]) == 0)
            return i;
    }
    return 7;
}


// sub_17DBBB0 (0x17DBBB0 - 0x17DBC35): trim the value string in place
// (surrounding whitespace, one pair of enclosing quotes); returns the
// last significant character (0 for the empty string)
static char *XmlTrimValueString(char *str)
{
    unsigned int len = (unsigned int)strlen(str);
    if (len == 0)
        return 0;
    char *first = str;
    while (*first == ' ' || *first == '\t' || *first == '\n' || *first == '\r')
        ++first;
    if (*first == '"')
        ++first;
    char *last = str + len - 1;
    while (last > first
           && (*last == ' ' || *last == '\t' || *last == '\n' || *last == '\r'))
        --last;
    if (*last == '"')
        --last;
    if (first == str)
    {
        *(last + 1) = 0;
    }
    else
    {
        char *dst = str;
        while (first <= last)
            *dst++ = *first++;
        *dst = 0;
    }
    return last;
}


// sub_17E4250 (0x17E4250 - 0x17E42B6): parse the hex digit string into
// *out (shift-or); 1 on success, 0 on a bad digit
static char XmlParseHex64(const char *str, __int64 *out)
{
    __int64 value = 0;
    *out = 0;
    for (const char *p = str; *p != 0; ++p)
    {
        char c = *p;
        int digit;
        if (c >= 'a' && c <= 'f')       digit = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F')  digit = c - 'A' + 10;
        else if (c >= '0' && c <= '9')  digit = c - '0';
        else return 0;
        value = (value << 4) | digit;
    }
    *out = value;
    return 1;
}


// sub_17DBA90 (0x17DBA90 - 0x17DBAE5): convert the value string to an
// int64 (decimal via _atoi64, or 0x-prefixed hex; a hex parse failure
// reports through the log object's FILE at 0x1D816E0)
static __int64 XmlConvertValueToInt64(const char *str)
{
    if (str[0] == '0' && str[1] == 'x')
    {
        __int64 value = 0;
        if (XmlParseHex64(str + 2, &value) == 0)
            fprintf(&g_file_1D816E0, "unable to convert hex value %s\n", str);
        return value;
    }
    return _atoi64(str);
}


// sub_17E6EF0 (0x17E6EF0 - 0x17E6F31): find the named attribute of the
// node (the attribute list at node+0x20: +0x04 next, +0x08 name handle,
// +0x0C value handle) and return the resolved value string
extern const char *XmlFindAttrValue(DWORD *node, const char *name)
{
    DWORD *attr = (DWORD *)node[8];
    if (attr == 0)
        return 0;
    for (;;)
    {
        const char *attrName = ResolveXmlString((DWORD *)(attr + 2));
        if (_mbscmp((const unsigned char *)attrName,
                    (const unsigned char *)name) == 0)
            return ResolveXmlString((DWORD *)(attr + 3));
        attr = (DWORD *)attr[1];
        if (attr == 0)
            return 0;
    }
}


// sub_17DC4B0 (0x17DC4B0 - 0x17DC4E3): read the current element's named
// attribute value, interned (vtable[11]); 1 on success, 0 when no element
// is current or the attribute is absent
extern char XmlReadAttrInterned(F3XmlStream *obj, const char *name, DWORD *outHandle)
{
    DWORD node = obj->section;
    if (node == 0)
        return 0;
    const char *value = XmlFindAttrValue((DWORD *)node, name);
    if (value == 0)
        return 0;
    InternXmlString(outHandle, value);
    return 1;
}


// sub_17DBC50 (0x17DBC50 - 0x17DBCE4): read the current element's value:
// resolve the element's "type" attribute to the value-type index in
// *typeOut, then copy the element's value string (node+0x0C handle) into
// the scratch buffer, trimmed. ctx is the caller's stack scope marker
// (unused; forwarded as ECX in the original). Returns the trim result.
static char *XmlReadElementValue(F3XmlStream *obj, void *ctx, int *typeOut)
{
    (void)ctx;
    DWORD unusedHandle = 0;
    InternXmlString(&unusedHandle, "");  // byte_1BCE523: the empty string
    DWORD handle = 0;
    void **vt = (void **)obj->vtable;
    ((char (*)(F3XmlStream *, const char *, DWORD *))vt[11])(obj, "type", &handle);
    *typeOut = XmlValueTypeNameIndex(ResolveXmlString((DWORD *)handle));
    const char *value = ResolveXmlString((DWORD *)obj->section + 3);
    unsigned int size = (unsigned int)strlen(value) + 1;
    XmlScratchEnsure(size);
    char *buf = (char *)XmlScratchGet();
    strcpy_s(buf, size, value);
    return XmlTrimValueString(buf);
}


// sub_17DBE60 (0x17DBE60 - 0x17DBEA8): read the current element's value as an
// int64 word (vtable[8]). [NOT byte-identical] placement-dependent (relative
// calls to the lock / value reader / converter). See the header above for the
// behavior; no element is ever current in this build, so *out = 0.
extern void XmlReadAttrValue64(F3XmlStream *obj, DWORD *out)
{
    char  ctx = 0;            // the original's v5 scope marker
    int   typeIndex = 0;      // the original's v6 (the value-type index)
    XmlScratchLockEnter();
    XmlReadElementValue(obj, &ctx, &typeIndex);
    __int64 value = XmlConvertValueToInt64((const char *)XmlScratchGet());
    *out = (DWORD)value;
    XmlScratchLockLeave();
}


// sub_17DC1C0 (0x17DC1C0 - 0x17DC230): intern the current element's value
// string (trimmed) into the caller's out handle and hand the out-slot back
// (the original is thiscall + retn 4: the stream in ECX, the out-slot on the
// stack with the callee cleanup, and the out-slot doubles as the return
// value). It resolves the current node's +0x0C value string, copies it into
// the thread-shared scratch buffer under the lock, trims it (whitespace /
// enclosing quotes), and interns the trimmed result. [NOT byte-identical]
// placement-dependent (relative calls down the scratch chain). No element is
// ever current in this build, so the value is always "" -- the same
// [remaining stub] behavior as every value reader here.
extern DWORD *XmlInternElementValue(F3XmlStream *obj, DWORD *outHandle)
{
    DWORD section = obj->section;
    const char *value = ResolveXmlString((DWORD *)(section + 0xC));
    XmlScratchLockEnter();
    unsigned int len = (unsigned int)strlen(value);
    XmlScratchEnsure(len + 1);
    char *buf = (char *)XmlScratchGet();
    strcpy_s(buf, len + 1, value);
    XmlTrimValueString(buf);
    InternXmlString(outHandle, buf);
    XmlScratchLockLeave();
    return outHandle;
}


// sub_17DBC50 + sub_17E63A0 + sub_17DC020 / sub_17DBE10 (the value readers'
// shared chain): the read-stream int/bool value readers.
//
// sub_17DC020 (0x17DC020 - 0x17DC072): the read-stream bool writer -- the
// vtable[5] slot (sub_17DC020; the bool reader that the decompiled
// ReadVideoOptionsValues dispatches for Fullscreen / VSync / Calibrated).
// The original's body (thiscall, stream in ECX, a BYTE out-pointer on the
// stack, callee-cleanup retn 4) runs the scratch lock, the element-value
// read (sub_17DBC50), the trim, an _mbsicmp of the trimmed value against
// "true", writes the 0/1 byte to the out-slot, then releases the lock. The
// bool dispatch through the naked asm below is the one byte-identical piece;
// the value-reading work is a plain C++ helper (XmlReadBoolImpl) called with
// the marshaling idiom the rest of the codebase uses (naked asm -> cdecl
// C++ helper, e.g. XLipFSRootDtor). All of the LHXML back-end is a stub in
// this build, so no element is ever current (obj->section == 0) and *out = 0,
// exactly the [remaining stub] behavior of every value reader here.
static void XmlReadBoolImpl(F3XmlStream *obj, BYTE *out)
{
    int typeIndex = 0;
    XmlScratchLockEnter();
    XmlReadElementValue(obj, 0, &typeIndex);
    *out = (_mbsicmp((const unsigned char *)XmlScratchGet(),
                     (const unsigned char *)"true") == 0) ? 1 : 0;
    XmlScratchLockLeave();
}


// The naked wrapper for the vt[5] slot: thiscall, stream in ECX, a BYTE
// out-pointer on the stack, callee-cleanup retn 4 (the original's shape).
// [NOT byte-identical] placement-dependent (the helper call and its push/pop
// frame). The naked body marshals (stream, out-slot) onto the stack for the
// cdecl helper, invokes it, then cleans the 8 pushed bytes and the thiscall
// arg with retn 4.
__declspec(naked) void XmlReadBool(void)
{
    __asm
    {
        mov     eax, [esp+4]     // eax = the out-slot address (thiscall arg)
        push    eax              // push the out-slot (the helper's 2nd arg)
        mov     eax, ecx         // eax = the stream
        push    eax              // push the stream (the helper's 1st arg)
        call    XmlReadBoolImpl
        add     esp, 8
        retn    4
    }
}


// sub_17DBE10 (0x17DBE10 - 0x17DBE58): the read-stream int writer -- the
// vtable[9] slot (sub_17DBE10; the int reader that the decompiled
// ReadVideoOptionsValues dispatches for ScreenResolutionX / Y and the eight
// detail values). [NOT byte-identical] placement-dependent (relative calls
// to the lock / value reader / the int64 reader); mirrors XmlReadAttrValue64
// with the int64 reader narrowed to int. No element is ever current in this
// build, so *out = 0 (_atoi64("") == 0), exactly the original's behavior.
extern void XmlReadInt(F3XmlStream *obj, int *out)
{
    int typeIndex = 0;
    XmlScratchLockEnter();
    XmlReadElementValue(obj, 0, &typeIndex);
    *out = (int)_atoi64((const char *)XmlScratchGet());
    XmlScratchLockLeave();
}


// sub_17DC2B0 + sub_17DAA20 (0x17DC2B0 - 0x17DC2DA): the CXMLReadStream dtor
extern void CXMLReadStreamDtor(F3XmlStream *obj)
{
    DWORD *block = obj->fileBuf;
    obj->vtable = (void *)g_CXMLStreamVtable;
    if (block != 0)
    {
        CloseXmlFileBlock(block);
        XmlHeapFree(block);
    }
    obj->vtable = (void *)g_CXMLStreamVtable;   // the sub_17DAA20 base dtor
    // sub_17E4390 / sub_17E63F0: the one-shot LHXML static teardowns (no-op)
}


// sub_17E4A10 (0x17E4A10 - 0x17E4A7E): grow the 4096-byte block's chunk array
// so it can hold `count` entries.  [NOT byte-identical] placement-dependent
// (relative calls to XmlHeapAlloc / memcpy / XmlHeapFree).
//
// unsigned int XmlChunkArrayEnsure(unsigned int *slot, unsigned int count)
//
// `slot` is the {array, capacity, count} triple at the pool block's chunk
// array slot (block + 4): slot[0] = the array, slot[1] = capacity (in
// entries), slot[2] = the stored count.  When the capacity is below `count`
// the array is grown (doubling, starting from 1 when empty), the old entries
// are copied forward, and the old array is freed.  The requested count is
// stored back into the slot and returned.
static unsigned int XmlChunkArrayEnsure(unsigned int *slot, unsigned int count)
{
    unsigned int result = count;
    unsigned int capacity = slot[1];
    unsigned int v5 = capacity;
    if (capacity < count)
    {
        if (capacity == 0)
            v5 = 1;
        for (; v5 < count; v5 *= 2)
            ;
    }
    if (v5 > capacity)
    {
        void *newArray = XmlHeapAlloc(4u * v5);
        if (slot[2] > 0)
            memcpy(newArray, (const void *)slot[0], 4u * slot[2]);
        XmlHeapFree((void *)slot[0]);
        result = count;
        slot[0] = (unsigned int)newArray;
        slot[1] = v5;
    }
    slot[2] = result;
    return result;
}


// sub_17E4BA0 (0x17E4BA0 - 0x17E4C12): allocate a `size`-byte node from the
// 4096-byte chunk pool.  [NOT byte-identical] placement-dependent (relative
// calls to XmlHeapAlloc / XmlChunkArrayEnsure).
//
// unsigned int XmlPoolAlloc(unsigned int *buffer, unsigned int size)
//
// `buffer` is the 4096-byte pool block: [0] = capacity, [1] = length (the
// bytes used in the current chunk), [2] = the current chunk index, [3] = the
// allocation counter, [4] = the chunk-array pointer, [5] = 0, [6] = the
// chunk count.  Returns 0 when `size` exceeds the capacity; otherwise it
// grows the pool (fresh chunk + one more chunk-array entry) when the current
// chunk cannot hold the node, and returns the address of the new node (the
// start of the remaining space in the current chunk).
static unsigned int XmlPoolAlloc(unsigned int *buffer, unsigned int size)
{
    unsigned int capacity = buffer[0];
    if (size > capacity)
        return 0;

    if (buffer[1] + size >= capacity || buffer[6] == 0)
    {
        // grow the pool: allocate a fresh chunk, ensure the chunk array has
        // one more entry, and install the new chunk.
        unsigned int oldCount = buffer[6];
        unsigned int newChunk = (unsigned int)XmlHeapAlloc(capacity);
        XmlChunkArrayEnsure(buffer + 4, oldCount + 1);
        ((unsigned int *)buffer[4])[oldCount] = newChunk;   // chunkArr[oldCount] = new chunk
        buffer[2]++;                                         // buffer[2] = the new chunk's index
        buffer[1] = 0;                                       // length resets into the new chunk
    }

    buffer[3]++;
    unsigned int *chunkArr = (unsigned int *)buffer[4];
    unsigned int length = buffer[1];
    unsigned int result = chunkArr[buffer[2]] + length;      // the node's address
    buffer[1] = length + size;
    return result;
}


// sub_17E7110 (0x17E7110 - 0x17E715D): allocate a 0x2C-byte node from the
// 4096-byte chunk pool (the LHXML element node).  [NOT byte-identical]
// placement-dependent (relative calls to XmlPoolAlloc / InternXmlString).
//
// DWORD *XmlNodeAlloc(const void *Source, unsigned int *buffer)
//
// The element node layout: [0] = 0, [1] = 0, [2] = the interned handle of the
// element name, [3] = the interned handle of the empty string (byte_1BCE523),
// [4] .. [10] = 0 (44 bytes).  Returns the node, or nullptr when the pool
// cannot allocate it.
static DWORD *XmlNodeAlloc(const void *Source, unsigned int *buffer)
{
    DWORD *node = (DWORD *)XmlPoolAlloc(buffer, 0x2c);
    if (node == 0)
        return 0;
    node[0]  = 0;
    node[1]  = 0;
    InternXmlString(&node[2], (const char *)Source);
    InternXmlString(&node[3], "");            // byte_1BCE523: the empty string
    node[4]  = 0;
    node[5]  = 0;
    node[6]  = 0;
    node[7]  = 0;
    node[8]  = 0;
    node[9]  = 0;
    node[10] = 0;
    return node;
}


// sub_17E6DE0 (0x17E6DE0 - 0x17E6E23): insert a node into the current section.
// [NOT byte-identical] the body has no calls; it is kept as a plain C
// function so the write-stream cluster shares the plain-function convention
// (the original is __thiscall, stream in ECX).
//
// void XmlInsertNodeIntoSection(DWORD *sec, DWORD *a2)
//
// The section (`sec`) owns a child chain: [5] = the last child, [6] = the
// current child, [7] = the child count.  With a current child (sec[6] != 0)
// the new node is spliced into the chain behind it (the child's handle is
// stamped into the child's block at +4, the child is re-wired in, and the
// node's [0] / [4] fields are set); otherwise sec[5] / sec[6] are both set
// to the new node.  The new node's [4] field always points back at the
// section.
static void XmlInsertNodeIntoSection(DWORD *sec, DWORD *a2)
{
    DWORD v2 = sec[6];
    if (v2 != 0)
    {
        // *(DWORD *)(v2 + 4) = a2
        *(DWORD *)(v2 + 4) = (DWORD)a2;
        v2 = sec[6];
        a2[0] = v2;
        a2[1] = 0;
        sec[7]++;
        sec[6] = (DWORD)a2;
    }
    else
    {
        sec[5] = (DWORD)a2;
        sec[6] = (DWORD)a2;
        a2[0] = 0;
        a2[1] = 0;
        sec[7]++;
    }
    a2[4] = (DWORD)sec;
}


// sub_17E65D0 (0x17E65D0 - 0x17E65E9): store a node in the file block.
// [NOT byte-identical] placement-dependent (relative call to XmlBlockTeardown).
//
// int XmlBlockStoreNode(DWORD *block, int a2)
//
// Tear down the tree previously held in the block (sub_17E70D0 -- the
// recursive child-chain / attribute-chain teardown in
// XmlBlockTeardown), then store the new node and return the teardown result.
static int XmlBlockStoreNode(DWORD *block, int a2)
{
    int result = XmlBlockTeardown((DWORD *)block[0], (DWORD *)block[1]);
    block[0] = (DWORD)a2;
    return result;
}


// WriteStreamEnterElement (0x17DAC00 - 0x17DAC73) -- the write-stream vtable[1]
// slot (enter the named element on the stream).  [NOT byte-identical]
// placement-dependent (relative calls to XmlHeapAlloc / InitXmlFileBlock /
// XmlNodeAlloc / XmlInsertNodeIntoSection / XmlBlockStoreNode).
//
// char WriteStreamEnterElement(void *stream, const char *Source)
//
// When the stream has no file block yet, allocate the 8-byte {0, 4096-byte
// buffer} block (InitXmlFileBlock).  The new element node is allocated from
// the pool (XmlNodeAlloc, passing the block's current 4096-byte pool buffer
// as the allocator target), inserted into the current section (when present)
// or stored in the file block (when there is no current section -- the
// root-element case), and becomes the current section.  The section-info
// slot is cleared and 1 is returned.
char WriteStreamEnterElement(void *stream, const char *Source)
{
    F3XmlStream *obj = (F3XmlStream *)stream;

    if (obj->fileBuf == 0)
    {
        DWORD *block = (DWORD *)XmlHeapAlloc(8);
        obj->fileBuf = (block != 0) ? InitXmlFileBlock(block) : 0;
    }

    DWORD *fileBuf = obj->fileBuf;
    DWORD *buffer = (DWORD *)fileBuf[1];   // the 4096-byte pool buffer (the original crashes on a failed alloc, as does this)
    DWORD *node = XmlNodeAlloc(Source, (unsigned int *)buffer);

    DWORD *section = (DWORD *)obj->section;
    if (section != 0)
        XmlInsertNodeIntoSection(section, node);
    else
        XmlBlockStoreNode(fileBuf, (int)node);

    obj->section = (DWORD)node;
    obj->sectionInfo = 0;
    return 1;
}


// The write-side value-writer slots (vt[5] writeBool / vt[8] writeInt2 /
// vt[9] writeInt).  The tree is built for real (WriteStreamEnterElement
// allocates and inserts the nodes).  The bool writer (vt[5]) and the int2
// writer (vt[8]) are implemented below.  The bool writer is the original's
// exact naked-asm body with a null-guard around the serializer dispatch
// (see below).  The int2 writer runs the real value-write chain (scratch
// lock / %d format / intern the value type / section-info propagation),
// with the conditional vtable[11] ("type" attribute setter) dispatch skipped
// because this build does not install it.  The int writer (vt[9], the
// int-writer wrapper) is implemented below as a thin forwarder to the vt[8]
// int value-writer, mirroring the original's vtable[23] dispatch
// (sub_17DB340).

// sub_17DB3E0 (0x17DB3E0 - 0x17DB409): the write-stream bool writer -- the
// vtable[5] slot (the bool writer; thiscall, obj in ECX, a BYTE out-pointer
// pushed by the caller, callee-cleanup retn 4, result in EAX). The value is
// loaded from the out-param, the out-param slot is overwritten with the byte
// (the callee, vtable[18] = sub_17DB5E0, reads the byte from that slot), and
// the slot address is pushed and the serializer is called.
//  [NOT byte-identical] the original is its exact 25-byte naked-asm sequence
//  (mov eax,[esp+4] / mov dl,[eax] / mov eax,[ecx] / mov eax,[eax+48h] / mov
//  byte ptr [esp+4],dl / lea edx,[esp+4] / push edx / call eax / retn 4), with
//  exactly one deviation: a null-guard (test/jz) around the `push edx / call
//  eax` pair.  The original serializer (vtable[18] = sub_17DB5E0, the
//  163-byte LHXML value serializer, and its callees -- InternXmlString / the
//  value table / the attribute setter -- are a remaining stub in this build)
//  is never installed, so the unconditional call crashes on the first
//  bool write (Fullscreen / VSync / Calibrated in ReadVideoOptionsValues);
//  the guard skips the push and the call when vtable[18] is null.  When the
//  slot is installed (a future build), the body is the original's exact
//  sequence again.
//  IDA renamed sub_17DB3E0 -> XmlWriteBool.
static __declspec(naked) void XmlWriteBool(void)
{
    __asm
    {
        mov     eax, [esp+4]     // eax = the out-slot address
        mov     dl, [eax]        // dl = the value byte
        mov     eax, [ecx]       // eax = the stream vtable
        mov     eax, [eax+48h]   // eax = vtable[18] (the serializer)
        mov     byte ptr [esp+4], dl
        lea     edx, [esp+4]
        test    eax, eax
        jz      xml_write_bool_done
        push    edx
        call    eax
        xml_write_bool_done:
        retn    4
    }
}


// sub_17DB400 (0x17DB400 - 0x17DB45D): the write-stream int writer -- the
// write-side value-writer for ints (the write-stream vt[23] slot, installed at
// vt[8] in this build's model).  [NOT byte-identical] placement-dependent
// (relative calls to the scratch lock / ensure / get / the value-type table /
// InternXmlString / the section-info propagation).  The int value is loaded
// from the out-param, formatted as "%d" into the 16-byte scratch buffer, the
// "int" value-type name is interned (sub_17E7440(1) -> g_xmlValueTypes[1] ->
// InternXmlString, the value-type table -- the 0x10-byte ensure / format /
// interning chain), and the section-info slot is refreshed
// (obj->sectionInfo = obj->section).  The conditional dispatch through the
// stream's vtable[11] (the "type" attribute setter -- thiscall, obj in ECX,
// the "type" string and the value buffer pushed by the caller, callee-cleanup
// retn 8, the original's `if (*(this + 20) != 0)` gate, byte 20 = sectionFound)
// is skipped in this build: the write-stream ctor installs only
// vt[1]/[3]/[5]/[8]/[9], so the slot is null (the 163-byte LHXML value
// serializer and its callees -- InternXmlString in full / the attribute
// setter -- remain a stub) and no code path in this build invokes it.
// IDA renamed sub_17DB400 -> XmlWriteInt2.
static void XmlWriteInt2(F3XmlStream *obj, int *out)
{
    XmlScratchLockEnter();
    int v1 = *out;
    XmlScratchEnsure(16);
    char *buf = (char *)XmlScratchGet();
    _snprintf(buf, 16, "%d", v1);
    DWORD unusedHandle2 = 0;
    InternXmlString(&unusedHandle2, g_xmlValueTypes[1]);  // "int" -- the value type (sub_17E7440(1))
    if (obj->sectionFound != 0)
    {
        // the stream's vtable[11] (the "type" attribute setter) is not
        // installed in this build -- the original dispatches through the
        // write-stream's vftable[11] (this, "type", &buffer) here; the slot is
        // null, so the dispatch is skipped.
    }
    obj->sectionInfo = obj->section;
    XmlScratchLockLeave();
}


// sub_17DB340 (0x17DB340 - 0x17DB359): the write-stream vt[9] slot -- the
// write-side int-writer wrapper.  [NOT byte-identical] placement-dependent
// (relative E8 call) + the flattened-vtable model: the original's 25-byte body
// loads the out-param pointer (mov eax, [esp+4]), loads the int value from it
// (mov edx, [eax]), reads the stream's vtable and loads the write-side
// signed-int value-writer from vtable[23] ([eax+5Ch] -- the original's
// 24-entry write-stream layout), stores the value into the esp+4 slot
// (mov [esp+4], edx -- clobbering the argument slot with the value), pushes
// the slot address (lea edx, [esp+4]; push edx), calls the writer (call eax)
// and returns callee-cleanup retn 4. The int value-writer only reads *out (it
// formats / interns / refreshes the section-info slot -- it never writes
// through the pointer), so the slot the original passes is effect-equivalent
// to the caller's out-param; the stack slot is kept here to mirror the
// original's exact sequence. The original dispatches through the 24-entry
// write-stream vtable's vtable[23] (the signed-int value-writer -- XmlWriteInt2);
// this build installs the int writer at vtable[8] (offset 0x20), so the
// dispatch is re-targeted there (the original's vtable[23] does not exist in
// this build's model).  Result: the caller's out-param is read (never written).
// IDA renamed sub_17DB340 -> XmlWriteInt.
static void XmlWriteInt(F3XmlStream *obj, int *out)
{
    int slot = *out;
    // The reconstructed flattened vtable installs XmlWriteInt2 as a normal
    // cdecl function at slot 8. Calling it as __thiscall leaves the pushed
    // argument on the stack, so XmlWriteInt returns through that stack data.
    void (__cdecl *writer)(F3XmlStream *, int *) =
        (void (__cdecl *)(F3XmlStream *, int *))((void **)obj->vtable)[8];
    writer(obj, &slot);
}


// sub_17DB800 + sub_17DAA00 (0x17DB800 - 0x17DB830): the CXMLWriteStream ctor
//  [NOT byte-identical] placement-dependent (relative calls to the base ctor
//  sub_17DAA00 + the one-shot LHXML static initializers sub_17E42C0 / 17E6390).
void CXMLWriteStreamCtor(F3XmlStream *obj)
{
    obj->vtable = (void *)g_CXMLStreamVtable;    // the sub_17DAA00 base ctor
    obj->flags = 0x8000;
    // sub_17E42C0 / sub_17E6390: the one-shot LHXML static initializers (no-op)
    obj->fileBuf = 0;
    obj->section = 0;
    obj->sectionInfo = 0;
    obj->vtable = (void *)g_CXMLWriteStreamVtable;    // the derived vtable
    if (g_CXMLWriteStreamVtable[1] == 0)
        g_CXMLWriteStreamVtable[1] = (void *)WriteStreamEnterElement;   // vt[1]
    if (g_CXMLWriteStreamVtable[3] == 0)
        g_CXMLWriteStreamVtable[3] = (void *)WriteXmlStreamAdvance;     // vt[3]
    if (g_CXMLWriteStreamVtable[5] == 0)
        g_CXMLWriteStreamVtable[5] = (void *)XmlWriteBool;               // vt[5]: write a bool
    if (g_CXMLWriteStreamVtable[8] == 0)
        g_CXMLWriteStreamVtable[8] = (void *)XmlWriteInt2;               // vt[8]: write an int
    if (g_CXMLWriteStreamVtable[9] == 0)
        g_CXMLWriteStreamVtable[9] = (void *)XmlWriteInt;                // vt[9]: write an int
    *(BYTE *)&obj->sectionFound = 1;   // byte 20 = 1 (a write stream starts "found")
}


// sub_17DB830 + sub_17DAA20 (0x17DB830 - 0x17DB84F): the CXMLWriteStream dtor
//  [NOT byte-identical] placement-dependent (relative calls to CloseXmlFileBlock,
//  the LHXML heap-free, and the base dtor sub_17DAA20).
int CXMLWriteStreamDtor(F3XmlStream *obj)
{
    DWORD *block = obj->fileBuf;
    obj->vtable = (void *)g_CXMLWriteStreamVtable;
    if (block != 0)
    {
        CloseXmlFileBlock(block);              // sub_17E68F0
        XmlHeapFree(block);                    // j_XmlHeapFree_2 (free the 8-byte block)
    }
    obj->vtable = (void *)g_CXMLStreamVtable;   // the sub_17DAA20 base dtor
    // sub_17E4390 / sub_17E63F0: the one-shot LHXML static teardowns (no-op).
    // The binary returns the base-dtor's result (sub_17E63F0); in this build
    // the teardown chain runs for real (CloseXmlFileBlock -> XmlBlockTeardown)
    // and the observed result is 0.
    return 0;
}


// =============================================================
//  The LHXML tree serializer (XmlSerializeTree, sub_17E6660) and
//  its helper chain.
// =============================================================


// sub_17E4850 (0x17E4850 - 0x17E48AB): grow a { data, capacity, length }
// string-builder buffer to at least `size` bytes (doubling from 1 when
// empty; copying the current `length` bytes), then set length = size.
static unsigned int XmlStringBuilderEnsure(DWORD *builder, unsigned int size)
{
    unsigned int result = size;
    unsigned int capacity = builder[1];
    unsigned int grown = capacity;
    if (capacity < size)
    {
        if (capacity == 0)
            grown = 1;
        for (; grown < size; grown *= 2)
            ;
    }
    if (grown > capacity)
    {
        void *newData = XmlHeapAlloc(grown);
        memcpy_s(newData, grown, (const void *)builder[0], builder[2]);
        XmlHeapFree((void *)builder[0]);
        result = size;
        builder[0] = (DWORD)newData;
        builder[1] = grown;
    }
    builder[2] = result;
    return result;
}


// sub_17E5F10 (0x17E5F10 - 0x17E5FB4): append printf-formatted text to a
// CMemFile's inner string (the 8-byte { vtable, { data, capacity, length } }
// memfile object).  The text is formatted into the shared scratch buffer
// under the scratch lock (the buffer doubles from 1024 bytes until
// _vsnprintf_s fits), then appended over the string's NUL terminator and
// re-terminated.  [NOT byte-identical] placement-dependent (relative calls
// to XmlScratchLockEnter / XmlScratchEnsure / XmlScratchGet /
// XmlStringBuilderEnsure / __vsnprintf_s / _memcpy_s).
static void XmlMemFileAppendFormatted(DWORD *memFile, const char *format, ...)
{
    XmlScratchLockEnter();

    unsigned int size = 1024;
    XmlScratchEnsure(size);
    char *buf = 0;
    va_list args;
    va_start(args, format);
    for (;;)
    {
        buf = (char *)XmlScratchGet();
        if (_vsnprintf_s(buf, size, _TRUNCATE, format, args) != -1)
            break;
        size *= 2;
        XmlScratchEnsure(size);
    }
    va_end(args);
    unsigned int len = (unsigned int)strlen(buf);

    DWORD *builder = (DWORD *)memFile[1];   /* { data, capacity, length } */
    unsigned int at = builder[2] - 1;       /* append over the NUL */
    XmlStringBuilderEnsure(builder, len + at);
    memcpy_s((void *)(builder[0] + at), len, (const void *)buf, len);
    XmlStringBuilderEnsure(builder, builder[2] + 1);
    ((char *)builder[0])[builder[2]] = 0;   /* re-terminate */

    XmlScratchLockLeave();
}


// sub_17E6C10 (0x17E6C10 - 0x17E6C7B): grow a { data, capacity, count }
// dword vector so it holds `count` entries (doubling from 1 when empty;
// copying the current `count` entries), then set count = count.
static unsigned int XmlDwordVectorEnsure(DWORD *vec, unsigned int count)
{
    unsigned int result = count;
    unsigned int capacity = vec[1];
    unsigned int grown = capacity;
    if (capacity < count)
    {
        if (capacity == 0)
            grown = 1;
        for (; grown < count; grown *= 2)
            ;
    }
    if (grown > capacity)
    {
        void *newArray = XmlHeapAlloc(4u * grown);
        memcpy_s(newArray, 4u * grown, (const void *)vec[0], 4u * vec[2]);
        XmlHeapFree((void *)vec[0]);
        result = count;
        vec[0] = (DWORD)newArray;
        vec[1] = grown;
    }
    vec[2] = result;
    return result;
}


// sub_17E6E30 (0x17E6E30 - 0x17E6E34): the element node's child count --
// the +0x1C word the insert path (XmlInsertNodeIntoSection) maintains.
static unsigned int XmlNodeChildCount(const DWORD *node)
{
    return node[7];
}


// sub_17E6F40 (0x17E6F40 - 0x17E6F5F): the node's `index`-th attribute node
// -- walks the +0x20 attribute chain through each entry's +4 next link
// (returns 0 when the chain ends before the index).
static DWORD *XmlGetAttributeNode(const DWORD *node, unsigned int index)
{
    DWORD *attr = (DWORD *)node[8];
    for (unsigned int i = 0; i < index; i++)
    {
        if (attr == 0)
            break;
        attr = (DWORD *)attr[1];
    }
    return attr;
}


//  XmlSerializeTree  (0x17E6660 - 0x17E6867)  -- serialize the LHXML element
//  tree into a CMemFile, tab-indented.
//
//  int XmlSerializeTree(DWORD *holder, DWORD *memFile)
//
//  `holder` is the 8-byte file block whose [0] word holds the tree root
//  (the CMemFile at `memFile` receives the document text through
//  XmlMemFileAppendFormatted).  An iterative depth-first walk with an
//  explicit open-ancestor stack (the local { data, capacity, count } vector
//  of XmlDwordVectorEnsure): each node emits its indent (one tab per open
//  ancestor), "<name", the " attr=\"value\"" pairs, then either "/>" (no text
//  and no children), ">" + text + "\r\n" (children present), or ">" + text;
//  a node with a first child is pushed and the walk descends, otherwise the
//  closing "</name>\r\n" is emitted (re-indented depth-1 tabs when the node
//  had children) and the walk continues at the next sibling, popping and
//  closing ancestors as the sibling chains run out.  [NOT byte-identical]
//  placement-dependent (relative calls to XmlMemFileAppendFormatted /
//  ResolveXmlString / XmlDwordVectorEnsure / XmlHeapFree throughout); the
//  original returns the XmlHeapFree result of the ancestor stack (the stack
//  pointer when null, else the LHFree result) -- both callers ignore it, so
//  0 is returned here.
extern int XmlSerializeTree(DWORD *holder, DWORD *memFile)
{
    XmlMemFileAppendFormatted(memFile, "<?xml version=\"1.0\"?>\r\n");

    DWORD *node = (DWORD *)holder[0];
    DWORD stack[3] = { 0u, 0u, 0u };   /* { data, capacity, count }: open ancestors */

    while (node != 0)
    {
        const char *name = ResolveXmlString(&node[2]);

        /* one tab per open ancestor */
        for (unsigned int depth = stack[2]; depth > 0; depth--)
            XmlMemFileAppendFormatted(memFile, "\t");

        XmlMemFileAppendFormatted(memFile, "<%s", name);

        unsigned int attrCount = node[10];
        for (unsigned int i = 0; i < attrCount; i++)
        {
            DWORD *attr = XmlGetAttributeNode(node, i);
            XmlMemFileAppendFormatted(memFile, " %s=\"%s\"",
                ResolveXmlString(&attr[2]),
                ResolveXmlString(&attr[3]));
        }

        const char *text = ResolveXmlString(&node[3]);
        unsigned int childCount = XmlNodeChildCount(node);
        if (text != 0 || childCount != 0)
        {
            XmlMemFileAppendFormatted(memFile, ">");
            if (text != 0 && text[0] != 0)
                XmlMemFileAppendFormatted(memFile, "%s", text);
            if (childCount != 0)
                XmlMemFileAppendFormatted(memFile, "\r\n");
        }
        else
        {
            XmlMemFileAppendFormatted(memFile, "/>" );
        }

        DWORD *child = (DWORD *)node[5];
        if (child != 0)
        {
            /* descend into the first child: push the current node */
            unsigned int depth = stack[2];
            XmlDwordVectorEnsure(stack, depth + 1);
            ((DWORD *)stack[0])[depth] = (DWORD)node;
            node = child;
            continue;
        }

        /* the subtree is done: close the node (the binary re-indents with
           depth-1 tabs when the node had children) */
        if (childCount != 0)
        {
            int tabs = (int)stack[2] - 1;
            for (; tabs > 0; tabs--)
                XmlMemFileAppendFormatted(memFile, "\t");
        }
        XmlMemFileAppendFormatted(memFile, "</%s>\r\n", name);
        node = (DWORD *)node[1];   /* the next sibling */

        /* no sibling: pop the ancestor stack, closing each popped element
           (indented at the new depth), and continue at its sibling */
        while (node == 0)
        {
            unsigned int depth = stack[2];
            if (depth == 0)
                break;
            DWORD *popped = (DWORD *)((DWORD *)stack[0])[depth - 1];
            XmlDwordVectorEnsure(stack, depth - 1);
            node = (DWORD *)popped[1];
            for (unsigned int d = stack[2]; d > 0; d--)
                XmlMemFileAppendFormatted(memFile, "\t");
            XmlMemFileAppendFormatted(memFile, "</%s>\r\n", ResolveXmlString(&popped[2]));
            if (node != 0)
                break;
        }
    }

    XmlHeapFree((void *)stack[0]);
    return 0;
}


// sub_17DB2C0 + sub_17E6870 (0x17DB2C0 - 0x17E68A9): serialize the (write)
// stream's XML tree to a file.  [NOT byte-identical] the CMemFile wrapper
// (sub_17E5EA0 / sub_17E5B70 / sub_17E6160) is a remaining stub; the tree
// serializer (XmlSerializeTree, sub_17E6660) is implemented above, but for
// the empty tree it produces only the constant prologue -- exactly the bytes
// written here (sub_17E5B70: fopen "wb" + fwrite + fclose).
void WriteXmlStreamToFile(F3XmlStream *obj, const char *fileName)
{
    (void)obj;   // the empty-tree serializer writes only the prologue
    FILE *f = fopen(fileName, "wb");
    if (f != 0)
    {
        static const char prologue[] = "<?xml version=\"1.0\"?>\r\n";
        fwrite(prologue, 1, sizeof(prologue) - 1, f);
        fclose(f);
    }
}


// sub_40EDB0 / sub_40EFD0 / sub_40F1F0 (identical in all three types):
// fresh 24-byte sentinel node {node, node, node, 0, 0, 0, color 1, leaf 1}
extern void InitOptionMapRoot(F3OptionMap *obj)
{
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
}

static BYTE g_byte_1E2C730 = 0;


// 0x1E2C738: the table-array struct { buffer, capacity, count } -- the
// original's global array of hash-table structs.
static unsigned int g_xmlTableArrayBuffer   = 0;       // 0x1E2C738+0: the array of table pointers

static unsigned int g_xmlTableArrayCapacity = 0;       // 0x1E2C738+4: the array capacity (entries)

static unsigned int g_xmlTableArrayCount    = 0;       // 0x1E2C738+8: the current entries in use


// 0x1E2C740: the historical table count (never incremented by the intern in
// the original; only reset by the one-shot teardowns). Kept for parity.
static unsigned int g_xmlTableCount         = 0;       // 0x1E2C740


// 0x1D94C10: the LHXML string pool (the { capacity, length, chunk index,
// allocation counter, chunk array, unused, chunk count } shape -- the same
// one the element pool uses). The original's .data initializer is
// { 0x1000, 0, 0xFFFFFFFF, 0, 0, 0, 0 }: capacity 4096, length 0, chunk
// index -1, counter 0, no chunks yet.
static unsigned int g_xmlStringPool[7] = { 4096u, 0u, 0xFFFFFFFFu, 0u, 0u, 0u, 0u };


// sub_17E49A0 (0x17E49A0 - 0x17E4A08): grow the table-array struct to `count`
// entries (doubling, starting from 1 when empty). Copies the old entries,
// frees the old array, and stores the requested count.
static unsigned int XmlTableArrayEnsure(unsigned int count)
{
    unsigned int result = count;
    unsigned int v5 = g_xmlTableArrayCapacity;
    if (g_xmlTableArrayCapacity < count)
    {
        if (g_xmlTableArrayCapacity == 0)
            v5 = 1;
        for (; v5 < count; v5 *= 2)
            ;
    }
    if (v5 > g_xmlTableArrayCapacity)
    {
        DWORD *newArray = (DWORD *)XmlHeapAlloc(4u * v5);
        if (g_xmlTableArrayCount > 0)
            memcpy(newArray, (const void *)g_xmlTableArrayBuffer, 4u * g_xmlTableArrayCount);
        XmlHeapFree((void *)g_xmlTableArrayBuffer);
        result = count;
        g_xmlTableArrayBuffer = (unsigned int)newArray;
        g_xmlTableArrayCapacity = v5;
    }
    g_xmlTableArrayCount = result;
    return result;
}


// sub_17E4300 (0x17E4300 - 0x17E4319) / the initial-table path: a fresh
// 16-byte table header with `capacity` capacity.
static XmlStringTable *XmlStringTableCreate(unsigned int capacity)
{
    XmlStringTable *table = (XmlStringTable *)XmlHeapAlloc(16);
    if (table == 0)
        return 0;
    table->vftable = 0;                                 // the CStringHashMap vftable (unused)
    table->capacity = capacity;
    table->buffer  = (unsigned int)XmlHeapAlloc(4u * capacity);
    table->count   = 0;
    memset((void *)table->buffer, 0, 4u * capacity);
    return table;
}


// sub_17E4C30 (0x17E4C30 - 0x17E4D00): hash + insert the string into the
// table, returning the bucket index. Reuses the existing node when the
// string is already present (linear probing, _mbscmp-matched).
static unsigned int XmlTableInsertString(XmlStringTable *table, const char *src)
{
    unsigned int hash = 0x811C9DC5u;
    for (const char *i = src; *i != 0; ++i)
        hash = hash * 0x1000193u ^ (unsigned char)*i;
    unsigned int capacity = table->capacity;
    unsigned int bucket = hash & (capacity - 1);
    DWORD *buffer = (DWORD *)table->buffer;

    bool found = false;
    if (buffer[bucket] != 0)
    {
        // slot occupied: linear probe for the string
        while (_mbscmp((const unsigned char *)((DWORD *)buffer[bucket]) + 4,
                       (const unsigned char *)src) != 0)
        {
            bucket = (bucket + 1) & (capacity - 1);
            if (buffer[bucket] == 0)
                break;
        }
        if (buffer[bucket] != 0)
            found = true;                              // string found -- reuse it
    }
    if (found)
        return bucket;

    unsigned int len = (unsigned int)strlen(src);
    unsigned int nodeSize = len + 5;
    DWORD *node = 0;
    if (nodeSize >= 0x200u)
        node = (DWORD *)XmlHeapAlloc(nodeSize);
    else
        node = (DWORD *)XmlPoolAlloc(g_xmlStringPool, nodeSize);
    if (node == 0)
        return bucket;

    node[0] = len + 1;                                  // the counted length (incl. the null)
    memcpy_s(node + 1, nodeSize - 4, src, len + 1);
    buffer[bucket] = (unsigned int)node;
    table->count++;
    return bucket;
}


// sub_17E4D10 (0x17E4D10 - 0x17E4DF8): intern a string in the global table
// and write the 32-bit handle to [outHandle].
extern void InternXmlString(DWORD *outHandle, const char *src)
{
    if (g_byte_1E2C730 == 0)
    {
        InitializeCriticalSection(&g_stru_1E2C718);
        g_byte_1E2C730 = 1;
    }
    EnterCriticalSection(&g_stru_1E2C718);

    DWORD count = g_xmlTableCount;
    DWORD tableIndex = 0;
    XmlStringTable *table = 0;

    if (count != 0)
    {
        tableIndex = count - 1;
        table = (XmlStringTable *)((unsigned int *)g_xmlTableArrayBuffer)[tableIndex];
        // overflow check: [table+0xC] > (2 * capacity) * 0xAAAAAAAB / 2^32 / 2
        unsigned __int64 product = (unsigned __int64)2863311531u * (unsigned __int64)(table->capacity * 2u);
        unsigned int threshold = (unsigned int)((product >> 32) >> 1);
        if (table->count > threshold)
        {
            // grow: a fresh 2x-capacity table + one more array slot
            XmlStringTable *newTable = XmlStringTableCreate(table->capacity * 2u);
            XmlTableArrayEnsure(count + 1);
            ((unsigned int *)g_xmlTableArrayBuffer)[count] = (unsigned int)newTable;
            tableIndex = count;
            table = newTable;
        }
    }
    else
    {
        // initial: a fresh 0x4000-bucket table + one array slot
        table = XmlStringTableCreate(0x4000u);
        XmlTableArrayEnsure(1);
        ((unsigned int *)g_xmlTableArrayBuffer)[0] = (unsigned int)table;
        tableIndex = 0;
    }

    if (table != 0)
    {
        DWORD bucket = XmlTableInsertString(table, src);
        *outHandle = (tableIndex << 24) | (bucket & 0xFFFFFF);
    }
    else
    {
        *outHandle = tableIndex << 24;
    }

    LeaveCriticalSection(&g_stru_1E2C718);
}


// sub_17E4350 (0x17E4350 - 0x17E438A): resolve an interned XML string handle
// [NOT byte-identical] placement-dependent (relative calls to EnterCriticalSection
// and LeaveCriticalSection) + the inter-section globals the intern-table machinery
// mutates (0x1E2C738 table-array struct, 0x1E2C740 historical count, 0x1E2C718
// critical section).  The handle is (tableIndex << 24) | bucket: the high byte
// selects the table struct in the global table-array, the low 24 bits the bucket
// index inside that table's buffer; the returned pointer is the string bytes in
// the node (node[0] is the counted length, so the string starts at node + 4).
extern const char *ResolveXmlString(DWORD *handle)
{
    if (g_byte_1E2C730 == 0)
    {
        InitializeCriticalSection(&g_stru_1E2C718);
        g_byte_1E2C730 = 1;
    }
    EnterCriticalSection(&g_stru_1E2C718);

    const char *result = "";
    unsigned int tableIndex = handle[0] >> 24;
    if (g_xmlTableArrayBuffer != 0 && tableIndex < g_xmlTableArrayCount)
    {
        XmlStringTable *table = (XmlStringTable *)((unsigned int *)g_xmlTableArrayBuffer)[tableIndex];
        if (table != 0 && table->buffer != 0)
        {
            DWORD node = (unsigned int)((DWORD *)table->buffer)[handle[0] & 0xFFFFFFu];
            if (node != 0)
                result = (const char *)((DWORD *)node + 1);  // skip the counted-length dword (node[0])
        }
    }

    LeaveCriticalSection(&g_stru_1E2C718);
    return result;
}



// sub_775E10 (0x775E10 - 0x775EDA): read the DetailSettings section's paths
extern void ReadDetailOptionSection(void *stream, F3SharedBuffer *key, void *dest)
{
    const F3CXMLReadStreamVT *vt = (const F3CXMLReadStreamVT *)*(void **)stream;
    if (vt->enterElement(stream, GetSlotString((F3SharedBuffer **)&key)) != 0)
    {
        void *node = vt->currentNode(stream);
        while (node != 0)
        {
            F3OptionReaderRegion region;
            region.block = 0;
            InternXmlString(&region.pathObj[0], "");   // sub_17E4D10(&region.pathObj, "")
            region.pathObj[1] = 0;
            vt->readPath(stream, &region);             // vt[4]: the path string
            SetSharedSlot(&region.block, (const char *)node, -1);
            SetSaveGamePath((F3SharedBuffer **)FindDetailOptionValue((F3OptionMap *)dest, &region.block),
                            ResolveXmlString(region.pathObj));
            ReleaseSharedSlot(&region.block);
            vt->nextSibling(stream);
            node = vt->currentNode(stream);
        }
        vt->nextSibling(stream);
    }
    ReleaseSharedSlot((F3SharedBuffer **)&key);
}
