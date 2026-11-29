// Fable 3 — CWorkerWin32 module (the 664-byte main worker object + registry).
//
// The main worker (NSystem::CWorkerWin32) is allocated by RunGame
// (LHAlloc(664)), constructed with CWorkerWin32Ctor, published as the current
// worker (g_WorkerPair, dword_20FC8F0/20FC8F4), and disposed through the
// byte-identical DisposeWorker SEH handler, which calls the worker's
// deleting destructor (vtable[0]).
#ifndef F3_WORKER_H
#define F3_WORKER_H

#include <windows.h>
#include "object_registry.h"
#include "common/common.h"   // F3SharedBuffer

// A callback the engine invokes on its worker threads.
typedef int (*F3CallbackFn)(void);

// A __thiscall "set worker callback" method (worker in ECX, callback on the
// stack, callee cleans the arg via ret 4) used to install a worker callback.
typedef F3CallbackFn (__thiscall *F3ThiscallSetFn)(void *, F3CallbackFn);

// Pre-translate message hook installed by SetPreTranslate (0x18F6F20; the
// original installs XLivePreTranslateMessage). Runs under the worker CS
// before each queued message is translated / dispatched; a non-zero return
// means the message was handled (skip TranslateMessage / DispatchMessageA).
typedef int (WINAPI *F3PreTranslateFn)(LPMSG msg);

// ============================================================
//  CWorkerWin32  -- the main worker object (NSystem::CWorkerWin32, 664 bytes)
//
//  Layout (offsets match the original so events / hInstance / nShowCmd / timing
//  sit where the rest of the engine expects them):
//    +0    vtable
//    +4    critical section (24 bytes on x86)
//    +156  event1   +288 event2   +420 event3   +552 event4  (auto-reset)
//    +560  hInstance   +564 nShowCmd
//    +604  pauseGameOnVMState (+0x25C)    +608  multiplayerPauseOnVMState (+0x260)    +612  armedPauseOnVMState (+0x264)    +620  onResetDevice (+0x26C)
//    +624  preTranslate (+0x270)  +628 requested display-mode width (+0x274)    +632 height (+0x278)    +636 fullscreen byte (+0x27C)    +637 refresh byte (+0x27D)
//    +641  pending flag (+0x281)    +642 done flag (+0x282)    +648 shown    +649 ready
//    +656  timing (double, seconds since engine start)
// ============================================================
typedef struct CWorkerWin32
{
    void *           vtable;        // +0
    CRITICAL_SECTION cs;            // +4  (24 bytes on x86)
    char             _pad1[128];    // +28  .. +156
    HANDLE           event1;        // +156
    char             _pad2[128];    // +160 .. +288
    HANDLE           event2;        // +288
    char             _pad3[128];    // +292 .. +420
    HANDLE           event3;        // +420
    char             _pad4[128];    // +424 .. +552
    HANDLE           event4;        // +552
    int              workerState;   // +556 pump state (0 idle / 1 window / 2 message / 3 shutdown)
    int              hInstance;     // +560
    int              nShowCmd;      // +564
    HWND             hwnd;          // +568 (0x238) main window handle (CreateWorkerWindow)
    int              f_023C;        // +572 (0x23C)
    int              f_0240;        // +576 (0x240) display-mode field (F3DisplayMode +0)
    int              windowWidth;   // +580 (0x244) requested client width
    int              windowHeight;  // +584 (0x248) requested client height
    int              windowFlags;   // +588 (0x24C) byte0 = fullscreen, byte1 (0x24D) = refresh byte
    int              f_0250;        // +592 (0x250) display-mode field (F3DisplayMode +36)
    void *           sharedBlock;   // +596 (0x254) refcounted shared block (window class name at +0)
    F3CallbackFn     onCreateDevice;     // +600 (0x258) on-create-device callback
    F3CallbackFn     pauseGameOnVMState; // +604 (0x25C) pause-game VM-state callback (setter SetPauseGameOnVMState)
    F3CallbackFn     multiplayerPauseOnVMState; // +608 (0x260) multi-player pause VM-state callback (setter SetMultiplayerPauseOnVMState)
    F3CallbackFn     armedPauseOnVMState; // +612 (0x264) audio-armed / window-placement VM-state callback (setter SetArmedPauseOnVMState)
    F3CallbackFn     netHeldCoopFailed; // +616 (0x268) net-held coop-failed callback (setter SetNetHeldCoopFailed)
    F3CallbackFn     onResetDevice; // +620 (0x26C) on-reset-device callback
    F3PreTranslateFn preTranslate;  // +624 (0x270) pre-translate hook (XLive; setter SetPreTranslate)
    int              displayPendingWidth;     // +628 (0x274) requested client width (sub_18F6BA0)
    int              displayPendingHeight;    // +632 (0x278) requested client height (sub_18F6BA0)
    char             displayPendingFullscreen; // +636 (0x27C) requested fullscreen byte (sub_18F6BA0)
    char             displayPendingRefresh;    // +637 (0x27D) requested refresh byte (sub_18F6BA0)
    char             _padEndFull[3];         // +638 .. +640
    char             displayModePending;      // +641 (0x281) display-mode change pending (set by sub_18F6BA0)
    char             displayPendingDone;     // +642 (0x282) completion flag (sub_18F6BA0's success check)
    char             _pad7a2[5];    // +643 .. +647
    char             shown;         // +648 (0x288) set by EnsureWorkerWindow
    char             ready;         // +649 (0x289) set by EnsureWorkerWindow
    char             _pad7b[6];     // +650 .. +656
    double           timing;        // +656 .. +664
} CWorkerWin32;

// Compile-time check: the object must be exactly 664 bytes (LHAlloc(664)).
typedef char CWorkerWin32SizeCheck[(sizeof(CWorkerWin32) == 664) ? 1 : -1];

// CWorkerWin32Ctor (0x18F7040) -- construct the main worker (see worker.cpp).
void *CWorkerWin32Ctor(void *obj, int hInstance, int nShowCmd);

// 0x18A88E0 - seconds since engine start. Reads the globals InitEngineTime captures
// (qword_20B5FC0 / dbl_20B5FB8); lazily captures them on the first call so
// the first call still returns valid seconds.  [NOT byte-identical].
double GetEngineTime(void);

// 0x18A89A0 - one-time engine-time init: captures the QPC start counter and
// frequency (globals 0x020B5FC0 / 0x020B5FB8) that GetEngineTime's pump code
// reads. Returns the start counter's high 32 bits & 0x7FFFFFFF on the first
// call, 0 afterwards; both original callers discard the return value.
int InitEngineTime(void);

// 0x18F6A40 - return the current worker (dword_20FC8F0). Used pervasively by
// the engine to reach the current CWorkerWin32.
void *GetWorker(void);

// 0x18F0180 - clear the current-thread-id marker (dword_1E2ED70 / g_dword_1E2ED70)
// to -1 (the "reset to -1 on shutdown" step).  __cdecl, no args, no return.
void ClearCurrentThreadId(void);

// 0x1E2ED70 - the current-thread-id marker (read/written by this module and
// the worker-slot wait/flush step). Exported so luavm.cpp can share it.
extern long g_dword_1E2ED70;

// 0x18CB6A0 - flush the pending device-operation object lists of the 64-byte
// container (0x20FC988). Called from FlushRenderFrame (0x18F1F60).
// cdecl, no args, returns the current FPS record index * 3.
int FlushDeviceOperationLists(void);

// 0x18F0460 - the per-frame interpolated frame time reconstructed from the
// current FPS record + the global frame counter. Called from FlushRenderFrame
// (0x18F1F60), whose result is stored into dbl_20FC960 under the device CS.
// Fills the 44-byte scratch record through the sub_18CB350 callee and then
// computes (dword_1E2ED74 / flt_1E2ED78) * (globalFrameCounter - recordFrameCounter + 1) + recordFrameTime.
double GetInterpolatedFrameTime(void);

// 0x18F7C50 - the worker's "run the game" step (called by the manager's run
// dispatch, CManagerWin32_RunGame). See worker.cpp.
char CWorkerWin32_RunGame(void *worker, int a2, int a3, int a4, int a5,
                          int a6, int a8, F3SharedBuffer **wideSlot);

// 0x188EC90 - find the active input device on the input manager's device
// list (obj +12 / +16); returns the first device whose vtable[1] returns 3.
void *FindActiveInputDevice(void *obj);

// 0x00615880 - the worker's SEH dispose handler [BYTE-IDENTICAL]. Invoked by
// the SEH block when its refcount reaches zero; calls vtable[0](worker, 1).
int DisposeWorker(int arg);

// 0x18F6FC0 - install the current worker + SEH cleanup block.
void SetWorker(F3ObjReg *reg);

// 0x18F6CA0 - set the worker's on-create-device callback [BYTE-IDENTICAL].
// __thiscall + retn 4 hybrid: dispatch through F3ThiscallSetFn.
F3CallbackFn SetOnCreateDevice(void *worker, F3CallbackFn cb);

// 0x18F6C90 - set the worker's pause-game VM-state callback (the +0x25C slot)
// [BYTE-IDENTICAL]. __thiscall + retn 4 hybrid: dispatch through F3ThiscallSetFn.
F3CallbackFn SetPauseGameOnVMState(void *worker, F3CallbackFn cb);

// 0x18F6C80 - set the worker's multi-player pause VM-state callback (the +0x260 slot)
// [BYTE-IDENTICAL]. __thiscall + retn 4 hybrid: dispatch through F3ThiscallSetFn.
F3CallbackFn SetMultiplayerPauseOnVMState(void *worker, F3CallbackFn cb);

// 0x18F6C70 - set the worker's audio-armed VM-state callback (the +0x264 slot)
// [BYTE-IDENTICAL]. __thiscall + retn 4 hybrid: dispatch through F3ThiscallSetFn.
F3CallbackFn SetArmedPauseOnVMState(void *worker, F3CallbackFn cb);

// 0x18F6C60 - set the worker's net-held coop-failed callback (the +0x268 slot)
// [BYTE-IDENTICAL]. __thiscall + retn 4 hybrid: dispatch through F3ThiscallSetFn.
F3CallbackFn SetNetHeldCoopFailed(void *worker, F3CallbackFn cb);

// 0x18F8600 - one step of the worker's state machine, called on every
// iteration of RunGame's main pump loop. See worker.cpp.
void PumpWorker(CWorkerWin32 *obj);

// 0x18F6C50 - set the worker's on-reset-device callback [BYTE-IDENTICAL].
// __thiscall + retn 4 hybrid: dispatch through F3ThiscallSetFn.
F3CallbackFn SetOnResetDevice(void *worker, F3CallbackFn cb);

// 0x18F6F20 - set the worker's pre-translate hook (the XLive one, +0x270).
// __thiscall + retn 4 hybrid; stored under the worker critical section.
F3PreTranslateFn SetPreTranslate(void *worker, F3PreTranslateFn cb);

#endif  // F3_WORKER_H
