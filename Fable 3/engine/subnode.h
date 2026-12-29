// ============================================================
//  Fable 3 -- the SubNode red-black tree (engine/subnode.cpp).
//
//  The game keeps several collections in red-black trees with
//  44-byte nodes (a 12-byte RB header + 36-byte payload + color /
//  sentinel-flag bytes, a 32-byte tree object with a heap-allocated
//  head node, a 44-byte heap sentinel node and a count).  This
//  module re-implements the family's range erase
//  (SubNodeEraseRange, the 0x626770 range erase), the single-node
//  erase + rotation / iterator / free-subtree helpers it depends on,
//  and the family's insert cluster (SubNodeInsertHinted, the 0x72D520
//  hinted find-or-insert, with its SubNodeInsertKeyValue /
//  SubNodeInsertNode / SubNodeIterPrev / SubNodeIterEqual /
//  SubNodeVectorCopy / SubNodeVectorReserve helpers).  The range
//  erase, the iterator advance, the free-subtree, the tree-object
//  init and the hinted insert are public; the other helpers are
//  static inside subnode.cpp.
// ============================================================
#ifndef F3_SUBNODE_H
#define F3_SUBNODE_H

// sub_626770 (0x626770 - 0x626853) -- the SubNode tree range erase (the
// MSVC debug std::map::erase(first, last) / _Erase range).  thiscall
// + `retn 0x14` = 5 stack args (out, bound0, start, bound1, end),
// declared object-first.  Erases every node from `start` through `end`
// (inclusive), decrementing the count each time, and writes the end
// iterator `{head, end}` into the 2-dword `out` (returning `out`).
// `bound0` / `bound1` are the original iterator tag dwords (each must
// equal the tree head, or `__invalid_parameter_noinfo` fires).  Fast
// path: `start` at the sentinel's leftmost and `end` at the sentinel
// frees the whole root subtree via SubNodeFreeSubtree and self-loops
// the sentinel (used to clear the tree to empty); otherwise it walks
// the in-order range via SubNodeIterNext and erases node-by-node
// through SubNodeEraseNode.  Replaces the no-op sub_626770 stub in
// gamemain.cpp (called from DestroyBankContainer 0x626EF0 for the
// container's +0x74 tree).
void *SubNodeEraseRange(void *obj, void *out, void *bound0, void *start,
                        void *bound1, void *end);

// sub_61EBC0 (0x61EBC0 - 0x61EC23) -- advance a red-black tree in-order
// iterator to its successor (in place).  `iter` is an adjacent {tag, node}
// pair (tag = the head node block, node = the current node); the tag must be
// non-zero and the node must not be the sentinel.  Exported (not static)
// so the SyncSubNodeCollection replay (sub_720250) can advance its in-order
// walk.
void SubNodeIterNext(void *iter);

// sub_625C40 (0x625C40 - 0x625C99) -- free every node of the red-black
// subtree rooted at `node` (the shallow node destroy).  thiscall + `retn 4`
// (the tree object in ECX, the root node on the stack), declared
// object-first.  Exported (not static) so the +0x74 member-sync replay
// (SyncSubNodeMemberReplay, 0x72D9C0) can free the whole tree in its
// preamble.  Frees the subtree as: recurse the right child (+0x08), free
// the node's +0x1C entry array when non-null, zero +0x1C / +0x20 / +0x24,
// free the +0x10 object and the node itself, then advance to the left child
// (+0x00) and repeat -- stopping (without freeing) at the sentinel.
void SubNodeFreeSubtree(void *obj, void *node);

// sub_72D520 (0x72D520 - 0x72D6B5) -- the SubNode tree hinted find-or-insert
// (the +0x74 SubNode collection's counterpart to NameMapInsertHinted
// 0x5AA950 / CursorTreeInsertHinted 0x72AD70).  thiscall + `retn 0x10`
// (the tree object in ECX, four stack args), declared object-first.
// Inserts the {key, payload vector} `value` into the SubNode tree at
// the position hinted by the `{tag, node}` iterator and writes the
// resulting `{head, node}` iterator into `out` (returning it).  The
// empty-tree / leftmost / end / interior-hint fast paths link the new
// node through the static SubNodeInsertNode; everything else falls
// through to the static SubNodeInsertKeyValue lower-bound descent,
// whose pair result is copied into `out` with the inserted flag
// dropped.  Exported so the SyncSubNodeMemberReplay +0x74 member replay
// (sub_72D9C0, engine/gamemain_gui.cpp) can run its insert step.
void *SubNodeInsertHinted(void *obj, void *out, void *tag,
                          void *node, void *value);

// sub_72D7A0 (0x72D7A0 - 0x72D8E9) -- the SubNode tree find-or-insert (the
// +0x74 SubNode collection's counterpart to NameMapTreeFindOrInsert
// 0x5AA1A0).  thiscall + `retn 4` (the tree object in ECX, the key pointer on
// the stack), declared object-first.  Returns the node's +0x10 payload-vector
// block for `key`, inserting a default-constructed (empty-payload) entry when
// the key is absent.  Exported so the SyncSubNodeCollection replay
// (sub_720250, engine/gamemain_gui.cpp) can run its deep +0x74 replay step.
void *SubNodeTreeFindOrInsert(void *obj, unsigned int key);

// sub_7281F0 (0x7281F0 - 0x728264) -- the SubNode tree object init (the
// +0x74 SubNode collection's counterpart to SubNodeEraseRange).  thiscall
// + `retn 8` (obj in ECX, two stack args unused), declared object-first.
// Initializes the 32-byte tree object in place: +0x00 = the 4-byte
// self-referencing head node (the block stores the tree object pointer),
// +0x18 = the freshly allocated 44-byte sentinel node (left / parent / right
// all self-referencing, color +0x28 = black, sentinel flag +0x29 = 1, the
// three self-reference dwords self-pointing at the block, the payload words
// left untouched -- the original does not zero them -- and the node count
// zeroed in +0x1C).  Replaces the no-op sub_7281F0 stub in gamemain.cpp
// (called from InitBankContainer 0x7201B0 for the container's +0x74 tree).
void *InitSubNodeTree(void *obj);

// sub_72A780 (0x72A780 - 0x72A7FD) / sub_448670 (0x448670 - 0x4486BF) --
// the 4-byte-element payload-vector copy / reserve helpers (the statics in
// subnode.cpp, made non-static for the BankFileSystemClone leaf family in
// engine/gamemain_filesys.cpp -- the 28-byte payload record vectors of the
// CBankFileSystem clone ctor, sub_1804D50).
// sub_727BF0 (0x727C00 - 0x727CA7) -- the SubNode tree lower-bound iterator
// (the +0x74 SubNode collection's MSVC _Rb_tree lower_bound).  thiscall +
// `retn 8` (the tree object in ECX, the 2-dword out iterator and the key
// pointer on the stack), declared object-first here; returns `out`.
// Writes the `{head, node}` lower-bound iterator for `*key` into `out`:
// the sentinel (tree + 0x18) is the initial hint, the descent keeps the
// deepest node whose +0x0C key word is >= `*key` as the hint (the root is
// the sentinel's +0x04 parent; left +0x00 / right +0x08; the walk stops on
// the sentinel flag +0x29), the head tag (tree + 0x00) is null-guarded, and
// the hint collapses back to the sentinel when it is the sentinel or when
// `*key` sorts strictly below the hint's key.  Exported so the container-level
// presence probe BankSubNodeTreeHasEntry (sub_71F650, engine/gamemain_gui.cpp)
// can run the lookup under the container's +0xB4 critical section.
int *SubNodeTreeLowerBound(void *tree, int *out, const unsigned int *key);

void *SubNodeVectorCopy(void *dest, void *src);
int   SubNodeVectorReserve(char *v, unsigned int n);

#endif  // F3_SUBNODE_H
