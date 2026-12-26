#include <windows.h>
#include <stdio.h>
#include <wchar.h>
#include "engine/engine.h"
#include "engine/gamemain_internal.h"

static LONG WINAPI _CrashHandler(EXCEPTION_POINTERS *ep)
{
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    BYTE *addr = (BYTE *)ep->ExceptionRecord->ExceptionAddress;
    HMODULE h = 0;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                       (const char *)addr, &h);
    printf("!! EXCEPTION 0x%lx at %p (base %p, rva %p)\n",
           (unsigned long)code, (void *)addr, (void *)h,
           (void *)((BYTE *)addr - (BYTE *)h));
    if (code == 0xc0000005 && ep->ExceptionRecord->NumberParameters >= 2)
    {
        CONTEXT *c = ep->ContextRecord;
        printf("!!   AV type=%lu addr=%p eip=%p esp=%p\n",
               (unsigned long)ep->ExceptionRecord->ExceptionInformation[0],
               (void *)ep->ExceptionRecord->ExceptionInformation[1],
               (void *)c->Eip, (void *)c->Esp);
        printf("!!   eax=%08lx ebx=%08lx ecx=%08lx edx=%08lx esi=%08lx edi=%08lx ebp=%08lx\n",
               (unsigned long)c->Eax, (unsigned long)c->Ebx, (unsigned long)c->Ecx,
               (unsigned long)c->Edx, (unsigned long)c->Esi, (unsigned long)c->Edi,
               (unsigned long)c->Ebp);
    }
    DWORD *sp = (DWORD *)ep->ContextRecord->Esp;
    for (int i = 0; i < 32; ++i)
        printf("!!   stk[%02d] esp+%02x: %08lx\n", i, i * 4, (unsigned long)sp[i]);
    {
        MEMORY_BASIC_INFORMATION mbi;
        void *qaddr = (void *)ep->ExceptionRecord->ExceptionInformation[1];
        if (VirtualQuery(qaddr, &mbi, sizeof(mbi)))
            printf("!!   VQ %p: base=%p size=%x state=%lx alloc=%lx prot=%lx\n",
                   qaddr, mbi.BaseAddress, (unsigned)mbi.RegionSize,
                   (unsigned long)mbi.State, (unsigned long)mbi.AllocationProtect,
                   (unsigned long)mbi.Protect);
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        printf("!!   SI lpMinimumApplicationAddress=%p lpMaximumApplicationAddress=%p\n",
               si.lpMinimumApplicationAddress, si.lpMaximumApplicationAddress);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}


// ---- LHVFS::CVirtualFileSystem::AddArchive probe ----
// GameThread never reaches InitFrontendData, so this is the only coverage
// for VirtualFileSystemAddArchive (sub_18AA190) and the 36-byte
// archive-vector cluster it drives: build a VFS, register two archives (the
// second forces the vector's reallocate path), re-register the first (the
// "already in the vector" early-out), then dump the vector.
#define ADDARCH_HEAD(v)   ((void **)((char *)(v) + 0x20))
#define ADDARCH_ENTRY(h)  ((char *)(h)[3])
static void AddArchiveDump(const char *tag, void *vfs)
{
    void **h = ADDARCH_HEAD(vfs);
    printf("ADDARCH %s: node=%p begin=%p end=%p capEnd=%p\n",
           tag, h[0], h[3], h[4], h[5]);
    for (char *e = (char *)h[3]; e < (char *)h[4]; e += 36)
    {
        unsigned cap = *(unsigned *)(e + 28);
        // the name union at +8 is the heap buffer when cap >= 8, otherwise
        // the 8-wchar inline SSO buffer at +8 itself.
        const wchar_t *nm = (cap >= 8) ? *(wchar_t * const *)(e + 8)
                                       : (const wchar_t *)(e + 8);
        printf("ADDARCH %s   entry@%p arch=%p len=%u cap=%u flags=%d name=<%ls>\n",
               tag, e, *(void **)e,
               *(unsigned *)(e + 24), cap, *(int *)(e + 32), nm);
    }
}

static void AddArchiveProbe(void)
{
    void *vfs = LHAlloc(0x54);
    void *a1  = LHAlloc(0x54);
    void *a2  = LHAlloc(0x54);
    F3WString n1, n2;

    VirtualFileSystemCtor(vfs);
    VirtualFileSystemCtor(a1);
    VirtualFileSystemCtor(a2);
    F3WStringReset(&n1);
    F3WStringReset(&n2);
    F3WStringAssign(&n1, L"data1.dat", 10);
    F3WStringAssign(&n2, L"a-longer-archive-name.dat", 25);

    AddArchiveDump("fresh ", vfs);
    printf("ADDARCH add#1 = %ld\n", VirtualFileSystemAddArchive(vfs, a1, &n1, 2, 1));
    AddArchiveDump("after1", vfs);
    printf("ADDARCH add#2 = %ld\n", VirtualFileSystemAddArchive(vfs, a2, &n2, 1, 1));
    AddArchiveDump("after2", vfs);
    printf("ADDARCH dup   = %ld\n", VirtualFileSystemAddArchive(vfs, a1, &n1, 2, 1));
    AddArchiveDump("dup   ", vfs);
    printf("ADDARCH null  = %ld\n", VirtualFileSystemAddArchive(vfs, 0, &n1, 2, 1));

    // ---- VirtualFileSystemRemoveArchive (sub_18A99A0) ----
    // Remove the FIRST archive (a head-of-vector erase with a heap-allocated
    // name -- the shift-down + tail-destroy + temp-string free paths), then
    // re-remove it (the not-found early-out).  Both dispatches also clear
    // the +0x50 "node map built" byte (printed here; the ctor set it to 1).
    printf("ADDARCH +0x50 before = %u\n", ((BYTE *)vfs)[0x50]);
    printf("RMARCH rm a1  = %ld\n", VirtualFileSystemRemoveArchive(vfs, a1));
    AddArchiveDump("rm-a1 ", vfs);
    printf("ADDARCH +0x50 after  = %u\n", ((BYTE *)vfs)[0x50]);
    printf("RMARCH rm a1b = %ld\n", VirtualFileSystemRemoveArchive(vfs, a1));
    printf("RMARCH rm a2  = %ld\n", VirtualFileSystemRemoveArchive(vfs, a2));
    AddArchiveDump("rm-a2 ", vfs);

    F3WStringFree(&n1);
    F3WStringFree(&n2);
    LHFree(vfs);
    LHFree(a1);
    LHFree(a2);
    printf("ADDARCH probe done\n");
}


// ---- VirtualFileSystemReindexArchives (sub_18A9C60) name-index probe ----
// The AddArchive probe's archives are CVirtualFileSystem objects whose vt[6]
// file-list slot is still a stub, so the reindex always took the "null file
// list" early-out.  This probe installs a fake archive whose vt[6] hands back
// a synthesized three-record manifest (each record's e2 at +0x20 being its
// record index) so the whole tail of VirtualFileSystemReindexArchives runs:
// the name join + GetWideStringHash, the sorted-index lower bound, the
// scratch-vector push, the sort + reserve + merge + swap tail, and a second
// archive registering the SAME name to drive the "already indexed" overwrite
// branch (once with a higher, once with a lower flag).
#define IDX_HEAD(v)   ((void **)((char *)(v) + 0x38))
#define IDX_ENTRY(h)  ((char *)(h)[3])

static void NameIndexDump(const char *tag, void *vfs)
{
    void **h = IDX_HEAD(vfs);
    int n = 0;
    printf("IDX %s: node=%p begin=%p end=%p capEnd=%p\n",
           tag, h[0], h[3], h[4], h[5]);
    for (char *e = IDX_ENTRY(h); e < (char *)h[4]; e += 8, ++n)
        printf("IDX %s   [%d] hash=%08x key=%08x (record=%d archive=%d)\n",
               tag, n, *(unsigned *)e, *(unsigned *)(e + 4),
               (*(unsigned *)(e + 4)) >> 12, (*(unsigned *)(e + 4)) & 0xFFF);
}

static void *g_probeFileList;

static long WINAPI ProbeArchiveAddRef(void *obj)
{
    return InterlockedIncrement((volatile LONG *)((char *)obj + 4));
}

static long WINAPI ProbeArchiveRelease(void *obj)
{
    return InterlockedDecrement((volatile LONG *)((char *)obj + 4));
}

static void *WINAPI ProbeGetFileList(void *obj, void **out, int mode,
                                     unsigned int flags)
{
    (void)obj; (void)mode; (void)flags;
    *out = g_probeFileList;
    return out;
}

// the fake archive's vtable: AddRef (1) / Release (2) / the file list (6)
static const void *g_probeArchiveVtable[] =
{
    (const void *)ProbeArchiveAddRef,   // 0 (unused)
    (const void *)ProbeArchiveAddRef,   // 1 -- AddRef
    (const void *)ProbeArchiveRelease,  // 2 -- Release
    0, 0, 0,
    (const void *)ProbeGetFileList,     // 6 -- the file list
};

// the synthesized file list's vtable: only slot 2 (Release) is dispatched
static const void *g_probeFileListVtable[] =
{
    0, 0, (const void *)ProbeArchiveRelease,   // 2 -- Release
};

// build one 36-byte manifest record: the SSO reset + the name assign +
// e1 = 0 + e2 = the record index (the FileManifestRecordInit shape)
static void ProbeSetRecord(F3WString *rec, const wchar_t *text, unsigned int len,
                           unsigned int index)
{
    rec->cap = 7;
    rec->len = 0;
    rec->u.buf[0] = 0;
    F3WStringAssign(rec, text, len);
    rec->e1 = 0;
    rec->e2 = index;
}

static void NameIndexProbe(void)
{
    static const wchar_t *kFirst[3]  = { L"a.txt", L"b.txt", L"c.txt" };
    static const wchar_t *kSecond[3] = { L"a.txt", L"d.txt", L"e.txt" };
    F3WString recs[2][3];
    F3WString listNames[2];
    F3WString archiveName;
    void *vfs = LHAlloc(0x54);
    void *archives[2];
    int i;

    VirtualFileSystemCtor(vfs);
    F3WStringReset(&archiveName);
    F3WStringAssign(&archiveName, L"data1.dat",
                    (unsigned int)wcslen(L"data1.dat"));
    F3WStringReset(&listNames[0]);
    F3WStringAssign(&listNames[0], L"fakeA", 5);
    F3WStringReset(&listNames[1]);
    F3WStringAssign(&listNames[1], L"fakeB", 5);

    for (i = 0; i < 2; ++i)
    {
        void *arch = LHAlloc(0x10);
        void *list = LHAlloc(0x20);
        void *proxy = LHAlloc(4);
        void **head = (void **)((char *)list + 8);
        const wchar_t *const *names = (i == 0) ? kFirst : kSecond;

        *(void **)arch = g_probeArchiveVtable;
        *(DWORD *)((char *)arch + 4) = 1;
        *(void **)list = g_probeFileListVtable;
        *(DWORD *)((char *)list + 4) = 0;
        *(void **)proxy = head;
        head[0] = proxy;
        head[1] = 0;
        head[2] = 0;
        head[3] = recs[i];
        head[4] = (char *)(recs[i] + 3);
        head[5] = (char *)(recs[i] + 3);
        for (int r = 0; r < 3; ++r)
            ProbeSetRecord(&recs[i][r], names[r],
                           (unsigned int)wcslen(names[r]), (unsigned int)r);

        g_probeFileList = list;
        printf("IDX add#%d = %ld\n", i + 1,
               VirtualFileSystemAddArchive(vfs, arch, &archiveName, (i == 0) ? 2 : 3, 1));
        NameIndexDump((i == 0) ? "after1" : "after2", vfs);
        LHFree(list);
        LHFree(proxy);
        archives[i] = arch;
    }

    NameIndexDump("final", vfs);

    // ---- VirtualFileSystemRebuildNodeMap (sub_18AA2D0) ----
    // Clear the +0x50 "node map built" byte and rebuild the node map:
    // the +0x38 index is emptied through VfsNameKeyEraseRange (the erase
    // keeps the block and its capacity; the re-index's merge tail then
    // swaps a freshly built vector in, which is why the rebuilt dump shows
    // different head pointers) and
    // VirtualFileSystemReindexArchives is re-dispatched over every +0x20
    // archive-vector entry.  Both fake archives hand the SAME list back
    // through their vt[6], so the rebuild indexes that one manifest under
    // archive 0 and then re-registers the same three hashes under archive 1
    // (flags 3 > 2, so the in-place overwrite branch wins) -- the index
    // comes back with three entries, all keyed to archive 1, instead of the
    // four the two-different-manifest build left behind.
    {
        void *list  = LHAlloc(0x20);
        void *proxy = LHAlloc(4);
        void **head = (void **)((char *)list + 8);

        *(void **)list = g_probeFileListVtable;
        *(DWORD *)((char *)list + 4) = 0;
        *(void **)proxy = head;
        head[0] = proxy;
        head[1] = 0;
        head[2] = 0;
        head[3] = recs[0];
        head[4] = (char *)(recs[0] + 3);
        head[5] = (char *)(recs[0] + 3);
        for (i = 0; i < 3; ++i)
            ProbeSetRecord(&recs[0][i], kFirst[i],
                           (unsigned int)wcslen(kFirst[i]), i);

        g_probeFileList = list;
        ((BYTE *)vfs)[0x50] = 0;              // mark the node map stale
        printf("REBUILD result = %ld\n", VirtualFileSystemRebuildNodeMap(vfs));
        printf("REBUILD +0x50 after = %u\n", ((BYTE *)vfs)[0x50]);
        NameIndexDump("rebuilt", vfs);

        LHFree(list);
        LHFree(proxy);
    }

    F3WStringFree(&archiveName);
    F3WStringFree(&listNames[0]);
    F3WStringFree(&listNames[1]);
    LHFree(vfs);
    printf("IDX probe done\n");
}

// ---- front-end error handler probe ----
// InitFrontendData (0x61B0F8) installs the level-0 handler FrontendLogError
// (sub_61A840) on the LHVFS::CWin32Device and the level-1 no-op
// FrontendFatalErrorNoop (sub_6199B0), but GameThread never reaches it, so
// this probe drives the whole chain by hand:
//   GetWin32DeviceSlot   (0x18C4270 -- brings the device + its 1204-entry
//                         LHVFS_REQSTAT status-name map up)
//   Win32DeviceStatusNameFor (sub_18C4030 -- NameMapTreeLowerBound over the
//                         +0x44 map, both the mapped-code arm and the
//                         unmapped-code "format the bare %u" arm)
//   FormatSharedSlotWide (sub_19FFEC0 -- the wide varargs logger)
//   FrontendLogError     (sub_61A840 -- the handler itself)
// The three status codes below pick a short mapped name (SSO, cap < 8), a long
// mapped name (the heap buffer, cap >= 8) and an unmapped code.
static void FrontendErrorProbe(void)
{
    static const unsigned int kCodes[3] = { 2u, 0xA0000001u, 0x00130007u };
    void *device = 0;
    int i;

    GetWin32DeviceSlot(&device);                  // sub_18C4270
    printf("FEERR device = %p\n", device);

    for (i = 0; i < 3; ++i)
    {
        F3WString name;
        const wchar_t *text;

        Win32DeviceStatusNameFor(device, &name, kCodes[i]);
        text = (name.cap < 8) ? (const wchar_t *)name.u.buf
                              : (const wchar_t *)name.u.ptr;
        printf("FEERR status[%08x] cap=%u len=%u name=<%ls>\n",
               kCodes[i], name.cap, name.len, text);

        // WideRecordReset (sub_435780): drop the heap buffer, back to SSO.
        if (name.cap >= 8)
            LHFree((void *)name.u.ptr);
        name.cap = 7;
        name.len = 0;
        name.u.buf[0] = 0;
    }

    // the formatter the handler logs through, shown verbatim
    {
        F3SharedBuffer *slot = 0;
        InitSharedSlotWide(&slot);
        FormatSharedSlotWide(&slot, L"%s (%u) #%08x",
                             L"ERROR_SUCCESS", 0u, 0x1234ABCDu);
        printf("FEERR msg=<%ls>\n", GetSharedSlotWide(&slot));
        ReleaseSharedSlotWide(&slot);
    }

    // The > 4096-code-unit format arm: the scratch-vector grow chain
    // (WcharVectorResize sub_1_404A80 -> WcharVectorInsertGrow sub_1_404E30 ->
    // WcharArrayAlloc sub_405550) that replaces the direct allocation the
    // formatter used before the family was implemented.  A 4500-code-unit
    // format needs a 4500 + 4096 = 8596-code-unit buffer; the result must come
    // back verbatim and the temporary must free cleanly.
    {
        static wchar_t longFmt[4501];
        F3SharedBuffer *slot = 0;
        const wchar_t *text;
        int i;

        for (i = 0; i < 4500; ++i)
            longFmt[i] = (wchar_t)(L'a' + (i % 26));
        longFmt[4500] = 0;

        InitSharedSlotWide(&slot);
        FormatSharedSlotWide(&slot, longFmt);
        text = GetSharedSlotWide(&slot);
        printf("FEERR long len=%u first=%c last=%c\n",
               (unsigned int)wcslen(text), text[0], text[wcslen(text) - 1]);
        ReleaseSharedSlotWide(&slot);
    }

    // the level-0 handler itself (GetLastError + the whole chain above)
    SetLastError(0x00000006u);                    // ERROR_INVALID_HANDLE
    printf("FEERR FrontendLogError = %d\n", FrontendLogError(0x1234ABCD));

    // XApiErrorReport (sub_18C42C0 -- the Win32DeviceLogErrorHandler twin
    // without its leading GetLastError, so the code comes from the caller):
    // the mapped-code arm ("%s (%u) #%08x", the long heap-buffer status name)
    // and the unmapped arm ("REQUEST FAILED (%u) #%08x").  Each call sets its
    // own L"ERROR" slot through SetSlotWide and releases it again, so the
    // trailing g_WideSlotCount decrement must come back to the balanced value
    // and the returned decrement result is that counter's post-decrement value.
    {
        DWORD before = g_WideSlotCount;
        int   rMapped    = XApiErrorReport(0xA0000001u, 0x1234ABCDu);
        DWORD midCount   = g_WideSlotCount;
        int   rUnmapped  = XApiErrorReport(0x00130007u, 0x1234ABCDu);
        printf("FEERR XApiErrorReport ret=%d,%d wideSlots=%u->%u->%u\n",
               rMapped, rUnmapped, (unsigned int)before,
               (unsigned int)midCount, (unsigned int)g_WideSlotCount);
    }
    printf("FEERR probe done\n");
}


// ---- MenuIndexTest probe ----
// GameThread never reaches the GuiInputManagerUpdate menu-index switch with a
// populated object, so this is the only coverage for MenuIndexTest (sub_D2FF40)
// and the grow-only int list its MenuIndexListFill (sub_D2FCC0) seeds: 31 ids
// ({0 .. 0x1F} minus 8) pushed through the sub_1_D31340 push_back, which
// rebuilds the buffer at 1.5x (capacity 1, 2, 3, 4, 6, 9, 13, 19, 28, 42 for
// the 31 ids), then scans it and frees both the buffer and the 4-byte proxy
// block.  Every id in the list must read back 0 and every id outside it (8,
// 0x20, 0x21, -1) must read back 1.
static void MenuIndexProbe(void)
{
    static const int kIds[8] = { 0, 7, 8, 9, 31, 32, 33, -1 };
    int i;

    for (i = 0; i < 8; ++i)
        printf("MENUIDX id=%d -> %d\n", kIds[i], MenuIndexTest(kIds[i]));

    printf("MENUIDX probe done\n");
}


// ---- option-map insert probes (Detail + Int + Float) ----
// FindDetailOptionValue's / FindIntOptionValue's / FindFloatOptionValue's insert
// paths (their maps' hinted-insert / node-builder red-black machinery) never run
// on the GameThread path (the LHXML parse engine is a stub, so the option maps
// stay empty), so these probes drive them directly: build a fresh map, insert
// six out-of-order keys, re-read each through the hit path, and in-order-walk
// the tree to verify the keys came out sorted and the count matches.
static int g_optinsWalked;

static void OptionInsWalk(F3OptionNode *node)
{
    if (node->leaf != 0)
        return;
    OptionInsWalk(node->link0);
    printf("OPTINS walk %s -> %d\n", node->key ? node->key->data : "(null)",
           *(int *)&node->keyLen);
    ++g_optinsWalked;
    OptionInsWalk(node->link2);
}

// findFn = the map's get-or-insert reader (FindDetailOptionValue /
// FindIntOptionValue / FindFloatOptionValue); all three hand back the +0x10
// value cell as DWORD* (the probe stores raw ints through it -- the float map's
// cell is a float, but the walk only checks the round-tripped word).
typedef DWORD *(*FOptInsFindFn)(F3OptionMap *obj, F3SharedBuffer **keySlot);

static void OptionInsRun(const char *tag, F3OptionMap *map, FOptInsFindFn findFn)
{
    static const char *keys[6] = { "delta", "alpha", "echo", "bravo", "charlie", "foxtrot" };
    int i;

    for (i = 0; i < 6; ++i)
    {
        F3SharedBuffer *key = 0;
        SetSharedSlot(&key, keys[i], -1);
        DWORD *cell = findFn(map, &key);
        if (cell != 0)
            *(int *)cell = 100 + i;
        printf("OPTINS %s ins %s -> cell=%p\n", tag, keys[i], (void *)cell);
        ReleaseSharedSlot(&key);
    }

    for (i = 0; i < 6; ++i)
    {
        F3SharedBuffer *key = 0;
        SetSharedSlot(&key, keys[i], -1);
        DWORD *cell = findFn(map, &key);
        printf("OPTINS %s hit %s -> %d\n", tag, keys[i], cell != 0 ? *(int *)cell : -1);
        ReleaseSharedSlot(&key);
    }

    // a null key block exercises the slot-key-null branch of the lookup /
    // insertion condition (it must not disturb the tree)
    {
        F3SharedBuffer *key = 0;
        DWORD *cell = findFn(map, &key);
        printf("OPTINS %s nullkey -> cell=%p count=%u\n", tag, (void *)cell,
               (unsigned int)map->count);
    }

    printf("OPTINS %s count=%u\n", tag, (unsigned int)map->count);
    g_optinsWalked = 0;
    OptionInsWalk(map->root->link1);
    printf("OPTINS %s walked=%d\n", tag, g_optinsWalked);
}

static void OptionInsertProbe(void)
{
    F3OptionMap detailMap;
    F3OptionMap intMap;
    F3OptionMap floatMap;

    InitDetailOptionMap(&detailMap, 0, 0);
    InitIntOptionMap(&intMap, 0, 0);
    InitFloatOptionMap(&floatMap, 0, 0);

    OptionInsRun("detail", &detailMap, FindDetailOptionValue);
    OptionInsRun("int", &intMap, FindIntOptionValue);
    OptionInsRun("float", &floatMap, FindFloatOptionValue);

    printf("OPTINS probe done\n");
}


// ---- PauseDebugRecordPairBlockCtor (sub_1_10D6480) record-pair probe ----
// The pause-debug sub's +0x3C block: two 20-byte NUI record-array holders side
// by side, each seeded with two default 48-byte records by the family's
// NuiVecResizeFill (sub_1_10D7170).  Build one exactly the way
// GuiPauseSubBlockCtor's +0x3C rebuild step does (LHAlloc(40) + the ctor),
// dump both holders' { begin, end, cap } triples and both records, then tear
// it down the way GuiPauseSubBlockRelease does (the two guarded frees +
// triple clears + the block free).
static void RecordPairDump(const char *tag, char *block)
{
    int half;

    for (half = 0; half < 2; half++)
    {
        char *holder = block + 20 * half;
        char *begin  = *(char **)(holder + 0x08);
        char *end    = *(char **)(holder + 0x0C);
        char *capEnd = *(char **)(holder + 0x10);
        char *rec;
        int slot = 0;

        printf("RECPAIR %s holder%d@%p begin=%p end=%p capEnd=%p records=%d\n",
               tag, half, (void *)holder, (void *)begin, (void *)end, (void *)capEnd,
               begin ? (int)((end - begin) / 48) : 0);
        for (rec = begin; rec && rec < end; rec += 48, slot++)
            printf("RECPAIR %s holder%d record%d flag=%d f=(%g,%g,%g) quad=(%g,%g,%g,%g) i=(%d,%d)\n",
                   tag, half, slot, (int)(unsigned char)rec[0],
                   *(float *)(rec + 0x04), *(float *)(rec + 0x08), *(float *)(rec + 0x0C),
                   *(float *)(rec + 0x10), *(float *)(rec + 0x14),
                   *(float *)(rec + 0x18), *(float *)(rec + 0x1C),
                   *(int *)(rec + 0x20), *(int *)(rec + 0x24));
    }
}

static void RecordPairProbe(void)
{
    char *block = (char *)LHAlloc(40);

    PauseDebugRecordPairBlockCtor(block);
    RecordPairDump("built", block);

    //  GuiPauseSubBlockRelease's +0x3C teardown: the guarded +0x1C free with
    //  the +0x1C / +0x20 / +0x24 triple clear, the guarded +0x08 free with the
    //  +0x08 / +0x0C / +0x10 triple clear, then the block free.
    if (*(int *)(block + 0x1C) != 0)
        LHFree((void *)*(int *)(block + 0x1C));
    *(int *)(block + 0x1C) = 0;
    *(int *)(block + 0x20) = 0;
    *(int *)(block + 0x24) = 0;
    if (*(int *)(block + 0x08) != 0)
        LHFree((void *)*(int *)(block + 0x08));
    *(int *)(block + 0x08) = 0;
    *(int *)(block + 0x0C) = 0;
    *(int *)(block + 0x10) = 0;
    LHFree((void *)block);

    //  a second build proves the family reallocates cleanly from a fresh block
    block = (char *)LHAlloc(40);
    PauseDebugRecordPairBlockCtor(block);
    RecordPairDump("rebuild", block);
    LHFree((void *)*(int *)(block + 0x1C));
    LHFree((void *)*(int *)(block + 0x08));
    LHFree((void *)block);

    printf("RECPAIR probe done\n");
}


int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);   // unbuffered (see output on crash)
    AddVectoredExceptionHandler(1, _CrashHandler);

    // Compute the shared-memory mapping name the same way GameThread does.
    WCHAR path[MAX_PATH];
    GetModuleFileNameW(NULL, path, MAX_PATH);
    const WCHAR *p = wcsrchr(path, 0x5C);   // backslash
    if (!p) p = wcsrchr(path, 0x2F);         // slash
    if (p) p++;
    WCHAR name[1024];
    swprintf(name, 1024, L"-=[SMS_%s_SMS]=-", p);
    printf("TEST: path=%ls name=%ls\n", path, name);

    // Create the mapping so GameThread's load succeeds.
    HANDLE hMap = CreateFileMappingW(NULL, NULL, PAGE_READWRITE, 0, 0x6C4, name);
    printf("created mapping %ls = %p (err=%lu)\n", name, (void*)hMap, (unsigned long)GetLastError());

    printf("before GameThread: GetWorker() = %p\n", GetWorker());
    GameThread((void*)42);
    printf("after GameThread: GetWorker() = %p\n", GetWorker());
    AddArchiveProbe();
    NameIndexProbe();
    FrontendErrorProbe();
    MenuIndexProbe();
    OptionInsertProbe();
    RecordPairProbe();
    printf("GAME_THREAD_OK\n");
    if (hMap) CloseHandle(hMap);
    return 0;
}
