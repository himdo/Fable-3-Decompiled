// Fable 3 (Fable3.exe) — application entry point.
//
// WinMain drives the framework and engine modules. Each subsystem lives in
// its own folder (framework/, engine/, save/) with a header + source, so the
// reconstruction can grow one module at a time. See README.md for the layout
// and the plan for future modules.
//
// Original image layout (x86 PE32, image base 0x00400000, GUI subsystem):
//   0x00401000 - 0x01AD4000  .text   application + CRT / game code (~23.5 MB)
//   0x01AD4000 - 0x01AD5000  .orpc   COM import descriptors
//   0x01AD5000 - 0x01AD576C  .idata  import directory
//   0x01AD576C - 0x01C83000  .rdata  read-only data (vtables, literals)
//   0x01C83000 - 0x02130000  .data   writable data / globals
//   0x02130000 - 0x02133000  .lhmem / .lhtrc / .tls   Lionhead data sections
//   0x02133000 - 0x02245000  .rsrc   resources (~1.1 MB)
//
// Entry chain (from IDA, symbols stripped):
//     entry 0x1523B39:   call ___security_init_cookie; jmp __tmainCRTStartup
//     0x15239BB:         __tmainCRTStartup  ->  call _WinMain@16
//     0x005CF170:        WinMain  (369 bytes)

#define _CRT_SECURE_NO_WARNINGS   // original used wcstombs / _s APIs

#include <windows.h>
#include <wchar.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "framework/framework.h"
#include "engine/engine.h"
#include "save/save.h"

#pragma comment(lib, "kernel32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "gdi32.lib")

// ---- globals referenced by WinMain ----
// Cross-module flags set when -loadsavegame is given; the save engine reads
// them later. (Move to a shared common/ header once another module needs them.)
static BYTE g_byte_1DBD01B = 0;  // 0x1DBD01B: set 1 when -loadsavegame is given
static BYTE g_byte_1C86BD9 = 0;  // 0x1C86BD9: set 0 when -loadsavegame is given

#ifdef FABLE3_WAIT_FOR_DEBUGGER
// ============================================================
//  WaitForDebuggerOrTimeout  -- debug-build-only convenience (NOT part of the
//  original). Compiled only when FABLE3_WAIT_FOR_DEBUGGER is defined: the debug
//  build (build_vs2008_debug.bat, output Debug/Win32) defines it, the release
//  build (build_vs2008.bat, output Release/Win32) does not, so this pause is
//  present in debug builds and entirely absent from release builds.
//
//  The reconstructed Fable3.exe is a small GUI exe that, when launched
//  through the FableLauncher -> F3Secu -> Fable3 chain, starts running (and
//  can exit) before a debugger has time to attach by name. To make attach-by-
//  name reliable, pause at the very start of the process and spin until a
//  debugger is attached (PEB->BeingDebugged set), so the process stays alive
//  and halted-in-user-code long enough to attach to.
//
//  Controlled by the FABLE3_WAIT_DEBUGGER_MS environment variable
//  (inherited through CreateProcess by the launch chain):
//      unset          -> 10000 (default: wait up to 10 s for a debugger)
//      FABLE3_WAIT_DEBUGGER_MS=0    -> no wait (run immediately)
//      FABLE3_WAIT_DEBUGGER_MS=-1   -> wait indefinitely until a debugger attaches
//      FABLE3_WAIT_DEBUGGER_MS=<n>  -> wait up to <n> ms
//
//  The default used to be 60000.  It is deliberately short now: when the game
//  is started for play nothing ever attaches, and during the whole of that
//  minute Fable3.exe sits at the top of WinMain doing nothing but
//  IsDebuggerPresent() + Sleep(50) -- still at its ~10 MB pre-init footprint.
//  The FableLauncher -> F3Secu -> Fable3 chain waits for the game to come up
//  and gives up around the 60 s mark, so it tears the whole chain down and the
//  window appears only to close again moments later.  A 10 s budget still
//  covers an attach-by-name (and run_and_debug.bat, the crash-hunt loop, sets
//  60000 explicitly because cdb attaches to a pid it discovers itself).
// ============================================================
static void WaitForDebuggerOrTimeout(void)
{
    long timeoutMs = 10000;   // default: wait up to 10 seconds
    const char *env = getenv("FABLE3_WAIT_DEBUGGER_MS");
    if (env != NULL && *env != '\0')
        timeoutMs = strtol(env, NULL, 10);

    const int indefinite = (timeoutMs < 0);
    if (timeoutMs == 0)       // explicitly disabled
        return;

    OutputDebugStringA("[Fable3] Waiting for debugger to attach...\n");
    const DWORD start = GetTickCount();
    for (;;)
    {
        if (IsDebuggerPresent())
        {
            OutputDebugStringA("[Fable3] Debugger attached; continuing.\n");
            break;
        }
        if (!indefinite && (long)(GetTickCount() - start) >= timeoutMs)
            break;          // timed out without a debugger -> proceed normally
        Sleep(50);
    }
}
#endif // FABLE3_WAIT_FOR_DEBUGGER  (the debugger-wait pause only -- the page-heap
//       diagnostic below is compiled in BOTH configurations now: the Release
//       build started crashing the same c0000374, and F3_PAGEHEAP gates it, so
//       a normal run of either build is unaffected)

// ============================================================
//  EnablePageHeapIfRequested  -- diagnostic (NOT part of
//  the original).  The intermittent `Critical error detected c0000374`
//  (heap corruption) has no stable detection site: it surfaces at whichever
//  free() first walks the damaged region, so the break moves between runs.
//  Page heap moves the break to the *offending* access instead (writes past
//  the end of a block / reads of a freed block land on a guard page and fault
//  immediately), which is what is needed to pin the corrupting write down.
//
//  HKLM Image-File-Execution-Options cannot be written here (gflags needs
//  elevation and the loop shell is not elevated), so page heap is enabled at
//  runtime on the process default heap instead, gated by F3_PAGEHEAP so a
//  normal run is unaffected:
//
//      set F3_PAGEHEAP=1 && run_debug.bat
//
//  HeapEnableTerminationOnCorruption is set alongside it so the process still
//  stops at the free that first notices the damage if page heap does not
//  catch the write itself.
//
//  heapapi.h is absent from this SDK (v7.1 Include has no heapapi.h and
//  WinNT.h's _HEAP_INFORMATION_CLASS stops at HeapEnableTerminationOnCorruption),
//  so the two constants the diagnostic needs are declared locally.
// ============================================================
#define F3_HEAP_DEBUGGING_INFO          ((HEAP_INFORMATION_CLASS)3)  // HeapDebuggingInfo
typedef struct _F3PageHeapEntry
{
    ULONG_PTR Flags;         // 0 = let the guard-page AV break
    SIZE_T    CommitThreshold;
} F3PageHeapEntry;

//  Whether it took is reported through HeapQueryInformation into the debug
//  output, because the build is /MT + /DNDEBUG (release static CRT, no debug
//  heap): the _CrtSetDbgFlag route is not available here at all.
static void ReportHeapState(const char *what)
{
    DWORD classBuf[8];
    DWORD returnLength = 0;
    HANDLE hHeap = GetProcessHeap();

    if (hHeap != NULL &&
        HeapQueryInformation(hHeap, (HEAP_INFORMATION_CLASS)3,   // HeapDebuggingInfo
                             classBuf, sizeof(classBuf), &returnLength))
    {
        char msg[160];
        wsprintfA(msg, "[Fable3] %s: page-heap Flags=%08X CommitThreshold=%Iu\n",
                  what, classBuf[0], (unsigned int)classBuf[1]);
        OutputDebugStringA(msg);
    }
    else
    {
        OutputDebugStringA("[Fable3] HeapQueryInformation(HeapDebuggingInfo) failed\n");
    }
}

static void EnablePageHeapIfRequested(void)
{
    int requested = (getenv("F3_PAGEHEAP") != NULL);
    //  [rel10] F3_PAGEHEAP does not survive the FableLauncher -> F3Secu ->
    //  Fable3 launch chain (the original launcher + security binaries rebuild
    //  the environment block, so the var is gone by the time WinMain runs),
    //  so also accept a marker file next to the exe -- Debug\Win32\F3_PAGEHEAP.on
    //  -- to turn the diagnostic on without depending on the environment.
    if (!requested)
    {
        char marker[MAX_PATH];
        if (GetModuleFileNameA(NULL, marker, MAX_PATH) > 0)
        {
            char *slash = strrchr(marker, '\\');
            if (slash != NULL)
            {
                strcpy_s(slash + 1, MAX_PATH - (size_t)(slash + 1 - marker),
                         "F3_PAGEHEAP.on");
                FILE *f = fopen(marker, "r");
                if (f != NULL)
                {
                    fclose(f);
                    requested = 1;
                }
            }
        }
    }
    if (!requested)
        return;

    HANDLE hHeap = GetProcessHeap();
    if (hHeap == NULL)
        return;

    // The game heap is the CRT heap (common.cpp's malloc/free slots), not the
    // process heap, so the process-heap call below alone never moved a single
    // game allocation onto page heap.  Re-point the engine heap table at a
    // dedicated page-heap heap as well.
    F3GameHeapUsePageHeap();

    F3PageHeapEntry pageHeap;
    pageHeap.Flags = 0;                  // no PAGE_HEAP_NO_USER_FAST_FAIL
    pageHeap.CommitThreshold = 0;
    BOOL okPage = HeapSetInformation(hHeap, F3_HEAP_DEBUGGING_INFO,
                                     &pageHeap, sizeof(pageHeap));

    DWORD terminate = 1;
    BOOL okTerm = HeapSetInformation(hHeap, HeapEnableTerminationOnCorruption,
                                     &terminate, sizeof(terminate));

    {
        char msg[160];
        wsprintfA(msg, "[Fable3] F3_PAGEHEAP: HeapSetInformation(page)=%d "
                       "(err=%lu) termination=%d (err=%lu)\n",
                  (int)okPage, GetLastError(), (int)okTerm, GetLastError());
        OutputDebugStringA(msg);
    }
    ReportHeapState("after enable");
}

// ============================================================
//  WinMain  (0x005CF170 - 0x005CF2E1)  -- Fable 3 entry point
//
//  int __stdcall WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
//  1. Single-instance named mutex "Local\FableIII". If a second instance
//     starts (ERROR_ALREADY_EXISTS), focus the existing "Fable 3" window and
//     return -1.
//  2. FrameworkInit, parse -loadsavegame <path>, then run the engine
//     (RunGame), FrameworkShutdown, release the mutex, return the
//     engine's exit code.
// ============================================================
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance,
                   LPSTR lpCmdLine, int nShowCmd)
{
#ifdef FABLE3_WAIT_FOR_DEBUGGER
    // --- debug hook: pause until a debugger attaches (see above) ---
    WaitForDebuggerOrTimeout();
#endif

    // --- diagnostic: opt-in page heap + checked game heap for the c0000374
    //     hunt (see above; no-op unless F3_PAGEHEAP is set) ---
    EnablePageHeapIfRequested();

    // --- single-instance guard ---
    HANDLE hMutex = CreateMutexA(NULL, TRUE, "Local\\FableIII");
    if (GetLastError() == ERROR_ALREADY_EXISTS)   // 183: an instance is already running
    {
        HWND hwnd = FindWindowA("Fable 3", NULL);
        if (hwnd != NULL)
        {
            ShowWindow(hwnd, SW_SHOW);      // 5
            ShowWindow(hwnd, SW_RESTORE);   // 9
            SetForegroundWindow(hwnd);
        }
        ReleaseMutex(hMutex);
        return -1;
    }

    FrameworkInit();   // framework init (refcounted)

    // --- parse the command line for -loadsavegame <path> ---
    int nArgs = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &nArgs);
    for (int i = 0; i < nArgs; ++i)
    {
        if (wcscmp(argv[i], L"-loadsavegame") == 0)
        {
            char dest[256];
            wcstombs(dest, argv[i + 1], 0xFF);   // wide -> narrow (up to 255 chars)
            SetSaveGamePath(SaveGameSlot(), dest);   // tell the engine which save to load
            g_byte_1DBD01B = 1;
            g_byte_1C86BD9 = 0;
        }
    }
    LocalFree(argv);

    // --- run the game ---
    int result = RunGame((int)hInstance, lpCmdLine, nShowCmd);
    FrameworkShutdown();   // framework shutdown (refcounted)
    if (hMutex != NULL)
        ReleaseMutex(hMutex);
    return result;
}
