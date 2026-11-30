// Fable 3 Secure (F3Secu.exe) — application entry point.
//
// Start stub. Original image layout (x86 PE32, image base 0x00400000, GUI
// subsystem, 10 sections, entry 0x00A23880).
//
// The reconstruction grows module by module, mirroring the Fable 3 and
// Fable 3 Launcher projects: one folder per subsystem (framework/, engine/,
// save/) with a header + source, plus this entry file. See the README of
// those projects for the layout and the plan for future modules.
//
// The FableLauncher re-spawns F3Secu.exe (L"F3Secu.exe") as the SecuROM game
// stub that sits between the launcher and the real game.

#define _CRT_SECURE_NO_WARNINGS

#include <windows.h>
#include <stdlib.h>
#include <stdio.h>

#include "start_table.h"

// Implemented in security.cpp
extern void LogRuntimeHuffmanTable(void);
extern void sub_E708EC(void);

#pragma comment(lib, "kernel32.lib")

#ifdef F3SEC_WAIT_FOR_DEBUGGER
// ============================================================
//  WaitForDebuggerOrTimeout  -- debug-build-only convenience (NOT part of the
//  original). Compiled only when F3SEC_WAIT_FOR_DEBUGGER is defined: the
//  debug build (build_vs2008_debug.bat, output Debug\Win32) defines it, the
//  release build (build_vs2008.bat, output Release\Win32) does not, so this
//  pause is present in debug builds and entirely absent from release builds.
//
//  The reconstructed F3Secu.exe is a small GUI process that, when launched
//  through the FableLauncher -> F3Secu -> Fable3 chain, starts running (and
//  can exit) before a debugger has time to attach by name. To make attach-by-
//  name reliable, pause at the very start of the process and spin until a
//  debugger is attached (PEB->BeingDebugged set), so the process stays alive
//  and halted-in-user-code long enough to attach to.
//
//  Controlled by the F3SEC_WAIT_DEBUGGER_MS environment variable
//  (inherited through CreateProcess by the launch chain):
//      unset          -> 60000 (default: wait up to 60 s for a debugger)
//      F3SEC_WAIT_DEBUGGER_MS=0    -> no wait (run immediately)
//      F3SEC_WAIT_DEBUGGER_MS=-1   -> wait indefinitely until a debugger attaches
//      F3SEC_WAIT_DEBUGGER_MS=<n>  -> wait up to <n> ms
// ============================================================
static void WaitForDebuggerOrTimeout(void)
{
    long timeoutMs = 60000;   // default: wait up to 60 seconds
    const char *env = getenv("F3SEC_WAIT_DEBUGGER_MS");
    if (env != NULL && *env != '\0')
        timeoutMs = strtol(env, NULL, 10);

    const int indefinite = (timeoutMs < 0);
    if (timeoutMs == 0)       // explicitly disabled
        return;

    OutputDebugStringA("[F3Secu] Waiting for debugger to attach...\n");
    const DWORD start = GetTickCount();
    for (;;)
    {
        if (IsDebuggerPresent())
        {
            OutputDebugStringA("[F3Secu] Debugger attached; continuing.\n");
            break;
        }
        if (!indefinite && (long)(GetTickCount() - start) >= timeoutMs)
            break;          // timed out without a debugger -> proceed normally
        Sleep(50);
    }
}
#endif // F3SEC_WAIT_FOR_DEBUGGER

// ============================================================
//  StartEntryStub  (0xE23880 - 0xE23916)  -- "start" entry stub
//
//  This is the PE entry point of the original F3Secu.exe ("start" export,
//  Sitext section, PE entry RVA 0x0A23880 / VA 0xE23880). It is a SecuROM
//  anti-tamper entry: it computes a checksum-like target address and returns
//  to it by popping the computed address as the return address.
//
//  Behavior (from the disassembly, byte-verified):
//    1. pushf / pushf, sub esp, 0x14      (save flags, build a 0x14 frame)
//    2. acc = 0x18461883; ror acc by 0x18  ->  acc = 0x46188318
//    3. 977-iteration loop: acc += g_start_table[i]  (i = 0..976)
//    4. acc |= 1                          (force the low bit)
//    5. swap: [esp+0x10] <- flags2;  [esp+0x14] <- acc (low bit set)
//       (the original flags / eax / ebp are pushed to the fresh slots)
//    6. add esp, 0x10; popf                (restore entry flags)
//    7. branch on CF (entry flags):
//        CF=1 (fall through): acc += 0x0F3E22759 + 0x0D0000C2; ret 0
//        CF=0 (jae to 0xE238F7): acc += 0x0A3E224D7 + 0x5D0004C2; ret 4
//    8. jump to the computed address.
//
//  [NOT BYTE-IDENTICAL] The original stub is a heavily obfuscated SecuROM
//  entry point: it round-trips two pushf/popf pairs to save/restore the entry
//  flags, and the two conditional branches jump straight into the middle of
//  the 7-byte `add dword [esp], imm` instructions (ret 0 / ret 4), so it cannot
//  be reproduced byte-for-byte with a clean naked-asm body. It is also not
//  byte-identical in address terms because the original reads 977 dwords from
//  the hardcoded absolute address 0xE23850 (a high-VA .securom global), which
//  cannot be replicated byte-for-byte in this reconstructed layout. This
//  implementation performs the same computation (including the rotation and
//  the exact accumulator arithmetic) and the same ret-jump semantics.
// ===============================================================
static DWORD StartEntryStub(void)
{
    // 1. Initial accumulator: rotate 0x18461883 right by 0x18 (24 bits).
    DWORD acc = 0x18461883u;
    acc = (acc >> 24) | (acc << 8);   // ror 0x18  (0x46188318)

    // 2. Accumulate the 977 dwords (g_start_table, 0xE23850-0xE2EE90 in the
    //    original image).
    for (int i = 0; i < 977; ++i)
        acc += g_start_table[i];

    // 3. Force the low bit.
    acc |= 1u;

    // 4. The original (branch on CF of the entry flags):
    //      CF=1 (fall through): ret 0 ->
    //          target = acc + 0x0F3E22759 + 0x0D0000C2
    //      CF=0 (jae 0xE238F7): ret 4 ->
    //          target = acc + 0x0A3E224D7 + 0x5D0004C2
    //    Both targets are in the original Sitext section, which this
    //    reconstructed image does not contain yet; the high bit (CF) comes
    //    from the entry flags, which are not visible from user code. We
    //    compute both target candidates and let the caller (below) decide.
    DWORD cf1_target = acc + 0x0F3E22759u + 0x0D0000C2u;  // ret 0
    DWORD cf0_target = acc + 0x0A3E224D7u + 0x5D0004C2u;  // ret 4

    (void)cf1_target; (void)cf0_target;

    // 5. Debug logging: the computed targets (0xE23912 / 0xE23A90) are logged
    //    so the value is inspectable. The original returns by jumping there;
    //    the Sitext code at that address is not yet rebuilt, so this function
    //    returns normally instead of jumping.
    char buf[64];
    _snprintf(buf, sizeof(buf), "[F3Secu] StartEntryStub: acc=0x%08x cf1_target=0x%08x cf0_target=0x%08x",
              acc, cf1_target, cf0_target);
    OutputDebugStringA(buf);
    OutputDebugStringA("\n");
    return acc;
}

// ============================================================
//  WinMain  -- Fable 3 Secure entry point
// ============================================================
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance,
                   LPSTR lpCmdLine, int nShowCmd)
{
#ifdef F3SEC_WAIT_FOR_DEBUGGER
    // --- debug hook: pause until a debugger attaches (see above) ---
    WaitForDebuggerOrTimeout();
#endif

    (void)hInstance; (void)hPrevInstance; (void)lpCmdLine; (void)nShowCmd;

    // The reconstructed entry point runs the original "start" entry stub
    // computation (see StartEntryStub above).
    (void)StartEntryStub();

    // Diagnostic: exercise the runtime Huffman code table builder from
    // security.cpp with a synthetic bitstream and log the table structure.
    // This is a verification vehicle for the static table layout and the
    // build algorithm -- the actual runtime table is engine-built and not
    // available statically.
    LogRuntimeHuffmanTable();

    return 0;
}
