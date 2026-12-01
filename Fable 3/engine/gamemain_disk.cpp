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


void AppendSharedSlot(F3SharedBuffer **slot, const char *src);   // sub_1A01880

extern F3SharedBuffer **ResolvePathSlot(F3SharedBuffer **a1, F3SharedBuffer **a2);

extern int SplitPathIntoSlots(F3SharedBuffer **path, F3SharedBuffer **driveOut,
                              F3SharedBuffer **dirOut, F3SharedBuffer **fileOut,
                              F3SharedBuffer **extOut);

int EnsureParentDirectory(F3SharedBuffer **pathSlot);


// sub_1A01270 (0x1A01270 - 0x1A012B7): copy-assign one shared slot onto
//  another with refcounting. this / a2 are both slot addresses (the address
//  of an F3SharedBuffer * field). Releases the old block this held
//  (SharedBufferFree at zero refcount, then null), copies the source block
//  pointer in, and increments the new block's refcount. A self-assign is a
//  no-op. [NOT byte-identical] placement-independent but refs the Interlocked
//  IAT slots and SharedBufferFree.
F3SharedBuffer **CopySharedSlot(F3SharedBuffer **thisSlot, F3SharedBuffer **srcSlot)
{
    F3SharedBuffer *old = *thisSlot;
    F3SharedBuffer *src = (srcSlot != 0) ? *srcSlot : 0;
    if (thisSlot == srcSlot || old == src)
        return thisSlot;
    if (old != 0)
    {
        if (InterlockedDecrement(&old->refcount) <= 0 && *thisSlot != 0)
            SharedBufferFree(*thisSlot);
        *thisSlot = 0;
    }
    if (src != 0)
    {
        *thisSlot = src;
        InterlockedIncrement(&src->refcount);
    }
    return thisSlot;
}


// sub_1A01940 (0x1A01940 - 0x1A019A1): append (or copy) one slot's C string
//  onto another. When thisSlot already holds a block, DetachSharedSlot makes
//  a private copy and AppendSharedSlot appends the source C string. When
//  thisSlot is empty, the source block is copied (with a refcount bump) and
//  the source is left untouched. [NOT byte-identical] (placement-dependent
//  relative calls to DetachSharedSlot / AppendSharedSlot + the Interlocked IAT).
static F3SharedBuffer **AppendStringSlot(F3SharedBuffer **thisSlot, F3SharedBuffer **srcSlot)
{
    if (*thisSlot != 0)
    {
        DetachSharedSlot(thisSlot);
        const char *src = (srcSlot != 0 && *srcSlot != 0) ? (*srcSlot)->data : "";
        AppendSharedSlot(thisSlot, src);
        return thisSlot;
    }
    F3SharedBuffer *src = (srcSlot != 0) ? *srcSlot : 0;
    if (src != 0 && thisSlot != srcSlot)
    {
        *thisSlot = src;
        InterlockedIncrement(&src->refcount);
    }
    return thisSlot;
}


// sub_18AFC00 (0x18AFC00 - 0x18AFC8E): resolve + split the path (the
//  "normalize" step). Gated by g_byte_2075F4E (skips entirely when 0). When
//  active: bump g_Addend, resolve the path through the resolver (sub_18AF9D0,
//  encapsulated in ResolvePathSlot), split the resolved path into its
//  components (SplitPathIntoSlots, the drive extracted into a local), then
//  release both the resolved and drive blocks (SharedBufferFree at zero
//  refcount) and drop g_Addend twice. The source slot is left unchanged. The
//  net g_Addend traffic nets to zero (the resolver / splitter own their own
//  increments). [NOT byte-identical] (placement-dependent relative calls to
//  ResolvePathSlot / SplitPathIntoSlots + the Interlocked IAT).
static void NormalizePathSlot(F3SharedBuffer **pathSlot)
{
    if (g_byte_2075F4E == 0)
        return;
    InterlockedIncrement(&g_Addend);
    F3SharedBuffer *resolved = 0;
    InterlockedIncrement(&g_Addend);
    ResolvePathSlot(&resolved, pathSlot);   // sub_18AF9D0
    F3SharedBuffer *drive = 0;
    InterlockedIncrement(&g_Addend);
    SplitPathIntoSlots(&resolved, &drive, 0, 0, 0);   // sub_18ABFA0
    if (resolved != 0)
    {
        if (InterlockedDecrement(&resolved->refcount) <= 0 && resolved != 0)
            SharedBufferFree(resolved);
    }
    InterlockedDecrement(&g_Addend);
    if (drive != 0)
    {
        if (InterlockedDecrement(&drive->refcount) <= 0 && drive != 0)
            SharedBufferFree(drive);
    }
    InterlockedDecrement(&g_Addend);
}


// CDiskFileWin32Open  (0x18C5150 - 0x18C53FA)  -- LHFile::CDiskFileWin32::Open
//
//  long CDiskFileWin32Open(CDiskFileWin32 *obj, F3SharedBuffer **name, int mode, int flags)
//
//  Open a file. `name` is a shared slot holding the filename block (the C
//  string is at (*name)->data). The mode selects the CreateFileA access /
//  share / disposition:
//    1 = read  (OPEN_EXISTING, share read, GENERIC_READ only)
//    2 = write (OPEN_EXISTING, share read, after path-normalize)
//    3 = create(CREATE_ALWAYS, no share, after path-normalize)
//    4 = open-or-create (OPEN_ALWAYS, no share, after path-normalize +
//       EnsureParentDirectory).
//  Modes 2-4 use the desired access 0xC0000000 (GENERIC_READ|GENERIC_WRITE);
//  mode 1 uses 0x80000000 (GENERIC_READ) only; an invalid mode uses 0 (and
//  fails in CreateFileA). `flags` selects dwFlagsAndAttributes:
//  FILE_FLAG_WRITE_THROUGH (0x8000000) when the caller set bit 1, else 0.
//  On success the HANDLE / size / position / is-open flag are filled in.
//  On failure (a null or empty filename, or CreateFileA failing) an error
//  string is built in temp slots, the slots are released, and the new
//  g_Addend value is returned. The object's fileName field (+0x18) is set
//  up front (CopySharedSlot) and the HANDLE field is cleared before the
//  CreateFileA attempt. [NOT byte-identical] (placement-dependent relative
//  calls to the whole string / path cluster + the KERNEL32 IAT slots, the
//  thiscall+retn-0Ch hybrid convention, plus the high-VA globals g_Addend
//  and Str1 (0x1BD44D7, the empty string)).
extern long CDiskFileWin32Open(CDiskFileWin32 *obj, F3SharedBuffer **name, int mode, int flags)
{
    // 1. Copy the filename into the object's fileName field (sub_1A01270).
    CopySharedSlot((F3SharedBuffer **)&obj->fileName, name);

    // 2. Clear the HANDLE up front (the original zeroes [this+10h] here).
    obj->handle = 0;

    // 3. Resolve the path (sub_18AFB90 = ResolvePathSlot).
    ResolvePathSlot(name, name);

    // 4. Check the filename is non-null and non-empty.
    if (name == 0 || *name == 0 || (*name)->length <= 0)
        goto BadFilename;

    // 5. Mode switch.
    DWORD shareMode = 0, creationDisposition = 0, desiredAccess = 0;
    switch (mode)
    {
        case 1:
            shareMode = 1;                       // FILE_SHARE_READ
            desiredAccess = 0x80000000;          // GENERIC_READ
            creationDisposition = OPEN_EXISTING; // 3
            obj->mode = mode;
            break;
        case 2:
            NormalizePathSlot(name);             // sub_18AFC00
            shareMode = 1;                       // FILE_SHARE_READ
            desiredAccess = 0xC0000000;          // GENERIC_READ | GENERIC_WRITE
            creationDisposition = OPEN_EXISTING; // 3
            obj->mode = mode;
            break;
        case 3:
            NormalizePathSlot(name);             // sub_18AFC00
            shareMode = 0;
            desiredAccess = 0xC0000000;
            creationDisposition = CREATE_ALWAYS; // 4
            obj->mode = 2;
            break;
        case 4:
            NormalizePathSlot(name);             // sub_18AFC00
            EnsureParentDirectory(name);         // sub_18B1360
            shareMode = 0;
            desiredAccess = 0xC0000000;
            creationDisposition = OPEN_ALWAYS;   // 2
            obj->mode = 2;
            break;
        default:
            break;
    }

    // 6. CreateFileA.
    SetLastError(0x10000001);                    // the original's sentinel
    const char *fileName = (name != 0 && *name != 0) ? (*name)->data : ""; // Str1 (0x1BD44D7)
    HANDLE hFile = CreateFileA(fileName, desiredAccess, shareMode, 0,
                               creationDisposition,
                               (flags & 2) ? 0x8000000 : 0,   // FILE_FLAG_WRITE_THROUGH
                               0);
    DWORD lastErr = GetLastError();

    if (hFile == INVALID_HANDLE_VALUE || (lastErr & 0x10000000))
        goto Error;

    // 7. Success: fill in the object.
    obj->size     = GetFileSize(hFile, 0);
    SetFilePointer(hFile, 0, 0, FILE_BEGIN);
    obj->handle   = hFile;
    obj->position = 0;
    obj->openFlag = 1;
    SetFilePointer(hFile, 0, 0, FILE_END);
    return ReleaseSharedSlot(name);

BadFilename:
    {
        F3SharedBuffer *msg = 0;
        SetSharedSlot(&msg, "Bad filename ", -1);
        AppendStringSlot(&msg, name);            // msg += name
        ReleaseSharedSlot(&msg);
        return ReleaseSharedSlot(name);
    }

Error:
    {
        F3SharedBuffer *msg = 0;
        char numBuf[32];
        _snprintf(numBuf, sizeof(numBuf), "%d", (int)lastErr);
        SetSharedSlot(&msg, "Cannot open file '", -1);
        AppendStringSlot(&msg, name);            // msg += name
        AppendSharedSlot(&msg, "' (Error ");
        AppendSharedSlot(&msg, numBuf);
        AppendSharedSlot(&msg, ")");
        ReleaseSharedSlot(name);
        return ReleaseSharedSlot(&msg);
    }
}


// CDiskFileWin32Close  (0x18C4840 - 0x18C4873)  -- LHFile::CDiskFileWin32::Close
//
//  BOOL CDiskFileWin32Close(CDiskFileWin32 *obj)
//
//  Close the disk file. When the is-open flag (+0x14) is set, rewind the file
//  pointer to the start (SetFilePointer, BEGIN), flush the buffers
//  (FlushFileBuffers), and close the HANDLE (CloseHandle). The is-open flag is
//  always cleared. The CloseHandle result is returned (when not already open,
//  eax holds its pre-call value, modelled here as TRUE). [NOT byte-identical]
//  (refs the SetFilePointer / FlushFileBuffers / CloseHandle KERNEL32 IAT
//  slots).
extern BOOL CDiskFileWin32Close(CDiskFileWin32 *obj)
{
    BOOL result = TRUE;
    if (obj->openFlag != 0)
    {
        SetFilePointer(obj->handle, 0, 0, FILE_BEGIN);
        FlushFileBuffers(obj->handle);
        result = CloseHandle(obj->handle);
    }
    obj->openFlag = 0;
    return result;
}


// ============================================================
//  GetDefaultResolution  (0x61A000 - 0x61A100)
// ============================================================
//
//  Picks the default video resolution to run at based on the desktop's
//  aspect ratio. It computes desktopX / desktopY (SM_CXSCREEN / SM_CYSCREEN
//  via GetSystemMetrics), finds the closest candidate aspect ratio, and
//  writes the matching { width, height } pair to *out, returning out.
//
//  Candidate aspect ratio -> resolution pairs (the aspect values are the
//  rdata floats, kept at their original IDA names / addresses):
//      dword_1BF95A4  1.7777778f  (16:9)  ->  1280 x 720
//      dword_1AE9B04  1.3333334f  ( 4:3)  ->  1152 x 864
//      dword_1AE9B00  1.6f        (16:10) ->  1280 x 800
//  (dword_1AE9AF0 = -1.0f is the fabs sign mask the original ANDs with).
//
//  The closest-candidate scan keeps the first index on ties (a candidate
//  only wins on a strictly smaller |aspect - candidate| difference). The
//  first call-site is RunFrontEnd (0x61CC1D), which seeds the frontend
//  resolution globals (dword_1C88DE4 / dword_1C88DE8) and, when the saved
//  settings record is uncalibrated, the saved resolution words too.
//
//  [NOT byte-identical] -- refs the __imp_GetSystemMetrics IAT slot and the
//  high-VA rdata floats above at their original addresses.
extern const float dword_1BF95A4 = 1.7777778f;   // 0x1BF95A4: 16:9
