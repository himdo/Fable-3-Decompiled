// Fable 3 -- SubNode red-black tree implementation (engine/subnode.cpp).
//
// Re-implements the SubNode tree family's single-node erase (sub_625860)
// and the range erase built on top of it (sub_626770), plus the rotation,
// leftmost/rightmost, in-order iterator-advance, and subtree-free helpers
// they call, and the family's insert cluster (SubNodeInsertHinted /
// SubNodeInsertKeyValue / SubNodeInsertNode / SubNodeIterPrev /
// SubNodeIterEqual plus the payload-vector copy helpers SubNodeVectorCopy /
// SubNodeVectorReserve).  Every function carries its original IDA address
// range and a `[NOT byte-identical]` note (each has E8 relative calls
// and/or high-VA references, so a naked-asm byte match is not possible).
//
// SubNode node layout (12-byte RB header + payload + color/flag):
//   +0x00  left   (void*)   (also the reverse in-order list link)
//   +0x04  parent (void*)
//   +0x08  right  (void*)   (the child list)
//   +0x0C  key (payload word)
//   +0x10  object (void*)   (always heap-allocated; LHFree'd on destroy)
//   +0x14  payload word
//   +0x18  payload word
//   +0x1C  entry array end (void*)  (heap; LHFree'd on destroy when non-null)
//   +0x20  entry array start (void*)
//   +0x24  payload word
//   +0x28  color (BYTE: 0 = red, 1 = black)
//   +0x29  sentinel flag (BYTE: non-zero marks the head/sentinel node)
//
// SubNode tree object (32 bytes):
//   +0x00  head     (a heap-allocated node, carried into the out-iterator)
//   +0x18  sentinel (the RB head node: left = leftmost, parent = root,
//                    right = rightmost, flag byte +0x29 set)
//   +0x1C  count    (node count, unsigned)

#include <new>
#include <stdexcept>

#include "subnode.h"
#include "common/common.h"   // LHAlloc, LHFree
#include "xlip.h"            // F3InvalidParam

// The original's invalid-iterator guard throws a std::out_of_range
// ("invalid map/set<T> iterator") after routing the exception through the
// CRT's source-string builder and the global STL report handler
// (dword_1DDCFC8).  That path is only reached on a sentinel node, which the
// game never passes here, so a plain std::out_of_range throw is
// functionally equivalent for the reachable code path.
static __declspec(noreturn) void SubNodeThrowOutOfRange(void)
{
    throw std::out_of_range("invalid map/set<T> iterator");
}

// ============================================================
//  SubNodeLeftmost  (0x61E870 - 0x61E88B)  -- leftmost node of the subtree
//  rooted at `node`
//  [NOT byte-identical] placement-dependent (the relative self-branch; no
//  other references, but the loop is not a single jump).
//
//  void *SubNodeLeftmost(void *node)   -- cdecl, one arg, returns the node
//
//  Walks the left child (+0x00) links, stopping at the last non-sentinel
//  node (the sentinel has its flag byte at +0x29 set).
// ============================================================
static void *SubNodeLeftmost(void *node)
{
    char *cur = (char *)node;
    for (;;)
    {
        char *left = (char *)*(void **)cur;
        if (*(BYTE *)(left + 0x29) != 0)      // the sentinel
            break;
        cur = left;
    }
    return cur;
}

// ============================================================
//  SubNodeRightmost  (0x61E850 - 0x61E86C)  -- rightmost node of the
//  subtree rooted at `node`
//  [NOT byte-identical] placement-dependent (the relative self-branch).
//
//  void *SubNodeRightmost(void *node)   -- cdecl, one arg
//
//  Walks the right child (+0x08) links, stopping at the last non-sentinel
//  node.
// ============================================================
static void *SubNodeRightmost(void *node)
{
    char *cur = (char *)node;
    for (;;)
    {
        char *right = (char *)*(void **)(cur + 8);
        if (*(BYTE *)(right + 0x29) != 0)      // the sentinel
            break;
        cur = right;
    }
    return cur;
}

// ============================================================
//  SubNodeIterNext  (0x61EBC0 - 0x61EC23)  -- advance a red-black tree
//  in-order iterator to its successor (in place)
//  [NOT byte-identical] placement-dependent (the __invalid_parameter_noinfo
//  IAT-slot calls).
//
//  void SubNodeIterNext(void *iter)   -- thiscall, plain retn
//
//  `iter` is an adjacent {tag, node} pair (the original passes the address
//  of the caller's two stack slots).  tag (iter+0) must be non-zero; node
//  (iter+4) must not be the sentinel.  When node has a real right child the
//  successor is the leftmost node of that right subtree; otherwise it walks
//  the parent chain (+0x04) up until the first ancestor that is not a right
//  child (or the sentinel).
// ============================================================
void SubNodeIterNext(void *iter)
{
    if (*(void **)iter == 0)
        F3InvalidParam();
    char *np = (char *)iter + 4;                 // &node
    void *node = *(void **)np;
    if (*(BYTE *)((char *)node + 0x29) != 0) {   // node is the sentinel
        F3InvalidParam();
        return;                                   // original: jmp (no return)
    }

    void *right = *(void **)((char *)node + 8);
    if (*(BYTE *)((char *)right + 0x29) == 0) {  // a real right child
        *(void **)np = SubNodeLeftmost(right);   // successor = leftmost(right)
    } else {                                     // the sentinel right child
        void *anc = *(void **)((char *)node + 4);
        for (;;) {
            if (*(BYTE *)((char *)anc + 0x29) != 0)
                break;                            // ancestor is the sentinel
            if (*(void **)np != *(void **)((char *)anc + 8))
                break;                            // node is not the right child
            *(void **)np = anc;
            anc = *(void **)((char *)anc + 4);
        }
        *(void **)np = anc;
    }
}

// ============================================================
//  SubNodeRotateLeft  (0x6208C0 - 0x62090E)  -- red-black tree rotate-left
//  [NOT byte-identical] placement-dependent (refs the tree's sentinel at
//  obj+0x18 for the root update).
//
//  void SubNodeRotateLeft(void *obj, void *x)   -- thiscall + retn 4
//
//  Standard MSVC _Rb_tree rotate-left of node `x` (y = x->right): y takes
//  x's place, x becomes y's left child.
// ============================================================
static void SubNodeRotateLeft(void *obj, void *x)
{
    char *X  = (char *)x;
    char *Y  = (char *)*(void **)(X + 8);        // y = x->right
    char *Yl = (char *)*(void **)Y;              // y->left

    *(void **)(X + 8) = Yl;                      // x->right = y->left
    if (*(BYTE *)(Yl + 0x29) == 0)
        *(void **)(Yl + 4) = X;                  // y->left->parent = x

    char *xp = (char *)*(void **)(X + 4);        // x->parent
    *(void **)(Y + 4) = xp;                      // y->parent = x->parent

    char *sent = (char *)*(void **)((char *)obj + 0x18);
    if (X == *(void **)(sent + 4)) {             // x was the root
        *(void **)(sent + 4) = Y;                // root = y
        *(void **)Y = X;                         // y->left = x
        *(void **)(X + 4) = Y;                   // x->parent = y
    } else if (X == *(void **)xp) {              // x was the left child
        *(void **)xp = Y;                        // parent->left = y
        *(void **)Y = X;                         // y->left = x
        *(void **)(X + 4) = Y;                   // x->parent = y
    } else {                                     // x was the right child
        *(void **)(xp + 8) = Y;                  // parent->right = y
        *(void **)Y = X;                         // y->left = x
        *(void **)(X + 4) = Y;                   // x->parent = y
    }
}

// ============================================================
//  SubNodeRotateRight  (0x61E8B0 - 0x61E902)  -- red-black tree
//  rotate-right
//  [NOT byte-identical] placement-dependent (refs the tree's sentinel at
//  obj+0x18 for the root update).
//
//  void SubNodeRotateRight(void *obj, void *x)   -- thiscall + retn 4
//
//  Mirror of SubNodeRotateLeft (y = x->left).
// ============================================================
static void SubNodeRotateRight(void *obj, void *x)
{
    char *X  = (char *)x;
    char *Y  = (char *)*(void **)X;              // y = x->left
    char *Yr = (char *)*(void **)(Y + 8);        // y->right

    *(void **)X = Yr;                            // x->left = y->right
    if (*(BYTE *)(Yr + 0x29) == 0)
        *(void **)(Yr + 4) = X;                  // y->right->parent = x

    char *xp = (char *)*(void **)(X + 4);        // x->parent
    *(void **)(Y + 4) = xp;                      // y->parent = x->parent

    char *sent = (char *)*(void **)((char *)obj + 0x18);
    if (X == *(void **)(sent + 4)) {             // x was the root
        *(void **)(sent + 4) = Y;                // root = y
        *(void **)(Y + 8) = X;                   // y->right = x
        *(void **)(X + 4) = Y;                   // x->parent = y
    } else if (X == *(void **)(xp + 8)) {        // x was the right child
        *(void **)(xp + 8) = Y;                  // parent->right = y
        *(void **)(Y + 8) = X;                   // y->right = x
        *(void **)(X + 4) = Y;                   // x->parent = y
    } else {                                     // x was the left child
        *(void **)xp = Y;                        // parent->left = y
        *(void **)(Y + 8) = X;                   // y->right = x
        *(void **)(X + 4) = Y;                   // x->parent = y
    }
}

// ============================================================
//  SubNodeFreeSubtree  (0x625C40 - 0x625C99)  -- free every node of the
//  red-black subtree rooted at `node` (the shallow node destroy)
//  [NOT byte-identical] placement-dependent (the recursive call) and refs
//  the heap table at its original high VA (the node frees go through it,
//  i.e. LHFree).
//
//  void SubNodeFreeSubtree(void *obj, void *node)   -- thiscall + retn 4
//
//  Frees the subtree rooted at `node`: recurse into the node's right
//  subtree (+0x08), free the node's +0x1C entry array when non-null (with
//  no per-entry release -- the per-entry vtable release variant is
//  SubNodeTreeDtor 0x625BB0 in gamethread.cpp), zero +0x1C / +0x20 / +0x24,
//  free the +0x10 object and the node itself, then advance to the node's
//  left child (+0x00) and repeat.  Stops (without freeing) at the sentinel.
// ============================================================
void SubNodeFreeSubtree(void *obj, void *node)
{
    for (;;)
    {
        char *n = (char *)node;
        if (*(BYTE *)(n + 0x29) != 0)            // the sentinel
            break;
        SubNodeFreeSubtree(obj, *(void **)(n + 8));  // the right subtree
        void *arr = *(void **)(n + 0x1C);
        if (arr != 0)
            LHFree(arr);
        *(void **)(n + 0x1C) = 0;
        *(void **)(n + 0x20) = 0;
        *(void **)(n + 0x24) = 0;
        LHFree(*(void **)(n + 0x10));            // the node's object
        LHFree(node);                            // free this node
        node = *(void **)n;                      // advance to the left child
    }
}

// ============================================================
//  SubNodeEraseNode  (0x625860 - 0x625BA9)  -- erase one red-black tree node
//  [NOT byte-identical] placement-dependent (the relative calls to the
//  iterator-advance / leftmost / rightmost / rotate helpers and LHFree) and
//  refs the high-VA exception machinery (dword_1DDCFC8, the std::out_of_range
//  / logic_error vtables, sub_402F00 / sub_401BD0 / std::_Throw) -- the
//  invalid-iterator throw is simplified to a std::out_of_range.
//
//  void *SubNodeEraseNode(void *obj, void *out, void *tag, void *node)
//
//  Original: thiscall + `retn 0xC` (obj in ECX, the 8-byte {tag, node}
//  out-iterator scratch in EDX, the erase `tag`/`node` pair on the stack).
//  `node` must not be the sentinel (std::out_of_range otherwise).  It
//  advances the {tag, node} iterator to the in-order successor, unlinks the
//  node from the tree (relinking the successor into its place when it has
//  two children and swapping their colors), rebalances when the removed
//  node was black, destroys the node's payload (the +0x1C array, the +0x10
//  object) and frees the node, decrements the tree's count (+0x1C), and
//  writes {head, successor} to the out-iterator (returned).
// ============================================================
static void *SubNodeEraseNode(void *obj, void *out, void *tag, void *node)
{
    char *m    = (char *)obj;
    char *sent = (char *)*(void **)(m + 0x18);    // the sentinel head node

    if (*(BYTE *)((char *)node + 0x29) != 0)
        SubNodeThrowOutOfRange();                // throws; does not return

    char *N = (char *)node;                      // the original node

    // Advance the {tag, node} iterator to the in-order successor.  The
    // original keeps the pair on the caller's stack (arg_4 / arg_8, 4 bytes
    // apart) and advances arg_8 in place; here it is staged in an adjacent
    // 2-dword local so the successor lands in `node` (used for out[1]).
    {
        void *it[2];
        it[0] = tag;
        it[1] = node;
        SubNodeIterNext(it);
        node = it[1];                             // node <- successor
    }
    char *S = (char *)node;                       // the successor

    char *left  = (char *)*(void **)N;            // N->left
    char *right = (char *)*(void **)(N + 8);      // N->right
    char *P;                                      // the spliced-in node
    char *parent;                                 // P's parent

    if (*(BYTE *)(left + 0x29) != 0 ||
        *(BYTE *)(right + 0x29) != 0) {
        // ---- one child (or a leaf): splice the child into N's place ----
        P = (*(BYTE *)(left + 0x29) != 0) ? right : left;
        parent = (char *)*(void **)(N + 4);
        if (*(BYTE *)(P + 0x29) == 0)
            *(void **)(P + 4) = parent;           // child->parent = N->parent

        // relink P into N's position
        if (N == *(void **)(sent + 4))            // N was the root
            *(void **)(sent + 4) = P;
        else if (N == *(void **)parent)           // N was the left child
            *(void **)parent = P;
        else                                       // N was the right child
            *(void **)(parent + 8) = P;

        // update the sentinel's leftmost / rightmost pointers
        if (N == *(void **)sent) {
            if (*(BYTE *)(P + 0x29) != 0)
                *(void **)sent = parent;
            else
                *(void **)sent = SubNodeLeftmost(P);
        }
        if (N == *(void **)(sent + 8)) {
            if (*(BYTE *)(P + 0x29) != 0)
                *(void **)(sent + 8) = parent;
            else
                *(void **)(sent + 8) = SubNodeRightmost(P);
        }
    } else {
        // ---- both children: S (= the successor) takes N's position ----
        *(void **)(left + 4) = S;                 // (N->left)->parent = S
        *(void **)S = left;                       // S->left = N->left
        if (S != right) {
            char *sp = (char *)*(void **)(S + 4); // S->parent
            char *sr = (char *)*(void **)(S + 8); // S->right
            if (*(BYTE *)(sr + 0x29) == 0)
                *(void **)(sr + 4) = sp;          // (S->right)->parent
            *(void **)sp = sr;                    // (S->parent)->left = S->right
            *(void **)(S + 8) = right;            // S->right = N->right
            *(void **)(right + 4) = S;            // (N->right)->parent = S
            parent = sp;
        } else {                                  // S is directly N->right
            parent = S;
        }
        P = (char *)*(void **)(S + 8);            // the hole is filled by S->right

        // relink S (in N's spot) against N's parent
        {
            char *Np = (char *)*(void **)(N + 4); // N->parent
            if (N == *(void **)(sent + 4))        // N was the root
                *(void **)(sent + 4) = S;
            else if (N == *(void **)Np)           // N was the left child
                *(void **)Np = S;
            else                                  // N was the right child
                *(void **)(Np + 8) = S;
            *(void **)(S + 4) = Np;               // S->parent = N->parent
        }

        // S takes N's color (N is freed below)
        {
            unsigned char c  = *(BYTE *)(N + 0x28);
            unsigned char cs = *(BYTE *)(S + 0x28);
            *(BYTE *)(N + 0x28) = cs;
            *(BYTE *)(S + 0x28) = c;
        }
    }

    // ---- red-black rebalance (the classic MSVC _Rb_tree_rebalance_after) ----
    // `P` is the node spliced into the hole, `parent` its parent.  Only when
    // the removed node was black (color 1; in the two-children case N now
    // holds S's original color).  The sentinel's children count as black and
    // a sentinel sibling is never recolored.
    if (*(BYTE *)(N + 0x28) == 1)
    {
        for (;;) {
            if (P == *(void **)(sent + 4))         // P is the root
                break;
            if (*(BYTE *)(P + 0x28) != 1)          // P is red
                break;

            char *W = (char *)*(void **)parent;    // the sibling starts as
                                                   // parent->left
            if (P == W) {                          // P is the left child
                W = (char *)*(void **)(parent + 8);
                if (*(BYTE *)(W + 0x28) == 0) {    // sibling red
                    *(BYTE *)(W + 0x28) = 1;
                    *(BYTE *)(parent + 0x28) = 0;
                    SubNodeRotateLeft(obj, parent);
                    W = (char *)*(void **)(parent + 8);
                }
                if (*(BYTE *)(W + 0x29) == 0) {    // sibling a real node
                    char *wl = (char *)*(void **)W;
                    char *wr = (char *)*(void **)(W + 8);
                    if (*(BYTE *)(wl + 0x28) == 1) {
                        if (*(BYTE *)(wr + 0x28) == 1)
                            goto recolor_w_red;   // both children black
                        goto case3_left;          // sibling's right is red
                    } else {
                        if (*(BYTE *)(wr + 0x28) == 1)
                            goto case2_left;      // sibling's right black
                        goto case3_left;          // sibling's right red
                    }
                }
            } else {                               // P is the right child
                if (*(BYTE *)(W + 0x28) == 0) {    // sibling red
                    *(BYTE *)(W + 0x28) = 1;
                    *(BYTE *)(parent + 0x28) = 0;
                    SubNodeRotateRight(obj, parent);
                    W = (char *)*(void **)parent;
                }
                if (*(BYTE *)(W + 0x29) == 0) {    // sibling a real node
                    char *wl = (char *)*(void **)W;
                    char *wr = (char *)*(void **)(W + 8);
                    if (*(BYTE *)(wr + 0x28) == 0)
                        goto case3_right;         // sibling's right is red
                    if (*(BYTE *)(wl + 0x28) == 0)
                        goto case3_right;         // sibling's left is red
                    goto recolor_w_red;           // both children black
                }
            }

recolor_w_red:
            if (*(BYTE *)(W + 0x29) == 0)
                *(BYTE *)(W + 0x28) = 0;          // sibling = red (only a
                                                   // real sibling is recolored)
            P = parent;                           // climb to the parent
            parent = (char *)*(void **)(parent + 4);
            continue;

case2_left:
            *(BYTE *)((char *)*(void **)W + 0x28) = 1;   // sibling's left = black
            *(BYTE *)(W + 0x28) = 0;                     // sibling = red
            SubNodeRotateRight(obj, W);
            W = (char *)*(void **)(parent + 8);
case3_left:
            *(BYTE *)(W + 0x28) = *(BYTE *)(parent + 0x28);
            *(BYTE *)(parent + 0x28) = 1;
            *(BYTE *)((char *)*(void **)(W + 8) + 0x28) = 1;   // sibling's right = black
            SubNodeRotateLeft(obj, parent);
            break;

case3_right:
            if (*(BYTE *)((char *)*(void **)W + 0x28) == 0)
                goto case3_right2;              // sibling's left red
            *(BYTE *)((char *)*(void **)(W + 8) + 0x28) = 1;  // sibling's right = black
            *(BYTE *)(W + 0x28) = 0;                     // sibling = red
            SubNodeRotateLeft(obj, W);
            W = (char *)*(void **)parent;
case3_right2:
            *(BYTE *)(W + 0x28) = *(BYTE *)(parent + 0x28);
            *(BYTE *)(parent + 0x28) = 1;
            *(BYTE *)((char *)*(void **)W + 0x28) = 1;   // sibling's left = black
            SubNodeRotateRight(obj, parent);
            break;
        }
        *(BYTE *)(P + 0x28) = 1;                 // mark the node black
    }

    // ---- destroy N's payload and the node ----
    {
        void *arr = *(void **)(N + 0x1C);
        if (arr != 0)
            LHFree(arr);
        *(void **)(N + 0x1C) = 0;
        *(void **)(N + 0x20) = 0;
        *(void **)(N + 0x24) = 0;
        LHFree(*(void **)(N + 0x10));            // the node's object
    }
    LHFree(N);                                   // free the erased node
    {
        unsigned int count = *(DWORD *)(m + 0x1C);
        if (count > 0)
            *(DWORD *)(m + 0x1C) = count - 1;
    }
    *(void **)((char *)out + 4) = node;          // out[1] = successor
    *(void **)(out) = *(void **)(m);             // out[0] = head
    return out;
}

// ============================================================
//  SubNodeEraseRange  (0x626770 - 0x626853)  -- the target: erase the
//  SubNode tree's in-order node range [start, end]
//  [NOT byte-identical] placement-dependent (the relative calls to the
//  subtree-free / iterator-advance / node-erase helpers and the
//  __invalid_parameter_noinfo IAT slot).
//
//  void *SubNodeEraseRange(void *obj, void *out, void *bound0, void *start,
//                          void *bound1, void *end)
//
//  Original: thiscall + `retn 0x14` (obj in ECX, five stack args).  The
//  bounds must match the tree's head (obj+0x00): `bound0`/`bound1` are each
//  non-null and == the head, `start` (== bound0 in the fast path) is the
//  sentinel's leftmost node, and `end` (== the sentinel) is the erase limit.
//
//  Fast path (start == leftmost && end == sentinel): free the whole tree
//  from the root, reset the sentinel to an empty self-referencing node,
//  clear the count, and write {head, sentinel} to the out-iterator.
//
//  Otherwise (the generic path): loop -- check the iterator tags match,
//  advance the {bound0, node} iterator to its successor and erase the
//  (previous) node -- until the running node reaches `end`, then write
//  {head, node} to the out-iterator.  Returns the out-iterator (the caller
//  discards the pointer).
// ============================================================
void *SubNodeEraseRange(void *obj, void *out, void *bound0, void *start,
                        void *bound1, void *end)
{
    char *m        = (char *)obj;
    char *sent     = (char *)*(void **)(m + 0x18);  // the sentinel head node
    void *head     = *(void **)(m);                  // obj+0x00
    void *leftmost = *(void **)(sent);               // sentinel->left
    char *v14[2];                                     // 8-byte out-iterator scratch

    // bound0 must be non-null and == the head
    if (bound0 == 0 || bound0 != head)
        F3InvalidParam();
    if (start != leftmost)
        goto generic;
    // bound1 must be non-null and == the head
    if (bound1 == 0 || bound1 != head)
        F3InvalidParam();
    if (end != sent)
        goto generic;

    // ---- fast path: clear the whole tree, return {head, sentinel} ----
    SubNodeFreeSubtree(obj, *(void **)(sent + 4));   // free the root subtree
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
            SubNodeIterNext(it);
            start = it[1];
        }
        SubNodeEraseNode(obj, v14, bound0, oldStart);  // erase the old node
    }
    *(void **)out = head;                              // out[0] = head
    *(void **)((char *)out + 4) = start;               // out[1] = node
    return out;
}

// ============================================================
//  InitSubNodeTree  (0x7281F0 - 0x728264)  -- the SubNode tree object init
//  [NOT byte-identical] placement-dependent (the E8 calls to LHAlloc).
//
//  void *InitSubNodeTree(void *obj)   -- thiscall + retn 8 in the original
//  (obj in ECX, two stack args unused), declared object-first here.
//
//  Initializes the 32-byte SubNode tree object in place: +0x00 = the
//  4-byte self-referencing head node (the block stores the tree object
//  pointer; NULL when the allocation fails), +0x18 = the freshly allocated
//  44-byte sentinel node (left / parent / right = the block itself -- the
//  RB head self-loop -- color +0x28 = black, sentinel flag +0x29 = 1, the
//  three self-reference dwords self-pointing at the block), +0x1C = the
//  node count (0).  The payload words (+0x0C..+0x27) are left untouched,
//  exactly as the original does.  The original's OOM path is a wild write
//  (it stores through a NULL sentinel unconditionally), so the OOM stand-in
//  stores NULL / leaves the count zeroed instead of trapping.
// ============================================================
void *InitSubNodeTree(void *obj)
{
    // +0x00: the 4-byte self-referencing head node.
    DWORD *head = (DWORD *)LHAlloc(4);
    if (head != 0)
        head[0] = (DWORD)obj;
    *(DWORD *)obj = (DWORD)head;

    // +0x18: the 44-byte sentinel node, +0x1C: the node count (0).
    DWORD *sent = (DWORD *)LHAlloc(44);
    *(DWORD *)((char *)obj + 0x18) = (DWORD)sent;
    *(DWORD *)((char *)obj + 0x1C) = 0;
    if (sent != 0)
    {
        sent[0] = 0;
        sent[1] = 0;
        sent[2] = 0;
        *(BYTE *)((char *)sent + 0x29) = 0;
        *(BYTE *)((char *)sent + 0x28) = 1;       // color = black
        *(BYTE *)((char *)sent + 0x29) = 1;       // sentinel flag = set
        sent[0] = (DWORD)sent;
        sent[1] = (DWORD)sent;
        sent[2] = (DWORD)sent;
    }
    return obj;
}

// ============================================================
//  The SubNode insert family (sub_72C940 / sub_72D190 / sub_72D520 /
//  sub_7224F0 / sub_61E720 / sub_72A780 / sub_448670) -- the third
//  compilation of the MSVC _Rb_tree insert / iterate primitives, the twins
//  of the engine/namemap.cpp name-map cluster (NameMapInsertNode /
//  NameMapInsertKeyValue / NameMapInsertHinted / NameMapIterPrev /
//  NameMapIterEqual) and the gamemain_gui.cpp cursor-tree cluster
//  (CursorTreeInsertNode / CursorTreeInsertKeyValue /
//  CursorTreeInsertHinted / CursorTreeIterPrev / CursorTreeIterEqual)
//  over the 44-byte SubNode node.  The SubNode value is the {key dword,
//  payload vector block} pair -- the payload block is {+0x00 the
//  self-referencing 4-byte block, +0x0C the array start, +0x10 the array
//  end}, copied into the node's own +0x10..+0x27 payload vector by
//  SubNodeVectorCopy.  Every function carries its original IDA address and
//  a `[NOT byte-identical]` note (the E8 relative calls + the
//  __security_cookie prologue rule out a naked-asm match).
// ============================================================

// ============================================================
//  SubNodeVectorReserve  (sub_448670, 0x448670 - 0x4486BF)  -- the
//  payload-vector reserve
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  AudioBankVecAlloc-style LHAlloc + the length_error throw).
//
//  int SubNodeVectorReserve(void *v, unsigned int n)
//  -- thiscall + `retn 4` in the original (the vector block in ECX, the
//  count on the stack), declared object-first.
//
//  Zeroes the block's +0x0C / +0x10 / +0x14 slots (start / end / capacity
//  end); a zero count reserves nothing and returns 0.  Otherwise a count
//  over 0x3FFFFFFF throws std::length_error("vector<T> too long") (the
//  original's sub_448710) and the 4*n-byte allocation goes through the
//  AudioBankVecAlloc (0x4330B0) overflow check (std::bad_alloc when
//  0xFFFFFFFF / n < 4); the fresh buffer lands in all three slots
//  (start = end = the buffer, capacity end = buffer + 4*n) and 1 is
//  returned.
// ============================================================
int SubNodeVectorReserve(char *v, unsigned int n)   // non-static: shared with the BankFileSystemClone leaf family (gamemain_filesys.cpp)
{
    *(DWORD *)(v + 0x0C) = 0;
    *(DWORD *)(v + 0x10) = 0;
    *(DWORD *)(v + 0x14) = 0;
    if (n == 0)
        return 0;
    if (n > 0x3FFFFFFFu)
        throw std::length_error("vector<T> too long");
    if (0xFFFFFFFFu / n < 4u)
        throw std::bad_alloc();                    // the original throws stdext::bad_alloc
    void *p = LHAlloc(4u * n);
    *(DWORD *)(v + 0x0C) = (DWORD)p;
    *(DWORD *)(v + 0x10) = (DWORD)p;
    *(DWORD *)(v + 0x14) = (DWORD)((char *)p + 4u * n);
    return 1;
}

// ============================================================
//  SubNodeVectorCopy  (sub_72A780, 0x72A780 - 0x72A7FD)  -- the
//  payload-vector block copy
//  [NOT byte-identical] placement-dependent (the E8 calls to LHAlloc /
//  SubNodeVectorReserve / _memmove_s + the __invalid_parameter_noinfo
//  guards).
//
//  void *SubNodeVectorCopy(void *dest, void *src)
//  -- thiscall + `retn 4` in the original (the destination vector block
//  in ECX, the source block on the stack), declared object-first.
//
//  Links a fresh self-referencing 4-byte block into the destination's
//  +0x00 slot (the block's +0x00 word points back at the destination),
//  then -- when the source's [+0x0C, +0x10) span holds a non-zero number
//  of 4-byte elements -- reserves that many slots in the destination
//  (SubNodeVectorReserve; the source span is validated twice against
//  itself, the original's duplicated __invalid_parameter_noinfo guards)
//  and memmove_s-copies the source array into it, writing the new end
//  into the destination's +0x10 slot.  Returns the destination.
// ============================================================
void *SubNodeVectorCopy(void *dest, void *src)   // non-static: shared with the BankFileSystemClone leaf family (gamemain_filesys.cpp)
{
    char *d = (char *)dest;
    char *s = (char *)src;

    void *block = LHAlloc(4);
    if (block != 0)
        *(void **)block = d;                       // the block points back at the destination
    *(void **)d = block;

    unsigned int n = (*(DWORD *)(s + 0x10) - *(DWORD *)(s + 0x0C)) >> 2;
    if (SubNodeVectorReserve(d, n))
    {
        if (*(DWORD *)(s + 0x0C) > *(DWORD *)(s + 0x10))
            F3InvalidParam();                      // the source start / end guards
        if (*(DWORD *)(s + 0x0C) > *(DWORD *)(s + 0x10))
            F3InvalidParam();                      // (the original repeats the guard)
        char *dst = *(char **)(d + 0x0C);
        char *end = dst + 4 * (int)n;
        if (n != 0)
            memmove_s(dst, 4u * n, *(char **)(s + 0x0C), 4u * n);
        *(DWORD *)(d + 0x10) = (DWORD)end;
    }
    return d;
}

// ============================================================
//  SubNodeInsertNode  (sub_72C940, 0x72C940 - 0x72CB9F)  -- the SubNode
//  tree node insert + red-black rebalance
//  [NOT byte-identical] placement-dependent (the E8 calls to LHAlloc /
//  SubNodeVectorCopy / SubNodeRotateLeft / SubNodeRotateRight + the
//  __security_cookie prologue; the original also inlines the right-side
//  grandparent rotation while calling the rotate helper for the left
//  side, and builds the length_error through the CRT source-string
//  builder + the global STL report handler and std::_Throw).
//
//  void *SubNodeInsertNode(void *obj, void *out, int leftHint,
//                          void *parent, void *value)
//  -- thiscall + `retn 0x10` in the original (the tree object in ECX,
//  four stack args), declared object-first per the project convention.
//
//  The NameMapInsertNode (0x5AB750) twin over the SubNode node.  Refuses
//  the insert with std::length_error("map/set<T> too long") when the
//  count reaches 0x9249248 (this instantiation's own bound -- the
//  name-map / cursor twins use 0x7FFFFFE).  Otherwise: allocate the
//  44-byte node through LHAlloc, fill it red with the sentinel as both
//  the left and right child and `parent` as its parent, copy the {key,
//  payload vector} value (the payload block into the node's own +0x10
//  vector via SubNodeVectorCopy), bump the count, then link it -- as the
//  root / leftmost / rightmost when `parent` is the sentinel, else as
//  `parent`'s left child when `leftHint` is nonzero or right child
//  otherwise (keeping the sentinel's leftmost / rightmost words in
//  sync).  Then the MSVC insert fixup: while the current node's parent
//  is red, an all-red uncle case recolors (this instantiation's variant
//  recolors the parent black too -- the name-map / cursor twins leave it
//  red) and climbs to the grandparent, otherwise the near nephew is
//  rotated into line and the grandparent rotated, and finally the root
//  (the sentinel's parent) is recolored black.  Writes the {head, node}
//  iterator into `out` and returns it.
// ============================================================
static void *SubNodeInsertNode(void *obj, void *out, int leftHint,
                               void *parent, void *value)
{
    char *m    = (char *)obj;
    char *sent = *(char **)(m + 0x18);
    char *par  = (char *)parent;

    if (*(DWORD *)(m + 0x1C) >= 0x9249248u)
        throw std::length_error("map/set<T> too long");

    char *node = (char *)LHAlloc(44);
    if (node != 0)
    {
        *(void **)node          = sent;                       // left
        *(void **)(node + 4)    = par;                        // parent
        *(void **)(node + 8)    = sent;                       // right
        *(DWORD *)(node + 0xC)  = *(DWORD *)value;            // key
        SubNodeVectorCopy(node + 0x10, (char *)value + 4);    // the payload vector
        *(BYTE *)(node + 0x28)  = 0;                          // red
        *(BYTE *)(node + 0x29)  = 0;                          // a real node
    }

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
    while (*(BYTE *)(*(char **)(X + 4) + 0x28) == 0)    // the parent is red
    {
        char *p  = *(char **)(X + 4);                   // the parent
        char *gp = *(char **)(p + 4);                   // the grandparent
        int isLeft = (*(void **)gp == p) ? 1 : 0;
        char *uncle = isLeft ? *(char **)(gp + 8) : *(char **)gp;

        if (*(BYTE *)(uncle + 0x28) == 0)               // the uncle is red
        {
            *(BYTE *)(p     + 0x28) = 1;                // the parent black
            *(BYTE *)(uncle + 0x28) = 1;                // the uncle black
            *(BYTE *)(gp    + 0x28) = 0;                // the grandparent red
            X = gp;                                     // climb and repeat
            continue;
        }
        if (isLeft)
        {
            if (X == *(void **)(p + 8))                 // an inner nephew
            {
                X = p;
                SubNodeRotateLeft(obj, X);
            }
            p  = *(char **)(X + 4);
            gp = *(char **)(p + 4);
            *(BYTE *)(p  + 0x28) = 1;                   // the parent black
            *(BYTE *)(gp + 0x28) = 0;                   // the grandparent red
            SubNodeRotateRight(obj, gp);
        }
        else
        {
            if (X == *(void **)p)                       // an inner nephew
            {
                X = p;
                SubNodeRotateRight(obj, X);
            }
            p  = *(char **)(X + 4);
            gp = *(char **)(p + 4);
            *(BYTE *)(p  + 0x28) = 1;
            *(BYTE *)(gp + 0x28) = 0;
            SubNodeRotateLeft(obj, gp);
        }
    }
    *(BYTE *)(*(char **)(*(char **)(m + 0x18) + 4) + 0x28) = 1;   // the root is black

    *(void **)((char *)out + 4) = node;
    *(void **)(out) = *(void **)m;
    return out;
}

// ============================================================
//  SubNodeIterPrev  (sub_7224F0, 0x7224F0 - 0x722579)  -- the MSVC debug
//  _Rb_tree in-order predecessor for a `{tag, node}` iterator
//  [NOT byte-identical] placement-dependent (the E8 call to
//  __invalid_parameter_noinfo).
//
//  void SubNodeIterPrev(void *iter)  -- thiscall + retn in the original
//  (the iterator pair in ECX).
//
//  The NameMapIterPrev (0x5AC7C0) / CursorTreeIterPrev (0x724290) twin
//  over the SubNode node (the sentinel flag at +0x29): the rightmost node
//  of the node's left subtree when that subtree exists, otherwise the
//  ancestor chain top for which the node sits in a left subtree (climbing
//  while the current node is its parent's left child); decrementing the
//  sentinel (the end iterator) yields the tree's rightmost node.
//  F3InvalidParam fires on a null tag, on a sentinel result of the
//  sentinel-decrement path, and on a sentinel in the climb result.
// ============================================================
static void SubNodeIterPrev(void *iter)
{
    char *it = (char *)iter;
    if (*(void **)it == 0)
        F3InvalidParam();
    char *node = *(char **)(it + 4);

    if (*(BYTE *)(node + 0x29) != 0)              // the sentinel: --end()
    {
        node = *(char **)(node + 8);              // the rightmost
        *(void **)(it + 4) = node;
        if (*(BYTE *)(node + 0x29) != 0)
            F3InvalidParam();
        return;
    }

    char *left = *(char **)node;
    if (*(BYTE *)(left + 0x29) != 0)              // no left subtree: climb
    {
        char *anc = *(char **)(node + 4);
        for (; *(BYTE *)(anc + 0x29) == 0; anc = *(char **)(anc + 4))
        {
            if (*(char **)(it + 4) != *(char **)anc)   // not the left child
                break;
            *(void **)(it + 4) = anc;
        }
        if (*(BYTE *)(*(char **)(it + 4) + 0x29) != 0)
            F3InvalidParam();
        *(void **)(it + 4) = anc;
        return;
    }

    // A real left subtree: the rightmost node of it.
    char *cur = left;
    for (;;)
    {
        char *right = *(char **)(cur + 8);
        if (*(BYTE *)(right + 0x29) != 0)             // the rightmost
            break;
        cur = right;
    }
    *(void **)(it + 4) = cur;
}

// ============================================================
//  SubNodeIterEqual  (sub_61E720, 0x61E720 - 0x61E749)  -- the SubNode
//  iterator comparison
//  [NOT byte-identical] placement-dependent (the E8 call to
//  __invalid_parameter_noinfo).
//
//  int SubNodeIterEqual(void *a, void *b)  -- thiscall + `retn 4` in the
//  original (iterator `a` in ECX, iterator `b` on the stack).
//
//  The NameMapIterEqual (0x5AAD40) / CursorTreeIterEqual (0x7223C0)
//  twin: both tags must be non-null and equal (F3InvalidParam otherwise);
//  the result is whether the two node words match.
// ============================================================
static int SubNodeIterEqual(void *a, void *b)
{
    if (*(void **)a == 0 || *(void **)a != *(void **)b)
        F3InvalidParam();
    return *(void **)((char *)a + 4) == *(void **)((char *)b + 4) ? 1 : 0;
}

// ============================================================
//  SubNodeInsertKeyValue  (sub_72D190, 0x72D190 - 0x72D268)  -- the
//  SubNode tree full find-or-insert (the MSVC debug lower-bound descent)
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  SubNodeInsertNode / SubNodeIterPrev + the __security_cookie prologue).
//
//  void *SubNodeInsertKeyValue(void *obj, void *out, void *value)
//  -- thiscall + `retn 8` in the original (the tree object in ECX, the
//  out pair and the value on the stack), declared object-first.
//
//  The NameMapInsertKeyValue (0x5AB4F0) twin.  `out` is the 12-byte
//  {iterator, inserted} pair.  Descends from the root while the current
//  node is real, tracking the last real node (the insert parent) and the
//  side the key belongs on (left while key < node->key); an empty tree
//  leaves the sentinel as the parent.  When the key sorts left of the
//  parent and the parent is the tree's leftmost, the new node is linked
//  as the parent's left child; otherwise the iterator steps back to the
//  parent's predecessor (SubNodeIterPrev) and, when that predecessor's
//  key is already >= the key, the insert is refused (inserted = 0, the
//  iterator on the predecessor).  A key sorting right of the parent is
//  refused when the parent's key is already >= the key, else linked as
//  the parent's right child.  Every accepted insert goes through
//  SubNodeInsertNode (inserted = 1).
// ============================================================
static void *SubNodeInsertKeyValue(void *obj, void *out, void *value)
{
    char *m    = (char *)obj;
    char *sent = *(char **)(m + 0x18);
    DWORD *op  = (DWORD *)out;
    void *head = *(void **)m;
    unsigned int key = *(unsigned int *)value;

    char *hint = *(char **)(sent + 4);                  // the root
    int leftHint = 1;
    if (*(BYTE *)(hint + 0x29) == 0)                    // a non-empty tree
    {
        char *cur = hint;
        for (;;)
        {
            hint = cur;
            leftHint = (key < *(unsigned int *)(cur + 0x0C)) ? 1 : 0;
            cur = *(char **)(leftHint ? cur : cur + 8);
            if (*(BYTE *)(cur + 0x29) != 0)             // the sentinel: done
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
            void *pair[2];
            void *r = SubNodeInsertNode(obj, pair, 1, hint, value);
            op[0] = *(DWORD *)r;
            op[4] = *(DWORD *)((char *)r + 4);
            op[8] = 1;
            return out;
        }
        SubNodeIterPrev(it);                            // step back to the predecessor
        if (*(unsigned int *)((char *)it[1] + 0x0C) >= key)
        {
            op[0] = (DWORD)head;
            op[4] = (DWORD)it[1];
            op[8] = 0;
            return out;
        }
        {
            void *pair[2];
            void *r = SubNodeInsertNode(obj, pair, leftHint, hint, value);
            op[0] = *(DWORD *)r;
            op[4] = *(DWORD *)((char *)r + 4);
            op[8] = 1;
            return out;
        }
    }

    if (*(unsigned int *)(hint + 0x0C) >= key)          // the parent already covers the key
    {
        op[0] = (DWORD)head;
        op[4] = (DWORD)hint;
        op[8] = 0;
        return out;
    }
    {
        void *pair[2];
        void *r = SubNodeInsertNode(obj, pair, 0, hint, value);
        op[0] = *(DWORD *)r;
        op[4] = *(DWORD *)((char *)r + 4);
        op[8] = 1;
        return out;
    }
}

// ============================================================
//  SubNodeInsertHinted  (sub_72D520, 0x72D520 - 0x72D6B5)  -- the SubNode
//  hinted find-or-insert (the target of this task)
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  SubNodeInsertNode / SubNodeInsertKeyValue / SubNodeIterPrev /
//  SubNodeIterNext / SubNodeIterEqual + the __security_cookie prologue).
//
//  void *SubNodeInsertHinted(void *obj, void *out, void *tag,
//                            void *node, void *value)
//  -- thiscall + `retn 0x10` in the original (the tree object in ECX,
//  four stack args), declared object-first.  Inserts the {key, payload
//  vector} `value` into the SubNode tree at the position hinted by the
//  `{tag, node}` iterator and writes the resulting `{head, node}`
//  iterator into `out` (returning it).
//
//  The NameMapInsertHinted (0x5AA950) / CursorTreeInsertHinted (0x72AD70)
//  twin over the SubNode node, with this instantiation's own link branches:
//  a hint whose key is larger steps back to its predecessor (the insert
//  parent is the *hint* when that predecessor has a real right child, else
//  the predecessor itself -- 0x72D5FA `cmp byte ptr [edx+29h],0` / 0x72D601
//  `jz`), and a hint whose key is smaller steps forward to the successor
//  (the insert parent is the *successor* when the hint node has a real right
//  child, else the hint node itself -- 0x72D66F `cmp byte ptr [edx+29h],0` /
//  0x72D674 `jnz`).  (An earlier reading had the two link choices of each
//  branch crossed; the byte-level decode of 0x72D5F7..0x72D619 and
//  0x72D668..0x72D680 is what this now matches.)
//
//  Fast paths that link the new node directly (all through
//  SubNodeInsertNode): an empty tree (the count at +0x1C is 0) links it
//  as the root; a leftmost hint whose key is smaller links it as the new
//  leftmost; an end hint whose key is larger than the tree's rightmost
//  links it as the new rightmost.  An interior hint steps its iterator
//  back (SubNodeIterPrev) when its key is larger -- linking at the
//  predecessor (or at the hint's left) -- and forward (SubNodeIterNext +
//  SubNodeIterEqual) when its key is smaller.  Everything else (an equal
//  key, a covered key, or the end / successor conditions) falls through
//  to the full find-or-insert SubNodeInsertKeyValue (the lower-bound
//  descent), whose pair result is copied into `out` with the inserted
//  flag dropped.  Every branch after the empty-tree fast path validates
//  the iterator tag against the tree head first (F3InvalidParam on a null
//  / foreign tag; the original validates twice more on the interior path).
// ============================================================
void *SubNodeInsertHinted(void *obj, void *out, void *tag,
                          void *node, void *value)
{
    char *m    = (char *)obj;
    char *sent = *(char **)(m + 0x18);
    DWORD *op  = (DWORD *)out;
    char *np   = (char *)node;
    void *head = *(void **)m;
    unsigned int key = *(unsigned int *)value;

    if (*(DWORD *)(m + 0x1C) == 0)                      // an empty tree
        return SubNodeInsertNode(obj, out, 1, sent, value);

    if (tag == 0 || tag != head)
        F3InvalidParam();

    if (np == *(char **)sent)                           // the hint is the leftmost
    {
        if (key >= *(unsigned int *)(np + 0x0C))
            goto full;                                  // the lower-bound path
        return SubNodeInsertNode(obj, out, 1, np, value);
    }

    if (tag == 0 || tag != head)                        // the re-validation
        F3InvalidParam();

    if (np == sent)                                     // the hint is the end
    {
        char *rightmost = *(char **)(sent + 8);
        if (*(unsigned int *)(rightmost + 0x0C) >= key)
            goto full;
        return SubNodeInsertNode(obj, out, 0, rightmost, value);
    }

    {
        unsigned int nodeKey = *(unsigned int *)(np + 0x0C);
        if (nodeKey > key)
        {
            void *it[2];
            char *pred;
            it[0] = tag;
            it[1] = np;
            SubNodeIterPrev(it);                        // step back
            pred = (char *)it[1];
            if (*(unsigned int *)(pred + 0x0C) >= key)  // the predecessor covers the key
                goto full;
            if (*(BYTE *)(*(char **)(pred + 8) + 0x29) != 0)   // pred->right is the sentinel
                return SubNodeInsertNode(obj, out, 0, pred, value);   // the pred's right child
            return SubNodeInsertNode(obj, out, 1, np, value);          // the hint's left child
        }
        if (nodeKey < key)
        {
            void *it[2];
            void *endIt[2];
            char *succ;
            it[0]    = tag;
            it[1]    = np;
            endIt[0] = head;
            endIt[1] = sent;
            SubNodeIterNext(it);                        // step forward
            succ = (char *)it[1];
            if (SubNodeIterEqual(it, endIt) == 0 &&     // not the end and
                key >= *(unsigned int *)(succ + 0x0C))  // the successor covers the key
                goto full;
            //  The link-at-a-node step (this instantiation's variant -- the
            //  hint node's right child decides, see the header comment).
            if (*(BYTE *)(*(char **)(np + 8) + 0x29) != 0)   // np->right is the sentinel
                return SubNodeInsertNode(obj, out, 0, np, value);   // the hint's right child
            return SubNodeInsertNode(obj, out, 1, succ, value);     // the successor's left child
        }
        // nodeKey == key: the lower-bound path.
    }

full:
    {
        void *pair[2];
        void *r = SubNodeInsertKeyValue(obj, pair, value);
        op[0] = *(DWORD *)r;
        op[4] = *(DWORD *)((char *)r + 4);
        return out;
    }
}

// ============================================================
//  The {key, empty payload block} pair SubNodeTreeFindOrInsert builds for a
//  missing key.  File-local: the payload block is the SubNodeVectorCopy
//  "payload block" shape ({+0x00 the self-referencing 4-byte block, +0x0C the
//  array start, +0x10 the array end, +0x14 the capacity end} -- see
//  SubNodeVectorCopy / SubNodeVectorReserve above); +0x04 / +0x08 are the
//  block's unused words (the original leaves them uninitialised stack).
// ============================================================
typedef struct SubNodePayloadBlock
{
    void   *block;         // +0x00 the self-referencing 4-byte block
    DWORD   pad0;          // +0x04 (unused)
    DWORD   pad1;          // +0x08 (unused)
    void   *start;         // +0x0C the array start
    void   *end;           // +0x10 the array end
    void   *capEnd;        // +0x14 the capacity end
} SubNodePayloadBlock;

typedef struct SubNodeValuePair
{
    DWORD              key;      // +0x00 the key
    SubNodePayloadBlock value;   // +0x04 the payload vector block
} SubNodeValuePair;

// ============================================================
//  SubNodeTreeFindOrInsert  (sub_72D7A0 - 0x72D8E9)  -- the SubNode tree
//  find-or-insert (the MSVC debug std::map<DWORD, payload-vector>::operator[]
//  over the +0x74 SubNode collection)
//  [NOT byte-identical] placement-dependent (the E8 calls to LHAlloc /
//  SubNodeVectorCopy / SubNodeInsertHinted / LHFree + the __security_cookie
//  prologue / epilogue).
//
//  void *SubNodeTreeFindOrInsert(void *obj, unsigned int key)
//  -- thiscall + `retn 4` in the original (the tree object in ECX, the key
//  pointer on the stack), declared object-first per the project convention.
//  Returns the node's +0x10 payload-vector block for `key`, inserting a
//  default-constructed (empty-payload) entry when the key is absent.
//
//  The NameMapTreeFindOrInsert (0x5AA1A0) twin over the 44-byte SubNode
//  node.  The hint descent is inlined here (the SubNodeInsertKeyValue
//  lower-bound twin): the root is the sentinel's +0x04 parent, every node
//  whose key is >= `key` becomes the hint on the way down (the descent takes
//  the node's +0x00 left child) and the walk stops on the sentinel flag
//  +0x29.  The hint and the descent cursor are two separate variables in the
//  original (EBP holds the hint, EAX the cursor) -- an exact-key hit therefore
//  leaves the hint on the matched node even though the cursor ran on past it
//  into the sentinel.  The head tag (+0x00) is null-guarded, and when the hint
//  is the sentinel or `key` sorts strictly below the hint's key (UNSIGNED --
//  the original's `cmp ecx, [ebp+0Ch] / jnb`) the entry is missing: the original default-constructs the value the MSVC
//  `_Value_traits` value-init does -- a 4-byte self-referencing temp block
//  (its content pointing back at the block) with a zeroed {start, end,
//  capacity end} span, copied through SubNodeVectorCopy into the value's own
//  payload block -- then inserts it through SubNodeInsertHinted (hinted by the
//  hint node) and adopts the returned {head, node} iterator.  (The temp block's span is empty, so
//  SubNodeVectorCopy only links the value block's own self-ref block and
//  zero-fills its span; the three post-insert destroys -- the value block's
//  array (always null here), the value block's self-ref block and the temp
//  block's self-ref block -- are replayed for allocation fidelity.)
//  Finally the head tag is dereferenced back to the tree object and the node
//  is rejected when it is the sentinel; the payload pointer (node + 0x10) is
//  returned.
//
//  Caller: SyncSubNodeCollection (0x720250, engine/gamemain_gui.cpp), which
//  appends the container node's +0x10 payload vector onto the returned block
//  through SubNodeVectorAppend (0x72A800).  The two other original callers
//  (sub_721320 / sub_721AD0) are [remaining stubs].
// ============================================================
void *SubNodeTreeFindOrInsert(void *obj, unsigned int key)
{
    char *m    = (char *)obj;
    char *sent = *(char **)(m + 0x18);
    char *head = *(char **)m;

    //  the inlined hint descent: the hint is the deepest node whose key is
    //  still >= `key` (the sentinel when the tree is empty); the descent
    //  cursor keeps running past the hint until it hits the sentinel.
    char *cur  = *(char **)(sent + 4);                   // the root (the cursor)
    char *hint = sent;
    while (*(BYTE *)(cur + 0x29) == 0)                   // a real node
    {
        if (*(DWORD *)(cur + 0x0C) >= key)
        {
            hint = cur;
            cur  = *(char **)cur;                        // go left
        }
        else
            cur = *(char **)(cur + 8);                   // go right
    }

    if (head == 0)
        F3InvalidParam();                                // the null head-tag guard

    char *node = hint;

    if (hint == sent || key < *(DWORD *)(hint + 0x0C))   // the entry is missing
    {
        SubNodePayloadBlock src;
        src.block  = 0;
        src.pad0   = 0;
        src.pad1   = 0;
        src.start  = 0;
        src.end    = 0;
        src.capEnd = 0;
        src.block  = LHAlloc(4);
        if (src.block != 0)
            *(void **)src.block = &src;                  // the block points back at it

        SubNodeValuePair pair;
        pair.key   = key;
        pair.value.block  = 0;
        pair.value.pad0   = 0;
        pair.value.pad1   = 0;
        pair.value.start  = 0;
        pair.value.end    = 0;
        pair.value.capEnd = 0;
        SubNodeVectorCopy(&pair.value, &src);            // the (empty) payload copy

        void *out[2];
        SubNodeInsertHinted(m, out, head, hint, &pair);
        head = (char *)out[0];
        node = (char *)out[1];

        //  the original's post-insert destroys (every free is a no-op here:
        //  the value block's span is empty).
        if (pair.value.start != 0)
            LHFree(pair.value.start);
        pair.value.start  = 0;
        pair.value.end    = 0;
        pair.value.capEnd = 0;
        LHFree(pair.value.block);
        src.start  = 0;
        src.end    = 0;
        src.capEnd = 0;
        LHFree(src.block);
    }

    if (head == 0)
        F3InvalidParam();
    else
        head = *(char **)head;                           // the head block stores the tree object

    if (node == *(char **)(head + 0x18))                 // the sentinel: not a real node
        F3InvalidParam();

    return node + 0x10;                                  // the payload vector block
}

// ============================================================
//  SubNodeTreeLowerBound  (sub_727BF0, 0x727C00 - 0x727CA7, 167 B)  --
//  the SubNode tree lower-bound iterator
//  [NOT byte-identical] placement-dependent (the relative E8 call to
//  __invalid_parameter_noinfo + the __security_cookie prologue).
//
//  int *SubNodeTreeLowerBound(void *tree, int *out, const unsigned int *key)
//  -- thiscall + `retn 8` in the original (the tree object in ECX, the
//  2-dword out iterator and the key pointer on the stack), declared
//  object-first here; returns `out`.
//
//  Writes the `{head, node}` lower-bound iterator for `*key` into `out`.
//  The descent is the SubNodeInsertKeyValue / SubNodeTreeFindOrInsert hint
//  descent: the sentinel (tree + 0x18) is the initial hint, the root is the
//  sentinel's +0x04 parent, every node whose +0x0C key word is >= `*key`
//  becomes the new hint on the way down through the +0x00 left child, a
//  smaller key goes right (+0x08), and the walk stops on the sentinel
//  (flag byte +0x29 set) -- so an empty tree leaves the hint on the
//  sentinel.  The head tag (tree + 0x00) is null-guarded (F3InvalidParam);
//  the hint collapses back to the sentinel when it *is* the sentinel or when
//  `*key` sorts strictly below the hint's key (the original's
//  `cmp eax, [edi+0Ch] / jb` at 0x727C6A), and the surviving pair
//  `{head, node}` is written into `out` (word 0 is always the head tag).
//
//  Callers: BankSubNodeTreeHasEntry (sub_71F650, engine/gamemain_gui.cpp --
//  implemented, see its own README row), sub_71F6D0 (0x71F6D0) and
//  sub_721AD0 (0x721E03), both [remaining stubs].
// ============================================================
int *SubNodeTreeLowerBound(void *tree, int *out, const unsigned int *key)
{
    char *m    = (char *)tree;
    char *sent = *(char **)(m + 0x18);
    char *cur  = *(char **)(sent + 4);                   // the root
    char *hint = sent;

    while (*(BYTE *)(cur + 0x29) == 0)                   // a real node
    {
        if (*(DWORD *)(cur + 0x0C) >= *key)
        {
            hint = cur;
            cur  = *(char **)cur;                        // go left
        }
        else
            cur = *(char **)(cur + 8);                   // go right
    }

    char *head = *(char **)m;
    if (head == 0)
        F3InvalidParam();                                // the null head-tag guard

    out[1] = (hint == sent || *key < *(DWORD *)(hint + 0x0C))
             ? (int)sent : (int)hint;                    // the missing-entry collapse
    out[0] = (int)head;
    return out;
}
