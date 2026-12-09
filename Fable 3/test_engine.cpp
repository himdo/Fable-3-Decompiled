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

    F3WStringFree(&n1);
    F3WStringFree(&n2);
    LHFree(vfs);
    LHFree(a1);
    LHFree(a2);
    printf("ADDARCH probe done\n");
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
    printf("GAME_THREAD_OK\n");
    if (hMap) CloseHandle(hMap);
    return 0;
}
