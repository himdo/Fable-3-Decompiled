// Fable 3 -- bank name-table red-black tree (engine/namemap.cpp).
//
// Re-implements the u32 -> wide-string name-table red-black tree's
// range erase (sub_5AB5F0) and the single-node erase + rotation /
// leftmost / rightmost / iterator-advance / free-subtree helpers it
// calls.  Every function carries its original IDA address range and
// a [NOT byte-identical] note.
//
// Name-map node layout (the 24-byte RB header + 24-byte payload):
//   +0x00  left    (void *)
//   +0x04  parent  (void *)
//   +0x08  right   (void *)
//   +0x0C  key     (DWORD, compared unsigned)
//   +0x10  the 24-byte wide-string value:
//     +0x10    d0 (DWORD)
//     +0x14    buffer (SSO inline when cap < 8, heap pointer otherwise)
//     +0x24    len   (wide-char count)
//     +0x28    cap   (7 = the empty / reset sentinel, as in F3WString)
//   +0x2C  color         (BYTE: 0 = red, 1 = black)
//   +0x2D  sentinel flag (BYTE: nonzero marks the head / sentinel node)
//
// Name-map object layout (0x20 bytes):
//   +0x00  head     (a node pointer, carried into the out-iterator)
//   +0x18  sentinel (the RB head node: left = leftmost, parent = root,
//                   right = rightmost, sentinel flag +0x2D set)
//   +0x1C  count    (node count, unsigned)
//
// The in-tree wide-string payload is destroyed on node free: the heap
// buffer is freed via LHFree when cap >= 8, then cap = 7, len = 0,
// and the low word of the buffer field = 0 (the empty-string reset).

#include <stdexcept>
#include <new>            // std::bad_alloc (NameMapAllocBlock overflow path)

#include "namemap.h"
#include "gamemain.h"        // F3WString
#include "common/common.h"   // LHFree
#include "xlip.h"            // F3InvalidParam

// ============================================================
//  SpeechBankWideAssign  (sub_435B20) -- the wide-string assign core
//  (defined in engine/gamemain_banks.cpp; declared here as an extern,
//  the same pattern that module uses for it).
// ============================================================
extern F3WString *SpeechBankWideAssign(F3WString *dst, const F3WString *src,
                                       unsigned int offset, unsigned int count);

// The original's invalid-iterator guard throws std::out_of_range
// ("invalid map/set<T> iterator") after running the message through
// the CRT source-string builder and the global STL report handler
// (dword_1DDCFC8).  That path is only reached with a sentinel node,
// which the game never feeds here, so the plain std::out_of_range
// throw is functionally equivalent for the reachable code paths.
static __declspec(noreturn) void NameMapThrowOutOfRange(void)
{
    throw std::out_of_range("invalid map/set<T> iterator");
}

// sub_5ABA40 (0x5ABA40 - 0x5ABA5B) -- the sentinel-aware leftmost
// descent (cdecl, the node pointer on the stack).  Walks the left
// child pointer while the node is not the sentinel (flag byte
// +0x2D); returns the last non-sentinel node.
// [NOT byte-identical] placement-dependent (no E8 calls, but the
// function body cannot be inlined at the original address range).
static void *NameMapLeftmost(void *node)
{
    char *cur = (char *)node;
    for (;;)
    {
        char *left = (char *)*(void **)cur;
        if (*(BYTE *)(left + 0x2D) != 0)        // sentinel
            break;
        cur = left;
    }
    return cur;
}

// sub_5ABA20 (0x5ABA20 - 0x5ABA3C) -- the sentinel-aware rightmost
// descent (cdecl, the node pointer on the stack).  Walks the right
// child pointer (+8) while the node is not the sentinel (flag byte
// +0x2D); returns the last non-sentinel node.
// [NOT byte-identical] placement-dependent (no E8 calls, but the
// function body cannot be inlined at the original address range).
static void *NameMapRightmost(void *node)
{
    char *cur = (char *)node;
    for (;;)
    {
        char *right = (char *)*(void **)(cur + 8);
        if (*(BYTE *)(right + 0x2D) != 0)       // sentinel
            break;
        cur = right;
    }
    return cur;
}

// sub_5AC630 (0x5AC630 - 0x5AC67E) -- the MSVC debug _Rb_tree left
// rotation (thiscall + `retn 4`; the node pointer X on the stack).
// Y = X->right: X->right = Y->left (repointing Y->left's parent to X
// when it is a real node), Y->parent = X->parent; X becomes Y's left
// child.  The root case is detected through the sentinel's +4.
// [NOT byte-identical] placement-dependent (no E8 calls, but the
// function body cannot be inlined at the original address range).
static void NameMapRotateLeft(void *obj, void *x)
{
    char *m = (char *)obj;
    char *sent = (char *)*(void **)(m + 0x18);  // sentinel head node
    char *X = (char *)x;
    char *Y = (char *)*(void **)(X + 8);
    char *YL = (char *)*(void **)Y;
    *(void **)(X + 8) = YL;
    if (*(BYTE *)(YL + 0x2D) == 0)              // YL is a real node
        *(void **)(YL + 4) = X;
    char *Xp = (char *)*(void **)(X + 4);
    *(void **)(Y + 4) = Xp;
    if (X == *(void **)(sent + 4)) {            // X was the root
        *(void **)(sent + 4) = Y;
        *(void **)Y = X;
        *(void **)(X + 4) = Y;
        return;
    }
    if (X == *(void **)Xp) {                    // X was a left child
        *(void **)Xp = Y;
    } else {
        *(void **)(Xp + 8) = Y;
    }
    *(void **)Y = X;
    *(void **)(X + 4) = Y;
}

// sub_5AC680 (0x5AC680 - 0x5AC6D1) -- the MSVC debug _Rb_tree right
// rotation (thiscall + `retn 4`; the node pointer X on the stack).
// X = Y->left: Y->left = X->right (repointing X->right's parent to Y
// when it is a real node), X->parent = Y->parent; Y becomes X's right
// child.  The root case is detected through the sentinel's +4.
// [NOT byte-identical] placement-dependent (no E8 calls, but the
// function body cannot be inlined at the original address range).
static void NameMapRotateRight(void *obj, void *x)
{
    char *m = (char *)obj;
    char *sent = (char *)*(void **)(m + 0x18);  // sentinel head node
    char *X = (char *)x;
    char *Y = (char *)*(void **)X;
    char *YR = (char *)*(void **)(Y + 8);
    *(void **)X = YR;
    if (*(BYTE *)(YR + 0x2D) == 0)              // YR is a real node
        *(void **)(YR + 4) = X;
    char *Xp = (char *)*(void **)(X + 4);
    *(void **)(Y + 4) = Xp;
    if (X == *(void **)(sent + 4)) {            // X was the root
        *(void **)(sent + 4) = Y;
        *(void **)(Y + 8) = X;
        *(void **)(X + 4) = Y;
        return;
    }
    if (X == *(void **)Xp) {                    // X was a left child
        *(void **)Xp = Y;
    } else {
        *(void **)(Xp + 8) = Y;
    }
    *(void **)(Y + 8) = X;
    *(void **)(X + 4) = Y;
}

// sub_5AC850 (0x5AC850 - 0x5AC8B3) -- the MSVC debug _Rb_tree
// in-order successor for a `{tag, node}` iterator (thiscall; the
// iterator pointer on the stack... actually the thiscall arg in ECX
// only).  Advances the iterator's node word (+4) to its in-order
// successor: the leftmost of the right subtree when the right child
// is a real node, else walking up from the node while the current
// node is its ancestor's right child.  `__invalid_parameter_noinfo`
// fires on a null tag or a sentinel node.  [NOT byte-identical]
// placement-dependent + the E8 call to __invalid_parameter_noinfo.
void NameMapIterNext(void *iter)
{
    char *it = (char *)iter;
    if (*(void **)it == 0)
        F3InvalidParam();
    char *np = it + 4;
    char *node = (char *)*(void **)np;
    if (*(BYTE *)(node + 0x2D) != 0)            // sentinel
    {
        F3InvalidParam();
        return;
    }
    char *right = (char *)*(void **)(node + 8);
    if (*(BYTE *)(right + 0x2D) == 0) {         // right subtree exists
        char *cur = right;
        for (;;)
        {
            char *left = (char *)*(void **)cur;
            if (*(BYTE *)(left + 0x2D) != 0)    // leftmost found
                break;
            cur = left;
        }
        *(void **)np = cur;
    } else {
        char *anc = (char *)*(void **)(node + 4);
        for (;;)
        {
            if (*(BYTE *)(anc + 0x2D) != 0)     // hit the sentinel
                break;
            if (*(void **)np != *(void **)(anc + 8))
                break;
            *(void **)np = anc;
            anc = (char *)*(void **)(anc + 4);
        }
        *(void **)np = anc;
    }
}

// sub_5AC5C0 (0x5AC5C0 - 0x5AC627) -- the recursive free-subtree
// (thiscall + `retn 4`; the node pointer on the stack).  Walks the
// right child: frees each non-sentinel node (destroying the in-tree
// wide-string payload first), then continues on the left child,
// until the sentinel.  [NOT byte-identical] placement-dependent +
// the E8 calls to itself, LHFree, and the global heap slot.
void NameMapFreeSubtree(void *obj, void *node)
{
    char *n = (char *)node;
    for (;;)
    {
        if (*(BYTE *)(n + 0x2D) != 0)           // sentinel
            break;
        char *left = (char *)*(void **)n;       // the left child (read before the free)
        NameMapFreeSubtree(obj, *(void **)(n + 8));   // right subtree (recursive)
        // Destroy the in-tree wide-string payload.
        if (*(DWORD *)(n + 0x28) >= 8u)         // heap buffer
            LHFree(*(void **)(n + 0x14));
        *(DWORD *)(n + 0x28) = 7;               // cap  = the reset sentinel
        *(DWORD *)(n + 0x24) = 0;               // len  = 0
        *(WORD *)(n + 0x14) = 0;                // buffer low word = 0
        LHFree(n);
        n = left;
    }
}

// sub_5AC210 (0x5AC210 - 0x5AC58F) -- the MSVC debug _Rb_tree single
// node erase (thiscall + `retn 0xC` = 3 stack args; the out iterator
// pointer, the iterator tag and the node pointer).  Advances the
// `{tag, node}` iterator to its in-order successor, then unlinks the
// node and performs the red-black rebalance.  When the node has no
// left child (N->left is the sentinel) or no right child, the child
// (or the sentinel) is spliced into the node's place and the
// sentinel's leftmost / rightmost words are updated; when the node
// has both children, its in-order successor `S` moves into the node's
// position and the successor's right child is spliced in.  The
// rebalance loop rotates while the splice point needs a black parent
// (the sibling-red and both-black sibling cases), then the node is
// freed (its in-tree wide-string payload destroyed first), the count
// decremented, and the out iterator set to `{head, successor}`.
// Returns the out iterator.  `__invalid_parameter_noinfo` fires on a
// sentinel tag / node; a sentinel node throws std::out_of_range.
// [NOT byte-identical] placement-dependent (many E8 calls: the
// iterator advance, the two rotations, the leftmost / rightmost
// descents, the throw helpers, LHFree, and the global heap slot).
static void *NameMapEraseNode(void *obj, void *out, void *tag, void *node)
{
    char *m    = (char *)obj;
    char *sent = (char *)*(void **)(m + 0x18);  // sentinel head node

    if (*(BYTE *)((char *)node + 0x2D) != 0)
        NameMapThrowOutOfRange();               // throws; does not return

    char *N = (char *)node;                     // the original node

    // Advance the {tag, node} iterator to its in-order successor.
    {
        void *it[2];
        it[0] = tag;
        it[1] = node;
        NameMapIterNext(it);
        node = it[1];                           // node <- successor
    }

    char *eax = 0, *ecx = 0, *edx = 0, *esi = 0, *edi = 0;
    unsigned char dl = 0;

    ecx = (char *)*(void **)N;                  // N->left
    if (*(BYTE *)(ecx + 0x2D) != 0) {           // N->left is the sentinel
        edi = (char *)*(void **)(N + 8);        // edi = N->right
        goto splice;
    }
    edx = (char *)*(void **)(N + 8);            // N->right
    if (*(BYTE *)(edx + 0x2D) != 0) {           // N->right is the sentinel
        edi = ecx;                              // edi = N->left
        goto splice;
    }
    // N has both children: the successor `S` moves into N's place.
    eax = (char *)node;                         // S (the advanced node)
    edi = (char *)*(void **)(eax + 8);          // edi = S->right
    if (eax == N)                               // degenerate: S == N
        goto splice;
    goto relink_s;

splice:
    esi = (char *)*(void **)(N + 4);            // esi = N->parent
    if (*(BYTE *)(edi + 0x2D) == 0)             // splicing in a real child
        *(void **)(edi + 4) = esi;

    if (*(void **)(sent + 4) == N)
        *(void **)(sent + 4) = edi;
    else if (*(void **)(esi) == N)
        *(void **)(esi) = edi;
    else
        *(void **)(esi + 8) = edi;

    if (*(void **)(sent) == N) {
        if (*(BYTE *)(edi + 0x2D) != 0)
            *(void **)(sent) = esi;
        else
            *(void **)(sent) = NameMapLeftmost(edi);
    }
    if (*(void **)(sent + 8) == N) {
        if (*(BYTE *)(edi + 0x2D) != 0)
            *(void **)(sent + 8) = esi;
        else
            *(void **)(sent + 8) = NameMapRightmost(edi);
    }
    goto rebalance;

relink_s:
    *(void **)((char *)ecx + 4) = eax;          // (N->left)->parent = S
    ecx = (char *)*(void **)N;
    *(void **)eax = ecx;                        // S->left = N->left
    if (eax != *(void **)(N + 8)) {             // S is not N->right
        esi = (char *)*(void **)(eax + 4);      // esi = S->parent
        if (*(BYTE *)(edi + 0x2D) == 0)
            *(void **)(edi + 4) = esi;          // (S->right)->parent
        *(void **)(esi) = edi;                  // (S->parent)->left = S->right
        *(void **)(eax + 8) = *(void **)(N + 8);
        *(void **)((char *)*(void **)(N + 8) + 4) = eax;
    } else {
        esi = eax;                              // esi = S
    }
    {
        char *Np = (char *)*(void **)(N + 4);   // N->parent
        if (*(void **)(sent + 4) == N)
            *(void **)(sent + 4) = eax;
        else if (*(void **)(Np) == N)
            *(void **)(Np) = eax;
        else
            *(void **)(Np + 8) = eax;
        *(void **)(eax + 4) = Np;
    }
    {
        unsigned char c = *(BYTE *)(N + 0x2C);
        *(BYTE *)(N + 0x2C) = *(BYTE *)(eax + 0x2C);
        *(BYTE *)(eax + 0x2C) = c;
    }
    goto rebalance;

rebalance:
    if (*(BYTE *)(N + 0x2C) != 1)               // N was red: no fixup
        goto free_node;
    if (edi == *(void **)(sent + 4))            // splice point is the root
        goto rebalance_done;
    for (;;) {
        if (*(BYTE *)(edi + 0x2C) != 1)         // splice point is red
            goto rebalance_done;
        eax = (char *)*(void **)esi;
        if (edi != eax)                         // edi is the right child
            goto edi_right;
        eax = (char *)*(void **)(esi + 8);
        if (*(BYTE *)(eax + 0x2C) == 0) {       // sibling is red
            *(BYTE *)(eax + 0x2C) = 1;
            *(BYTE *)(esi + 0x2C) = 0;
            NameMapRotateLeft(obj, esi);
            eax = (char *)*(void **)(esi + 8);
        }
        if (*(BYTE *)(eax + 0x2D) != 0)         // sibling is the sentinel
            goto next;
        edx = (char *)*(void **)eax;            // sibling->left
        if (*(BYTE *)(edx + 0x2C) == 1) {       // left is black
            edx = (char *)*(void **)(eax + 8);  // sibling->right
            if (*(BYTE *)(edx + 0x2C) != 1)     // right is red
                goto final_left;
            goto both_black;
        }
        edx = (char *)*(void **)(eax + 8);
        if (*(BYTE *)(edx + 0x2C) != 1)         // right is red
            goto final_left;
        // left red, right black: rotate the sibling right first, then the
        // final rotation.
        *(BYTE *)((char *)*(void **)eax + 0x2C) = 1;   // left = black
        *(BYTE *)(eax + 0x2C) = 0;                        // sibling = red
        NameMapRotateRight(obj, eax);
        eax = (char *)*(void **)(esi + 8);            // reload the sibling
final_left:
        dl = *(BYTE *)(esi + 0x2C);
        *(BYTE *)(eax + 0x2C) = dl;
        *(BYTE *)(esi + 0x2C) = 1;
        eax = (char *)*(void **)(eax + 8);
        *(BYTE *)(eax + 0x2C) = 1;
        NameMapRotateLeft(obj, esi);
        goto rebalance_done;
edi_right:
        if (*(BYTE *)(eax + 0x2C) == 0) {       // sibling is red
            *(BYTE *)(eax + 0x2C) = 1;
            *(BYTE *)(esi + 0x2C) = 0;
            NameMapRotateRight(obj, esi);
            eax = (char *)*(void **)esi;
        }
        if (*(BYTE *)(eax + 0x2D) != 0)         // sibling is the sentinel
            goto next;
        edx = (char *)*(void **)(eax + 8);
        if (*(BYTE *)(edx + 0x2C) == 1) {       // right is black
            edx = (char *)*(void **)eax;
            if (*(BYTE *)(edx + 0x2C) != 1)     // left is red
                goto final_right;
            goto both_black;
        }
final_right:
        edx = (char *)*(void **)eax;
        if (*(BYTE *)(edx + 0x2C) == 1) {       // left is black
            edx = (char *)*(void **)(eax + 8);  // sibling->right
            *(BYTE *)(edx + 0x2C) = 1;
            *(BYTE *)(eax + 0x2C) = 0;
            NameMapRotateLeft(obj, eax);
            eax = (char *)*(void **)esi;
        }
        dl = *(BYTE *)(esi + 0x2C);
        *(BYTE *)(eax + 0x2C) = dl;
        *(BYTE *)(esi + 0x2C) = 1;
        eax = (char *)*(void **)eax;
        *(BYTE *)(eax + 0x2C) = 1;
        NameMapRotateRight(obj, esi);
        goto rebalance_done;
both_black:
        *(BYTE *)(eax + 0x2C) = 0;
next:
        edi = esi;                              // walk up one level
        esi = (char *)*(void **)(esi + 4);
        if (edi == *(void **)(sent + 4))
            goto rebalance_done;
    }
rebalance_done:
    *(BYTE *)(edi + 0x2C) = 1;
free_node:
    // Destroy the in-tree wide-string payload, then free the node.
    if (*(DWORD *)(N + 0x28) >= 8u)             // heap buffer
        LHFree(*(void **)(N + 0x14));
    *(DWORD *)(N + 0x28) = 7;                   // cap  = the reset sentinel
    *(DWORD *)(N + 0x24) = 0;                   // len  = 0
    *(WORD *)(N + 0x14) = 0;                    // buffer low word = 0
    LHFree(N);
    {
        unsigned int count = *(DWORD *)(m + 0x1C);
        if (count > 0)
            *(DWORD *)(m + 0x1C) = count - 1;
    }
    *(void **)((char *)out + 4) = node;
    *(void **)(out) = *(void **)(m);
    return out;
}

// sub_5AB5F0 (0x5AB5F0 - 0x5AB6BF) -- the name-map range erase (the
// MSVC debug std::map::erase(first, last) / _Erase range; the target
// of this task).  thiscall + `retn 0x14` = 5 stack args (bound0, out,
// start, bound1, end), declared object-first.  Validates `bound0`
// (and `bound1` on the fast path) against the tree head (`__invalid_
// parameter_noinfo` -> F3InvalidParam when a bound is null or a
// different node pointer).  Fast path: `start` at the sentinel's
// leftmost and `end` at the sentinel frees the whole root subtree via
// NameMapFreeSubtree, self-loops the sentinel and zeroes the count,
// then writes the end iterator `{head, sentinel}` into `out`.
// Otherwise it loops: `NameMapIterNext` advances the in-order
// iterator `start` (guarded by a bound0 / bound1 head check per
// iteration), and `NameMapEraseNode` (with a scratch 2-dword out)
// splices + rebalance-erases the old node, decrementing the count.
// When `start` reaches `end` it writes `{head, end}` into `out` and
// returns `out`.  [NOT byte-identical] placement-dependent (the E8
// calls to F3InvalidParam, NameMapFreeSubtree, NameMapIterNext and
// NameMapEraseNode).
void *NameMapEraseRange(void *obj, void *out, void *bound0, void *start,
                        void *bound1, void *end)
{
    char *m        = (char *)obj;
    char *sent     = (char *)*(void **)(m + 0x18);
    void *head     = *(void **)(m);
    char *leftmost = (char *)*(void **)sent;
    DWORD v14[2];

    if (bound0 == 0 || bound0 != head)
        F3InvalidParam();
    if (start != leftmost)
        goto generic;
    if (bound1 == 0 || bound1 != head)
        F3InvalidParam();
    if (end != sent)
        goto generic;

    // Fast path: erase the whole tree (free the root subtree).
    NameMapFreeSubtree(obj, *(void **)(sent + 4));
    *(void **)(sent + 4) = sent;
    *(DWORD *)(m + 0x1C) = 0;
    *(void **)sent = sent;
    *(void **)(sent + 8) = sent;
    *(void **)((char *)out + 4) = sent;
    *(void **)(out) = head;
    return out;

generic:
    for (;;) {
        if (bound0 == 0 || bound0 != bound1)
            F3InvalidParam();
        if (start == end) {
            *(void **)(out) = head;
            *(void **)((char *)out + 4) = start;
            return out;
        }
        void *oldStart = start;
        {
            void *it[2];
            it[0] = bound0;
            it[1] = start;
            NameMapIterNext(it);
            start = it[1];
        }
        NameMapEraseNode(obj, v14, bound0, oldStart);
    }
}

// ============================================================
//  NameMapAllocBlock  (0x5AD050 - 0x5AD0CF)  -- allocate 48 * count bytes
//  [NOT byte-identical] placement-dependent (the E8 call to LHAlloc).
//
//  The overflow-guarded allocator the sentinel ctor uses (and the
//  name-map code later): when the count is nonzero and 0xFFFFFFFF /
//  count is below 0x30 the allocation is refused (the original throws
//  stdext::bad_alloc through std::_Throw over the vftable-backed
//  exception block; the reachable a1 == 1 path never trips it, so the
//  throw is emulated with a plain exception).  Otherwise the block is
//  48 * count bytes from the heap.
// ============================================================
static DWORD *NameMapAllocBlock(unsigned int count)
{
    if (count != 0 && 0xFFFFFFFFu / count < 0x30u)
        throw std::bad_alloc();   // the original throws stdext::bad_alloc
    return (DWORD *)LHAlloc(48u * count);
}

// ============================================================
//  InitNameMapSentinel  (0x5AABE0 - 0x5AAC3C)  -- the name-map sentinel node init
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  NameMapAllocBlock / LHAlloc).
//
//  void *InitNameMapSentinel(void *obj)   -- thiscall + retn 0 in the original
//  (obj in ECX), declared object-first here.
//
//  Builds the 48-byte self-looped sentinel node of the name-map tree
//  object and stores it at +0x18 (the tree's sentinel slot), zeroing
//  the +0x1C count.  The node: left / parent / right = the block itself
//  (the RB head self-loop), color +0x2C = black, sentinel flag +0x2D = 1;
//  the payload words (+0x0C..+0x27) are left untouched, exactly as the
//  original does.  The original's OOM path is a wild write (it stores
//  through a NULL sentinel unconditionally), so the OOM stand-in stores
//  NULL / leaves the count zeroed instead of trapping (the same approach
//  as InitSubNodeTree for the +0x74 tree).
// ============================================================
static void *InitNameMapSentinel(void *obj)
{
    DWORD *block = (DWORD *)NameMapAllocBlock(1);

    *(DWORD *)((char *)obj + 0x18) = (DWORD)block;   // +0x18: the sentinel slot
    *(DWORD *)((char *)obj + 0x1C) = 0;               // +0x1C: the node count
    if (block != 0)
    {
        block[0] = 0;                                  // left
        block[1] = 0;                                  // parent
        block[2] = 0;                                  // right
        *(BYTE *)((char *)block + 0x2C) = 1;          // color = black
        *(BYTE *)((char *)block + 0x2D) = 0;          // sentinel flag = 0
        *(BYTE *)((char *)block + 0x2D) = 1;          // sentinel flag = 1
        block[0] = (DWORD)block;                       // left = the block
        block[1] = (DWORD)block;                       // parent = the block
        block[2] = (DWORD)block;                       // right = the block
    }
    return block;
}

// ============================================================
//  InitNameMapTree  (0x5AA8F0 - 0x5AA923)  -- the +0x94 name-map tree object init
//  [NOT byte-identical] placement-dependent (the E8 calls to LHAlloc /
//  InitNameMapSentinel).
//
//  void *InitNameMapTree(void *obj)   -- thiscall + retn 8 in the original
//  (obj in ECX, two stack args unused), declared object-first here.
//
//  Initializes the 0x20-byte name-map tree object in place: +0x00 = the
//  4-byte self-referencing head node (the block stores the tree object
//  pointer; NULL when the allocation fails), then the +0x18 sentinel
//  node via InitNameMapSentinel (the 48-byte self-looped sentinel +
//  the +0x1C count zero).  Returns the object.  Replaces the no-op
//  sub_5AA8F0 stub in gamemain.cpp (called from InitBankContainer
//  0x7201B0 for the container's +0x94 tree).
// ============================================================
void *InitNameMapTree(void *obj)
{
    // +0x00: the 4-byte self-referencing head node.
    DWORD *head = (DWORD *)LHAlloc(4);
    if (head != 0)
        head[0] = (DWORD)obj;
    *(DWORD *)obj = (DWORD)head;

    // +0x18: the 48-byte sentinel node; +0x1C: the node count (0).
    InitNameMapSentinel(obj);
    return obj;
}

// ============================================================
//  NameMapNodeConstruct  (sub_5ACBB0 - sub_5ACC01)  -- the name-map
//  node ctor
//  [NOT byte-identical] placement-dependent (the E8 call to
//  SpeechBankWideAssign).
//
//  void *NameMapNodeConstruct(void *node, void *left, void *parent,
//                             void *right, void *value, BYTE color)
//  -- thiscall + `retn 0x14` in the original (the node in ECX, five
//  stack args), declared node-first per the project convention.
//
//  `value` is the source {key, wide string} pair: +0x00 the u32 key,
//  +0x04 the source F3WString.  Initializes the 48-byte node: the three
//  tree links, the key word, then the empty-SSO wide string (the buffer
//  low word 0 / len 0 / cap 7 -- the same reset idiom the node free
//  uses) which the source value is then assigned into through
//  SpeechBankWideAssign, and finally the color byte and the sentinel
//  flag (0 = a real node, not the sentinel).  Returns the node.
// ============================================================
static void *NameMapNodeConstruct(void *node, void *left, void *parent,
                                  void *right, void *value, BYTE color)
{
    char *n = (char *)node;
    *(void **)n          = left;
    *(void **)(n + 4)    = parent;
    *(void **)(n + 8)    = right;
    *(DWORD *)(n + 0x0C) = *(DWORD *)value;            // the key
    *(WORD *)(n + 0x14)  = 0;                          // the buffer low word = 0
    *(DWORD *)(n + 0x24) = 0;                          // len = 0
    *(DWORD *)(n + 0x28) = 7;                          // cap = the empty-SSO sentinel
    SpeechBankWideAssign((F3WString *)(n + 0x10),
                         (F3WString *)((char *)value + 4), 0, 0xFFFFFFFFu);
    *(BYTE *)(n + 0x2C) = color;
    *(BYTE *)(n + 0x2D) = 0;                           // a real node, not the sentinel
    return node;
}

// ============================================================
//  NameMapInsertNode  (sub_5AB750 - sub_5AB9D8)  -- the name-map node
//  insert + red-black rebalance
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  NameMapAllocBlock / NameMapNodeConstruct / NameMapRotateLeft /
//  NameMapRotateRight + the __security_cookie prologue).
//
//  void *NameMapInsertNode(void *obj, void *out, int leftHint,
//                          void *parent, void *value)
//  -- thiscall + `retn 0x10` in the original (the tree object in ECX,
//  four stack args), declared object-first per the project convention.
//
//  Refuses the insert with std::length_error("map/set<T> too long") when
//  the count reaches 0x7FFFFFE (the original builds a stdext::length_error
//  through the CRT source-string builder + the global STL report handler
//  and std::_Throw; the reachable path never trips it, so the plain throw
//  is equivalent).  Otherwise: allocate the 48-byte node
//  (NameMapAllocBlock(1)), construct it red with the sentinel as both
//  the left and right child and `parent` as its parent, bump the count,
//  then link it -- as the root / leftmost / rightmost when `parent` is
//  the sentinel, else as `parent`'s left child when `leftHint` is
//  nonzero or right child otherwise (keeping the sentinel's leftmost /
//  rightmost words in sync).  Then the MSVC insert fixup: while the
//  current node's parent is red, an all-red uncle case recolors and
//  climbs to the grandparent, otherwise the near nephew is rotated into
//  line and the grandparent rotated, and finally the root (the
//  sentinel's parent) is recolored black.  Writes the {head, node}
//  iterator into `out` and returns it.
// ============================================================
static void *NameMapInsertNode(void *obj, void *out, int leftHint,
                               void *parent, void *value)
{
    char *m    = (char *)obj;
    char *sent = *(char **)(m + 0x18);
    char *par  = (char *)parent;

    if (*(DWORD *)(m + 0x1C) >= 0x7FFFFFEu)
        throw std::length_error("map/set<T> too long");

    char *node = (char *)NameMapAllocBlock(1);
    if (node != 0)
        NameMapNodeConstruct(node, sent, parent, sent, value, 0);   // red

    *(DWORD *)(m + 0x1C) = *(DWORD *)(m + 0x1C) + 1;    // ++count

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

    // The MSVC red-black insert fixup.
    char *X = node;
    while (*(BYTE *)(*(char **)(X + 4) + 0x2C) == 0)    // the parent is red
    {
        char *p  = *(char **)(X + 4);                   // the parent
        char *gp = *(char **)(p + 4);                   // the grandparent
        int isLeft = (*(void **)gp == p) ? 1 : 0;
        char *uncle = isLeft ? *(char **)(gp + 8) : *(char **)gp;

        if (*(BYTE *)(uncle + 0x2C) == 0)               // the uncle is red
        {
            *(BYTE *)(uncle + 0x2C) = 1;                // black
            *(BYTE *)(gp + 0x2C)    = 0;                // the grandparent red
            X = gp;                                     // climb and repeat
            continue;
        }
        if (isLeft)
        {
            if (X == *(void **)(p + 8))                 // an inner nephew
            {
                X = p;
                NameMapRotateLeft(obj, X);
            }
            p  = *(char **)(X + 4);
            gp = *(char **)(p + 4);
            *(BYTE *)(p  + 0x2C) = 1;                   // the parent black
            *(BYTE *)(gp + 0x2C) = 0;                   // the grandparent red
            NameMapRotateRight(obj, gp);
        }
        else
        {
            if (X == *(void **)p)                       // an inner nephew
            {
                X = p;
                NameMapRotateRight(obj, X);
            }
            p  = *(char **)(X + 4);
            gp = *(char **)(p + 4);
            *(BYTE *)(p  + 0x2C) = 1;
            *(BYTE *)(gp + 0x2C) = 0;
            NameMapRotateLeft(obj, gp);
        }
    }
    *(BYTE *)(*(char **)(*(char **)(m + 0x18) + 4) + 0x2C) = 1;   // the root is black

    *(void **)((char *)out + 4) = node;
    *(void **)(out) = *(void **)m;
    return out;
}

// ============================================================
//  NameMapIterPrev  (sub_5AC7C0 - sub_5AC848)  -- the MSVC debug
//  _Rb_tree in-order predecessor for a `{tag, node}` iterator
//  [NOT byte-identical] placement-dependent (the E8 call to
//  __invalid_parameter_noinfo).
//
//  Moves the iterator's node word (+4) backwards: the rightmost node of
//  the node's left subtree when that subtree exists, otherwise the
//  ancestor chain top for which the node sits in a left subtree (climbing
//  while the current node is its parent's left child); decrementing the
//  sentinel (the end iterator) yields the tree's rightmost node.
//  `__invalid_parameter_noinfo` fires on a null tag, on a sentinel result
//  of the sentinel-decrement path, and on a sentinel in the climb result.
// ============================================================
static void NameMapIterPrev(void *iter)
{
    char *it = (char *)iter;
    if (*(void **)it == 0)
        F3InvalidParam();
    char *node = *(char **)(it + 4);

    if (*(BYTE *)(node + 0x2D) != 0)                    // the sentinel: --end()
    {
        node = *(char **)(node + 8);                    // the rightmost
        *(void **)(it + 4) = node;
        if (*(BYTE *)(node + 0x2D) != 0)
            F3InvalidParam();
        return;
    }

    char *left = *(char **)node;
    if (*(BYTE *)(left + 0x2D) == 0)
    {
        char *cur = left;
        for (;;)
        {
            char *right = *(char **)(cur + 8);
            if (*(BYTE *)(right + 0x2D) != 0)           // the rightmost
                break;
            cur = right;
        }
        *(void **)(it + 4) = cur;
        return;
    }

    // The node is the leftmost: climb the ancestor chain.
    char *anc = *(char **)(node + 4);
    if (*(BYTE *)(anc + 0x2D) == 0)
    {
        for (;;)
        {
            if (*(void **)(it + 4) != *(void **)anc)    // not a left child
                break;
            *(void **)(it + 4) = anc;
            anc = *(char **)(anc + 4);
            if (*(BYTE *)(anc + 0x2D) != 0)             // the sentinel
                break;
        }
    }
    if (*(BYTE *)(*(char **)(it + 4) + 0x2D) != 0)
        F3InvalidParam();
    *(void **)(it + 4) = anc;
}
// ============================================================
//  NameMapIterEqual  (sub_5AAD40 - sub_5AAD68)  -- the MSVC debug
//  _Rb_tree iterator comparison
//  [NOT byte-identical] placement-dependent (the E8 call to
//  __invalid_parameter_noinfo).
//
//  int NameMapIterEqual(void *a, void *b)  -- thiscall + `retn 4` in
//  the original (iterator `a` in ECX, iterator `b` on the stack).
//  Both tags must be non-null and equal (`__invalid_parameter_noinfo`
//  otherwise); the result is whether the two node words match.
// ============================================================
static int NameMapIterEqual(void *a, void *b)
{
    if (*(void **)a == 0 || *(void **)a != *(void **)b)
        F3InvalidParam();
    return *(void **)((char *)a + 4) == *(void **)((char *)b + 4) ? 1 : 0;
}

// ============================================================
//  NameMapInsertKeyValue  (sub_5AB4F0 - sub_5AB5E3)  -- the name-map
//  full find-or-insert (the MSVC debug map::insert(value))
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  NameMapInsertNode / NameMapIterPrev + the __security_cookie
//  prologue).
//
//  void *NameMapInsertKeyValue(void *obj, void *out, void *value)
//  -- thiscall + `retn 8` in the original (the tree object in ECX, the
//  out pair and the value on the stack), declared object-first.
//
//  `out` is the 12-byte {iterator, inserted} pair.  Descends from the
//  root while the current node is real, tracking the last real node
//  (the insert parent) and the side the key belongs on (left while
//  key < node->key); an empty tree leaves the sentinel as the parent.
//  When the key sorts left of the parent and the parent is the tree's
//  leftmost, the new node is linked as the parent's left child;
//  otherwise the iterator steps back to the parent's predecessor and,
//  when that predecessor's key is already >= the key, the insert is
//  refused (inserted = 0, the iterator on the predecessor).  A key
//  sorting right of the parent is refused when the parent's key is
//  already >= the key, else linked as the parent's right child.  Every
//  accepted insert goes through NameMapInsertNode (inserted = 1).
// ============================================================
static void *NameMapInsertKeyValue(void *obj, void *out, void *value)
{
    char *m    = (char *)obj;
    char *sent = *(char **)(m + 0x18);
    // `out` is the original's 12-byte result block: a {tag dword, node dword}
    // iterator pair at +0 / +4 plus the inserted flag BYTE at +8
    // (`*(_DWORD*)(a2+0)`, `*(_DWORD*)(a2+4)`, `*(_BYTE*)(a2+8)`).
    DWORD  *opIt = (DWORD *)out;
    BYTE   *opIn = (BYTE *)((char *)out + 8);
    void *head = *(void **)m;
    unsigned int key = *(unsigned int *)value;

    char *hint = *(char **)(sent + 4);                  // the root
    int leftHint = 1;
    if (*(BYTE *)(hint + 0x2D) == 0)                    // a non-empty tree
    {
        char *cur = hint;
        for (;;)
        {
            hint = cur;
            leftHint = (key < *(unsigned int *)(cur + 0x0C)) ? 1 : 0;
            cur = *(char **)(leftHint ? cur : cur + 8);
            if (*(BYTE *)(cur + 0x2D) != 0)             // the sentinel: done
                break;
        }
    }

    if (leftHint)                                       // key < hint->key
    {
        void *it[2];
        it[0] = head;
        it[1] = hint;
        if (head == 0)
            F3InvalidParam();
        if (hint == *(char **)sent)                     // the parent is the leftmost
        {
            NameMapInsertNode(obj, it, 1, hint, value);
            opIt[0] = *(DWORD *)it;
            opIt[1] = *(DWORD *)((char *)it + 4);
            *opIn   = 1;
            return out;
        }
        NameMapIterPrev(it);                            // step back to the predecessor
        if (*(unsigned int *)((char *)it[1] + 0x0C) >= key)
        {
            opIt[0] = *(DWORD *)it;
            opIt[1] = *(DWORD *)((char *)it + 4);
            *opIn   = 0;
            return out;
        }
        NameMapInsertNode(obj, it, leftHint, hint, value);
        opIt[0] = *(DWORD *)it;
        opIt[1] = *(DWORD *)((char *)it + 4);
        *opIn   = 1;
        return out;
    }

    if (*(unsigned int *)(hint + 0x0C) >= key)          // the parent already covers the key
    {
        opIt[0] = (DWORD)head;
        opIt[1] = (DWORD)hint;
        *opIn   = 0;
        return out;
    }
    {
        void *it[2];
        it[0] = head;
        it[1] = hint;
        NameMapInsertNode(obj, it, leftHint, hint, value);
        opIt[0] = *(DWORD *)it;
        opIt[1] = *(DWORD *)((char *)it + 4);
        *opIn   = 1;
        return out;
    }
}

// ============================================================
//  NameMapLinkAtNode  (the 0x5AAA36 / 0x5AAAB4 tails of sub_5AA950)
//  -- the hinted link-at-a-node step of NameMapInsertHinted
//  [NOT byte-identical] placement-dependent (the E8 call to
//  NameMapInsertNode).
//
//  Links the new node under `node`: as its right child when `node`'s
//  right child is the sentinel, as its left child otherwise (the
//  original's two copies of this test, at 0x5AAA36 and 0x5AAAB4).
// ============================================================
static void *NameMapLinkAtNode(void *obj, void *out, void *node, void *value)
{
    if (*(BYTE *)(*(char **)((char *)node + 8) + 0x2D) != 0)   // no right child
        return NameMapInsertNode(obj, out, 0, node, value);
    return NameMapInsertNode(obj, out, 1, node, value);
}

// ============================================================
//  NameMapInsertHinted  (sub_5AA950 - sub_5AAB12)  -- the name-map
//  hinted insert (the target of this task)
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  NameMapInsertNode / NameMapInsertKeyValue / NameMapIterPrev /
//  NameMapIterNext / NameMapIterEqual / F3InvalidParam + the
//  __security_cookie prologue).
//
//  void *NameMapInsertHinted(void *obj, void *out, void *tag,
//                            void *node, void *value)
//  -- thiscall + `retn 0x10` in the original (the tree object in ECX,
//  four stack args), declared object-first.  Inserts the {key, wide
//  string} `value` into the name-map tree at the position hinted by
//  the `{tag, node}` iterator and writes the resulting `{head, node}`
//  iterator into `out` (returning it).
//
//  Fast paths that link the new node directly (all through
//  NameMapInsertNode): an empty tree (the count at +0x1C is 0) links
//  it as the root; a leftmost hint whose key is smaller links it as
//  the new leftmost; an end hint whose key is larger than the tree's
//  rightmost links it as the new rightmost.  An interior hint steps
//  its iterator back (NameMapIterPrev) when its key is larger, and
//  forward (NameMapIterNext + NameMapIterEqual) when its key is
//  smaller, and links at the node itself (NameMapLinkAtNode) only
//  when the forward step reaches the end (the node is the tree's
//  maximum).  Everything else falls through to the full find-or-insert
//  NameMapInsertKeyValue (the lower-bound descent), whose pair result
//  is copied into `out` with the inserted flag dropped.  Every branch
//  validates the iterator tag against the tree head first
//  (F3InvalidParam on a null / foreign tag).
// ============================================================
void *NameMapInsertHinted(void *obj, void *out, void *tag, void *node, void *value)
{
    char *m    = (char *)obj;
    char *sent = *(char **)(m + 0x18);
    // `out` is the original's 12-byte result block: a {tag dword, node dword}
    // iterator pair at +0 / +4 plus the inserted flag BYTE at +8
    // (`*(_DWORD*)(a2+0)`, `*(_DWORD*)(a2+4)`, `*(_BYTE*)(a2+8)`).
    DWORD  *opIt = (DWORD *)out;
    BYTE   *opIn = (BYTE *)((char *)out + 8);
    char *np   = (char *)node;
    void *head = *(void **)m;
    unsigned int key = *(unsigned int *)value;

    if (*(DWORD *)(m + 0x1C) == 0)                      // an empty tree
        return NameMapInsertNode(obj, out, 1, sent, value);

    if (tag == 0 || tag != head)
        F3InvalidParam();

    if (np == *(char **)sent)                           // the hint is the leftmost
    {
        if (key < *(unsigned int *)(np + 0x0C))
            return NameMapInsertNode(obj, out, 1, np, value);
    }
    else
    {
        if (tag == 0 || tag != head)
            F3InvalidParam();
        if (np == sent)                                 // the hint is the end
        {
            char *rightmost = *(char **)(sent + 8);
            if (*(unsigned int *)(rightmost + 0x0C) < key)
                return NameMapInsertNode(obj, out, 0, rightmost, value);
        }
        else
        {
            if (tag == 0 || tag != head)
                F3InvalidParam();
            unsigned int nodeKey = *(unsigned int *)(np + 0x0C);
            if (nodeKey > key)
            {
                void *it[2];
                it[0] = tag;
                it[1] = np;
                NameMapIterPrev(it);
                if (nodeKey < key)                      // unreachable: nodeKey > key
                    return NameMapLinkAtNode(obj, out, np, value);
            }
            else if (nodeKey < key)
            {
                void *it[2];
                void *endIt[2];
                it[0]    = tag;
                it[1]    = np;
                endIt[0] = head;
                endIt[1] = sent;
                NameMapIterNext(it);
                if (NameMapIterEqual(it, endIt))        // the node is the maximum
                    return NameMapLinkAtNode(obj, out, np, value);
            }
        }
    }

    // The full find-or-insert path (the lower-bound descent + link).
    {
        void *pair[3];
        void *r = NameMapInsertKeyValue(obj, pair, value);
        opIt[0] = *(DWORD *)r;
        opIt[1] = *(DWORD *)((char *)r + 4);
        return out;
    }
}


// ============================================================
//  NameMapTreeHintSearch  (sub_5AAB20 - 0x5AAB56)  -- the name-map
//  hint (insert-parent) search
//  [NOT byte-identical] placement-dependent (no E8 calls, but the
//  function body cannot be inlined at the original address range).
//
//  void NameMapTreeHintSearch(void *obj, void *out, unsigned int key)
//  -- thiscall + `retn 4` in the original (the tree object in ECX, the
//  key pointer on the stack), declared object-first per the project
//  convention.  `out` is the 2-dword {tag, node} scratch the original
//  writes into.
//
//  Descends from the root (the sentinel's +0x04 parent) while the
//  current node is a real node (sentinel flag +0x2D clear): when the
//  node's key (+0x0C) is >= the search key it remembers the node and
//  follows its left child (+0x00), otherwise it follows the right
//  child (+0x08).  The last remembered node is the insert parent (the
//  sentinel when the tree is empty or the key is a new maximum).
//  Writes {the tree's +0x00 head word, the parent} into `out`.
// ============================================================
static void NameMapTreeHintSearch(void *obj, void *out, unsigned int key)
{
    char *m    = (char *)obj;
    char *par  = *(char **)(m + 0x18);        // the sentinel
    char *node = *(char **)(par + 4);         // the root

    while (*(BYTE *)(node + 0x2D) == 0)       // a real node
    {
        if (*(DWORD *)(node + 0x0C) >= key)   // node->key >= key: go left
        {
            par  = node;
            node = *(char **)node;
        }
        else
            node = *(char **)(node + 8);      // go right
    }

    ((DWORD *)out)[0] = (DWORD)*(void **)m;   // the head tag word
    ((DWORD *)out)[1] = (DWORD)par;           // the insert parent
}


// The {key, wide string} pair NameMapInsertHinted / NameMapNodeConstruct
// consume: +0x00 the u32 key, +0x04 the source F3WString.  File-local -- the
// public find-or-insert below takes the bare key and builds the pair itself.
typedef struct NameMapValuePair
{
    DWORD     key;
    F3WString value;
} NameMapValuePair;


// ============================================================
//  NameMapTreeFindOrInsert  (sub_5AA1A0 - 0x5AA2D6)  -- the name-map
//  find-or-insert (the MSVC debug std::map<u32, wstring>::operator[] )
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  NameMapTreeHintSearch / SpeechBankWideAssign / NameMapInsertHinted /
//  F3InvalidParam + the __security_cookie prologue / epilogue).
//
//  void *NameMapTreeFindOrInsert(void *obj, unsigned int key)
//  -- thiscall + `retn 4` in the original (the tree object in ECX, the
//  key pointer on the stack), declared object-first per the project
//  convention.  Returns the wide-string payload of the node for `key`
//  (node + 0x10), inserting a default-constructed (empty) entry when
//  the key is absent.
//
//  The hint search (NameMapTreeHintSearch) supplies the {tag, node}
//  insert parent; the tag is validated against the tree's +0x00 head
//  word (F3InvalidParam on a null / foreign tag).  When the parent is
//  the sentinel or the parent's key is larger than `key`, the entry is
//  missing: the original default-constructs the {key, empty wide
//  string} pair (cap 7 / len 0 / SSO NUL), runs it through
//  SpeechBankWideAssign (offset 0 / count -1) into itself -- the
//  redundant self-assign the MSVC `_Value_traits` value-init does --
//  then inserts it through NameMapInsertHinted and adopts the returned
//  {head, node} iterator.  (Both temporaries stay empty SSO, so the
//  original's post-insert destroys are no-ops and are not replayed.)
//  Finally the tag word is dereferenced back to the tree object and the
//  node is rejected when it is the sentinel; the payload pointer
//  (node + 0x10) is returned.
// ============================================================
void *NameMapTreeFindOrInsert(void *obj, unsigned int key)
{
    char *m    = (char *)obj;
    char *sent = *(char **)(m + 0x18);
    DWORD hintIt[2];

    NameMapTreeHintSearch(obj, hintIt, key);
    char *tag  = (char *)hintIt[0];
    char *node = (char *)hintIt[1];

    if (tag == 0 || tag != (char *)*(void **)m)
        F3InvalidParam();

    if (node == sent || key < *(DWORD *)(node + 0x0C))
    {
        // the {key, wide string} pair the insert consumes (value + 0x00
        // the u32 key, value + 0x04 the source wide string).
        NameMapValuePair pair;
        pair.key = key;
        pair.value.d0        = 0;
        pair.value.cap       = 7;             // the empty-SSO sentinel
        pair.value.len       = 0;
        pair.value.u.buf[0]  = 0;

        SpeechBankWideAssign(&pair.value, &pair.value, 0, 0xFFFFFFFFu);

        DWORD outIt[2];
        void *r = NameMapInsertHinted(obj, outIt, tag, node, &pair);
        tag  = (char *)outIt[0];
        node = (char *)outIt[1];
        (void)r;
    }

    if (tag == 0)
        F3InvalidParam();
    else
        tag = *(char **)tag;                  // the head block stores the tree object

    if (node == *(char **)(tag + 0x18))       // the sentinel: not a real node
        F3InvalidParam();

    return node + 0x10;                       // the wide-string payload
}
