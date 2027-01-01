// Fable 3 -- XLip (lip-sync) culture / component system (engine/XLip.cpp).
//
// Public declarations for the XLip module and for the small set of
// engine-local shared-slot helpers the module shares with gamemain.cpp
// (the helpers keep their definitions in gamemain.cpp and are exposed
// here with external linkage).
#ifndef F3_XLIP_H
#define F3_XLIP_H

#include "common/common.h"   // F3SharedBuffer

// ============================================================
//  F3AString -- the 28-byte front-end ANSI string (the sub_402F00 family,
//  the MSVC basic_string<char, 16-byte-SSO> layout).  Defined in XLip.cpp
//  (the Fable 3 decompile keeps the definitions in the XLip module, from
//  which they moved out of gamemain.cpp) and shared by the VFS config and
//  file-provider code in gamemain.cpp:
//    +0    d0 (untouched by assign / dtor)
//    +4    SSO buffer (16 chars) / heap pointer
//    +20   char length
//    +24   capacity ( < 16 => SSO )
// ============================================================
typedef struct F3AString
{
    DWORD   d0;
    union { char buf[16]; DWORD ptr; } u;
    DWORD   len;
    DWORD   cap;
} F3AString;

// default SSO ctor (the original zeroes the capacity, length and buffer[0],
// leaving d0 as-is): cap = 15, len = 0, buffer[0] = 0.
void F3AStringReset(F3AString *s);

// F3AStringAssign (sub_402F00, 0x402F00 - 0x402F70) -- basic_string<char>::
// assign(src, len): thiscall, returns the string.
F3AString *F3AStringAssign(F3AString *s, const char *src, unsigned int len);

// sub_50AD00 (the append variant of the F3AString family, the same
// growth / null-terminate semantics as F3AStringAssign): append (src, len)
// to the string's current contents.  SSO: copy in place past the current
// len; heap: reallocate newLen + 1 bytes, copy the old data, free the old
// buffer, and null-terminate.  Returns the string (this).
F3AString *F3AStringAppend(F3AString *s, const char *src, unsigned int len);

// the "if (cap >= 16) LHFree(heap ptr)" dtor idiom.
void F3AStringFree(F3AString *s);

// ============================================================
//  Engine-local shared-slot helpers (definitions stay in gamemain.cpp,
//  exposed to the XLip module with external linkage).
// ============================================================

// sub_1A012C0 (0x1A012C0 - 0x1A0131C): take a ref of the source slot's block
// (the engine-local copy in gamemain.cpp; the common.cpp RefSharedSlot keeps
// its own name).
F3SharedBuffer **EngRefSharedSlot(F3SharedBuffer **dst, F3SharedBuffer **src);

// Ref the base slot into dst (EngRefSharedSlot), then append the literal
// filename (AppendSharedSlot), so dst = base + name as a shared string.
F3SharedBuffer **MakeSettingsFilePath(F3SharedBuffer **dst, F3SharedBuffer **base,
                                      const char *name);

// sub_1A00C20 (0x1A00C20 - 0x1A00C2F): the C string of a shared slot.
const char *GetSlotString(F3SharedBuffer **slot);

// no-op stand-in for the CRT's __invalid_parameter_noinfo() (kept executable
// without the msvcrt import).
void F3InvalidParam(void);

// sub_1801C20 (0x1801C20 - 0x1801C70): the global file-subsystem object
// getter (obj unused).
void *GetFileSubsystem(void *obj);

// sub_718140 (0x718140 - 0x7181EC): release the leftover "lip%u" culture
// file entries (the dword_1DC27F8 count).  cdecl, plain retn; exported
// here for the package-import cluster.
int ReleaseLipCultures(void);

// sub_17CA260 (0x17CA260 - 0x17CA3FB): release the lip culture runtime --
// the teardown counterpart of InitLipRuntime (sub_17CA130): releases the
// tagged FS roots, the roots / component / language / task containers and
// the culture maps, frees the default-params object and clears the
// byte_1E2C6B4 init flag.  cdecl, plain retn.  (XLip.cpp; tail-jumped to by
// ReleaseLipSystem, sub_718C50, in gamethread.cpp.)
void ReleaseLipRuntime(void);

// 0x718690 - 0x718BCC: register the game's standard asset packages into the
// language / VFS resource table (called from InitLipCultures).
int RegisterStandardAssets(void);

// sub_717D60 (0x717D60 - 0x717DF2): resolve a lip component slot's relative
// path and publish it into the out slot (XLip.cpp).  cdecl: (compSlot,
// outSlot); returns 1 on success, 0 when the path did not resolve.  Made
// non-static for RegisterAssetLanguages (sub_718250) in engine/gamemain.cpp.
char ResolveLipComponentSlotPath(F3SharedBuffer **compSlot, F3SharedBuffer **outSlot);

// 0x1DC27EC / 0x1DC27F0 -- the culture name array (96 bytes per entry, the
// 85-byte NUL-terminated name at +0 of each entry) and its count, built by
// InitLipCultures (XLip.cpp).  Read by RegisterAssetLanguages (sub_718250) in
// engine/gamemain.cpp to register the per-culture asset variants.
extern DWORD g_dword_1DC27EC;
extern DWORD g_dword_1DC27F0;

// ============================================================
//  The 24-byte shared-slot vector (the sub_488910 push_back family).
//  Defined in XLip.cpp; the typedef and the push helper are exposed here
//  because the GUI root-slot cluster (ManagerTickB's GuiRootSlotVecPushA,
//  sub_1_D9B720 -- the `add ecx,0x10 / jmp sub_488910` forwarder) pushes
//  into the same vector type embedded in the root-slot block:
//  +0x00 a 4-byte LHAlloc'd owner block that points back at the vector
//  itself, two spare words, then begin / end / alloc-end over 4-byte
//  F3SharedBuffer slots.  Size = (end - begin) / 4.
// ============================================================
typedef struct F3SharedSlotVec
{
    void *              owner;
    DWORD               spare0;
    DWORD               spare1;
    F3SharedBuffer    **begin;
    F3SharedBuffer    **end;
    F3SharedBuffer    **allocEnd;
} F3SharedSlotVec;

// sub_488910 (0x488910 - 0x48896E) -- the vector push_back (thiscall +
// retn 4): refs the source slot into the next element when the vector has
// capacity, otherwise grows through the sub_489460 chain.  Definition stays
// in XLip.cpp; exposed here for the GUI root-slot cluster.
void SharedSlotVecPush(F3SharedSlotVec *vec, F3SharedBuffer **src);

// ============================================================
//  The XLip module's public entry point.
// ============================================================

// sub_719770 (0x719770 - 0x7199FB): the lip-sync culture / component system
// init, called once by RunFrontEnd right after the engine member 0x98 sorted
// map is built.  (XLip.cpp)
long InitLipCultures(void);

#endif  // F3_XLIP_H
