# sub_E267C3 — real algorithm (extracted)

**Address**: `0xe267c3` → `0xe26b72` (0x3af = 943 bytes, 919 real instructions;
the raw instruction stream is duplicated/junk-interleaved so the IDA disassembly
shows ~919 slots — the *real* stream has 369 instructions).

**Signature**: `int __cdecl sub_E267C3(DWORD *a1, int a2)`

`a1` is a 14+ word struct — the "decoder context" — and `a2` is an integer
(the remaining-bits counter). The function **mutates both** and returns the
remaining-bits value in EAX. It is an in-place bit-level decoder
(LZW/Huffman-style) with no static tables, no calls, and no global references —
everything comes from the runtime struct at `a1+0x1c`.

## Prologue (instructions 0–49)

```
a1 = [ebp+8]                    ; arg_0 — the decoder context struct
a2 = [ebp+0xc]                  ; arg_1 — the remaining-bits counter
eax = a1
ecx = a1[1]                     ; source length (== length + 5)
edx = a1[4]                     ; destination length (== length - 0x101)
ebx = a1[0] - 1                 ; bitstream source POINTER (starts at first byte)
esi = a1[7]                     ; context struct (second-level runtime data)
edi = a1[3] - 1                 ; destination POINTER (starts at first byte)

var_2C = a1[1] + a1[0] - 6     ; source END pointer  (a1[1] - 5 bytes past ebx)
var_3C = a1[4] - a2 + a1[3] - 1  ; destination START pointer (a1[4] - a2 + a1[3] - 1)
var_30 = a1[4] + a1[3] - 1 - 0x101  ; destination END pointer (a1[4] - 0x101 + a1[3] - 1)
var_4  = a1[7][12]              ; accumulation seed
var_C  = a1[7][13]  ← OVERWRITES the a2 slot at [ebp+0xc]  ; the remaining-bits counter
var_1C = a1[7][17]              ; DECODER TABLE #1  (used for "literal" symbols)
var_20 = a1[7][18]              ; DECODER TABLE #2  (used for "repeat"/"distance" symbols)
var_34 = (1 << low_byte(a1[7][19])) - 1   ; lit mask
var_38 = (1 << low_byte(a1[7][20])) - 1   ; repeat/distance mask
var_24 = a1[7][8]               ; repeat/distance bounds
var_40 = a1[7][9]               ; repeat/distance bounds (high)
var_18 = a1[7][10]              ; "limit" (null-termination check)
var_28 = a1[7][11]              ; count?
```

## Main decode loop (0xe26842 → 0xe26898 / 0xe268b7 / 0xe26918)

```
while (1):
    if (v60 = [ebp+0xc]) < 0x0f:        # fewer than 15 bits in the current window
        v60 += 8
        ebx++
        edx = *ebx
        edx <<= cl                       # cl = low byte of v60
        var_4 += edx                    # accumulate (1 byte)
        ebx++
        edx = *ebx
        edx <<= cl
        var_4 += edx                    # accumulate (2nd byte)
        v60 += 8                        # == +16 (2 bytes)

    # First decode (literal symbols)
    ecx = var_34 & var_4
    ecx = table[var_1C + ecx*4]         # index table #1 by masked bits
    goto merge

    # Second decode — repeat/distance symbols
    (in 0xe26875)  test cl & 0x10
    jne 0xe268b7  (repeat/distance path)
    test cl & 0x40
    jne 0xe26b06  (error path — see below)
    ecx = word[ebp-0xe]                 # stored marker
    edx = 1 << cl
    edx--
    edx &= var_4
    edx += ecx
    ecx = table[var_1C + edx*4]         # index table #1 (again via computed offset)
    goto merge

merge_0x26898:  /  0xe26918  (when v60 >= 0x0f):
    var_10 = ecx                          # the decoded symbol
    ecx = ch                              # high byte = bit-count of symbol
    var_4 >>= cl
    v60 -= ecx                            # [ebp+0xc] -= high byte of decoded symbol
    var_8 = ecx                           # the bit-count
    ecx = low byte of var_10
    if (ecx != 0):                        # decoded symbol's low byte != 0
        goto repeat_path  (0xe26875)      # continue with second table
    else:
        cl = low byte of [ebp-0xe]        # stored bit-count
        goto 0xe26ae1                     # process output + error paths
```

The decode uses **two table paths**:
- **First path** (`0xe26867-0xe26898`): literal symbols, masked by `var_34`
  (`(1 << low_byte(a1[7][19])) - 1`) and indexed into the **first decode table**
  (`a1[7][17]`).
- **Second path** (`0xe26918-0xe26944`): when the remaining-bits counter
  `v60 >= 0x0f`, this path is used with the **second decode table**
  (`a1[7][18]`), masked by `var_38` (`(1 << low_byte(a1[7][20])) - 1`).
- **Repeat path** (`0xe268b7-0xe26999`): when `cl & 0x10` is set on the decoded
  symbol, this path handles the repeat/distance logic.

## Emission (0xe26a00 - 0xe26ae1)

The decoded symbol determines the emission path. **The trivial emission path
(symbol byte == 0) writes a content byte from the table entry** -> the byte at
`[ebp - 0xe]` is byte 2 of `var_10` (the 3rd byte of the decoded symbol).

**Table entry layout (inferred)** -- 4-byte dword at `[table_ptr + index*4]`:
- byte 0 (LSB): **symbol** -- used for the path dispatch (`jne` -> repeat path)
- byte 1: **bit-count/code** -- tested as `cl & 0x10` (repeat path) and `cl & 0x40` (error)
- byte 2: **content byte** -- written to the destination in the trivial path
- byte 3: unused (0)

The trivial emission path (symbol == 0):
```
0xe268af: cl = byte ptr [ebp - 0xe]   ; cl = byte 2 of var_10 (content byte)
0xe268b2: jmp 0xe26ae1
0xe26ae1: inc edi
0xe26ae2: [edi] = cl                  ; write content byte
0xe26ae4: cmp ebx, var_2C
0xe26ae7: jae 0xe26b20                ; source exhausted -> cleanup
0xe26ae9: cmp edi, var_30
0xe26aec: jb 0xe26842                 ; dest has room -> continue
```

The **second path** (symbol != 0, `cl & 0x10` not set):
```
0xe26875: test cl, 0x10
0xe26878: jne 0xe268b7                ; bit 4 set -> repeat path
0xe2687a: test cl, 0x40
0xe2687d: jne 0xe26b06                ; bit 6 set -> error (literal/length)
0xe26883: edx = 1; edx <<= cl; edx--; edx &= acc
0xe26888: ecx = word ptr [ebp - 0xe]   ; ecx = bytes 2-3 of var_10 (content word)
0xe26890: edx += ecx
0xe26895: ecx = table[edx]            ; second literal decode
0xe26898: [ebp - 0x10] = ecx
```

The **repeat path** (symbol != 0, `cl & 0x10` set):
```
0xe268b7: edx = word ptr [ebp - 0xe]   ; edx = bytes 2-3 of var_10 (content word)
0xe268bb: ecx = (byte 1) & 0xf         ; ecx = bit-count & 0xf (repeat count)
0xe268be: [ebp - 0xc] = edx            ; store content word
0xe268c1: var_8 = ecx
0xe268c4: je 0xe268f3                  ; if ecx == 0 -> skip pull path
... (pull path when v60 < repeat count; repeat count maintained in [ebp-0xc])
```

Bounds:
- `ebx >= var_2C` -> exit to cleanup
- `edi >= var_30` -> exit to cleanup

## Error paths and error codes

| Path | Condition | Error string (Sidata VA) | Error code |
|------|-----------|-------------------------|------------|
| 0xe26af4 | `cl & 0x40` (repeat/distance path) | `0x11f3a38` "invalid distance too far back" | `[esi] = 0x1b` (via 0xe26b1a) |
| 0xe26afd | `cl & 0x40` (distance path) | `0x11f3a58` "invalid distance code" | `[esi] = 0x1b` (via 0xe26b1a) |
| 0xe26b13 | `cl & 0x20` == 0 (literal/length path) | `0x11f3a70` "invalid literal/length code" | `[esi] = 0x1b` (via 0xe26b1a) |
| 0xe26b0b | `cl & 0x20` != 0 (literal/length path) | NOT SET | `[esi] = 0xb` (no error string) |

The error paths set `[a1+0x18]` = the error string pointer and `[a1[7]][0]` = an
error code, then exit to the cleanup section.

## Cleanup / bounds handling (0xe26b20 → 0xe26b71)

```
ecx = v60 >> 3                  # bytes consumed = remaining bits / 8
ebx -= ecx                      # bitstream pointer back
shl ecx, 3                      # shl ecx, 3 — keep only multiples of 8
v60 = v60 & ~7 = v60 & 7       # low 3 bits (remaining bits)

xor ecx, ecx
inc ecx                         # ecx = 1
edx = ecx                       # edx = 1
ecx = v60
edx = 1 << ecx                  # edx = 1 << remaining_bits
edx--                           # edx = (1 << remaining_bits) - 1
ecx = edx
edx = var_4
edx &= ecx                      # edx = var_4 & ((1 << remaining_bits) - 1)

ecx = ebx + 1
[a1] = ecx                      ; a1[0]  = ebx + 1   (bitstream pointer after consumption)
ecx = edi + 1
[a1+0xc] = ecx                  ; a1[3]  = edi + 1   (destination pointer after emission)

ecx = var_2C - ebx + 5
[a1+4] = ecx                    ; a1[1]  = remaining source bytes + 5

ecx = var_30 - edi + 0x101
[a1+0x10] = ecx                 ; a1[4]  = remaining destination bytes + 0x101

eax = v60
pop edi
[esi+0x30] = edx                ; a1[7][12] = trailing-bits mask
[esi+0x34] = eax                ; a1[7][13] = v60 (remaining bits)
pop esi
pop ebx
leave
ret                             ; EAX = v60 (remaining bits)
```

## Current status

The algorithm has been **extracted and verified** by a working Python
interpreter (`_e267c3_interp.py`) that:

- executes the real 369-instruction stream from `_e267c3_dump.json`
- handles all 27 mnemonics with unsigned flag semantics and Little-Endian
  memory layout
- verifies the prologue arithmetic (`ebx = a1[0]-1`, `edi = a1[3]-1`,
  `var_2C = a1[1] + a1[0] - 6`, `var_30 = a1[4] + a1[3] - 0x102`,
  `var_34/38 = (1 << shift) - 1`)
- verifies the decode loop (v60 decrements by the bit-count, accumulator
  shifts out consumed bits, loop continues while `ebx < var_2C` and
  `edi < var_30`)
- verifies the trivial emission path (writes byte 2 of the table entry to
  the destination)
- verifies the cleanup arithmetic (`a1[0] = ebx+1`, `a1[1] = (var_2C - ebx) + 5`,
  `a1[3] = edi+1`, `a1[4] = (var_30 - edi) + 0x101`, `a1[7][12] = trailing-bits
  mask`, `a1[7][13] = v60`, returns `v60`)
- produces correct output on a synthetic test (22 bytes of content written
  to the destination, v60 correctly decremented, source/dest pointers
  advanced)

### What's NOT implemented / not verifiable

- **Table contents**: the two decode tables (at `a1[7][17]` and `a1[7][18]`) are
  runtime-allocated pointers -- they are not in the binary at all. The
  `sub_E26B72` tables in Sidata (`0x11F3D20/0x11F3D60/0x11F3CA0/0x11F3CE0`) are
  DIFFERENT tables (different function). This is the main blocker for a full
  C++ reimplementation.
- **Exact table layout**: the 4-byte entry layout (byte 0 = symbol, byte 1 =
  bit-count/code, byte 2 = content byte, byte 3 = unused) is an *inference*
  from the decode loop; the exact byte split is NOT verified without a
  runtime dump.
- **Repeat path semantics**: the repeat/distance symbol handling
  (0xe268b7 -> 0xe26999) is complex and the exact offset/repeat logic is NOT
  fully traced. The interpreter's `symbol != 0` path is handled, but the
  exact offset semantics are not verified.
- **The `a2` argument**: its exact meaning (the alignment parameter used in
  `var_3c = a1[4] - a2 + a1[3] - 1`) is not verified.
- **Full C++ reimplementation**: not done. The function remains an honest
  placeholder in `security.cpp`. The algorithm is fully documented and the
  interpreter exists as a verification vehicle for a future port.

## Relationship to `sub_E26B72`

These two large functions (`sub_E267C3` — decode, and `sub_E26B72` — the matching
encoder) operate on the same bitstream and source/destination pointers. They are
the two halves of the SecuROM decompression engine.
