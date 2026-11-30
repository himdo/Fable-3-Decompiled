#!/usr/bin/env python3
"""
Honest interpreter for sub_E267C3 (0xe267c3-0xe26b71).

Executes the 369-instruction real stream (capstone-decoded from the binary)
using structured operands.  Used to ground-truth the algorithm.

Memory model: flat bytearray; EBP is a fixed offset into it.
Context:      the a1 struct is fully synthetic — a synthetic source body,
              destination buffer, context struct, and two decode tables.
"""
import json, re, sys

DUMP = '_e267c3_dump.json'

# ---------------------------------------------------------------- ops parsing
REGS = {
    'eax':0,'ecx':1,'edx':2,'ebx':3,'esp':4,'ebp':5,'esi':6,'edi':7,
    'ax':0,'cx':1,'dx':2,'bx':3,'sp':4,'fp':5,'si':6,'di':7,
    'al':0,'cl':1,'dl':2,'bl':3,
    'ah':0,'ch':1,'dh':2,'bh':3,
}

def parse_imm(tok):
    t = tok.strip().lower()
    if t.endswith('h'): return int(t[:-1], 16)
    if t.endswith('o'): return int(t[:-1], 8)
    return int(t)

class Reg:
    def __init__(self, idx): self.idx = idx
    def __repr__(self): return 'reg%d' % self.idx

class Mem:
    """[reg + reg*4 + imm]  or  [reg + imm]  or  [reg]"""
    def __init__(self, parts):
        # parts = list of ('reg', idx) or ('imm', val) or ('scale', n)
        self.parts = parts
    def addr(self, E):
        total = 0
        sign = 1
        expect_value = False
        for kind, val in self.parts:
            if kind == 'sign':
                sign = 1 if val == '+' else -1
                expect_value = True
                continue
            if kind == 'scale':
                continue
            if kind == 'reg':
                mult = 1
                # look ahead: if next is scale, multiply
                pass
            total += 0
        # recompute with scaling
        total = 0
        i = 0
        sign = 1
        pending = None
        while i < len(self.parts):
            kind, val = self.parts[i]
            if kind == 'sign':
                sign = 1 if val == '+' else -1
                i += 1
                continue
            if kind == 'scale':
                # applies to previous term
                prev = self.parts[i-1]
                if prev[0] == 'reg':
                    total += sign * E[prev[1]] * val
                    # adjust: remove the previous term contribution
                    pass
                i += 1
                continue
            if kind == 'reg':
                # check if next is a scale
                mult = 1
                if i + 1 < len(self.parts) and self.parts[i+1][0] == 'scale':
                    mult = self.parts[i+1][1]
                    i += 1
                total += sign * E[val] * mult
            elif kind == 'imm':
                total += sign * val
            i += 1
        return total

def parse_operand(tok, E=None):
    t = tok.strip()
    t_low = t.lower()
    # plain register?
    if re.fullmatch(r'[a-z][a-z0-9]*', t_low) and t_low in REGS:
        return ('reg', REGS[t_low])
    # plain immediate?
    if re.fullmatch(r'(0x[0-9a-f]+|[0-9]+h|[0-9]+|\-[0-9]+h|\-[0-9]+|\-0x[0-9a-f]+)', t_low):
        return ('imm', parse_imm(t_low))
    # memory
    m = re.match(r'(?:dword\s+ptr|word\s+ptr|byte\s+ptr)\s*\[(.+)\]', t_low)
    if not m:
        m = re.match(r'\[(.+)\]', t_low)
    if m:
        inner = m.group(1)
        return ('mem', inner)
    m = re.match(r'(?:dword\s+ptr|word\s+ptr|byte\s+ptr)\s*([^\s\[].+)', t_low)
    if m:
        return ('mem', m.group(1))
    return ('raw', t_low)

def mem_addr(inner, E):
    """Parse inner like 'ebp + 8' or 'edx + ecx*4' or 'ebx' or 'eax'"""
    inner = inner.strip()
    # split on '+' and '-'
    tokens = re.split(r'([+-])', inner)
    tokens = [t for t in tokens if t.strip()]
    # must not start with '+'
    if tokens[0].strip() == '+': tokens = tokens[1:]
    total = 0
    sign = 1
    i = 0
    current = []
    while i < len(tokens):
        tk = tokens[i]
        if tk in ('+','-'):
            sign = 1 if tk == '+' else -1
            i += 1
            continue
        # tk is a value token (register, imm, register*4)
        tk = tk.strip()
        if re.fullmatch(r'\d+h', tk) or re.fullmatch(r'\d+', tk) or re.fullmatch(r'0x[0-9a-f]+', tk):
            # immediate
            total += sign * parse_imm(tk)
        elif re.fullmatch(r'[a-z][a-z0-9]*', tk):
            # register or register*N
            m = re.match(r'^([a-z][a-z0-9]*)\*(\d+)$', tk)
            if m:
                reg_idx = REGS[m.group(1)]
                mult = int(m.group(2))
                total += sign * E[reg_idx] * mult
            else:
                total += sign * E[REGS[tk]]
        else:
            raise ValueError('unknown mem token %s in %s' % (tk, inner))
        i += 1
    return total

def parse_mem_op(tok, size_hint):
    """Return (size, parts) where parts = ('mem', inner)"""
    t = tok.strip().lower()
    m = re.match(r'(?:dword\s+ptr|word\s+ptr|byte\s+ptr)\s*(.*)', t)
    if not m:
        # bare memory like '[edx + ecx*4]'
        if t.startswith('[') and t.endswith(']'):
            inner = t[1:-1]
            # deduce size from context elsewhere; hint passed in
            return (size_hint, ('mem', inner))
        # bare register or imm — shouldn't happen here
        raise ValueError('not a memory operand: %s' % t)
    inner_full = m.group(1)
    # size from the ptr prefix
    if t.startswith('dword'): size = 4
    elif t.startswith('word'): size = 2
    elif t.startswith('byte'): size = 1
    else: size = size_hint
    # strip the leading 'dword ptr' etc from inner — already did via regex
    if inner_full.startswith('[') and inner_full.endswith(']'):
        inner = inner_full[1:-1]
    else:
        inner = inner_full
    return (size, ('mem', inner))

def size_of(tok):
    t = tok.lower()
    if 'dword' in t: return 4
    if 'word' in t: return 2
    if 'byte' in t: return 1
    if re.fullmatch(r'(?:ah|bh|ch|dh)', t): return 1
    return 4

# ---------------------------------------------------------------- flags
CF = 0
ZF = 0
SF = 0
OF = 0

def set_flags_sub(a, b):
    """flags after a - b (unsigned compare + signed SF for reference)"""
    global CF, ZF, SF, OF
    ZF = 1 if a == b else 0
    CF = 1 if a < b else 0   # unsigned borrow
    SF = 1 if ((a ^ b) & 0x80000000) else 0

# ---------------------------------------------------------------- memory
MEM_SIZE = 1 << 20
MEM = bytearray(MEM_SIZE)
EBP = 0x80000
ARG_SP = EBP - 0x40

def ld_mem(addr, nbytes):
    return int.from_bytes(MEM[addr:addr+nbytes], 'little')

def st_mem(addr, nbytes, value):
    MEM[addr:addr+nbytes] = (value & ((1 << (8*nbytes)) - 1)).to_bytes(nbytes, 'little')

def get_mem(inner, E, size):
    a = mem_addr(inner, E)
    return ld_mem(a, size)

def set_mem(inner, E, size, value):
    a = mem_addr(inner, E)
    st_mem(a, size, value)

# ---------------------------------------------------------------- state
E = [0] * 8  # eax=0 ecx=1 edx=2 ebx=3 esp=4 ebp=5 esi=6 edi=7

def reg(n):
    return REGS[n]

# ---------------------------------------------------------------- helpers
def get_operand(tok, E):
    t = tok.strip()
    low = t.lower()
    # immediate
    if re.fullmatch(r'(-?\d+h|-?0x[0-9a-f]+|-?[0-9]+|-?0[0-9]+o)', low):
        return ('imm', parse_imm(low))
    # register (incl. ah/ch/dh/bh)
    if re.fullmatch(r'[a-z0-9]+', low):
        if low in REGS:
            return ('reg', REGS[low])
        raise ValueError('unknown reg %s' % t)
    # memory
    m = re.match(r'(?:dword\s+ptr|word\s+ptr|byte\s+ptr)\s*(?:\[(.+)\]|(.*))', low)
    if m:
        inner = (m.group(1) or m.group(2) or '').strip()
        if inner.startswith('[') and inner.endswith(']'):
            inner = inner[1:-1]
        # size hint
        if low.startswith('dword'): sz = 4
        elif low.startswith('word'): sz = 2
        elif low.startswith('byte'): sz = 1
        else: sz = 4
        # store size with the operand
        return ('mem', inner, sz)
    m = re.match(r'\[(.+)\]', low)
    if m:
        return ('mem', m.group(1), 4)
    raise ValueError('unknown operand %s' % t)

def size_of_mem(tok):
    low = tok.lower()
    if 'dword' in low: return 4
    if 'word' in low: return 2
    if 'byte' in low: return 1
    return 4

def load_reg_or_mem(tok, E):
    """returns ('reg',idx) or ('mem',inner,size) or ('imm',val)"""
    out = get_operand(tok, E)
    if out[0] == 'mem':
        return ('mem', out[1], out[2])
    return out

# ---------------------------------------------------------------- execute
def split_ops(op_str):
    parts, depth, cur = [], 0, ''
    for ch in op_str:
        if ch == '[': depth += 1
        if ch == ']': depth -= 1
        if ch == ',' and depth == 0:
            parts.append(cur); cur = ''
        else:
            cur += ch
    if cur.strip(): parts.append(cur)
    return [p.strip() for p in parts]

def execute(ins, E, trace=False):
    global CF, ZF, SF, OF
    m = ins['mnemonic'].lower()
    ops = split_ops(ins['op_str'])

    if m == 'push':
        src = ops[0]
        if src.lower() in REGS:
            E[4] -= 4
            st_mem(E[4], 4, E[REGS[src.lower()]])
        elif '[' in src:
            E[4] -= 4
            st_mem(E[4], 4, get_mem(get_operand(src, E)[1], E, 4))
        else:
            E[4] -= 4
            st_mem(E[4], 4, parse_imm(src))
        return None

    if m == 'pop':
        dst = ops[0].lower()
        E[4] += 4
        if dst in REGS:
            E[REGS[dst]] = ld_mem(E[4], 4)
        elif '[' in dst or 'ptr' in dst:
            inner, sz = get_operand(ops[0], E)[1], get_operand(ops[0], E)[2]
            set_mem(inner, E, sz, ld_mem(E[4], sz))
        else:
            raise ValueError('unknown pop %s' % dst)
        return None

    if m == 'leave':
        E[4] = E[5]
        E[5] = ld_mem(E[4], 4)
        E[4] += 4
        return None

    if m == 'ret':
        return ('RET', None)

    if m == 'mov':
        dst_tok = ops[0]
        src_tok = ops[1]
        d = get_operand(dst_tok, E)
        s = get_operand(src_tok, E)
        # size: prefer explicit size hints from tok
        size = None
        if d[0] == 'mem': size = d[2]
        elif s[0] in ('imm','reg'): size = 4
        # byte-move detection: mov ..., byte ptr [...]
        if 'byte' in dst_tok.lower(): size = 1
        elif 'word' in dst_tok.lower(): size = 2
        elif 'dword' in dst_tok.lower(): size = 4
        elif 'byte' in src_tok.lower(): size = 1
        elif 'word' in src_tok.lower(): size = 2
        elif 'dword' in src_tok.lower(): size = 4
        # short register moves: mov dl, ... / mov cl, ... / movzx ecx, ch
        # For short-reg dest (dl/cl/al/ah/...): write into low byte of full reg
        if d[0] == 'reg' and d[1] in (0,1,2,3):
            # full reg dst — handle size by storing from src
            if s[0] == 'reg':
                src_low = E[s[1] & 0xff] & 0xffffffff if False else E[s[1]] & ((1 << (size*8)) - 1)
                # short dest with specific size: write low bytes
                # ecx, edx, etc. — write only `size` bytes
                cur = E[d[1]] & 0xffffffff
                new = (cur & ~((1 << (size*8)) - 1)) | (src_low & ((1 << (size*8)) - 1))
                E[d[1]] = new & 0xffffffff
            elif s[0] == 'mem':
                sz = size
                v = ld_mem(mem_addr(s[1], E), sz)
                cur = E[d[1]] & 0xffffffff
                new = (cur & ~((1 << (size*8)) - 1)) | (v & ((1 << (size*8)) - 1))
                E[d[1]] = new & 0xffffffff
            elif s[0] == 'imm':
                v = s[1]
                cur = E[d[1]] & 0xffffffff
                new = (cur & ~((1 << (size*8)) - 1)) | (v & ((1 << (size*8)) - 1))
                E[d[1]] = new & 0xffffffff
        elif d[0] == 'mem':
            if s[0] == 'reg':
                set_mem(d[1], E, size, E[s[1]])
            elif s[0] == 'mem':
                set_mem(d[1], E, size, ld_mem(mem_addr(s[1], E), size))
            elif s[0] == 'imm':
                set_mem(d[1], E, size, s[1])
        return None

    if m == 'movzx':
        # movzx reg, mem / reg
        d = get_operand(ops[0], E)
        s = get_operand(ops[1], E)
        size = size_of(ops[1])
        if s[0] == 'reg':
            # read high byte if source is ch/ah/bh/dh
            low = ops[1].lower()
            if low in ('ah','bh','ch','dh'):
                v = (E[s[1]] >> 8) & 0xff
            elif low in ('al','bl','cl','dl'):
                v = E[s[1]] & 0xff
            else:
                v = E[s[1]] & 0xffffffff
            if d[0] == 'reg':
                E[d[1]] = v & 0xffffffff
        elif s[0] == 'mem':
            v = ld_mem(mem_addr(s[1], E), size)
            if d[0] == 'reg':
                E[d[1]] = v & 0xffffffff
        elif s[0] == 'imm':
            if d[0] == 'reg':
                E[d[1]] = s[1] & 0xffffffff
        return None

    if m == 'lea':
        d = get_operand(ops[0], E)
        s = get_operand(ops[1], E)
        if s[0] == 'mem':
            a = mem_addr(s[1], E)
            E[d[1]] = a & 0xffffffff
        return None

    if m in ('add','sub'):
        d = get_operand(ops[0], E)
        s = get_operand(ops[1], E)
        size = size_of(ops[0])
        if d[0] == 'reg':
            cur = E[d[1]]
            if s[0] == 'reg': v = E[s[1]]
            elif s[0] == 'mem': v = ld_mem(mem_addr(s[1], E), size)
            elif s[0] == 'imm': v = s[1]
            if m == 'add':
                new = (cur + v) & 0xffffffff
                global OF
                of_sign = (cur ^ new) & 0x80000000
                OF = 1 if (of_sign and (new ^ v) & 0x80000000) else 0
                # CF (unsigned)
                global CF
                CF = 1 if (cur & v) & 0x80000000 else 0
                # precise: CF if (cur > 0x7fffffff and v > 0x7fffffff) or (cur <= 0x7fffffff and v <= ...)
                # Actually for unsigned addition: CF=1 if (cur + v) > 0xffffffff
                CF = 1 if (cur + v) > 0xffffffff else 0
                global ZF, SF
                ZF = 1 if new == 0 else 0
                SF = 1 if (new & 0x80000000) else 0
                E[d[1]] = new
            else:
                new = (cur - v) & 0xffffffff
                set_flags_sub(cur, v)
                E[d[1]] = new
        elif d[0] == 'mem':
            cur = ld_mem(mem_addr(d[1], E), size)
            if s[0] == 'reg': v = E[s[1]]
            elif s[0] == 'mem': v = ld_mem(mem_addr(s[1], E), size)
            elif s[0] == 'imm': v = s[1]
            if m == 'add':
                new = (cur + v) & 0xffffffff
                global CF, ZF, SF
                CF = 1 if (cur + v) > 0xffffffff else 0
                ZF = 1 if new == 0 else 0
                SF = 1 if (new & 0x80000000) else 0
                set_mem(d[1], E, size, new)
            else:
                new = (cur - v) & 0xffffffff
                set_flags_sub(cur, v)
                set_mem(d[1], E, size, new)
        return None

    if m in ('and','or','xor'):
        d = get_operand(ops[0], E)
        s = get_operand(ops[1], E)
        size = size_of(ops[0])
        if d[0] == 'reg':
            cur = E[d[1]]
            if s[0] == 'reg': v = E[s[1]]
            elif s[0] == 'mem': v = ld_mem(mem_addr(s[1], E), size)
            elif s[0] == 'imm': v = s[1]
            if m == 'and': new = cur & v
            elif m == 'or': new = cur | v
            else: new = cur ^ v
            global ZF, SF
            ZF = 1 if new == 0 else 0
            SF = 1 if (new & 0x80000000) else 0
            E[d[1]] = new & 0xffffffff
        elif d[0] == 'mem':
            cur = ld_mem(mem_addr(d[1], E), size)
            if s[0] == 'reg': v = E[s[1]]
            elif s[0] == 'mem': v = ld_mem(mem_addr(s[1], E), size)
            elif s[0] == 'imm': v = s[1]
            if m == 'and': new = cur & v
            elif m == 'or': new = cur | v
            else: new = cur ^ v
            global ZF, SF
            ZF = 1 if new == 0 else 0
            SF = 1 if (new & 0x80000000) else 0
            set_mem(d[1], E, size, new)
        return None

    if m == 'inc' or m == 'dec':
        d = get_operand(ops[0], E)
        size = size_of(ops[0])
        delta = 1 if m == 'inc' else -1
        if d[0] == 'reg':
            cur = E[d[1]]
            new = (cur + delta) & 0xffffffff
            global ZF, SF
            ZF = 1 if new == 0 else 0
            SF = 1 if (new & 0x80000000) else 0
            # do NOT set CF for inc/dec
            E[d[1]] = new
        elif d[0] == 'mem':
            cur = ld_mem(mem_addr(d[1], E), size)
            new = (cur + delta) & ((1 << (size*8)) - 1)
            global ZF, SF
            ZF = 1 if new == 0 else 0
            SF = 1 if (new & (1 << (size*8-1))) else 0
            set_mem(d[1], E, size, new)
        return None

    if m == 'shl' or m == 'sal':
        d = get_operand(ops[0], E)
        s = get_operand(ops[1], E)
        size = size_of(ops[0])
        if s[0] == 'reg': count = E[s[1]] & 0xff
        elif s[0] == 'imm': count = s[1] & 0xff
        else:
            count = ld_mem(mem_addr(s[1], E), 1) & 0xff
        if d[0] == 'reg':
            cur = E[d[1]]
            new = (cur << count) & 0xffffffff
            # CF = shift source bit (bit count possibly)
            global CF
            CF = 1 if cur & (1 << ((count - 1) % 32)) else 0 if count > 0 else 0
            E[d[1]] = new
        elif d[0] == 'mem':
            cur = ld_mem(mem_addr(d[1], E), size)
            new = (cur << count) & 0xffffffff
            set_mem(d[1], E, size, new)
        return None

    if m == 'shr' or m == 'sar':
        d = get_operand(ops[0], E)
        s = get_operand(ops[1], E)
        size = size_of(ops[0])
        if s[0] == 'reg': count = E[s[1]] & 0xff
        elif s[0] == 'imm': count = s[1] & 0xff
        else:
            count = ld_mem(mem_addr(s[1], E), 1) & 0xff
        if d[0] == 'reg':
            cur = E[d[1]]
            new = (cur >> count) & 0xffffffff
            global CF
            if count > 0 and count <= 32:
                CF = 1 if cur & (1 << (count - 1)) else 0
            else:
                CF = 0
            E[d[1]] = new
        elif d[0] == 'mem':
            cur = ld_mem(mem_addr(d[1], E), size)
            new = (cur >> count) & 0xffffffff
            set_mem(d[1], E, size, new)
        return None

    if m == 'cmp':
        d = get_operand(ops[0], E)
        s = get_operand(ops[1], E)
        size = size_of(ops[0])
        if d[0] == 'reg': cur = E[d[1]]
        elif d[0] == 'mem': cur = ld_mem(mem_addr(d[1], E), size)
        if s[0] == 'reg': v = E[s[1]]
        elif s[0] == 'mem': v = ld_mem(mem_addr(s[1], E), size)
        elif s[0] == 'imm': v = s[1]
        set_flags_sub(cur, v)
        return None

    if m == 'test':
        d = get_operand(ops[0], E)
        s = get_operand(ops[1], E)
        size = size_of(ops[0])
        if d[0] == 'reg': cur = E[d[1]]
        elif d[0] == 'mem': cur = ld_mem(mem_addr(d[1], E), size)
        if s[0] == 'reg': v = E[s[1]]
        elif s[0] == 'mem': v = ld_mem(mem_addr(s[1], E), size)
        elif s[0] == 'imm': v = s[1]
        new = cur & v
        global ZF, SF
        ZF = 1 if new == 0 else 0
        SF = 1 if (new & 0x80000000) else 0
        # test does NOT set CF/OF
        return None

    if m == 'div':
        # div reg — EDX:EAX / reg → EAX = quotient, EDX = remainder
        s = get_operand(ops[0], E)
        if s[0] == 'reg':
            v = E[s[1]]
        elif s[0] == 'mem':
            v = ld_mem(mem_addr(s[1], E), 4)
        elif s[0] == 'imm':
            v = s[1]
        dividend = (E[2] << 32) | E[0]
        E[0] = (dividend // v) & 0xffffffff if v else 0
        E[2] = (dividend % v) & 0xffffffff if v else 0
        return None

    if m == 'jmp':
        return ('JMP', parse_imm(ops[0]))

    if m in ('jae','ja','jbe','je','jne','jb','jnb','jnc'):
        target = parse_imm(ops[0])
        if m == 'jae': take = (CF == 0)
        elif m == 'ja': take = (CF == 0 and ZF == 0)
        elif m == 'jbe': take = (CF == 1 or ZF == 1)
        elif m == 'je': take = (ZF == 1)
        elif m == 'jne': take = (ZF == 0)
        elif m == 'jb': take = (CF == 1)
        elif m == 'jnb' or m == 'jnc': take = (CF == 0)
        else: take = False
        if take: return ('JMP', target)
        return None

    raise ValueError('unsupported mnemonic %s' % m)

# ---------------------------------------------------------------- run
def build_address_map(insns):
    return {i['addr']: i for i in insns}

def iter_addresses(insns):
    idx_by_addr = {}
    for k, i in enumerate(insns):
        idx_by_addr[i['addr']] = k
    return idx_by_addr

def run(insns, ctx, bitstream=None, dest_bytes=None, max_steps=10000,
        trace=False, verbose_trace=False, print_state=False):
    global MEM, CF, ZF, SF, OF
    idx_by_addr = iter_addresses(insns)
    addr_set = set(idx_by_addr)

    # memory layout
    #   EBP = 0x80000
    #   context struct (a1[7]) at 0x90000
    #   source buffer at 0x100000 (bitstream)
    #   destination buffer at 0x110000
    CTX_ADDR = 0x90000
    A1_ADDR = 0x91000
    BIT_ADDR = 0x100000
    DEST_ADDR = 0x110000

    # --- synthetic context struct ---
    # the function fills:
    #   CTX[8]  (+0x20) = var_24  (count limit, literal emit)
    #   CTX[9]  (+0x24) = var_40  (repeat count in 3-byte emit)
    #   CTX[10] (+0x28) = var_18  (bytes bound)
    #   CTX[11] (+0x2c) = var_28  (bytes to emit count)
    #   CTX[12] (+0x30) = var_4   (accumulator seed)
    #   CTX[13] (+0x34) = v60     (remaining bits)
    #   CTX[17] (+0x44) = table #1 (literal)
    #   CTX[18] (+0x48) = table #2 (repeat)
    #   CTX[19] (+0x4c) = mask shift (literal)
    #   CTX[20] (+0x50) = mask shift (repeat)
    # --- tables ---
    # We need the tables to be valid addresses. Use 0x120000 and 0x200000.
    TABLE1_ADDR = 0x120000
    TABLE2_ADDR = 0x200000
    # table entry layout: 4-byte dword = (bitcount << 8) | symbol
    # We'll build tables so that ALL indices return (0x04 << 8) | 0x00 = 4-bit, symbol 0.
    # (uniform — just to test control flow)
    n_entries = 2 ** ctx['lit_shift'] if 'lit_shift' in ctx else 16
    for k in range(1024):
        st_mem(TABLE1_ADDR + k*4, 4, (0x04 << 8) | 0x00)
        st_mem(TABLE2_ADDR + k*4, 4, (0x04 << 8) | 0x00)

    forth = ctx.get('remaining_bits', 0x40)
    # context packing (byte writes)
    st_mem(CTX_ADDR + 0x20, 4, ctx.get('var_24', 4))         # CTX[8]
    st_mem(CTX_ADDR + 0x24, 4, ctx.get('var_40', 8))         # CTX[9]
    st_mem(CTX_ADDR + 0x28, 4, ctx.get('var_18', 1))         # CTX[10]
    st_mem(CTX_ADDR + 0x2c, 4, ctx.get('var_28', 2))         # CTX[11]
    st_mem(CTX_ADDR + 0x30, 4, ctx.get('var_4', 0x12345678)) # CTX[12]
    st_mem(CTX_ADDR + 0x34, 4, forth)                        # CTX[13]
    st_mem(CTX_ADDR + 0x44, 4, TABLE1_ADDR)                  # CTX[17]
    st_mem(CTX_ADDR + 0x48, 4, TABLE2_ADDR)                  # CTX[18]
    st_mem(CTX_ADDR + 0x4c, 4, ctx.get('lit_shift', 4))      # CTX[19]
    st_mem(CTX_ADDR + 0x50, 4, ctx.get('rpt_shift', 4))      # CTX[20]

    # --- a1 struct ---
    source_bytes = ctx.get('bitstream', [0x11] * 16)
    dest_size = ctx.get('dest_size', 32)
    st_mem(BIT_ADDR, len(source_bytes), 0)
    for i, b in enumerate(source_bytes):
        MEM[BIT_ADDR + i] = b
    # a1[0] = bitstream pointer
    st_mem(A1_ADDR + 0, 4, BIT_ADDR)
    # a1[1] = source length + 5
    st_mem(A1_ADDR + 4, 4, len(source_bytes) + 5)
    # a1[3] = destination pointer
    st_mem(A1_ADDR + 0xc, 4, DEST_ADDR)
    # a1[4] = destination size + 0x101
    st_mem(A1_ADDR + 0x10, 4, dest_size + 0x101)
    # a1[7] = context struct
    st_mem(A1_ADDR + 0x1c, 4, CTX_ADDR)

    # --- stack/frames ---
    E[4] = ARG_SP
    E[5] = EBP
    E[6] = 0
    E[7] = 0
    E[0] = 0
    E[1] = 0
    E[2] = 0
    E[3] = 0
    global CF, ZF, SF, OF
    CF = 0; ZF = 0; SF = 0; OF = 0

    # args at [ebp + 8] = a1, [ebp + 0xc] = arg_1
    st_mem(EBP + 8, 4, A1_ADDR)
    st_mem(EBP + 0xc, 4, 0)   # will be overwritten by CTX[13] later

    # zero the region below ebp (stack frame)
    for addr in range(ARG_SP, EBP):
        MEM[addr] = 0

    cur_idx = 0
    step = 0
    max_steps = max_steps
    while step < max_steps:
        ins = insns[cur_idx]
        if trace:
            print('step %4d  %08x  %-10s %s' % (step, ins['addr'], ins['mnemonic'], ins['op_str']))
        if trace and print_state:
            print('        EAX=%08x ECX=%08x EDX=%08x EBX=%08x ESI=%08x EDI=%08x CF=%d ZF=%d SF=%d' % (
                E[0], E[1], E[2], E[3], E[6], E[7], CF, ZF, SF))
        result = execute(ins, E)
        if result is None:
            cur_idx += 1
        else:
            kind, value = result
            if kind == 'RET':
                if trace:
                    print('RETN EAX=%08x' % E[0])
                return {
                    'result': 'RET',
                    'eax': E[0],
                    'ebx': E[3],
                    'edi': E[7],
                    'esi': E[6],
                    'step': step,
                    'source_remaining': ld_mem(A1_ADDR + 4, 4),
                    'dest_remaining': ld_mem(A1_ADDR + 0x10, 4),
                    'source_pointer': ld_mem(A1_ADDR + 0, 4),
                    'dest_pointer': ld_mem(A1_ADDR + 0xc, 4),
                    'ctx_12': ld_mem(CTX_ADDR + 0x30, 4),
                    'ctx_13': ld_mem(CTX_ADDR + 0x34, 4),
                    'ctx_0': ld_mem(CTX_ADDR, 4),
                    'ctx_1c': ld_mem(CTX_ADDR + 0x1c, 4),
                }
            elif kind == 'JMP':
                target = value
                if target in idx_by_addr:
                    cur_idx = idx_by_addr[target]
                else:
                    raise ValueError('jump to unknown 0x%x' % target)
        step += 1
        if cur_idx >= len(insns):
            return {'result': 'END', 'step': step}
    return {'result': 'TIMEOUT', 'step': step}


# ---------------------------------------------------------------- main
def main():
    d = json.load(open(DUMP))
    insns = d
    ctx = {
        'bitstream': [0x88, 0x44, 0x22, 0x11, 0x77, 0x55, 0x33, 0x99],
        'dest_size': 32,
        'remaining_bits': 0x60,
        'lit_shift': 4,   # 16 literal entries
        'rpt_shift': 3,   # 8 repeat entries
        'var_24': 2,
        'var_40': 4,
        'var_18': 1,
        'var_28': 2,
        'var_4': 0xABCD,
    }
    res = run(insns, ctx, trace=True, print_state=False)
    print('\n=== Result ===')
    for k, v in res.items():
        print('  %s: %s' % (k, v))
    # show dest buffer (first 64 bytes)
    print('\n=== Destination buffer (first 64 bytes) ===')
    for i in range(0, 64, 8):
        chunk = [MEM[0x110000+i+j] for j in range(8)]
        print('  +%02d: %s' % (i, ' '.join('%02x' % b for b in chunk)))


if __name__ == '__main__':
    main()
