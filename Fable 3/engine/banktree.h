// Fable 3 -- asset-bank red-black tree (engine/banktree.cpp).
//
// The game stores its mounted asset banks in a red-black tree (the MSVC
// _Rb_tree layout: a 24-byte {left, parent, right, key, object, color,
// sentinel-flag} node header, a sentinel head node, and a node count).
// This module re-implements the tree's single-node erase and the
// range-erase built on top of it, plus the small rotation / iterator /
// free helpers they depend on.  The public entry points are
// BankTreeEraseRange (the 0x624560 range-erase) and InitBankTree
// (the 0x6527D0 tree-object init, the range-erase counterpart).
#ifndef F3_BANKTREE_H
#define F3_BANKTREE_H

// sub_624560 (0x624560 - 0x624643) -- erase the in-order node range from
// `node` up to (but not including) `end` from the bank tree, and write the
// {head, successor} out-iterator pair into `out` (returned).
//
// Original: thiscall + `retn 0x14` (obj in ECX, five stack args).  `head`
// (obj+0x00) and `sentinel` (obj+0x18) / `count` (obj+0x1C) make up the
// 24-byte tree object.  a3/a5 are the (head, head) debug-iterator bounds,
// a4/a6 are the (start node, end node) range bounds.
//
// void *BankTreeEraseRange(void *obj, void *out, void *bound0, void *start,
//                          void *bound1, void *end)
void *BankTreeEraseRange(void *obj, void *out, void *bound0, void *start,
                         void *bound1, void *end);

// sub_6527D0 (0x6527D0 - 0x652841) -- the bank-tree object init (the
// BankTreeEraseRange counterpart).  thiscall + `retn 8` (obj in ECX,
// two stack args unused), declared object-first.  Initializes the
// 24-byte tree object in place: +0x00 = the 4-byte self-referencing head
// node (the block stores the tree object pointer; NULL on allocation
// failure), +0x18 = the freshly allocated 24-byte self-looped sentinel
// node (left / parent / right all self-referencing, color +0x14 = black,
// sentinel flag +0x15 = 1, the three self-reference dwords self-pointing
// at the block -- the payload words left untouched, exactly as the
// original does -- and the node count zeroed in +0x1C).  Replaces the
// no-op sub_6527D0 stub in gamemain.cpp (called from InitBankContainer
// 0x7201B0 for the container's +0xCC tree).
void *InitBankTree(void *obj);

// sub_1_655700 (0x655710 - 0x6557D0) -- the id -> tag map's find-or-insert
// value-slot accessor (the original's std::map<int,int>::operator[] shape):
// thiscall + `retn 4` (the 24-byte tree object in ECX, the key pointer on the
// stack, the callee cleans).  Descends the tree to the key's lower-bound
// position; when the key sorts before the located node's (or the tree is
// empty), inserts a fresh zero-valued node through the hinted-insert chain
// (MapHintedInsert 0x6550C0 / MapInsertNode 0x652B70 / MapIterPrev 0x64C7E0 /
// MapLowerBoundInsert 0x6542E0 / MapIterEqual 0x61E780) and returns the node's
// +0x10 value slot.  9 call sites binary-wide; the ported caller is
// TextElementRepublish (sub_C28020) over the HUD-script container's +0x34 map.
//
// void *MapValueSlotFor(void *obj, void *keyp)
void *MapValueSlotFor(void *obj, void *keyp);

// sub_623630 (0x623630 - 0x623953, 806 B) -- erase one red-black tree node.
// thiscall + `retn 0xC` (obj in ECX, the 8-byte {tag, node} out-iterator
// scratch and the erase tag/node pair on the stack), declared object-first.
// `node` must not be the sentinel (std::out_of_range otherwise); it advances
// the {tag, node} iterator to the in-order successor, unlinks and frees the
// node, decrements the count (+0x1C), and writes {head, successor} to the out
// pair (returned).  Shared with engine/gamemain_gui.cpp's RecordMapSetEntry
// (sub_1_872450) -- its 0x89BB40 twin is pseudocode-identical.
//
// void *BankTreeEraseNode(void *obj, void *out, void *tag, void *node)
void *BankTreeEraseNode(void *obj, void *out, void *tag, void *node);

// sub_61EC30 (0x61EC30 - 0x61EC92) -- advance a red-black tree in-order
// iterator to its successor (in place).  `iter` is an adjacent {tag, node}
// pair (the caller passes the address of its two stack slots): tag (iter+0)
// must be non-zero (F3InvalidParam otherwise), node (iter+4) must not be the
// sentinel.  When node has a real right child the successor is the leftmost
// node of that right subtree; otherwise it walks the parent chain (+0x04) up
// until the first ancestor that is not a right child (or the sentinel).
// Shared by the bank-tree erase paths and engine/gamemain_gui.cpp's
// HudScriptFlush bank-text walk.
void BankTreeIterNext(void *iter);

#endif  // F3_BANKTREE_H
