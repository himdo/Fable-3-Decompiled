// Fable 3 — frontend run module (RunFrontEnd, 0x61CB70).
//
// RunFrontEnd is the big game start-up / frontend driver. GameThread
// constructs the 356-byte CGameEngine in place (CGameEngineCtor) and then
// calls RunFrontEnd(engine, arg). It:
//   - sets up the XNA notification listener, probes Steam ("Data/ThisIsSteam"),
//   - builds the CDiskFileWin32 / CAFile file objects and the locale message
//     string,
//   - dispatches the manager's "run the game" vtable slot with the parsed
//     command-line / locale arguments,
//   - drives the XNA sign-in / guide / message-box UI loop (skipped when the
//     user is already signed in),
//   - on success creates the render device + engine sub-objects, installs the
//     worker callbacks, loads the intro video, and starts the 3D thread.
//
// It is thiscall + `retn 4` in the original (obj in ECX, one int on the stack,
// result byte in AL). Declared here as a plain free function taking obj as its
// first parameter to match the project convention for non-byte-identical
// thiscall methods.
#ifndef F3_GAMEMAIN_H
#define F3_GAMEMAIN_H

#include "common/common.h"   // F3SharedBuffer

// char RunFrontEnd(void *obj, int arg)   (obj = the CGameEngine, 356 bytes)
char RunFrontEnd(void *obj, int arg);

// F3SharedBuffer **MakeAbnormalShutdownPath(F3SharedBuffer **obj)   (0x67C930)
// settings-directory slot + "abnormal_shutdown.tmp" (shared by the worker module)
F3SharedBuffer **MakeAbnormalShutdownPath(F3SharedBuffer **obj);

// 0x18EB1A0 - the 0x38-byte CS-guarded sorted map object's destructor (the
// counterpart of the static CSortedMapCtor, 0x18EADB0, in gamemain.cpp):
// DeleteCriticalSection at +0x20, the tree + sentinel destroy
// (SortedMapTreeDestroy, 0x578A40), and the owner-tag LHFree.
void CSortedMapDtor(void *obj);

// 0x18FA3E0 - the global manager object getter (dword_2075ED8; takes no
// argument in the original). Returns the 144-byte manager object built by
// CreateHeapManager (0x18FBD00).
void *GetHeapManager(void);

// 0x18FA3D0 - thiscall getter for the manager's +0x1C member (the 1-byte
// sound-system object). Declared as a plain free function here.
void *GetHeapManagerSlot1C(void *hm);

// 0x673C70 - 0x673C77 - the game tick-rate getter: returns the double at
// 0x1C94068 (the original's .data default 15.0), the value the Lua "Timing"
// table exposes as "GetTickRate" through the 0x6EEBA0 jmp thunk.  Returns in
// ST(0) like every x86 double; defined in gamemain_gui.cpp over the
// g_dbl_1C94068 global.
double GetTickRate(void);

// 0x760FA0 - the version table's first CGameVersion sub-object (CV1, +0x04)
// getter. The original is thiscall (obj in ECX); byte-identical naked this
// call, so obj must be staged in ECX at the call site (the declaration's
// obj parameter is unused). The CGameVersionCompare /
// CVersionTableBuildCoopDiffMessage / CGameVersionCopyFrom
// version-compare / copy family takes its result.
void *CVersionTableGetVersion1(void *obj);

// 0x760FC0 - the version-compare classifier (sub_1_760FB0): thiscall +
// retn 0Ch, obj (the CVersionTable) unused. flagA/flagB are the two
// versions' flag bytes; mode 0 (the field-0xF4 record gate's) returns 0
// only when the flags match and the two versions mutually cover each other's
// first section, 1 when the flags differ, 2 when the coverage fails. See
// engine/gamemain_package.cpp for the full 4-mode switch.
int CGameVersionCompare(void *obj, int mode, void *verA, void *verB);

// 0x72DC30 - the CGameVersion flag-byte getter (sub_72DC30, the +0x04 byte).
// Non-static: gamemain_gui.cpp's CVersionTableBuildCoopDiffMessage calls it.
int CGameVersionGetFlag(const void *obj);

// 0x72E2A0 - the mutual section-coverage check (sub_1_72E290): for every entry
// of other's first (mask 1) / second (mask 2) section that other's third
// section also lists, obj must list it in the matching section -- 1 when all
// entries are present. Non-static: gamemain_gui.cpp's
// CVersionTableBuildCoopDiffMessage calls it.
char CGameVersionCovers(void *obj, void *other, int mask);

// 0x72DDE0 - the first-section membership probe (sub_1_72DDD0). Non-static:
// gamemain_gui.cpp's CVersionTableBuildCoopDiffMessage calls it.
char CGameVersionFirstSectionHas(void *obj, int id);

// 0x59C860 - the 28-byte entry-array dtor (F3EntryArrayReset + the sentinel
// free; the caller frees the obj+0 wrapper node through LHFree). Non-static:
// gamemain_gui.cpp's CVersionTableBuildCoopDiffMessage calls it.
void F3EntryArrayDtor(void *obj);

// 0x488480 - the empty 7-word entry-array ctor (sub_1_488470): the
// F3EntryArrayCtor wrapper node + self-linked sentinel + zero count, without
// the source-section copy. engine/gamemain_package.cpp.
void F3EntryArrayInit(void *obj);

// 0x7619E0 - the first-section diff collector (sub_1_7619D0, __stdcall +
// retn 0Ch): copies a1's first section (a1+8) into a temporary entry array
// and appends to out (the F3EntryArray -- see gamemain_internal.h) every id
// a1 lists in its first section but a2 does not, when either side's third
// section lists it; returns the appended count. Non-static: gamemain_gui.cpp's
// CVersionTableBuildCoopDiffMessage calls it twice.
int F3VersionSectionDiff(void *a1, void *a2, void *out);

// 0x1A01270 - copy-assign one shared slot onto another with refcounting
// (this / src are both the addresses of F3SharedBuffer * fields).
F3SharedBuffer **CopySharedSlot(F3SharedBuffer **thisSlot, F3SharedBuffer **srcSlot);

// 0x79F180 - the 16-byte inner-slot reinit-then-assign (GuiInnerSlotReinitAssign,
// sub_1_79F170).  Declared here so luavm.cpp's LuaValueSlotAssign (sub_1_630C80)
// can reinit-assign a freshly LHAlloc'd slot.
void GuiInnerSlotReinitAssign(void *obj, const void *src);

// 0x1A02260 - concat two source slots into a fresh dst (zero dst, g_Addend++,
// copy src1, append src2; returns the dst slot address).  cdecl.
F3SharedBuffer **SharedSlotConcat(F3SharedBuffer **dst, F3SharedBuffer **src1, F3SharedBuffer **src2);

// 0x1A15800 - CRC-32 (the reflected 0xEDB88320 table) of a shared slot's
// C string (data / length); an empty / null slot hashes the empty string
// (the seed is returned unchanged).  cdecl + retn 8.  Exposed for the
// material-parameter store cluster (engine/luavm.cpp).
unsigned int SharedSlotCrc32(F3SharedBuffer **slot, unsigned int seed);

// 0x19FFAB0 - build a fresh ANSI slot from the low byte of each wide code
// unit of the source wide block and store it in the out slot.
F3SharedBuffer **AnsiFromWideSlot(F3SharedBuffer **wide, F3SharedBuffer **out);

// ============================================================
//  F3WString -- the 36-byte front-end wide path string (the MSVC
//  basic_string<wchar_t, 2> layout + two extra zeroed dwords) that the
//  front-end path-string methods operate on (sub_435C10 = F3WStringAssign
//  assign, sub_4358A0 = F3WStringFromAnsi, sub_4357C0 =
//  F3WStringNormalizeSeparators, sub_436BA0 = F3WStringNormalize):
//    +0    d0 (low word zeroed by the reset idiom)
//    +4    SSO buffer (8 wchars) / heap pointer
//    +20   wchar length
//    +24   capacity ( < 8 => SSO )
//    +28 / +32  extra zeroed words (the wide-hash cache uses +28)
// ============================================================
typedef struct F3WString
{
    DWORD   d0;
    union { wchar_t buf[8]; DWORD ptr; } u;
    DWORD   len;
    DWORD   cap;
    DWORD   e1, e2;
} F3WString;

// sub_4358A0 (0x4358A0 - 0x43593D) -- build the 36-byte front-end wide path
// string from an ANSI string: reset the SSO layout, mbstowcs the whole source
// into a 0x801-wchar stack buffer, assign (src, wcslen) through sub_435C10,
// then the sub_4357C0 separator pass ('/' -> '\\'). The original is a
// thiscall + retn 4 hybrid (the string in ECX, the ANSI buffer on the stack)
// that returns this; here a plain two-arg free function per the project
// convention. [NOT byte-identical] placement-dependent (the CRT _mbstowcs_s /
// __alloca_probe / __security_check_cookie slots and the sub_435C10 /
// sub_4357C0 relative calls). Exposed for the CLuaManager serialise-script
// path (engine/luavm.cpp, CLuaManagerImplRunSerialiseScript).
F3WString *F3WStringFromAnsi(F3WString *obj, const char *src);

// sub_56DFD0 (0x56DFD0 - 0x56E023) -- GetWideStringHash: the cached FNV
// 32-bit hash of the wide string's data (seed 0x811C9DC5; per 16-bit unit
// h = (h * 0x1000193) ^ low byte, through sub_56DFA0), stored in the string's
// own +28 word (e1). thiscall in the original (the string in ECX); declared
// as a free function per the project convention. [NOT byte-identical]
// placement-dependent (the _wcsnlen IAT slot + the F3FnvHash relative call).
// Exposed for the CLuaManager serialise-script path (engine/luavm.cpp) and
// the CWin32FileSystem verbose open log / failure report (engine/gamemain.cpp).
int GetWideStringHash(F3WString *s);

// sub_1A02200 (0x1A02200 - 0x1A02228) -- set dst to a literal, then append
// src: SetSharedSlot(dst, lit, -1) followed by SharedSlotAppendSlot(dst, src);
// returns dst. cdecl. The two-arg sibling of the already-exposed
// SharedSlotConcat (0x1A02260, slot + slot). [NOT byte-identical]
// placement-dependent (relative calls to SetSharedSlot / SharedSlotAppendSlot).
// Exposed for the CLuaManager serialise-script path (engine/luavm.cpp).
F3SharedBuffer **SharedSlotConcatLiteral(F3SharedBuffer **dst, const char *lit, F3SharedBuffer **src);

// LegacyFileCtor (0x17FE870 - 0x17FE8A5) -- the LHSFS::CLegacyFile ctor over a
// 16-byte block (vtable + shared slot + two zeroed words) followed by the
// CLegacyFileOpen open-setup over the path slot (CLegacyFileOpen: private
// lowercased path block, prefix check + substring rebuild, one-time atexit
// registration, lazy 48-byte file-system wrapper, vt[4] open, file+8 store).
//  thiscall in the original (the block in ECX, the slot address + mode +
// flags on the stack); declared as a plain free function per the project
// convention.
void *LegacyFileCtor(void *obj, F3SharedBuffer **slot, int a3, int a4);

// sub_17FDC30 (0x17FDC30 - 0x17FDC39) -- is the legacy file's +8 file slot
// set (did the open succeed)?
int LegacyFileHasData(const void *obj);

// sub_17FDC40 (0x17FDC40 - 0x17FDC5C) -- the LHSFS::CLegacyMemoryFile's
// initialisation step (no open-setup): store the CLegacyMemoryFile vtable,
// run the wide null-ctor on the +4 path slot, zero the +8 file handle, and
// return the object.  Declared for the Lua-module error report
// (engine/luavm.cpp -- LogScriptError).
void *CLegacyMemoryFileCtorInit(void *obj);

// CLegacyMemoryFileOpen (sub_17FE290) -- the CLegacyMemoryFile open-setup
// (private lowercased path block, prefix check + substring rebuild, lazy
// file-system wrapper, vt[4] open, file+8 store).  Exposed for the Lua-
// module error report (engine/luavm.cpp -- LogScriptError).
int CLegacyMemoryFileOpen(void *obj, F3SharedBuffer **slot, int mode, int a4);

// CLegacyMemoryFileReleaseInnerStream (sub_17FDD60) -- the CLegacyMemoryFile
// vtable slot 10: release the +8 inner file's stream member and return
// whether the inner buffer-start word (+0x0C) is non-zero.  Exposed for the
// Lua-module error report (engine/luavm.cpp -- LogScriptError).  WINAPI
// (crash #26): the FileDataInputStreamDtor vt[10] dispatch pushes the object,
// so the body must clean the one stack argument.
int WINAPI CLegacyMemoryFileReleaseInnerStream(void *obj);

// CLegacyMemoryFileGetLength (sub_17FDD50) -- the CLegacyMemoryFile vtable
// slot 9: tail-dispatch the +8 inner file's vtable slot 7 (the length).
// Exposed for the Lua-module error report (engine/luavm.cpp --
// LogScriptError).
int CLegacyMemoryFileGetLength(void *obj);

// CLegacyMemoryFileGetCounter (sub_17FDD40) -- the CLegacyMemoryFile vtable
// slot 7: when the +8 file handle is non-null return the +0xC extra counter,
// else 0.  Exposed for the chapter-save check (engine/gamemain_gui.cpp --
// ChapterSaveCheck).
int CLegacyMemoryFileGetCounter(void *obj);

// MemoryFileReleaseStreamMember (sub_18A8C30) -- the LHVFS::CMemoryFile's
// +0x24 stream-member release: guard the +0x28 critical section, dispatch
// the stream member's vtable slot 4 / slot 2 (or zero the +0x0C / +0x10
// fields), write the +0x0C / +0x10 words into the caller's buffer, and
// return it.  Exposed for the Lua-module error report (engine/luavm.cpp --
// LogScriptError) via the sub_17FDD90 helper.
DWORD *MemoryFileReleaseStreamMember(void *obj, DWORD *buf);

// sub_17FDE20 (0x17FDE20 - 0x17FDE5D) -- the LHSFS::CLegacyMemoryFile dtor:
// re-store the vtable, release the +8 file handle through vtable slot 2,
// null +8, release the +4 wide path slot (ReleaseSharedSlotWide), swap the
// vtable to LHFile::CAFile, and return the ReleaseSharedSlotWide result.
// Exposed for the Lua-module error report (engine/luavm.cpp --
// LogScriptError).
LONG ReleaseLegacyMemoryFile(void *obj);

// LegacyFileDtor (0x17FD970 - 0x17FD9A7) -- the LHSFS::CLegacyFile dtor
// (release +0xC / +8, release the shared slot, reset the vtable to
// LHFile::CAFile).  Returns the slot release's new g_Addend count.
long LegacyFileDtor(void *obj);

//  The 24-byte LHXML::CXMLReadStream / CXMLWriteStream stack object.
//  (sub_17DAA00 base ctor / sub_17DAA20 base dtor). The stream's vtable is a
//  placeholder in this build (the LHXML parse is a remaining stub), so the
//  dispatch slots are never actually used.
typedef struct F3XmlStream
{
    void *   vtable;      // +0x00
    DWORD    flags;       // +0x04: 0x8000 (the base ctor)
    DWORD *  fileBuf;     // +0x08: the 8-byte {0, 4096-byte buffer} block
    DWORD    section;     // +0x0C: the current section node
    DWORD    sectionInfo; // +0x10
    BYTE     sectionFound;// +0x14 (byte 20)
    BYTE     pad[3];      // +0x15..+0x17
} F3XmlStream;             // 24 bytes

//  The 52-byte LHXML::CXMLParser / CXMLDocumentParser stack object that
//  XmlParseEntryBlock (sub_17E69D0) builds.  CXMLParserCtor (sub_17E5370)
//  installs the 0x1BC5B80 CXMLParser vftable and XmlParseEntryBlock overrides
//  it with the 0x1BC5C54 CXMLDocumentParser one.
//
//  records[0..5] (the 24-byte block at +0x1C) is the 28-byte element-record
//  vector: records[0] is the self-ref cell CXMLParserCtor allocates with
//  LHAlloc(4) (the cell points back at +0x1C), records[3..5] are the
//  { data, end, capacity-end } triple that VecBlockFree28A (sub_17E1260)
//  tears down on the way out of XmlParseEntryBlock.
typedef struct F3XmlParser
{
    void   *vftable;      // +0x00
    void   *manager;      // +0x04: the LHXML string manager (sub_17FCFA0)
    DWORD   name;         // +0x08: the current element-name handle
    DWORD   name2;        // +0x0C: the second (pending) name handle
    BYTE    flag;         // +0x10: the cdata / quote-mode byte (sub_17E4EB0 / sub_17E4EC0)
    BYTE    pad0[3];      // +0x11..+0x13
    DWORD   errors;       // +0x14: the parser error counter
    DWORD   spare;        // +0x18
    DWORD   records[6];   // +0x1C: the 28-byte element-record vector block
} F3XmlParser;            // 52 bytes

// ============================================================
//  Accessibility settings (defined in gamemain.cpp next to the
//  CXMLReadStream / shared-slot helpers it is built from).
// ============================================================

// 0x1DBE2F0 - the settings-directory shared slot (F3SharedBuffer*): .bss
// (starts null), the base slot of every settings-file path builder (defined
// in gamemain.cpp). Exposed for SaveSettingsBeforeExit (worker.cpp), which
// rebuilds the AccessibilitySettings.xml path against it.
extern F3SharedBuffer *g_dword_1DBE2F0;

// sub_1A01880 (0x1A01880 - 0x1A01934) -- append (or create) a string on a
// shared slot (defined in gamemain.cpp). Exposed for SaveSettingsBeforeExit
// (worker.cpp).
void AppendSharedSlot(F3SharedBuffer **slot, const char *src);

// SharedFileExists (0x18B0F30 - 0x18B0F98) -- "is the (resolved) path of
// this shared slot an existing, non-directory file?" (defined in
// gamemain.cpp). Exposed for SaveSettingsBeforeExit (worker.cpp).
int SharedFileExists(F3SharedBuffer **obj);

// DeleteSharedFile (0x18B0420 - 0x18B0494) -- "delete the (resolved) path of
// this shared slot": resolve through the path resolver (sub_18AFB90),
// DeleteFileA the resolved text (the CWD -- a directory, so the delete always
// fails), release the local block and g_Addend on both branches, and return
// DeleteFileA's 1/0 result (defined in gamemain.cpp).
int DeleteSharedFile(F3SharedBuffer **slot);

// InitAccessibilitySettings (0x18F72B0 - 0x18F7455) -- the
// accessibility-settings start-up load (snapshot the three system parameters
// it may override, apply the saved overrides from AccessibilitySettings.xml
// when present, run SaveSettingsBeforeExit). Called from
// CWorkerWin32_RunGame (worker.cpp). Returns 0 when the file was processed,
// else the live-slot counter value of the existence-check release.
LONG InitAccessibilitySettings(void);

// SaveSettingsBeforeExit (0x18F71E0 - 0x18F72AC) -- restore the three system
// parameters snapshotted at start-up, then delete AccessibilitySettings.xml
// from the settings directory when present (DeleteSharedFile) -- defined in
// worker.cpp, the CWorkerWin32 module; also called by InitAccessibilitySettings
// here.
LONG SaveSettingsBeforeExit(void);

// 0x1D9E18C / 0x1D9E194 / 0x1D9E19C: the system-parameter snapshot globals
// (defined in gamemain.cpp). g_dword_1D9E18C / g_dword_1D9E194 are the
// SPI_GETHIDCONFIRM / SPI_GETKEYBOARDSPEED snapshot values; g_byte_1D9E19C is
// the 24-byte SPI_GETKEYBOARDDelay block. SaveSettingsBeforeExit
// (worker.cpp) restores from them.
extern DWORD g_dword_1D9E18C;
extern DWORD g_dword_1D9E194;
extern BYTE  g_byte_1D9E19C[24];

// 0x1D9E190 / 0x1D9E198 / 0x1D9E1A0: the accessibility-setting values loaded
// from AccessibilitySettings.xml (defined in gamemain.cpp). The binary treats
// all three as DOWRDs -- the low bit of each is tested by
// ApplyDisplaySettings before the restore parameters are (re)applied;
// byte_1D9E19C+4 == 0x1D9E1A0 (the third loaded value).
extern DWORD g_dword_1D9E190;
extern DWORD g_dword_1D9E198;
extern DWORD g_dword_1D9E1A0;

// 0x20FC8D8 / 0x20FC8DC / 0x20FC8E0 / 0x20FC8E4: the empty-by-default
// section-name and three element-name slots (F3SharedBuffer*). The section
// name slot (dword_20FC8D8) selects the section the write stream enters;
// the three element-name slots name the three values read back through the
// stream. Defined in gamemain.cpp next to the accessibility globals.
extern F3SharedBuffer *g_dword_20FC8D8;
extern F3SharedBuffer *g_dword_20FC8DC;
extern F3SharedBuffer *g_dword_20FC8E0;
extern F3SharedBuffer *g_dword_20FC8E4;

// ─── Write-side stream helpers (defined in gamemain.cpp) ───
// CXMLWriteStreamCtor (0x17DB800) -- the 24-byte write-stream ctor.
void CXMLWriteStreamCtor(F3XmlStream *obj);

// CXMLWriteStreamDtor (0x17DB830) -- the write-stream dtor; returns the
// LHXML teardown's result (the XmlBlockTeardown chain runs for real here --
// XmlTeardownChildChain / XmlAttrChainTeardown / XmlChildChainFree, with the
// individual pool-node heap frees skipped -- so the return is 0).
int CXMLWriteStreamDtor(F3XmlStream *obj);

// WriteStreamEnterElement (0x17DAC00 - 0x17DAC73, the write-stream vtable[1]
// slot) -- enter the named element on the stream. Allocates the 8-byte
// file block (InitXmlFileBlock), allocates the element node from the 4096-byte
// chunk pool (XmlNodeAlloc over XmlPoolAlloc / XmlChunkArrayEnsure), inserts
// it into the current section (XmlInsertNodeIntoSection) or stores it in the
// file block (XmlBlockStoreNode, which tears down the previous tree via the
// XmlBlockTeardown chain -- XmlTeardownChildChain / XmlAttrChainTeardown /
// XmlAttrChainFree / XmlChildChainFree, all reproduced except the individual
// pool-node heap frees), and returns 1. The write-side value-writer slots
// (vt[5] / vt[8] / vt[9]) are no-op stubs, so no values are serialized and the
// file gets only the XML prologue (the LHXML serializer is a remaining stub).
char WriteStreamEnterElement(void *stream, const char *name);

// sub_17DAC80 (0x17DAC80 - 0x17DAC89) -- the write-stream advance: the
// stream's current section node is replaced by the node's +0x10 word and the
// previous section is returned (the writer-side analogue of XmlAdvance,
// 0x17DC3A0). __thiscall in the original (stream in ECX, plain `ret`);
// declared as a plain free function in gamemain.cpp ([NOT byte-identical]).
int __fastcall  WriteXmlStreamAdvance(F3XmlStream *obj, int /*edx_unused*/);

// WriteXmlStreamToFile (0x17DB2C0) -- serialize the write stream to a file.
// The LHXML serializer is a remaining stub, so the file gets only the XML
// prologue.
void WriteXmlStreamToFile(F3XmlStream *obj, const char *fileName);

// EnsureParentDirectory (0x18B1360) -- make the directory tree of this path
// slot exist (resolve, split, compose, recreate recursively).
int EnsureParentDirectory(F3SharedBuffer **pathSlot);

// ReadXmlNamedValue (0x18F6600) -- enter the named section of the stream and
// read its value into *out (0 when the named section is not found).
DWORD ReadXmlNamedValue(F3SharedBuffer **nameSlot, F3XmlStream *stream, DWORD *out);

// ============================================================
//  F3OptionMap -- the 24-byte option-map tree node + the 32-byte
//  option-map object (the red-black tree backing each option map: the
//  video-options triple in gamemain.cpp is three of them side by side,
//  and CNetSaveGameCtor (gamethread.cpp) builds the CNetSaveGame +0x08
//  detail-option map from it).
// ============================================================
typedef struct F3OptionNode
{
    F3OptionNode *    link0;    // +0x00
    F3OptionNode *    link1;    // +0x04
    F3OptionNode *    link2;    // +0x08
    F3SharedBuffer *  key;      // +0x0C: the 16-byte key block (a ref)
    DWORD             keyLen;   // +0x10
    BYTE              color;    // +0x14 (byte 20)
    BYTE              leaf;     // +0x15 (byte 21)
    BYTE              pad22;    // +0x16
    BYTE              pad23;    // +0x17
} F3OptionNode;               // 24 bytes

typedef struct F3OptionMap
{
    DWORD *       wrapper;    // +0x00: the 4-byte heap block { &obj }
    DWORD         pad[5];     // +0x04..+0x17: untouched by the ctor / copy
    F3OptionNode *root;       // +0x18: the sentinel node
    DWORD         count;      // +0x1C: the element count
} F3OptionMap;                // 32 bytes

//  The 8-byte {wrapper, node} pair the option tree's iterator / result
//  helpers thread through (the original passes these as two adjacent stack
//  words): the insert results carry the map's wrapper block plus the
//  inserted / found node, and OptionPairPredecessor / OptionPairSuccessor
//  walk the pair's node in place (the wrapper word is validated non-null).
typedef struct F3OptionPair
{
    DWORD         *wrapper;   // +0x00: the map's wrapper block
    F3OptionNode  *node;      // +0x04: the node
} F3OptionPair;               // 8 bytes

//  DetailOptionSearchInsert's result: the pair above plus the inserted flag
//  (1 = a fresh node was built, 0 = the search hit an existing node).
typedef struct F3OptionInsertResult
{
    DWORD         *wrapper;   // +0x00
    F3OptionNode  *node;      // +0x04
    BYTE           inserted;  // +0x08
} F3OptionInsertResult;       // 12 bytes (16 with padding)

// InitDetailOptionMap (sub_40E830) -- the 32-byte option-map ctor (the
// 4-byte head { &obj } + the 24-byte self-linked sentinel; the (a2, a3)
// args are dead in the original). Defined in gamemain.cpp (formerly
// static; exposed for CNetSaveGameCtor in gamethread.cpp).
void InitDetailOptionMap(F3OptionMap *obj, void *a2, void *a3);

// 0x412C40 - 0x412CA0 - the masked float-quad dot product (IDA sub_1_412C30 ->
// VecDotProductXYZ): a[0..2]*b[0..2] summed (lane 3 is masked out by the
// 0x1BD16C0 (1,1,1,0) selector), returned as the float in xmm0.  The engine's
// length-squared leaf (754 call sites in 546 caller functions binary-wide;
// sub_1_412C90 is its sqrt and sub_1_412D10 its normalize).  Defined in
// gamemain_gui.cpp next to the
// other 0x412xxx vector leaves (F3SqrtFloat / FloatAsDouble / VecLane*Double).
float VecDotProductXYZ(const float *a, const float *b);

#endif  // F3_GAMEMAIN_H
