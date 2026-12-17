// ============================================================
//  Fable 3 -- the bank name-table red-black tree (engine/namemap.cpp).
//
//  The game keeps the bank container's u32 -> wide-string name
//  entries in a red-black tree (the MSVC _Rb_tree debug layout:
//  a 48-byte node with a 24-byte RB header + key + wide-string
//  payload, a 24-byte tree object with a 4-byte head word, a
//  48-byte sentinel node and a count).  This module re-implements
//  the tree's range erase (NameMapEraseRange, the 0x5AB5F0 range
//  erase) and the tree-object init (InitNameMapTree, the +0x94
//  tree-object ctor, the SubNode tree's sibling) with the
//  single-node erase / rotation / iterator / free-subtree helpers.
//  Only these two are public; the helpers are static inside
//  namemap.cpp.
// ============================================================
#ifndef F3_NAMEMAP_H
#define F3_NAMEMAP_H

// sub_5AB5F0 (0x5AB5F0 - 0x5AB6BF) -- the name-map range erase (the
// MSVC debug std::map::erase(first, last) / _Erase range).  thiscall
// + `retn 0x14` = 5 stack args (bound0, out, start, bound1, end),
// declared object-first.  Erases every node from `start` through
// `end` (inclusive), decrementing the count each time, and writes
// the end iterator `{head, end}` into the 2-dword `out` (returning
// `out`).  `bound0` / `bound1` are the original iterator tag dwords
// (each must equal the tree head, or `__invalid_parameter_noinfo`
// fires).  Fast path: `start` at the sentinel's leftmost and `end`
// at the sentinel frees the whole root subtree via NameMapFreeSubtree
// and self-loops the sentinel (used to clear the tree to empty);
// otherwise it walks the in-order range via NameMapIterNext and
// erases node-by-node through NameMapEraseNode.  Replaces the
// no-op sub_5AB5F0 stub in gamemain.cpp (called from
// DestroyBankContainer 0x626EF0 for the container's +0x94 tree).
void *NameMapEraseRange(void *obj, void *out, void *bound0, void *start,
                        void *bound1, void *end);


// sub_5AC850 (0x5AC850 - 0x5AC8B3) -- the MSVC debug _Rb_tree in-order
// successor iterator advance (thiscall; the iterator pointer on the stack).
// Advances the `{tag, node}` iterator's node word (+4) to its in-order
// successor: the leftmost of the right subtree when the right child is a
// real node, else walking up from the node while the current node is its
// ancestor's right child.  `__invalid_parameter_noinfo` fires on a null tag
// (F3InvalidParam); a sentinel node throws std::out_of_range.  Exposed for
// the bank-container member-sync replay (SyncNameMapCollection, 0x720010).
void NameMapIterNext(void *iter);


// sub_5AA8F0 (0x5AA8F0 - 0x5AA923) -- the +0x94 name-map tree object init
// (the SubNode tree's sibling, the bank container's u32 -> wide-string
// name table).  thiscall + `retn 8` = 2 stack args (the two capacity
// words, unused), declared object-first.  Initializes the 0x20-byte
// tree object in place: +0x00 = the 4-byte self-referencing head node
// (the block stores the tree object pointer; NULL on allocation
// failure), then the +0x18 sentinel node + the +0x1C count zeroed
// (InitNameMapSentinel: the 48-byte self-looped sentinel --
// left / parent / right = the block, color +0x2C = black, sentinel
// flag +0x2D = 1 -- count 0).  Returns the object.  Replaces the
// no-op sub_5AA8F0 stub in gamemain.cpp; InitBankContainer (0x7201B0)
// now calls it for the container's +0x94 tree.
void *InitNameMapTree(void *obj);


// sub_5AC5C0 (0x5AC5C0 - 0x5AC627) -- the recursive free-subtree (the
// thiscall idiom: the tree object in ECX, the root node on the stack).
// Walks the right child: frees each non-sentinel node (destroying the in-tree
// wide-string payload first), then continues on the left child, until the
// sentinel node (the RB head self-loop).  Exposed for the +0x94 member-sync
// replay (SyncNameMapMemberReplay, 0x72BA90), whose preamble frees the whole
// tree and self-loops the sentinel.
void NameMapFreeSubtree(void *obj, void *node);


// sub_5AA950 (0x5AA950 - 0x5AAB12) -- the name-map hinted insert (the MSVC
// debug std::map<u32, wstring>::insert with a position hint).  thiscall +
// `retn 0x10` = 4 stack args (out, tag, node, value), declared object-first.
// Inserts the {key, wide-string} `value` pair (value + 0x00 the u32 key,
// value + 0x04 the source wide string) into the tree at the position hinted
// by the `{tag, node}` iterator, and writes the resulting `{head, node}`
// iterator into the 2-dword `out` (returning it).  Direct-link fast paths:
// an empty tree (the +0x1C count is 0) links the node as the root, a
// leftmost hint whose key is smaller links it as the new leftmost, and an
// end hint whose key is larger than the tree's rightmost links it as the new
// rightmost.  An interior hint steps its iterator back when its key is
// larger and forward when its key is smaller, linking at the node itself
// only when that forward step reaches the end (the node is the maximum);
// everything else falls through to the full lower-bound find-or-insert
// (sub_5AB4F0), whose {iterator, inserted} pair result is copied into `out`
// with the flag dropped.  The iterator tag is validated against the tree
// head on every branch (F3InvalidParam on a null / foreign tag).
// Replaces the sub_5AA950 stub in gamemain_gui.cpp; its deep callee chain
// (sub_5AB750 / sub_5AB4F0 / sub_5ACBB0 / sub_5AC7C0 / sub_5AAD40) is now
// implemented as statics in engine/namemap.cpp.
void *NameMapInsertHinted(void *obj, void *out, void *tag, void *node, void *value);


// sub_5AA1A0 (0x5AA1A0 - 0x5AA2D6) -- the name-map tree find-or-insert (the
// MSVC debug std::map<u32, wstring>::operator[]).  thiscall + `retn 4`
// (the tree object in ECX, the key pointer on the stack), declared
// object-first.  Hint-searches the insert parent (the internal
// sub_5AAB20 descent), validates the tag against the tree's +0x00 head
// word (F3InvalidParam), and when the parent is the sentinel or its key
// is larger than `key` default-constructs the {key, empty wide string}
// pair and inserts it through NameMapInsertHinted, adopting the returned
// {head, node} iterator.  Returns the wide-string payload of the node for
// `key` (node + 0x10).  Two callers: the CWin32Device status-name table
// fill (Win32DeviceFillStatusNames, 0x18B17E0 -- one call per status code)
// and the bank-container +0x94 member replay (SyncNameMapCollection,
// 0x720010 -- engine/gamemain_gui.cpp), which calls it directly once per
// container-tree entry.
void *NameMapTreeFindOrInsert(void *obj, unsigned int key);


// sub_5AA380 (0x5AA390 - 0x5AA3FD) -- the name-map tree hint search as a
// MSVC debug _Rb_tree lower_bound (the 48-byte-node sibling of
// NameMapSmallLowerBound below).  __userpurge in the original (the tree
// object in ESI, the out block and the key pointer on the stack);
// declared object-first per the project convention.  Runs the internal
// NameMapTreeHintSearch descent, validates the returned {tag, node}
// iterator tag against the tree's +0x00 head word (F3InvalidParam), and
// writes the {head, node} iterator into the 2-dword `out` (returning it):
// the end iterator (the sentinel at tree + 0x18) when the hint node is
// the sentinel or the key sorts strictly below it, the hint node
// otherwise.  Sole caller Win32DeviceStatusNameFor (0x18C4040 -- the
// CWin32Device LHVFS_REQSTAT status-name lookup), which uses it to tell
// "this status code has a display name" from "format the bare code"
// before falling back to NameMapTreeFindOrInsert.
void *NameMapTreeLowerBound(void *obj, void *out, unsigned int key);


// sub_5AAB50 (0x5AAB60 - 0x5AABD5) -- the name-map tree copy (the MSVC
// debug _Rb_tree copy of one 48-byte-node tree object into another).
// thiscall + `retn 4` (the destination tree object in ECX, the source
// tree object on the stack), declared object-first.  Deep-copies `src`'s
// tree into `obj` (whose +0x18 sentinel must already be self-looped and
// whose +0x1C count zero -- every caller runs InitNameMapSentinel first):
// the source root is cloned node-by-node through the internal
// sub_5AB6B0 recursive copy (each new node constructed with the source
// key / wide-string payload and colour), the +0x1C count is copied over,
// and the destination sentinel's leftmost / rightmost are recomputed.
// Returns the rightmost node (the sentinel when the copy is empty).
// Callers: XApiErrorReport (0x18C42C0) and Win32DeviceLogErrorHandler
// (0x18B1620) clone the CWin32Device +0x44 status-name map into a stack
// throw-away tree for the status-name lookup, and the tree-clone ctors
// sub_5A9D00 / sub_5AA2D0 (the map copy ctor) clone one tree object into
// a fresh one.  See engine/namemap.cpp.
void *NameMapTreeCopy(void *obj, void *src);


// sub_5AAFD0 (0x5AAFD0 - 0x5AB0AE) -- the error-handler small-map range
// erase (the 24-byte-node sibling of NameMapEraseRange over the
// LHVFS::CWin32Device +0x24 per-level handler tree).  Same signature and
// calling convention as NameMapEraseRange (thiscall + `retn 0x14` = 5 stack
// args, declared object-first): erases every node from `start` through
// `end`, decrementing the count, and writes the end iterator {head, end}
// into the 2-dword `out` (returning `out`).  Fast path: `start` at the
// sentinel's leftmost and `end` at the sentinel frees the whole root subtree
// (NameMapSmallFreeSubtree) and self-loops the sentinel.  The node layout is
// the 24-byte small-map one (colour +0x14, sentinel flag +0x15, no in-tree
// payload).  Sole callers NameMapClearHandlerTree (0x5AA080) and its twin at
// 0x5AA880, both reached through the device deleting dtor (the
// Win32DeviceClearTrees helper).  The +0x24 map carries the three default
// per-level handlers in this build, but the reset still erases the whole
// range at once, so only the fast path runs; see engine/namemap.cpp.
void *NameMapSmallEraseRange(void *obj, void *out, void *bound0, void *start,
                             void *bound1, void *end);


// sub_5AA320 (0x5AA320 - 0x5AA36F) -- clear a 48-byte-node name-map tree
// object (the MSVC _Rb_tree header + sentinel pair) back to empty: the
// whole-range NameMapEraseRange (start = the sentinel's leftmost, end =
// the sentinel, so the fast path runs), then LHFree on the sentinel and
// on the +0x00 head block and the +0x18 / +0x1C zero.  The original is a
// __fastcall over ECX (the tree object); declared object-first here.
// Sole caller Win32DeviceClearTrees (the LHVFS::CWin32Device deleting
// dtor's +0x44 status-name map reset).
void NameMapClearStatusTree(void *obj);


// sub_5AA080 (0x5AA080 - 0x5AA0CB) -- the 24-byte-node small sibling of
// NameMapClearStatusTree: the same whole-range NameMapSmallEraseRange +
// the sentinel / head-block frees + the +0x18 / +0x1C zero over the
// payload-free small-map node.  The original is a __usercall with the
// tree in ESI; declared object-first here.  Sole caller
// Win32DeviceClearTrees (the device deleting dtor's +0x24 per-level
// error-handler map reset).
void NameMapClearHandlerTree(void *obj);


// sub_5A9FE0 (0x5A9FE0 - 0x5AA07E) -- the error-handler small-map
// find-or-insert (the MSVC debug std::map<u32, handler>::operator[]).
// __usercall + `retn 0` in the original (the tree in EDI, the key pointer
// in EDX); declared object-first with the key by value.  Hint-searches the
// insert parent, validates the iterator tag against the tree's +0x00 head
// word (F3InvalidParam), default-constructs the {key, 0} pair when the
// parent is the sentinel or the key sorts below it and inserts it through
// the hinted insert (sub_5AA660), then returns the node's payload word
// (node + 0x10).  Callers: CreateWin32DeviceSingleton (0x18C41B0 -- the
// three default per-level handler installs under keys 0 / 2 / 1) and
// Win32DeviceReportHandler (0x18C4460 -- the CWin32Device vt[6] handler
// dispatch).  See engine/namemap.cpp.
void *NameMapSmallFindOrInsert(void *obj, unsigned int key);


// sub_5AA0E0 (0x5AA0E0 - 0x5AA16A) -- the error-handler small-map hint
// search (the MSVC debug _Rb_tree lower_bound).  __userpurge + `retn 8` in
// the original (the tree in EDI, the out block and the key pointer on the
// stack); declared object-first.  Writes the {head, node} iterator into the
// 2-dword `out` (returning it): the end iterator (the sentinel) when the
// hint node is the sentinel or the key sorts strictly below it, the hint
// node otherwise.  Sole caller Win32DeviceReportHandler (0x18C4460), which
// uses it to tell "a handler is installed for this level" from "the level
// is unmapped" before falling back to the key-0 default handler.
void *NameMapSmallLowerBound(void *obj, void *out, unsigned int key);

#endif  // F3_NAMEMAP_H
