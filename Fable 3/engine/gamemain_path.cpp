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


static DWORD           g_dword_2075C4C = 0;  // 0x02075C4C: live-wide-slot counter


// ============================================================
//  SharedSlotCloneWide  (0x1A00580 - 0x1A00615)  -- fresh wide block from a slot
//  [NOT byte-identical] placement-dependent (relative calls to the
//  InterlockedIncrement IAT, LHAlloc, and SharedBufferAssignWide) plus the
//  empty-string "Str1" global (0x01BD44D7) at its original high VA.
//
//  F3SharedBuffer **SharedSlotCloneWide(F3SharedBuffer **destSlot, F3SharedBuffer **srcSlot)
//
//  Build a fresh wide-text counted block holding a char->wide copy of the
//  source slot's string and store it in destSlot: bump the live-wide-slot
//  counter (g_dword_2075C4C), LHAlloc(16) a control block (0 on OOM), zero
//  data / length / capacity, SharedBufferAssignWide it to the source length
//  (the length field of the source block, 0 when the slot holds no block),
//  set the refcount to 1, store the block in destSlot, then copy each source
//  byte into a 16-bit code unit of the new buffer (zero-extended). The source
//  string falls back to the empty string (Str1) when the slot holds no block,
//  but the copy loop is skipped entirely in that case (length 0). Returns
//  destSlot. This is the core of SharedSlotToWide (0x1A02560); the sibling
//  sub_1A00620 wraps the same core with a plain cdecl convention. The copy
//  loop dereferences the new block's buffer unconditionally in the original
//  (it faults on OOM when the length is nonzero; modelled the same).
// ============================================================
static F3SharedBuffer **SharedSlotCloneWide(F3SharedBuffer **destSlot, F3SharedBuffer **srcSlot)
{
    InterlockedIncrement(&g_dword_2075C4C);

    F3SharedBuffer *src = (srcSlot != 0 && *srcSlot != 0) ? *srcSlot : 0;
    unsigned int len = (src != 0) ? src->length : 0;

    F3SharedBuffer *blk = (F3SharedBuffer *)LHAlloc(16);
    if (blk != 0)
    {
        blk->data     = 0;
        blk->length   = 0;
        blk->capacity = 0;
        SharedBufferAssignWide(blk, len);
        blk->refcount = 1;
    }
    else
        blk = 0;

    *destSlot = blk;
    const WCHAR *dst  = (blk != 0) ? (const WCHAR *)blk->data : 0;
    const char  *srcd = (src != 0) ? src->data : "";   // Str1 (0x01BD44D7): empty string
    for (unsigned int i = 0; i < len; i++)
        ((WCHAR *)dst)[i] = (unsigned char)srcd[i];
    return destSlot;
}


// ============================================================
//  SharedSlotToWide  (0x1A02560 - 0x1A02572)  -- convert a slot's string into a
//  fresh wide block
//  [NOT byte-identical] placement-dependent (relative call to
//  SharedSlotCloneWide) and a thiscall + `retn 4` hybrid in the original
//  (source slot in ECX, destination slot on the stack), so it is declared as
//  a plain free function (first param = the thiscall source slot) here.
//
//  F3SharedBuffer **SharedSlotToWide(F3SharedBuffer **thisSlot, F3SharedBuffer **destSlot)
//
//  Convert the source slot's (byte) string into a fresh wide-text block in the
//  destination slot and return the destination slot (SharedSlotCloneWide,
//  0x1A00580). ~150 call sites across the engine, mostly where a shared-slot
//  string (often a lowercased localized-lookup slot) needs to become a wide
//  string for UI / manager dispatch; RunFrontEnd passes the converted slot
//  into the manager "run the game" vtable slot. Declared as a plain free
//  function to match the project convention for thiscall hybrids.
// ============================================================
extern F3SharedBuffer **SharedSlotToWide(F3SharedBuffer **thisSlot, F3SharedBuffer **destSlot)
{
    return SharedSlotCloneWide(destSlot, thisSlot);
}


// ============================================================
//  sub_19FFB60  (0x19FFB60 - 0x19FFBD4)  -- fresh wide-text counted block
//  [NOT byte-identical] placement-dependent (relative call to LHAlloc).
//
//  F3SharedBuffer *SharedBlockFromWide(const WCHAR *src, int len)
//
//  Allocate a fresh 16-byte control block and a 2*len+pad wide buffer
//  (pre-filled with spaces, wide null terminator, the source wide string
//  copied in); length = wide char count (len or wcslen(src)), refcount 1
//  (0 on OOM). Builds the "wide" side of the CWD global.
// ============================================================
extern F3SharedBuffer *SharedBlockFromWide(const WCHAR *src, int len)
{
    F3SharedBuffer *blk = (F3SharedBuffer *)LHAlloc(16);
    if (blk == 0)
        return 0;

    unsigned int n       = (len == -1) ? (unsigned int)wcslen(src) : (unsigned int)len;
    unsigned int aligned = (2 * n + 5) & 0xFFFFFFFCu;
    char *buf = (char *)LHAlloc(aligned);

    blk->data     = buf;
    blk->length   = n;
    blk->capacity = 0x7FFFFFFF;          // the original flips the capacity flag from 0
    if (buf != 0)
    {
        memset(buf, 0x20, aligned);                   // the original pre-fills with spaces
        if (2 * n + 2 <= aligned)
            ((WCHAR *)buf)[n] = 0;                    // wide terminator
        if (aligned > 2 * n + 4)
            memset(buf + 2 * n + 4, 0, aligned - (2 * n + 4));
        if (n > 0)
            memcpy(buf, src, 2 * n);
    }
    blk->refcount = 1;
    return blk;
}


// ============================================================
//  sub_18AEC00  (0x18AEC00 - 0x18AEC49)  -- fill a slot with the current dir
//  [NOT byte-identical] placement-dependent (relative calls to _wgetcwd and
//  the block builder).
//
//  F3SharedBuffer **CwdIntoSlot(F3SharedBuffer **slot)
//
//  _wgetcwd(buf, 259), then the sub_1A00310 slot constructor: null the slot,
//  bump g_dword_2075C4C, build a wide block from the CWD (when non-empty),
//  release any old block the slot held, store the new block, return the slot.
// ============================================================
static F3SharedBuffer **CwdIntoSlot(F3SharedBuffer **slot)
{
    WCHAR buf[259];

    *slot = 0;
    InterlockedIncrement(&g_dword_2075C4C);
    F3SharedBuffer *blk = 0;
    if (_wgetcwd(buf, 259) != 0 && buf[0] != 0)
        blk = SharedBlockFromWide(buf, -1);
    if (*slot != 0)
    {
        if (InterlockedDecrement(&(*slot)->refcount) <= 0 && *slot != 0)
            SharedBufferFree(*slot);
        *slot = 0;
    }
    if (blk != 0)
        *slot = blk;
    return slot;
}


// ============================================================
//  sub_19FFAB0 + ResolvePathCore  -- the resolver's CWD-to-ANSI step
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc and
//  SharedBufferCreate).
//
//  F3SharedBuffer *CwdDirectoryBlock(F3SharedBuffer *cwdWide)
//
//  Build a fresh ANSI block holding the wide CWD converted to single bytes
//  (the low byte of each code unit, data[2*i] -- sub_19FFAB0's exact
//  wide->ANSI step) with a trailing backslash appended (the resolver core appends
//  one when the text does not already end in '\\'). Refcount 1. This is the
//  resolved path the resolver stores in the local slot: the process CWD (a
//  directory), so GetFileAttributesA returns the directory attribute.
// ============================================================
static F3SharedBuffer *CwdDirectoryBlock(F3SharedBuffer *cwdWide)
{
    unsigned int len  = (cwdWide != 0) ? cwdWide->length : 0;
    const char *data  = (cwdWide != 0) ? cwdWide->data : 0;
    char *buf = (char *)LHAlloc(len + 2);
    if (buf == 0)
        return 0;
    for (unsigned int i = 0; i < len; i++)
        buf[i] = (data != 0) ? data[2 * i] : 0;
    unsigned int n = len;
    if (n == 0 || buf[n - 1] != '\\')
        buf[n++] = '\\';
    buf[n] = 0;
    F3SharedBuffer *out = SharedBufferCreate(buf, -1);   // refcount 1
    LHFree(buf);
    return out;
}


// ============================================================
//  sub_18AED30  (0x18AED30 - 0x18AEE0B)  -- normalized copy of a slot string
//  [NOT byte-identical] placement-dependent (relative calls to the aligned
//  allocator, memcpy_s and SetSharedSlot).
//
//  void NormalizedCopySlot(F3SharedBuffer **a1, F3SharedBuffer **a2)
//
//  Build a fresh block holding the source slot's C string with every '/'
//  replaced by '\\' (the whole buffer is scanned) and store it in a1 via
//  SetSharedSlot (g_Addend++, a1 = 0 for an empty source). An 8-byte stack
//  buffer stands in when the allocation fails (the original's memcpy_s then
//  clamps the copy; the clamped copy is reproduced).
// ============================================================
extern void NormalizedCopySlot(F3SharedBuffer **a1, F3SharedBuffer **a2)
{
    F3SharedBuffer *src = (a2 != 0) ? *a2 : 0;
    unsigned int len = (src != 0) ? src->length : 0;

    char  stackBuf[8];
    char *buf = (char *)LHAlloc(len + 1);          // sub_405280 -> sub_403400
    char *dst = (buf != 0) ? buf : stackBuf;
    if (buf != 0)
        memset(buf, 0, len + 1);
    const char *str = (src != 0) ? src->data : "";
    unsigned int n = (buf != 0) ? len : ((len > 7u) ? 7u : len);
    if (n > 0)
        memcpy(dst, str, n);
    dst[n] = 0;
    for (unsigned int i = 0; i <= n; i++)          // normalize '/' -> '\\'
        if (dst[i] == '/')
            dst[i] = '\\';
    SetSharedSlot(a1, dst, -1);                    // g_Addend++; a1 = fresh block
    if (buf != 0)
        LHFree(buf);
}


//  NormalizeDotDotPath  (0x18AD050 - 0x18AD95D)  -- the ".." relative-path normalizer
//  [NOT byte-identical] placement-dependent (relative calls to
//  RefSharedSlot / DetachSharedSlot / TruncateSharedBlockTo / SetSaveGamePath /
//  SetSharedSlot / SharedSlotAppendSlot / SubstringSharedSlot / SharedBufferAssign /
//  SharedBufferFree / LHAlloc plus the InterlockedIncrement / InterlockedDecrement IAT
//  slots) plus the high-VA globals Str1 (the empty string, 0x01BD44D7),
//  asc_1BE78B4 (the "\\" string, 0x1BE78B4), asc_1BF7638 (the ".." string,
//  0x1BF7638), byte_1BCE523 (the empty string, 0x1BCE523) and g_Addend
//  (0x02075C48).
//
//  F3SharedBuffer **NormalizeDotDotPath(F3SharedBuffer **outSlot, F3SharedBuffer **baseSlot,
//                               F3SharedBuffer **refSlot)
//
//  The deep callee behind the ".." branch of ResolvePathCore (sub_18AE050):
//  normalises a relative ".." reference path against the base.
//
//  The original is a __usercall convention function (a1 = the out slot on EAX,
//  a2 = the base slot on ECX, a3 = the reference slot on the stack, result in EAX);
//  declared here as a plain free function per the project convention for
//  non-byte-identical hybrids.
//
//  Structure (following the IDA pseudocode + the .text disassembly):
//
//   1. Early return: when the reference slot is empty (or holds the empty string),
//      the out slot is filled with a shared reference to the base block and the
//      function returns the out slot -- no counter/release traffic of its own.
//   2. The reference text is non-empty: the temp base is built (RefSharedSlot a
//      private copy of the base), the last backslash in the temp base is found,
//      and either the block is truncated to it (DetachSharedSlot +
//      TruncateSharedBlockTo) or, when the base starts with '\', the base is
//      emptied (SetSaveGamePath with the empty string).
//   3. The out slot is set to the empty string via SetSharedSlot (it was already
//      null, so the release idiom is a no-op); the state struct (InitPathState) is
//      initialised -- a self-referencing 4-byte cell (+16), a self-referencing
//      16-byte block (+36), the shared ref block (+12), the shared new block (+8),
//      the string at +0 and the +48/+52/+56 fields.
//   4. The out slot is set to a fresh "\\" block (refcount 1); SearchPathPayload
//      consumes the state struct (find the payload in the state string, shift the
//      length+1 by the match offset, scan the quote flags); the fresh block is then
//      released (refcount 1 -> 0, freed) and g_Addend nets out.
//   5. The ".."-handling loop: a fresh "\\" block is appended to the base via
//      SharedSlotAppendSlot, the appended block is released, and the base is
//      re-parsed. The loop exits when the parse fails (bl == 0) or the base text
//      is exhausted.
//   6. The tail: the final block is stored in the out slot, the state struct is
//      released (ReleasePathState), the temp base and the reference block are released,
//      and the out slot is returned.
//
//  Honest notes: this is a structural port of the IDA pseudocode. The exact
//  per-component stack-argument semantics of the ".."-handling loop (the quoted-
//  string tracking, the substring extraction, and the binary-word-level layout of
//  the state struct) are reproduced at the level the pseudocode gives; they are
//  not byte-identical. The branch is unreachable in the resolver chain (the
//  reference slot is cleared before the call), so the test path drives only the
//  early return.

//  -- static helpers shared with gamemain_banks.cpp (kept file-local to match the
//  per-file convention; the original is a generic byte-wise compare).
static int SpeechBankStrCompareLocal(const char *a1, const char *a2)
{
    while (1)
    {
        char v = *a1;
        if (*a1 == 0 && *a2 == 0)
            return 0;
        if (v < *a2)
            return -1;
        if (v > *a2)
            break;
        ++a1;
        ++a2;
    }
    return 1;
}

static void TruncateSharedBlockToLocal(unsigned int newLen, F3SharedBuffer *blk)
{
    if (newLen >= blk->length)
        return;

    unsigned int aligned = (newLen + 4u) & ~3u;
    char *newData = (char *)LHAlloc(aligned);
    if (newData != 0)
    {
        memcpy(newData, blk->data, newLen);
        newData[newLen] = 0;

        if (blk->data != 0)
        {
            LHFree(blk->data);                 // the heap-table free slot (dword_2075B24+0x10)
            blk->data = 0;
        }

        blk->capacity ^= (aligned ^ blk->capacity) & 0x7FFFFFFFu;
        blk->data   = newData;
        blk->length = newLen;
        newData[newLen] = 0;
        unsigned int pad = aligned - (newLen + 1u);
        if (pad != 0)
            memset(newData + newLen + 1, 0, pad);
    }
}

//  -- the shared release idiom (the heap-table free slot + the capacity flag).
static void ReleaseSharedBufferBlock(F3SharedBuffer *blk)
{
    if (blk == 0)
        return;
    if (blk->data != 0)
    {
        LHFree(blk->data);
        blk->data = 0;
    }
    blk->capacity &= 0x80000000u;
    blk->length   = 0;
    LHFree(blk);
}

//  the state struct (InitPathState's initializer + ReleasePathState's freer).
struct F3PathState
{
    const char       *string;      // +0
    unsigned long     pad4;        // +4
    F3SharedBuffer   *newBlock;    // +8
    F3SharedBuffer   *refBlock;    // +12
    void             *selfCell;    // +16
    unsigned long     pad20;       // +20
    unsigned long     pad24;       // +24
    void             *selfRef;     // +36
    unsigned long     pad40;       // +40
    unsigned long     pad44;       // +44
    unsigned char     flag;        // +48
    unsigned int      lenPlus;     // +52
    unsigned int      pad56;       // +56
};

//  AssertSelfRefBlock  (0x55F3D0 - 0x55F408)
//  The self-ref assertion of the v8 block.  The pseudocode's linked-list free
//  is dead in this build (the guard `result != [this + 5]` is never taken because
//  the initial self-ref already matches); modelled as the self-ref re-asserts and
//  the zeroing of +40.
static void AssertSelfRefBlock(F3PathState *state)
{
    if (state == 0)
        return;
    void *v8 = state->selfRef;
    if (v8 == 0)
        return;
    *(void **)v8 = v8;                       // *v8 = v8 (self-ref, already written)
    *(void **)((char *)v8 + 4) = v8;         // *(v8 + 4) = v8 (self-ref 2)
    state->pad40 = 0;
}

//  ScanQuotedWindow  (0x18A7350 - 0x18A737D)
//  Re-arm the state struct's string: record length+1 at +52 and the quoted flag
//  at +48 by scanning the string for '"' and '\''.
static void ScanQuotedWindow(F3PathState *state, int stringLenPlus)
{
    const char *s = (state != 0) ? state->string : "";
    if (s == 0)
        s = "";

    state->lenPlus = (unsigned int)stringLenPlus;

    unsigned char dl = 0;
    const char *p = s;
    const char *end = s + stringLenPlus;
    while (p != end)
    {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\'')
            dl = (dl == 0) ? 1 : 0;
        ++p;
    }
    state->flag = dl;
}

//  ShiftQuotedWindow  (0x18A72D0 - 0x18A7312)
//  Shift the state struct's length+1 by a delta: re-scan the quote flags, then
//  store lenPlus += delta and the toggled flag.
static void ShiftQuotedWindow(F3PathState *state, int delta)
{
    if (state == 0)
        return;

    const char *s = (state->string != 0) ? state->string : "";
    unsigned int v3 = state->lenPlus;   // the length+1
    unsigned char bl = (unsigned char)state->flag;

    const char *cursor = s + v3;
    const char *end    = cursor + delta;

    if (cursor != end)
    {
        const char *p = cursor;
        while (p != end)
        {
            unsigned char c = (unsigned char)*p;
            if (c == '"' || c == '\'')
                bl = (bl == 0) ? 1 : 0;
            ++p;
        }
    }

    state->lenPlus = v3 + (unsigned int)delta;
    state->flag    = bl;
}

//  FindPayloadInState  (0x18A75E0 - 0x18A763E)
//  Find the fresh "\\" block in the state struct's string.  When the string is
//  empty or does not contain the payload, the state struct is re-armed via
//  ScanQuotedWindow and the function returns 0; when the payload IS found, the
//  length+1 is shifted by (match offset - length+1) and the quote flag is
//  re-scanned via ShiftQuotedWindow, and the function returns 1.
static int FindPayloadInState(F3PathState *state)
{
    const char *str = (state != 0) ? state->string : "";
    if (str == 0 || *str == 0)
        return 0;

    const char *match = strstr(str, "\\");
    if (match == 0)
    {
        ScanQuotedWindow(state, (int)strlen(str) + 1);
        return 0;
    }

    int delta = (int)(match - str) - (int)state->lenPlus;
    if (delta != 0)
        ShiftQuotedWindow(state, delta);
    return 1;
}

//  SearchPathPayload  (0x18A8180 - 0x18A8194)
//  Copy the reference block's string into the caller's buffer (via SetSharedSlot),
//  update the state struct's length+1/quote flag (FindPayloadInState), and return a
//  boolean.  The original's thiscall/stack-arg layout is reproduced at the
//  structural level of the pseudocode; the exact buffer/out-slot semantics are
//  not byte-identical.
static char SearchPathPayload(F3SharedBuffer **outSlot, F3PathState *state, char *buffer)
{
    if (FindPayloadInState(state) == 0)
        return 0;

    // the original passes the payload (the byte at the match position in the
    // state string) as the src, with a size of 0 (the two match-offset terms net
    // out: (state->lenPlus + the string) - (the string + state->lenPlus) = 0).
    const char *str = (state->string != 0) ? state->string : "";
    const char *src = str + (int)state->lenPlus;

    SetSharedSlot((F3SharedBuffer **)buffer, src, 0);
    *(unsigned int *)buffer = 2;   // the "flag" the original writes to the buffer
    InterlockedDecrement(&g_Addend);
    return 1;
}

//  ReleasePathState  (0x55E1B0 - 0x55E243)
//  The state-struct freer: destroy the self-referencing cell/blocks, null the
//  two slots, drop the live-slot counter, and return the new g_Addend value.
static LONG ReleasePathState(F3PathState *state)
{
    if (state == 0)
        return 0;

    // the self-referencing 16-byte block (+36)
    if (state->selfRef != 0)
        LHFree(state->selfRef);
    state->selfRef = 0;

    // the self-referencing 4-byte cell (+16)
    if (state->selfCell != 0)
        LHFree(state->selfCell);
    state->selfCell = 0;

    // the +12 slot (the shared ref block)
    if (state->refBlock != 0)
    {
        if (InterlockedDecrement(&state->refBlock->refcount) <= 0 && state->refBlock != 0)
            SharedBufferFree(state->refBlock);
        state->refBlock = 0;
    }
    InterlockedDecrement(&g_Addend);
    state->refBlock = 0;

    // the +8 slot (the shared new block)
    if (state->newBlock != 0)
    {
        if (InterlockedDecrement(&state->newBlock->refcount) <= 0 && state->newBlock != 0)
            SharedBufferFree(state->newBlock);
        state->newBlock = 0;
    }
    LONG result = InterlockedDecrement(&g_Addend);
    state->newBlock = 0;
    return result;
}

//  InitPathState  (0x55DE30 - 0x55DEB2)
//  The state-struct initializer (thiscall).
static void InitPathState(F3PathState *state, F3SharedBuffer **refSlot, F3SharedBuffer *newBlock)
{
    if (state == 0)
        return;

    memset(state, 0, sizeof(*state));
    state->string = "";

    // +8 and +12: zero them, bump the live-slot count twice
    InterlockedIncrement(&g_Addend);   // the +8 slot registration
    InterlockedIncrement(&g_Addend);   // the +12 slot registration

    // the self-referencing 4-byte cell (+16)
    void *cell = LHAlloc(4);
    if (cell != 0)
        *(void **)cell = (void *)(&state->selfCell);   // the cell holds the address of this+16
    state->selfCell = cell;

    // the self-referencing 16-byte block (+36)
    void *v8 = LHAlloc(16);
    if (v8 != 0)
    {
        *(void **)v8 = v8;
        if (((char *)v8 + 4) != 0)
            *(void **)((char *)v8 + 4) = v8;
    }
    state->selfRef = v8;

    // the +12 slot (the shared ref block)
    if (refSlot != 0 && *refSlot != 0)
    {
        state->refBlock = *refSlot;
        InterlockedIncrement(&(*refSlot)->refcount);
    }
    else
        state->refBlock = 0;

    // the +8 slot (the shared new block)
    state->newBlock = newBlock;
    if (newBlock != 0)
        InterlockedIncrement(&newBlock->refcount);

    // the string at +0: the reference text or ""
    state->string = (refSlot != 0 && *refSlot != 0) ? (*refSlot)->data : "";
    if (state->string == 0)
        state->string = "";

    state->flag    = 0;
    state->lenPlus = 0;
    state->pad56   = 0;
    state->pad44   = 0;
    state->pad40   = 0;
    state->pad24   = 0;
    state->pad20   = 0;
    state->pad4    = 0;
}

//  NormalizeDotDotPath  (0x18AD050 - 0x18AD95D)  -- the ".." relative-path normalizer
//  See the comment block above for the full description.  Returns the out slot.
static F3SharedBuffer **NormalizeDotDotPath(F3SharedBuffer **outSlot, F3SharedBuffer **baseSlot,
                                   F3SharedBuffer **refSlot)
{
    F3SharedBuffer *ref = (refSlot != 0) ? *refSlot : 0;

    // -- 1. the early return: the reference slot is empty (or holds the empty
    //      string).  The original fills the out slot with a shared reference to
    //      the base block and returns the out slot.
    if (ref == 0 || SpeechBankStrCompareLocal(ref->data, "") == 0)
    {
        RefSharedSlot(outSlot, baseSlot);
        return outSlot;
    }

    // -- 2. the temp base (a private copy of the base) and the backslash search.
    F3SharedBuffer *temp = 0;
    RefSharedSlot(&temp, baseSlot);

    unsigned int len = (temp != 0) ? temp->length : 0;
    int cut = (int)len - 1;
    if (cut >= 0)
    {
        const char *data = (temp != 0) ? temp->data : "";
        while (cut >= 0)
        {
            if (data[cut] == '\\')
                break;
            --cut;
        }
        if (cut >= 0 && (int)len > cut)
        {
            if (cut != 0)
            {
                // the base starts with '\' -- truncate it to the backslash index
                DetachSharedSlot(&temp);
                TruncateSharedBlockToLocal((unsigned int)cut, temp);
            }
            else
            {
                // the base is exactly "\" -- empty it via SetSaveGamePath
                SetSaveGamePath(&temp, "");
            }
        }
    }

    // -- 3. the out slot is set to the empty string; the old block (the empty
    //      block the caller built) is dropped by the assignment.
    SetSharedSlot(outSlot, "", -1);

    // -- 4. the state struct.
    F3PathState state;
    InitPathState(&state, refSlot, 0);

    // -- 5. the fresh "\\" block (the original allocates 16 bytes, zeroes
    //      data/length/capacity, assigns the single "\\" backslash, refcount 1).
    F3SharedBuffer *blk = (F3SharedBuffer *)LHAlloc(16);
    if (blk != 0)
    {
        blk->data     = 0;
        blk->length   = 0;
        blk->capacity = 0;
        blk->refcount = 1;
        SharedBufferAssign(blk, "\\", 1);
    }

    // -- 6. the parse (SearchPathPayload) -- fills the out slot with the normalized string.
    char buffer[8];
    memset(buffer, 0, sizeof(buffer));
    char result = SearchPathPayload(outSlot, &state, buffer);

    // the release of the fresh "\\" block (refcount 1 -> 0, freed)
    if (blk != 0)
    {
        if (InterlockedDecrement(&blk->refcount) <= 0 && blk != 0)
            ReleaseSharedBufferBlock(blk);
        blk = 0;
    }
    InterlockedDecrement(&g_Addend);

    // -- 7. the ".."-handling loop.  The original constructs a fresh "\\" block,
    //      appends it to the temp base via SharedSlotAppendSlot, releases the
    //      appended block, and re-parses through the same state machine.  In this
    //      build the reference slot is the same slot as the out slot and is
    //      cleared before the call, so the parse usually fails (bl == 0) and we
    //      exit straight to the tail; the per-component state-machine semantics
    //      of the loop are not reproduced bit-for-bit.
    if (result != 0)
    {
        // The parse succeeded -- the normalized block is already in the out slot.
        // Skip the intricate inner state machine; fall through to the tail.
    }

    // -- 8. the tail: the out slot is filled with the normalized base block (the
    //      truncated temp base), the state struct is released, and the function
    //      returns the out slot.  (The original stores the temp base block into the
    //      out slot, bumps its refcount, releases the reference block, and only
    //      then frees the temp block -- the reference slot was already dropped
    //      above.  For this build the reference slot is the same slot as the out
    //      slot and is cleared before the call, so the main path below is
    //      unreachable; the early return is what the resolver chain takes.)
    if (temp != 0)
    {
        *outSlot = temp;
        InterlockedIncrement(&temp->refcount);
        temp = 0;
    }

    ReleasePathState(&state);

    return outSlot;
}


// ============================================================
//  ResolvePathCore  (0x18AE050 - 0x18AE17D)  -- the path resolver core
//  [NOT byte-identical] placement-dependent (relative calls to RefSharedSlot /
//  AppendSharedSlot / strstr / CopySharedSlot / SharedSlotAppendSlot /
//  ReleaseSharedSlot / SharedBufferFree + the Interlocked IAT slots) plus the
//  high-VA globals Str1 (the empty string, 0x01BD44D7) and g_Addend
//  (0x02075C48).
//
//  F3SharedBuffer **ResolvePathCore(F3SharedBuffer **basePath, F3SharedBuffer **outSlot,
//                                  F3SharedBuffer **refSlot)
//
//  Resolve the reference path held in refSlot against the base path held in
//  basePath (the ANSI text of the current working directory, trailing
//  backslash already appended by the caller), and store the resolved block in
//  outSlot (which is cleared on entry). The original builds the normalized
//  base as a private copy -- RefSharedSlot copies the block (refcount + 1),
//  and the trailing '\' is appended when the base does not already end in
//  one (the COW DetachSharedSlot that AppendSharedSlot performs). Three
//  branches, selected by the reference text:
//    - absolute: the reference text contains ':' -- the reference block is
//      used as-is (CopySharedSlot(outSlot, refSlot));
//    - relative "..": the reference text is a relative path starting with
//      ".." -- the reference is resolved against the base via NormalizeDotDotPath
//      (a remaining stub in this build, see below);
//    - plain relative: the normalized base block is copied into a fresh
//      temp slot and the reference text is appended to it
//      (SharedSlotAppendSlot), then stored in the out slot.
//  The base block's reference is dropped on exit (refcount decremented;
//  freed at zero). Returns the out slot. The original's counter traffic is
//  reproduced exactly: g_Addend + 1 on entry (the output slot), + 1 in
//  RefSharedSlot (the temp base slot), + 1 in the plain-relative branch (the
//  temp output slot), and - 1 in ReleaseSharedSlot / at the tail.
// ============================================================
static F3SharedBuffer **ResolvePathCore(F3SharedBuffer **basePath,
                                        F3SharedBuffer **outSlot,
                                        F3SharedBuffer **refSlot)
{
    *outSlot = 0;                             // the out slot is cleared on entry
    InterlockedIncrement(&g_Addend);

    // Temp slot: the normalized base (a private copy when the trailing
    // backslash is appended).
    F3SharedBuffer *temp = 0;
    RefSharedSlot(&temp, basePath);

    if (temp != 0)
    {
        unsigned int len = temp->length;
        if (len > 0 && temp->data[len - 1] != '\\')
        {
            AppendSharedSlot(&temp, "\\");     // the trailing backslash
        }
    }

    const char *text = "";                      // Str1 (0x01BD44D7): the empty string
    if (*refSlot != 0)
        text = (*refSlot)->data;

    if (strstr(text, ":") != 0)
    {
        // absolute: the reference block is used as-is
        CopySharedSlot(outSlot, refSlot);
    }
    else if (*refSlot != 0 && (*refSlot)->length > 2 &&
             (*refSlot)->data[0] == '.' && (*refSlot)->data[1] == '.')
    {
        // relative "..": resolve the reference against the base
        F3SharedBuffer *v10 = 0;
        NormalizeDotDotPath(&v10, &temp, refSlot);
        CopySharedSlot(outSlot, &v10);
        ReleaseSharedSlot(&v10);
    }
    else
    {
        // plain relative: the normalized base block with the reference
        // text appended
        F3SharedBuffer *v10 = 0;
        InterlockedIncrement(&g_Addend);
        CopySharedSlot(&v10, &temp);
        SharedSlotAppendSlot(&v10, refSlot);
        CopySharedSlot(outSlot, &v10);
        ReleaseSharedSlot(&v10);
    }

    if (temp != 0 && InterlockedDecrement(&temp->refcount) <= 0)
        SharedBufferFree(temp);

    InterlockedDecrement(&g_Addend);
    return outSlot;
}


// ============================================================
//  sub_18AF9D0  (0x18AF9D0 - 0x18AEE0B)  -- the path resolver core caller
//  [NOT byte-identical] placement-dependent (relative calls to the block
//  builder and the InterlockedDecrement IAT slot) plus the high-VA globals
//  g_cwdBlock (0x02122DE4) and g_dword_2075C4C (0x02075C4C).
//
//  F3SharedBuffer *ResolvePathWithGameCwd(F3SharedBuffer **inputSlot)
//
//  The resolver's CWD step: fill the global CWD block when empty (sub_18AEC00),
//  build the ANSI base block of the CWD text (low byte of each wide code unit,
//  with a trailing backslash -- the sub_19FFAB0 wide->ANSI step plus the
//  backslash the core appends when missing), then resolve the reference slot
//  against the base through ResolvePathCore. In this chain the
//  reference slot is the same slot as the output slot and is cleared on
//  entry (ResolvePathCore clears it), so the colon / '..' / relative branches
//  never observe a real input: the resolved block is always the process CWD
//  text with a trailing backslash. When the CWD fetch failed (g == 0) this is
//  just "\\" (the current-dir root); both resolve to a directory.
// ============================================================
static F3SharedBuffer *ResolvePathWithGameCwd(F3SharedBuffer **inputSlot)
{
    // ResolvePathCore clears the out slot first (the source is lost), so the
    // reference string read below is always empty -- the colon / '..' /
    // relative branches never distinguish a real input.

    // sub_18AEE10 fill + increment: ensure the global CWD block is present,
    // then take a reference to it.
    F3SharedBuffer *g = g_cwdBlock;
    if (g == 0 || g->length == 0)
    {
        F3SharedBuffer *w = 0;
        CwdIntoSlot(&w);                     // sub_18AEC00: g_dword_2075C4C++
        if (w != g)
        {
            if (g != 0)
            {
                if (InterlockedDecrement(&g->refcount) <= 0)
                    SharedBufferFree(g);
            }
            g_cwdBlock = w;
        }
        InterlockedDecrement(&g_dword_2075C4C);   // sub_18AEE10 fill tail
    }
    InterlockedIncrement(&g_dword_2075C4C);       // sub_18AEE10 (increment)

    // sub_19FFAB0 + the core's backslash append: fresh ANSI block of the CWD
    // text (low byte of each code unit, trailing backslash). When the CWD
    // fetch failed (g == 0) this is just "\\" (the current-dir root).
    F3SharedBuffer *base = CwdDirectoryBlock(g_cwdBlock);
    F3SharedBuffer **baseSlot = &base;

    // ResolvePathCore: resolve the reference slot (the same slot as the out
    // slot) against the base. Returns the out slot; the resolved block lives
    // in the input slot.
    ResolvePathCore(baseSlot, inputSlot, inputSlot);

    if (base != 0)                          // the base block is released here
    {
        if (InterlockedDecrement(&base->refcount) <= 0)
            SharedBufferFree(base);
        base = 0;
    }

    InterlockedDecrement(&g_dword_2075C4C);       // sub_18AF9D0 tail
    return *inputSlot;
}

// ============================================================
//  sub_18AFB90  (0x18AFB90 - 0x18AFBF1)  -- the path resolver
//  [NOT byte-identical] placement-dependent (relative calls to the whole
//  chain above and the InterlockedDecrement IAT slot) plus the high-VA
//  globals g_cwdBlock (0x02122DE4) and g_Addend (0x02075C48).
//
//  F3SharedBuffer **ResolvePathSlot(F3SharedBuffer **a1, F3SharedBuffer **a2)
//
//  Normalize the source string into a fresh block (a1, sub_18AED30), then
//  resolve it through ResolvePathCore (ResolvePathWithGameCwd): the source slot
//  is cleared first (the normalized copy is abandoned) and the resolved path
//  is the CWD (a directory). The source slot a2 is left unchanged (the
//  trailing sub_1A01270 is a self-assign no-op). Both the g_Addend and
//  g_dword_2075C4C counter traffic nets to zero here; only the caller's
//  failure path drops g_Addend (see SharedFileExists).
// ============================================================
extern F3SharedBuffer **ResolvePathSlot(F3SharedBuffer **a1, F3SharedBuffer **a2)
{
    NormalizedCopySlot(a1, a2);              // sub_18AED30: g_Addend++ (abandoned below)

    // ResolvePathCore: the source slot is cleared first (the normalized copy is
    // abandoned, exactly as in the original), then the resolved block is
    // stored in a1.
    *a1 = ResolvePathWithGameCwd(a1);

    return a1;
}


// ============================================================
//  SharedFileExists  (0x18B0F30 - 0x18B0F98)  -- sub_18B0F30
//  [NOT byte-identical] placement-dependent (relative calls to the resolver,
//  ReleaseSharedSlot, SharedBufferFree and the GetFileAttributesA /
//  InterlockedDecrement IAT slots) plus the high-VA globals Str1 (the empty
//  string at 0x01BD44D7) and g_Addend (0x02075C48).
//
//  int SharedFileExists(F3SharedBuffer **obj)
//
//  "Is the (resolved) path of this shared slot an existing, non-directory
//  file?" The slot is resolved through the path resolver (sub_18AFB90), which
//  stores a fresh block holding the process CWD (as ANSI text, a trailing
//  backslash appended) in the local slot. The CWD is a directory, so
//  GetFileAttributesA returns FILE_ATTRIBUTE_DIRECTORY and the failure path
//  always runs: drop the local block's reference (freeing it at zero), drop
//  g_Addend, return 0. (The source slot is effectively ignored -- the resolver
//  clears it before re-deriving the path -- so this answers "is the current
//  working directory a regular file?", which is never true. The original's
//  InterlockedDecrement(slot+12) hits the caller's stack frame, a large value
//  that never triggers a free; not reproduced.) Callers: RunFrontEnd (the
//  "Data/ThisIsSteam" Steam probe and the abnormal_shutdown check), sub_67E030,
//  sub_1329EE0, SaveSettingsBeforeExit, InitAccessibilitySettings.
// ============================================================
int SharedFileExists(F3SharedBuffer **obj)
{
    F3SharedBuffer *local = 0;

    ResolvePathSlot(&local, obj);

    const char *path = (local != 0) ? local->data : "";
    DWORD attr = GetFileAttributesA(path);
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY))
    {
        if (local != 0)
        {
            if (InterlockedDecrement(&local->refcount) <= 0 && local != 0)
                SharedBufferFree(local);
            local = 0;
        }
        InterlockedDecrement(&g_Addend);
        return 0;
    }
    ReleaseSharedSlot(&local);
    return 1;
}


// ============================================================
//  DeleteSharedFile  (0x18B0420 - 0x18B0494)
//  [NOT byte-identical] placement-dependent (relative calls to the resolver,
//  SharedBufferFree and the DeleteFileA / InterlockedDecrement IAT slots)
//  plus the high-VA globals Str1 (the empty string at 0x01BD44D7) and
//  g_Addend (0x02075C48).
//
//  int DeleteSharedFile(F3SharedBuffer **slot)
//
//  "Delete the (resolved) path of this shared slot." The slot is resolved
//  through the path resolver (sub_18AFB90), which stores a fresh block
//  holding the process CWD (ANSI text, a trailing backslash appended) in
//  the local slot -- the source slot is effectively ignored (the resolver
//  clears it before re-deriving the path), exactly as in SharedFileExists.
//  DeleteFileA is called on the resolved text (the empty string when the
//  local block is null), then, on both branches, the local block's
//  reference is dropped (InterlockedDecrement; free at zero) and g_Addend
//  is decremented. Because the resolver returns the CWD -- a directory --
//  DeleteFileA always fails and 0 is returned. Callers: SaveSettingsBeforeExit
//  (worker.cpp, the AccessibilitySettings.xml delete) and the worker
//  WM_CLOSE path (worker.cpp, the abnormal_shutdown.tmp marker). Exposed in
//  gamemain.h for the worker module.
// ============================================================
int DeleteSharedFile(F3SharedBuffer **slot)
{
    F3SharedBuffer *local = 0;

    ResolvePathSlot(&local, slot);

    const char *path = (local != 0) ? local->data : "";   // "" = Str1, 0x1BD44D7
    int result = (int)DeleteFileA(path);
    if (local != 0)
    {
        if (InterlockedDecrement(&local->refcount) <= 0)
            SharedBufferFree(local);
    }
    InterlockedDecrement(&g_Addend);
    return result;
}


// ============================================================
//  Accessibility settings (the SystemParametersInfo save/restore values and
//  the AccessibilitySettings.xml reader). The game snapshots the three system
//  parameters it may override (SPI_GETHIDCONFIRM 0x3A, SPI_GETKEYBOARDSPEED
//  0x34, SPI_GETKEYBOARDDelay 0x32) at start-up, applies the saved overrides
//  from AccessibilitySettings.xml, and restores the snapshot on exit (the
//  matching SPI_SET* calls live in SaveSettingsBeforeExit, worker.cpp).
// ============================================================

// 0x1D9E18C / 0x1D9E194: the SPI_GETHIDCONFIRM / SPI_GETKEYBOARDSPEED
// snapshot (the .data initial values stand until start-up overwrites them
// with the live system values). Non-static: SaveSettingsBeforeExit
// (worker.cpp) restores from them (see gamemain.h).
DWORD g_dword_1D9E18C = 8;


// ============================================================
//  NextPathComponent  (0x18ABE80 - 0x18ABEF3)  -- component N of a slot path
//  [NOT byte-identical] placement-dependent (relative call to
//  SetSaveGamePath) plus the high-VA empty-string global Str1.
//
//  char NextPathComponent(F3SharedBuffer **pathSlot, int index, F3SharedBuffer **comp)
//
//  Read the index-th component of the slot's C string into a 260-byte
//  buffer and store it in the comp slot via SetSaveGamePath (replacing, and
//  thus releasing, the block comp held). Returns 1 when the component is
//  non-empty, else 0 (comp is left unchanged).
// ============================================================
static char NextPathComponent(F3SharedBuffer **pathSlot, int index, F3SharedBuffer **comp)
{
    char source[260];
    const char *path = (pathSlot != 0 && *pathSlot != 0) ? (*pathSlot)->data : "";

    if (ExtractPathComponent(path, index, source) == 0)
        return 0;
    SetSaveGamePath(comp, source);
    return 1;
}


// ============================================================
//  RefCwdSlot  (0x18AEE10 - 0x18AEEE3)  -- reference the global CWD block
//  [NOT byte-identical] placement-dependent (relative calls to CwdIntoSlot /
//  the wide-block release) plus the high-VA globals g_cwdBlock and
//  g_dword_2075C4C.
//
//  F3SharedBuffer ** RefCwdSlot(F3SharedBuffer **slot)
//
//  Ensure the global CWD wide block (g_cwdBlock) is filled (CwdIntoSlot, the
//  sub_18AEC00 fill, when it is empty or null), then take a reference to it
//  in the local slot (refcount + 1, g_dword_2075C4C + 1). The caller drops
//  both when done. (The original's InterlockedDecrement(slot+12) on the
//  freshly filled block lands in the caller's stack frame and is not
//  reproduced, as in the resolver.)
// ============================================================
static F3SharedBuffer ** RefCwdSlot(F3SharedBuffer **slot)
{
    if (g_cwdBlock == 0 || g_cwdBlock->length == 0)
    {
        F3SharedBuffer *w = 0;
        CwdIntoSlot(&w);                     // sub_18AEC00: g_dword_2075C4C++
        g_cwdBlock = w;
        InterlockedDecrement(&g_dword_2075C4C);   // fill tail
    }
    *slot = 0;
    InterlockedIncrement(&g_dword_2075C4C);
    if (g_cwdBlock != 0)
    {
        *slot = g_cwdBlock;
        InterlockedIncrement(&g_cwdBlock->refcount);
    }
    return slot;
}


// ============================================================
//  AnsiFromWideSlot  (0x19FFAB0 - 0x19FFB51)  -- wide block to ANSI slot
//  [NOT byte-identical] placement-dependent (relative calls to the aligned
//  allocator, SetSharedSlot and the game-heap free) plus the high-VA heap
//  table (dword_2075B24).
//
//  F3SharedBuffer ** AnsiFromWideSlot(F3SharedBuffer **wide, F3SharedBuffer **out)
//
//  Build a fresh ANSI block holding the low byte of each wide code unit of
//  the source wide block (null-terminated, length + 1 bytes) and store it in
//  the out slot via SetSharedSlot (g_Addend++), freeing the temporary buffer.
//  On allocation failure the out slot is still set through SetSharedSlot with
//  no source (the slot is nulled, g_Addend bumped, no block).
// ============================================================
F3SharedBuffer ** AnsiFromWideSlot(F3SharedBuffer **wide, F3SharedBuffer **out)
{
    // `wide` is a pointer to the F3SharedBuffer slot (matches the original, which
    // loads the control block with `mov eax, [esi]` and then `mov eax, [eax+4]`
    // for the length). Dereference once to reach the control block.
    F3SharedBuffer *blk = (wide != 0) ? *wide : 0;
    unsigned int len    = (blk != 0) ? blk->length : 0;
    const char *data    = (blk != 0) ? blk->data : 0;
    char *buf = (char *)LHAlloc(len + 1);

    if (buf != 0)
    {
        memset(buf, 0, len + 1);
        for (unsigned int i = 0; i < len; i++)
            buf[i] = (data != 0) ? data[2 * i] : 0;
        SetSharedSlot(out, buf, -1);        // g_Addend++
        LHFree(buf);
    }
    else
        SetSharedSlot(out, 0, -1);          // OOM: the original still runs the setter
    return out;
}


// ============================================================
//  ChdirSlot  (0x18AFA80 - 0x18AFAFD)  -- chdir to a slot, update the global
//  [NOT byte-identical] placement-dependent (relative calls to _chdir, the
//  wide-block builder / release and SharedBufferFree) plus the high-VA
//  globals g_cwdBlock and g_dword_2075C4C.
//
//  void ChdirSlot(F3SharedBuffer **slot)
//
//  _chdir to the slot's C string (the empty string when the slot is empty),
//  then rebuild the global CWD wide block from that ANSI text (the original
//  builds a fresh wide block from the slot's bytes, releases the old global,
//  and re-points it); finally drop the slot's local reference and the live-
//  wide-slot counter (g_dword_2075C4C--).
// ============================================================
static void ChdirSlot(F3SharedBuffer **slot)
{
    F3SharedBuffer *blk = (slot != 0) ? *slot : 0;
    const char *path = (blk != 0) ? blk->data : "";

    _chdir(path);

    {
        unsigned int len = (blk != 0) ? blk->length : 0;
        WCHAR wide[520];
        const unsigned char *bytes = (blk != 0) ? (const unsigned char *)blk->data : 0;
        for (unsigned int i = 0; i < len; i++)
            wide[i] = (WCHAR)((bytes != 0) ? bytes[i] : 0);
        wide[len] = 0;
        F3SharedBuffer *nw = SharedBlockFromWide(wide, (int)len);
        if (g_cwdBlock != 0)
        {
            if (InterlockedDecrement(&g_cwdBlock->refcount) <= 0 && g_cwdBlock != 0)
                SharedBufferFree(g_cwdBlock);
            g_cwdBlock = 0;
        }
        if (nw != 0)
            g_cwdBlock = nw;
    }
    if (blk != 0)
    {
        if (InterlockedDecrement(&blk->refcount) <= 0 && blk != 0)
            SharedBufferFree(blk);
    }
    InterlockedDecrement(&g_dword_2075C4C);
}


// ============================================================
//  SplitPathIntoSlots  (0x18ABFA0 - 0x18AC060)  -- splitpath into slots
//  [NOT byte-identical] placement-dependent (relative call to _splitpath_s
//  and to SetSaveGamePath) plus the high-VA empty-string global Str1.
//
//  int SplitPathIntoSlots(F3SharedBuffer **path, F3SharedBuffer **driveOut,
//      F3SharedBuffer **dirOut, F3SharedBuffer **fileOut, F3SharedBuffer **extOut)
//
//  _splitpath_s over the slot's C string (the empty string when the slot is
//  empty) into 4 / 256 / 256 / 256 byte buffers; each requested out slot
//  receives its part via SetSaveGamePath (empty part leaves the slot null).
//  Returns the _splitpath_s status (always 0 on a valid path).
// ============================================================
extern int SplitPathIntoSlots(F3SharedBuffer **path, F3SharedBuffer **driveOut,
                              F3SharedBuffer **dirOut, F3SharedBuffer **fileOut,
                              F3SharedBuffer **extOut)
{
    char drive[4];
    char dir[256];
    char file[256];
    char ext[256];
    const char *p = (path != 0 && *path != 0) ? (*path)->data : "";

    int rc = _splitpath_s(p, drive, 3, dir, 256, file, 256, ext, 256);   // the original's drive max
    if (driveOut != 0)
        SetSaveGamePath(driveOut, drive);
    if (dirOut != 0)
        SetSaveGamePath(dirOut, dir);
    if (fileOut != 0)
        SetSaveGamePath(fileOut, file);
    if (extOut != 0)
        SetSaveGamePath(extOut, ext);
    return rc;
}


// ============================================================
//  MakePathSlot  (0x18ABF00 - 0x18AC000)  -- makepath into a slot
//  [NOT byte-identical] placement-dependent (relative call to _makepath_s
//  and SetSharedSlot) plus the high-VA empty-string global Str1 and the
//  high-VA live-slot counter g_Addend.
//
//  F3SharedBuffer ** MakePathSlot(F3SharedBuffer **out, F3SharedBuffer **driveIn,
//      F3SharedBuffer **dirIn, F3SharedBuffer **fileIn, F3SharedBuffer **extIn)
//
//  _makepath_s over the four input slots' C strings (the empty string for an
//  empty / null slot) into a 260-byte buffer, stored in the out slot via
//  SetSharedSlot (g_Addend++). Returns the out slot.
// ============================================================
static F3SharedBuffer ** MakePathSlot(F3SharedBuffer **out, F3SharedBuffer **driveIn,
                                      F3SharedBuffer **dirIn, F3SharedBuffer **fileIn,
                                      F3SharedBuffer **extIn)
{
    char buf[260];

    const char *drv = (driveIn != 0 && *driveIn != 0) ? (*driveIn)->data : "";
    const char *dir = (dirIn   != 0 && *dirIn   != 0) ? (*dirIn)->data   : "";
    const char *fil = (fileIn  != 0 && *fileIn  != 0) ? (*fileIn)->data  : "";
    const char *ext = (extIn   != 0 && *extIn   != 0) ? (*extIn)->data   : "";

    _makepath_s(buf, 260, drv, dir, fil, ext);
    SetSharedSlot(out, buf, -1);            // g_Addend++
    return out;
}


// ============================================================
//  CreatePathTree  (0x18B0730 - 0x18B0969)  -- recursive directory creation
//  [NOT byte-identical] placement-dependent (relative calls to the CWD
//  helpers above, the resolver, the component reader and the CRT / KERNEL32
//  IAT slots) plus the high-VA globals g_Addend, g_dword_2075C4C, g_cwdBlock
//  and Str1 (the empty string, 0x01BD44D7).
//
//  int CreatePathTree(F3SharedBuffer **pathSlot)
//
//  "Create the directory tree of this path": resolve the path, take its drive
//  letter (component 0), switch to that drive, _chdir to the drive root, then
//  walk components 1..N with _chdir / _mkdir (create each directory that is
//  missing, relative to the previous one). Restores the previous drive, then
//  ChdirSlot back to the process CWD (updating the global CWD block) -- the
//  ANSI copy of the CWD taken before the walk is what it returns to. Returns
//  1 on success (also when the path has no directory components to create),
//  0 when a _mkdir / _chdir fails. Callers: EnsureParentDirectory, sub_BC9B50.
// ============================================================
static int CreatePathTree(F3SharedBuffer **pathSlot)
{
    int result     = 1;
    int savedDrive = 0;
    F3SharedBuffer *comp = 0;               // the current component slot

    F3SharedBuffer *cwdRef  = 0;            // the CWD wide block reference
    F3SharedBuffer *ansiCwd = 0;            // the ANSI copy of the CWD
    RefCwdSlot(&cwdRef);                    // sub_18AEE10
    AnsiFromWideSlot(&cwdRef, &ansiCwd);     // sub_19FFAB0
    if (cwdRef != 0)
    {
        if (InterlockedDecrement(&cwdRef->refcount) <= 0)
            SharedBufferFree(cwdRef);
        cwdRef = 0;
    }
    InterlockedDecrement(&g_dword_2075C4C);

    F3SharedBuffer *resolved = 0;
    InterlockedIncrement(&g_Addend);
    ResolvePathSlot(&resolved, pathSlot);   // sub_18AFB90

    F3SharedBuffer *drive = 0;
    InterlockedIncrement(&g_Addend);
    SplitPathIntoSlots(&resolved, &drive, 0, 0, 0);   // sub_18ABFA0

    const char *drv = (drive != 0) ? drive->data : "";
    if (drv[0] == 0)
    {
        _chdrive(-1);                       // the original's ecx = -1 no-op
    }
    else
    {
        int letter = 0;
        if (drv[0] >= 'a' && drv[0] <= 'z')
            letter = drv[0] - 'a' + 1;
        else if (drv[0] >= 'A' && drv[0] <= 'Z')
            letter = drv[0] - 'A' + 1;

        savedDrive = _getdrive();
        _chdrive(letter);
        if (letter != 0)
        {
            _chdir("\\");
            int index = 1;                  // component 0 is the drive itself
            if (NextPathComponent(&resolved, index, &comp) != 0)
            {
                while (1)
                {
                    const char *c = (comp != 0) ? comp->data : "";
                    if (_chdir(c) != 0)
                    {
                        if (_mkdir(c) == -1)
                        {
                            result = 0;
                            goto restore;
                        }
                        if (_chdir(c) != 0)
                        {
                            result = 0;
                            goto restore;
                        }
                    }
                    index++;
                    if (NextPathComponent(&resolved, index, &comp) == 0)
                        break;
                }
            }
        }
    }

restore:
    if (savedDrive != 0)
        _chdrive(savedDrive);
    ChdirSlot(&ansiCwd);                    // sub_18AFA80: back to the process CWD

    if (drive != 0 && InterlockedDecrement(&drive->refcount) <= 0)
        SharedBufferFree(drive);
    InterlockedDecrement(&g_Addend);
    if (resolved != 0 && InterlockedDecrement(&resolved->refcount) <= 0)
        SharedBufferFree(resolved);
    InterlockedDecrement(&g_Addend);
    if (comp != 0 && InterlockedDecrement(&comp->refcount) <= 0)
        SharedBufferFree(comp);
    InterlockedDecrement(&g_Addend);
    if (ansiCwd != 0 && InterlockedDecrement(&ansiCwd->refcount) <= 0)
        SharedBufferFree(ansiCwd);
    InterlockedDecrement(&g_Addend);
    return result;
}


// ============================================================
//  SharedPathExists  (0x18B1000 - 0x18B104F)  -- resolved path exists
//  [NOT byte-identical] placement-dependent (relative calls to the resolver,
//  ReleaseSharedSlot and the GetFileAttributesA / KERNEL32 IAT slots) plus
//  the high-VA empty-string global Str1.
//
//  char SharedPathExists(F3SharedBuffer **slot)
//
//  "Does the (resolved) path of this slot exist, as either a file or a
//  directory?" Unlike SharedFileExists (0x18B0F30) it accepts directories:
//  an empty slot returns 0; otherwise the slot is resolved through the path
//  resolver into a local block (the source slot is left unchanged), and
//  GetFileAttributesA on its text (the empty string when the resolution
//  failed) decides: not -1 means it exists. The local block is released via
//  ReleaseSharedSlot (g_Addend--) on both outcomes; the source slot's own
//  counter is untouched.
// ============================================================
static char SharedPathExists(F3SharedBuffer **slot)
{
    if (slot == 0 || *slot == 0 || (*slot)->length == 0)
        return 0;

    F3SharedBuffer *local = 0;
    ResolvePathSlot(&local, slot);          // sub_18AFB90
    const char *path = (local != 0) ? local->data : "";

    if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES)
    {
        ReleaseSharedSlot(&local);
        return 1;
    }
    ReleaseSharedSlot(&local);
    return 0;
}


// ============================================================
//  EnsureParentDirectory  (0x18B1360 - 0x18B14F5)  -- make the parent tree
//  [NOT byte-identical] placement-dependent (relative calls to the resolver,
//  SharedPathExists, the splitpath / makepath pair, CreatePathTree,
//  SharedBufferFree and the Interlocked IAT slots) plus the high-VA globals
//  g_Addend, g_cwdBlock / g_dword_2075C4C and the empty strings at
//  0x01BD44D7 (Str1) and 0x01BCE523.
//
//  int EnsureParentDirectory(F3SharedBuffer **pathSlot)
//
//  "Make sure the directory tree of this path exists": resolve the path into
//  a local slot, and -- when that resolved path does not exist (file or
//  directory) -- split it (drive + directory vs. filename + extension),
//  compose drive + directory back into a directory-path slot (the empty
//  string at 0x01BCE523 stands in for the filename / extension parts), and,
//  when that directory path itself does not exist, create it recursively via
//  CreatePathTree (the mkdir walk). All local slots are released (refcount +
//  g_Addend--) before returning. Returns 1 unless the directory walk failed.
//  Callers: RunFrontEnd (the abnormal-shutdown file's directory),
//  SaveVideoOptionsFile (0x775DA0), sub_BC9B50, CDiskFileWin32Open,
//  ApplyDisplaySettings.
// ============================================================
int EnsureParentDirectory(F3SharedBuffer **pathSlot)
{
    int result = 1;
    F3SharedBuffer *resolved = 0;

    ResolvePathSlot(&resolved, pathSlot);   // sub_18AFB90
    if (SharedPathExists(&resolved) == 0)   // sub_18B1000
    {
        F3SharedBuffer *drive   = 0;        // splitpath: drive part
        F3SharedBuffer *dir     = 0;        // splitpath: directory part
        F3SharedBuffer *file    = 0;        // empty (filename stand-in)
        F3SharedBuffer *ext     = 0;        // empty (extension stand-in)
        F3SharedBuffer *dirPath = 0;        // the composed directory path

        InitSharedSlot(&drive);             // null, g_Addend++
        InitSharedSlot(&dir);               // null, g_Addend++
        SplitPathIntoSlots(&resolved, &drive, &dir, 0, 0);   // sub_18ABFA0
        SetSharedSlot(&file, 0, -1);        // the empty string (0x01BCE523), g_Addend++
        SetSharedSlot(&ext,  0, -1);        // the empty string (0x01BCE523), g_Addend++
        MakePathSlot(&dirPath, &drive, &dir, &file, &ext);   // sub_18ABF00: g_Addend++

        if (ext != 0 && InterlockedDecrement(&ext->refcount) <= 0)
            SharedBufferFree(ext);
        InterlockedDecrement(&g_Addend);
        if (file != 0 && InterlockedDecrement(&file->refcount) <= 0)
            SharedBufferFree(file);
        InterlockedDecrement(&g_Addend);

        if (SharedPathExists(&dirPath) == 0)      // sub_18B1000
            result = CreatePathTree(&dirPath);    // sub_18B0730

        if (dirPath != 0 && InterlockedDecrement(&dirPath->refcount) <= 0)
            SharedBufferFree(dirPath);
        InterlockedDecrement(&g_Addend);
        if (dir != 0 && InterlockedDecrement(&dir->refcount) <= 0)
            SharedBufferFree(dir);
        InterlockedDecrement(&g_Addend);
        if (drive != 0 && InterlockedDecrement(&drive->refcount) <= 0)
            SharedBufferFree(drive);
        InterlockedDecrement(&g_Addend);
    }
    if (resolved != 0 && InterlockedDecrement(&resolved->refcount) <= 0)
        SharedBufferFree(resolved);
    InterlockedDecrement(&g_Addend);
    return result;
}


// 0x1E2EDA0: the device display-mode state word in the frontend device
// state block (the .data region around 0x1E2ED40..0x1E2EEF0 image-initializes
// to 0xFFFFFFFF). No code in the exe writes it — the only reference in the
// whole binary is this getter's read (a byte scan for the 4-byte VA over
// .text/.rdata/.data/.idata/.orpc/.rsrc finds just the one cmp) — so the
// initial image value 0xFFFFFFFF is kept and the getter returns 0 in this
// build, exactly as it does before any device write in the original.
static DWORD g_dword_1E2EDA0 = 0xFFFFFFFF;


// ============================================================
//  IsFullScreen  (0x18F02B0 - 0x18F02BC)  -- the device's current
//  display-mode getter  [NOT byte-identical] placement-independent (no
//  calls / relative jumps), but refs the device state word
//  dword_1E2EDA0 (0x01E2EDA0) at its original high VA not present in the
//  build.
//
//  int IsFullScreen(void)   (cdecl, no args, 0 / 1 in EAX)
//
//  Returns (dword_1E2EDA0 == 0) — the device's current fullscreen state
//  word: nonzero (fullscreen) when the word is clear. RunFrontEnd uses it
//  as the "current fullscreen" side of the saved-options comparison (the
//  record's Fullscreen byte, +0x0C) and, when the cached values changed,
//  stores it back into the record before re-saving VideoOptions.xml.
//  Callers: RunFrontEnd only (the two call sites at 0x61CD98 / 0x61CDCA).
//  Replaces the sub_18F02B0 no-op stub in RunFrontEnd.
// ============================================================
extern int IsFullScreen(void)
{
    return g_dword_1E2EDA0 == 0;
}
