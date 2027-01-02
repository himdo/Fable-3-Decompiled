// gamemain_internal.h - internal declarations for the gamemain.cpp split
// (auto-generated). Do not include from external modules; gamemain.h is
// the public API.

#ifndef GAMEMAIN_INTERNAL_H
#define GAMEMAIN_INTERNAL_H

#include "gamemain.h"
#include "common/common.h"

// F3_VT(OBJ): read OBJ vtable (the first word) as a void ** so its slots
// can be indexed. (OBJ is a class instance pointer.)
//
// The single-argument AddRef/Release slots (vt[1] / vt[2]) are stdcall
// `retn 4` in the original (the callee pops its own stack argument), so
// call them through a `void (WINAPI *)(void *)` cast -- a plain
// `void (*)(void *)` cast makes the caller `add esp,4` as well and the
// stack drifts +4 per call, which smashes any esp-relative local read
// afterwards (the InitFrontendData exeDir-slot bug).
#define F3_VT(OBJ) ((void **)(*(void **)(OBJ)))

typedef int (__cdecl *F3XmlReportHandler)(char *message);

struct CDiskFileWin32
{
    const void *      vtable;      // +0x00
    int               mode;        // +0x04
    DWORD             position;    // +0x08
    DWORD             size;        // +0x0C
    HANDLE            handle;      // +0x10
    DWORD             openFlag;    // +0x14 (byte 0 = is-open)
    const char *      fileName;    // +0x18 (the C string filename)
};

// The CXMLReadStream vtable slots the option readers dispatch through.
// The slots the LHXML value-readers dispatch through (vt[1] enterElement,
// vt[5] readBool, vt[8] readInt2, vt[9] readInt) are installed as stubs in
// this build (the LHXML parse is a remaining stub, so no element is ever
// current and the value readers are only reachable when the parse works).
typedef struct F3CXMLReadStreamVT
{
    void *vt0;
    char (*enterElement)(void *stream, const char *name);
    void *vt2;
    void (__thiscall *nextSibling)(void *stream);
    void (*readPath)(void *stream, void *out);
    void (__thiscall *readBool)(void *stream, BYTE *out);
    void *vt6;
    void (*readFloat)(void *stream, float *out);
    void (*readInt2)(void *stream, int *out);
    void (*readInt)(void *stream, int *out);
    void *vt10[10];
    void *(*currentNode)(void *stream);
} F3CXMLReadStreamVT;

// The 12-byte reader region: the 4-byte key slot + the 8-byte interned
// string object (the original's var_C + var_8 pair).
typedef struct F3OptionReaderRegion
{
    F3SharedBuffer *block;    // +0: the key slot
    DWORD           pathObj[2]; // +4: the interned-string object
} F3OptionReaderRegion;

// ============================================================
//  Saved video-options values (LoadVideoOptionsValues, 0x775D10)
//
//  The user's saved video settings live in VideoOptions.xml (the path slot
//  MakeVideoOptionsPath built above). LoadVideoOptionsValues fills a 52-byte
//  options record with the defaults (InitVideoOptionsDefaults, 0x19E1380),
//  opens the file in a 24-byte stack CXMLReadStream, and reads the
//  "VideoOptions" element's fields in (ReadVideoOptionsValues, 0x775A60):
//  Version, AdapterOrdinal, ScreenResolutionX / Y, Fullscreen, VSync, the
//  eight TextureDetail .. DrawDistance values, and Calibrated. A silent
//  report handler (nullsub_33) is installed for the duration of the read.
// ============================================================

// The 52-byte saved video-options record (RunFrontEnd's v103..v106 local).
typedef struct F3VideoOptions
{
    DWORD  adapterOrdinal;     // +0x00
    DWORD  screenResolutionX;  // +0x04
    DWORD  screenResolutionY;  // +0x08
    BYTE   fullscreen;         // +0x0C
    BYTE   pad[3];
    DWORD  detail[8];          // +0x10..+0x2F: Texture / Model / Water / Shadow /
                               //      Effects / Environment / Tree / DrawDistance
    BYTE   vsync;              // +0x30
    BYTE   calibrated;         // +0x31
    BYTE   pad2[2];
} F3VideoOptions;              // 52 bytes

// The 16-byte hash-table header: [0] the (unused here) CStringHashMap
// vftable, [1] the capacity (in buckets), [2] the buffer (array of
// string-node pointers), [3] the number of interned strings.
typedef struct {
    unsigned int vftable;
    unsigned int capacity;
    unsigned int buffer;
    unsigned int count;
} XmlStringTable;

// 0x211A408: the frontend graphics-entity OBJECT pool.  Each object is
// 0x2008 (8200) bytes: a list of 1024 {ptr, key} entries at +0x0000, the
// mask-source word at +0x2000 and the running entry count at +0x2004.
// RegisterGraphicsEntities (0x18D04D0) appends each freshly-registered
// descriptor to the per-object list.  The descriptor index bytes reference
// only objects 0..2, but the index is a full byte so 256 objects are kept to
// cover the whole space (matches the original 8200-byte stride indexing).
struct F3GraphicsEntityObj
{
    DWORD list[2048];  // +0x0000: 1024 x {ptr, key}
    DWORD maskSrc;     // +0x2000: mask source OR'd into the descriptor mask
    DWORD count;       // +0x2004: number of registered {ptr,key} entries
};

// A 32-byte CSurface record / frame-local wrapper: {vtable, surface, type,
// fmtInfo[5]}.  RefreshCsurfaceSlot (0x18D36C0) / sub_1A046D0 refresh a
// frame-local wrapper from a global record; ClearCsurface (0x18D2940)
// clears it (reading the format index at +12).
struct F3CsurfaceSlot
{
    void *vt;          // NGraphics::CSurface::`vftable' after refresh
    void *surface;     // the wrapped surface
    int   type;        // 3 after refresh
    int   fmtInfo[5];  // QueryCsurfaceFormat (0x5A2EF0) output (format index, ...)
};

// 0x2074140: the 128-entry (0x400-byte) state descriptor table
// (word_2074140 / word_2074142 / byte_2074144..byte_2074147 in IDA).  A
// pending batch is a run of these entries terminated by a {0x00FF, 0,
// 0x11, 0, 0, 0} entry; the device's state method reads the table until the
// terminator.
struct F3StateDescriptor
{
    WORD field;   // +0x0: field index within the record (a3)
    WORD value;   // +0x2: value / offset (a4)
    BYTE code1;   // +0x4: size-class code g_byte_1D9ACD8[a1]
    BYTE code2;   // +0x5: the constant byte_1D9ACBC (0)
    BYTE code3;   // +0x6: format-class code g_byte_1D9AD60[a5]
    BYTE flags;   // +0x7: a6
};

// 36-byte frontend graphics state records (dword_212223C .. dword_212235C
// in IDA, nine 0x24-byte records): {state object, field cursor (+4),
// ...}.  Re-registered with the device by ReRegisterGraphicsState after a
// device create / reset.  In this build they remain zero (no state object
// is ever bound to them, so no flush path runs).
struct F3StateRecord
{
    void  *stateObj;   // +0x00: registered state object (nonzero -> flushed on re-registration)
    DWORD  data[8];    // +0x04: field slots (field N is written at data[N])
};

//  GetFileSubsystem (sub_1801C20) is declared in xlip.h (extern, defined
//  further down in this file) -- no local forward declaration needed.

//  F3CsGuard  -- the 8-byte local critical-section guard pair (the
//  this=guard thiscall helpers sub_1A22480 / sub_1A22460 below operate
//  on it): { the CRITICAL_SECTION, the held flag }.
typedef struct F3CsGuard
{
    CRITICAL_SECTION *cs;
    int               held;
} F3CsGuard;

// ============================================================
//  CVersionTable  (sub_762490, 0x762490 - 0x76252E)  -- the 288-byte (0x120)
//  version table: CPackageManager + three CGameVersions + summary flags
//  [NOT byte-identical] relative calls to CGameVersionCtor /
//  CGameVersionReset / CVersionTableRefresh.
//
//  The version table is built over the CPackageManager (engine+0xAC): the
//  object holds the CPackageManager pointer at +0x00, three CGameVersion
//  sub-objects (92 bytes each) at +0x04 / +0x60 / +0xBC, a flag byte at
//  +0x118, an auxiliary byte at +0x119, and a 32-bit summary CRC at +0x11C.
//
//  RunFrontEnd swaps this object into engine+0xB0: the old table is
//  destroyed (CVersionTableDtor (sub_6234A0) + LHFree) and the new one
//  stored in its place.
//
//  The engine's shared-string (F3SharedBuffer) and 12-byte node-list helpers
//  below (SharedSlotFormat / SharedSlotAppendSlot / SharedSlotConcatLiteral /
//  SharedSlotCrc32 / F3NodeList*) and the package-entry lookup chain
//  (PackageEntry*) are the callees of the refresh / summary path. In the
//  test environment no packages are loaded, so every package list is empty
//  and only the allocation / loop-break / empty-string paths execute.
// ============================================================

// The 7-word (28-byte) entry array CVersionTableRefresh / BuildSummary use:
//   +0x00  node   4-byte heap node (2-element circular with *base)
//   +0x14  head   12-byte self-linked sentinel {first, last}
//   +0x18  count  number of 12-byte entry nodes (payload = package id at +8)
typedef struct F3EntryArray
{
    DWORD  node;    // +0x00  4-byte heap node
    DWORD  pad[4];  // +0x04 .. +0x0F
    DWORD  head;    // +0x14  12-byte self-linked sentinel block
    DWORD  count;   // +0x18  entry count
} F3EntryArray;

// The 28-byte list layouts the package-collection work lists use. There are
// two distinct shapes (same total size, different field offsets):
//   F3List28 (plain, F3ListStructCtor16 / sub_76C010):
//     node@+0x00 (a 4-byte cursor block with *node = the list),
//     head@+0x14 (a 16-byte block: head[0] = first entry or the head itself
//     when empty, head[1] = last entry), size@+0x18, pad@+0x1C.
//   F3ListTree28 (tree, the F3ListStructCtor family / sub_76C680 et al.):
//     node@+0x00, head@+0x18 (a 28-byte block, head[0] = first or self when
//     empty, head[1] = last, byte +0x18 = 1, byte +0x19 = 1), size@+0x1C.
// Plain entries are blocks { next@+0x00, pad@+0x04, pad@+0x08,
// refBlock@+0x0C } forming a circular chain through the head block.
typedef struct F3List28
{
    DWORD   node;     // +0x00
    DWORD   pad0[4];  // +0x04 .. +0x13
    DWORD * head;     // +0x14
    DWORD   size;     // +0x18
} F3List28;          // 28 bytes

typedef struct F3ListTree28
{
    DWORD   node;     // +0x00
    DWORD   pad0[5];  // +0x04 .. +0x17
    DWORD * head;     // +0x18
    DWORD   size;     // +0x1C
} F3ListTree28;      // 32 bytes (head block itself is 28 bytes)

// The 28-byte front-end wide string sub_5AF180 builds from an ANSI literal
// (the package-collection filename / path builder): ptr@+0x00 (the heap
// buffer when cap >= 8), 8-wchar SSO buffer@+0x04, len@+0x14, cap@+0x18.
typedef struct F3WString28
{
    DWORD   ptr;      // +0x00
    wchar_t sso[8];   // +0x04 (16 bytes, ends at +0x14)
    DWORD   pad0;     // +0x14 (len)
    DWORD   cap;      // +0x18
} F3WString28;       // 28 bytes

extern BYTE  g_byte_1DBD02A;

extern F3SharedBuffer *g_unk_1DBDA78;

extern BYTE  g_byte_2075F2B;

extern BYTE  g_byte_2075F38;

extern BYTE  g_byte_2075F39;

extern CRITICAL_SECTION g_cs_20FD1B4;

extern int   g_cs_20FD1B4Init;

extern BYTE  g_byte_2075F4E;

extern BYTE  g_byte_2075F28;

extern void *g_CAFileVtable[4];

extern void *g_CLegacyFileVtable[4];

extern void DetachSharedSlot(F3SharedBuffer **slot);

extern void *g_CXMLStreamVtable[8];

extern BYTE   g_byte_2075F05;

extern BOOL SetFrontendEvent(void *obj);

extern wchar_t *F3WStringData(F3WString *s);

extern void F3WStringReset(F3WString *s);

extern void F3WStringFree(F3WString *s);

extern void F3WStringClear(F3WString *s);

extern void F3WStringAssign(F3WString *s, const wchar_t *src, unsigned int len);

extern void F3WStringAssignAnsi(F3WString *s, const char *src);

extern void F3WStringNormalize(F3WString *s);

// FileSubsysWideLabelAssign (sub_1_436CB0, 0x436CC0 - 0x436D4E, defined in
// engine/gamemain_banks.cpp) -- the 28-byte wide-label assign: reset the SSO
// layout, mbstowcs_s the ANSI source into a 0x801-wchar buffer, then
// F3WStringAssign + F3WStringNormalize.  Made non-static for
// RegisterAssetLanguages (sub_718250) in engine/gamemain.cpp.
extern void FileSubsysWideLabelAssign(F3WString28 *obj, const char *src);

// WideStringConcat (sub_5B12A0, defined in engine/gamemain_filesys.cpp) --
// build `out` as the concatenation of the two source wide strings.
// WideStringJoinNormalize (sub_5AF2E0) -- the same concat assigned into `out`
// and normalized (the '/' -> '\\' pass + the trailing separator).  Made
// non-static for RegisterAssetLanguages (sub_718250) in engine/gamemain.cpp.
extern F3WString *WideStringConcat(F3WString *out, const F3WString *s1,
                                   const F3WString *s2);
extern F3WString *WideStringJoinNormalize(F3WString *desc, F3WString *out,
                                          F3WString *src);

extern void F3WStringNormalizeSeparators(F3WString *s);

extern F3SharedBuffer **SetExeDirSlot(F3SharedBuffer **slot);

extern F3SharedBuffer **ResolvePathSlot(F3SharedBuffer **a1, F3SharedBuffer **a2);

extern int SplitPathIntoSlots(F3SharedBuffer **path, F3SharedBuffer **driveOut, F3SharedBuffer **dirOut, F3SharedBuffer **fileOut, F3SharedBuffer **extOut);

extern long CDiskFileWin32Open(CDiskFileWin32 *obj, F3SharedBuffer **name, int mode, int flags);

extern BOOL CDiskFileWin32Close(CDiskFileWin32 *obj);

extern const float dword_1BF95A4;

extern void *g_CXMLReadStreamVtable[32];

extern void *g_CXMLWriteStreamVtable[32];

extern char FindXmlSection(F3XmlStream *obj, const char *name);

extern char XmlCheckRootSection(F3XmlStream *obj, const char *name);

extern int  XmlAdvance(F3XmlStream *obj);

extern char XmlReadBoolAttr(F3XmlStream *obj, void *name, BYTE *out);

extern void XmlReadAttrValue64(F3XmlStream *obj, DWORD *out);

// sub_17DC1C0: intern the trimmed current element's value string into the
// caller's out handle (returns the out handle)
extern DWORD *XmlInternElementValue(F3XmlStream *obj, DWORD *outHandle);

extern void XmlReadBool(void);

extern void XmlReadInt(F3XmlStream *obj, int *out);

extern char XmlReadAttrInterned(F3XmlStream *obj, const char *name, DWORD *outHandle);

extern const char *XmlFindAttrValue(DWORD *node, const char *name);

extern void InternXmlString(DWORD *outHandle, const char *src);

extern const char *ResolveXmlString(DWORD *handle);

extern void InitIntOptionMap(F3OptionMap *obj, void *a2, void *a3);

extern void InitFloatOptionMap(F3OptionMap *obj, void *a2, void *a3);

extern F3SharedBuffer **EngRefSharedSlot(F3SharedBuffer **dst, F3SharedBuffer **src);

// 0x1DC269C -- the live 96-byte game-impl pointer (dword_1DC269C), published
// by GameImplCtor (sub_712120, gamemain.cpp) and cleared by GameImplTeardown
// (sub_711DD0).  Read cross-TU by the canvas-pair acquire (CanvasPairAcquire,
// sub_7116E0, gamemain_gui.cpp), so it is a single engine-wide global.
extern int *g_dword_1DC269C;

extern void DestroyOptionMaps(void *obj);

extern const char *GetSlotString(F3SharedBuffer **slot);

extern int SpeechBankStrCompare(const char *a1, const char *a2);

// SpeechBankRecordMountReloadDispatch (0x42D3D0; engine/gamemain_banks.cpp) --
// the reload path's vector-insert dispatch.  extern (was file-static) so the
// engine/gamemain_gui.cpp FieldRecordSlotSeedCommit entry loop can call it too.
extern DWORD SpeechBankRecordMountReloadDispatch(DWORD *obj, DWORD *a2);

// SpeechBankPrefixTest (0x1A00E00) -- the per-record prefix test
// (engine/gamemain_banks.cpp): the record's +4 slot name-string compare
// against a2, or a2 against the empty string when the slot is null.
extern char SpeechBankPrefixTest(const char **nameSlotAddr, const char *a2);

extern DWORD *FindDetailOptionValue(F3OptionMap *obj, F3SharedBuffer **keySlot);

// FindIntOptionValue (0x777150) -- the int-option map's get-or-insert reader
// (engine/gamemain_videopts.cpp): the same shape as FindDetailOptionValue over
// the int map's own insert trio (IntOptionInsertHinted 0x776BF0 /
// IntOptionSearchInsert 0x776930 / IntOptionInsertNode 0x776470). Returns the
// node's +0x10 int value word as DWORD* (ReadIntOptionSection stores into it).
extern DWORD *FindIntOptionValue(F3OptionMap *obj, F3SharedBuffer **keySlot);

// FindFloatOptionValue (0x777220) -- the float-option map's get-or-insert reader
// (engine/gamemain_videopts.cpp): the same shape as the two above over the float
// map's own insert trio (FloatOptionInsertHinted 0x776DE0 /
// FloatOptionSearchInsert 0x776A90 / FloatOptionInsertNode 0x7766D0). Returns
// the node's +0x10 float value cell as DWORD* (ReadFloatOptionSection stores a
// float into it).
extern DWORD *FindFloatOptionValue(F3OptionMap *obj, F3SharedBuffer **keySlot);

// The option-tree family's shared helpers (all implemented in
// engine/gamemain_videopts.cpp with the FindDetailOptionValue / FindIntOptionValue
// insert machinery -- see their comment headers there):
//   OptionKeyLess (sub_412180) -- the shared "key block A sorts before B"
//     test over two slot-cell pointers (a null block sorts first).
//   OptionTreeRotateLeft / OptionTreeRotateRight (sub_410F10 / sub_410FA0)
//     -- the option tree's red-black rotations; thiscall + `retn 4` in the
//     original (the map in ECX, the node on the stack), declared
//     object-first per the project convention, [BYTE-IDENTICAL] naked asm.
//     The naked bodies keep the original's thiscall layout (obj read from
//     ECX, the node from [esp+4], callee-cleanup `retn 4`), so C++ callers
//     must go through the F3OptionRotateFn __thiscall pointer cast below --
//     the project's established pattern for thiscall free functions.
//   OptionPairPredecessor / OptionPairSuccessor (sub_1_755CC0 / sub_1_4114F0)
//     -- the in-place in-order predecessor / successor walk over an
//     {wrapper, node} pair (the wrapper word is validated non-null).  Each
//     has byte-identical per-map clones -- the float map's predecessor clone
//     sub_1_776200 0x776210 is `FloatOptionPairPredecessor` and its successor
//     clone 0x411490 is `FloatOptionPairSuccessor`, both file-local wrappers
//     over the shared cores in gamemain_videopts.cpp -- while the int map's
//     predecessor clone sub_1_776170 0x776180 stays unported.
typedef F3OptionNode *(__thiscall *F3OptionRotateFn)(F3OptionMap *obj, F3OptionNode *node);
extern char OptionKeyLess(F3SharedBuffer **a1, F3SharedBuffer **a2);
extern F3OptionNode *OptionTreeRotateLeft(F3OptionMap *obj, F3OptionNode *node);
extern F3OptionNode *OptionTreeRotateRight(F3OptionMap *obj, F3OptionNode *node);
extern void OptionPairPredecessor(F3OptionPair *pair);
extern void OptionPairSuccessor(F3OptionPair *pair);

extern void *LoadVideoOptions(void *obj);

extern F3VideoOptions *InitVideoOptionsDefaults(F3VideoOptions *obj);

extern void *LoadVideoOptionsValues(void *obj, F3SharedBuffer **pathSlot);

extern long SaveVideoOptionsFile(F3VideoOptions *opts, F3SharedBuffer **pathSlot);

extern F3SharedBuffer *g_cwdBlock;

extern F3XmlReportHandler GetXmlReportHandler(void);

extern F3XmlReportHandler SetXmlReportHandler(F3XmlReportHandler handler);

extern int XmlReportNoop(char *message);

extern void *XmlHeapAlloc(unsigned int size);

extern void  XmlHeapFree(void *p);

// sub_17E6660 -- serialize the element tree held in the 8-byte file block
// (block[0] = the root node) into the CMemFile at `memFile`, tab-indented
// (defined in gamemain_xml.cpp).
extern int XmlSerializeTree(DWORD *holder, DWORD *memFile);

extern DWORD *InitXmlFileBlock(DWORD *block);

extern void CloseXmlFileBlock(DWORD *block);

// sub_17E69D0 -- parse an XML entry (the VFS file entry handed over by
// ReopenXmlFileBlock) into the freshly allocated 8-byte file block through the
// LHXML CXMLDocumentParser: returns 1 when the parse produced a tree to splice
// into the block, 0 otherwise (defined in gamemain_xml.cpp).
extern char XmlParseEntryBlock(void *block, void *entry, DWORD flags);

// sub_17E6AD0 -- parse an XML *file* (the path handed to OpenXmlFile) into the
// freshly allocated 8-byte file block through the LHXML CXMLDocumentParser: the
// file-based twin of XmlParseEntryBlock, returning 1 when the parse produced a
// tree to splice into the block, 0 otherwise (defined in gamemain_xml.cpp).
extern char XmlParseFileBlock(void *block, const char *fileName, DWORD chunkSize);

// sub_17E4930 -- reset an XML file block's string buffer: free the interned
// chunk array (and each chunk pointer in it), then restore the fresh
// { capacity, 0, -1, 0, 0, 0, 0 } layout (defined in gamemain_xml.cpp).
extern void XmlBufferReset(DWORD *buffer);

// sub_17E4560 -- intern `src` into the given handle slot and return the slot
// (defined in gamemain_xml.cpp).
extern void *XmlSetCurrentName(DWORD *outHandle, const char *src);

// sub_17E4FA0 -- the LHXML report builder: vscprintf-length + _vsnprintf_s into
// the growing 0x1E2C750 scratch buffer, then dispatch to the report handler
// (defined in gamemain_xml.cpp).
extern int XmlReportFormat(const char *format, ...);

// sub_17E5560 / sub_17E5370 / sub_17E56C0 / sub_17E6940 / sub_17DB2E0 -- the
// CXMLParser front end behind XmlParseEntryBlock: the manager + hook setup,
// the parser ctor, the entry parse driver, the file-block adopt and the write
// stream's serialized-tree accessor (all defined in gamemain_xml.cpp).
extern void     XmlParserInitManager(F3XmlParser *parser);
extern void    *CXMLParserCtor(void *parser);
extern void    *XmlParseEntrySource(F3XmlParser *parser, void *entry, unsigned int chunkSize);
extern int      XmlFileBlockAdopt(DWORD *holder, DWORD *block);
extern DWORD   *GetXmlWriteStreamBlock(F3XmlStream *obj);

extern void CXMLReadStreamCtor(F3XmlStream *obj);

extern char OpenXmlFile(F3XmlStream *obj, const char *fileName);

extern void CXMLReadStreamDtor(F3XmlStream *obj);

extern void InitOptionMapRoot(F3OptionMap *obj);

extern void ReadDetailOptionSection(void *stream, F3SharedBuffer *key, void *dest);

extern void SharedBufferAppend(F3SharedBuffer *blk, const char *src, unsigned int len);

extern F3SharedBuffer **MakeSettingsFilePath(F3SharedBuffer **dst, F3SharedBuffer **base, const char *name);

extern F3SharedBuffer **MakeVideoOptionsPath(F3SharedBuffer **obj);

extern void CopyOptionTree(F3OptionMap *dst, const F3OptionMap *src);

// CopyOptionMaps (sub_1_487040, 0x487050) -- copy the source option-map
// triple into the destination triple, clearing each destination tree first
// (gamemain_videopts.cpp).
extern void CopyOptionMaps(F3OptionMap *dst, const F3OptionMap *src);

extern CRITICAL_SECTION g_stru_1E2C718;

extern F3SharedBuffer **SharedSlotToWide(F3SharedBuffer **thisSlot, F3SharedBuffer **destSlot);

extern F3SharedBuffer *SharedBlockFromWide(const WCHAR *src, int len);

extern void NormalizedCopySlot(F3SharedBuffer **a1, F3SharedBuffer **a2);

extern int IsFullScreen(void);

extern char ExtractPathComponent(const char *path, int index, char *dest);

extern void ResetGraphicsSurfaces(void);

extern DWORD g_unk_1DB12B4;

extern void  FileSubsysLoadVfsConfig(void *fs, void *path);

extern int   FileSubsysLoadVfsConfigFileAndUnlock(void *fs, void *entry, void *path);

// FileSubsysRegisterArchive (sub_1801990, 0x1801990 - 0x1801A25, defined in
// engine/gamemain_filesys.cpp) -- register `handle` as one more VFS archive of
// the file subsystem: reset the source descriptor to the empty wide string,
// add the archive through the +0x88 provider's vtable slot 10
// (VirtualFileSystemAddArchive) with the empty mount name / `flags` /
// reindex = 1, AddRef the handle, append it to the +0x4C dir-handle vector
// and drop the extra reference.  The single-archive sibling of
// FileSubsysRegisterDir (sub_1801890); a null handle is a no-op.  The original
// is a thiscall + `retn 8`, declared object-first per the project convention.
extern void FileSubsysRegisterArchive(void *obj, void *handle, int flags);

extern void  F3StubRelease(void *obj, int freeIt);

extern F3CsGuard CsGuardAcquire(F3CsGuard *g, CRITICAL_SECTION *cs, char tryIt);

extern void CsGuardRelease(F3CsGuard *g);

// CsGuardLeave (sub_1_1A22430, 0x1A22440) -- the byte-twin of CsGuardRelease
// (the EngineLockWorkerJoin worker-join step drops the caller's guard through
// it before its WaitForSingleObject join; defined in gamemain_banks.cpp).
extern void CsGuardLeave(F3CsGuard *g);

// CsGuardEnter (sub_1_1A22410, 0x1A22420) -- the blocking re-enter of an
// existing guard (EnterCriticalSection + the held flag when clear; the
// EngineLockWorkerJoin re-acquire after its join; defined in
// gamemain_banks.cpp).
extern void CsGuardEnter(F3CsGuard *g);

//  The LHVFS stream COM trio + the stream copy-function table live in
//  engine/gamemain_gui.cpp next to the CBasicStream vtable, but the
//  LHVFS::CBasicUncachedStream vftable (original 0x1BC81CC) reuses the very
//  same sub_5B6170 / sub_5B61B0 slots, and the CMemoryFile vt[3] read indexes
//  the same 0x1DB56C8 copy table -- both are rebuilt in
//  engine/gamemain_filesys.cpp (BankStreamCtor / StreamReadByteFlag), so all
//  three are exposed here.
extern long WINAPI CBasicStreamAddRef(void *obj);

extern long WINAPI CBasicStreamRelease(void *obj);

extern void *(*const g_F3StreamCopyFns[9])(void *, const void *, unsigned int);

extern void F3InvalidParam(void);

// The manager's fade-rate recompute (0x18FA8C0 - 0x18FA996, defined in
// engine/gamemain_manager.cpp): SetFadeRate over the two level scalars at
// +0x70 / +0x6C under the manager critical section.  CGUIInputCallback-
// CounterRamp (0xC13FD0) runs it over the input-callback block.
extern void ApplyManagerFadeRates(void *obj);

// The GDB hash-table get (sub_1_50A3F0, 0x50A400 - 0x50A43C, defined in
// engine/gamemain_videos.cpp next to GdbHashTableInsert): the linear-probe
// value resolve over the 8-byte {key, value} entries.  Used by
// SplitChainNext (engine/gamemain_gui.cpp) through the dword_2075E6C
// reader's +0x20 / +0x2C tables.
extern int GdbHashTableFind(void *table, unsigned int key);

// The +0x3D-sentinel-flag map/set iterator advance (sub_1_1467060,
// engine/gamemain_banks.cpp); drives the 0x1DDC8CC zone map -- used by
// AudioZoneEmitterFind (engine/gamemain_audio.cpp) and the file-subsystem
// document-tree walkers.
extern void FileSubsysZoneTreeIterNext(int *it);

extern void DestroyBankContainer(void *obj);

extern BYTE  g_FileSystemFlags;

extern void BankCacheRangeRelease(DWORD *start, DWORD *end);

//  RecordArrayInsertOne (sub_571B10, engine/gamemain_banks.cpp) -- the
//  record-array insert-one chain entry (validate the write position, insert
//  one copy of *value through RecordArrayInsertN, publish the
//  {rec[0], begin + 4 * index} pair through the out slot).  Drives
//  RecordArrayAppend's overflow path (engine/gamemain_gui.cpp).
extern DWORD *RecordArrayInsertOne(DWORD *vec, DWORD *outSlot, DWORD *first, DWORD *pos, DWORD *value);

extern void *VfsCollectionTreeSearch(void *collection, DWORD *out, int *hash);

extern int FileSubsysEntrySearch(void *fileSubsystem, void *entry);

extern void *VfsEntryLoad(void *collection, void **out, int a2, F3WString *path);

//  LookupBnk (sub_1806060, engine/gamemain_filesys.cpp) -- the bank lookup:
//  opens `nameBuf` through the query object's vt[4] (the file-system open,
//  thiscall + retn 0Ch), drives the bank open chain (BankFileSystemOpen /
//  sub_1805950, with its CBankFileSystem clone ctor sub_1804D40 and the
//  clone's leaf family, all implemented) over the entry it yields with the empty
//  wide string as the key, releases the entry and returns the OUT SLOT (the
//  callers read the handle back through it).  Defined in
//  engine/gamemain_filesys.cpp.
extern void *LookupBnk(void *out, void *queryObj, void *nameBuf, int flags);

//  LookupBnkKeyed (sub_1806110, engine/gamemain_filesys.cpp) -- the keyed
//  sibling of LookupBnk: the same vt[4] open + BankFileSystemOpen chain +
//  entry release, but the wide KEY arrives as an argument (no local key block).
//  Returns the OUT SLOT (the callers read the handle back through it).
extern void *LookupBnkKeyed(void *out, void *queryObj, void *nameBuf,
                            F3WString *key, int flags);

extern F3SharedBuffer **GetArchiveSlot(F3SharedBuffer **out);

extern DWORD *GetDword1DC27D4(void);

extern BYTE  g_unk_1DDC830[0x58];

extern F3SharedBuffer **SharedSlotAppendSlot(F3SharedBuffer **dst, F3SharedBuffer **src);

extern F3WString *SpeechBankWideAssign(F3WString *dst, const F3WString *src, unsigned int offset, unsigned int count);

// SlotTreeFindOrAdd (sub_1_496020 -- 0x496030, defined in
// engine/gamemain_banks.cpp) -- the dictionary element getter (thiscall +
// retn 4: the tree object in ECX, the key word on the stack).  Made
// non-static for ManagerTickB (sub_D2FB10, engine/gamemain_gui.cpp), which
// resolves the manager +0xA4 slot tree's key slots.
extern F3SharedBuffer **SlotTreeFindOrAdd(void *obj, void *key);

// GuiSlotTreeClear (sub_1_497790 -- 0x4977A0, defined in
// engine/gamemain_banks.cpp) -- the slot-tree "clear the range" leaf (thiscall
// + retn 0x10: the tree object in ECX, the 8-byte {tag, node} out scratch and
// the two {tag, node} bound pairs on the stack).  Made non-static for the ten
// engine/gamemain_gui.cpp release-cluster call sites (the five/six near-clone
// compilations of the original all funnel through this one body).
extern void *GuiSlotTreeClear(void *obj, void *out, int tag1, int node1,
                              int tag2, int node2);

// WordSwapWrite (sub_1_5B6310 -- 0x5B6320, defined in engine/gamemain_banks.cpp)
// -- the flag-gated 4-byte reversal / stream vt[4] word write (the write-side
// twin of ObjectFlagCodec sub_4C5CF0).  Made non-static for PayloadSyncSwap
// (sub_727570, 0x727570) in engine/gamemain_gui.cpp.
extern char WordSwapWrite(BYTE *obj, int *word);

// ZlibCompressorInit / ZlibCompressorReset / ZlibCompressorCopy
// (sub_1_18A4F20 / sub_1_18A4CC0 / sub_1_18A4D60 -- 0x18A4F30 / 0x18A4CD0 /
// 0x18A4D70, defined in engine/gamemain_banks.cpp) -- the CZlibCompressor
// trio.  Made non-static for the sub_720310 bank-text materialize
// (BankRecordMaterialize, engine/gamemain_gui.cpp).
extern void *ZlibCompressorInit(void *comp);
extern int   ZlibCompressorReset(void *comp);
extern void *ZlibCompressorCopy(void *comp, void *out, void *srcData, int srcLen,
                                void *dstData, int dstLen);

// VfsArchiveNameJoin (sub_5B20E0 - 0x5B217C, defined in engine/gamemain_vfs.cpp)
// -- build `out` as the join of the `base` archive name and the `record` name
// (with an empty base the record's own name is copied over with its e1 / e2
// words).  Made non-static for RegisterAssetLanguages (sub_718250) in
// engine/gamemain.cpp.
extern F3WString *VfsArchiveNameJoin(F3WString *out, F3WString *base,
                                     F3WString *record);

// SharedBufferAssignWideCopy (sub_1_404C30, 0x404C40 - 0x404CBD, defined in
// engine/gamemain_gui.cpp) -- the wide counted-buffer assign that COPIES src:
// free the old payload, allocate (2*len + 5) & ~3 bytes, retarget the capacity
// / length fields, copy 2*len bytes, null-terminate at code unit len and zero
// the tail padding.  (Distinct from common.h's SharedBufferAssignWide at
// 0x404CC0, which only space-fills.)  userpurge in the original (the block in
// ESI, src + len on the stack); declared as a plain three-arg free function per
// the project convention.  Exported cross-file for the wide shared-slot format
// logger FormatSharedSlotWide (sub_19FFEC0, engine/gamemain_filesys.cpp).
extern void SharedBufferAssignWideCopy(F3SharedBuffer *blk, const void *src,
                                       unsigned int len);

// FormatSharedSlotWide (sub_19FFEC0, 0x19FFED0 - 0x1A00010, defined in
// engine/gamemain_filesys.cpp) -- the wide varargs formatter of the WIDE
// (WCHAR) shared-slot family: vswprintf_s the (fmt, ...) pair into a wide
// buffer and, when the result fits, replace `*slot` with a fresh 16-byte
// counted buffer holding a copy of it (the old block released first through
// its +0x0C refcount).  `slot` is the InitSharedSlotWide /
// ReleaseSharedSlotWide family slot; the original is cdecl varargs returning
// the temporary buffer it frees at the end (0 on the stack-buffer path).
// Callers: FrontendLogError (0x61A840) and Win32DeviceStatusNameFor
// (0x18C4040), both in engine/gamemain_filesys.cpp.
extern F3SharedBuffer **FormatSharedSlotWide(F3SharedBuffer **slot,
                                             const wchar_t *fmt, ...);

// GetWin32DeviceSlot (0x18C4270 - 0x18C42BA, defined in
// engine/gamemain_filesys.cpp) -- the process-wide LHVFS::CWin32Device
// singleton accessor: on first use set the 0x212C1AC flag bit, run
// CreateWin32DeviceSingleton and register ReleaseWin32DeviceSingleton with
// atexit; then store the global object into the caller's out slot, take a
// reference on it through its vt[1] (AddRef) and return the out slot (every
// caller reads the object back with `*GetWin32DeviceSlot(&s)`).
extern void **GetWin32DeviceSlot(void **out);

// Win32DeviceStatusNameFor (sub_18C4030, 0x18C4040 - 0x18C4129, defined in
// engine/gamemain_filesys.cpp) -- the LHVFS::CWin32Device LHVFS_REQSTAT
// status-name resolver: look `code` up in the device's +0x44 status-name map
// and write its display name into the caller's `out` wide record, formatting
// the bare "%u" code when the map has no entry.  The original is thiscall +
// `retn 8` (the device in ECX, the out record and the code on the stack);
// declared object-first per the project convention.  Returns `out`; every path
// leaves the record initialised through +0x18.
extern void *Win32DeviceStatusNameFor(void *obj, F3WString *out,
                                      unsigned int code);

// FrontendLogError (sub_61A840, 0x61A840 - 0x61A8F8, defined in
// engine/gamemain_filesys.cpp) -- the level-0 front-end error handler
// InitFrontendData installs on the CWin32Device (0x61B12C): GetLastError, the
// device's LHVFS_REQSTAT display name for that code, then the "%s (%u) #%08x"
// wide log message through FormatSharedSlotWide.  cdecl with the path hash in
// the single stack argument (the Win32DeviceReportHandler vt[6] dispatch calls
// every installed handler as `int f(int)`); returns 0.
extern int FrontendLogError(int hash);

// VirtualFileSystemAddArchive (sub_18AA190, engine/gamemain_vfs.cpp) --
// LHVFS::CVirtualFileSystem's vtable slot 10 (offset 0x28), the archive
// registration: append the archive handle under `name` (flags) to the
// object's +0x20 archive vector and rebuild the name index when
// `reindex` is set.  Returns 0x80004005 when the archive is null, is the
// object itself, when the object's +0x51 guard byte is set, or when the
// archive is already registered; 0 after appending it.  The original is a
// thiscall + `retn 10h`; declared object-first per the project convention.
extern long VirtualFileSystemAddArchive(void *self, void *archive,
                                        F3WString *name, int flags,
                                        int reindex);

// VirtualFileSystemRemoveArchive (sub_18A99A0, engine/gamemain_vfs.cpp) --
// LHVFS::CVirtualFileSystem's vtable slot 11 (offset 0x2C), the archive
// un-registration: erase the archive handle's entry from the object's
// +0x20 archive vector (shift-down + tail destroy) and clear the +0x50
// "node map built" byte so the next resolve / file-list dispatch rebuilds
// the name index.  Returns 0x80004005 when the archive is not registered;
// 0 after erasing it.  The original is a thiscall + `retn 4`; declared
// object-first per the project convention.
extern long VirtualFileSystemRemoveArchive(void *self, void *archive);

// VirtualFileSystemRebuildNodeMap (sub_18AA2D0, engine/gamemain_vfs.cpp) --
// the LHVFS::CVirtualFileSystem node-map rebuild, run lazily by the vt[3] /
// vt[4] / vt[6] dispatchers and by VirtualFileSystemReindexArchives whenever
// the +0x50 "node map built" byte is clear (a RemoveArchive clears it):
// calibrate the TSC tick rate, clear the +0x38 name index through
// VfsNameKeyEraseRange (keeping its capacity), set +0x50 and re-dispatch
// VirtualFileSystemReindexArchives over every +0x20 archive-vector entry.
// Returns 0, or 0x80004005 when a re-index fails.  The original is a
// thiscall with no stack arguments; declared object-first per the project
// convention.  Non-static so test_engine.cpp's NameIndexProbe drives it.
extern long VirtualFileSystemRebuildNodeMap(void *self);

//  FileManifestCtor / RecordVectorReserve / FileManifestPushRecord (defined in
//  engine/gamemain_filesys.cpp) -- the 32-byte CFileManifest helpers: the
//  constructor over the caller's LHAlloc(32) block (sub_5AF390), the record
//  vector's reserve (sub_5AF760) and the record vector's push_back over the
//  manifest owner block (manifest + 8, sub_5AF900).  Made non-static for
//  VirtualFileSystemGetFileList (sub_18AA4C0) in engine/gamemain_vfs.cpp.
extern void *FileManifestCtor(void *obj);
extern void *RecordVectorReserve(void *owner, unsigned int count);
extern void *FileManifestPushRecord(void *owner, F3WString *record);

// FileManifestNewPushCollection (sub_1_180D770, 0x180D780 - 0x180D7A6, defined
// in engine/gamemain_filesys.cpp) -- NewFileManifest over the caller's block
// (the fresh CFileManifest is stored at the block's +0 and AddRef'd), then the
// collection's +8 record block is pushed into the manifest's record vector.
// Made non-static for RegisterAssetLanguages (sub_718250) in
// engine/gamemain.cpp.
extern void *FileManifestNewPushCollection(void *collection, void **outBlock);

//  AudioQueueInsertLockFree (0x5BBFC0, defined in engine/gamemain_audio.cpp)
//  -- the lock-free audio-queue insert (thiscall in the original: the queue
//  control block in ECX, the data pointer on the stack; a plain two-argument
//  free function here per the project convention).  Made non-static for the
//  CBasicRequestManager COM base vt[3] publish path (sub_18A4570) in
//  engine/gamemain_vfs.cpp, which pushes operations onto the manager's +0x40
//  queue block.  Returns 1 on insert, 0 on OOM.
extern int AudioQueueInsertLockFree(void *obj, DWORD a2);

//  BuildReloadedObject (sub_18A65B0, defined in engine/gamemain_gui.cpp) --
//  the 72-byte reloaded-object / LHVFS::CBasicStream build over the
//  caller's LHAlloc'd buffer (the +0x10 / +0x14 words are the original's
//  a3 / a4 arguments; the reload chain's call site passes 0 / 0 by default).
//  Used by the reload chain there and by NewBasicStream (sub_18A6660) in
//  engine/gamemain_filesys.cpp.
extern char *BuildReloadedObject(char *buffer, void *entry,
                                 unsigned int bitscanValue,
                                 int a3 = 0, int a4 = 0);

//  NewBasicStream (sub_18A6660, defined in engine/gamemain_filesys.cpp) --
//  wrap `entry` in the 72-byte LHVFS::CBasicStream reloaded object (the out
//  slot gets the result with an AddRef); the serialisation call sites pass
//  (0, 0, 0x10000) -- the 64 KiB stream width.
extern void *NewBasicStream(void **out, void *entry, int a3, int a4,
                            unsigned int bitscanValue);

//  NewMemoryFileEx (sub_18A9360, defined in engine/gamemain_filesys.cpp) --
//  the parameterized CMemoryFile create: LHAlloc(76) + MemoryFileCtor with
//  the caller's size / flag, stored in the out slot with an AddRef (vt[1]).
extern void *NewMemoryFileEx(void **out, int size, int flag);

extern F3SharedBuffer *g_dword_1DDC7F0;

extern CRITICAL_SECTION *MgrCs(void);

extern void *VfsAllocCacheAlloc(void *cache, int wait);

extern int VfsAllocCacheFinalize(void *cache);

extern void *EventObjCtor(void *obj, int manualReset, int initialState);

extern int WaitForEvent(void *obj, int dwMilliseconds, int bAlertable);

// OpenMemoryFile (engine/gamemain_filesys.cpp, 0x18A9770) -- open a CMemoryFile
// over a source file: when src is null, null the out slot; otherwise LHAlloc(76),
// build the CMemoryFile from the source (MemoryFileReadFromSource, with a null
// out slot), store the object in the out slot and take a reference.  Returns
// the out slot.  Exposed for the audio-pack chain (engine/gamemain_banks.cpp --
// AudioPackMountRegister, 0x145E6A0).
extern void *OpenMemoryFile(void **out, void *src, int flag);

// The three LHVFS self-ref / object-flag helpers (engine/gamemain_gui.cpp)
// that the bank open chain (BankFileSystemOpen, sub_1805950) drives over the
// decoded 32-byte CBasicUncachedStream header block:
//   ObjectFlagCodec          (0x4C5CF0) -- the object-flag codec: reads the
//       flag byte at [object + 5], dispatches object[0]'s vt[3] and returns
//       the (result == 0) bool; callers store it at [object + 4].
//   SelfWrapperInit          (0x4C7540) -- build the 4-byte self-wrapper +
//       the 24-byte self-ref block init over the 32-byte block.
//   SelfRefCollectionIterate (0x4C8020) -- the self-ref collection release
//       walk over the 32-byte self-ref block.
extern int   ObjectFlagCodec(DWORD *object, int *buffer);
extern DWORD *SelfWrapperInit(DWORD *block);
extern int   SelfRefCollectionIterate(DWORD *block);

// The remaining cross-module helpers the BankFileSystemClone leaf family
// (engine/gamemain_filesys.cpp, the CBankFileSystem clone ctor sub_1804D50)
// drives:
//   SubNodePayloadSync   (0x72BD10, engine/gamemain_gui.cpp) -- the +0x74
//       payload sync over the decoded 24-byte vector block.
//   VecFrontCompact      (0x473510, engine/gamemain_gui.cpp) -- the
//       fill-rebound-to-the-start vector compaction (the empty-source
//       append clear in SubNodeVectorAppend).
//   ZlibAllocCb / ZlibFreeCb (0x18A4F10 / 0x18A4EF0, engine/gamemain_banks.cpp)
//       -- the CZlibCompressor allocator callbacks installed by the
//       LHVFS::CCompressingStream ctor (sub_18A6720).
//   SubNodeVectorAppend (0x72A800, engine/gamemain_filesys.cpp) -- the
//       4-byte-element payload-vector append (the empty-source clear, the
//       in-capacity copy, the partial-growth copy or the reserve + copy
//       path).  The SyncSubNodeCollection +0x74 replay (sub_720250, engine/
//       gamemain_gui.cpp) appends the container node's payload vector into
//       the impl node's vector block returned by SubNodeTreeFindOrInsert
//       (sub_72D7A0, engine/subnode.cpp).
extern void  *SubNodeVectorAppend(void *dest, void *src);
extern int    SubNodePayloadSync(DWORD *object, DWORD *vec);
extern DWORD *SelfRefBlockInit(DWORD *block);
extern DWORD *VecFrontCompact(DWORD *vec, DWORD *out, int a3, int mid,
                              int a5, char *source);
extern void  *ZlibAllocCb(void *ctx, unsigned int count, unsigned int size);
extern void   ZlibFreeCb(void *ctx, void *ptr);

// SetSlotWide (engine/gamemain_gui.cpp, 0x1A00310 - 0x1A00376) -- the wide
// (WCHAR) shared-slot setter: nulls the slot, bumps the wide live-slot count
// (g_WideSlotCount), builds a fresh counted wide buffer from (src, size) when
// src is a non-empty buffer, releases whatever the slot still held and stores
// the new block.  thiscall in the original (the slot in ECX, src/size on the
// stack, callee cleans via retn 8); declared as a plain free function here.
// Returns the slot, as the original does (every caller here discards it).
// Exposed for the audio-document chain (engine/gamemain_banks.cpp --
// AudioDocumentRegister, 0x145E440) and the bank / front-end error paths.
extern F3SharedBuffer **SetSlotWide(F3SharedBuffer **obj, const WCHAR *src, int size);

extern void MountPermanentBanks(void *p);

extern void *g_dword_2075ED8;

extern inline void F3CallVtable(void *obj, int slot);

extern inline int F3CallVtableRet(void *obj, int slot);

extern const char g_ShapeSpawnDefaultStr[1];

extern F3SharedBuffer **DetachToLowerSharedSlot(F3SharedBuffer **src, F3SharedBuffer **out);

extern F3SharedBuffer **DetachToUpperSharedSlot(F3SharedBuffer **src, F3SharedBuffer **out);

// ============================================================
//  PauseDebugStatusRecord -- the 72-byte stack record the pause-debug
//  sound family builds (sub_14600B0 -> sub_145FDA0 defaults, sub_14600D0
//  name-slot fill + uppercase FNV-32 hash, sub_145FE80 kind stamp) and that
//  SoundPlayerDispatch (sub_18FA0F0) hands to the NSound::CSoundPlayer at
//  CGui+0xC8.  The record chain + the dispatch are implemented in
//  engine/gamemain_manager.cpp; PauseDebugPlaySound (sub_6AD7C0, in
//  engine/gamemain_gui.cpp) builds one per call.
// ============================================================
struct PauseDebugStatusRecord
{
    unsigned int      flags;          // +0x00 (|3 from Fill, |8 from SetKind)
    F3SharedBuffer *  nameSlot;       // +0x04 (the copied name slot)
    unsigned int      nameHashUpper;  // +0x08 (FNV-32 of the uppercased name)
    unsigned int      field0C;        // +0x0C (0)
    unsigned int      field10;        // +0x10 (0)
    float             field14;        // +0x14 (0.0f)
    unsigned int      field18;        // +0x18 (0)
    unsigned int      field1C;        // +0x1C (0)
    unsigned int      kind;           // +0x20 (1 default; 3 from the sound family)
    float             field24;        // +0x24 (0.0f)
    float             field28;        // +0x28 (1.0f -- dword_1AE4618)
    unsigned int      field2C;        // +0x2C (0)
    float             field30;        // +0x30 (1.0f -- dword_1AE4618)
    float             field34;        // +0x34 (1.0f -- dword_1AE4618)
    unsigned int      field38;        // +0x38 (0)
    unsigned int      field3C;        // +0x3C (0)
    unsigned char     field40;        // +0x40 (0)
    unsigned char     field41;        // +0x41 (0)
    unsigned char     field42;        // +0x42 (pad -- never written)
    unsigned char     field43;        // +0x43 (pad -- never written)
    unsigned int      field44;        // +0x44 (0)
};

extern void PauseDebugRecordInit(PauseDebugStatusRecord *rec);

extern void PauseDebugRecordInitFill(PauseDebugStatusRecord *rec, F3SharedBuffer **srcSlot);

// PauseDebugRecordAssign (sub_1460010, 0x1460020) - the record-to-record
// assignment (the +0x04 name slot via CopySharedSlot); implemented in
// engine/gamemain_manager.cpp, called from the HeapManagerBucketLoad
// bucket-staging tail in engine/gamemain_gui.cpp.
extern void PauseDebugRecordAssign(PauseDebugStatusRecord *dst,
                                   const PauseDebugStatusRecord *src);

extern void PauseDebugRecordFill(PauseDebugStatusRecord *rec, F3SharedBuffer **srcSlot);

extern void PauseDebugRecordSetKind(PauseDebugStatusRecord *rec, int kind);

extern void PauseDebugRecordRelease(PauseDebugStatusRecord *rec);

extern int SoundPlayerDispatch(void *player, int *buffer,
                               const PauseDebugStatusRecord *rec,
                               unsigned int hash, int queueFlag);

//  SoundEventFaderGate (sub_18F9650, 0x18F9650 - 0x18F965D) -- the sound-
//  event fader gate (engine/gamemain_audio.cpp): whether the event's name
//  hash sits in the process delegate's fader delegate list (0 when the
//  delegate is down).  The sub_947200 SoundEventDispatch dispatcher gates
//  on it per event.
extern int SoundEventFaderGate(int player, int nameHash);

extern F3SharedBuffer **SubstringSharedSlot(F3SharedBuffer **blockLoc, F3SharedBuffer **out, int start, int end);

extern F3SharedBuffer **AssignSharedSlotWide(F3SharedBuffer **dst, F3SharedBuffer **src);

// XApiErrorReport (sub_18C42C0, 0x18C42C0 - 0x18C43F8, defined in
// engine/gamemain_package.cpp) -- the XAPI / front-end error-report logger
// (the Win32DeviceLogErrorHandler 0x18B1620 twin without its leading
// GetLastError): builds the "ERROR"-defaulted wide message slot, clones the
// CWin32Device +0x44 status-name map into a stack throw-away tree, logs
// "%s (%u) #%08x" (code has a display name) or "REQUEST FAILED (%u) #%08x"
// through FormatSharedSlotWide, then releases the slot and the wide
// live-slot counter.  cdecl (code, hash); returns the final
// InterlockedDecrement result.
extern int XApiErrorReport(int code, int hash);

extern int CLegacyMemoryFileReleaseFileHandle(void *obj);

extern int CLegacyMemoryFileReadChunk(void *obj);

extern void *g_CLegacyMemoryFileVtable[12];

extern void *CLegacyMemoryFileCtor(void *obj, F3SharedBuffer **slot, int mode, int a4);

extern void *SehVecDestructElem(void *elem);

extern void RegisterFrontendErrorHandler(void *cwdObj, int level, int (*handler)(void));

extern void *GetFileSubsystem(void *obj);

extern void *GetVfsArchiveCollection(void);

extern void *VfsReloadFileEntry(void *collection, void **out, void *entry, void *path);

extern char ReopenXmlFileBlock(F3XmlStream *stream, void *entry);

extern void CopyFileToSharedSlot(void *file, F3SharedBuffer **out);

extern long InitFrontendData(void *obj, int regB, int regP, int regD, int regS);

extern void (*g_dword_1DDCFC8)(const void *);

extern int MountVideoFile(void *obj, F3SharedBuffer **slotId);

extern void *CreateGdbLoader(void);

extern int LoadGlobalGdbFiles(void *loader);

extern void *InitBankContainer(void *obj, int unused, int capacity);

extern DWORD BankStringInsertWorker(void *coll, void **a2, DWORD a3, DWORD Source, DWORD a5);
extern void *CreateBankStringElement(void *obj);
extern int *BankEntryFindOrInsert(int *obj, int *a2);

extern void *RegisterManagerPlayer(void *mgr, const float *vec);
// The NSound::CSoundPlayer destructor (0x18F9F90) -- the target of
// ??_7CSoundPlayer@NSound@@6B@ slot 0 (reached through the 0x55BF30
// conditional-deleting-destructor thunk, which frees the object itself, so
// this does not release the memory).  Paired with the CSoundPlayerCtor /
// RegisterManagerPlayer registration above; no reconstruction caller yet.
// engine/gamemain_manager.cpp.
extern void CSoundPlayerDtor(void *obj);

extern int RebuildGuiObject(void *obj);

extern void *FileSubsysMountCollection(void *fs, void **out, unsigned char (__cdecl *callback)(int, int), int data);

extern int RegisterBankContainer(int impl);

// BankStringForId (sub_7D40C0, 0x7D40C0) - the engine-level bank-string build:
// boxes the name id into a seed word, resolves the engine's +0xA0
// bank-container slot and forwards to the sub_720310 bank-string lookup; fills
// the out shared slot and returns it.  Defined in engine/gamemain_gui.cpp.
extern F3SharedBuffer **BankStringForId(F3SharedBuffer **out, int id);

extern unsigned char AnimsBankMount(int entry, int out);

extern F3WString *OutBlockInit(F3WString *obj, const F3WString *src, int a3);

extern void *VirtualFileSystemCtor(void *obj);

extern int OutBlockDtor(void *obj);

extern int MountAnimsBank(void *obj);

extern LONG WideLoadStream(void *this_);

extern int FileDataInputStreamDtor(void *obj);

extern void *VfsDescDefaultCtor(void *obj);

extern const CLSID g_rclsid_1D6A6F0;

extern const IID   g_riid_1D6A700;

extern BYTE  g_byte_1DDC7E0;

extern DWORD g_dword_1DDC7E4;

extern void *g_ppv_1DDC7E8;

extern BYTE  g_unk_1DDC7EC[16];

extern DWORD g_dword_1DDC7F4;

struct F3AudioPropKey;

//  The IMMNotificationClient object (10 words = 0x28 bytes).  [0] is the
//  vtable; [1] (self+4) the refcount; the sub-struct at self+8 holds the
//  notification-object pointer (self+8), two unused words, and the wide-slot
//  array triple self+0x14/+0x18/+0x1C (start/end/spare); self+0x20 is the
//  DefaultFlow matched-element word.  Zero past the vtable (the original's
//  empty-array state -- see the definition in gamemain_vfs.cpp).
extern void *g_off_1D6A768[10];

extern DWORD g_dword_1D6A720[20];

extern void *VfsDescAssign(void *obj, void *src);

extern void *CreateFallbackVfs(void *out, DWORD archiveObj);

extern void *CMapBaseCtor(void *obj);

//  The NSupport::Containers::Intrusive map-iteration leaves (defined in
//  engine/gamemain_banks.cpp): MapFirstNode (sub_1_150B9A0, 0x150B9B0) is the
//  leftmost-key walk returning the first entry (or 0); MapSuccessorEntry
//  (sub_1_150C1D0, 0x150C1E0) advances through the comparator's key offset to
//  the next owning entry.  The audio module's AudioFaderBlockListTeardown
//  (0x1480CD0) walks a block-list node's +0x2C map with exactly this pair.
extern void *MapFirstNode(void *mapbase);
extern void *MapSuccessorEntry(void *mapbase, void *comparator, void *entry);

//  Test drivers for the intrusive CMap family (engine/gamemain_banks.cpp):
//  CMapTestInsert wraps the static MapInsertRebalance (0x150C060) and
//  CMapTestUnlinkPair wraps the static MapNodeUnlinkPair (0x150C540).  Used by
//  test_engine.cpp's CMapProbe to build / delete multi-node trees, which drives
//  the deletion rebalance MapRebalanceAfterDelete (0x150C240).
extern void *CMapTestInsert(void *mapbase, void *comparator, void *entry);
extern void *CMapTestUnlinkPair(void *mapbase, void *comparator, void *object);

extern void *VfsRefCountCtor(void *obj);

extern const DWORD kCProcessDelegateThiscallVftable;

extern const DWORD kCProcessDelegateStaticVftable;

extern F3SharedBuffer *g_dword_1DDC818;

extern F3SharedBuffer *g_dword_1DDC81C;

extern BYTE  g_byte_1DDC828;

extern DWORD g_dword_1DDC820;

extern DWORD g_dword_1DDC824;

extern DWORD g_off_1D6A80C[2];

extern DWORD g_off_1D6E9C8[2];

extern BYTE  g_byte_1DDCF28;

extern DWORD g_dword_1DDCF2C;

extern BYTE  g_unk_1DDCF30;

extern BYTE  g_byte_1DDCFB0;

extern DWORD g_dword_1DDCFB4;

extern BYTE  g_unk_1DDCFB8;

extern BYTE g_unk_1DDCF00[0x20];

extern BYTE g_unk_1DDCF88[0x20];

extern BYTE g_unk_1DDCF40[0x20];

extern BYTE g_unk_1DDCED8[0x20];

extern DWORD g_dword_1DDCCD0;

extern DWORD g_dword_1DDCD74;

extern DWORD g_dword_1DDCCD8;

extern DWORD g_dword_1DDCD34;

extern BYTE  g_byte_1DDCCE0;

extern BYTE  g_unk_1DDCCE8[28];

extern const DWORD kCSetProcessedCommitNumberVftable;

extern const DWORD kCCommitCommandVftable;

extern DWORD *GetVfsDesc(void);

extern int VfsWorkerPoolInit(DWORD dwIdealProcessor, int a2);

extern int VfsAllocCacheCtor(void *obj, int a2, int a3);

extern int VfsAllocCacheInit(void);

extern void *VfsAllocCacheIdentity(void *obj);

extern int VfsCacheQueryInit(int unused);

extern int GetRwLockCriticalSection(void);

extern void *AudioNodeListInit(void *node);

extern void *VfsProviderAlloc(void *obj, unsigned int totalBytes, unsigned int count, int a4, unsigned int a5, int a6);

extern int VfsQueryProviderPair(void);

extern void VfsWorkerCallbackRegister(void *pair, int index);

extern void *CCharStringCtor(void *obj, unsigned capacity);

extern int CreateVirtualFilesystem(void *descIn);

extern void *ManagerListCtor(void *obj);

extern int CreateHeapManager(int flag);

extern void  nullsub_7(void);

extern void *CGameEngineClearNodeList(void *obj);

extern void *CSortedMapCtor(void *obj);

extern void *g_CLoadingScreenVtable[2];

extern void *g_CGameRendererVtable[2];

extern void *g_CFullScreenMoviePlayerVtable[2];

extern void *g_CHeroUniqueIDVtable[2];

extern void *CHeroUniqueIDCtor(void *obj);

extern void *F3BaseClassNonCopyableCtor(void *obj);

extern void *CPackageManagerCtor(void *obj);

extern void *CVersionTableCtor(void *obj, void *pkgMgr);

extern void *CGameVersionCopyFrom(void *obj, const void *src);

extern void CVersionTableDtor(void *obj);

extern int CPackageManagerLoadCollections(void *obj);

extern void *CLoadMasteringProfilesDtor(void *obj, int free);

extern int LoadAudioMasteringProfiles(void);

extern int LoadApplyMasteringProfile(void);

// ApplyMasteringProfile (sub_145D890, 0x145D890 - 0x145D8C9) -- the
// NLHAudio::NFramework::NComms::ApplyMasteringProfile(char const*) stdcall
// wrapper (gamemain_mastering.cpp; retn 0Ch: the destination slot, the source
// path and the publish flag).  RefSharedSlots the global GAME-path slot
// (dword_1DDC81C) into *dstSlot, stages the CApplyMasteringProfile command and
// -- when a3 != 0 -- re-publishes source into the global slot.
// Exported for gamemain_gui.cpp's HeapManagerNamedSlotAcquire (sub_18FAAF0).
extern void ApplyMasteringProfile(F3SharedBuffer **dstSlot, const char *source, int a3);

extern int __stdcall SetSoundHWND(int hwnd);

extern BYTE g_byte_1DBD9E1;

extern int VMStateByte(void);

// void *GetMarketplaceUserSettings(void *obj)   (sub_771460)
// -- the marketplace user-settings block getter (gamemain_package.cpp's
// g_dword_1C86BE4; image-initialised to 0xFFFFFFFF, so the CGuiCaptureStateEval
// marketplace-settings gate stays dormant).  Exported for gamemain_gui.cpp.
void *GetMarketplaceUserSettings(void *obj);

// int CPackageDataCtor_0(void *obj, int *outA, int *outB)  (sub_766410,
// 0x766420 - 0x766428) -- the CPackageDataCtor_0 wrapper (gamemain_package.cpp;
// the `mov ecx,[ecx+2Ch]` tail-forward to the CPackageDataStatePublish
// 0x766130 state-machine body).  Exported for gamemain_gui.cpp's
// EngineLockWorkerContextSync (sub_732F80), which drives it over the
// engine's +0xA8 object with a dead two-word out pair.
extern int CPackageDataCtor_0(void *obj, int *outA, int *outB);

// char *MyVectorResize(void *buf, unsigned int pos, const BYTE *fillPtr)
// (sub_4632D0, 0x4632D0 - 0x46334F) -- the myvector resize core
// (gamemain_gui.cpp; the void * buffer parameter keeps the module-local
// F3ChunkBuffer typedef private).  Exported for gamemain_package.cpp's
// CPackageDataOfferRefresh (sub_765FD0).
extern char *MyVectorResize(void *buf, unsigned int pos, const BYTE *fillPtr);

// VmCoreField1CWhenSlot6 (sub_9EE3E0) / VmCoreField1CWhenNoSlot6
// (sub_9EE420) -- the VM-state-driven field-reader pair (gamemain_gui.cpp;
// the switch-guarded reader SwitchedVmCoreSlot1C (sub_9EE270) stays file-
// local there).  See the gamemain_gui.cpp definitions for the semantics.
extern int VmCoreField1CWhenSlot6(int obj);
extern int VmCoreField1CWhenNoSlot6(int obj);

// VmCoreSwitchGuardInit (sub_9EDDA0) / VmCoreSwitchEnter (sub_9EDDB0) /
// VmCoreSwitchLeave (sub_9EDE10) -- the three halves of the VM-core switch
// guard (gamemain_gui.cpp): the init zeroes the saved-core out word, the
// enter resolves + switches to the engine's sub-core and returns 1 on a
// switch, the leave switches back.  Exported for gamemain_net.cpp's
// NetOtherPlayerUIPause (0x684710), whose second teardown block runs under
// the guard.
extern void VmCoreSwitchGuardInit(int *saved);
extern char VmCoreSwitchEnter(int *saved);
extern int  VmCoreSwitchLeave(int *saved);

// BankMessageWideResolve (sub_7D65B0, gamemain_gui.cpp) -- the message-key
// wide resolver (the out wide slot + the key slot): the bank-localized
// wide-string build.  Exported for gamemain_net.cpp's NetOtherPlayerUIPause
// (0x684710), which publishes its paused-state text through it.
extern F3SharedBuffer **BankMessageWideResolve(F3SharedBuffer **out,
                                               F3SharedBuffer **key);

extern int VMEntityOfCore(int core);

extern int EntitySubObject(void *obj);

extern BYTE g_unk_1DBE300[0xA8];

extern int MultiplayerPauseOnVMState(void);

extern int PauseGameOnVMState(void);

extern int ArmedPauseOnVMState(int a1);

// PauseDebugRegisterPacket (0xA1AA30 - 0xA1AB5B) -- the pause-debug-instance
// packet-callback registration on the net manager's packet manager (the
// CNetManager +0x04 slot): the id/callback guard, the 1st DNameNode + the
// {ser, recv} handler-pair area, the 2nd DNameNode + the shared-object
// add-ref, the +0x60 fast-path / +0x58 compare gate, the PauseDebugRegisterCopy
// + release sequence, then the two finalizers (whose return value is the
// function's result).  Declared here so the NUI::CGUI activate dispatch
// (CGuiActivate, slot 1 of g_CGuiVtable) can call it.
extern DWORD PauseDebugRegisterPacket(void *pm, int id, void *lock,
                                      void *callback, void *recv, void *ser);

// The shared pause-debug helpers the CGuiPauseDebugSer1/Ser2/Ser3 serialize
// handlers run (defined in gamemain_net.cpp): the two binary-search halves and
// the shared-object node release, plus the CApplicationPacket vftable the
// vftable-reset thunk writes back.  Declared here so the NUI::CGUI pause-debug
// handlers in gamemain_gui.cpp can call them.
extern int PauseDebugSer519LowerSearch(DWORD *obj, int *a2, unsigned short *a3);

extern int PauseDebugSer519UpperSearch(DWORD *obj, int *a2, unsigned short *a3);

extern DWORD PauseDebugSharedNodeRelease(DWORD *obj);

//  The shared-object node ref/finalize helpers and the DNameNode base ctor
//  (defined in gamemain_net.cpp): the add/release helper (the 2-word
//  {vftable, node} shared-object slot writer), the node finalizer, the
//  DNameNode 8-byte base ctor, and the net-manager held gate thunk.
//  Declared here so the interaction-menu close chain (InteractionMenuClose,
//  sub_D71DD0) in gamemain_gui.cpp can call them.
extern DWORD PauseDebugSharedNodeRef(DWORD *obj, DWORD a2);

extern DWORD PauseDebugSharedNodeFinalize(DWORD *obj);

extern void PauseDebugDNameNodeCtor(DWORD *obj);

//  The spinlock acquire / release pair (0x18A6010 / 0x18A5F20, defined in
//  gamemain_audio.cpp): the 3-word lock control block in the single argument.
//  Exported for the NParticleSystem::ThreadedInterface message-queue poster
//  cluster (the 0x20FC364 queue spinlock) in gamemain_gui.cpp.
extern DWORD SpinlockAcquire(DWORD *obj);

extern DWORD SpinlockRelease(DWORD *obj);

extern int NetManagerHeld(void);

//  int SendPausedState(void *obj)   (0x685520) -- the paused-state send
//  tail-call (defined in gamemain_net.cpp); NetSaveGamePublish (the
//  NetManagerHeld branch) feeds it the NetManagerSlot10(GetNetManager())
//  session object.
extern int SendPausedState(void *obj);

//  int SendPauseGamePacket(void *obj, int a2, int a3)  (0x687D90) -- the
//  PauseGamePacket build + send step (defined in gamemain_net.cpp);
//  NetSaveGameLockRelease (the CNetSaveGame post-publish lock-release tail)
//  feeds it the NetManagerSlot10(GetNetManager()) session object with
//  (0, 0) as the unpause notification.
extern int SendPauseGamePacket(void *obj, int a2, int a3);

//  void *GetPauseDebugInstance(void)  (0x67E460) -- the one-time atexit-install
//  + return of the pause-debug instance (defined in gamemain_net.cpp);
//  EngineLockRelease's VM-state notify block feeds it to the PauseDebugSyncMode
//  (sub_67CD10) pause-debug step.
extern void *GetPauseDebugInstance(void);

//  char PauseDebugFmvActive(void *obj)  (sub_1_67D180, 0x67D190 - 0x67D217,
//  135 B) -- the pause-debug instance's FMV-active gate (defined in
//  gamemain_net.cpp): TRUE while the +0x30 FMV stop-state word is 3 / 1 / 2 (a
//  stop request, a received play or a sent play -- three separate +0x34
//  critical-section reads, the last through PauseDebugGetStopState), else FALSE
//  for the idle / finished states 0 / 4 / 5.  Declared here so
//  EngineLockWorkerRecreate (gamemain_gui.cpp) can run the gate that skips the
//  engine-lock worker re-creation step while an FMV runs.
extern char PauseDebugFmvActive(void *obj);

//  The pause-debug thunk helpers the CGuiFrameUpdate VM-state block runs
//  (defined in gamemain_net.cpp): the thunk-record writer (sub_61FEC0), the
//  entity-instance teardown dispatch (sub_6E2F20), the thunk-block release
//  (sub_61FF10), and the pause-debug UI-object ctor (sub_C2B4E0, the
//  PauseDebugUICtor static).  Declared here so the NUI::CGUI frame-update
//  chain in gamemain_gui.cpp can call them.
extern DWORD *PauseDebugThunk(DWORD *obj, int a2);

extern int EntityInstanceTeardown(DWORD *obj, DWORD *local);

//  sub_6E2F20 (0x6E2F20 - 0x6E2F28) -- the entity-instance release thunk
//  (defined in gamemain_net.cpp): the +4 slot of the entity (the entity-instance
//  record-list owner) plus the caller's id arg, tail-fed to the by-id release
//  body (sub_6E2DE0, static in gamemain_net.cpp).  Needed by
//  GuiInputManagerFlush (sub_BB15D0) in gamemain_gui.cpp, which releases the
//  live VM entity with the force flag 1.
extern void EntityInstanceRelease(void *obj, int a2);

extern DWORD PauseDebugThunkRelease(DWORD *obj);

extern DWORD PauseDebugUICtor(DWORD *obj);

//  sub_D2FF40 (0xD2FF40 - 0xD3003A) -- the menu-index membership test
//  (defined in gamemain_gui.cpp): 0 when the id is one of the 31 ids its
//  sub_D2FCC0 list carries ({0 .. 0x1F} minus 8), else 1.  Declared here so
//  the MenuIndexProbe in test_engine.cpp can drive it directly; MenuIndexSelect
//  (sub_D300E0) is its in-module caller.
extern int MenuIndexTest(int id);

//  void *PauseDebugRecordPairBlockCtor(void *obj)  (sub_1_10D6480,
//  0x10D6490 - 0x10D6550, 192 B) -- the ctor of the 40-byte record-pair block
//  the pause-debug sub holds at +0x3C (defined in gamemain_gui.cpp): nulls the
//  two 20-byte NUI record-array holders' { begin, end, cap } triples at +0x08
//  and +0x1C and resizes each holder to two default 48-byte records through
//  the family's NuiVecResizeFill (sub_1_10D7170).  Its in-module caller is
//  GuiPauseSubBlockCtor's +0x3C rebuild step (0x84A823); declared here so the
//  RecordPairProbe in test_engine.cpp can drive it directly (GameThread never
//  rebuilds the GUI bundle).
extern void *PauseDebugRecordPairBlockCtor(void *obj);

extern void *g_CApplicationPacketVtable[6];

//  void CApplicationPacketDtor(void *pkt)  (0x9EDB40 - 0x9EDB47) -- the
//  NTools::CApplicationPacket base destructor (defined in gamemain_net.cpp):
//  the only body is the store of the base vftable back into the object's first
//  word.  It is the "packet vftable reset" every packet build/send scope ends
//  with, and the target the CApplicationPacket-derived classes' scalar deleting
//  destructors tail through.  Declared here so the packet send chains in
//  gamemain_gui.cpp can call it.
extern void CApplicationPacketDtor(void *pkt);

//  int NetClientWaitForPause(void *obj, int keyObject, int waiting)
//  (sub_6AEE30, 0x6AEE30 - 0x6AF266, 1078 B) -- the multi-player pause wait
//  handler (thiscall + `retn 8`: the CGui object in ECX, the entity key
//  object and the "a wait is already posted" flag on the stack).  Defined in
//  gamemain_gui.cpp, which owns the pause-box cluster the handler drives
//  (NotifyBoxSweep / PausePairDropOrRegister / PairBoxKeySearchGate /
//  PauseDebugPairHasEntry / CGuiPausePlayerGate / ListEntryFind_0 /
//  GuiSlotByPlayer / BankStringForId) and the NetClientSideActive name
//  family.  Its only caller in this build is MultiplayerPauseOnVMState
//  (gamemain_net.cpp, 0x619FDC).
extern int NetClientWaitForPause(void *obj, int keyObject, int waiting);

//  void *PauseDebugCtor(void *obj)  (sub_6E4720, 0x6E4720 - 0x6E4739) -- the
//  pause-debug instance ctor step (gamemain_net.cpp): the CGameModePause base
//  ctor, the +0x40 / +0x41 zeroing and the CGameModePauseDebug vftable store.
//  Exported for gamemain_gui.cpp's PauseDebugInstallInstance (sub_674440,
//  NetClientWaitForPause's install step), which builds the 0x44-byte object
//  it hands to the entity-instance teardown.
extern void *PauseDebugCtor(void *obj);

extern int NetHeldCoopFailed(void);

extern void *FinalizeModelHeaders(void *obj, void *a, void *b);

extern int SetEngineService(void);

extern void *GetEngineService(void);

extern void ForwardEngineServiceImpl(void *obj, int key, void *listener);

//  The engine-service impl worker (sub_57B160, 0x57B160 - 0x57B255): under the
//  impl's +0x70 critical section, insert a fresh {key, key, listener, tid}
//  record into the impl's +0x28 sorted record vector when the key has no
//  record yet, then re-sort.  Implemented in engine/gamemain_gui.cpp beside
//  the record-array family (RecordArrayLowerBound / RecordArraySort).
extern void RecordArrayInsertAbsent(void *impl, int key, void *listener);

extern void SetEngineStartedFlag(void);

extern void StartTextureStreamer(void);

extern void *CLoadingScreenCtor(void *obj);

extern void *CGameRendererCtor(void *obj);

extern int CGameRendererApplySavedOptions(void *obj, void *argList, void *a, void *b);

extern void StartWorkerThread(void *obj);

// Filesystem helpers shared from engine/gamemain_filesys.cpp -- the package
// collection content builder (sub_1_EED660 / CPackageDataBuildCollectionEntry)
// builds its LHVFS::CXContentFileSystem through Win32FileSystemCtor and
// initialises the source-path descriptor through F3DescInitSource.
extern void            F3DescInitSource(void *desc, const wchar_t *source);
extern void           *Win32FileSystemCtor(void *obj, F3WString28 *srcPath,
                                           void *fsSub, void *device);
extern void          **GetRequestManagerSlot(void **out);

//  GetMemoryDeviceSlot (engine/gamemain_vfs.cpp, sub_18A4230) -- the
//  LHVFS::CMemoryDevice singleton accessor: on first use it sets the init
//  flag and installs the CMemoryDevice vftable (0x01BF7B60) into the
//  0x212727C singleton's vptr slot, then stores the singleton's address
//  into the caller's out slot (AddRef'd through its vt[1]) and returns the
//  slot.  The XWMA item-check chain compares the codec object's vt[9]
//  stream result against `*GetMemoryDeviceSlot(&s)`.
extern void          **GetMemoryDeviceSlot(void **out);

extern DWORD g_dword_20FC2D0;

// The 16-byte LHSFS::CLegacyMemoryFile object.  The dtor is a real member
// function so its vtable slot keeps the original thiscall + retn 4
// dispatch ABI (ReleaseVideoFile calls vt[0](obj, 1) through the vtable).
struct CLegacyMemoryFile
{
    const void *    vtable;   // +0x00
    F3SharedBuffer *path;     // +0x04 the wide path slot
    DWORD           file;     // +0x08 the open file handle (an LHVFS IFile)
    DWORD           extra;    // +0x0C (zeroed by the open-setup)

    // sub_18004B0 (0x18004B0 - 0x1800502) -- the deleting dtor (thiscall +
    // retn 4, the free-flag on the stack): re-store the CLegacyMemoryFile
    // vtable, release the file handle (vtable slot 2) and null it, release
    // the wide path slot (ReleaseSharedSlotWide), swap the vtable to
    // LHFile::CAFile, and LHFree the object when flag bit 0 is set.
    int Dtor(int freeFlag)
    {
        DWORD *o = (DWORD *)this;
        o[0] = (DWORD)g_CLegacyMemoryFileVtable;
        if (o[2] != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)o[2])[2])((void *)o[2]);
        o[2] = 0;
        ReleaseSharedSlotWide((F3SharedBuffer **)(o + 1));
        o[0] = (DWORD)g_CAFileVtable;
        if (freeFlag & 1)
            LHFree(this);
        return (int)(DWORD)this;
    }
};

// ---------------------------------------------------------------------------
//  NetCoopFailedScreen (0x6904F0, gamemain_net.cpp) exports -- the coop-failed
//  screen body drives this cluster of already-implemented helpers that live
//  (as file-locals) in gamemain_gui.cpp / gamemain_package.cpp / gamethread.cpp.
//  The `static` was dropped from each definition when the coop-failed step
//  started calling them across module lines.
// ---------------------------------------------------------------------------

// gamemain_gui.cpp (0x71C410):
extern BYTE  StartupComponentGateByte(void);
// gamemain_gui.cpp (0x7D4090):
extern DWORD GetCGuiThisObject(void);
// gamemain_gui.cpp (0x71C3F0):
extern int   GetStartupComponent(void);
// gamemain_gui.cpp (0x732230):
extern int   LockGuardedFlag(int obj);
// gamemain_gui.cpp (0x720310):
extern F3SharedBuffer **BankStringLookupAssign(void *container, F3SharedBuffer **out, int *seed);
// gamemain_gui.cpp (0x674030):
extern int   VmCoreSlot58(int core);
// gamemain_gui.cpp (0xBDA140):
extern void  TutorialStoppedThunk(int x, int a2, int a3, int a4);
// gamemain_gui.cpp (0x71F540):
extern int  *SeedWordStore(int *out, int value);
// gamemain_gui.cpp (0x673BB0):
extern int   VmCorePauseManager_1(int core);
// gamemain_gui.cpp (0x7D6E60):
extern int   GuiMessageScreenFlush(int keySlot, int a2, int a3);
// gamemain_gui.cpp (0x6743D0):
extern int   VMCoreSlotCMenuCheck(int core);
//  The armed-pause VM-state step (0x674660), defined in gamemain_gui.cpp
//  next to the VMCoreSlotCMenuCheck / CoreMenuModeActive cluster it shares
//  its helpers with; called (result discarded) by ArmedPauseOnVMState in
//  gamemain_net.cpp.
extern int   VMPauseCoreStep(int core);
// gamemain_gui.cpp (0x640AC0):
extern int  *FieldArray8LowerBoundTwin(int *arr, int *out, int key);
// gamemain_gui.cpp (0x5C1740):
extern F3SharedBuffer **WideSlotFormatInt(F3SharedBuffer **slot, int value);
// gamemain_gui.cpp (0x1A00810):
extern int   WideSlotReplaceAll(F3SharedBuffer **slot, F3SharedBuffer **needle,
                                F3SharedBuffer **replacement);
// gamemain_gui.cpp (0x673BD0):
extern int   CoreNetSaveGame(int core);
// gamemain_gui.cpp (0x61A240):
extern int   EngineSlot28(int obj);
// gamemain_gui.cpp (0x74A620):
extern int   sub_74A620(int obj);
// gamemain_gui.cpp (0x673F70):
extern int   VmCoreField2C_1(int obj);
// gamemain_gui.cpp (0x677320 / 0x674360):
extern int   QuitToFrontEnd(int obj, F3SharedBuffer **nameSlot);
extern int   CoreCloseStep(int core);
//  The AK::String assign (0x19EAA10), defined in gamemain_gui.cpp next to
//  AkStringRelease / the AkPoolAlloc cluster.  thiscall in the original (the
//  8-byte { char *data; unsigned short length; unsigned short capacity; }
//  record in ECX, Src + size on the stack, `retn 8`); the record is the
//  first parameter here and size == -1 means strlen(Src).
extern int  *AkStringAssign(int *str, const char *src, int size);
// gamemain_gui.cpp packet/id primitives:
extern int   CApplicationPacketCtor(int obj);
extern void *NetEntityUniqueIDCtor(void *obj);
extern void *NetEntityUniqueIDSetEntity(void *inner, int entity);
extern void  NetManagerSendPacket(int pkt);
// gamemain_package.cpp (0x61A310):
extern void *GetGameEngineVersionTable(void *obj);
// gamethread.cpp stubs (the script-handle-manager cluster):
extern void *EngineScriptHandleManager_0(void *engine);
extern void  NetSessionResumeStep(void *session);

#endif // GAMEMAIN_INTERNAL_H