// Fable 3 — common module (engine-wide memory / buffer helpers).
//
// The game routes ALL heap traffic through a custom allocator vtable
// (dword_2075B24) and represents counted byte payloads with a small
// reference-counted control block. These helpers are used by the whole
// engine (the allocator alone has ~14k call sites), so they live here
// rather than in any one subsystem.
#ifndef F3_COMMON_H
#define F3_COMMON_H

#include <windows.h>

// The 16-byte "shared counted buffer" control block: a counted byte payload
// (the payload itself is a separate heap allocation) plus a reference count.
//   +0  data      payload bytes (separately allocated, null-terminated)
//   +4  length    payload byte length
//   +8  capacity  aligned payload allocation size / flag word (top bit used)
//   +12 refcount  reference count (Interlocked)
typedef struct F3SharedBuffer
{
    char *        data;
    unsigned int  length;
    unsigned int  capacity;
    volatile long refcount;
} F3SharedBuffer;

// The nested 28-byte front-end ANSI string (F3NestedString) - the same
// layout the engine's F3AString (xlip.h) uses:
//   +0   d0 (untouched by assign / ctor)
//   +4   16-byte SSO buffer / heap pointer
//   +20  length
//   +24  capacity (< 16 => SSO)
// Redefined here (under its own name) so the common module stays engine-free.
typedef struct F3NestedString
{
    DWORD   d0;
    union { char buf[16]; DWORD ptr; } u;
    DWORD   len;
    DWORD   cap;
} F3NestedString;

// LHAlloc (0x1A035C0) - the game heap allocator. Sets the process heap to
// compatibility mode once, then routes through the allocator table. On
// failure (and with the verbose flag set) reports "LHBaseMemory::Alloc".
void *LHAlloc(unsigned int size);

// LHFree (0x1A032C0) - the game heap free (counterpart to LHAlloc).
// 11-byte thunk: ecx = dword_2075B24 (allocator table pointer), then
// jmp [ecx+10h] with p as the first stack argument. Unconditional (the
// underlying free(NULL) is a no-op).
void LHFree(void *p);

// LHFreeCore (0x401090) - the engine-.text game heap free: the 11-byte thunk
// `mov ecx, dword_2075B24; mov edx, [ecx+10h]; jmp edx`, byte-identical to
// LHFree (0x1A032C0). The core engine .text destructor paths (~110 call
// sites -- the free-on-flag idiom `if (flag & 1) call LHFreeCore(obj)`)
// call this directly rather than LHFree. Unconditional (the underlying
// free(NULL) is a no-op).
void LHFreeCore(void *p);

// LHFreeAligned (0x1A034D0) - the free counterpart of LHAllocAligned (the
// heap's _aligned_free): recovers the raw block pointer via the 8-byte
// front header LHAllocAligned wrote ([result-8] = front offset) and frees
// it through the allocator table's free slot. Null is a no-op.
void LHFreeAligned(void *obj);

// LHAllocAligned (0x1A03630) - the aligned allocator built on the game heap
// (the _aligned_malloc of the heap): LHAlloc(size + align + 8), round the raw
// block up to the next multiple of `align` (power of two), and write an 8-byte
// header just before the aligned result ([result-8] = front offset into the
// raw block, [result-4] = align). Returns the aligned pointer.
void *LHAllocAligned(unsigned int size, unsigned int align);

// JmpLHAllocAligned (0x619990) - the 5-byte `jmp LHAllocAligned` thunk that
// RunFrontEnd (0x61D40E) installs into Havok's global aligned-allocate slot
// (off_1D8C850; the free slot off_1D8C854 gets the sibling thunk
// JmpLHFreeAligned -> LHFreeAligned). Raw tail jump: (size, align) pass through.
void *JmpLHAllocAligned(unsigned int size, unsigned int align);

// JmpLHFreeAligned (0x6199A0) - the 5-byte `jmp LHFreeAligned` thunk that
// RunFrontEnd (0x61D40E) installs into Havok's global aligned-free slot
// (off_1D8C854; the sibling of JmpLHAllocAligned in the 0x619xxx
// engine-thunk cluster). Raw tail jump: the aligned pointer passes through.
void JmpLHFreeAligned(void *obj);

// RoundUpToMultiple (0x401000) - round a value up to the next multiple of a
// power-of-two multiple: (value + multiple - 1) & -multiple. cdecl (value in
// arg_0, multiple in arg_4 on the stack, result in EAX); 17 bytes,
// byte-identical. No callers in this build (the original .text helper has
// no direct call sites visible in the database).
int RoundUpToMultiple(int value, int multiple);

// SetObjectFields3 (0x4010A0) - the 3-word thiscall writer: store three words
// on an object and return it (the 0x4010C0 / 0x4010E0 sibling family is the
// 2-word vftable+field writer / the vftable-only writer in the same
// engine-.text cluster; 0x4010E0 is SetExceptionVftable). thiscall (obj in ECX, three stack args a2/a3/a4,
// callee-cleanup retn 0Ch, result in EAX); 25 bytes, byte-identical. No
// callers in this build (the original .text helper has no direct call sites
// visible in the database).
void *SetObjectFields3(void *obj);

// InitExceptionObject (0x4010C0) - the 2-word thiscall vftable+field writer:
// install the stdext::exception vftable and store the message string on an
// 8-byte {vftable, message} exception record and return it (the sibling
// vftable-only writer is 0x4010E0 (SetExceptionVftable) in the same
// engine-.text cluster). thiscall
// (obj in ECX, two stack args a2/a3 -- a3 ignored; callee-cleanup retn 8,
// result in EAX); 18 bytes, not byte-identical (the stdext::exception vftable
// global is a high-VA reference). No callers in this build (the sole reference
// in the original is the absolute address stored in .rdata, which is not
// modeled).
void *InitExceptionObject(void *obj, const char *msg);

// SetExceptionVftable (0x4010E0) - the vftable-only writer in the same
// engine-.text cluster as InitExceptionObject: install the stdext::exception
// vftable on an object (no message field). thiscall (obj in ECX, no stack
// args, void result); 7 bytes, not byte-identical (the stdext::exception
// vftable global is a high-VA reference). No callers in this build (the sole
// reference in the original is the absolute address stored in .rdata, which is
// not modeled).
void SetExceptionVftable(void *obj);

// CopyByteAndReturnSrc (0x4011F0) - the byte-copy helper: store the byte at
// src into dest and return src (dest in arg_0, src in arg_4, result in EAX).
// cdecl; 13 bytes, byte-identical naked asm. The sole original caller is
// sub_17B96E0 (the setlen helper, inlined in XLip.cpp); no direct call sites
// in this build.
BYTE *CopyByteAndReturnSrc(BYTE *dest, BYTE *src);

// StrLen (0x401200 - 0x401211) - the string-length helper: walk arg_0 from the
// first byte to its null terminator and return the length in EAX (the original
// loop reads the current byte into cl, advances eax, and repeats until the
// byte is zero; `sub eax, edx` then yields (null-terminator position) -
// (arg_0 + 1) == length). cdecl (arg_0 on the stack, result in EAX); 17 bytes,
// byte-identical naked asm. No callers in this build (the original callers are
// std::basic_string::compare (0x17B3D9B), sub_17B9240 and
// std::basic_string::append (0x17C11BB) in the engine .text cluster).
int StrLen(const char *s);

// ReturnThis (0x401290) - the identity thiscall thunk: pass the object
// pointer straight through and return it (EAX = ECX). thiscall (obj in ECX,
// no stack args, result in EAX = the object pointer); 3 bytes, byte-identical
// naked asm. The 0x401xxx engine-.text cluster sibling of RoundUpToMultiple /
// SetObjectFields3 / StrLen in the same .text cluster. The
// original has 12 direct call sites (all in the engine .text cluster,
// 0x17B7690 .. 0x17D00C0); no direct call sites in this build.
void *ReturnThis(void *obj);

// CopyDwordAndReturnSrc (0x4012C0 - 0x4012CB) - the dword-copy helper:
// copy the dword at src into dest and return src (obj in ECX, one stack
// arg src, callee-cleanup retn 4, result in EAX = the source pointer).
// thiscall + retn 4 hybrid; 11 bytes, byte-identical naked asm. The
// original has 12 direct call sites (all in the engine .text cluster,
// 0x17B741E .. 0x17CBDAB); no direct call sites in this build.
void *CopyDwordAndReturnSrc(void *obj, void *src);

// DwordEqual (0x4012D0 - 0x4012E2) - the dword-equality helper: compare the
// dword at obj with the dword at a2 and return (*obj == *a2) (obj in ECX,
// one stack arg a2, callee-cleanup retn 4, result in AL = the bool).
// thiscall + retn 4 hybrid; 18 bytes, byte-identical naked asm. The
// 0x401xxx engine-.text cluster sibling of ReturnThis / CopyDwordAndReturnSrc.
// The original has 19 direct call sites (all in the engine .text cluster,
// 0x17B5A8D .. 0x17CE86D), each a thiscall-style first-word equality check
// gated by a sibling *this != 0 guard; no direct call sites in this build.
bool DwordEqual(void *obj, void *a2);

// DwordIsNonZero (0x4012F0 - 0x4012F7) - the dword-non-zero guard: return
// (*obj != 0) (obj in ECX, no stack args, result in AL = the bool). thiscall
// (obj in ECX, no stack args, result in EAX = the bool); 8 bytes, byte-identical
// naked asm. The 0x401xxx engine-.text cluster sibling of ReturnThis /
// CopyDwordAndReturnSrc / DwordEqual. The original has ~60 direct call sites
// (all in the engine .text cluster, 0x17B45B0 .. 0x17CEA10), each a sibling
// guard gating the thiscall first-word checks (e.g. DwordEqual); no direct
// call sites in this build.
bool DwordIsNonZero(void *obj);

// ThrowException (0x401100) - the general exception-throw thunk (noreturn):
// routes the exception record through the non-NULL callback at the high-VA
// exception-hook global dword_1DDCFC8 (0x01DDCFC8), then dispatches the
// vftable slot +8 (the empty destructor stub) and std::_Throw (what() ->
// std::_Debug_message -> _abort), which is emulated with a plain C++ throw of
// the what() message. thiscall (obj in ECX, no stack args, noreturn, void
// result); 33 bytes, not byte-identical (E8 calls + the high-VA exception-hook
// global). No callers in this build (the 13 call sites are in the engine .text
// cluster, outstanding).
__declspec(noreturn) void ThrowException(void *obj);

// ExceptionDeletingDtor  (0x401140) - the stdext::exception deleting-destructor
// writer (the exception vftable slot 0): install the stdext::exception vftable
// on an object, then free the object through the heap table's free slot when
// the flag bit is set, and return it. thiscall (obj in ECX, one stack arg --
// the free flag; callee-cleanup retn 4, result in EAX); 36 bytes, not
// byte-identical (refs the high-VA stdext::exception vftable and the heap
// table, both high-VA references not present in this build). No direct call
// sites in this build (the sole reference in the original is the vftable
// slot 0 of the stdext::exception vftable, which is not modeled).
void *ExceptionDeletingDtor(void *obj, int freeIt);

// InitBadAllocObject (0x401170) - the 2-word thiscall vftable+field writer for
// the stdext::bad_alloc record (the bad_alloc sibling of InitExceptionObject in
// the same engine-.text cluster): install the stdext::bad_alloc vftable and
// store the message string on an 8-byte {vftable, message} bad_alloc record
// and return it. thiscall (obj in ECX, one stack arg -- the message string;
// callee-cleanup retn 4, result in EAX); 18 bytes, not byte-identical (the
// stdext::bad_alloc vftable global is a high-VA reference not present in this
// build). No callers in this build (the sole reference in the original is the
// absolute address stored in .rdata, which is not modeled).
void *InitBadAllocObject(void *obj, const char *msg);

// BadAllocThrow (0x4011A0) - the stdext::bad_alloc throw thunk (the bad_alloc
// counterpart of ThrowException 0x401100 in the same engine-.text cluster):
// routes the bad_alloc exception record through std::_Throw, which throws the
// exception (what() -> std::_Debug_message -> _abort). thiscall (obj in ECX,
// no stack args, noreturn, void result); 6 bytes, not byte-identical
// (placement-dependent E8 call to std::_Throw, which is not modeled here).
// No direct call sites in this build (the sole reference in the original is
// the .rdata exception-type table slot for bad_alloc, which is not modeled).
__declspec(noreturn) void BadAllocThrow(void *obj);

// BadAllocDeletingDtor (0x4011B0) - the stdext::bad_alloc deleting-destructor
// writer (the bad_alloc counterpart of ExceptionDeletingDtor 0x401140,
// byte-identical body): install the stdext::exception vftable on an object,
// then free the object through the heap table's free slot when the flag bit is
// set, and return it. thiscall (obj in ECX, one stack arg -- the free flag;
// callee-cleanup retn 4, result in EAX); 36 bytes, not byte-identical (refs
// the high-VA stdext::exception vftable and the heap table, both high-VA
// references not present in this build). No direct call sites in this build
// (the sole reference in the original is the slot 0 of the stdext::bad_alloc
// vftable -- not modeled -- and the slot 4 of the stdext::exception vftable,
// also not modeled).
void *BadAllocDeletingDtor(void *obj, int freeIt);

// SetExceptionVftableDup (0x401190) - the vftable-only writer in the same
// engine-.text cluster as SetExceptionVftable (0x4010E0): install the
// stdext::exception vftable on an object (no message field). Byte-identical
// body to SetExceptionVftable. thiscall (obj in ECX, no stack args, void
// result); 7 bytes, not byte-identical (the stdext::exception vftable global
// is a high-VA reference not present in this build). No callers in this build
// (the sole reference in the original is the absolute address stored in
// .rdata, which is not modeled).
void SetExceptionVftableDup(void *obj);

// InitLogicErrorObject (0x401300) - the logic_error record writer: seed an
// 8-byte {vftable, "unknown"} exception record and copy the source string
// into the fresh nested 28-byte string at this+8 (the sub_401BD0 semantics:
// SSO copy for len <= 15, the sub_402C00-style heap growth beyond it,
// throwing std::length_error("string too long") when len == 0xFFFFFFFF).
// thiscall (obj in ECX, one stack arg - the source F3NestedString;
// callee-cleanup retn 4, result in EAX); 53 bytes, not byte-identical
// (E8 call to sub_401BD0 + the high-VA "unknown" string (0x1BCE448) and
// logic_error vftable (0x1AE58D4), both not present in this build). No
// direct call sites in this build (its sole reference is the invalid_argument
// constructor sub_151969B in the engine .text cluster, which seeds the base
// logic_error record and then overwrites the vftable with the derived
// invalid_argument vftable).
void *InitLogicErrorObject(void *obj, const F3NestedString *src);

// InitLengthErrorObject (0x401400) - the length_error record writer (the
// logic_error record writer's derived-class sibling): seed an 8-byte
// {vftable, "unknown"} record and copy the source string into the nested
// 28-byte string at this+8 (the InitLogicErrorObject semantics), then swap the
// vftable to std::length_error before returning the object. thiscall (obj in
// ECX, one stack arg -- the source F3NestedString; callee-cleanup retn 4, result
// in EAX); 59 bytes, not byte-identical (the E8 call to sub_401BD0, the high-VA
// "unknown" string (0x1BCE448), the logic_error vftable (0x1AE58D4) and the
// length_error vftable (0x1AE58E4), all not present in this build). The sole
// references in the original are the engine .text "list<T> bad splice" /
// "string too long" exception writers (27 call sites in the 0x17xxx cluster)
// that seed the base logic_error record and then swap the vftable to the
// derived length_error vftable. No direct call sites in this build.
void *InitLengthErrorObject(void *obj, const F3NestedString *src);

// InitOutOfRangeObject (0x4014F0) - the out_of_range record writer (the
// logic_error record writer's derived-class sibling): seed an 8-byte
// {vftable, "unknown"} record and copy the source string into the nested
// 28-byte string at this+8 (the InitLogicErrorObject semantics), then swap
// the vftable to std::out_of_range before returning the object. thiscall (obj
// in ECX, one stack arg -- the source F3NestedString; callee-cleanup retn 4,
// result in EAX); 59 bytes, not byte-identical (the E8 call to sub_401BD0, the
// high-VA "unknown" string (0x1BCE448, aUnknown), the logic_error vftable
// (0x1AE58D4, ??_7logic_error@std@@6B@) and the out_of_range vftable
// (0x1AE9BFC, ??_7out_of_range@std@@6B@), all not present in this build). The
// sole references in the original are the five engine .text callers in the
// 0x151xxx / 0x17xxx clusters (the "invalid string position" / "invalid
// iterator" exception writers, e.g. sub_1519722 and the 0x17xxx cluster) that
// seed the base logic_error record and then swap the vftable to the derived
// out_of_range vftable. No direct call sites in this build.
void *InitOutOfRangeObject(void *obj, const F3NestedString *src);

// ResetLogicErrorRecord (0x401340) - the logic_error-family record reset: install
// the logic_error vftable, free a heap-grown nested string buffer (cap >= 0x10)
// through the heap table's free slot, reset the nested 28-byte string at this+8
// to SSO (cap = 0x0F, len = 0, buffer[0] = 0), re-install the stdext::exception
// vftable, and return 0. thiscall (obj in ECX, no stack args, void result);
// 56 bytes, not byte-identical (the indirect heap-table free dispatch via
// dword_2075B24 + the high-VA logic_error vftable (0x1AE58D4, ??_7logic_error@std@@6B@)
// and stdext::exception vftable (0x1AE58A8, ??_7exception@stdext@@6B@), all not
// present in this build). No direct call sites in this build (its sole callers
// are the invalid_argument record thunks sub_15196B8 / sub_15196C3 in the engine
// .text cluster).
void ResetLogicErrorRecord(void *obj);

// ResetLengthErrorRecord (0x401440) - the length_error-family record reset: the
// byte-identical twin of ResetLogicErrorRecord (0x401340). installs the
// logic_error vftable, frees a heap-grown nested string buffer (cap >= 0x10)
// through the heap table's free slot, resets the nested 28-byte string at
// this+8 to SSO (cap = 0x0F, len = 0, buffer[0] = 0), re-installs the
// stdext::exception vftable, and returns 0. thiscall (obj in ECX, no stack
// args, void result; plain retn); 56 bytes, not byte-identical (byte-identical
// twin of ResetLogicErrorRecord: the indirect heap-table free dispatch via
// dword_2075B24, and the high-VA logic_error vftable (0x1AE58D4,
// ??_7logic_error@std@@6B@) and stdext::exception vftable (0x1AE58A8,
// ??_7exception@stdext@@6B@), all not present in this build). No direct call
// sites in this build (its sole callers in the original are the 13
// "list<T> bad splice" writers in the engine .text cluster, each: build the
// record via InitLengthErrorObject, ThrowException, then reset it here).
void ResetLengthErrorRecord(void *obj);

// LogicErrorDeletingDtor (0x4013A0) - the logic_error-family deleting-destructor
// writer (the logic_error counterpart of BadAllocDeletingDtor 0x4011B0 /
// ExceptionDeletingDtor 0x401140): install the std::logic_error vftable, free a
// heap-grown nested string buffer (cap >= 0x10) through the heap table's free
// slot, reset the string to SSO (cap = 0x0F, len = 0, buffer[0] = 0),
// re-install the stdext::exception vftable, then free the object itself through
// the heap table's free slot when the free-flag bit is set, and return it.
// thiscall (obj in ECX, one stack arg -- the free flag; callee-cleanup retn 4,
// result in EAX); 81 bytes, not byte-identical (the indirect heap-table free
// dispatch, and the high-VA logic_error vftable (0x1AE58D4) and stdext::exception
// vftable (0x1AE58A8), both not present in this build). Byte-identical body to
// the length_error-family sibling LengthErrorDeletingDtor (0x401490). No direct call sites in this build
// (the sole references are the slot 0 of the logic_error and length_error
// vtables in the .rdata exception tables, which are not modeled).
void *LogicErrorDeletingDtor(void *obj, int freeIt);

// LengthErrorDeletingDtor (0x401490) - the length_error-family deleting-
// destructor writer (the length_error counterpart of LogicErrorDeletingDtor
// 0x4013A0): install the std::logic_error vftable, free a heap-grown nested
// string buffer (cap >= 0x10) through the heap table's free slot, reset the
// string to SSO (cap = 0x0F, len = 0, buffer[0] = 0), re-install the
// stdext::exception vftable, then free the object itself through the heap
// table's free slot when the free-flag bit is set, and return it. thiscall
// (obj in ECX, one stack arg -- the free flag; callee-cleanup retn 4, result
// in EAX); 81 bytes, not byte-identical (the indirect heap-table free
// dispatch, and the high-VA logic_error vftable (0x1AE58D4) and stdext::
// exception vftable (0x1AE58A8), both not present in this build). Byte-
// identical body to LogicErrorDeletingDtor (0x4013A0). No direct call sites
// in this build (the sole references are the slot 0 of the logic_error and
// length_error vtables in the .rdata exception tables, which are not
// modeled).
void *LengthErrorDeletingDtor(void *obj, int freeIt);

// ExceptionWhat (0x401380) - the what() accessor for the std-exception
// logic_error-family records: read the nested 28-byte string at this+8 (the
// F3NestedString layout InitLogicErrorObject seeds); when its cap (the dword
// at this+0x20) is below the heap threshold (0x10), the string is stored
// inline at this+0x0C (this+3) and this returns the inline buffer pointer;
// otherwise the string lives in a heap buffer at this+0x0C and this returns
// the heap pointer (*(this+3)). thiscall (obj in ECX, no stack args, result in
// EAX); 14 bytes, byte-identical naked asm (no calls, no absolute refs). No
// direct call sites in this build (its sole references are the four vftable
// slots for what() in the .rdata exception vtables, which are not modeled).
void *ExceptionWhat(void *obj);

// LogicErrorThrow (0x401390) - the logic_error-family exception-throw thunk
// (the logic_error counterpart of BadAllocThrow 0x4011A0 in the same
// engine-.text cluster): pushes the exception record (this) onto the stack
// and calls std::_Throw, which calls what() (the logic_error-family what()
// accessor -- ExceptionWhat above), logs "exception: <msg>" and _abort()s.
// thiscall (obj in ECX, no stack args, noreturn, void result); 6 bytes, not
// byte-identical (placement-dependent E8 call to std::_Throw (0x1519612),
// which is not modeled). No direct call sites in this build (the sole
// reference in the original is the .rdata exception-type table slot for the
// logic_error family, which is not modeled).
__declspec(noreturn) void LogicErrorThrow(void *obj);

// LengthErrorThrow (0x401480) - the length_error-family exception-throw thunk
// (the length_error counterpart of LogicErrorThrow 0x401390 in the same
// engine-.text cluster): pushes the exception record (this) onto the stack
// and calls std::_Throw, which calls what() (the length_error-family what()
// accessor -- ExceptionWhat above), logs "exception: <msg>" and _abort()s.
// thiscall (obj in ECX, no stack args, noreturn, void result); 6 bytes, not
// byte-identical (placement-dependent E8 call to std::_Throw (0x1519612),
// which is not modeled). The body is byte-identical to LogicErrorThrow
// (0x401390). No direct call sites in this build (the sole reference in the
// original is the .rdata exception-type table slot for the length_error
// family, which is not modeled).
__declspec(noreturn) void LengthErrorThrow(void *obj);

// SharedBufferAssign (0x403FE0) - assign (src, len) into the counted buffer at this_:
// frees any old payload, allocates a fresh aligned buffer, copies src,
// null-terminates and zeroes the trailing padding, updates length + capacity.
void SharedBufferAssign(F3SharedBuffer *this_, const char *src, unsigned int len);

// SharedBufferAssignWide (0x404CC0) - the wide-text counterpart of
// SharedBufferAssign: resize the block to hold len wide code units (no source
// copy): free the old payload, allocate (2*len+5)&~3 bytes, space-fill it,
// write the wide null terminator at code unit len, zero the trailing padding,
// and update capacity (aligned size XOR-merge, top bit preserved) and length
// (wide-char count). userpurge in the original (block in ESI, count in EAX).
void SharedBufferAssignWide(F3SharedBuffer *this_, unsigned int len);

// SharedBufferFree (0x403820) - release a counted buffer: free the payload, clear
// length, set the capacity flag, then free the control block itself.
void SharedBufferFree(F3SharedBuffer *this_);

// F3GameHeapUsePageHeap - debug-build diagnostic (NOT part of the original).
// Opt-in (env F3_PAGEHEAP, driven by main.cpp's EnablePageHeapIfRequested):
// create a dedicated heap with page heap enabled and re-point the engine heap
// table's alloc/free slots at it, so every game allocation gets a guard page
// and the corrupting write breaks at the moment it happens.  Without this the
// game heap is the CRT heap and page heap on GetProcessHeap() is a no-op.
void F3GameHeapUsePageHeap(void);

// SharedBufferCreate (0x1A01360) - allocate a fresh 16-byte counted buffer and
// fill it from (src, size): zero data/length/capacity, SharedBufferAssign the
// payload (size bytes, or the null-terminated length when size == -1), set the
// refcount to 1, and return the block (0 on OOM).
F3SharedBuffer *SharedBufferCreate(const char *src, int size);

// 0x2075C48 - global live-object count for the (ANSI) shared slots below (the
// IDA name is "Addend"): InitSharedSlot bumps it, ReleaseSharedSlot drops it;
// the worker ctor / dtor body do as well.
extern DWORD g_Addend;

// 0x2075C4C - the live-object count for the WIDE (WCHAR) shared-slot family
// (a second, separate counter from g_Addend). Bumped by the wide slot ctor
// (sub_19FF580) and the wide setters/cloner, dropped by
// ReleaseSharedSlotWide (0x19FFA70).
extern DWORD g_WideSlotCount;

// 0x1E2EEF4 - the current XLO device object (a vtable-backed pointer). The
// worker's device-creation path stores a real D3D9/XLO device here, and the
// per-frame render loop (gamemain.cpp) plus the XLO callbacks (xlo_device.cpp)
// all read it, so it must be a single engine-wide global. (Was a duplicated
// per-TU static in worker.cpp / gamemain.cpp / xlo_device.cpp, which meant a
// device written in one file was invisible to the others.)
extern void *g_dword_1E2EEF4;

// 0x2074540 - the built device (mirror of 1E2EEF4). The worker's device-build
// path stores the same device pointer here, and the per-frame graphics-state
// flush (FlushFrameStateBuffers, gamemain.cpp) dispatches the device vtable
// through it, so it must be a single engine-wide global.
extern DWORD g_dword_2074540;

// 0x1E2ED80 - the 56-byte (14 DWORD) XLO device-caps block (the D3DPRESENT_
// PARAMETERS handed to XLiveOnCreateDevice / XLiveOnResetDevice). Written by
// the device-build path (worker.cpp), read by the XLO callbacks.
extern DWORD g_dword_1E2ED80[14];

// 0x1DBD048 - the engine "ApplicationName" shared slot (F3SharedBuffer*).
// Written by the Lua builtins (SetApplicationName, luavm.cpp) and read by the
// frontend window-title path (gamemain.cpp) to build the worker window class
// name, so it must be a single engine-wide global. (Was a duplicated per-TU
// static, so a name set by Lua never reached the window-title code and the
// class name was empty.)
extern F3SharedBuffer *g_slot_1DBD048;

// InitSharedSlot (0x1A00C30) - construct a (null) shared slot and register it
// in the live-slot count. __thiscall in the original: the slot pointer is in
// ECX and is returned in EAX (no stack args). Declared here as a plain free
// function (the `obj` parameter is the slot pointer, the thiscall `this`),
// matching the project convention for non-byte-identical thiscall methods.
// The matching destructor is ReleaseSharedSlot (0x1A01320).
F3SharedBuffer ** InitSharedSlot(F3SharedBuffer **obj);

// InitSharedSlotWide (0x19FF580) - the null constructor of the WIDE (WCHAR)
// shared-slot family (the wide counterpart to InitSharedSlot, 0x1A00C30).
// Nulls the slot and registers it in the wide live-slot counter
// (g_WideSlotCount, 0x02075C4C). Matching destructor: ReleaseSharedSlotWide
// (0x19FFA70). Same thiscall convention as InitSharedSlot.
F3SharedBuffer ** InitSharedSlotWide(F3SharedBuffer **obj);

// ReleaseSharedSlot (0x1A01320) - the shared-slot destructor (counterpart to
// InitSharedSlot). Decrements the control block's refcount, frees the block
// via SharedBufferFree on zero, nulls the slot, and drops the global
// live-slot count (g_Addend). Returns the new g_Addend value.
long ReleaseSharedSlot(F3SharedBuffer **slot);

// ReleaseSharedSlotWide (0x19FFA70) - the destructor of the WIDE (WCHAR)
// shared-slot family (the counterpart to the wide ctor, sub_19FF580, and the
// wide analogue of ReleaseSharedSlot, 0x1A01320). Identical in behaviour to
// ReleaseSharedSlot except it drops the wide live-slot counter (g_WideSlotCount,
// 0x2075C4C) rather than g_Addend, and on zero refcount frees the block through
// the family's inline clone of SharedBufferFree (sub_404370, byte-identical to
// 0x403820) rather than SharedBufferFree itself. Decrements the block's
// refcount, frees on zero, nulls the slot, and returns the new counter value.
long ReleaseSharedSlotWide(F3SharedBuffer **slot);

// RefSharedSlot (0x1A012C0) - the ANSI shared-slot COPY constructor (the
// counterpart to InitSharedSlot's null-ctor and SetSharedSlot's assign).
// thiscall in the original (dst slot in ECX, src slot on the stack, retn 4);
// declared as a plain free function to match the project convention. Nulls the
// destination, registers it in the live-slot count (g_Addend), and when src is
// a different non-empty slot shares its block: copies the block pointer in and
// increments the block's refcount (at +12). Returns the destination slot.
F3SharedBuffer **RefSharedSlot(F3SharedBuffer **this_, F3SharedBuffer **src);

// SetSharedSlot (0x1A01CC0) - the general shared-slot setter (the generic core of
// SetSaveGamePath). thiscall in the original (slot in ECX, src + size on the
// stack, callee cleans via retn 8); declared as a plain free function here.
// Nulls the slot, bumps the live-slot count (g_Addend), builds a fresh counted
// buffer from (src, size) via SharedBufferCreate when src is non-empty, releases
// any old block the slot still holds, stores the new block, and returns the slot.
F3SharedBuffer **SetSharedSlot(F3SharedBuffer **obj, const char *src, int size);

// CopySharedSlotWide (0x19FFA20) - the copy constructor of the WIDE (WCHAR)
// shared-slot family (counterpart to the wide null-ctor, sub_19FF580, and the
// wide analogue of the ANSI copy, sub_1A012C0). thiscall in the original (slot
// in ECX, src on the stack, retn 4); declared as a plain free function here.
// Nulls the destination slot, registers it in the wide live-slot count
// (g_WideSlotCount, 0x2075C4C), and when src is a different non-empty slot,
// shares its block: copies the block pointer in and increments the block's
// refcount (at +12). Returns the destination slot. The sibling copy-assignment
// (sub_19FF9E0) is the same body minus the up-front null + counter bump.
F3SharedBuffer **CopySharedSlotWide(F3SharedBuffer **this_, F3SharedBuffer **src);

// GetLocalizedString (0x19FF570) - thiscall accessor for a per-LCID
// localized-string entry. obj points to a word holding the current-locale
// string pointer (a `const WCHAR **`); returns *that pointer (the wide string)
// when it is non-null, otherwise the empty default string (the original "Path"
// global at 0x01BDFD28). The entries come from the locale tables selected by
// GetLocaleEntry (0x6195C0). Pick the current locale's localized-string
// table entry for a given key. `key` is searched against the 9-entry key
// table (dword_1DBD2F4); on a match at index i, the current user locale
// (GetUserDefaultLCID) selects one of 13 per-LCID string tables and the
// function returns a pointer into that table at entry i (an `int *` / `DWORD *`).
// If the key is not present it returns the default entry table (dword_20B6078).
// The returned entry is a `const WCHAR **` consumed by GetLocalizedString
// (0x19FF570).
int *GetLocaleEntry(int key);

const WCHAR *GetLocalizedString(const WCHAR ***obj);

// Per-message localized-string ID keys for the "wrong executable" message box
// (title = g_dword_1DBD010, body = g_dword_1DBD014). Defined in common.cpp and
// populated by the LocaleInit static global constructor at startup (before
// main/WinMain), mirroring the original's static ctors sub_1A5B5F0/sub_1A5B620.
// See locale_static_ctor_callpath.md.
extern DWORD g_dword_1DBD010;   // 0x1DBD010: GUI_WRONG_EXECUTABLE_NAME
extern DWORD g_dword_1DBD014;   // 0x1DBD014: GUI_WRONG_EXECUTABLE_DESC

// Graphics globals shared between the video-options module (engine/gamemain.cpp,
// which owns the definitions) and the device module (engine/worker.cpp, the
// XLO device build path).  They sit at their original image VAs in the
// device/vtable cluster (0x01DB11F4 / 0x01DB12xx / 0x020FCAxx / 0x020FCBxx)
// and are referenced by both the surface-clear paths and the device
// create/teardown paths, so they live in one translation unit each but are
// visible to both.
extern DWORD g_dword_1D9AF60[0x200 * 28]; // 0x1D9AF60: texture source-descriptor table (0x70-byte rows, 110 valid)
extern DWORD g_qword_20FC928[2];   // 0x20FC928: the current display resolution (w, h)
extern BYTE  g_byte_2075F05;       // 0x2075F05: surface-creation flag (CreateXloDeviceFromAdapter Ex vs. classic)
extern int   g_dword_1E2ED7C;      // 0x1E2ED7C: frame-nesting counter (0x1E2ED7C)

// Refresh a CSurface wrapper's 5-word format block from a surface's description
// (engine/gamemain.cpp, sub_5A2EF0).  Shared so the device-build path can call
// it on the backbuffer surface.
DWORD QueryCsurfaceFormat(int *fmt, void *surface);

// GetSharedSlotWide (0x19FF560) - the wide-string getter for the WIDE (WCHAR)
// shared-slot family (the accessor counterpart to the wide null-ctor
// sub_19FF580, the wide copy ctor CopySharedSlotWide 0x19FFA20 and the wide
// dtor ReleaseSharedSlotWide 0x19FFA70). thiscall in the original (slot in
// ECX, no stack args, plain `retn`); declared as a plain free function here.
// `slot` is a pointer to a wide slot (an `F3SharedBuffer *` block whose data
// member is the wide string); returns block->data (the wide string) when the
// slot holds a block, otherwise the default empty wide string (the original
// "Path" global at 0x01BDFD28). Byte-identical body to GetLocalizedString
// (0x19FF570). Replaces the `sub_19FF560` no-op stub in RunFrontEnd (used to
// pull the four localized sign-in UI strings out of their wide slots for
// XShowMessageBoxUI).
const WCHAR *GetSharedSlotWide(F3SharedBuffer **slot);

#endif  // F3_COMMON_H
