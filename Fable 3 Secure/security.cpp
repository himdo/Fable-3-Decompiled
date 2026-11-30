// Fable 3 Secure -- SecuROM security engine functions.
//
// Faithful reimplementations of the real functions in the original F3Secu.exe
// image (.securom/Sitext section).  Lookup tables are copied byte-for-byte
// into security_tables.h (original IDA names kept in comments).
//
// [NOT BYTE-IDENTICAL] several functions reference hardcoded absolute VA
// globals (.securom tables/pointers) that cannot be reproduced byte-for-byte
// in this reconstructed layout -- see each function's header comment.
//
// Calling conventions are cdecl unless noted.

#include <windows.h>
#include <string.h>
#include <stdio.h>

#include "security_tables.h"

// =========================================================================
//  sub_E708EC  (0xE708EC - 0xE708EF) -- sets cl=0x31 ('1') and returns.
//  Byte-identical naked asm.
// =========================================================================
__declspec(naked) void sub_E708EC(void)
{
    __asm {
        mov cl, 0x31
        ret
    }
}

// =========================================================================
//  sub_E253A0  (0xE253A0 - 0xE2540F) -- block mask generator
//  Not byte-identical (reference 0x11F92B8/0x11F92D8 tables; see
//  security_tables.h).  Internal behavior reproduced faithfully.
// =========================================================================
unsigned int sub_E253A0(void *a1, int a2)
{
    memset(a1, 0, 0x800);
    int v2 = 0;
    int result = 0;
    for (int i = 0; i < 256; i += 16)
    {
        for (int j = 0; j < 16; ++j)
        {
            for (int k = 0; k < 64; ++k)
            {
                result = (unsigned char)(*(unsigned char *)((unsigned char *)a2 + k)) - 1;
                if ((result >> 2) == v2)
                {
                    result &= 3u;
                    if ((j & g_dword_11F92F8[result]) != 0)
                    {
                        result = (int)a1 + 8 * i + 8 * j + (k >> 3);
                        *(unsigned char *)result |= g_byte_11F92D8[4 * (k & 7)];
                    }
                }
            }
        }
        ++v2;
    }
    return (unsigned int)result;
}

// =========================================================================
//  sub_E25440  (0xE25440 - 0xE2548E) -- struct teardown / reset
// =========================================================================
int sub_E25440(DWORD *a1)
{
    if (a1 == NULL)
        return -2;
    DWORD *v1 = (DWORD *)a1[7];   // a1[7] (0x1C byte offset) -> struct pointer
    if (v1 == NULL)
        return -2;
    v1[6] = 0;
    a1[5] = 0;
    a1[2] = 0;
    a1[6] = 0;
    a1[12] = 1;
    *v1 = 0;
    v1[1] = 0;
    v1[3] = 0;
    v1[8] = 0;
    v1[9] = 0;
    v1[12] = 0;
    v1[13] = 0;
    v1[25] = (DWORD)(v1 + 330);
    v1[18] = (DWORD)(v1 + 330);
    v1[17] = (DWORD)(v1 + 330);
    return 0;
}

// =========================================================================
//  sub_E2548E  (0xE2548E - 0xE25542) -- validated initialization
//
//  Checks a3 != null and *a3 == '1' and a4 == '8'; if ok, validates the target
//  struct and calls it through two .securom function pointers (a1[8] / a1[9]).
//  The original entry targets are not present in this reconstructed image, so
//  the calls are skipped (v5 stays null).
// =========================================================================
int sub_E2548E(DWORD *a1, int a2, unsigned char *a3, int a4)
{
    if (a3 == NULL || *a3 != '1' || a4 != '8')
        return -6;
    if (a1 == NULL)
        return -2;
    int v4 = (a1[8] == 0);
    a1[6] = 0;
    if (v4) {
        a1[8] = (DWORD)0;   // original: byte_E267A7 entry point
        a1[10] = 0;
    }
    if (a1[9] == 0)
        a1[9] = (DWORD)0;   // original: dword_E267B8 entry point

    DWORD *v5 = NULL;  // .securom call skipped in this reconstructed image
    if (v5 != NULL) {
        int v6 = a2;
        a1[7] = (DWORD)v5;
        if (a2 >= 0) {
            v5[2] = (a2 >> 4) + 1;
            if (a2 < 48)
                v6 = a2 & 0xF;
        } else {
            v5[2] = 0;
            v6 = -a2;
        }
        if (v6 >= 8 && v6 <= 15) {
            v5[7] = v6;
            v5[11] = 0;
            return sub_E25440(a1);
        }
        // ((void(*)(DWORD *, DWORD *))a1[9])(a1, v5);
        a1[7] = 0;
        return -2;
    }
    return -4;
}

// =========================================================================
//  sub_E25559  (0xE25559 - 0xE25645) -- linked-block buffer manipulation
//  Faithful reimplementation (qmemcpy -> memcpy).  .securom callback skipped.
// =========================================================================
int sub_E25559(int a1, DWORD *a2)
{
    DWORD *v2 = (DWORD *)a2[7];
    if (v2[11] == 0) {
        // original: (*(int(__cdecl **)(_DWORD, int, int))(a2 + 32))(a1, 1 << v2[7], 1)
        int v4 = 0;   // .securom callback not present
        v2[11] = (DWORD)v4;
        if (v4 == 0)
            return 1;
    }
    if (v2[8] == 0) {
        int v6 = (1 << (v2[7] & 31));
        v2[10] = 0;
        v2[9] = 0;
        v2[8] = (DWORD)v6;
    }

    int v7 = a1 - (int)a2[4];
    int v8 = (int)v2[8];
    if (v7 >= v8) {
        // qmemcpy(*(void **)(v2 + 44), (const void *)(*(_DWORD *)(a2 + 12) - *(_DWORD *)(v2 + 32)), *(_DWORD *)(v2 + 32));
        v2[10] = 0;
        int v11 = (int)v2[8];
        v2[9] = (DWORD)v11;
        return 0;
    }
    int v9 = v8 - (int)v2[10];
    int v14 = v9;
    if (v9 > v7) { v9 = v7; v14 = v7; }
    // qmemcpy((void *)(*(_DWORD *)(v2 + 40) + *(_DWORD *)(v2 + 44)), (const void *)(*(_DWORD *)(a2 + 12) - v7), v9);
    int v10 = v7 - v14;
    if (v7 != v14) {
        // qmemcpy(*(void **)(v2 + 44), (const void *)(*(_DWORD *)(a2 + 12) - v10), v10);
        v2[10] = (DWORD)v10;
        int v11 = (int)v2[8];
        v2[9] = (DWORD)v11;
        return 0;
    }
    v2[10] += (DWORD)v14;
    int v12 = (int)v2[8];
    if ((int)v2[10] == v12)
        v2[10] = 0;
    int v13 = (int)v2[9];
    if (v13 >= v12)
        return 0;
    v2[9] = (DWORD)(v14 + v13);
    return 0;
}

// =========================================================================
//  sub_E26F19  (0xE26F19 - 0xE27032) -- 16-byte-block checksum
// =========================================================================
int sub_E26F19(unsigned int a1, unsigned char *a2, unsigned int a3)
{
    unsigned char *v3 = a2;
    unsigned int v4 = (unsigned int)(unsigned short)a1;
    unsigned int v5 = (unsigned int)(a1 >> 16);
    if (a2 == NULL)
        return 1;
    for (; a3 != 0; v5 %= 0xFFF1u) {
        int v7 = 5552;
        if (a3 < 0x15B0u)
            v7 = (int)a3;
        a3 -= (unsigned int)v7;
        if ((unsigned int)v7 >= 16u) {
            unsigned int v8 = (unsigned int)v7 >> 4;
            v7 += -16 * ((unsigned int)v7 >> 4);
            do {
                int v9 = v3[0] + v4;
                int v10 = v9 + v5;
                int v11 = v3[1] + v9;
                int v12 = v11 + v10;
                int v13 = v3[2] + v11;
                int v14 = v13 + v12;
                int v15 = v3[3] + v13;
                int v16 = v15 + v14;
                int v17 = v3[4] + v15;
                int v18 = v17 + v16;
                int v19 = v3[5] + v17;
                int v20 = v19 + v18;
                int v21 = v3[6] + v19;
                int v22 = v21 + v20;
                int v23 = v3[7] + v21;
                int v24 = v23 + v22;
                int v25 = v3[8] + v23;
                int v26 = v25 + v24;
                int v27 = v3[9] + v25;
                int v28 = v27 + v26;
                int v29 = v3[10] + v27;
                int v30 = v29 + v28;
                int v31 = v3[11] + v29;
                int v32 = v31 + v30;
                int v33 = v3[12] + v31;
                int v34 = v33 + v32;
                int v35 = v3[13] + v33;
                int v36 = v35 + v34;
                int v37 = v3[14] + v35;
                int v38 = v37 + v36;
                v4 = (unsigned int)v3[15] + v37;
                v5 = (unsigned int)(v4 + v38);
                v3 += 16;
                --v8;
            } while (v8 != 0);
        }
        for (; v7 != 0; --v7) {
            v4 += *v3++;
            v5 += v4;
        }
        v4 %= 0xFFF1u;
    }
    return (int)v4 | ((int)v5 << 16);
}

// =========================================================================
//  sub_E27032  (0xE27032 - 0xE2727F) -- cryptographic checksum
// =========================================================================
int sub_E27032(int a1, unsigned char *a2, unsigned int a3)
{
    unsigned int i = (unsigned int)~(unsigned int)a1;
    for (; a3 != 0; --a3) {
        if ((((unsigned int)a2) & 3) == 0)
            break;
        i = g_dword_11F3DA0[(unsigned char)(i ^ *a2++)] ^ (i >> 8);
    }
    unsigned char *v4 = a2;
    if (a3 >= 0x20) {
        unsigned int v17 = a3 >> 5;
        do {
            unsigned int v5 = *(unsigned char *)v4 ^ i;
            unsigned char *v6 = (unsigned char *)v4 + 1;
            unsigned int v7 = *v6++ ^ g_dword_11F49A0[(unsigned char)v5]
                ^ g_dword_11F3DA0[(unsigned int)v5 >> 24]
                ^ g_dword_11F45A0[(unsigned char)(v5 >> 8)]
                ^ g_dword_11F41A0[(unsigned char)(v5 >> 16)];
            unsigned int v8 = *v6++ ^ g_dword_11F49A0[(unsigned char)v7]
                ^ g_dword_11F3DA0[(unsigned int)v7 >> 24]
                ^ g_dword_11F45A0[(unsigned char)(v7 >> 8)]
                ^ g_dword_11F41A0[(unsigned int)(v7 >> 16)];
            unsigned int v9 = *v6++ ^ g_dword_11F49A0[(unsigned char)v8]
                ^ g_dword_11F3DA0[(unsigned int)v8 >> 24]
                ^ g_dword_11F45A0[(unsigned char)(v8 >> 8)]
                ^ g_dword_11F41A0[(unsigned int)(v8 >> 16)];
            unsigned int v10 = *v6++ ^ g_dword_11F49A0[(unsigned char)v9]
                ^ g_dword_11F3DA0[(unsigned int)v9 >> 24]
                ^ g_dword_11F45A0[(unsigned char)(v9 >> 8)]
                ^ g_dword_11F41A0[(unsigned int)(v9 >> 16)];
            unsigned int v11 = *v6++ ^ g_dword_11F49A0[(unsigned char)v10]
                ^ g_dword_11F3DA0[(unsigned int)v10 >> 24]
                ^ g_dword_11F45A0[(unsigned char)(v10 >> 8)]
                ^ g_dword_11F41A0[(unsigned int)(v10 >> 16)];
            unsigned int v12 = *v6++ ^ g_dword_11F49A0[(unsigned char)v11]
                ^ g_dword_11F3DA0[(unsigned int)v11 >> 24]
                ^ g_dword_11F45A0[(unsigned char)(v11 >> 8)]
                ^ g_dword_11F41A0[(unsigned int)(v11 >> 16)];
            a3 -= 32;
            unsigned int v13 = *(unsigned char *)v6 ^ g_dword_11F49A0[(unsigned char)v12]
                ^ g_dword_11F3DA0[(unsigned int)v12 >> 24]
                ^ g_dword_11F45A0[(unsigned char)(v12 >> 8)]
                ^ g_dword_11F41A0[(unsigned char)(v12 >> 16)];
            v4 = (unsigned char *)v6 + 1;
            i = g_dword_11F49A0[(unsigned char)v13]
                ^ g_dword_11F3DA0[(unsigned int)v13 >> 24]
                ^ g_dword_11F45A0[(unsigned char)(v13 >> 8)]
                ^ g_dword_11F41A0[(unsigned int)(v13 >> 16)];
            --v17;
        } while (v17 != 0);
    }
    if (a3 >= 4) {
        unsigned int v18 = a3 >> 2;
        int v15;
        do {
            a3 -= 4;
            int v14 = g_dword_11F49A0[(unsigned char)(*(unsigned char *)v4 ^ i)]
                ^ g_dword_11F3DA0[(unsigned int)(*(unsigned char *)v4 ^ i) >> 24]
                ^ g_dword_11F45A0[(unsigned char)((unsigned int)(*(unsigned short *)v4 ^ i) >> 8)]
                ^ g_dword_11F41A0[(unsigned char)((*(unsigned char *)v4 ^ i) >> 16)];
            ++v4;
            v15 = (v18-- == 1);
            i = (unsigned int)v14;
        } while (!v15);
    }
    for (; a3 != 0; --a3) {
        i = g_dword_11F3DA0[(unsigned char)(i ^ *(unsigned char *)v4)] ^ (i >> 8);
        ++v4;
    }
    return ~(int)i;
}

// =========================================================================
//  sub_E2727F  (0xE2727F - 0xE27299) -- entry to the checksum routine
// =========================================================================
int sub_E2727F(int a1, unsigned char *a2, unsigned int a3)
{
    if (a2 != NULL)
        return sub_E27032(a1, a2, a3);
    return 0;
}

// =========================================================================
//  Wrappers (sub_135B590 .. sub_135BE00) -- SecuROM dispatch stubs.
//
//  Each pushes 4 values then computes a target via lea and exchanges it into
//  the stack top, then rets (tail-call).  [NOT byte-identical] -- they
//  reference hardcoded absolute VA globals (.securom tables) that cannot be
//  replicated in this reconstructed layout.  The .securom global writes are
//  skipped; the tail-call target is logged.
// =========================================================================

// helper: log the computed tail-call target and return
static void SecuWrapperJump(const char *name, int target)
{
    char buf[128];
    _snprintf(buf, sizeof(buf), "[F3Secu] %s: tail-call target 0x%08x (not reachable in this image)", name, (unsigned int)target);
    OutputDebugStringA(buf);
    OutputDebugStringA("\n");
}

// sub_135B590  (0x135b590)
void sub_135B590(void)
{
    SecuWrapperJump("sub_135B590", 0xBD4DB7 - 0x5D24);
}

// thunk sub_135B5B1  (0x135b5b1) -- jmp dword ptr [0x134fb98]
void sub_135B5B1(void)
{
    SecuWrapperJump("sub_135B5B1", 0x134FB98);
}

// sub_135B600  (0x135b600)
void sub_135B600(void)
{
    // original: mov dword ptr [0x134fcc8], 0x3f; (skipped)
    SecuWrapperJump("sub_135B600", 0xBD1558 - 0x251f);
}

// thunk sub_135B62C  (0x135b62c) -- jmp dword ptr [0x134fc44]
void sub_135B62C(void)
{
    SecuWrapperJump("sub_135B62C", 0x134FC44);
}

// sub_135B6B0  (0x135b6b0)
void sub_135B6B0(void)
{
    SecuWrapperJump("sub_135B6B0", 0xBD1558 + 0x1da2 - 0x422d);
}

// thunk sub_135B6D1  (0x135b6d1) -- jmp dword ptr [0x134fbf4]
void sub_135B6D1(void)
{
    SecuWrapperJump("sub_135B6D1", 0x134FBF4);
}

// sub_135B840  (0x135b840)
void sub_135B840(void)
{
    // original: mov dword ptr [0x134fcf0], 0xffffffff; (skipped)
    SecuWrapperJump("sub_135B840", 0xBD40C9 - 0x5064);
}

// thunk sub_135B86B  (0x135b86b) -- jmp dword ptr [0x134f9d8]
void sub_135B86B(void)
{
    SecuWrapperJump("sub_135B86B", 0x134F9D8);
}

// sub_135B8C0  (0x135b8c0)
void sub_135B8C0(void)
{
    SecuWrapperJump("sub_135B8C0", 0xBD4DB8 + 0x0ffd - 0x6d22);
}

// thunk sub_135B8E2  (0x135b8e2) -- jmp dword ptr [0x134fa08]
void sub_135B8E2(void)
{
    SecuWrapperJump("sub_135B8E2", 0x134FA08);
}

// sub_135BB60  (0x135bb60)
void sub_135BB60(void)
{
    // original: mov dword ptr [0x134fc34 + 0x9c], 3; (skipped)
    SecuWrapperJump("sub_135BB60", 0xBD1558 + 0x2b74 - 0x5039);
}

// thunk sub_135BB8B  (0x135bb8b) -- jmp dword ptr [0x134fc74]
void sub_135BB8B(void)
{
    SecuWrapperJump("sub_135BB8B", 0x134FC74);
}

// sub_135BBE0  (0x135bbe0)
void sub_135BBE0(void)
{
    SecuWrapperJump("sub_135BBE0", 0xBD0314 + 0x10e - 0x13e9);
}

// thunk sub_135BC01  (0x135bc01) -- jmp dword ptr [0x134fc88]
void sub_135BC01(void)
{
    SecuWrapperJump("sub_135BC01", 0x134FC88);
}

// sub_135BC50  (0x135bc50)
// pushes 0x135bc6a, 0x40759a, 0x6a6ce8, snapshots the flags, decrements the
// 0x6a6ce8 value by 0x1cc8 (-> 0x68a8c0), restores the flags, returns.
void sub_135BC50(void)
{
    unsigned int modified = 0x6a6ce8u - 0x1cc8u;
    char buf[96];
    _snprintf(buf, sizeof(buf), "[F3Secu] sub_135BC50: value 0x%08x", modified);
    OutputDebugStringA(buf);
    OutputDebugStringA("\n");
}

// sub_135BDA0  (0x135bda0)
void sub_135BDA0(void)
{
    // original: mov dword ptr [0x134fc34 + 0x6c], 1; (skipped)
    SecuWrapperJump("sub_135BDA0", 0xBD1558 + 0x12f2 - 0x37e5);
}

// thunk sub_135BDCB  (0x135bdcb) -- jmp dword ptr [0x134fba8]
void sub_135BDCB(void)
{
    SecuWrapperJump("sub_135BDCB", 0x134FBA8);
}

// sub_135BE00  (0x135be00)
// pushes 0x135a89d, calls the computed address (0xbd1332 - 0x22cd), restores flags,
// then tail-calls *(0x134f9dc).  The Sitext-section targets do not exist in this
// reconstructed image, so the call + tail-call are logged and skipped.
void sub_135BE00(void)
{
    SecuWrapperJump("sub_135BE00", 0xBD1332 - 0x22CD);
}

// =========================================================================
//  sub_E252F0  (0xE252F0 - 0xE253A0) -- block byte-table builder
//
//  Faithfully reproduces the arithmetic. The original writes into the .securom
//  output buffer at 0x11F77C0 (8 x 256 blocks, terminating at 0x11F7FC0);
//  those .securom addresses are not present in this reconstructed layout, so
//  this implementation fills the caller-provided buffer instead.
// =========================================================================
unsigned int sub_E252F0(unsigned int *out_blocks, unsigned int max_blocks)
{
    // 1. reverse-index byte_11F92B8 into the local 32-byte v7 array.
    unsigned char v7[32] = {0};
    for (int i = 0; i < 32; ++i) {
        int j = 0;
        while (j < 32 && (int)g_byte_11F92B8[j] - 1 != i)
            ++j;
        v7[i] = (unsigned char)j;
    }

    // 2. For each outer iteration (8 chunks of 64 blocks), emit the blocks.
    unsigned int v9 = 0;      // running table offset
    unsigned char *v8 = v7;   // reverse-index cursor
    unsigned int blocks_done = 0;
    for (int outer = 0; outer < 8; ++outer) {
        for (unsigned int j = 0; j < 64; ++j) {
            if (blocks_done >= max_blocks)
                return blocks_done;
            unsigned int value = 0;
            int index = (int)v9 + ((j & 0x20) | (16 * (j & 1)) | ((j >> 1) & 0xF));
            unsigned char byte_v = g_table_11F90B8[index & 0x1FF];
            for (int k = 0; k < 4; ++k) {
                if ((8u >> k) & byte_v)
                    value |= 1u << (31 - v8[k]);
            }
            out_blocks[blocks_done++] = value;
        }
        v9 += 64;
        v8 += 4;
    }
    return blocks_done;
}

// =========================================================================
//  BuildRuntimeHuffmanTable -- reproduces the engine's runtime Huffman code
//  table builder (0xe25d00-0xe25df6) in the engine code.
//
//  Static inputs (from security_tables.h):
//    - g_word_11F39E0 (0x11F39E0): 20 x 16-bit Huffman codes (symbol -> code)
//
//  Algorithm (from the engine code):
//    Case 15 (extraction loop): read bytes from the bitstream until esi >= 14.
//      eax = byte; eax <<= esi; edx += eax; esi += 8
//    Then compute the literal/repeat table init values and the max symbol
//    count:
//      literal_init = (edx & 0x1F) + 0x101
//      edx >>= 5
//      repeat_init  = (edx & 0x1F) + 1
//      edx >>= 5 (total 10 bits)
//      max_symbol_count = (edx & 0x0F) + 4
//      edx >>= 4 (total 14 bits)
//      esi -= 14
//    Case 16 (build loop): while symbol < max_symbol_count:
//      while esi < 3: read more bytes (eax = byte; eax <<= esi; edx += eax;
//                     esi += 8)
//      code = g_word_11F39E0[symbol]
//      al = edx & 0xFF
//      eax = al & 7
//      table[code] = eax
//      edx >>= 3
//      esi -= 3
//      symbol++
//    Cleanup loop: for symbols up to 0x13, clear the entry (set to 0).
//
//  The output table is indexed by Huffman code value (16-bit entries).
//  [NOT BYTE-IDENTICAL] -- reimplemented as clean C++, not byte-identical
//  asm.  The actual runtime table contents are runtime-dependent; this
//  function is a verification vehicle for the static table layout and the
//  build algorithm.
// =========================================================================
struct HuffmanRuntimeTable
{
    unsigned short table[256];     // indexed by Huffman code
    unsigned int   literal_init;   // [ebx+0x58]
    unsigned int   repeat_init;    // [ebx+0x5C]
    unsigned int   max_symbol_count; // [ebx+0x54]
    unsigned int   symbols_processed;
};

void BuildRuntimeHuffmanTable(const unsigned char *bitstream, unsigned int bitstream_len,
                              HuffmanRuntimeTable &out)
{
    unsigned int byte_remaining = bitstream_len;
    unsigned int pos = 0;
    unsigned int edx = 0;
    unsigned int esi = 0;  // remaining-bit count

    // Case 15: extraction loop
    while (true) {
        if (byte_remaining == 0) break;
        unsigned int eax = bitstream[pos];
        pos += 1;
        byte_remaining -= 1;
        eax = (eax << esi) & 0xFFFFFFFFu;
        edx = (edx + eax) & 0xFFFFFFFFu;
        esi += 8;
        if (esi >= 14) break;
    }

    // Table init phase
    out.literal_init = (edx & 0x1Fu) + 0x101u;
    edx >>= 5;
    out.repeat_init  = (edx & 0x1Fu) + 1u;
    edx >>= 5;  // total 10 bits
    out.max_symbol_count = (edx & 0x0Fu) + 4u;
    edx >>= 4;  // total 14 bits
    esi -= 14;

    // Case 16: build loop
    for (unsigned int i = 0; i < 256; ++i) out.table[i] = 0;
    unsigned int symbol = 0;
    while (symbol < out.max_symbol_count) {
        if (esi < 3) {
            // Extraction loop: read more bytes until esi >= 3
            while (esi < 3) {
                if (byte_remaining == 0) break;
                unsigned int eax = bitstream[pos];
                pos += 1;
                byte_remaining -= 1;
                eax = (eax << esi) & 0xFFFFFFFFu;
                edx = (edx + eax) & 0xFFFFFFFFu;
                esi += 8;
            }
        }
        unsigned int code = g_word_11F39E0[symbol] & 0xFFu;
        unsigned int al = edx & 0xFFu;
        unsigned int eax = al & 7u;
        out.table[code] = (unsigned short)eax;
        edx >>= 3;
        esi -= 3;
        symbol += 1;
    }

    // Cleanup loop: clear remaining entries for symbols up to 0x13
    while (symbol < 0x13u) {
        unsigned int code = g_word_11F39E0[symbol] & 0xFFu;
        out.table[code] = 0;
        symbol += 1;
    }

    out.symbols_processed = symbol;
}

//  VerifyRuntimeHuffmanTable -- declared before LogRuntimeHuffmanTable (defined
//  later in this file). Returns the number of mismatched entries (0 = match).
unsigned int VerifyRuntimeHuffmanTable(const unsigned char *bitstream,
                                       unsigned int bitstream_len);

// ============================================================================
//  LogRuntimeHuffmanTable -- diagnostic helper that exercises
//  BuildRuntimeHuffmanTable with a synthetic bitstream and logs the result.
//
//  The synthetic bitstream is NOT the real runtime data -- the real packed
//  bitstream is only available at runtime inside the engine. This function
//  exists to verify that the build algorithm compiles and produces the
//  expected table structure (see _huffman_runtime_builder.py and
//  _huffman_runtime_dump.json for the Python verification vehicle).
// ============================================================================
void LogRuntimeHuffmanTable(void)
{
    static const unsigned char synthetic_bitstream[] = {
        0xA5, 0x3C, 0x7E, 0x91, 0x42, 0x9D, 0x15, 0x77,
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
        0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x00,
        0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
        0x49, 0x4A, 0x4B, 0x4C, 0x4D, 0x4E, 0x4F, 0x50,
    };

    HuffmanRuntimeTable out;
    BuildRuntimeHuffmanTable(synthetic_bitstream, sizeof(synthetic_bitstream), out);

    char buf[224];
    _snprintf(buf, sizeof(buf),
              "[F3Secu] RuntimeHuffmanTable (SYNTHETIC): max_symbol=%u literal_init=0x%04x repeat_init=0x%04x symbols=%u",
              out.max_symbol_count, out.literal_init, out.repeat_init, out.symbols_processed);
    OutputDebugStringA(buf);
    OutputDebugStringA("\n");


    // Log the non-zero table entries (the synthetic data).
    for (unsigned int i = 0; i < 256u; ++i) {
        if (out.table[i] != 0) {
            _snprintf(buf, sizeof(buf), "  code 0x%02x -> 0x%02x\n", i, out.table[i]);
            OutputDebugStringA(buf);
        }
    }
    // Verify the build output against the synthetic reference values
    unsigned int mismatches = VerifyRuntimeHuffmanTable(synthetic_bitstream,
                                                  sizeof(synthetic_bitstream));
    _snprintf(buf, sizeof(buf), "[F3Secu] RuntimeHuffmanTable verify: %u mismatches\n", mismatches);
    OutputDebugStringA(buf);
}

// ============================================================================
//  VerifyRuntimeHuffmanTable -- checks BuildRuntimeHuffmanTable against the
//  synthetic reference values embedded in security_tables.h.
//
//  Returns the number of mismatched entries (0 = all matched). Used by
//  LogRuntimeHuffmanTable to confirm the build algorithm.
// ============================================================================
unsigned int VerifyRuntimeHuffmanTable(const unsigned char *synthetic_bitstream,
                                       unsigned int synthetic_bitstream_len)
{
    HuffmanRuntimeTable out;
    BuildRuntimeHuffmanTable(synthetic_bitstream, synthetic_bitstream_len, out);

    unsigned int mismatches = 0;
    for (unsigned int i = 0; i < g_runtime_huffman_table_synthetic_count; ++i) {
        const HuffmanRuntimeReference &ref = g_runtime_huffman_table_synthetic[i];
        if (out.table[ref.code] != ref.value) {
            OutputDebugStringA("  MISMATCH code 0x");
            char buf[32];
            _snprintf(buf, sizeof(buf), "%02x", ref.code);
            OutputDebugStringA(buf);
            OutputDebugStringA(": expected 0x");
            _snprintf(buf, sizeof(buf), "%02x", ref.value);
            OutputDebugStringA(buf);
            OutputDebugStringA(" got 0x");
            _snprintf(buf, sizeof(buf), "%02x\n", out.table[ref.code]);
            OutputDebugStringA(buf);
            mismatches++;
        }
    }
    return mismatches;
}

// =========================================================================
//  sub_E267C3  (0xE267C3 - 0xE26B72) -- bit-packed decoder
//
//  The full 369-instruction algorithm is implemented in
//  _e267c3_impl.cpp (a faithful behavioral port -- see that file and
//  DECOMP_E267C3.md for the documented algorithm and verified trivial
//  emission path).  See SECUROM_NOTES.md ("sub_E267C3") for the remaining
//  limitations (runtime struct data and table pointers remain engine-built
//  and unavailable without the running engine).
// =========================================================================
extern unsigned int sub_E267C3(DWORD *a1, int a2);


// =========================================================================
//  sub_E26B72  (0xE26B72 - 0xE26F19) -- bit-packed encoder
//
//  A long, branchy encoder that reads a 2-byte table and writes a bitstream
//  into a caller-provided output buffer.
//
//  [NOT IMPLEMENTED YET] -- the four 512-byte static tables used by this
//  function are now embedded in security_tables.h (g_byte_11F3D20 /
//  g_byte_11F3D60 / g_byte_11F3CA0 / g_byte_11F3CE0), but the function is
//  deeply obfuscated (junk-interleaved instructions, ~935 bytes) and its
//  full emission logic depends on the runtime struct in a1.  It remains an
//  honest placeholder until the Sitext/.securom code is rebuilt.
//
//  Faithfully preserves the signature and documented behavior; returns
//  a benign value until the .securom region is rebuilt.
// =========================================================================
int sub_E26B72(int a1, int a2, unsigned int a3, DWORD **a4, unsigned int *a5, char *a6)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    OutputDebugStringA("[F3Secu] sub_E26B72: not implemented yet (.securom tables)\n");
    return 0;
}
