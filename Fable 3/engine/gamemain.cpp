// =============================================================
//  Fable 3 (Fable3.exe) - frontend run module (RunFrontEnd, 0x61CB70)
//
//  This file is part of the gamemain.cpp split: each file owns one
//  functional area (see engine/gamemain.h for the public API).
// =============================================================


#include <stdio.h>
#include "gamemain.h"
#include "gamemain_internal.h"
#include "luavm.h"
#include "xlip.h"
#include "banktree.h"
#include "namemap.h"
#include "subnode.h"
#include "common/common.h"
#include "engine/engine.h"
#include "gameengine.h"
#include "gamethread.h"
#include "manager.h"
#include "netinit.h"
#include "save/save.h"
#include "worker.h"
#include "xlive.h"
#include <windows.h>
#include <objbase.h>
#include <process.h>
#include <wchar.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>
#include <setjmp.h>
#include <wctype.h>
#include <mbstring.h>
#include <stdlib.h>
#include <math.h>
#include <float.h>
#include <intrin.h>
#include <time.h>
#include <direct.h>
#include <stdexcept>
#include <d3d9.h>



// ============================================================
//  Globals referenced by RunFrontEnd (kept at their original IDs)
// ============================================================
// Steam / frontend state flags.
static BYTE  g_byte_1DBDC49 = 0;   // 0x1DBDC49: "ThisIsSteam" data present

static BYTE  g_byte_1DBDC4A = 0;   // 0x1DBDC4A: SteamAPI initialized

static BYTE  g_byte_1DBD9E0 = 0;   // 0x1DBD9E0: frontend "entered" flag

// Locale IDs for the sign-in error / guide message boxes.
static DWORD g_dword_1DBDA90 = 0;  // 0x1DBDA90

static DWORD g_dword_1DBDA8C = 0;  // 0x1DBDA8C

static DWORD g_dword_1DBDA80 = 0;  // 0x1DBDA80

static DWORD g_dword_1DBDA84 = 0;  // 0x1DBDA84

static DWORD g_dword_1DBDA88 = 0;  // 0x1DBDA88

static DWORD g_dword_1DBDA7C = 0;  // 0x1DBDA7C

// Parsed command-line / locale words handed to the manager run call.
static DWORD g_dword_1C88DE4 = 0;  // 0x1C88DE4

static DWORD g_dword_1C88DE8 = 0;  // 0x1C88DE8

static DWORD g_dword_1C86BF0 = 0;  // 0x1C86BF0

static DWORD g_dword_1C86C08 = 0;  // 0x1C86C08

// Misc flags read / written by the frontend.
static BYTE  g_byte_1DBD030 = 0;   // 0x1DBD030

static BYTE  g_byte_1DBD034 = 0;   // 0x1DBD034: WaitBeforeEnteringFrontEnd on the command line

static BYTE  g_byte_1DBD03E = 0;   // 0x1DBD03E

static BYTE  g_byte_1DBD01F = 0;   // 0x1DBD01F

extern BYTE  g_byte_1DBD02A = 0;   // 0x1DBD02A: run-from-disk flag (data/streaming.bnk or FakeRunFromDVD)

extern F3SharedBuffer *g_unk_1DBDA78 = 0;   // 0x1DBDA78: build-version content slot

static BYTE  g_byte_2075F07 = 0;   // 0x2075F07

extern BYTE  g_byte_2075F2B = 0;   // 0x2075F2B: engine-started flag

extern BYTE  g_byte_2075F38 = 0;   // 0x2075F38: Texture Streamer running flag

extern BYTE  g_byte_2075F39 = 0;   // 0x2075F39: Texture Streamer stop-arm flag

extern CRITICAL_SECTION g_cs_20FD1B4 = {0};// 0x20FD1B4: the Texture Streamer critical section (zeroed)

extern int   g_cs_20FD1B4Init = 0;

extern BYTE  g_byte_2075F4E = 1;   // 0x2075F4E: path-normalize enable flag

extern BYTE  g_byte_2075F28 = 0;   // 0x2075F28: one-shot global-init flag

// Function-pointer slots published by the frontend (0x1D8C850 / 0x1D8C854).
static void *g_off_1D8C850 = 0;    // 0x1D8C850

static void *g_off_1D8C854 = 0;    // 0x1D8C854

// 0x1DBD048 (the ApplicationName slot) is the engine-wide shared global
// g_slot_1DBD048 (common/common.cpp), read below to build the worker window
// title.  0x1DBD9E8 (the frontend object) still needs a zeroed placeholder:
// the callees (stubs) never dereference it, so a block stands in.
// 0x1DBD9E8: the frontend object.  The original constructor (EventObjCtor,
// 0x18C46E0, thiscall + retn 8, invoked at registration by sub_1A5C6A0) stores a
// CreateEventA handle at +0x80; WaitForEvent / SetFrontendEvent / the
// CloseHandle sibling all read that slot.  It is not created in this build,
// so the 0x84-byte block stays zeroed: SetEvent(0) is a no-op failure and
// WaitForSingleObjectEx(0, ...) returns WAIT_FAILED immediately.
static int   g_unk_1DBD9E8[33] = { 0 };  // 0x1DBD9E8 (0x84 bytes)

// Placeholder vtables for the two file objects created on the frontend.
static void *g_CDiskFileWin32Vtable[4] = { 0 };

extern void *g_CAFileVtable[4]         = { 0 };

extern void *g_CLegacyFileVtable[4]    = { 0 };


// F3_VT(OBJ): read OBJ's vtable (the first word) as a void ** so its slots
// can be indexed. (OBJ is a class instance pointer.)


// ============================================================
//  xlive.dll / steam_api imports
//
//  The xlive.dll functions (XNotifyCreateListener, XNotifyGetNext,
//  XUserGetSigninState, XShowSigninUI, XShowGuideUI, XShowMessageBoxUI,
//  XCancelOverlapped) are now the real link-time imports from the bundled
//  xlive.dll (XLiveAPI) -- see engine/xlive.{h,def}: the build links an
//  import library generated from xlive.def (lib /def -> xlive.lib). XUserGetSigninState reports the XLiveAPI sign-in state (user 0
//  signed in by default), so the frontend normally takes the
//  already-signed-in path and skips the blocking XNA sign-in / guide /
//  message-box UI loops. steam_api is resolved dynamically below.
// ============================================================

//  SteamAPI_Init  (0x17DA5EA - 0x17DA5F0)  -- steam_api.dll import thunk
//
//  In the original this is a 6-byte MSVC import thunk, not an in-image body:
//      FF 25 C8 55 AD 01   ; jmp ds:__imp_SteamAPI_Init   (steam_api.dll)
//  The real implementation lives in steam_api.dll (the bundled Steamworks
//  proxy) and returns bool (1 = Steam client initialized, 0 = not). RunFrontEnd
//  calls it only after confirming "Data/ThisIsSteam" is present and, on a
//  nonzero return, sets byte_1DBDC4A (the "SteamAPI initialized" flag).
//
//  This self-contained build does not link steam_api.dll, so the import is
//  resolved dynamically: when the DLL is present the real call is forwarded
//  (matching the thunk's target); when it is not (standalone test / no Steam)
//  the init is reported as failed (0), leaving byte_1DBDC4A clear so the
//  frontend takes the "no Steam" path. The sibling steam_api imports
//  (SteamFriends 0x17DA5F0, SteamUtils 0x17DA5F6) are not referenced by any
//  implemented caller yet.
//
//  [NOT byte-identical] -- it is a steam_api.dll import thunk with no
//  in-image body; the self-contained build has no steam_api IAT slot to jump
//  to, so the original `jmp ds:__imp_SteamAPI_Init` cannot be reproduced.
static int SteamAPI_Init(void)
{
    typedef int (__cdecl *SteamAPI_Init_f)(void);   // bool SteamAPI_Init(void)
    static HMODULE hSteam = (HMODULE)LoadLibraryA("steam_api.dll");
    static SteamAPI_Init_f pInit =
        hSteam ? (SteamAPI_Init_f)GetProcAddress(hSteam, "SteamAPI_Init") : 0;
    if (!pInit)                                    // steam_api.dll unavailable
        return 0;                                  // -> Steam init failed
    return pInit() ? 1 : 0;
}


// ============================================================
//  Unimplemented engine callees (stubs)
//
//  Each is a minimal stand-in matching the original call's argument count so
//  the frontend's control flow, stack usage, and call sequence are preserved.
//  They are "remaining stubs": real per-function behavior is out of scope
//  until each is decompiled on its own.
// ============================================================
// (sub_775DA0, the saved-video-options file writer, is implemented below near
//  LoadVideoOptionsValues as SaveVideoOptionsFile -- no longer a stub.)

// ============================================================
//  CDiskFileWin32 disk-file object + Open (the sub_18C5xxx cluster).
//
//  The game's Win32 disk-file class (LHFile::CDiskFileWin32). The 28-byte
//  object stores the vtable, the open mode, the file position / size, the
//  HANDLE, an is-open flag, and the filename C string (at +0x18). The Open
//  method (CDiskFileWin32Open, 0x18C5150) resolves the path, calls CreateFileA with the
//  mode-dependent access / share / disposition, and on success fills in the
//  HANDLE / size / position / is-open flag. The two constructors
//  (sub_18C5450 stack, sub_18C5490 heap) zero the object, set the vtable,
//  bump g_Addend, and forward to Open.
// ============================================================

// Forward declarations (defined later in this file).
extern void DetachSharedSlot(F3SharedBuffer **slot);

static const float dword_1AE9B04 = 1.3333334f;   // 0x1AE9B04: 4:3

static const float dword_1AE9B00 = 1.6f;         // 0x1AE9B00: 16:10

static const float dword_1AE9AF0 = -1.0f;        // 0x1AE9AF0: fabs mask


//  GetDefaultResolution  (0x61A000 - 0x61A100)  -- pick the default
//  resolution matching the desktop's aspect ratio; returns *out.
DWORD *GetDefaultResolution(DWORD *out)
{
    float aspect = (float)GetSystemMetrics(0) / (float)GetSystemMetrics(1);
    const float candidates[]  = { dword_1BF95A4, dword_1AE9B04, dword_1AE9B00, 0.0f };
    const int   resolutions[] = { 1280, 720,  1152, 864,  1280, 800 };
    int best = 0;
    for (int i = 0; candidates[i] > 0.0f; ++i)
    {
        // |x| as the original computes it (andps with the dword_1AE9AF0 mask).
        float d1 = fabsf(candidates[i]   - aspect);
        float d0 = fabsf(candidates[best] - aspect);
        if (d1 < d0)
            best = i;
    }
    out[0] = (DWORD)resolutions[best * 2];
    out[1] = (DWORD)resolutions[best * 2 + 1];
    return out;
}


// ============================================================
//  Video-options option-map cluster (LoadVideoOptions, 0x775EE0, and the
//  32-byte option-map objects, the LHXML stream helpers, and the map
//  copy / destroy machinery it drives)
//
//  The frontend builds a 96-byte triple of 32-byte "option map" objects
//  (the Int / Float / Detail settings; each is a red-black tree of 24-byte
//  nodes) from VideoOptionsConfig.xml: three local maps are constructed on
//  the stack, the "ConfigSettings" section's IntSettings / FloatSettings /
//  DetailSettings child elements are read into them, and the locals are then
//  heap-copied into the caller's object (Int at +0x00, Float at +0x20,
//  Detail at +0x40). The LHXML parse engine itself is a remaining stub, so
//  no section is ever found and the maps stay empty (exactly the original's
//  behavior when the file is missing); the map layout, the heap traffic, and
//  the copy / destroy paths below are all reproduced.
// ============================================================

// The F3OptionNode (24-byte) / F3OptionMap (32-byte) option-map types
// live in gamemain.h (moved for CNetSaveGameCtor in gamethread.cpp).

// Placeholder LHXML vtables: the stack stream's slots are never dispatched
// in this build (the parse below is a remaining stub, so no section is ever
// found and the option readers are unreachable).
extern void *g_CXMLStreamVtable[8]       = { 0 };


// qword_20FC928 / dword_20FC92C: the current display resolution
// {width, height}, set by the device creation (CreateXloDevice, sub_18F1B30) from the
// display-mode record. Read by GetCurrentResolution (0x18F1100), the
// aspect-ratio gates (sub_18F0AA0 / GuiIsWidescreen sub_18F1120 -- the 14:9
// widescreen test, engine/gamemain_gui.cpp) and the 5%/95% split helper
// (sub_18F0AE0).
DWORD g_qword_20FC928[2] = { 0, 0 };


// ============================================================
//  GetCurrentResolution  (0x18F1100 - 0x18F1115)  -- the current display
//  resolution  [NOT byte-identical] refs the high-VA globals
//  qword_20FC928 / dword_20FC92C (0x020FC928 / 0x020FC92C) at their
//  original addresses.
//
//  Copies the current display resolution {width, height} out of the device
//  globals into the 2-DWORD out parameter and returns it (cdecl, out pointer
//  on the stack). Callers: RunFrontEnd (0x61CB70; re-saves the video options
//  when the cached width/height words change) and sub_837D40 (UI aspect
//  computation, alongside the sibling clones sub_18F0140 / sub_18F02C0).
// ============================================================
static DWORD *GetCurrentResolution(DWORD *out)
{
    out[0] = g_qword_20FC928[0];
    out[1] = g_qword_20FC928[1];
    return out;
}


// ============================================================
//  ResetGraphicsSurfaces  (0x18E6D40 - 0x18E700C)  -- re-initialize the
//  frontend graphics surfaces after a device create / reset or a
//  display-mode change.  [NOT byte-identical] placement-dependent
//  (relative calls to the graphics-surface subsystem callees below and
//  the memset IAT slot) and refs the high-VA globals device object
//  (dword_1E2EEF4), surface records (off_1DB12F8 / off_1DB1314), the
//  device-acquired surface (dword_1DB1318), the surface param
//  (dword_1D9B040), the surface flag (byte_2075F05) and the two 0x40-byte
//  state blocks (dword_1E2EF10 / dword_1E2EF60) at their original
//  addresses.
//
//  Flow:
//    1. Reset graphics state (ResetGraphicsEntities(device)) + re-register
//       the graphics state records (ReRegisterGraphicsState).  flags =
//       byte_2075F05 ? 0x200 : 0;  fmt =
//       (byte_2075F05 == 0).
//    2. Create a 1x1 texture (table row 2) into the global CTexture record
//       off_1DB12F8 (CreateTexture, sub_18D33B0); wrap texture slot 0 of the
//       global CSurface record off_1DB12F8 into a frame-local wrapper
//       (RefreshCsurfaceSlot, 0x18D36C0); clear it with the near-black color
//       {0, fmt, 1, 1}/255 (ClearCsurface, 0x18D2940); release the wrapped
//       surface.
//    3. Create a 2x1x1x1 surface (CreateCsurface, 0x1A042B0, ->
//       dword_1DB1334); release
//       the existing device-acquired surface (dword_1DB1318), then
//       acquire a fresh one through device vtable[25] (device, 1, 1,
//       flags, dword_1D9B040, fmt, &dword_1DB1318, 0).
//    4. For texture slots 0..5 of off_1DB1314: wrap (sub_1A046D0), clear
//       with the same near-black color (ClearCsurface), release.
//    5. Zero the 0x40-byte state blocks at 0x1E2EF10 / 0x1E2EF60 and the
//       two qwords at 0x1E2EF50 / 0x1E2EF58.
//
//  Callers: RunFrontEnd (0x61CB70, after the video options are saved) and
//  sub_19D4FC0 (after SetDisplayMode).  A null-guard on the device object
//  is added where the original would fault (pre-device slot); the original
//  reads the device vtable unconditionally.
// ============================================================

// 0x1E2EEF4: the current XLO device object (a vtable-backed pointer).
// Defined once in common/common.cpp and declared in common/common.h
// (included above), so worker.cpp / gamemain.cpp / xlo_device.cpp share it.
// 0x2075F05: surface-creation flag (nonzero -> 0x200 create flag + format 0).
BYTE   g_byte_2075F05   = 0;

int   g_dword_1E2ED7C = 0;           // 0x1E2ED7C  frame-nesting counter

static CRITICAL_SECTION g_stru_20FC948;     // 0x20FC948  device critical section

static int   g_stru_20FC948Init = 0;

static double g_dbl_20FC960  = 0.0;         // 0x20FC960  last frame time (under the device CS)

static BYTE  g_unk_1DB21F0[0x3418] = { 0 }; // 0x1DB21F0  per-frame graphics-state block

static BYTE  g_unk_2063030[0x40]   = { 0 }; // 0x2063030

static BYTE  g_unk_2063070[0x40]   = { 0 }; // 0x2063070


// 0x21153C0: 0x1000-byte state block poisoned region (PoisonFirstFrameRegion).
static BYTE  g_unk_21153C0[0x1000] = { 0 };

// 0x21163C0: 0x20-byte (8 DWORD) presence bit array consulted by
// PoisonFirstFrameRegion -- region byte i is left untouched only when bit
// (i >> 5) of word (i >> 5) of g_qword_21163C0 is set.
static DWORD g_qword_21163C0[8] = { 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF,
                                   0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF };

// 0x21163E0: the 8-bit mask enabling the per-region bit-array path in
// PoisonFirstFrameRegion (0 = memset the whole region).  Binary initial
// value 0xFFFFFFFF (all regions bit-checked).
static DWORD g_dword_21163E0 = 0xFFFFFFFF;

// 0x1DB13C0: 0xE00-byte state block poisoned by FlushFrameStateBuffers.
static BYTE  g_unk_1DB13C0[0xE00] = { 0 };

// 0x1DB21C0: 0x1C-byte (7 DWORD) presence bit array (one bit per 0x200-byte
// region slot) -- a zero bit poisons the matching 0x10-byte chunk.
static DWORD g_qword_1DB21C0[7] = { 0 };

// 0x1DB21DC: the 7-bit mask enabling the per-region bit-array path in
// FlushFrameStateBuffers (0 = memset the whole block to 0xFE).  Binary initial
// value 0 -- the whole block is poisoned on the first frame.
static DWORD g_dword_1DB21DC = 0;


// The device's graphics-state flush-dispatch method (device vtable slot 94,
// offset 0x178): __stdcall with 4 args.  Also used for slot 109 (offset
// 0x1B4) by FlushFrameStateBuffers.  Declared for the 0x2074540 device object.
typedef void (__stdcall *F3FrameStateFlush)(int device, DWORD a2, void *a3, int a4);


//  PoisonFirstFrameRegion  (0x590030 - 0x5900EA)  -- poison the first-frame
//  region block (unk_21153C0, 0x1000 bytes) with 0xFE.  A per-region bit-
//  presence array selects which 16-byte chunks are untouched: a zero bit in
//  g_qword_21163C0 poisons the matching 16-byte chunk, a set bit leaves it
//  alone.  When g_dword_21163E0 is 0 the whole region is memset instead.
//  Returns the running pointer past the last region (&unk_21153C0 + 0x1000);
//  the caller discards it.
//  [NOT byte-identical] placement-dependent (relative call + the HIGH-VA
//  globals) and refs g_unk_21153C0 / g_qword_21163C0 / g_dword_21163E0; no
//  null-guard, matching the original.
static char *PoisonFirstFrameRegion(void)
{
    if (g_dword_21163E0 == 0)
        return (char *)memset(g_unk_21153C0, 0xFE, 0x1000);
    char *result = (char *)g_unk_21153C0;
    int v1 = 0;
    unsigned int v2 = 0;
    char *v4 = (char *)g_unk_21153C0;
    do
    {
        if ((1 << v1) & g_dword_21163E0)
        {
            for (unsigned int i = v2; i < v2 + 32; result += 16)
            {
                if ((g_qword_21163C0[i >> 5] >> (i & 0x1F) & 1) == 0)
                    memset(result, 0xFE, 16);
                ++i;
            }
        }
        else
        {
            memset(result, 0xFE, 0x200);
        }
        ++v1;
        result = v4 + 512;
        v2 += 32;
        v4 += 512;
    } while (v1 < 8);
    return result;
}


//  FlushFrameStateBuffers  (0x18DDDB0 - 0x18DDDF2)  -- per-frame graphics-state
//  flush.  Dispatches the device vtable (via the 0x2074540 device mirror,
//  slot 94: (device, 0, &unk_21153C0, 256)) and slot 109 (device, 0,
//  &unk_1DB13C0, 224), then poisons the first-frame region (the sibling
//  PoisonFirstFrameRegion), then 0xFE-poisons the 7-region block at
//  unk_1DB13C0 (0xE00 bytes): when g_dword_1DB21DC == 0 the whole block is
//  memset; otherwise each 0x200-byte region is poisoned per-bit via the
//  0x1C-byte g_qword_1DB21C0 presence array (a zero bit poisons the matching
//  16-byte chunk).  Returns &unk_1DB13C0 (early path) or &unk_1DB13C0 + 0xE00.
//  [NOT byte-identical] placement-dependent (relative calls + the high-VA
//  device global / state globals) and null-guarded (the original would fault
//  pre-device on the vtable dispatches; PoisonFirstFrameRegion is preserved
//  unconditional as in the original).
static char *FlushFrameStateBuffers(void)
{
    DWORD dev = g_dword_2074540;
    if (dev != 0)
    {
        ((F3FrameStateFlush)((*(void ***)dev)[94]))(dev, 0, g_unk_21153C0, 256);
        ((F3FrameStateFlush)((*(void ***)dev)[109]))(dev, 0, g_unk_1DB13C0, 224);
    }
    PoisonFirstFrameRegion();
    if (g_dword_1DB21DC == 0)
        return (char *)memset(g_unk_1DB13C0, 0xFE, 0xE00);
    char *result = (char *)g_unk_1DB13C0;
    int v1 = 0;
    unsigned int v2 = 0;
    char *v4 = (char *)g_unk_1DB13C0;
    do
    {
        if ((1 << v1) & g_dword_1DB21DC)
        {
            for (unsigned int i = v2; i < v2 + 32; result += 16)
            {
                if ((g_qword_1DB21C0[i >> 5] >> (i & 0x1F) & 1) == 0)
                    memset(result, 0xFE, 16);
                ++i;
            }
        }
        else
        {
            memset(result, 0xFE, 0x200);
        }
        ++v1;
        result = v4 + 512;
        v2 += 32;
        v4 += 512;
    } while (v1 < 7);
    return result;
}

//  PresentFrame  (0x18F1060 - 0x18F10A7)  -- present the previous frame.
//  stdcall @4, arg = pointer to the 4-byte device-slot state (packed
//  little-endian into one DWORD).  Dispatches device vtable[43] (0xAC):
//    (device, 0, 0, 1, packedSlotState, 0.0)
//  where the trailing value is the 8-byte zeroed float slot the original
//  writes with `fstp` (0x0 as both a float and a double).
//  [NOT byte-identical] placement-dependent (relative call, the vtable
//  dispatch through the high-VA device global) and refs g_dword_1E2EEF4 / the
//  slot-state byte at their original high VAs; null-guarded (the original
//  would fault pre-device).
static void PresentFrame(const DWORD *slotState)
{
    if (g_dword_1E2EEF4 == 0)
        return;
    ((void (STDMETHODCALLTYPE *)(void *, int, int, int, DWORD, double))
        (*(void ***)g_dword_1E2EEF4)[43])(
        g_dword_1E2EEF4, 0, 0, 1, *slotState, 0.0);
}


//  BeginFrame  (0x18F0B60 - 0x18F0BBE)  -- per-frame bookkeeping.
//  On the first frame (frame-nesting counter 0) dispatches device vtable[41]
//  (0xA4) with the device as its single argument; increments the counter;
//  flushes the per-frame graphics state (FlushFrameStateBuffers); and
//  0xFE-poisons the three state blocks (0x1DB21F0 x 0x3418, 0x2063070 x 0x40,
//  0x2063030 x 0x40).
//  [NOT byte-identical] placement-dependent (relative calls + the memset IAT
//  slot at its original high VA) and refs the high-VA state globals;
//  null-guarded (the original would fault pre-device).
static void BeginFrame(void)
{
    if (g_dword_1E2ED7C == 0 && g_dword_1E2EEF4 != 0)
        ((void (STDMETHODCALLTYPE *)(void *))(*(void ***)g_dword_1E2EEF4)[41])(g_dword_1E2EEF4);
    ++g_dword_1E2ED7C;
    FlushFrameStateBuffers();
    memset(g_unk_1DB21F0, 0xFE, 0x3418);
    memset(g_unk_2063070, 0xFE, 0x40);
    memset(g_unk_2063030, 0xFE, 0x40);
}


//  IsDeviceLost  (0x18EFFA0 - 0x18EFFC1)  -- query the device status
//  (vtable[3], 0x0C) and report 1 when it is 0x88760868 or 0x88760869
//  (the device's lost/reset-pending states).  [NOT byte-identical] refs the
//  high-VA device global; null-guarded (pre-device counts as "lost" so the
//  loop skips XLiveRender before the XLO device exists).
static int IsDeviceLost(void)
{
    if (g_dword_1E2EEF4 == 0)
        return 1;
    int st = (int)(DWORD)((int (STDMETHODCALLTYPE *)(void *))(*(void ***)g_dword_1E2EEF4)[3])(g_dword_1E2EEF4);
    return (st == 0x88760868 || st == 0x88760869);
}


//  EndFrame  (0x18F0100 - 0x18F011A)  -- decrement the frame-nesting counter
//  and, when it wraps to 0, dispatch device vtable[42] (0xA8) with the device
//  as its single argument.  [NOT byte-identical] placement-dependent and refs
//  the high-VA device global; null-guarded (the original would fault
//  pre-device).
static void EndFrame(void)
{
    if (--g_dword_1E2ED7C == 0 && g_dword_1E2EEF4 != 0)
        ((void (STDMETHODCALLTYPE *)(void *))(*(void ***)g_dword_1E2EEF4)[42])(g_dword_1E2EEF4);
}


//  FlushRenderFrame  (0x18F1F60 - 0x18F1FB4)  -- per-frame device check, flush
//  and frame-time update.  Dispatches device vtable[17] (0x44) with
//  (device, 0, 0, 0, 0); when the result is 0x88760868 (lost) it returns 0
//  (the loop then closes and waits on the worker).  Otherwise it flushes the
//  pending device operations (FlushDeviceOperationLists, worker.cpp) and,
//  under the device critical section stru_20FC948, stores the current frame
//  time (GetInterpolatedFrameTime, worker.cpp) into dbl_20FC960, and returns 1.
//  [NOT byte-identical] placement-dependent (relative calls + the
//  Enter/LeaveCriticalSection IAT slots at their original high VAs) and refs
//  the high-VA device global / critical section / time slot; null-guarded (a
//  missing device reads as "no problem", so the worker is not closed
//  pre-device).
static int FlushRenderFrame(void)
{
    if (g_dword_1E2EEF4 == 0)
        return 1;
    int st = (int)(DWORD)((int (STDMETHODCALLTYPE *)(void *, int, int, int, int))
        (*(void ***)g_dword_1E2EEF4)[17])(g_dword_1E2EEF4, 0, 0, 0, 0);
    if (st == 0x88760868)
        return 0;
    FlushDeviceOperationLists();
    if (!g_stru_20FC948Init)
    {
        InitializeCriticalSection(&g_stru_20FC948);
        g_stru_20FC948Init = 1;
    }
    EnterCriticalSection(&g_stru_20FC948);
    g_dbl_20FC960 = GetInterpolatedFrameTime();
    LeaveCriticalSection(&g_stru_20FC948);
    return 1;
}


//  WaitForWorkerClose  (0x18F6C10 - 0x18F6C3C)  -- thiscall stop-worker step.
//  Posts WM_CLOSE (0x8000) to the worker window (worker+0x238) and blocks on
//  the worker's thread-exit event (worker+0x1A4, auto-reset) with an INFINITE
//  timeout, returning the wait status.  [NOT byte-identical] refs the Post /
//  Wait IAT slots at their original high VAs; null-guarded (a missing worker
//  is a no-op).
static DWORD WaitForWorkerClose(void *worker)
{
    if (worker == 0)
        return 0;
    PostMessageA(*(HWND *)((char *)worker + 0x238), 0x8000, 0, 0);
    return WaitForSingleObjectEx(*(HANDLE *)((char *)worker + 0x1A4), INFINITE, FALSE);
}


// ============================================================
//  SetFrontendEvent is defined below with its WaitForEvent sibling (the
//  tail-jump target); declared here so the loop can call it.
extern BOOL SetFrontendEvent(void *obj);


// ============================================================
//  RunGameLoop  (0x619D70 - 0x619DD3)  -- the frontend game/render loop.
//  [NOT byte-identical] placement-dependent (relative calls to the frame
//  steps above, the XLiveRender IAT thunk, and the Sleep IAT slot at its
//  original high VA 0x01AD5xxx) and refs the high-VA globals byte_1DBD9E0
//  (0x01DBD9E0) and the frontend object dword_1DBD9E8 (0x01DBD9E8).
//
//  The _beginthread entry RunFrontEnd starts after `g_byte_1DBD9E0 = 1`.
//  While the "entered" flag is nonzero, each iteration: presents the previous
//  frame (PresentFrame on the device-slot state at 0x1DB12B4), runs the
//  per-frame bookkeeping (BeginFrame), pumps the XNA live render
//  (XLiveRender) unless the device is in a lost state (IsDeviceLost), runs
//  the end-of-frame step (EndFrame), checks/flushes the frame device
//  (FlushRenderFrame -- when it reports the lost state 0x88760868 the loop
//  closes the worker window and waits for the worker thread to exit, via
//  WaitForWorkerClose on GetWorker()), and sleeps 1 ms.  On exit it tail-
//  jumps to SetFrontendEvent (0x18C4540), which signals the frontend event
//  (SetEvent on dword_1DBD9E8+0x80) to unblock RunFrontEnd's WaitForEvent
//  gate.
// ============================================================
static void RunGameLoop(void *unused)
{
    (void)unused;
    while (g_byte_1DBD9E0 != 0)
    {
        PresentFrame(&g_unk_1DB12B4);
        BeginFrame();
        if (IsDeviceLost() == 0)
            XLiveRender();
        EndFrame();
        if (FlushRenderFrame() == 0)
            WaitForWorkerClose(GetWorker());
        Sleep(1);
    }
    SetFrontendEvent(g_unk_1DBD9E8);
}

static DWORD g_dword_20FC2D4 = 0;   // 0x20FC2D4  the mesh volume query pair -- the block

static DWORD g_dword_20FC294 = 0;   // 0x20FC294  the heightfield pair -- the value

static DWORD g_dword_20FC298 = 0;   // 0x20FC298  the heightfield pair -- the block

static DWORD g_dword_1E2ED58 = 0;   // 0x1E2ED58  the a2 (worker-parameter) global

static DWORD g_dword_1E2ED54 = 0;   // 0x1E2ED54  the a3 (worker-parameter) global

static DWORD g_dword_2075EC4 = 0;   // 0x2075EC4  the particle-thread handle


//  the vftable placeholders (the release dispatcher never fires in this build
//  -- the pair stays stashed in the global -- but the slot-0 entry is a real
//  int-returning stub so the vftable is callable).
static int F3Slot0Release(DWORD obj, int freeIt) { (void)obj; (void)freeIt; return 0; }

static void *g_CFable2SpotLightPrimitiveFactoryVtable[1]   = { 0 };

static void *g_CFable2PointLightPrimitiveFactoryVtable[1]  = { 0 };

static void *g_CFable2RenderPrimitiveFactoryVtable[1]      = { 0 };

static void *g_CFable2MeshVolumeQueryVtable[1]             = { (void *)F3Slot0Release };

static void *g_NAbstractParticleSystemTypesIMeshVolumeQueryVtable[1] = { 0 };

static void *g_CHeightFieldColliderVtable[1]               = { (void *)F3Slot0Release };

static void *g_NAbstractParticleSystemTypesICollisionQueryVtable[1] = { 0 };


//  the 12-byte refcount block layout: {DWORD refcount; void *releaseFn; DWORD arg}
//  (the same idiom the engine uses for the +0x70 SEH block / the service pair).
static void *MkRefBlock(void *releaseFn, DWORD arg)
{
    void *p = LHAlloc(12u);
    if (p == 0)
        return 0;
    *(DWORD *)p = 1;
    *(void **)((char *)p + 4) = releaseFn;
    *(DWORD *)((char *)p + 8) = arg;
    return p;
}


//  ReleaseVtableSlot0  (sub_61E2A0 / sub_61DE40) -- the release dispatcher for
//  the 12-byte block: a no-op when the arg is null, else call the object's
//  vftable slot 0 with (this = arg, 1).  The original uses the identical body
//  for both blocks, so a single helper serves both.
static int ReleaseVtableSlot0(DWORD arg)
{
    if (arg == 0)
        return 0;
    void *vt = *(void **)(char *)(DWORD)arg;         // the vftable pointer stored at [arg]
    return ((int (*)(DWORD, int))((void **)vt)[0])(arg, 1);
}


//  GlobalPairRelease  (sub_50DD80 / sub_50DD30) -- release the (value, block)
//  pair stored in the pair at (valueSlot, blockSlot): decrement the block's
//  refcount, on zero dispatch the block's release callback with its arg and
//  free the block, and clear both slots.
static long GlobalPairRelease(DWORD *valueSlot, DWORD *blockSlot)
{
    DWORD block = *blockSlot;
    long result = (long)block;
    if (result != 0)
    {
        result = InterlockedDecrement((volatile LONG *)(void *)result);
        if (result == 0)
        {
            ((void (*)(DWORD))*(void **)((char *)block + 4))(*(DWORD *)((char *)block + 8));
            LHFree((void *)block);
        }
    }
    *valueSlot = 0;
    *blockSlot = 0;
    return result;
}


//  GlobalPairStash  (sub_1925160 / sub_1925120) -- stash the (value, block)
//  pair into the persistent global slot: release the old pair (clearing the
//  global slots) when the block differs, store the new value + block and
//  increment the new block's refcount.  The discarded return value is 0.
static long GlobalPairStash(DWORD *valueGlobal, DWORD *blockGlobal, DWORD value, DWORD block)
{
    if (*blockGlobal != block)
    {
        GlobalPairRelease(valueGlobal, blockGlobal);
        *valueGlobal = value;
        *blockGlobal = block;
        if (block != 0)
            return InterlockedIncrement((volatile LONG *)(void *)block);
    }
    return 0;
}


//  MeshVolumeQueryPairSet  (sub_620210) -- the engine-slot pair setter for the
//  mesh volume query: release the old pair's refcount block (callback + free
//  at zero), store the new value, build the fresh 12-byte block {1,
//  ReleaseVtableSlot0, value} (or null when the value is null) and store it.
//  Returns the fresh block (or 0).
static void *MeshVolumeQueryPairSet(void *slot, void *meshQuery)
{
    void *oldBlock = *(void **)((char *)slot + 4);
    if (oldBlock != 0 && InterlockedDecrement((volatile LONG *)oldBlock) == 0)
    {
        ((void (*)(DWORD))*(void **)((char *)oldBlock + 4))(*(DWORD *)((char *)oldBlock + 8));
        LHFree(oldBlock);
    }
    *(void **)slot = meshQuery;
    *(void **)((char *)slot + 4) = 0;
    void *newBlock = 0;
    if (meshQuery != 0)
    {
        newBlock = MkRefBlock((void *)ReleaseVtableSlot0, (DWORD)meshQuery);
        if (newBlock != 0)
        {
            *(void **)((char *)slot + 4) = newBlock;
        }
        else
        {
            *(void **)((char *)slot + 4) = 0;
            return 0;
        }
    }
    return newBlock;
}


//  HeightfieldPairSwap  (sub_61FD20) -- the heightfield slot pair swap: when
//  the slot's old block differs from the new block, release the old block
//  (callback + free at zero), store the new pair, and increment the new
//  block's refcount.
static void HeightfieldPairSwap(void *slot, void *value, void *block)
{
    void *oldBlock = *(void **)((char *)slot + 4);
    if (oldBlock != block)
    {
        if (oldBlock != 0 && InterlockedDecrement((volatile LONG *)oldBlock) == 0)
        {
            ((void (*)(DWORD))*(void **)((char *)oldBlock + 4))(*(DWORD *)((char *)oldBlock + 8));
            LHFree(oldBlock);
        }
        *(void **)slot = value;
        *(void **)((char *)slot + 4) = block;
        if (block != 0)
            InterlockedIncrement((volatile LONG *)block);
    }
}


//  IMeshVolumeQueryStore  (sub_19FCF40) -- the IMeshVolumeQuery vftable store
//  (overwritten by the CFable2 vftable in the same function).
static void *IMeshVolumeQueryStore(void *obj)
{
    *(void **)obj = g_NAbstractParticleSystemTypesIMeshVolumeQueryVtable;
    return obj;
}


//  ICollisionQueryStore  (sub_19FCF60) -- the ICollisionQuery vftable store
//  (overwritten by the CHeightFieldCollider vftable in the same function).
static void *ICollisionQueryStore(void *obj)
{
    *(void **)obj = g_NAbstractParticleSystemTypesICollisionQueryVtable;
    return obj;
}


//  Zero3Words  (unknown_libname_2582, 0x18A5F10) -- zero *this, *(this+1),
//  *(this+2).
static void *Zero3Words(void *obj)
{
    *(DWORD *)obj = 0;
    *(DWORD *)((char *)obj + 4) = 0;
    *(DWORD *)((char *)obj + 8) = 0;
    return obj;
}


//  MeshVolumeQueryInner  (sub_710650) -- the 28-byte self-linked state block
//  build (the mesh volume query's inner structure): a 4-byte wrapper
//  {this+8}, then a 28-byte block {[0] = [4] = [8] = block, byte 0x18 = 1,
//  byte 0x19 = 1} with the zero stores guarded exactly as the original.
static void *MeshVolumeQueryInner(void *obj)
{
    void *wrapper = LHAlloc(4u);
    if (wrapper != 0)
        *(void **)wrapper = obj;
    else
        wrapper = 0;
    *(void **)obj = wrapper;

    void *v5 = (void *)LHAlloc(28u);
    if (v5 != 0)
        *(DWORD *)v5 = 0;
    if ((int)v5 != -4)
        *(DWORD *)((char *)v5 + 4) = 0;
    if ((int)v5 != -8)
        *(DWORD *)((char *)v5 + 8) = 0;
    *(BYTE *)((char *)v5 + 25) = 0;
    *(BYTE *)((char *)v5 + 24) = 1;
    *(void **)((char *)obj + 0x18) = v5;
    *(BYTE *)((char *)v5 + 25) = 1;
    *(DWORD *)((char *)v5 + 4) = (DWORD)v5;
    *(DWORD *)v5 = (DWORD)v5;
    *(DWORD *)((char *)v5 + 8) = (DWORD)v5;
    *(DWORD *)((char *)obj + 0x1C) = 0;
    return obj;
}


//  MeshVolumeQueryCtor  (sub_70F430) -- the CFable2MeshVolumeQuery ctor (52
//  bytes): the IMeshVolumeQuery vftable store (overwritten by the CFable2
//  vftable), +4 = 1, the inner block build (MeshVolumeQueryInner) at [obj+8],
//  then +0x28/+0x2C/+0x30 zeroed.
static void *MeshVolumeQueryCtor(void *obj)
{
    IMeshVolumeQueryStore(obj);                                  // sub_19FCF40
    *(void **)obj = g_CFable2MeshVolumeQueryVtable;              // the overwrite
    *(DWORD *)((char *)obj + 4) = 1;
    MeshVolumeQueryInner((char *)obj + 8);                       // sub_710650
    Zero3Words((char *)obj + 0x28);                              // unknown_libname_2582
    return obj;
}


//  sub_1926130 -- the particle-system factory registration chain
//  [STUB] not reimplemented in this build: the callee chain sub_19224D0 ->
//  sub_5CEA80 / sub_5CEBC0 / sub_5CED00 / sub_1912BB0 / sub_1924FC0 (the light
//  primitive factory registration + the particle-system globals) is not
//  reimplemented here.  The three vftable-holder blocks are still allocated
//  and populated exactly as the original does.
static int sub_1926130(void *renderFactory, void *pointFactory, void *spotFactory, int callback, float radius, int a2)
{
    (void)renderFactory; (void)pointFactory; (void)spotFactory;
    (void)callback; (void)radius; (void)a2;
    return 0;
}


//  sub_1926160 -- the particle-thread spawn  (0x1926160 - 0x192618C)
//  [NOT byte-identical].  The original stores the two worker-parameter globals
//  (dword_1E2ED58 = a2, dword_1E2ED54 = a3), creates the "Particle Thread"
//  (CreateThread: sub_1921430, 0x10000 stack, lpParameter = a1) and stores the
//  handle in dword_2075EC4; the return value is the handle (the caller
//  discards it).  NOT performed in this build: the worker loop
//  (sub_1921430 -- the particle-thread spin over dword_20FC36x / byte_1D9E1ED)
//  is a documented stub, so no thread is created and the globals stay 0; the
//  return value is 0.
static int sub_1926160(int lpParameter, int a2, int a3)
{
    (void)lpParameter; (void)a2; (void)a3;
    g_dword_1E2ED58 = 0;
    g_dword_1E2ED54 = 0;
    g_dword_2075EC4 = 0;
    return 0;
}


//  InitParticleSystem  (sub_61A5E0, 0x61A5E0 - 0x61A7B6)  -- the engine's
//  particle-system front-end initializer.
static int InitParticleSystem(void *obj)
{
    // 1. the three 4-byte light-primitive vftable-holder blocks
    DWORD *spotBlock = (DWORD *)LHAlloc(4u);
    if (spotBlock != 0)
        *spotBlock = (DWORD)g_CFable2SpotLightPrimitiveFactoryVtable;
    DWORD *pointBlock = (DWORD *)LHAlloc(4u);
    if (pointBlock != 0)
        *pointBlock = (DWORD)g_CFable2PointLightPrimitiveFactoryVtable;
    DWORD *renderBlock = (DWORD *)LHAlloc(4u);
    if (renderBlock != 0)
        *renderBlock = (DWORD)g_CFable2RenderPrimitiveFactoryVtable;

    // 2. the factory registration chain (documented stub -- the allocations
    //    are real, exactly as the original)
    sub_1926130(renderBlock, pointBlock, spotBlock, 0, 15.0f, 2);

    // 3. the mesh volume query + its persistent slot
    DWORD *meshRaw = (DWORD *)LHAlloc(52u);
    void *meshQuery = 0;
    if (meshRaw != 0)
        meshQuery = MeshVolumeQueryCtor(meshRaw);
    MeshVolumeQueryPairSet((char *)obj + 0x88, meshQuery);

    DWORD meshValue = *(DWORD *)((char *)obj + 0x88);
    DWORD meshBlock = *(DWORD *)((char *)obj + 0x8C);
    if (meshBlock != 0)
        InterlockedIncrement((volatile LONG *)(void *)meshBlock);
    GlobalPairStash(&g_dword_20FC2D0, &g_dword_20FC2D4, meshValue, meshBlock);
    if (meshBlock != 0 && InterlockedDecrement((volatile LONG *)(void *)meshBlock) == 0)
    {
        ((void (*)(DWORD))*(void **)((char *)meshBlock + 4))(*(DWORD *)((char *)meshBlock + 8));
        LHFree((void *)meshBlock);
    }

    // 4. the heightfield collider + its persistent slot
    DWORD *collider = (DWORD *)LHAlloc(4u);
    if (collider != 0)
    {
        ICollisionQueryStore(collider);                            // sub_19FCF60
        *collider = (DWORD)g_CHeightFieldColliderVtable;           // the overwrite
    }
    if (collider != 0)
    {
        void *heightBlock = MkRefBlock((void *)ReleaseVtableSlot0, (DWORD)collider);
        HeightfieldPairSwap((char *)obj + 0x90, collider, heightBlock);
    }

    DWORD heightValue = *(DWORD *)((char *)obj + 0x90);
    DWORD heightBlockPtr = *(DWORD *)((char *)obj + 0x94);
    if (heightBlockPtr != 0)
        InterlockedIncrement((volatile LONG *)(void *)heightBlockPtr);
    GlobalPairStash(&g_dword_20FC294, &g_dword_20FC298, heightValue, heightBlockPtr);
    if (heightBlockPtr != 0 && InterlockedDecrement((volatile LONG *)(void *)heightBlockPtr) == 0)
    {
        ((void (*)(DWORD))*(void **)((char *)heightBlockPtr + 4))(*(DWORD *)((char *)heightBlockPtr + 8));
        LHFree((void *)heightBlockPtr);
    }

    // 5. the particle-thread spawn (documented no-op)
    return sub_1926160(0, 0, 0);
}

//  CFullScreenMoviePlayerCtor  (sub_731B80, 0x731B80 - 0x731B99)  -- the
//  NUI::CFullScreenMoviePlayer ctor (8-byte object).
//  [NOT byte-identical] placement-dependent (relative E8 call to the
//  CBaseClassNonCopyableCtor and the high-VA vftable
//  (??_7CFullScreenMoviePlayer@NUI@@6B@, 0x01AF5178)).
//
//  void *CFullScreenMoviePlayerCtor(void *obj)
//
//  Construct the 8-byte NUI::CFullScreenMoviePlayer object (engine member
//  0xB4, built over LHAlloc(8) in RunFrontEnd): run the
//  CBaseClassNonCopyableCtor (base vtable, overwritten below), store the
//  (placeholder) vtable (slot 0 = F3StubRelease, see the placeholder-vtable
//  block above), zero +4, and return obj. The original is thiscall (obj in
//  ECX, plain retn); declared here as a plain free function per the project
//  convention.
static void *CFullScreenMoviePlayerCtor(void *obj)
{
    F3BaseClassNonCopyableCtor(obj);
    *(void **)obj = g_CFullScreenMoviePlayerVtable;
    *(void **)((char *)obj + 4) = 0;
    return obj;
}

//  0x1DC269C -- the live 96-byte game-impl pointer (dword_1DC269C).  Written by
//  GameImplCtor (sub_712120); cleared by GameImplTeardown (sub_711DD0).  Read
//  cross-TU by the canvas-pair acquire (CanvasPairAcquire, sub_7116E0, in
//  gamemain_gui.cpp), so it is a single engine-wide global (declared extern
//  in gamemain_internal.h).
int *g_dword_1DC269C = 0;   // 0x1DC269C: the live 96-byte game-impl


//  JmpLHFree2  (0x712AE0 - 0x712AE5)  -- the 5-byte tail-jump thunk `jmp LHFree`
//  that the 20-byte float block's SEH handler dispatches to.  [NOT byte-identical]
//  plain C++ equivalent of the tail-jump (frees its arg).
static void JmpLHFree2(int arg) { if (arg != 0) LHFree((void *)arg); }


//  ReleaseListNode28 / ReleaseListNode32  (sub_715810 / sub_714C40) -- the
//  recursive in-node finalizers shared by ResetSubList28 / ResetSubList32.
//  Their fast path dispatches the flag-set check (the block's flag byte at
//  +0x19 / +0x1D is 1, so the original returns immediately).  Only flag-set
//  blocks are ever constructed here, so the recursive release path (flag
//  clear) is never hit and the fast path is implemented as the faithful no-op.
static void ReleaseListNode28(void *node) { (void)node; }

static void ReleaseListNode32(void *node) { (void)node; }


//  F3SubListCtor28 / F3SubListCtor32  (sub_7158A0 / sub_715920) -- the 4-byte
//  self-referencing "sub-list" ctor.  Builds:
//   - a 4-byte v4 block holding the object pointer (*v4 = obj), stored at +0
//   - a blockSize-byte v5 block (28 bytes for the impl+0x10 sub-list, 32 for
//     the impl+0x30 sub-list): word 0 / word 1 / word 2 all = v5 (self-refs);
//     flag byte at +blockSize-4 (+0x18 / +0x1C) = 1 and flag byte at
//     +blockSize-3 (+0x19 / +0x1D) = 1; stored at word 6 (+0x18)
//   - word 7 (+0x1C) = 0 (the flag-clear word)
//  The original's word-0 guard ("if (v5 != 0)") is the real guard; the "!= -4"
//  / "!= -8" decompiler guards are artifacts of the lea/test/jz pattern and are
//  always true for a successful LHAlloc.
static void *F3SubListCtor28(void *obj)
{
    int *this_ = (int *)obj;
    int *v4 = (int *)LHAlloc(4);
    if (v4 != 0)
        *v4 = (int)obj;
    this_[0] = (v4 != 0) ? (int)v4 : 0;
    char *v5 = (char *)LHAlloc(28);
    if (v5 != 0)
    {
        *(DWORD *)(v5 + 0) = 0;
        *(DWORD *)(v5 + 4) = 0;
        *(DWORD *)(v5 + 8) = 0;
        v5[25] = 0;
        v5[24] = 1;
        this_[6] = (int)v5;
        v5[25] = 1;
        *(DWORD *)(v5 + 4) = (DWORD)v5;
        *(DWORD *)(v5 + 0) = (DWORD)v5;
        *(DWORD *)(v5 + 8) = (DWORD)v5;
    }
    else
        this_[6] = 0;
    this_[7] = 0;
    return obj;
}

static void *F3SubListCtor32(void *obj)
{
    int *this_ = (int *)obj;
    int *v4 = (int *)LHAlloc(4);
    if (v4 != 0)
        *v4 = (int)obj;
    this_[0] = (v4 != 0) ? (int)v4 : 0;
    char *v5 = (char *)LHAlloc(32);
    if (v5 != 0)
    {
        *(DWORD *)(v5 + 0) = 0;
        *(DWORD *)(v5 + 4) = 0;
        *(DWORD *)(v5 + 8) = 0;
        v5[29] = 0;
        v5[28] = 1;
        this_[6] = (int)v5;
        v5[29] = 1;
        *(DWORD *)(v5 + 4) = (DWORD)v5;
        *(DWORD *)(v5 + 0) = (DWORD)v5;
        *(DWORD *)(v5 + 8) = (DWORD)v5;
    }
    else
        this_[6] = 0;
    this_[7] = 0;
    return obj;
}


//  ResetSubList28 / ResetSubList32  (sub_716670 / sub_716760) -- the sub-list
//  reset called from GameImplTeardown.  On a constructed block the flag byte
//  is always set, so the original's recursive release finalizer (ReleaseListNode*)
//  dispatches the no-op fast path; the remaining writes are redundant self-
//  references plus the flag-clear word.  The 8-byte out-buffer the original
//  builds is discarded by the caller, so this is faithfully: clear word 7.
static void ResetSubList28(int *this_)
{
    void *v5 = (void *)this_[6];
    if (v5 != 0)
        *(DWORD *)((char *)v5 + 4) = (DWORD)v5;
    this_[7] = 0;
}

static void ResetSubList32(int *this_)
{
    void *v5 = (void *)this_[6];
    if (v5 != 0)
        *(DWORD *)((char *)v5 + 4) = (DWORD)v5;
    this_[7] = 0;
}


//  GameImplTeardown  (sub_711DD0, 0x711DD0 - 0x711EAF)  -- release the impl's
//  +0x5C / +0x54 SEH blocks, zero the +0x58/+0x5C / +0x50/+0x54 slots, then
//  the two sub-list slots (+0x48/+0x4C and +0x28/+0x2C) and free the 4-byte
//  / 28-byte / 32-byte blocks.  [NOT byte-identical] placement-dependent (the
//  relative E8 calls into LHFree / InterlockedDecrement).
static void GameImplTeardown(void *obj)
{
    int *this_ = (int *)obj;

    g_dword_1DC269C = 0;

    if (this_[23] != 0 && InterlockedDecrement((volatile LONG *)this_[23]) == 0)
    {
        void **b = (void **)this_[23];
        ((void (*)(void *))b[1])(b[2]);
        LHFree(b);
    }
    this_[22] = 0;   // +0x58
    this_[23] = 0;   // +0x5C

    if (this_[21] != 0 && InterlockedDecrement((volatile LONG *)this_[21]) == 0)
    {
        void **b = (void **)this_[21];
        ((void (*)(void *))b[1])(b[2]);
        LHFree(b);
    }
    this_[20] = 0;   // +0x50
    this_[21] = 0;   // +0x54

    ResetSubList32(this_ + 12);   // +0x30's sub-list
    LHFree((void *)this_[18]);    // +0x48: the 32-byte block
    LHFree((void *)this_[12]);    // +0x30: the 4-byte block
    this_[18] = 0;   // +0x48
    this_[19] = 0;   // +0x4C

    ResetSubList28(this_ + 4);    // +0x10's sub-list
    LHFree((void *)this_[10]);    // +0x28: the 28-byte block
    LHFree((void *)this_[4]);     // +0x10: the 4-byte block
    this_[10] = 0;   // +0x28
    this_[11] = 0;   // +0x2C
}


//  ReleaseGameImpl  (sub_7172B0, 0x7172B0 - 0x7172CB)  -- the SEH handler for
//  the wrapper's 12-byte block: tear down the 96-byte impl and free it.  [NOT
//  byte-identical] placement-dependent (the relative E8 calls into
//  GameImplTeardown / LHFree).
static int ReleaseGameImpl(int arg)
{
    if (arg != 0)
    {
        GameImplTeardown((void *)arg);
        LHFree((void *)arg);
    }
    return 0;
}


//  RegisterFloatBlockSeh  (sub_7136D0, 0x7136D0 - 0x71374A)  -- the SEH
//  installer for the 20-byte float block at impl+0x50: release the old SEH
//  block at this+4, store the value, and build a 12-byte SEH block
//  {refcount=1, handler=JmpLHFree2, arg=value}.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls into LHAlloc / LHFree /
//  InterlockedDecrement / JmpLHFree2).
static void *RegisterFloatBlockSeh(void *obj, void *value)
{
    int *this_ = (int *)obj;
    int oldBlock = this_[1];
    if (oldBlock != 0 && InterlockedDecrement((volatile LONG *)oldBlock) == 0)
    {
        void **b = (void **)oldBlock;
        ((void (*)(void *))b[1])(b[2]);
        LHFree((void *)oldBlock);
    }
    this_[1] = 0;
    this_[0] = (int)value;
    if (value != 0)
    {
        int *block = (int *)LHAlloc(12);
        if (block == 0)
        {
            this_[1] = 0;
            return 0;
        }
        block[0] = 1;                 // refcount
        block[1] = (int)JmpLHFree2;   // handler: free the float block on release
        block[2] = (int)value;
        this_[1] = (int)block;
        return block;
    }
    return value;   // a2 == 0: the original returns a2 (= 0)
}


//  RegisterWrapperSeh  (sub_7172D0, 0x7172D0 - 0x717343)  -- the 8-byte
//  {value, SEH block} wrapper installer: release the old SEH block at obj+4,
//  store the value, and build a 12-byte SEH block {refcount=1,
//  handler=ReleaseGameImpl, arg=value}.  [NOT byte-identical] placement-
//  dependent (the relative E8 calls into LHAlloc / LHFree / InterlockedDecrement
//  / ReleaseGameImpl).
static void *RegisterWrapperSeh(void *obj, void *value)
{
    int *this_ = (int *)obj;
    int oldBlock = this_[1];
    if (oldBlock != 0 && InterlockedDecrement((volatile LONG *)oldBlock) == 0)
    {
        void **b = (void **)oldBlock;
        ((void (*)(void *))b[1])(b[2]);
        LHFree((void *)oldBlock);
    }
    this_[1] = 0;
    this_[0] = (int)value;
    if (value != 0)
    {
        int *block = (int *)LHAlloc(12);
        if (block == 0)
        {
            this_[1] = 0;
            return 0;
        }
        block[0] = 1;                     // refcount
        block[1] = (int)ReleaseGameImpl;  // handler
        block[2] = (int)value;
        this_[1] = (int)block;
        return block;
    }
    return value;   // a2 == 0: the original returns a2 (= 0)
}


//  GameImplCtor  (sub_712120, 0x712120 - 0x7121DA)  -- the 96-byte game-impl
//  ctor: the 1-word / 4-byte flag pattern, the two 4-byte + 28/32-byte
//  self-referencing sub-lists (impl+0x10 and impl+0x30), the 20-byte float
//  block ({1.5707964f, 1.5707964f, 0.5f, 0.5f, 0.5f}, dword_1BD15FC = 3.1415927f
//  and dword_1AEA1E0 = 0.5f) and its SEH block.  [NOT byte-identical]
//  placement-dependent (relative E8 calls to F3SubListCtor28/32 /
//  RegisterFloatBlockSeh and the high-VA global dword_1DC269C).
static void *GameImplCtor(void *obj)
{
    int *this_ = (int *)obj;
    char *b = (char *)obj;

    this_[0] = 1;
    b[9] = 1; b[10] = 1; b[11] = 1; b[12] = 1;   // bytes +9..+12 = 1
    b[4] = 0; b[5] = 0; b[6] = 0; b[7] = 0; b[8] = 0;  // bytes +4..+8 = 0

    F3SubListCtor28((void *)(this_ + 4));   // +0x10
    F3SubListCtor32((void *)(this_ + 12));  // +0x30

    this_[20] = 0;                            // +0x50
    this_[21] = 0;                            // +0x54
    this_[22] = 0;                            // +0x58
    this_[23] = 0;                            // +0x5C
    g_dword_1DC269C = this_;

    float *block = (float *)LHAlloc(20);
    if (block != 0)
    {
        block[0] = 3.1415927f * 0.5f;     // dword_1BD15FC * dword_1AEA1E0
        block[1] = 3.1415927f * 0.5f;
        block[2] = 0.5f;                    // dword_1AEA1E0
        block[3] = 0.5f;
        block[4] = 0.5f;
    }
    RegisterFloatBlockSeh((void *)(this_ + 20), block);
    return obj;
}


//  GameImplWrapperCtor  (sub_712430, 0x712430 - 0x71246F)  -- the 8-byte
//  {value, SEH block} wrapper ctor: zero both words, allocate the 96-byte game
//  impl and register it via RegisterWrapperSeh (the SEH slot stored at +4).
//  [NOT byte-identical] placement-dependent (the relative E8 calls into
//  GameImplCtor / RegisterWrapperSeh / LHAlloc).
static void *GameImplWrapperCtor(void *obj)
{
    void **this_ = (void **)obj;
    this_[0] = 0;
    this_[1] = 0;
    int *impl = (int *)LHAlloc(96);
    if (impl != 0)
        GameImplCtor((void *)impl);
    RegisterWrapperSeh(obj, impl);
    return obj;
}

static void  nullsub_29(void) {}


// The 36-byte F3WString wide-path struct now lives in gamemain.h (it is
// shared with the CLuaManager serialise-script path in engine/luavm.cpp).

extern wchar_t *F3WStringData(F3WString *s)
{
    return (s->cap < 8) ? s->u.buf : (wchar_t *)s->u.ptr;
}


extern void F3WStringReset(F3WString *s)
{
    s->cap = 7;
    s->len = 0;
    s->u.buf[0] = 0;
    s->e1 = s->e2 = 0;
}


// the "if (cap >= 8) LHFree()" idiom -- drop the SSO string's heap buffer
extern void F3WStringFree(F3WString *s)
{
    if (s->cap >= 8)
        LHFree((void *)s->u.ptr);
}


// free + reset (the balanced reuse idiom)
extern void F3WStringClear(F3WString *s)
{
    F3WStringFree(s);
    F3WStringReset(s);
}


// sub_435C10 -- assign (src, len) into the string. The original's callers
// free the previous heap buffer and reset len / cap before calling.
//  [c0000374 write-site probe] see gamemain_banks.cpp's SpeechBankWideResize:
//  a stale F3WString* (a field still reads the UAF poison) names the dangling
//  writer via [ebp+4].  The wsprintfA buffer forces the frame pointer.
static int g_f3UafF3WAssign = 0;
extern __declspec(noinline) void F3WStringAssign(F3WString *s, const wchar_t *src, unsigned int len)
{
    if ((s->cap == 0xDDDDDDDDu || s->len == 0xDDDDDDDDu || s->d0 == 0xDDDDDDDDu)
        && g_f3UafF3WAssign < 40)
    {
        char  m[176];
        void *caller;
        ++g_f3UafF3WAssign;
        __asm mov eax, [ebp+4]
        __asm mov caller, eax
        wsprintfA(m, "[Fable3] UAF-WRITER F3WAssign: s=%p len=%u caller=%p\n",
                  (void *)s, len, caller);
        OutputDebugStringA(m);
    }
    if (len > 7)
    {
        s->u.ptr = (DWORD)LHAlloc(2 * (len + 1));
        s->cap = len + 1;
    }
    else
        s->cap = 7;
    wchar_t *dst = F3WStringData(s);
    for (unsigned int i = 0; i < len; i++)
        dst[i] = src[i];
    dst[len] = 0;
    s->len = len;
    s->e1 = s->e2 = 0;
}


// ANSI -> wide, then assign (F3WStringReset + F3WStringAssign; the building
// block of F3WStringFromAnsi (sub_4358A0) minus the separator pass).
extern void F3WStringAssignAnsi(F3WString *s, const char *src)
{
    wchar_t dst[0x801];
    int n = (int)mbstowcs(dst, src, 0x801);
    if (n < 0)
        n = 0;
    F3WStringAssign(s, dst, (unsigned int)n);
}


// sub_436BA0 -- path normalization: the original scans case-insensitively
// (towlower) for '/' and replaces each with '\\', then appends a trailing
// '\\' when the path does not already end in one.
extern void F3WStringNormalize(F3WString *s)
{
    wchar_t *p = F3WStringData(s);
    for (unsigned int i = 0; i < s->len; i++)
        if (p[i] == '/')
            p[i] = L'\\';
    if (s->len != 0 && p[s->len - 1] != L'\\')
    {
        p[s->len] = L'\\';
        s->len++;
    }
}


// sub_4357C0 -- the separator pass: the original scans case-insensitively
// (towlower) for '/' and replaces each in place with '\\'.  Unlike
// F3WStringNormalize (sub_436BA0), it does not append a trailing separator.
extern void F3WStringNormalizeSeparators(F3WString *s)
{
    wchar_t *p = F3WStringData(s);
    for (unsigned int i = 0; i < s->len; i++)
        if (p[i] == '/')
            p[i] = L'\\';
}


//  F3WStringFromAnsi  (0x4358A0 - 0x43593D)  -- build the 36-byte front-end
//  wide path string from an ANSI string: reset the SSO layout (cap 7, len 0,
//  first wchar 0, the +28 / +32 words zeroed), mbstowcs_s the whole source
//  into a 0x801-wchar stack buffer, assign (src, wcslen) through sub_435C10
//  (F3WStringAssign), then the sub_4357C0 separator pass ('/' -> '\\').
//  The original is a thiscall + retn 4 hybrid (the string in ECX, the ANSI
//  buffer on the stack) that returns this; here it is a plain two-arg free
//  function per the project convention.
//  [NOT byte-identical] placement-dependent: E8 calls to the _mbstowcs_s /
//  __alloca_probe / __security_check_cookie CRT slots and to sub_435C10 /
//  sub_4357C0, plus the original 0x1010-byte stack frame and cookie.
//  Exposed (non-static) for the CLuaManager serialise-script path
//  (engine/luavm.cpp); declared in gamemain.h.
F3WString *F3WStringFromAnsi(F3WString *obj, const char *src)
{
    F3WStringAssignAnsi(obj, src);
    F3WStringNormalizeSeparators(obj);
    return obj;
}


//  F3FnvHash  (0x56DFA0 - 0x56DFC5)  -- the FNV 32-bit hash primitive:
//  h = seed, then per 16-bit unit (up to the NUL word) h = (h * 0x1000193) ^
//  (the unit's low byte).  cdecl (the wide string in a1, the seed in a2) --
//  the FNV-1 iteration order (multiply, then xor) with the standard 32-bit
//  offset basis / prime, over the low byte of each wide unit.
static DWORD F3FnvHash(const wchar_t *s, DWORD seed)
{
    while (*s != 0)
    {
        seed = seed * 16777619u ^ (DWORD)(unsigned char)*s;
        s++;
    }
    return seed;
}


//  GetWideStringHash  (0x56DFD0 - 0x56E023)  -- the cached FNV 32-bit hash of
//  the 36-byte F3WString's data, stored in the string's own +28 word (e1): when
//  e1 is 0 and len is non-zero, take the data (the SSO buffer at +4 when
//  cap < 8, else the heap pointer -- F3WStringData) and, when it is non-null
//  and non-empty (wcsnlen up to 0x800 wchars), cache + return
//  F3FnvHash(data, 0x811C9DC5); otherwise cache 0.  Always returns the
//  (now-cached) e1 word.  thiscall in the original (the string in ECX).
//  [NOT byte-identical] placement-dependent (the _wcsnlen IAT slot + the
//  relative E8 call to F3FnvHash).  Exposed (non-static) for the CLuaManager
//  serialise-script path (engine/luavm.cpp) and the CWin32FileSystem verbose
//  open log / failure report; declared in gamemain.h.
int GetWideStringHash(F3WString *s)
{
    if (s->e1 == 0 && s->len != 0)
    {
        const wchar_t *data = F3WStringData(s);
        if (data != 0 && wcsnlen(data, 0x800) != 0)
            s->e1 = F3FnvHash(data, 0x811C9DC5u);
        else
            s->e1 = 0;
    }
    return (int)s->e1;
}


//  RegisterAssetLanguages  (sub_718250, 0x718250 - 0x718686)  -- register one
//  standard asset's language variants into the VFS archive collection: a1 =
//  the asset's F3WString path (e.g. "speech\speech.bnk"), a2 = its lip
//  component / package name ("speech", "speechdoc", "lipsync", "text",
//  "fonts", "videos", "gui").  Called once per asset by
//  RegisterStandardAssets.
//
//  The original is cdecl with two stack arguments and a plain `retn`.  It
//
//   1. takes the VFS archive collection (GetVfsArchiveCollection, sub_180D9B0)
//      and builds the "language\\" label block (FileSubsysWideLabelAssign,
//      sub_436CB0); initialises the two scratch shared slots (the second one
//      is only init / released), sets the keyed slot to the component name
//      (SetSharedSlot) and resolves the component's path into the resolved
//      slot (ResolveLipComponentSlotPath, sub_717D60), then releases the key
//      slot;
//   2. when the component resolved, labels the resolved path, joins it under
//      the "language" label (FileSubsysWideLabelAssign +
//      WideStringJoinNormalize, sub_5AF2E0), joins the asset onto that
//      language path and onto the "language\\" prefix (VfsArchiveNameJoin,
//      sub_5B20E0), and registers the "language\\"-prefixed path through
//      FileManifestNewPushCollection (sub_180D780); then frees the five
//      scratch blocks (the "if (cap >= 8) LHFree" + SSO reset idiom);
//   3. registers the same pair for the "language\\en-uk" fallback
//      (FileSubsysWideLabelAssign + two VfsArchiveNameJoin + the manifest
//      registration + three frees);
//   4. when the culture array is non-empty (g_dword_1DC27EC / g_dword_1DC27F0,
//      the InitLipCultures 96-byte-per-entry culture name table), walks it per
//      culture: labels the culture name, builds "language" + name
//      (WideStringConcat, sub_5B12A0), assigns / normalizes it into the
//      culture block (SpeechBankWideAssign, sub_435B20 + F3WStringNormalize,
//      sub_436BA0), frees the concat block, joins the culture path and the
//      "language\\" prefix onto the asset (VfsArchiveNameJoin), registers
//      through FileManifestNewPushCollection, and frees the five scratch
//      blocks;
//   5. releases the two scratch slots (the second release's result is the
//      return value -- the original instead returns LHFree's EAX when the
//      "language\\" block still holds a heap buffer, which is discarded here
//      as the caller only forwards it) and frees the "language\\" block.
//
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the
//  shared-slot / wide-string / VFS helpers above, the __security_cookie
//  prologue, and the high-VA .rdata literals "language\\" / "language" /
//  "language\\en-uk" and the empty-string fallback).
static long RegisterAssetLanguages(F3WString *assetPath, const char *component)
{
    void           *collection = GetVfsArchiveCollection();   // sub_180D9B0
    F3WString       langDir;        // the "language\\" label block
    F3WString       compLabel;      // "language" / "language\\en-uk" / culture label
    F3WString       langLabel;      // the loop's "language" label block
    F3WString       resolvedLabel;  // the resolved component path label
    F3WString       langJoin;       // "language" + resolved path (normalized)
    F3WString       langAsset;      // langJoin + asset path
    F3WString       enUkAsset;      // "language\\en-uk" + asset path
    F3WString       dirAsset;       // "language\\" + asset path
    F3WString       cultureJoin;    // loop: "language" + culture (normalized)
    F3WString       cultureAsset;   // loop: cultureJoin + asset path
    F3SharedBuffer *keySlot = 0;
    F3SharedBuffer *resolvedSlot = 0;
    F3SharedBuffer *unusedSlot = 0;
    long            result;

    // the scratch blocks start in the empty SSO layout (the original's
    // uninitialized stack blocks are reset before their first use).
    F3WStringReset(&langDir);
    F3WStringReset(&compLabel);
    F3WStringReset(&langLabel);
    F3WStringReset(&resolvedLabel);
    F3WStringReset(&langJoin);
    F3WStringReset(&langAsset);
    F3WStringReset(&enUkAsset);
    F3WStringReset(&dirAsset);
    F3WStringReset(&cultureJoin);
    F3WStringReset(&cultureAsset);

    FileSubsysWideLabelAssign((F3WString28 *)&langDir, "language\\");
    InitSharedSlot(&resolvedSlot);
    InitSharedSlot(&unusedSlot);
    (void)SetSharedSlot(&keySlot, component, -1);
    result = ResolveLipComponentSlotPath(&keySlot, &resolvedSlot);
    ReleaseSharedSlot(&keySlot);

    if (result != 0)
    {
        // the resolved component path (the empty string when the slot is null)
        const char *path = (resolvedSlot != 0) ? resolvedSlot->data : "";
        FileSubsysWideLabelAssign((F3WString28 *)&resolvedLabel, path);
        FileSubsysWideLabelAssign((F3WString28 *)&compLabel, "language");
        WideStringJoinNormalize(&compLabel, &langJoin, &resolvedLabel);
        VfsArchiveNameJoin(&langAsset, &langJoin, assetPath);
        VfsArchiveNameJoin(&dirAsset, &langDir, assetPath);
        FileManifestNewPushCollection(collection, (void **)&dirAsset);   // sub_180D780
        F3WStringClear(&dirAsset);
        F3WStringClear(&langAsset);
        F3WStringClear(&langJoin);
        F3WStringClear(&compLabel);
        F3WStringClear(&resolvedLabel);
    }

    // the "language\en-uk" fallback registration
    FileSubsysWideLabelAssign((F3WString28 *)&compLabel, "language\\en-uk");
    VfsArchiveNameJoin(&enUkAsset, &compLabel, assetPath);
    VfsArchiveNameJoin(&dirAsset, &langDir, assetPath);
    FileManifestNewPushCollection(collection, (void **)&dirAsset);
    F3WStringClear(&dirAsset);
    F3WStringClear(&enUkAsset);
    F3WStringClear(&compLabel);

    // the per-culture registrations
    if (g_dword_1DC27F0 != 0)
    {
        DWORD count = g_dword_1DC27F0;
        DWORD index = 0;
        DWORD offset = 0;
        do
        {
            const char *name = (const char *)(g_dword_1DC27EC + offset);
            FileSubsysWideLabelAssign((F3WString28 *)&compLabel, name);
            FileSubsysWideLabelAssign((F3WString28 *)&langLabel, "language");
            WideStringConcat(&resolvedLabel, &langLabel, &compLabel);
            // the culture block: assign the concat, normalize, drop the concat
            cultureJoin.cap = 7;
            cultureJoin.len = 0;
            cultureJoin.u.buf[0] = 0;
            SpeechBankWideAssign(&cultureJoin, &resolvedLabel, 0, 0xFFFFFFFFu);
            F3WStringNormalize(&cultureJoin);
            F3WStringClear(&resolvedLabel);
            VfsArchiveNameJoin(&cultureAsset, &cultureJoin, assetPath);
            VfsArchiveNameJoin(&dirAsset, &langDir, assetPath);
            FileManifestNewPushCollection(collection, (void **)&dirAsset);
            F3WStringClear(&dirAsset);
            F3WStringClear(&cultureAsset);
            F3WStringClear(&cultureJoin);
            F3WStringClear(&langLabel);
            F3WStringClear(&compLabel);
            offset += 96;
            ++index;
        } while (index < count);
    }

    ReleaseSharedSlot(&unusedSlot);
    result = ReleaseSharedSlot(&resolvedSlot);
    F3WStringFree(&langDir);
    return result;
}


//  RegisterStandardAssets  (0x718690 - 0x718BCC)  -- register the game's
// standard asset packages into the language / VFS resource table. Walks a
// fixed list of
// (path, package) pairs; for each it builds a temp F3WString (sub_4358A0 =
// F3WStringFromAnsi), registers it by package (RegisterAssetLanguages,
// sub_718250), then drops the
// string's heap buffer (the "if (cap >= 8) LHFree" idiom -- every path here is
// > 7 chars, so it is always heap-allocated and freed).
// [NOT byte-identical] the original is 26 hand-inlined
// (push-constant / call) blocks referencing high-VA .rdata string constants
// and E8 calls to F3WStringFromAnsi (sub_4358A0) / sub_718250 / LHFree.
// (sub_718250 is implemented above as RegisterAssetLanguages.)
int RegisterStandardAssets(void)
{
    static const struct F3Asset { const char *path; const char *package; }
        kAssets[] =
    {
        { "speech/speech.bnk",              "speech"    },
        { "speech/speech.bnk.dat",          "speech"    },
        { "speech/expressions.bnk",         "speech"    },
        { "speech/expressions.bnk.dat",     "speech"    },
        { "speechdoc/speech.adb",           "speechdoc" },
        { "speechdoc/speech_vo.adb",        "speechdoc" },
        { "lipsync/lipsync.bnk",            "lipsync"   },
        { "lipsync/lipsync.bnk.dat",        "lipsync"   },
        { "lipsync/expressions.bnk",        "lipsync"   },
        { "lipsync/expressions.bnk.dat",    "lipsync"   },
        { "speech/cutscenes.vfsconfig",     "speech"    },
        { "speech/cutscenes_vo.vfsconfig",  "speech"    },
        { "text/book.babel",                "text"      },
        { "patch_text/book.babel",          "text"      },
        { "fonts/gui_normal.bft",           "fonts"     },
        { "videos/childbirth.bik",          "videos"    },
        { "videos/fall_m.bik",              "videos"    },
        { "videos/fall_f.bik",              "videos"    },
        { "videos/herospire.bik",           "videos"    },
        { "videos/historyalbion.bik",       "videos"    },
        { "videos/marriage.bik",            "videos"    },
        { "videos/newbeginnings.bik",       "videos"    },
        { "gui/gui_textures.bnk",           "gui"       },
        { "gui/gui_textures.bnk.dat",       "gui"       },
        { "gui/gui_texture_headers.bnk",    "gui"       },
        { "gui/gui_texture_headers.bnk.dat","gui"       },
    };
    const unsigned n = (unsigned)(sizeof(kAssets) / sizeof(kAssets[0]));
    F3WString s;
    int rc = 0;
    for (unsigned i = 0; i < n; ++i)
    {
        F3WStringFromAnsi(&s, kAssets[i].path);         // sub_4358A0
        rc = (int)RegisterAssetLanguages(&s, kAssets[i].package);   // register by package
        F3WStringFree(&s);                              // if (cap >= 8) LHFree
    }
    return rc;
}


// ============================================================
//  InitFrontendData's framework callees.  The shared-slot / path / archive /
//  file-subsystem clusters are not implemented yet, so these mirror the
//  observable behavior (slot init / release, the Win32 probes) and stub the
//  deep archive work.
// ============================================================

// sub_18AC3A0: the exe's directory (drive + path via _splitpath) into a
// shared slot.
extern F3SharedBuffer **SetExeDirSlot(F3SharedBuffer **slot)
{
    char file[260];
    char drive[12];
    char dir[264];
    char out[0x114];
    GetModuleFileNameA(0, file, 0x104);
    _splitpath_s(file, drive, 0x0A, dir, 0x104, 0, 0, 0, 0);
    _snprintf(out, sizeof out, "%s%s", drive, dir);
    return SetSharedSlot(slot, out, -1);
}


// ============================================================
//  RunFrontEnd  (0x0061CB70 - 0x0061D7D6)  -- the game start-up / frontend
//  driver
//  [NOT byte-identical] placement-dependent (hundreds of relative calls to
//  engine callees, xlive.dll / steam_api imports, and Win32 functions) and
//  it references high-VA data globals / IAT slots.
//
//  char RunFrontEnd(void *obj, int arg)   (obj = the CGameEngine, 356 bytes)
//
//  thiscall + `retn 4` in the original: obj in ECX, one int on the stack
//  (the game-thread argument / command-line int), result byte in AL. Returns
//  1 on success (the frontend ran and the device / threads were started), 0
//  when the user cancelled sign-in / the frontend was aborted.
//
//  The control flow mirrors the disassembly: the Steam / XNA set-up, the
//  manager "run the game" dispatch, the XNA sign-in / guide / message-box UI
//  loop, the device + engine sub-object construction, and the shared cleanup
//  epilogue (success returns 1, cancel / failure returns 0).
// ============================================================
char RunFrontEnd(void *obj, int arg)
{
    char   *base = (char *)obj;
    DWORD  *dw   = (DWORD *)obj;

    // ---- locals (the original's stack frame) ----
    F3SharedBuffer *steamSlot = 0;          // the "Data/ThisIsSteam" string slot
    char            v108[100];              // LoadVideoOptions object (the 96-byte option-map triple)
    DWORD           v70[5];                 // the video-options file-path shared slot (MakeVideoOptionsPath)
    DWORD           str103[13];             // the 52-byte saved video-options record (v103..v106)
    DWORD           v107 = 0;               // the separate command-line word
    DWORD           v84[2];                 // GetDefaultResolution slot ({width, height})
    F3SharedBuffer *v88 = 0;                // MakeAbnormalShutdownPath / SharedFileExists slot
    DWORD           v93[7];                 // the CDiskFileWin32 / CAFile object (28 bytes)
    F3SharedBuffer *v96;                    // InitSharedSlot / ReleaseSharedSlot slot
    DWORD           notify[2];              // the 8-byte XNotify buffer
    F3SharedBuffer *v76 = 0;               // SharedSlotToWide wide-string slot
    DWORD           v85, v86;               // GetCurrentResolution slots ({width, height})
    DWORD           v91, v92, v89, v90;     // sign-in UI strings
    DWORD           v102[2];
    DWORD           v97[2];
    int             v98, v99, v100, v101;
    int             v72;                    // var_16D (game ran)
    int             v71;                    // var_16E (sign-in wait flag)
    int             v164;                   // sub_1801C20 result
    void           *v168 = 0;              // FinalizeModelHeaders out-holder
    F3WString       vfsCfg;                 // the 36-byte "startup.vfsconfig" string (sub_4358A0)
    int             vfs[4];                 // the 16-byte vfs config word block
    F3AString       modelHdr;               // the 28-byte "globals_model_headers" string (F3AStringAssign / sub_402F00)
    F3SharedBuffer *v160slot = 0;          // microsoft_logo.bik string slot
    char            result = 0;             // default: cancel / failure -> 0

    // 1. Framework / engine bootstrap.
    InitEngineTime();   // 0x18A89A0: capture the engine-start QPC counter / frequency
    InitNetworking();   // 0x6A7210: XLive init, pre-translate hook, CNetLiveSystem + CNetManager

    // 2. Ensure the XNA notification listener exists (obj+0xE8).
    if (dw[0xEA / 4] == 0)
        dw[0xEA / 4] = XNotifyCreateListener(3, 0);

    // 3. Probe the Steam data slot ("Data/ThisIsSteam").
    SetSharedSlot(&steamSlot, "Data/ThisIsSteam", -1);
    int steamOk = SharedFileExists(&steamSlot);
    ReleaseSharedSlot(&steamSlot);
    if (steamOk != 0)
    {
        g_byte_1DBDC49 = 1;
        if (SteamAPI_Init() != 0)
            g_byte_1DBDC4A = 1;
    }

    // 4. Build the small frontend strings.
    LoadVideoOptions(v108);   // 0x775EE0: build the video-options maps
    MakeVideoOptionsPath((F3SharedBuffer **)v70);   // 0x72F7B0: settings dir + "VideoOptions.xml"
    LoadVideoOptionsValues(str103, (F3SharedBuffer **)v70);

    // 5. Parse the command-line / locale words.
    DWORD *parsed = GetDefaultResolution(v84);    // 0x61A000: default resolution from the desktop aspect ratio
    g_dword_1C88DE4 = (DWORD)parsed[0];
    g_dword_1C88DE8 = (DWORD)parsed[1];
    if (((v107 >> 8) & 0xFF) == 0)   // BYTE1(v107)
    {
        str103[1] = (DWORD)parsed[0];
        str103[2] = (DWORD)parsed[1];
    }

    // 6. Build the file object + shared slot; show an error box on failure.
    MakeAbnormalShutdownPath(&v88);   // 0x67C930: settings dir + "abnormal_shutdown.tmp"
    v93[0] = (DWORD)g_CDiskFileWin32Vtable;
    memset(&v93[1], 0, 24);
    InitSharedSlot(&v96);
    int v88Exists = SharedFileExists(&v88);
    if (v88Exists != 0)
    {
        void *mgr   = GetManager();
        void **vt   = (void **)*(void ***)mgr;
        const WCHAR *title = GetLocalizedString((const WCHAR ***)GetLocaleEntry(g_dword_1DBDA90));
        const WCHAR *body  = GetLocalizedString((const WCHAR ***)GetLocaleEntry(g_dword_1DBDA8C));
        HWND hwnd = (HWND)((int (*)(void *))vt[8])(mgr);
        MessageBoxW(hwnd, body, title, 0x30);   // MB_OK | MB_ICONINFORMATION
    }
    else
    {
        EnsureParentDirectory(&v88);
        CDiskFileWin32Open((CDiskFileWin32 *)v93, &v88, 4, 2);
        CDiskFileWin32Close((CDiskFileWin32 *)v93);
    }

    v72 = 0;

    // 7. Dispatch the manager "run the game" vtable slot.
    {
        void *mgr  = GetManager();
        void **vt  = (void **)*(void ***)mgr;
        int   v13  = (int)(DWORD)SharedSlotToWide(&g_slot_1DBD048, &v76);
        int   r    =
            ((int (*)(void *, int, int, int, int, int, int, int, int))vt[1])(
                mgr, (int)v107, (int)str103[1], (int)str103[2], (int)str103[0], arg,
                (int)g_dword_1C86BF0, (int)g_dword_1C86C08, v13);
        ReleaseSharedSlotWide(&v76);
        if (r != 0)
        {
            DWORD *p = GetCurrentResolution(&v85);
            if ((unsigned char)str103[3] != (unsigned char)IsFullScreen()
                || (int)str103[1] != p[0]
                || (int)str103[2] != p[1])
            {
                str103[3] = (DWORD)IsFullScreen();
                DWORD *p2 = GetCurrentResolution(&v86);
                str103[1] = (DWORD)p2[0];
                str103[2] = (DWORD)p2[1];
                base[0x160] = 1;
                MakeVideoOptionsPath((F3SharedBuffer **)v70);   // 0x72F7B0
                SaveVideoOptionsFile((F3VideoOptions *)str103, (F3SharedBuffer **)v70);   // 0x775DA0
            }
            ResetGraphicsSurfaces();
            v72 = 1;
        }
    }

    // 8. Start the pump thread, set the cursor, and handle XNA sign-in.
    g_byte_1DBD9E0 = 1;
    _beginthread(RunGameLoop, 0, 0);
    SetCursor(LoadCursorA(0, (LPCSTR)0x7F00));
    v71 = 1;
    if (XUserGetSigninState(0) == 0)
    {
        void *mgr = GetManager();
        void **vt = (void **)*(void ***)mgr;
        ((void (*)(void *, int))vt[12])(mgr, 1);
        XShowSigninUI(1, 0);
        v71 = 0;
    }

    notify[0] = 0;
    notify[1] = 0;
    while (v71 == 0)
    {
        if (XNotifyGetNext(dw[0xEA / 4], 0, &notify[1], &notify[0]) != 0
            && notify[1] == 9 && notify[0] == 0)   // 0x0000000900000000
            v71 = 1;
        Sleep(1);
    }

    // 9. The XNA sign-in / guide / message-box UI loop (skipped when signed in).
    if (XUserGetSigninState(0) == 0)
    {
        int cancelled = 0;
        while (1)
        {
            void *mgr = GetManager();
            void **vt = (void **)*(void ***)mgr;
            ((void (*)(void *, int))vt[12])(mgr, 1);
            // Copy the four localized sign-in UI strings into their wide slots
            // (the wide shared-slot copy ctor, 0x19FFA20; thiscall + retn 4 in
            // the original -- destination slot in ECX, the locale entry on the
            // stack). Skipped in the standalone test (the user is signed in).
            CopySharedSlotWide((F3SharedBuffer **)&v91, (F3SharedBuffer **)GetLocaleEntry(g_dword_1DBDA80));
            CopySharedSlotWide((F3SharedBuffer **)&v92, (F3SharedBuffer **)GetLocaleEntry(g_dword_1DBDA84));
            CopySharedSlotWide((F3SharedBuffer **)&v89, (F3SharedBuffer **)GetLocaleEntry(g_dword_1DBDA88));
            CopySharedSlotWide((F3SharedBuffer **)&v90, (F3SharedBuffer **)GetLocaleEntry(g_dword_1DBDA7C));
            v102[0] = (DWORD)GetSharedSlotWide((F3SharedBuffer **)&v91);
            v102[1] = (DWORD)GetSharedSlotWide((F3SharedBuffer **)&v92);
            v98 = v99 = v100 = v101 = 0;
            v97[0] = v97[1] = 0;

            int code = 5;
            do
            {
                v70[0] = (DWORD)&v98;
                int a = (DWORD)GetSharedSlotWide((F3SharedBuffer **)&v89);
                int b = (DWORD)GetSharedSlotWide((F3SharedBuffer **)&v90);
                code = XShowMessageBoxUI(0, b, a, 2, v102, 0, 3, v97, &v98);
                if (code == 5)
                {
                    XCancelOverlapped(&v98);
                    v98 = v99 = v100 = v101 = 0;
                }
                Sleep(1);
            } while (code == 5);

            while ((DWORD)v98 == 997)
                Sleep(1);

            if (v97[0] == 1)
            {
                cancelled = 1;
                break;
            }

            v71 = 0;
            do
            {
                if (XNotifyGetNext(dw[0xEA / 4], 0, &notify[1], &notify[0]) != 0
                    && notify[1] == 9 && notify[0] == 0)
                    v71 = 1;
                Sleep(1);
            } while (v71 == 0);

            while (XShowGuideUI(0) != 0)
                Sleep(1);

            v71 = 0;
            do
            {
                if (XNotifyGetNext(dw[0xEA / 4], 0, &notify[1], &notify[0]) != 0
                    && notify[1] == 9 && notify[0] == 0)
                    v71 = 1;
                if (XUserGetSigninState(0) != 0)
                    break;
                Sleep(1);
            } while (v71 == 0);

            int signState = XUserGetSigninState(0);
            Sleep(1);
            ReleaseSharedSlotWide((F3SharedBuffer **)&v91);
            ReleaseSharedSlotWide((F3SharedBuffer **)&v89);
            ReleaseSharedSlotWide((F3SharedBuffer **)&v90);
            ReleaseSharedSlotWide((F3SharedBuffer **)&v92);

            if (signState != 0)
                goto signedIn;   // LABEL_46: the user signed in mid-loop
        }

        // Cancelled: tear down the file object, post WM_CLOSE, return 0.
        (void)cancelled;
        g_byte_1DBD9E0 = 0;
        WaitForEvent(&g_unk_1DBD9E8, -1, 0);
        {
            void *mgr = GetManager();
            void **vt = (void **)*(void ***)mgr;
            HWND hwnd = (HWND)((int (*)(void *))vt[8])(mgr);
            PostMessageA(hwnd, 0x10, 0, 0);   // WM_CLOSE
        }
        ReleaseSharedSlotWide((F3SharedBuffer **)&v91);
        ReleaseSharedSlotWide((F3SharedBuffer **)&v89);
        ReleaseSharedSlotWide((F3SharedBuffer **)&v90);
        ReleaseSharedSlotWide((F3SharedBuffer **)&v92);
        v93[0] = (DWORD)g_CDiskFileWin32Vtable;
        CDiskFileWin32Close((CDiskFileWin32 *)v93);
        goto epilogue;
    }

signedIn:
// 10. The signed-in continuation: front-end data + device construction.
    {
        // 0x61d1b3: CNetUserManagerRefreshSignin(CNetManagerGetUserManager(
        // GetNetManager())) — re-read local user 0's sign-in state after the
        // local sign-in and refresh the CNetUserManager's (+0x28) record 0.
        // CNetManagerGetUserManager is a byte-identical naked thiscall that
        // reads the CNetManager's +0x28 slot from ECX; a C expression cannot
        // stage that register, so read the slot directly (identical result).
        { 
          void *mgr = GetNetManager();
          void *um = (mgr != 0) ? (void *)*(DWORD *)((char *)mgr + 0x28) : 0;
          CNetUserManagerRefreshSignin(um); 
        }
        // 0x61d1ba: the front-end data / streaming init.  A usercall hybrid
        // in the original: ECX = obj, and the caller's live EBX / EBP / EDI /
        // ESI thread into the streaming manager's AddArchive dispatch (EDI
        // = the sign-in state, ESI = obj; EBX / EBP hold the caller's Sleep
        // IAT slot / frame pointer -- 0 here).
        InitFrontendData(obj, 0, 0, XUserGetSigninState(0), (int)(DWORD)obj);
        CreateHeapManager(g_byte_1DBD030 != 0);
        nullsub_7();
        RegisterNetStateFactoryRegs();

        const char *cmd = GetCommandLineA();
        g_byte_1DBD034 = (strstr(cmd, "WaitBeforeEnteringFrontEnd") != 0);
        base[0x24] = 0;
        CGameEngineClearNodeList(obj);

        // Copy the node-list pointers (heapNode -> +0x1C, listFirst -> +0x20).
        int heapNode  = (int)dw[0];
        int listFirst = (int)dw[0x14 / 4];
        dw[0x1C / 4] = (DWORD)heapNode;
        dw[0x20 / 4] = (DWORD)listFirst;

        void *p56 = LHAlloc(0x38);
        int   v35 = (p56 != 0) ? (int)CSortedMapCtor(p56) : 0;
        void *v36 = (void *)dw[0x98 / 4];
        if (v36 != 0)
        {
            CSortedMapDtor(v36);
            LHFree(v36);
        }
        dw[0x98 / 4] = (DWORD)v35;

        InitLipCultures();
        v164 = (int)GetFileSubsystem(0);             // sub_1801C20 (obj unused)
        F3WStringFromAnsi(&vfsCfg, "startup.vfsconfig");   // sub_4358A0
        memset(vfs, 0, sizeof(vfs));
        FileSubsysLoadVfsConfig((void *)v164, &vfsCfg);   // sub_1801580
        if (vfs[3] >= 8)
            LHFree((void *)vfs[0]);

        vfs[0] = vfs[1] = vfs[2] = 0;
        vfs[3] = 7;
        void *p48 = LHAlloc(0x30);
        int   v39 = (p48 != 0) ? (int)CPackageManagerCtor(p48) : 0;

        void *v40 = (void *)dw[0xAC / 4];
        if (v40 != 0)
            ((void (*)(void *, int))F3_VT(v40)[0])(v40, 1);
        dw[0xAC / 4] = (DWORD)v39;

        void *p288 = LHAlloc(0x120);
        int   v37 = (p288 != 0) ? (int)CVersionTableCtor(p288, (void *)dw[0xAC / 4]) : 0;

        void *v41 = (void *)dw[0xB0 / 4];
        if (v41 != 0)
        {
            CVersionTableDtor(v41);
            LHFree(v41);
        }
        dw[0xB0 / 4] = (DWORD)v37;

        CPackageManagerLoadCollections((void *)dw[0xAC / 4]);
        // 0x61D3B6: CGameVersionCopyFrom(base + 0xEC, CVersionTableGetVersion1(
        // engine+0xB0)) -- copies CV1 into the engine's +0xEC slot. CVersion
        // TableGetVersion1 is a byte-identical naked thiscall that reads the
        // table's +0x04 slot from ECX; a C expression cannot stage that
        // register, so read the slot directly (identical result).
        CGameVersionCopyFrom(base + 0xEC, (char *)dw[0xB0 / 4] + 4);
        ReinitEngineLua(obj, 0);

        void *p736 = LHAlloc(0x2E0);
        int   v44 = (p736 != 0) ? (int)CNetSaveGameCtor(p736) : 0;
        void *v45 = (void *)dw[0xA8 / 4];
        if (v45 != 0)
        {
            CNetSaveGameDtor(v45);   // 0x627690
            LHFree(v45);
        }
        dw[0xA8 / 4] = (DWORD)v44;

        g_off_1D8C850 = (void *)JmpLHAllocAligned;   // 0x619990 (the real aligned-alloc thunk)
        g_off_1D8C854 = (void *)JmpLHFreeAligned;    // 0x6199A0 (the real aligned-free thunk)
        LoadAudioMasteringProfiles();

        g_byte_1DBD9E0 = 0;
        WaitForEvent(&g_unk_1DBD9E8, -1, 0);
    }

    if (v72 == 0)
        goto epilogue;

    // 11. The device-created / worker-callback / thread-start block.
    {
        void *mgr = GetManager();
        void **vt = (void **)*(void ***)mgr;
        // vt[10] is CManagerWin32_SetFlag, a __declspec(naked) thiscall that
        // reads its argument at [esp+4] and stores through ECX ("mov AL,
        // [ESP+4]; mov [ECX+2Ch], AL; retn 4").  It must therefore be called
        // through a __thiscall function-pointer type: a plain C (cdecl) cast
        // leaves ECX undefined and hands the manager pointer to [esp+4] as if
        // it were the flag, so the byte write went to [ECX+0x2C] with a
        // garbage ECX (AV c0000005 writing 0xbBB5e185 on the GameThread).
        ((void (__thiscall *)(void *, int))vt[10])(mgr, (unsigned char)g_byte_1DBD01F);

        // vt[8] (CManagerWin32_GetWindow) is a plain C function here (it
        // ignores its argument), so it keeps the cdecl call form.
        HWND hwnd = (HWND)((int (*)(void *))vt[8])(GetManager());
        // Original: `push hwnd` once at 0x61D46C, then GetHeapManager
        // (sub_18FA3E0) — which takes no argument; the push is the pending
        // stdcall argument the decompiler mis-attributes to it — and
        // GetHeapManagerSlot1C (sub_18FA3D0, thiscall); SetSoundHWND
        // (sub_145D7B0) finally consumes the pushed hwnd, storing it into
        // dword_1DDC934 (the DirectSound SetCooperativeLevel window handle).
        // The stored value / return value are unused at this call site.
        void *hm = GetHeapManager();
        GetHeapManagerSlot1C(hm);
        SetSoundHWND((int)hwnd);
        // 0x61D487-0x61D48E: GetNetManager() -> CNetManagerGetVoiceManager
        // (the +0x30 slot) -> CNetVoiceManagerInit (sub_741E50, the CNetVoice-
        // Manager XNotify/XHV voice bring-up; implemented in netinit.cpp).
        CNetVoiceManagerInit(CNetManagerGetVoiceManager(GetNetManager()));

        ((F3ThiscallSetFn)SetPauseGameOnVMState)(GetWorker(), (F3CallbackFn)PauseGameOnVMState);   // 0x61D493
        ((F3ThiscallSetFn)SetMultiplayerPauseOnVMState)(GetWorker(), (F3CallbackFn)MultiplayerPauseOnVMState);   // 0x61D4B0
        ((F3ThiscallSetFn)SetArmedPauseOnVMState)(GetWorker(), (F3CallbackFn)ArmedPauseOnVMState);   // 0x61D4C1
        ((F3ThiscallSetFn)SetNetHeldCoopFailed)(GetWorker(), (F3CallbackFn)NetHeldCoopFailed);   // 0x61D4D0

        g_byte_2075F07 = 0;
        F3AStringReset(&modelHdr);                  // the default SSO ctor (cap = 15, len = 0, buf[0] = 0)
        F3AStringAssign(&modelHdr, "globals_model_headers", 0x15);   // sub_402F00
        void *v52 = FinalizeModelHeaders((void *)v164, &modelHdr, &v168);
        void *v52obj = *(void **)v52;
        if (v52obj != 0)
            ((void (*)(void *))F3_VT(v52obj)[1])(v52obj);
        void *v53 = (void *)dw[0x7C / 4];
        if (v53 != 0)
            ((void (*)(void *))F3_VT(v53)[2])(v53);
        dw[0x7C / 4] = (DWORD)v52obj;
        if (v168 != 0)
            ((void (*)(void *))F3_VT(v168)[2])(v168);
        if (modelHdr.cap >= 0x10)
            LHFree((void *)modelHdr.u.ptr);

        SetEngineService();
        void *e = GetEngineService();
        //  0x61D55F-0x61D560: `push edi; push edi` (edi = 0 since the 0x61D427
        //  xor) -- the worker's key / listener args are both 0 here.
        ForwardEngineServiceImpl(e, 0, 0);
        SetEngineStartedFlag();   // 0x61D56D
        StartTextureStreamer();

        void *p88 = LHAlloc(0x58);
        int   v55 = (p88 != 0) ? (int)CLoadingScreenCtor(p88) : 0;
        void *v56 = (void *)dw[0x28 / 4];
        if (v56 != 0)
            ((void (*)(void *, int))F3_VT(v56)[0])(v56, 1);
        dw[0x28 / 4] = (DWORD)v55;

        void *p8 = LHAlloc(8);
        int   v58 = (p8 != 0) ? (int)CGameRendererCtor(p8) : 0;
        void *v59 = (void *)dw[0x9C / 4];
        if (v59 != 0)
            ((void (*)(void *, int))F3_VT(v59)[0])(v59, 1);
        dw[0x9C / 4] = (DWORD)v58;
        CGameRendererApplySavedOptions((void *)v58, obj, v108, str103);

        ResetEngineTest((int)dw[0xBC / 4]);
        RegisterEngineTest((int)dw[0xBC / 4]);
        ClearCurrentThreadId();
        StartWorkerThread((void *)dw[0x9C / 4]);

        F3SharedBuffer **fileId = SetSharedSlot(&v160slot, "data\\art\\videos\\microsoft_logo.bik", -1);
        MountVideoFile(obj, fileId);
        ReleaseSharedSlot(&v160slot);
        InitParticleSystem(obj);

        base[0x84] = 0;
        dw[0x80 / 4] = (DWORD)_beginthread(MountPermanentBanks, 0x40000u, obj);

        void *p8b = LHAlloc(8);
        int   v62 = (p8b != 0) ? (int)CFullScreenMoviePlayerCtor(p8b) : 0;
        void *v63 = (void *)dw[0x2C / 4];
        if (v63 != 0)
            ((void (*)(void *, int))F3_VT(v63)[0])(v63, 1);
        dw[0x2C / 4] = (DWORD)v62;

        void *p8c = LHAlloc(8);
        int   v64 = (p8c != 0) ? (int)GameImplWrapperCtor(p8c) : 0;
        volatile LONG **v65 = (volatile LONG **)(void *)dw[0xB4 / 4];
        if (v65 != 0)
        {
            if (v65[1] != 0 && InterlockedDecrement(v65[1]) == 0)
            {
                ((void (*)(int))F3_VT(v65[1])[1])((int)(*(void **)((char *)v65[1] + 8)));
                LHFree((void *)v65[1]);
            }
            *v65   = 0;
            v65[1] = 0;
            LHFree((void *)v65);
        }
        dw[0xB4 / 4] = (DWORD)v64;

        if (g_byte_1DBD03E != 0)
            nullsub_29();
        LoadApplyMasteringProfile();
    }

    // Success: the frontend ran and the device / threads were started.
    result = 1;

epilogue:
    // Shared cleanup epilogue (identical on the success and cancel / failure
    // paths; only the return value differs).
    v93[0] = (DWORD)g_CDiskFileWin32Vtable;
    CDiskFileWin32Close((CDiskFileWin32 *)v93);
    ReleaseSharedSlot(&v96);
    v93[0] = (DWORD)g_CAFileVtable;
    ReleaseSharedSlot(&v88);
    DestroyOptionMaps(v108);   // 0x40E1F0: destroy the video-options maps
    return result;
}
