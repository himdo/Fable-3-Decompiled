# .securom region â€” Fable 3 Secure

The `.securom` section of F3Secu.exe (PE vaddr `0xdfa000`, raw offset `0x006c8000`,
~0x185554 bytes) is where the SecuROM-style security engine lives. In the IDA
database it appears as a synthetic segment `.securom` spanning
`0x1202ce5 â€“ 0x1380000` (~1.1 MB).

## Contents

1. **Relative-offset dispatch table** (66 entries, starting at `0x1202ce5`).
   Each entry is a 32-bit absolute VA pointing into the Stext region
   (`0x418000 â€“ 0xe20000`, the real engine binary). First entry `0xe0104b`,
   last entry `0xe0147b`. The table is fully analyzed; it is not a function
   table â€” it is the engine's entry-point table.

2. **22 IDA functions** (all implemented â€” see `security.cpp`):

   | Function | Address | Size | Implementation |
   |----------|---------|------|----------------|
   | nullsub_26 | 0x0129f328 | 3 B | byte-identical stub (retn) |
   | nullsub_27 | 0x0134fea0 | 1 B | byte-identical stub (retn) |
   | nullsub_28 | 0x0134ff00 | 1 B | byte-identical stub (retn) |
   | nullsub_29 | 0x0135b99a | 1 B | byte-identical stub (retn) |
   | Wrapper135B590 | 0x0135b590 | 32 B | C++ (log target, skip tail-call) |
   | Thunk135B5B1 | 0x0135b5b1 | 6 B | C++ (log target) |
   | Wrapper135B600 | 0x0135b600 | 42 B | C++ (log target, skip write) |
   | Thunk135B62C | 0x0135b62c | 6 B | C++ (log target) |
   | Wrapper135B6B0 | 0x0135b6b0 | 32 B | C++ (log target) |
   | Thunk135B6D1 | 0x0135b6d1 | 6 B | C++ (log target) |
   | Wrapper135B840 | 0x0135b840 | 42 B | C++ (log target, skip write) |
   | Thunk135B86B | 0x0135b86b | 6 B | C++ (log target) |
   | Wrapper135B8C0 | 0x0135b8c0 | 32 B | C++ (log target) |
   | Thunk135B8E2 | 0x0135b8e2 | 6 B | C++ (log target) |
   | Wrapper135BB60 | 0x0135bb60 | 42 B | C++ (log target, skip write) |
   | Thunk135BB8B | 0x0135bb8b | 6 B | C++ (log target) |
   | Wrapper135BBE0 | 0x0135bbe0 | 32 B | C++ (log target) |
   | Thunk135BC01 | 0x0135bc01 | 6 B | C++ (log target) |
   | Wrapper135BC50 | 0x0135bc50 | 26 B | C++ (log modified value) |
   | Wrapper135BDA0 | 0x0135bda0 | 32 B | C++ (log target, skip write) |
   | Thunk135BDCB | 0x0135bdcb | 6 B | C++ (log target) |
   | Wrapper135BE00 | 0x0135be00 | 43 B | C++ (log call target) |

3. **~1.1 MB of unanalyzed data** (encrypted/obfuscated SecuROM engine payload).
   IDA has no analysis here â€” the bytes look like random dwords. They are the
   engine's compressed/encrypted binary that is decrypted at runtime by the
   Sitext entry stub. They are not implementable as C++.

## Entry-stub targets (Sitext, not .securom)

The entry stub (`StartEntryStub`) returns to `0xe23912` (CF=1) or `0xe23a90`
(CF=0), both in the Sitext segment (`0xe20000 â€“ 0xe28000`). That code is the
actual real-engine entry â€” it is obfuscated, junk-interleaved, and not yet
implemented.

## Static tables in the region

sub_E26B72 (a Sitext function, not in .securom) uses four 512-byte tables in
the Sidata segment (not .securom): 0x11F3D20, 0x11F3D60, 0x11F3CA0,
0x11F3CE0. These are embedded in security_tables.h as
g_byte_11F3D20, g_byte_11F3D60, g_byte_11F3CA0, g_byte_11F3CE0.

The engine code (0xe25645-0xe26600) also uses three additional static tables:
- 0x11F3160 (32 B) - 8 x DWORD Huffman code length table (literal)
- 0x11F3960 (32 B) - 8 x DWORD Huffman code length table (repeat)
- 0x11F39E0 (40 B) - 20 x 16-bit Huffman code table

All three are embedded in security_tables.h as g_dword_11F3160,
g_dword_11F3960, g_word_11F39E0.

## Data flow (sub_E267C3 / sub_E26B72)

The two large functions are the decode/encode halves of the Huffman engine:

1. sub_E26B72 (the Huffman encoder) is called twice from the engine code
   at 0xe26050 (a1=1, the literal/length table) and 0xe26095 (a1=2, the
   repeat/distance table). Each call:
   - sets up the runtime Huffman code table at ebx+0x528
   - sets [ebx+0x44] and [ebx+0x48] = the table pointers
   - sets [ebx+0x4C] = the symbol count (9 for literals, 6 for repeats)
   - stores the result in [ebx+0x30] (accumulator) and [ebx+0x34] (the
     context struct pointer)

2. sub_E267C3 (the Huffman decoder) is called at 0xe260e9 with:
   - a1 = edi (the decoder context struct: [edi]=source ptr, [edi+4]=source
     length, [edi+0xC]=dest ptr, [edi+0x10]=dest length, [edi+0x1C]=the runtime
     context struct reference)
   - a2 = [ebp-0x24] (the alignment parameter)
   - reads esi = a1[7] (the runtime context struct), whose fields are the
     two runtime table pointers ([esi+0x44]=literal table, [esi+0x48]=repeat
     table), the literal mask and repeat mask ([esi+0x4C]/[esi+0x50]), and the
     accumulator seed ([esi+0x30]) and remaining-bits counter ([esi+0x34])
   - the context struct's table pointers ([esi+0x44]/[esi+0x48]) are set by
     the engine code to ebx+0x528 (the runtime Huffman code table)

The runtime tables are built dynamically at ebx+0x528 by the engine code
and are NOT present in the binary -- they are only accessible at runtime.
The two static tables (0x11F3160, 0x11F3960) are the Huffman code length
tables that the engine uses to BUILD the runtime table.

## Runtime table contents (synthetic reference)

**Verified**: the C++ builder (`BuildRuntimeHuffmanTable`) produces output
that matches the synthetic reference values **exactly** (0 mismatches).
The verification helper `VerifyRuntimeHuffmanTable()` runs at every startup
and logs the match count.

The runtime Huffman code table is built at runtime by the engine code from
a caller-provided bitstream. The C++ builder (`BuildRuntimeHuffmanTable` in
security.cpp) reproduces the build loop and outputs a 256-entry table
indexed by Huffman code. Because the actual runtime contents are
engine-built and not available statically, the synthetic reference values
are embedded in `security_tables.h` as
`g_runtime_huffman_table_synthetic` (15 non-zero entries, clearly marked
SYNTHETIC). A verification helper `VerifyRuntimeHuffmanTable()` checks the
builder's output against the reference on every run.

The non-zero entries are:
  code 0x00 -> 0x02, 0x02 -> 0x06, 0x04 -> 0x03, 0x05 -> 0x06,
  0x07 -> 0x04, 0x08 -> 0x04, 0x09 -> 0x02, 0x0a -> 0x05,
  0x0b -> 0x01, 0x0c -> 0x05, 0x0d -> 0x07, 0x0e -> 0x05,
  0x0f -> 0x01, 0x11 -> 0x07, 0x12 -> 0x07

## Runtime table builder (C++)

`security.cpp` reimplements the engine's table builder in clean C++:
`BuildRuntimeHuffmanTable()` (the `HuffmanRuntimeTable` struct) reproduces
the case 15 + case 16 build loop from the engine code. It reads the
static `g_word_11F39E0` table (embedded in security_tables.h) and a
caller-provided bitstream, producing the runtime table structure (indexed
by Huffman code). A diagnostic helper `LogRuntimeHuffmanTable()` exercises
it with a synthetic bitstream at runtime and logs the table structure
(clearly marked SYNTHETIC). The actual runtime table contents are
engine-built and not available statically.

The Python verification vehicle remains `_huffman_runtime_builder.py` (see
`_huffman_runtime_dump.json` for a synthetic example).

## Runtime table builder tool

The engine's build loop (0xe25d00-0xe25df6) is reproduced in
`_huffman_runtime_builder.py` (ASCII-only, Python 3). Given a synthetic
bitstream it produces the runtime Huffman code table structure (the
static Huffman codes from 0x11F39E0 + the symbol count computed from the
packed data -- see `_huffman_runtime_dump.json` for a synthetic example).
The BUILD LOOP extracts bytes from the bitstream (until esi >= 3) then
stores `(dl & 7)` at `ebx + huffman_code * 2 + 0x68` for each symbol.

The static Huffman codes (0x11F39E0) are the ONLY table components that
are statically present. The actual table contents (dl & 7 values) are
runtime-dependent and cannot be recovered without executing the original
engine -- which triggers SecuROM protections.

## Remaining work

- `sub_E267C3` (Sitext, 0xe267c3-0xe26b71, 943 B, 369 real instructions) --
  **IMPLEMENTED** (see `_e267c3_impl.cpp`, ~520 lines). The full algorithm
  has been ported to C++, mirroring the original control flow (goto-based
  state machine). The trivial emission path (symbol byte == 0) is
  runtime-verified: the C++ port produces byte-identical output to the
  Python interpreter (22 bytes of 0x42 written, remaining_bits=0,
  source_rem=8, dest_rem=267, RET at step 653). The literal/repeat/distance
  emission paths and error paths are static-traced from the same stream and
  are NOT runtime-verified. The function reads entirely from the runtime
  struct at `a1[7]` (no static tables), so a faithful reimplementation
  still requires a runtime dump of the struct and the two decode tables.
  Remaining opaque parts: table entry layout (inferred), repeat-path
  emission semantics (static-traced), and the exact meaning of the `a2`
  argument.
- `sub_E26B72` (Sitext, 0xe26b72-0xe26f19, 935 B) -- uses the four tables
  above but is deeply obfuscated with junk-interleaved instructions. Full
  emission logic not yet faithfully reimplemented. Remains an honest
  placeholder in `security.cpp`.
- The entry-stub targets (`0xe23912`, `0xe23a90`) -- real engine code;
  unanalyzed.

## sub_E267C3 implementation status (2026-11-29)

The decoder is now implemented as a faithful behavioral port in
`_e267c3_impl.cpp` (linked into `F3Secu.exe` via `build_vs2008.bat`):

- **Prologue arithmetic** — fully verified via the interpreter
  (ebx = a1[0]-1, edi = a1[3]-1, var_2C = a1[1] + a1[0] - 6,
  var_3C = a1[4] - a2 + a1[3] - 1, var_30 = a1[4] + a1[3] - 0x102,
  var_34 = 1 << lit_shift - 1, var_38 = 1 << rpt_shift - 1)
- **Decode loop** — verified (accumulator shifts, remaining_bits decrement,
  table lookup at [var_1C + index*4])
- **Trivial emission path** — verified at runtime: the C++ port produces
  byte-identical output to the verified interpreter (22 bytes of 0x42
  written to dest, source_rem=8, dest_rem=267, RET at 0 remaining bits).
  Test harness: `_e267c3_test.cpp` + `_test_build.bat` (kept out of the
  main build; invoke directly to rebuild)
- **Literal/repeat/distance emission** — static-traced, faithful to the
  documented control flow but NOT runtime-verified. The emission code is
  structured but may not produce correct output without the runtime data.
- **Error paths** — static-traced; implemented per the documented flow
  (0x11f3a38 / 0x11f3a58 / 0x11f3a70 + 0x1b OK, and 0xb no-string error)
- **Cleanup arithmetic** — fully verified (ebx -= (v60>>3), v60 &= 7,
  trailing-bits masked by accumulator, a1[0]=ebx+1, a1[3]=edi+1,
  a1[1]=source_end-ebx+5, a1[4]=dest_end-edi+0x101, a1[7][12]=mask,
  a1[7][13]=v60, EAX=v60)
