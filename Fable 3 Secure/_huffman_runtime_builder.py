#!/usr/bin/env python3
"""
Reproduce the engine's runtime Huffman code table builder (0xe25c00-0xe25df6).

Static inputs (from the binary):
  - 0x11F3160: 8 x DWORD Huffman code length table (literal)
  - 0x11F3960: 8 x DWORD Huffman code length table (repeat)
  - 0x11F39E0: 20 x 16-bit Huffman code table (symbol -> code)

Runtime inputs (NOT in the binary -- supplied as synthetic values):
  - the packed bitstream bytes
  - the remaining bit count (esi entering the build loop)
  - the max symbol count [ebx+0x54]

Algorithm (from the engine code):
  Case 15 (extraction loop): read bytes from the bitstream until esi >= 14.
    - eax = byte; eax <<= esi; edx += eax; esi += 8
    - exit when esi >= 14
  Then the table init phase:
    - literal_init = (edx & 0x1F) + 0x101
    - edx >>= 5
    - repeat_init = ((edx & 0x1F) + 1)
    - edx >>= 5 (total 10 bits)
    - edx >>= 4 (total 14 bits)
    - esi -= 14
    - [ebp-0xC] = edx (packed data after 14-bit consume)
    - [ebp-0x14] = esi (remaining bits entering the build loop)
  Case 16 (build loop): repeat
    - Read bytes from the bitstream until esi >= 3.
      - eax = byte; eax <<= esi; edx += eax; esi += 8
      - exit when esi >= 3
    - For each symbol 0 .. max-1:
      - ecx = Huffman code for symbol (word_11F39E0[symbol * 2])
      - eax = 0; al = dl (low byte of edx); edx >>= 3
      - eax = al & 7
      - table[ecx] = eax  (16-bit)
      - symbol_count++; esi -= 3
    - Loop exits when symbol >= max OR esi < 3
  Cleanup loop: clear entries for symbols up to 0x13
"""

# Static Huffman code table (0x11F39E0) - symbol -> code
HUFFMAN_CODE_TABLE = [
    0x0010, 0x0011, 0x0012, 0x0000, 0x0008, 0x0007, 0x0009, 0x0006,
    0x000a, 0x0005, 0x000b, 0x0004, 0x000c, 0x0003, 0x000d, 0x0002,
    0x000e, 0x0001, 0x000f, 0x0000,
]

TABLE_SIZE = 256  # indexed by Huffman code value (16-bit entries)


def build_runtime_huffman_table(bitstream):
    """Simulate the full table build. Returns (table, symbol_count,
                                          literal_init, repeat_init, max_symbol_count)."""
    byte_remaining = len(bitstream)
    pos = 0
    edx = 0
    esi = 0  # remaining-bit count entering the extraction loop

    # Case 15: extraction loop - read bytes until esi >= 14
    while True:
        if byte_remaining == 0:
            raise RuntimeError("bitstream exhausted (case 15)")
        eax = bitstream[pos]
        pos += 1
        byte_remaining -= 1
        eax = (eax << esi) & 0xFFFFFFFF
        edx = (edx + eax) & 0xFFFFFFFF
        esi += 8
        if esi >= 14:
            break

    # Table init phase
    literal_init = (edx & 0x1F) + 0x101
    edx >>= 5
    repeat_init = (edx & 0x1F) + 1
    edx >>= 5   # total 10 bits
    # eax = edx; eax &= 0x0F; eax += 4   (max symbol count)
    max_symbol_count = (edx & 0x0F) + 4
    edx >>= 4   # total 14 bits
    esi -= 14
    # [ebp-0xC] = edx (packed data after 14-bit consume)
    # [ebp-0x14] = esi (remaining bits entering the build loop)

    # Case 16: build loop
    table = [0] * TABLE_SIZE
    symbol_count = 0
    while True:
        # Build loop head (0xe25dd4): if symbol >= max, exit
        if symbol_count >= max_symbol_count:
            break
        # Check: if esi < 3, do the extraction loop
        if esi < 3:
            # Extraction: read more bytes until esi >= 3
            while esi < 3:
                if byte_remaining == 0:
                    raise RuntimeError("bitstream exhausted (case 16)")
                eax = bitstream[pos]
                pos += 1
                byte_remaining -= 1
                eax = (eax << esi) & 0xFFFFFFFF
                edx = (edx + eax) & 0xFFFFFFFF
                esi += 8
        # Build loop body (0xe25dae)
        code = HUFFMAN_CODE_TABLE[symbol_count]
        al = edx & 0xFF
        eax = al & 7
        table[code & 0xFF] = eax
        edx >>= 3
        esi -= 3
        symbol_count += 1

    # Cleanup loop: clear remaining entries for symbols up to 0x13
    while symbol_count < 0x13:
        code = HUFFMAN_CODE_TABLE[symbol_count]
        table[code & 0xFF] = 0
        symbol_count += 1

    return table, symbol_count, literal_init, repeat_init, max_symbol_count


def print_table(table, title="Runtime Huffman code table"):
    print("=" * 60)
    print(title)
    print("=" * 60)
    print("Index (Huffman code) -> value (16-bit)")
    for idx, val in enumerate(table):
        if val != 0:
            print(f"  [{idx:3d}] (code 0x{idx:02x}) = {val:#04x}")


if __name__ == "__main__":
    # Synthetic test: a small bitstream (the engine would read this from the
    # runtime source buffer)
    # Synthetic bitstream (the engine would read this from the runtime source)
    # Use 64 bytes for a realistic test
    import random
    random.seed(42)
    bitstream = bytes(random.randint(0, 255) for _ in range(64))

    table, count, lit, rpt, max_symbol_count = build_runtime_huffman_table(bitstream)
    print_table(table, f"Build loop output (max_symbol_count: {max_symbol_count}, symbols processed: {count})")
    print(f"  literal_init (0x101 base): 0x{lit:04x}")
    print(f"  repeat_init (0x01 base):   0x{rpt:04x}")
    print(f"  max_symbol_count ([ebx+0x54]): {max_symbol_count}")
    print()
    print("Static Huffman code table (0x11F39E0):")
    for i, c in enumerate(HUFFMAN_CODE_TABLE):
        print(f"  [{i:2d}] (symbol {i}): code 0x{c:02x}")
