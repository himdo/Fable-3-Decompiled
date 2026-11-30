// Fable 3 Secure — stub functions (nullsub_1 .. nullsub_29).
//
// These are the trivial return stubs in the original image (mostly table
// entries used by the SecuROM wrappers). Each is byte-identical to the
// original (1-3 bytes each). All are __declspec(naked) so the emitted bytes
// match the original exactly.

// --- nullsub_1 / nullsub_2 / nullsub_4 / nullsub_8 / nullsub_12 /
//     nullsub_19 / nullsub_20 / nullsub_23 / nullsub_24 / nullsub_28 /
//     nullsub_29 : ret (c3)
__declspec(naked) void nullsub_1(void)  { __asm { ret } }  // 0x409F76
__declspec(naked) void nullsub_2(void)  { __asm { ret } }  // 0xE25438
__declspec(naked) void nullsub_4(void)  { __asm { ret } }  // 0xE5B4B8
__declspec(naked) void nullsub_8(void)  { __asm { ret } }  // 0xE5CCB8
__declspec(naked) void nullsub_12(void) { __asm { ret } }  // 0xE5E4B8
__declspec(naked) void nullsub_19(void) { __asm { ret } }  // 0xE709C8
__declspec(naked) void nullsub_20(void) { __asm { ret } }  // 0xE70B04
__declspec(naked) void nullsub_23(void) { __asm { ret } }  // 0xE96E4D
__declspec(naked) void nullsub_24(void) { __asm { ret } }  // 0xE9A2D0
__declspec(naked) void nullsub_28(void) { __asm { ret } }  // 0x134FF00
__declspec(naked) void nullsub_29(void) { __asm { ret } }  // 0x135B99A

// --- nullsub_3 : ret 0 (c2 00 00)
__declspec(naked) void nullsub_3(void)  { __asm { ret 0 } }   // 0xE5B4A0
// --- nullsub_7 : ret 1 (c2 01 00)
__declspec(naked) void nullsub_7(void)  { __asm { ret 1 } }   // 0xE5CCA0
// --- nullsub_11 : ret 2 (c2 02 00)
__declspec(naked) void nullsub_11(void) { __asm { ret 2 } }   // 0xE5E4A0

// --- nullsub_5 : retf 0 (ca 00 00)
__declspec(naked) void nullsub_5(void)  { __asm { retf 0 } }  // 0xE5B560
// --- nullsub_9 : retf 1 (ca 01 00)
__declspec(naked) void nullsub_9(void)  { __asm { retf 1 } }  // 0xE5CD60
// --- nullsub_13 : retf 2 (ca 02 00)
__declspec(naked) void nullsub_13(void) { __asm { retf 2 } }  // 0xE5E560
// --- nullsub_26 : retf 0x17 (ca 17 00)
__declspec(naked) void nullsub_26(void) { __asm { retf 0x17 } }  // 0x129F328

// --- nullsub_6 / nullsub_10 / nullsub_14 / nullsub_15 / nullsub_16 /
//     nullsub_17 / nullsub_18 / nullsub_21 / nullsub_22 / nullsub_25 /
//     nullsub_27 : retf (cb)
__declspec(naked) void nullsub_6(void)  { __asm { retf } }   // 0xE5B578
__declspec(naked) void nullsub_10(void) { __asm { retf } }   // 0xE5CD78
__declspec(naked) void nullsub_14(void) { __asm { retf } }   // 0xE5E578
__declspec(naked) void nullsub_15(void) { __asm { retf } }   // 0xE70628
__declspec(naked) void nullsub_16(void) { __asm { retf } }   // 0xE706A0
__declspec(naked) void nullsub_17(void) { __asm { retf } }   // 0xE708B4
__declspec(naked) void nullsub_18(void) { __asm { retf } }   // 0xE70928
__declspec(naked) void nullsub_21(void) { __asm { retf } }   // 0xE70C74
__declspec(naked) void nullsub_22(void) { __asm { retf } }   // 0xE96E34
__declspec(naked) void nullsub_25(void) { __asm { retf } }   // 0x11FC76C
__declspec(naked) void nullsub_27(void) { __asm { retf } }   // 0x134FEA0
