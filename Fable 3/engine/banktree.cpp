// Fable 3 -- asset-bank red-black tree implementation (engine/banktree.cpp).
//
// Re-implements the game's bank-tree red-black-tree node erase (sub_623630)
// and the range-erase built on top of it (sub_624560), plus the rotation,
// leftmost/rightmost, in-order iterator-advance, and subtree-free helpers
// they call.  Every function carries its original IDA address range and a
// `[NOT byte-identical]` note (each has E8 relative calls and/or high-VA
// references, so a naked-asm byte match is not possible).
//
// Bank-tree node layout (24-byte RB header + payload):
//   +0x00  left   (void*)
//   +0x04  parent (void*)
//   +0x08  right  (void*)
//   +0x0C  key
//   +0x10  object
//   +0x14  color  (BYTE: 0 = red, 1 = black)
//   +0x15  sentinel flag (BYTE: non-zero marks the head/sentinel node)
//
// Bank-tree object layout (24 bytes):
//   +0x00  head     (a node pointer, carried into the out-iterator)
//   +0x18  sentinel (the RB head node: left = leftmost, parent = root,
//                    right = rightmost, flag byte +0x15 set)
//   +0x1C  count    (node count, unsigned)

#include <stdexcept>

#include "banktree.h"
#include "common/common.h"   // LHFree
#include "xlip.h"            // F3InvalidParam

// The original's invalid-iterator guard throws a std::out_of_range
// ("invalid map/set<T> iterator") after routing the exception through the
// CRT's source-string builder and the global STL report handler
// (dword_1DDCFC8).  That path is only reached on a sentinel node, which the
// game never passes here, so a plain std::out_of_range throw is
// functionally equivalent for the reachable code path.
static __declspec(noreturn) void BankTreeThrowOutOfRange(void)
{
    throw std::out_of_range("invalid map/set<T> iterator");
}

// ============================================================
//  BankTreeLeftmost  (0x61E950 - 0x61E96A)  -- leftmost node of the subtree
//  rooted at `node`
//  [NOT byte-identical] placement-dependent (the relative recursive-style
//  self-branch; no other references, but the loop is not a single jump).
//
//  void *BankTreeLeftmost(void *node)   -- cdecl, one arg, returns the node
//
//  Walks the left child (+0x00) links, stopping at the last non-sentinel
//  node (the sentinel has its flag byte at +0x15 set).
// ============================================================
static void *BankTreeLeftmost(void *node)
{
    char *cur = (char *)node;
    for (;;)
    {
        char *left = (char *)*(void **)cur;
        if (*(BYTE *)(left + 0x15) != 0)      // the sentinel
            break;
        cur = left;
    }
    return cur;
}

// ============================================================
//  BankTreeRightmost  (0x61E930 - 0x61E94B)  -- rightmost node of the
//  subtree rooted at `node`
//  [NOT byte-identical] placement-dependent (the relative self-branch).
//
//  void *BankTreeRightmost(void *node)   -- cdecl, one arg
//
//  Walks the right child (+0x08) links, stopping at the last non-sentinel
//  node.
// ============================================================
static void *BankTreeRightmost(void *node)
{
    char *cur = (char *)node;
    for (;;)
    {
        char *right = (char *)*(void **)(cur + 8);
        if (*(BYTE *)(right + 0x15) != 0)      // the sentinel
            break;
        cur = right;
    }
    return cur;
}

// ============================================================
//  BankTreeRotateLeft  (0x620910 - 0x62095B)  -- red-black tree rotate-left
//  [NOT byte-identical] placement-dependent (refs the tree's sentinel at
//  obj+0x18 for the root update).
//
//  void BankTreeRotateLeft(void *obj, void *x)   -- thiscall + retn 4
//
//  Standard MSVC _Rb_tree rotate-left of node `x` (y = x->right): y takes x's
//  place, x becomes y's left child.
// ============================================================
static void BankTreeRotateLeft(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = (char *)*(void **)(X + 8);          // y = x->right
    char *yl = (char *)*(void **)Y;               // y->left

    *(void **)(X + 8) = yl;                        // x->right = y->left
    if (*(BYTE *)(yl + 0x15) == 0)
        *(void **)(yl + 4) = X;                    // y->left->parent = x

    char *xp = (char *)*(void **)(X + 4);          // x->parent
    *(void **)(Y + 4) = xp;                        // y->parent = x->parent

    char *sent = (char *)*(void **)((char *)obj + 0x18);
    if (X == *(void **)(sent + 4)) {               // x was the root
        *(void **)(sent + 4) = Y;                  // root = y
        *(void **)Y = X;                           // y->left = x
        *(void **)(X + 4) = Y;                     // x->parent = y
    } else if (X == *(void **)(xp)) {              // x was the left child
        *(void **)(xp) = Y;                        // parent->left = y
        *(void **)Y = X;                           // y->left = x
        *(void **)(X + 4) = Y;                     // x->parent = y
    } else {                                       // x was the right child
        *(void **)(xp + 8) = Y;                    // parent->right = y
        *(void **)Y = X;                           // y->left = x
        *(void **)(X + 4) = Y;                     // x->parent = y
    }
}

// ============================================================
//  BankTreeRotateRight  (0x61E990 - 0x61E9DF)  -- red-black tree rotate-right
//  [NOT byte-identical] placement-dependent (refs the tree's sentinel at
//  obj+0x18 for the root update).
//
//  void BankTreeRotateRight(void *obj, void *x)   -- thiscall + retn 4
//
//  Mirror of BankTreeRotateLeft (y = x->left).
// ============================================================
static void BankTreeRotateRight(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = (char *)*(void **)X;                // y = x->left
    char *yr = (char *)*(void **)(Y + 8);         // y->right

    *(void **)X = yr;                             // x->left = y->right
    if (*(BYTE *)(yr + 0x15) == 0)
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
        *(void **)(Y + 8) = X;                    // y->right = x
        *(void **)(X + 4) = Y;                    // x->parent = y
    } else {                                      // x was the left child
        *(void **)(xp) = Y;                       // parent->left = y
        *(void **)(Y + 8) = X;                    // y->right = x
        *(void **)(X + 4) = Y;                    // x->parent = y
    }
}

// ============================================================
//  BankTreeIterNext  (0x61EC30 - 0x61EC92)  -- advance a red-black tree
//  in-order iterator to its successor (in place)
//  [NOT byte-identical] placement-dependent (the __invalid_parameter_noinfo
//  IAT-slot calls).
//
//  void BankTreeIterNext(void *iter)   -- thiscall, plain retn
//
//  `iter` is an adjacent {tag, node} pair (the original passes the address of
//  the caller's two stack slots).  tag (iter+0) must be non-zero; node
//  (iter+4) must not be the sentinel.  When node has a real right child the
//  successor is the leftmost node of that right subtree; otherwise it walks
//  the parent chain (+0x04) up until the first ancestor that is not a right
//  child (or the sentinel).
//
//  Exported (was static) so engine/gamemain_gui.cpp's HudScriptFlush (sub_C28C00)
//  can drive the same +0x15-sentinel bank-tree walk its bank text tree uses.
// ============================================================
void BankTreeIterNext(void *iter)
{
    if (*(void **)iter == 0)
        F3InvalidParam();
    char *np = (char *)iter + 4;                 // &node
    void *node = *(void **)np;
    if (*(BYTE *)((char *)node + 0x15) != 0) {   // node is the sentinel
        F3InvalidParam();
        return;                                   // original: jmp (no return)
    }

    void *right = *(void **)((char *)node + 8);
    if (*(BYTE *)((char *)right + 0x15) == 0) {  // a real right child
        void *cur = right;
        void *nxt = *(void **)cur;
        while (*(BYTE *)((char *)nxt + 0x15) == 0) {
            cur = nxt;
            nxt = *(void **)cur;
        }
        *(void **)np = cur;                        // successor = leftmost(right)
    } else {                                       // the sentinel right child
        void *anc = *(void **)((char *)node + 4);
        for (;;) {
            if (*(BYTE *)((char *)anc + 0x15) != 0)
                break;                             // ancestor is the sentinel
            if (*(void **)np != *(void **)((char *)anc + 8))
                break;                             // node is not the right child
            *(void **)np = anc;
            anc = *(void **)((char *)anc + 4);
        }
        *(void **)np = anc;
    }
}

// ============================================================
//  BankTreeFreeSubtree  (0x621630 - 0x621662)  -- free every node of the
//  red-black subtree rooted at `node`
//  [NOT byte-identical] placement-dependent (the recursive call) and refs
//  the heap table (dword_2075B24) at its original high VA (the node frees go
//  through it, i.e. LHFree).
//
//  void BankTreeFreeSubtree(void *obj, void *node)   -- thiscall + retn 4
//
//  Frees the subtree rooted at `node`: recurse into the node's right subtree
//  (+0x08), free the node through the heap, then advance to the node's left
//  child (+0x00) and repeat.  Stops (without freeing) at the sentinel -- the
//  caller frees the sentinel node separately.
// ============================================================
static void BankTreeFreeSubtree(void *obj, void *node)
{
    for (;;)
    {
        char *n = (char *)node;
        if (*(BYTE *)(n + 0x15) != 0)             // the sentinel
            break;
        BankTreeFreeSubtree(obj, *(void **)(n + 8));   // the right subtree
        LHFree(node);                              // free this node
        node = *(void **)n;                        // advance to the left child
    }
}

// ============================================================
//  BankTreeEraseNode  (0x623630 - 0x623953)  -- erase one red-black tree node
//  [NOT byte-identical] placement-dependent (the relative calls to the
//  iterator-advance / leftmost / rightmost / rotate helpers and LHFree) and
//  refs the high-VA exception machinery (dword_1DDCFC8, the std::out_of_range
//  / logic_error vtables, sub_402F00 / sub_401BD0 / std::_Throw) -- the
//  invalid-iterator throw is simplified to a std::out_of_range.
//
//  void *BankTreeEraseNode(void *obj, void *out, void *tag, void *node)
//
//  Original: thiscall + `retn 0xC` (obj in ECX, the 8-byte {tag, node}
//  out-iterator scratch in EDX, the erase `tag`/`node` pair on the stack).
//  `node` must not be the sentinel (std::out_of_range otherwise).  It
//  advances the {tag, node} iterator to the in-order successor, unlinks the
//  node from the tree (relinking the successor into its place when it has two
//  children), rebalances when the removed node was black, frees the node,
//  decrements the tree's count (+0x1C), and writes {head, successor} to the
//  out-iterator (returned).  Non-static: shared with engine/gamemain_gui.cpp's
//  RecordMapSetEntry (sub_1_872450), whose 0x89BB40 twin has byte-for-byte
//  identical pseudocode modulo the helper addresses.
// ============================================================
void *BankTreeEraseNode(void *obj, void *out, void *tag, void *node)
{
    char *m    = (char *)obj;
    char *sent = (char *)*(void **)(m + 0x18);    // the sentinel head node

    if (*(BYTE *)((char *)node + 0x15) != 0)
        BankTreeThrowOutOfRange();               // throws; does not return

    char *N = (char *)node;                       // the original node (ebp)

    // Advance the {tag, node} iterator to the in-order successor.  The
    // original keeps the pair on the caller's stack (arg_4 / arg_8, 4 bytes
    // apart) and advances arg_8 in place; here it is staged in an adjacent
    // 2-dword local so the successor lands in `node` (used for out[1]).
    {
        void *it[2];
        it[0] = tag;
        it[1] = node;
        BankTreeIterNext(it);
        node = it[1];                              // node <- successor
    }

    // Register-style locals mirroring the original's working registers.
    char *eax = 0, *ecx = 0, *edx = 0, *esi = 0, *edi = 0;
    unsigned char dl = 0;
    char *left = 0, *right = 0;

    // ---- pick the node `edi` to splice in / relink, and relink the tree ----
    ecx = (char *)*(void **)N;                    // N->left
    if (*(BYTE *)(ecx + 0x15) != 0) {             // N->left is the sentinel
        edi = (char *)*(void **)(N + 8);          // edi = N->right
        goto splice;
    }
    edx = (char *)*(void **)(N + 8);              // N->right
    if (*(BYTE *)(edx + 0x15) != 0) {             // N->right is the sentinel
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
    if (*(BYTE *)(edi + 0x15) == 0)               // splice in a real child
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
        if (*(BYTE *)(edi + 0x15) != 0)
            *(void **)(sent) = esi;
        else
            *(void **)(sent) = BankTreeLeftmost(edi);
    }
    if (*(void **)(sent + 8) == N) {
        if (*(BYTE *)(edi + 0x15) != 0)
            *(void **)(sent + 8) = esi;
        else
            *(void **)(sent + 8) = BankTreeRightmost(edi);
    }
    goto rebalance;

relink_s:
    // S (=eax) takes N's spot; S's old position is spliced in S->right.
    *(void **)((char *)ecx + 4) = eax;            // (N->left)->parent = S
    ecx = (char *)*(void **)N;                    // N->left
    *(void **)eax = ecx;                          // S->left = N->left
    if (eax != *(void **)(N + 8)) {               // S is not directly N->right
        esi = (char *)*(void **)(eax + 4);        // esi = S->parent
        if (*(BYTE *)(edi + 0x15) == 0)
            *(void **)(edi + 4) = esi;            // (S->right)->parent
        *(void **)(esi) = edi;                    // (S->parent)->left = S->right
        *(void **)(eax + 8) = *(void **)(N + 8);  // S->right = N->right
        *(void **)((char *)*(void **)(N + 8) + 4) = eax;  // (N->right)->parent = S
        // esi stays = S->parent (the node above the erased node)
    } else {
        esi = eax;                                 // esi = S (S is N->right)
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
        unsigned char c = *(BYTE *)(N + 0x14);
        *(BYTE *)(N + 0x14) = *(BYTE *)(eax + 0x14);
        *(BYTE *)(eax + 0x14) = c;
    }
    goto rebalance;

rebalance:
    if (*(BYTE *)(N + 0x14) != 1)                 // N was red -> no fix-up
        goto free_node;
    if (edi == *(void **)(sent + 4))              // edi is the root
        goto rebalance_done;
    for (;;) {
        if (*(BYTE *)(edi + 0x14) != 1)           // edi is red
            goto rebalance_done;

        // ---- the sibling is `eax` (left or right of `esi` = N->parent) ----
        eax = (char *)*(void **)esi;               // esi->left
        if (edi != eax)
            goto edi_right;

        // edi == esi->left: the sibling is esi->right
        eax = (char *)*(void **)(esi + 8);
        if (*(BYTE *)(eax + 0x14) == 0) {         // sibling is red
            *(BYTE *)(eax + 0x14) = 1;
            *(BYTE *)(esi + 0x14) = 0;
            BankTreeRotateLeft(obj, esi);
            eax = (char *)*(void **)(esi + 8);
        }
        if (*(BYTE *)(eax + 0x15) != 0)           // sibling is the sentinel
            goto advance;
        left = (char *)*(void **)eax;
        right = (char *)*(void **)(eax + 8);
        if (*(BYTE *)(left + 0x14) == 1 && *(BYTE *)(right + 0x14) == 1) {
            *(BYTE *)(eax + 0x14) = 0;            // both children black
            goto advance;
        }
        if (*(BYTE *)(right + 0x14) == 1) {       // far nephew black: swap
            *(BYTE *)(left + 0x14) = 1;
            *(BYTE *)(eax + 0x14) = 0;
            BankTreeRotateRight(obj, eax);
            eax = (char *)*(void **)(esi + 8);
        }
        // right is red: recolor and rotate-left, then done
        dl = *(BYTE *)(esi + 0x14);
        *(BYTE *)(eax + 0x14) = dl;
        *(BYTE *)(esi + 0x14) = 1;
        eax = (char *)*(void **)(eax + 8);
        *(BYTE *)(eax + 0x14) = 1;
        BankTreeRotateLeft(obj, esi);
        goto rebalance_done;

edi_right:
        // edi == esi->right: the sibling is esi->left
        if (*(BYTE *)(eax + 0x14) == 0) {         // sibling is red
            *(BYTE *)(eax + 0x14) = 1;
            *(BYTE *)(esi + 0x14) = 0;
            BankTreeRotateRight(obj, esi);
            eax = (char *)*(void **)esi;
        }
        if (*(BYTE *)(eax + 0x15) != 0)           // sibling is the sentinel
            goto advance;
        left = (char *)*(void **)eax;
        right = (char *)*(void **)(eax + 8);
        if (*(BYTE *)(left + 0x14) == 1 && *(BYTE *)(right + 0x14) == 1) {
            *(BYTE *)(eax + 0x14) = 0;            // both children black
            goto advance;
        }
        if (*(BYTE *)(left + 0x14) == 1) {        // left black (right red)
            *(BYTE *)(right + 0x14) = 1;
            *(BYTE *)(eax + 0x14) = 0;
            BankTreeRotateLeft(obj, eax);
            eax = (char *)*(void **)esi;
        }
        // left is red: recolor and rotate-right, then done
        dl = *(BYTE *)(esi + 0x14);
        *(BYTE *)(eax + 0x14) = dl;
        *(BYTE *)(esi + 0x14) = 1;
        eax = (char *)*(void **)eax;
        *(BYTE *)(eax + 0x14) = 1;
        BankTreeRotateRight(obj, esi);
        goto rebalance_done;

advance:
        edi = esi;                                 // climb to the parent
        esi = (char *)*(void **)(esi + 4);
        if (edi == *(void **)(sent + 4))           // reached the root
            goto rebalance_done;
        continue;                                  // re-test at the new level

rebalance_done:
        *(BYTE *)(edi + 0x14) = 1;                 // mark the node black
    }

free_node:
    LHFree(N);                                     // free the erased node
    {
        unsigned int count = *(DWORD *)(m + 0x1C);
        if (count > 0)
            *(DWORD *)(m + 0x1C) = count - 1;
    }
    *(void **)((char *)out + 4) = node;            // out[1] = successor
    *(void **)(out) = *(void **)(m);               // out[0] = head
    return out;
}

// ============================================================
//  BankTreeEraseRange  (0x624560 - 0x624643)  -- the target: erase the bank
//  tree's in-order node range [start, end)
//  [NOT byte-identical] placement-dependent (the relative calls to the
//  subtree-free / iterator-advance / node-erase helpers and the
//  __invalid_parameter_noinfo IAT slot).
//
//  void *BankTreeEraseRange(void *obj, void *out, void *bound0, void *start,
//                           void *bound1, void *end)
//
//  Original: thiscall + `retn 0x14` (obj in ECX, five stack args).  The
//  bounds must match the tree's head (obj+0x00): `bound0`/`bound1` are each
//  non-null and == the head, `start` (== bound0 in the fast path) is the
//  sentinel's leftmost node, and `end` (== the sentinel) is the erase limit.
//
//  Fast path (start == leftmost && end == sentinel): free the whole tree from
//  the root, reset the sentinel to an empty self-referencing node, clear the
//  count, and write {head, sentinel} to the out-iterator.
//
//  Otherwise (the generic path): loop -- advance the {start, node} iterator
//  to its successor and erase the (previous) node -- until the running node
//  reaches `end`, then write {head, node} to the out-iterator.  Returns the
//  out-iterator (the caller discards the pointer).
// ============================================================
void *BankTreeEraseRange(void *obj, void *out, void *bound0, void *start,
                         void *bound1, void *end)
{
    char *m       = (char *)obj;
    char *sent    = (char *)*(void **)(m + 0x18);  // the sentinel head node
    void *head    = *(void **)(m);                  // obj+0x00
    void *leftmost = *(void **)(sent);              // sentinel->left
    char *v14[2];                                   // 8-byte out-iterator scratch

    // bound0 must be non-null and == the head
    if (start == 0 || start != head)
        F3InvalidParam();
    if (bound0 != leftmost)
        goto generic;
    // bound1 must be non-null and == the head
    if (bound1 == 0 || bound1 != head)
        F3InvalidParam();
    if (end != sent)
        goto generic;

    // ---- fast path: clear the whole tree, return {head, sentinel} ----
    BankTreeFreeSubtree(obj, *(void **)(sent + 4));  // free the root subtree
    *(void **)(sent + 4) = sent;                     // sentinel->parent = sentinel
    *(DWORD *)(m + 0x1C) = 0;                        // count = 0
    *(void **)sent = sent;                           // sentinel->left = sentinel
    *(void **)(sent + 8) = sent;                     // sentinel->right = sentinel
    *(void **)out = 0;
    *(void **)((char *)out + 4) = *(void **)sent;
    *(void **)out = head;
    return out;

generic:
    for (;;) {
        if (bound0 == 0 || bound0 != bound1)
            F3InvalidParam();
        if (start == end)
            break;
        void *oldStart = start;                        // the node to erase
        {
            // The iterator is the adjacent {bound0, start} pair; advancing it
            // moves `start` to its in-order successor.
            void *it[2];
            it[0] = bound0;
            it[1] = start;
            BankTreeIterNext(it);
            start = it[1];
        }
        BankTreeEraseNode(obj, v14, bound0, oldStart);  // erase the old node
    }
    *(void **)out = head;                              // out[0] = head
    *(void **)((char *)out + 4) = start;               // out[1] = node
    return out;
}

// ============================================================
//  InitBankTree  (0x6527D0 - 0x652841)  -- the bank-tree object init
//  [NOT byte-identical] placement-dependent (the E8 calls to LHAlloc).
//
//  void *InitBankTree(void *obj)   -- thiscall + retn 8 in the original
//  (obj in ECX, two stack args unused), declared object-first here.
//
//  Initializes the 24-byte bank-tree object in place: +0x00 = the 4-byte
//  self-referencing head node (the block stores the tree object pointer;
//  NULL when the allocation fails), +0x18 = the freshly allocated 24-byte
//  sentinel node (left / parent / right = the block itself -- the RB head
//  self-loop -- color +0x14 = black, sentinel flag +0x15 = 1, the three
//  self-reference dwords self-pointing at the block), and the node count
//  zeroed in +0x1C.  The payload words (+0x0C..+0x13) are left untouched,
//  exactly as the original does.  The original's OOM path is a wild write
//  (it stores through a NULL sentinel unconditionally), so the OOM
//  stand-in stores NULL / leaves the count zeroed instead of trapping.
// ============================================================
void *InitBankTree(void *obj)
{
    // +0x00: the 4-byte self-referencing head node.
    DWORD *head = (DWORD *)LHAlloc(4);
    if (head != 0)
        head[0] = (DWORD)obj;
    *(DWORD *)obj = (DWORD)head;

    // +0x18: the 24-byte sentinel node; +0x1C: the node count (0).
    DWORD *sent = (DWORD *)LHAlloc(24);
    *(DWORD *)((char *)obj + 0x18) = (DWORD)sent;
    *(DWORD *)((char *)obj + 0x1C) = 0;
    if (sent != 0)
    {
        sent[0] = 0;                                  // left
        sent[1] = 0;                                  // parent
        sent[2] = 0;                                  // right
        *(BYTE *)((char *)sent + 0x15) = 0;           // sentinel flag = 0
        *(BYTE *)((char *)sent + 0x14) = 1;           // color = black
        *(BYTE *)((char *)sent + 0x15) = 1;           // sentinel flag = 1
        sent[1] = (DWORD)sent;                        // parent = the block
        sent[0] = (DWORD)sent;                        // left = the block
        sent[2] = (DWORD)sent;                        // right = the block
    }
    return obj;
}

// ============================================================
//  The 0x652-0x655 map cluster -- another compilation of the MSVC _Rb_tree
//  insert template over the same 24-byte node / 24-byte tree-object layout
//  as the bank tree above (the ordering here sends keys >= the node's key
//  down the LEFT child).  The ported caller is TextElementRepublish
//  (sub_C28020) over the HUD-script container's +0x34 id -> tag map; the
//  cluster's rotations are the very BankTreeRotateLeft / BankTreeRotateRight
//  above (sub_1_652B60 calls 0x620910 / 0x61E990 directly).
// ============================================================

//  The original's "map/set<T> too long" refusal routes through
//  F3AStringAssign / AStringAssignRange / dword_4_1DDCF88 / std::_Throw; the
//  count never approaches 0x1FFFFFFE in this build, so a plain throw stands
//  in (the BankTreeThrowOutOfRange precedent).
static __declspec(noreturn) void MapTreeTooLong(void)
{
    throw std::length_error("map/set<T> too long");
}

// ============================================================
//  MapInsertNode  (sub_1_652B60, 0x652B70 - 0x652DB9, 585 B) -- the node
//  build + link + red-black insert fix-up
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  LHAlloc / BankTreeRotateLeft / BankTreeRotateRight / the throw chain and
//  the __security_cookie prologue).
//
//  void *MapInsertNode(void *obj, void *out, int side, void *parent,
//                      void *pair)   -- thiscall + retn 0x10
//
//  Refuses at count >= 0x1FFFFFFE, LHAlloc's the 24-byte RED node (the
//  sentinel as both children, the {key, value} pair copied out of `pair`),
//  bumps the count, and links the node: as the whole tree when `parent` is
//  the sentinel, otherwise as the parent's left child (side != 0, refreshing
//  the leftmost) or right child (side == 0, refreshing the rightmost).  Then
//  the MSVC insert fix-up: while the parent is red, the inner-nephew rotation
//  pair (the original's "i = parent" trick before each rotate) or the
//  all-red-uncle recolor + climb, and finally the forced root black.  Writes
//  {head, node} to the out pair (returned).
// ============================================================
static void *MapInsertNode(void *obj, void *out, int side, char *parent, void *pair)
{
    char *m = (char *)obj;
    char *sentinel = *(char **)(m + 0x18);
    char *node;

    if (*(DWORD *)(m + 0x1C) >= 0x1FFFFFFEu)
        MapTreeTooLong();                             // does not return

    node = (char *)LHAlloc(24);
    if (node != 0)
    {
        *(char **)node = sentinel;                     // left
        *(char **)(node + 4) = (char *)parent;         // parent
        *(char **)(node + 8) = sentinel;               // right
        *(int *)(node + 0x0C) = *(int *)pair;          // key
        *(int *)(node + 0x10) = ((int *)pair)[1];      // value
        *(BYTE *)(node + 0x14) = 0;                    // red
        *(BYTE *)(node + 0x15) = 0;                    // not a sentinel
    }
    *(DWORD *)(m + 0x1C) += 1;                         // the count bump

    if (parent == (void *)sentinel)
    {
        *(char **)(sentinel + 4) = node;               // the new root
        *(char **)sentinel = node;                     // the new leftmost
        *(char **)(sentinel + 8) = node;               // the new rightmost
    }
    else if (side != 0)
    {
        *(char **)parent = node;                       // parent->left = node
        if (parent == *(void **)sentinel)              // parent was the leftmost
            *(char **)sentinel = node;
    }
    else
    {
        *(char **)(parent + 8) = node;                 // parent->right = node
        if (parent == *(char **)(sentinel + 8))        // parent was the rightmost
            *(char **)(sentinel + 8) = node;
    }

    // The MSVC insert fix-up: climb while the parent is red.  `i` tracks the
    // (possibly re-rotated) child; the original keeps the parent pointer in
    // a register and re-reads it through i+4 after each rotation.
    {
        char *i = node;
        for (;;)
        {
            char *P = *(char **)(i + 4);               // the parent
            char *G, *U;
            if (*(BYTE *)(P + 0x14) != 0)              // black (or the sentinel)
                break;
            G = *(char **)(P + 4);                     // the grandparent
            if (P == *(char **)G)                      // P == G->left
            {
                U = *(char **)(G + 8);                 // the uncle
                if (*(BYTE *)(U + 0x14) != 0)          // the uncle is black
                {
                    if (i == *(char **)(P + 8))        // the right-left case
                    {
                        i = P;
                        BankTreeRotateLeft(m, P);
                    }
                    *(BYTE *)(*(char **)(i + 4) + 0x14) = 1;
                    *(BYTE *)(*(char **)(*(char **)(i + 4) + 4) + 0x14) = 0;
                    BankTreeRotateRight(m, *(char **)(*(char **)(i + 4) + 4));
                    continue;
                }
            }
            else                                       // P == G->right
            {
                U = *(char **)G;                       // G->left = the uncle
                if (*(BYTE *)(U + 0x14) != 0)          // the uncle is black
                {
                    if (i == *(char **)P)              // the left-right case
                    {
                        i = P;
                        BankTreeRotateRight(m, P);
                    }
                    *(BYTE *)(*(char **)(i + 4) + 0x14) = 1;
                    *(BYTE *)(*(char **)(*(char **)(i + 4) + 4) + 0x14) = 0;
                    BankTreeRotateLeft(m, *(char **)(*(char **)(i + 4) + 4));
                    continue;
                }
            }
            // The all-red-uncle case: recolor and climb to the grandparent.
            *(BYTE *)(P + 0x14) = 1;
            *(BYTE *)(U + 0x14) = 1;
            *(BYTE *)(G + 0x14) = 0;
            i = G;
        }
        *(BYTE *)(*(char **)(sentinel + 4) + 0x14) = 1;    // the root goes black
    }

    *(char **)((char *)out + 4) = node;                // out[1] = the node
    *(char **)out = *(char **)m;                       // out[0] = the head
    return out;
}

// ============================================================
//  MapIterPrev  (sub_1_64C7D0, 0x64C7E0 - 0x64C869, 137 B) -- step a
//  {tag, node} iterator back to its in-order predecessor (in place)
//  [NOT byte-identical] placement-dependent (the __invalid_parameter_noinfo
//  IAT-slot jmps).
//
//  void MapIterPrev(void *iter)   -- thiscall, plain retn
//
//  The tag (iter+0) must be non-zero.  A sentinel node steps to the tree's
//  rightmost; a node with a real left child steps to the rightmost node of
//  its left subtree; otherwise the walk climbs the parent chain (+0x04) to
//  the first ancestor the node is not the left child of (the sentinel when
//  the node was the leftmost).
// ============================================================
static void MapIterPrev(void *iter)
{
    char *it = (char *)iter;
    char *node;

    if (*(char **)it == 0)
        F3InvalidParam();
    node = *(char **)(it + 4);
    if (*(BYTE *)(node + 0x15) != 0)                   // the sentinel
    {
        node = *(char **)(node + 8);                   // the rightmost
        *(char **)(it + 4) = node;
        if (*(BYTE *)(node + 0x15) == 0)
            return;                                    // a real node
        F3InvalidParam();                              // the empty tree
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
            *(char **)(it + 4) = anc;
        }
        else                                           // the left subtree's rightmost
        {
            char *j = *(char **)(left + 8);
            while (*(BYTE *)(j + 0x15) == 0)
            {
                left = j;
                j = *(char **)(j + 8);
            }
            *(char **)(it + 4) = left;
        }
    }
}

// ============================================================
//  MapIterEqual  (sub_1_61E770, 0x61E780 - 0x61E7A9, 41 B) -- compare two
//  {tag, node} iterators for node equality
//  [NOT byte-identical] placement-dependent (the __invalid_parameter_noinfo
//  IAT-slot call).
//
//  int MapIterEqual(void *iter, void *other)   -- thiscall, plain retn
//
//  The tag (iter+0) must be non-zero and equal to other's tag; returns
//  node == other's node.  (The != twin at 0x61E750 is not ported.)
// ============================================================
static int MapIterEqual(void *iter, void *other)
{
    if (*(char **)iter == 0 || *(char **)iter != *(char **)other)
        F3InvalidParam();
    return *((char **)iter + 1) == *((char **)other + 1);
}

// ============================================================
//  MapLowerBoundInsert  (sub_1_6542E0, 0x6542F0 - 0x6543E0, 240 B) -- the
//  lower-bound find-or-insert at the descent's landing node
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  MapInsertNode / MapIterPrev and the __security_cookie prologue).
//
//  void *MapLowerBoundInsert(void *obj, void *out9, void *pair)
//      -- thiscall + retn 8; out9 = {head +0, node +4, inserted +8}
//
//  Descends from the root (left while key < the node's key), tracking the
//  last real node and the last direction.  When the key sorts left of the
//  landing node's: at the leftmost the node links in as its left child;
//  otherwise MapIterPrev steps back and, when the predecessor's key already
//  covers the key, the position is the predecessor with inserted = 0; else
//  the node inserts as the landing node's left child (inserted = 1).  When
//  the key sorts right of the landing node's, the landing node is the
//  position with inserted = 0.  The empty tree lands on the sentinel ==
//  the leftmost and inserts through MapInsertNode.
// ============================================================
static void *MapLowerBoundInsert(void *obj, void *out9, void *pair)
{
    char *m = (char *)obj;
    char *sentinel = *(char **)(m + 0x18);
    char *node = *(char **)(sentinel + 4);             // the root
    char *last = node;
    int wentLeft = 1;
    int key = *(int *)pair;

    if (*(BYTE *)(node + 0x15) == 0)                   // a non-empty tree
    {
        do
        {
            last = node;
            wentLeft = (key < *(int *)(node + 0x0C));
            node = wentLeft ? *(char **)node : *(char **)(node + 8);
        } while (*(BYTE *)(node + 0x15) == 0);
    }
    {
        char *head = *(char **)m;

        if (!wentLeft)                                 // the key sorts right
        {
            *(char **)out9 = head;
            *(char **)((char *)out9 + 4) = last;
            *(BYTE *)((char *)out9 + 8) = 0;
            return out9;
        }
        if (head == 0)
            F3InvalidParam();
        if (last != *(char **)sentinel)                // not the leftmost
        {
            void *it[2];
            it[0] = head;
            it[1] = last;
            MapIterPrev(it);                           // it[1] = the predecessor
            if (*(int *)((char *)it[1] + 0x0C) >= key) // it already covers the key
            {
                *(char **)out9 = head;
                *(char **)((char *)out9 + 4) = (char *)it[1];
                *(BYTE *)((char *)out9 + 8) = 0;
                return out9;
            }
        }
        {
            void *scratch[2];
            void *r = MapInsertNode(m, scratch, 1, last, pair);
            *(char **)out9 = *(char **)r;
            *(char **)((char *)out9 + 4) = *(char **)((char *)r + 4);
            *(BYTE *)((char *)out9 + 8) = 1;
            return out9;
        }
    }
}

// ============================================================
//  MapHintedInsert  (sub_1_6550B0, 0x6550C0 - 0x65526D, 429 B) -- the
//  hinted-insert dispatcher around MapInsertNode / MapLowerBoundInsert
//  [NOT byte-identical] placement-dependent (the relative E8 calls and the
//  __security_cookie prologue).
//
//  void *MapHintedInsert(void *obj, void *out, void *hint, void *anchor,
//                        void *pair)   -- thiscall + retn 0x10
//
//  The empty tree links the node at the sentinel.  Otherwise the hint must
//  be the tree's head (re-checked on the anchor != leftmost path) and the
//  anchor decides the link site: at the leftmost the key either sorts right
//  (the MapLowerBoundInsert path) or links as the leftmost's left child;
//  at the sentinel the rightmost either covers the key (the
//  MapLowerBoundInsert path) or takes the node as its right child; on an
//  interior anchor, a key before the anchor's steps the iterator back
//  through MapIterPrev (the node links as the anchor's left child, or as
//  the predecessor's right child when the predecessor has no right subtree),
//  an equal key hands over to MapLowerBoundInsert, and a key after the
//  anchor's advances the iterator (the node links as the anchor's right
//  child, or as the successor's left child when the anchor has a right
//  subtree).  Writes {head, node} to the out pair (returned).
// ============================================================
static void *MapHintedInsert(void *obj, void *out, void *hint, char *anchor,
                             void *pair)
{
    char *m = (char *)obj;
    char *sentinel = *(char **)(m + 0x18);
    int key = *(int *)pair;

    if (*(DWORD *)(m + 0x1C) == 0)                     // the empty tree
    {
        MapInsertNode(m, out, 1, sentinel, pair);
        return out;
    }
    if (hint == 0 || hint != *(void **)m)
        F3InvalidParam();                              // the hint must be the head
    if (anchor == *(char **)sentinel)                  // the leftmost
    {
        if (key >= *(int *)(anchor + 0x0C))
            goto lower_bound;
        MapInsertNode(m, out, 1, anchor, pair);
        return out;
    }
    // The original re-checks the hint on the anchor != leftmost path.
    if (hint == 0 || hint != *(void **)m)
        F3InvalidParam();
    if (anchor == sentinel)                            // past the end
    {
        char *rightmost = *(char **)(sentinel + 8);
        if (*(int *)(rightmost + 0x0C) >= key)
            goto lower_bound;
        MapInsertNode(m, out, 0, rightmost, pair);
        return out;
    }
    if (*(int *)(anchor + 0x0C) > key)
    {
        // The key sorts before the anchor: the predecessor decides.
        void *it[2];
        char *prev;
        it[0] = hint;
        it[1] = anchor;
        MapIterPrev(it);
        prev = (char *)it[1];
        if (*(int *)(prev + 0x0C) >= key)
        {
            MapInsertNode(m, out, 1, anchor, pair);
            return out;
        }
        if (*(BYTE *)(*(char **)(prev + 8) + 0x15) == 0)   // a real right child
        {
            MapInsertNode(m, out, 1, anchor, pair);
            return out;
        }
        MapInsertNode(m, out, 0, prev, pair);
        return out;
    }
    if (*(int *)(anchor + 0x0C) >= key)                // an equal key
        goto lower_bound;
    {
        // The key sorts after the anchor: the successor decides.
        void *it[2];
        char *succ;
        it[0] = hint;
        it[1] = anchor;
        BankTreeIterNext(it);
        succ = (char *)it[1];
        if (succ != sentinel && key >= *(int *)(succ + 0x0C))
            goto lower_bound;
        if (*(BYTE *)(*(char **)(anchor + 8) + 0x15) != 0)  // the sentinel right child
        {
            MapInsertNode(m, out, 0, anchor, pair);
            return out;
        }
        MapInsertNode(m, out, 1, succ, pair);
        return out;
    }

lower_bound:
    {
        void *out9[3];
        MapLowerBoundInsert(m, out9, pair);
        *(char **)out = *(char **)out9;
        *(char **)((char *)out + 4) = *(char **)((char *)out9 + 4);
        return out;
    }
}

// ============================================================
//  MapValueSlotFor  (sub_1_655700, 0x655710 - 0x6557D0, 192 B) -- the
//  target: the map's find-or-insert value-slot accessor
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  MapHintedInsert and the __security_cookie prologue).
//
//  void *MapValueSlotFor(void *obj, void *keyp)   -- thiscall + retn 4
//
//  Descends from the root: keys >= the node's key go down the LEFT child
//  (tracking that node as the `last` anchor), the rest down the right, until
//  the sentinel.  When `last` is still the sentinel or the key sorts before
//  `last`'s, MapHintedInsert(m, out, head, last, {key, 0}) builds the node;
//  otherwise `last` is the exact-key node.  The head block must be non-null
//  and the result must not be the sentinel (its +0x18 word, read through the
//  head block's owner word); returns the node's +0x10 value slot.
// ============================================================
void *MapValueSlotFor(void *obj, void *keyp)
{
    char *m = (char *)obj;
    char *sentinel = *(char **)(m + 0x18);
    char *node = *(char **)(sentinel + 4);             // the root
    char *last = sentinel;
    int key = *(int *)keyp;

    while (*(BYTE *)(node + 0x15) == 0)
    {
        if (*(int *)(node + 0x0C) >= key)
        {
            last = node;
            node = *(char **)node;                     // the left child
        }
        else
            node = *(char **)(node + 8);               // the right child
    }
    {
        char *head = *(char **)m;
        char *r0, *r1;
        if (head == 0)
            F3InvalidParam();
        if (last == sentinel || key < *(int *)(last + 0x0C))
        {
            int pair[2];
            void *out[2];
            pair[0] = key;
            pair[1] = 0;
            MapHintedInsert(m, out, head, last, pair);
            r0 = (char *)out[0];
            r1 = (char *)out[1];
        }
        else                                           // the exact-key node
        {
            r0 = head;
            r1 = last;
        }
        if (r0 == 0)
            F3InvalidParam();
        if (r1 == *(char **)(*(char **)r0 + 0x18))     // the sentinel
            F3InvalidParam();
        return r1 + 0x10;                              // the value slot
    }
}

