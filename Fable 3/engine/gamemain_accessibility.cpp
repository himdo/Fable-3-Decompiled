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


DWORD g_dword_1D9E194 = 8;

// 0x1D9E19C: the SPI_GETKEYBOARDDelay snapshot (the 24-byte value block
// passed to SystemParametersInfoA; the .data initial value is 0x18). The
// binary treats all 24 bytes as the block (byte 4 == dword_1D9E1A0 is the
// loaded/saved keyboard-delay value, with the keyboard-delay bytes 4-7
// masked bit 0/1 by ApplyDisplaySettings).
BYTE  g_byte_1D9E19C[24] = {
    0x18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};


// 0x1D9E190 / 0x1D9E198 / 0x1D9E1A0 (byte_1D9E19C+4): the shared slots
// (F3SharedBuffer*) of the three accessibility-setting values loaded by
// InitAccessibilitySettings (.bss, start null).
// DWORD, not F3SharedBuffer*: the binary treats these as 32-bit values
// (the low bit of each is tested by ApplyDisplaySettings; byte_1D9E19C+4 ==
// dword_1D9E1A0 is the loaded keyboard-delay value).
DWORD g_dword_1D9E190 = 0;

DWORD g_dword_1D9E198 = 0;

DWORD g_dword_1D9E1A0 = 0;


// 0x20FC8D8: the accessibility-settings section name slot (F3SharedBuffer*);
// .bss, so empty = the "" (root) section. 0x20FC8DC / 0x20FC8E0 / 0x20FC8E4:
// the name slots of the three accessibility-setting elements (.bss, empty =
// the "" default).
F3SharedBuffer *g_dword_20FC8D8 = 0;

F3SharedBuffer *g_dword_20FC8DC = 0;

F3SharedBuffer *g_dword_20FC8E0 = 0;

F3SharedBuffer *g_dword_20FC8E4 = 0;


// ============================================================
//  ReadXmlNamedValue  (0x18F6600 - 0x18F6641)  -- sub_18F6600
//  [NOT byte-identical] refs the high-VA empty-string global Str1
//  (0x01BD44D7); the virtual dispatch itself is preserved through the
//  stream's vtable pointer.
//
//  DWORD ReadXmlNamedValue(F3SharedBuffer **nameSlot, F3XmlStream *stream,
//                          DWORD *out)
//
//  Enter the named section of the stream and read its value: the name is the
//  C string held by nameSlot (the empty string when the slot is null). When
//  the stream enters it (vtable[1] = FindXmlSection), the current element's
//  value is read into *out (vtable[8] = sub_17DBE60) and the result is the
//  advance to the next sibling (vtable[3] = XmlAdvance); 0 when the named
//  section is not found. The settings readers/writers (InitAccessibilitySettings
//  / ApplyDisplaySettings and the save-file loaders) use this to pull one
//  int64 value out of the current XML element.
// ============================================================
DWORD ReadXmlNamedValue(F3SharedBuffer **nameSlot, F3XmlStream *stream,
                  DWORD *out)
{
    const char *name = (nameSlot != 0 && *nameSlot != 0) ? (*nameSlot)->data : "";
    void **vt = (void **)stream->vtable;
    if (((char (*)(F3XmlStream *, const char *))vt[1])(stream, name) != 0)
    {
        ((void (*)(F3XmlStream *, DWORD *))vt[8])(stream, out);
        return (DWORD)((int(__thiscall *)(F3XmlStream *))vt[3])(stream);
    }
    return 0;
}


// ============================================================
//  InitAccessibilitySettings  (0x18F72B0 - 0x18F7455)
//  [NOT byte-identical] placement-dependent (relative calls to
//  RefSharedSlot / AppendSharedSlot / SharedFileExists / SharedBufferFree /
//  CXMLReadStreamCtor / OpenXmlFile / FindXmlSection / ReadXmlNamedValue /
//  XmlAdvance / SaveSettingsBeforeExit / CXMLReadStreamDtor and the
//  SystemParametersInfoA / InterlockedDecrement IAT slots) plus the high-VA
//  globals below, the settings-directory slot g_dword_1DBE2F0, g_Addend and
//  the "AccessibilitySettings.xml" literal.
//
//  LONG InitAccessibilitySettings(void)
//
//  The accessibility-settings start-up load. First the current values of the
//  three system parameters are snapshotted (SPI_GETHIDCONFIRM 0x3A and
//  SPI_GETKEYBOARDSPEED 0x34 into g_dword_1D9E18C / g_dword_1D9E194,
//  SPI_GETKEYBOARDDelay 0x32 into g_byte_1D9E19C) for the later restore in
//  SaveSettingsBeforeExit. Then, when "AccessibilitySettings.xml" exists in
//  the settings directory (a ref of the g_dword_1DBE2F0 slot + the filename,
//  checked with SharedFileExists), a CXMLReadStream is opened on it and, when
//  the section named by g_dword_20FC8D8 (empty by default = the root) is
//  found, each of the three named values (g_dword_20FC8DC / g_dword_20FC8E0 /
//  g_dword_20FC8E4, empty by default) is loaded (ReadXmlNamedValue) into the
//  g_dword_1D9E190 / g_dword_1D9E198 / g_dword_1D9E1A0 slots and the stream
//  advances past it. SaveSettingsBeforeExit then runs, the stream is
//  destroyed, and 0 is returned. When the file does not exist the
//  InterlockedDecrement counter value is returned as-is (the defaults stand).
//  Caller: CWorkerWin32_RunGame (worker.cpp).
// ============================================================
LONG InitAccessibilitySettings(void)
{
    SystemParametersInfoA(0x3A, 8, (PVOID)&g_dword_1D9E18C, 0);   // SPI_GETHIDCONFIRM
    SystemParametersInfoA(0x34, 8, (PVOID)&g_dword_1D9E194, 0);   // SPI_GETKEYBOARDSPEED
    SystemParametersInfoA(0x32, 0x18, (PVOID)g_byte_1D9E19C, 0);  // SPI_GETKEYBOARDDelay

    F3SharedBuffer *path = 0;
    RefSharedSlot(&path, &g_dword_1DBE2F0);
    AppendSharedSlot(&path, "AccessibilitySettings.xml");
    char exists = SharedFileExists(&path);
    if (path != 0)
    {
        if (InterlockedDecrement(&path->refcount) <= 0)
            SharedBufferFree(path);
        path = 0;
    }
    long result = InterlockedDecrement(&g_Addend);

    if (exists != 0)
    {
        F3XmlStream stream;
        CXMLReadStreamCtor(&stream);

        F3SharedBuffer *path2 = 0;
        RefSharedSlot(&path2, &g_dword_1DBE2F0);
        AppendSharedSlot(&path2, "AccessibilitySettings.xml");
        const char *fileName = (path2 != 0) ? path2->data : "";
        char opened = OpenXmlFile(&stream, fileName);
        if (path2 != 0)
        {
            if (InterlockedDecrement(&path2->refcount) <= 0)
                SharedBufferFree(path2);
            path2 = 0;
        }
        InterlockedDecrement(&g_Addend);

        if (opened != 0)
        {
            const char *rootName = (g_dword_20FC8D8 != 0) ? g_dword_20FC8D8->data : "";
            if (FindXmlSection(&stream, rootName) != 0)
            {
                DWORD value = 0;
                ReadXmlNamedValue(&g_dword_20FC8DC, &stream, &value);
                g_dword_1D9E190 = value;
                ReadXmlNamedValue(&g_dword_20FC8E0, &stream, &value);
                g_dword_1D9E198 = value;
                ReadXmlNamedValue(&g_dword_20FC8E4, &stream, &value);
                g_dword_1D9E1A0 = value;
                ((int(__thiscall *)(F3XmlStream *))XmlAdvance)(&stream);
            }
        }

        SaveSettingsBeforeExit();
        CXMLReadStreamDtor(&stream);
        return 0;
    }
    return (LONG)result;
}


// ============================================================
//  Path-directory utilities (the sub_18ABxxx / sub_18B07xx / sub_18B1xxx
//  cluster, plus the resolver's CWD-global helpers). The engine keeps the
//  process CWD in the global wide block g_cwdBlock (0x02122DE4) and its text
//  is converted to ANSI fresh each time (no trailing backslash unless the
//  resolver appends one). All functions below are [NOT byte-identical]:
//  placement-dependent (relative calls to the cluster above and the CRT /
//  KERNEL32 IAT slots) and/or they ref the high-VA globals g_Addend,
//  g_dword_2075C4C, g_cwdBlock and Str1 (the empty string, 0x01BD44D7).
// ============================================================

// ============================================================
//  ExtractPathComponent  (0x18ABC00 - 0x18ABC63)  -- one path component
//  [NOT byte-identical] (kept as a plain C++ loop; the original is a tight
//  byte-scan with no calls, but it is only reachable through the cluster
//  below, which is placement-dependent regardless).
//
//  char ExtractPathComponent(const char *path, int index, char *dest)
//
//  Copy the index-th (0-based) backslash-delimited component of path into
//  dest (the destination is large enough for the component; 260 in the one
//  caller). Leading backslash runs are skipped; runs of backslashes count as
//  a single separator. Returns 1 when a non-empty component was written,
//  0 when the path ends before the requested component (dest is then "").
// ============================================================
extern char ExtractPathComponent(const char *path, int index, char *dest)
{
    const char *p = path;
    int depth = 0;

    while (*p == '\\')
        p++;

    if (index > 0)
    {
        for (;;)
        {
            char c = *p;
            if (c == 0)
            {
                dest[0] = 0;
                return 0;
            }
            if (c == '\\')
            {
                do { p++; } while (*p == '\\');
                if (++depth == index)
                    break;
            }
            else
                p++;
        }
    }

    int n = 0;
    for (;;)
    {
        char c = *p;
        if (c == 0 || c == '\\')
            break;
        dest[n++] = c;
        p++;
    }
    dest[n] = 0;
    return (n > 0) ? 1 : 0;
}
