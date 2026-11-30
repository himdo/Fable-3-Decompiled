// Test harness for sub_E267C3 — verifies the C++ port produces the same
// output as the verified interpreter (_e267c3_interp.py).
//
// Synthetic test context (matches _e267c3_interp.py exactly):
//   bitstream  = [0x88, 0x44, 0x22, 0x11, 0x77, 0x55, 0x33, 0x99]
//   dest_size  = 32
//   remaining_bits = 0x30 (48)
//   lit_shift  = 4
//   rpt_shift  = 4
//   var_24 = 2
//   var_40 = 4
//   var_18 = 1
//   var_28 = 2
//   accumulator = 0xABCD
//   table entry = 0x0420040:
//     byte 0 (symbol)   = 0x00 (trivial path)
//     byte 1 (bit-count) = 0x04
//     byte 2 (content)   = 0x42
//     byte 3 (unused)    = 0x00

#include <windows.h>
#include <stdio.h>
#include <string.h>

extern "C" {
    unsigned int sub_E267C3(DWORD *a1, int a2);
}

int main()
{
    // buffers (must persist for the full call)
    static unsigned char bitstream[8] = { 0x88, 0x44, 0x22, 0x11, 0x77, 0x55, 0x33, 0x99 };
    static unsigned char dest[64];
    static DWORD context[21];
    static DWORD table1[1024];
    static DWORD table2[1024];

    memset(dest, 0, sizeof(dest));
    memset(context, 0, sizeof(context));
    memset(table1, 0, sizeof(table1));
    memset(table2, 0, sizeof(table2));

    // table entry: 0x0420040 (matches interpreter)
    DWORD entry = 0x00 | (4 << 8) | (0x42 << 16);
    for (int i = 0; i < 1024; i++) {
        table1[i] = entry;
        table2[i] = entry;
    }

    // context struct fields (matches _e267c3_interp.py)
    context[8]  = 2;          // var_24  ([esi+0x20])
    context[9]  = 4;          // var_40  ([esi+0x24])
    context[10] = 1;          // var_18  ([esi+0x28])
    context[11] = 2;          // var_28  ([esi+0x2c])
    context[12] = 0xABCD;     // accumulator ([esi+0x30])
    context[13] = 0x30;       // remaining_bits ([esi+0x34])
    context[17] = (DWORD)(DWORD)((BYTE*)table1);  // literal table ptr ([esi+0x44])
    context[18] = (DWORD)(DWORD)((BYTE*)table2);  // repeat table ptr ([esi+0x48])
    context[19] = 4;          // lit_shift ([esi+0x4c])
    context[20] = 4;          // rpt_shift ([esi+0x50])

    // a1 struct
    DWORD a1[8];
    a1[0] = (DWORD)(DWORD)((BYTE*)bitstream);
    a1[1] = 8 + 5;       // source length == length + 5
    a1[2] = 0;
    a1[3] = (DWORD)(DWORD)((BYTE*)dest);
    a1[4] = 32 + 0x101;  // dest size == length + 0x101
    a1[5] = 0;
    a1[6] = 0;
    a1[7] = (DWORD)(DWORD)((BYTE*)context);

    DWORD remaining_bits = sub_E267C3(a1, 0);

    printf("=== Result ===\n");
    printf("remaining_bits (v60): %u (0x%08x)\n", remaining_bits, remaining_bits);
    printf("source_pointer: %p\n", (void*)(UINT_PTR)a1[0]);
    printf("dest_pointer: %p\n", (void*)(UINT_PTR)a1[3]);
    printf("source_rem: %u\n", a1[1]);
    printf("dest_rem: %u\n", a1[4]);
    printf("ctx_12 (trailing-bits mask): 0x%08x\n", context[12]);
    printf("ctx_13 (v60): 0x%08x\n", context[13]);
    printf("\ndestination buffer (first 32 bytes):\n");
    for (int i = 0; i < 32; i += 8) {
        printf("  +%02d: ", i);
        for (int j = 0; j < 8; j++) printf("%02x ", dest[i + j]);
        printf("\n");
    }

    return 0;
}
