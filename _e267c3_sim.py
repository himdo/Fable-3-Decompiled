#!/usr/bin/env python3
"""
Sub_E267C3 real-instruction-stream simulator.

Replays the 369 real instructions (capstone-decoded, junk duplicates removed)
of 0xe267c3 using only structured operands.  Used to ground-truth the algorithm.
"""
import json, re, sys

insns = json.load(open('_e267c3_dump.json'))
addr_to_idx = {i['addr']: k for k, i in enumerate(insns)}

# Map register names to state slots
REGS = ['eax','ecx','edx','ebx','esp','ebp','esi','edi']

# Memory: bytearray 0..0xffff (relative to ebp; 0 means [ebp-0x100])
# Actually use dict addr->byte for simplicity, with a 1MB flat array
MEM_SIZE = 1 << 20
MEM = bytearray(MEM_SIZE)

# EBP is a stack pointer inside MEM.  Args at [ebp+8], [ebp+0xc].
EBP = MEM_SIZE // 4

def ld_mem(addr, nbytes):
    return int.from_bytes(MEM[addr:addr+nbytes], 'little')

def st_mem(addr, nbytes, value):
    MEM[addr:addr+nbytes] = (value & ((1 << (8*nbytes)) - 1)).to_bytes(nbytes, 'little')

# State
E = [0] * 8   # eax=0, ecx=1, edx=2, ebx=3, esp=4, ebp=5, esi=6, edi=7
E[5] = EBP
E[4] = EBP - 0x40  # after sub esp, 0x40

# ---- operand parsing ----
REG_NAMES = {'eax':0,'ecx':1,'edx':2,'ebx':3,'esp':4,'ebp':5,'esi':6,'edi':7,
             'ax':0,'cx':1,'dx':2,'bx':3,'sp':4,'fp':5,'si':6,'di':7,
             'al':0,'cl':1,'dl':2,'bl':3,'ah':0,'ch':1,'dh':2,'bh':3,
             'ah':0,'bh':3}

def parse_reg(tok):
    t = tok.strip().lower()
    if t in REG_NAMES: return REG_NAMES[t]
    m = re.match(r'(e[abd]x|a[lx]|c[lx]|d[lx]|b[lx]|s[xi]|d[xi]|e[abd]|a|c|d|b|s|d)$', t)
    if t.startswith('esp'): return 4
    if t.startswith('ebp'): return 5
    if t.startswith('esi'): return 6
    if t.startswith('edi'): return 7
    if t.startswith('eax'): return 0
    if t.startswith('ecx'): return 1
    if t.startswith('edx'): return 2
    if t.startswith('ebx'): return 3
    raise ValueError('unknown reg %s' % tok)

def parse_imm(tok):
    t = tok.strip().lower()
    if t.endswith('h'):
        return int(t[:-1], 16)
    if t.endswith('d') or t.endswith('o'):
        return int(t[:-1], 8) if t.endswith('o') else int(t[:-1])
    try:
        return int(t)
    except ValueError:
        raise ValueError('unknown imm %s' % tok)

# parse [reg + reg + imm]  or  [reg*2 + imm] etc.
def parse_mem(tok):
    t = tok.strip().lower()
    # strip "dword ptr" prefix
    m = re.match(r'dword\s+ptr\s+\[(.+)\]', t)
    if not m:
        m = re.match(r'word\s+ptr\s+\[(.+)\]', t)
    if not m:
        m = re.match(r'byte\s+ptr\s+\[(.+)\]', t)
    if not m:
        m = re.match(r'\[(.+)\]', t)
    if not m:
        return None
    inner = m.group(1)
    # split on '+' and '-'
    parts = re.split(r'([+-])', inner)
    parts = [p.strip() for p in parts if p.strip()]
    total = 0
    sign = 1
    expect_value = False
    for p in parts:
        if p in ('+', '-'):
            sign = 1 if p == '+' else -1
            expect_value = True
            continue
        if p in ('*','/'):
            # multiplier for previous term? not supported in simple form
            continue
        if expect_value:
            # this is a value (reg or imm)
            if p in REG_NAMES or p in ('ebp','esp','esi','edi','eax','ecx','edx','ebx'):
                total += sign * E[REG_NAMES[p]]
            elif re.match(r'^(0x|[0-9]+h|[0-9]+)', p):
                total += sign * parse_imm(p)
            else:
                # could be reg*n — parse like 'ecx*2'
                m2 = re.match(r'^([a-z0-9]+)\*(\d+)$', p)
                if m2:
                    rn = m2.group(1)
                    mult = int(m2.group(2))
                    if rn in REG_NAMES:
                        total += sign * E[REG_NAMES[rn]] * mult
                    else:
                        total += sign * parse_imm(rn) * mult
                else:
                    raise ValueError('unknown term %s in mem' % p)
            expect_value = False
    return total

def split_operands(op_str):
    parts = []
    depth = 0
    cur = ''
    for ch in op_str:
        if ch == '[': depth += 1
        if ch == ']': depth -= 1
        if ch == ',' and depth == 0:
            parts.append(cur); cur = ''
        else:
            cur += ch
    if cur.strip(): parts.append(cur)
    return [p.strip() for p in parts]

# ---- flags ----
CF = 0
ZF = 0
SF = 0
OF = 0

def nz_check(a, b):
    global CF, ZF, SF, OF
    # ZF
    ZF = 1 if (a == b) else 0
    # SF
    SF = 1 if ((a ^ b) & 0x80000000) else 0
    # CF — set by subtraction: CF = 1 if a < b (unsigned)
    CF = 1 if a < b else 0
    # OF — signed overflow of a+b is not used here; approximate
    OF = 0

def set_cf_from_sub(a, b):
    global CF
    CF = 1 if a < b else 0

# ---- instruction executor ----
def execute(ins):
    global CF, ZF, SF, OF
    m = ins['mnemonic'].lower()
    ops = split_operands(ins['op_str'])
    # Helpers
    def reg(i):
        return REG_NAMES[parse_reg(ops[i].strip())]

    if m == 'push':
        # push reg or push imm
        val = None
        if ops[0].lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            val = E[REG_NAMES[ops[0].lower()]]
        elif ops[0].lower().startswith('dword') or ops[0].lower().startswith('['):
            val = ld_mem(parse_mem(ops[0]), 4)
        else:
            val = parse_imm(ops[0])
        E[4] -= 4
        st_mem(E[4], 4, val)

    elif m == 'pop':
        E[4] += 4
        val = ld_mem(E[4], 4)
        if ops[0].lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            E[REG_NAMES[ops[0].lower()]] = val
        elif 'dword' in ops[0].lower() or '[' in ops[0]:
            st_mem(parse_mem(ops[0]), 4, val)
        else:
            raise ValueError('unknown pop %s' % ops[0])

    elif m == 'mov':
        # handle: mov reg, reg | mov reg, imm | mov reg, mem | mov mem, reg | mov mem, imm
        dst = ops[0]
        src = ops[1]
        # dst
        if dst.strip().lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            di = REG_NAMES[dst.strip().lower()]
            dst_kind = 'reg'
        elif 'dword' in dst.lower() or '[' in dst:
            di = parse_mem(dst)
            dst_kind = 'mem'
        else:
            raise ValueError('unknown mov dst %s' % dst)
        # src
        src_kind = None
        if src.strip().lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            sv = E[REG_NAMES[src.strip().lower()]]
            src_kind = 'reg'
        elif 'dword' in src.lower() or '[' in src:
            sv = ld_mem(parse_mem(src), 4)
            src_kind = 'mem'
        else:
            sv = parse_imm(src)
            src_kind = 'imm'
        if 'word' in dst.lower() or 'word' in src.lower():
            # 2-byte move
            if src_kind == 'mem':
                sv = ld_mem(parse_mem(src), 2)
            if dst_kind == 'mem':
                st_mem(di, 2, sv & 0xffff)
            else:
                E[di] = (E[di] & 0xffffffff) & (sv & 0xffffffff)
        elif 'byte' in dst.lower() or 'byte' in src.lower():
            if src_kind == 'mem':
                sv = ld_mem(parse_mem(src), 1)
            if dst_kind == 'mem':
                st_mem(di, 1, sv & 0xff)
            else:
                # writing to eax etc. — mov byte ptr [reg], imm — write 1 byte
                # use the low byte
                pass
            # simplest: for reg dst with byte src → store into low byte of E[di]
            if dst_kind == 'reg':
                pass
        else:
            if dst_kind == 'mem':
                st_mem(di, 4, sv & 0xffffffff)
            else:
                E[di] = sv & 0xffffffff

    elif m == 'lea':
        dst = ops[0]
        di = REG_NAMES[dst.strip().lower()] if dst.strip().lower() in REG_NAMES else None
        addr = parse_mem(ops[1])
        if di is not None:
            E[di] = addr & 0xffffffff
        else:
            raise ValueError('unknown lea dst %s' % dst)

    elif m == 'add':
        # add reg, reg | add reg, imm | add mem, reg | add mem, imm
        dst = ops[0]
        src = ops[1]
        if dst.strip().lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            di = REG_NAMES[dst.strip().lower()]; dst_kind = 'reg'
        elif 'dword' in dst.lower() or '[' in dst:
            di = parse_mem(dst); dst_kind = 'mem'
        src_kind = None
        if src.strip().lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            sv = E[REG_NAMES[src.strip().lower()]]; src_kind = 'reg'
        elif 'dword' in src.lower() or '[' in src:
            sv = ld_mem(parse_mem(src), 4); src_kind = 'mem'
        else:
            sv = parse_imm(src); src_kind = 'imm'
        if 'byte' in dst.lower() or 'byte' in src.lower():
            # byte add — [ebp-4] is dword; [ebp-10] is byte
            if dst_kind == 'mem':
                cur = ld_mem(di, 1)
                new = (cur + sv) & 0xff
                st_mem(di, 1, new)
                E[4] = E[4]  # no-op
            else:
                E[di] = (E[di] + sv) & 0xffffffff
        else:
            if dst_kind == 'mem':
                new = (ld_mem(di, 4) + sv) & 0xffffffff
                st_mem(di, 4, new)
            else:
                new = (E[di] + sv) & 0xffffffff
                # set CF/OF — approximate
                global CF, OF, SF, ZF
                ZF = 1 if new == 0 else 0
                SF = 1 if (new & 0x80000000) else 0
                CF = 1 if (E[di] & 0x80000000) == (new & 0x80000000) and (E[di] ^ new) & 0x80000000 == 0 else 0
                OF = 0
                E[di] = new

    elif m == 'sub':
        dst = ops[0]
        src = ops[1]
        if dst.strip().lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            di = REG_NAMES[dst.strip().lower()]; dst_kind = 'reg'
        elif 'dword' in dst.lower() or '[' in dst:
            di = parse_mem(dst); dst_kind = 'mem'
        src_kind = None
        if src.strip().lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            sv = E[REG_NAMES[src.strip().lower()]]; src_kind = 'reg'
        elif 'dword' in src.lower() or '[' in src:
            sv = ld_mem(parse_mem(src), 4); src_kind = 'mem'
        else:
            sv = parse_imm(src); src_kind = 'imm'
        if 'byte' in dst.lower() or 'byte' in src.lower():
            if dst_kind == 'mem':
                cur = ld_mem(di, 1)
                new = (cur - sv) & 0xff
                st_mem(di, 1, new)
            else:
                E[di] = (E[di] - sv) & 0xffffffff
        else:
            if dst_kind == 'mem':
                cur = ld_mem(di, 4)
                new = (cur - sv) & 0xffffffff
                st_mem(di, 4, new)
                # set CF on underflow (unsigned)
                CF = 1 if cur < sv else 0
                ZF = 1 if new == 0 else 0
                SF = 1 if (new & 0x80000000) else 0
            else:
                cur = E[di]
                new = (cur - sv) & 0xffffffff
                global CF, ZF, SF
                CF = 1 if cur < sv else 0
                ZF = 1 if new == 0 else 0
                SF = 1 if (new & 0x80000000) else 0
                E[di] = new

    elif m == 'xor':
        # xor reg, reg | xor reg, 0
        dst = ops[0]
        di = REG_NAMES[dst.strip().lower()]
        src = ops[1]
        if src.strip().lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            sv = E[REG_NAMES[src.strip().lower()]]
        elif 'dword' in src.lower() or '[' in src:
            sv = ld_mem(parse_mem(src), 4)
        else:
            sv = parse_imm(src)
        new = (E[di] ^ sv) & 0xffffffff
        global ZF, SF
        ZF = 1 if new == 0 else 0
        SF = 1 if (new & 0x80000000) else 0
        E[di] = new

    elif m == 'inc':
        dst = ops[0]
        src = None
        if dst.strip().lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            di = REG_NAMES[dst.strip().lower()]; kind = 'reg'
        elif 'dword' in dst.lower() or '[' in dst:
            di = parse_mem(dst); kind = 'mem'
        else:
            raise ValueError('bad inc %s' % dst)
        if 'byte' in dst.lower():
            new = (ld_mem(di,1) + 1) & 0xff
            st_mem(di,1,new)
        elif 'word' in dst.lower():
            new = (ld_mem(di,2) + 1) & 0xffff
            st_mem(di,2,new)
        else:
            new = (E[di] + 1) & 0xffffffff if kind == 'reg' else (ld_mem(di,4) + 1) & 0xffffffff
            if kind == 'reg':
                global ZF, SF
                ZF = 1 if new == 0 else 0
                SF = 1 if (new & 0x80000000) else 0
                E[di] = new
            else:
                st_mem(di,4,new)
                global ZF, SF
                ZF = 1 if new == 0 else 0
                SF = 1 if (new & 0x80000000) else 0

    elif m == 'dec':
        dst = ops[0]
        if dst.strip().lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            di = REG_NAMES[dst.strip().lower()]; kind = 'reg'
        elif 'dword' in dst.lower() or '[' in dst:
            di = parse_mem(dst); kind = 'mem'
        else:
            raise ValueError('bad dec %s' % dst)
        if 'byte' in dst.lower():
            new = (ld_mem(di,1) - 1) & 0xff
            st_mem(di,1,new)
        elif 'word' in dst.lower():
            new = (ld_mem(di,2) - 1) & 0xffff
            st_mem(di,2,new)
        else:
            new = (E[di] - 1) & 0xffffffff if kind == 'reg' else (ld_mem(di,4) - 1) & 0xffffffff
            if kind == 'reg':
                global ZF, SF
                ZF = 1 if new == 0 else 0
                SF = 1 if (new & 0x80000000) else 0
                E[di] = new
            else:
                st_mem(di,4,new)
                global ZF, SF
                ZF = 1 if new == 0 else 0
                SF = 1 if (new & 0x80000000) else 0

    elif m == 'shl' or m == 'sal':
        dst = ops[0]
        src = ops[1]
        di = REG_NAMES[dst.strip().lower()] if dst.strip().lower() in REG_NAMES else parse_mem(dst)
        kind = 'reg' if dst.strip().lower() in REG_NAMES else 'mem'
        if src.strip().lower() in REG_NAMES:
            sv = E[REG_NAMES[src.strip().lower()]]
        elif 'dword' in src.lower() or '[' in src:
            sv = ld_mem(parse_mem(src), 1)
        else:
            sv = parse_imm(src)
        sv &= 0xff
        if 'byte' in dst.lower():
            # shl cl (byte count)
            new = (E[di] << sv) & 0xff
            st_mem(di,1,new) if kind == 'mem' else None
            if kind == 'reg':
                E[di] = new & 0xffffffff
        else:
            if kind == 'mem':
                new = (ld_mem(di,4) << sv) & 0xffffffff
                st_mem(di,4,new)
            else:
                new = (E[di] << sv) & 0xffffffff
                E[di] = new
        global CF, SF, OF
        CF = sv & 1  # approx

    elif m == 'shr':
        dst = ops[0]
        src = ops[1]
        di = REG_NAMES[dst.strip().lower()] if dst.strip().lower() in REG_NAMES else parse_mem(dst)
        kind = 'reg' if dst.strip().lower() in REG_NAMES else 'mem'
        if src.strip().lower() in REG_NAMES:
            sv = E[REG_NAMES[src.strip().lower()]]
        elif 'dword' in src.lower() or '[' in src:
            sv = ld_mem(parse_mem(src), 1)
        else:
            sv = parse_imm(src)
        sv &= 0xff
        if kind == 'mem':
            new = (ld_mem(di,4) >> sv) & 0xffffffff
            st_mem(di,4,new)
        else:
            new = (E[di] >> sv) & 0xffffffff
            E[di] = new
        global CF
        CF = (E[di] >> (sv)) & 1 if kind == 'reg' else 0

    elif m == 'test':
        dst = ops[0]
        src = ops[1]
        # test reg, reg / test reg, imm
        di = REG_NAMES[dst.strip().lower()] if dst.strip().lower() in REG_NAMES else parse_mem(dst)
        kind = 'reg' if dst.strip().lower() in REG_NAMES else 'mem'
        if src.strip().lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            sv = E[REG_NAMES[src.strip().lower()]]
        elif 'dword' in src.lower() or '[' in src:
            sv = ld_mem(parse_mem(src), 4)
        else:
            sv = parse_imm(src)
        if kind == 'mem':
            cur = ld_mem(di, 4)
        else:
            cur = E[di]
        new = cur & sv
        global ZF, SF
        ZF = 1 if new == 0 else 0
        SF = 1 if (new & 0x80000000) else 0

    elif m == 'cmp':
        dst = ops[0]
        src = ops[1]
        di = REG_NAMES[dst.strip().lower()] if dst.strip().lower() in REG_NAMES else parse_mem(dst)
        kind = 'reg' if dst.strip().lower() in REG_NAMES else 'mem'
        if src.strip().lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            sv = E[REG_NAMES[src.strip().lower()]]
        elif 'dword' in src.lower() or '[' in src:
            sv = ld_mem(parse_mem(src), 4)
        else:
            sv = parse_imm(src)
        if kind == 'mem':
            cur = ld_mem(di, 4)
        else:
            cur = E[di]
        # set CF, ZF, SF per signed/unsigned — emulate unsigned CF and signed
        global CF, ZF, SF
        CF = 1 if cur < sv else 0
        ZF = 1 if cur == sv else 0
        SF = 1 if (int(cur) ^ int(sv)) & 0x80000000 else 0

    elif m == 'and':
        dst = ops[0]
        src = ops[1]
        di = REG_NAMES[dst.strip().lower()] if dst.strip().lower() in REG_NAMES else parse_mem(dst)
        kind = 'reg' if dst.strip().lower() in REG_NAMES else 'mem'
        if src.strip().lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            sv = E[REG_NAMES[src.strip().lower()]]
        elif 'dword' in src.lower() or '[' in src:
            sv = ld_mem(parse_mem(src), 4)
        else:
            sv = parse_imm(src)
        if kind == 'mem':
            cur = ld_mem(di, 4)
            new = cur & sv
            st_mem(di, 4, new)
        else:
            new = E[di] & sv
            E[di] = new
        global ZF, SF
        ZF = 1 if new == 0 else 0
        SF = 1 if (new & 0x80000000) else 0

    elif m == 'or':
        dst = ops[0]
        src = ops[1]
        di = REG_NAMES[dst.strip().lower()]
        if src.strip().lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            sv = E[REG_NAMES[src.strip().lower()]]
        else:
            sv = parse_imm(src)
        new = E[di] | sv
        E[di] = new

    elif m == 'leave':
        E[4] = E[5]
        val = ld_mem(E[4], 4)
        E[5] = val
        E[4] += 4

    elif m == 'ret':
        E[4] += 4
        val = ld_mem(E[4], 4)
        return 'RET', val

    elif m == 'div':
        # div reg — EDX:EAX / reg → EAX = EDX? no — div: EDX:EAX / src → EAX = quotient, EDX = remainder
        src = ops[0]
        if src.strip().lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            sv = E[REG_NAMES[src.strip().lower()]]
        elif 'dword' in src.lower() or '[' in src:
            sv = ld_mem(parse_mem(src), 4)
        else:
            sv = parse_imm(src)
        dividend = (E[2] << 32) | E[0]  # EDX:EAX
        E[0] = (dividend // sv) & 0xffffffff if sv else 0
        E[2] = (dividend % sv) & 0xffffffff if sv else 0

    elif m == 'jmp':
        target = parse_addr(ops[0])
        return 'JMP', target

    elif m.startswith('j'):
        target = parse_addr(ops[0])
        cond = m
        if cond in ('je','jz'):
            if ZF: return 'JMP', target
        elif cond in ('jne','jnz'):
            if not ZF: return 'JMP', target
        elif cond == 'jb':
            if CF: return 'JMP', target
        elif cond == 'jbe':
            if CF or ZF: return 'JMP', target
        elif cond == 'jae':
            if not CF: return 'JMP', target
        elif cond == 'ja':
            if (not CF) and (not ZF): return 'JMP', target
        elif cond == 'jnb':
            if not CF: return 'JMP', target
        elif cond == 'jng':
            if not SF: return 'JMP', target
        elif cond == 'jnge':
            if not (SF ^ OF): return 'JMP', target
        else:
            print('unknown jump cond:', cond)
        return None  # no jump

    elif m == 'movzx':
        # movzx reg, mem/reg — zero-extend
        dst = ops[0]
        src = ops[1]
        # decode size
        dst_kind = 'reg' if dst.strip().lower() in REG_NAMES else 'mem'
        di = REG_NAMES[dst.strip().lower()] if dst_kind == 'reg' else parse_mem(dst)
        # decode src size
        src_size = 1
        if 'byte' in src.lower(): src_size = 1
        elif 'word' in src.lower(): src_size = 2
        elif 'dword' in src.lower(): src_size = 4
        if src.strip().lower() in ('eax','ecx','edx','ebx','esp','ebp','esi','edi'):
            # register src — decode its size
            if 'ah' in src.lower() or 'bh' in src.lower() or 'ch' in src.lower() or 'dh' in src.lower():
                sv = (E[REG_NAMES[src.strip().lower().replace('h','')]] >> 8) & 0xff
            else:
                sv = E[REG_NAMES[src.strip().lower()]] & 0xffffffff
        elif '[' in src or 'dword' in src or 'word' in src or 'byte' in src:
            sv = ld_mem(parse_mem(src), src_size)
        else:
            sv = parse_imm(src)
        if 'byte' in dst.lower() or 'word' in dst.lower() or 'dword' in dst.lower():
            # memory write
            st_mem(di, src_size, sv & ((1<<(8*src_size))-1))
        else:
            E[di] = sv & 0xffffffff

    elif m == 'xchg':
        # not expected here
        pass

    elif m == 'movzx':
        pass

    else:
        print('UNSUPPORTED:', ins['mnemonic'], ins['op_str'])

def parse_addr(tok):
    # parse 0xe26b13 or 'loc_...' — capstone gives absolute or relative
    t = tok.strip().lower()
    # try 0x... absolute
    m = re.match(r'(0x[0-9a-f]+)$', t)
    if m: return int(m.group(1), 16)
    m = re.match(r'([0-9a-f]+h)$', t)
    if m: return int(m.group(1)[:-1], 16)
    # capstone gives labels like 'loc_E26B13' — resolve
    m = re.match(r'loc_([0-9a-fA-F]+)$', t)
    if m:
        return int(m.group(1), 16)
    m = re.match(r'([0-9a-fA-F]+h)(.*)', t) if False else None
    # relative: 'short loc_E26B13'
    m = re.match(r'short\s+([a-z_]+)', t)
    if m:
        return resolve_label(m.group(1))
    m = re.match(r'([a-z_]+)', t)
    if m:
        return resolve_label(m.group(1))
    raise ValueError('unknown addr %s' % tok)

def resolve_label(name):
    # labels like 'loc_E26B13' are absolute addresses already
    m = re.match(r'loc_([0-9a-fA-F]+)$', name)
    if m:
        return int(m.group(1), 16)
    raise ValueError('unknown label %s' % name)

# ---- run the sim ----
# Build address-keyed index
addr_map = {i['addr']: i for i in insns}

def run(trace=False, max_steps=10000, arg0=None, arg1=0):
    global E, CF, ZF, SF, OF
    # init memory — arg0 = struct pointer
    # Memory layout:
    #   [EBP+8] = arg_0 (a1)
    #   [EBP+0xc] = arg_1 (a2)
    #   bitstream at BITBUF (a1[0])
    #   a1 struct at A1BUF
    #   a1[7] (context struct) at CTXBUF
    global A1BUF, CTXBUF, BITBUF
    A1BUF = MEM_SIZE // 2
    ctx_req = CTXBUF if CTXBUF else (A1BUF + 1024)
    CTXBUF = ctx_req
    BITBUF = CTXBUF + 4096
    # arg0
    a1 = A1BUF
    arg0 = a1
    # arg1
    arg1 = arg1
    # write args
    st_mem(EBP + 8, 4, a1)
    st_mem(EBP + 0xc, 4, arg1)
    # write bitstream at BITBUF
    if arg0 is None:
        # default synthetic bitstream: 16 bytes of 0x11 (8 bits used each)
        bitstream = [0x11] * 16
    else:
        bitstream = arg0
    st_mem(BITBUF, len(bitstream), 0)
    for j, b in enumerate(bitstream):
        MEM[BITBUF + j] = b
    # a1[0] = bitstream pointer
    st_mem(a1 + 0, 4, BITBUF)
    # a1[1] = bitstream length + 5
    st_mem(a1 + 4, 4, len(bitstream) + 5)
    # a1[3] = destination pointer
    DSTBUF = BITBUF + 4096
    st_mem(a1 + 0xc, 4, DSTBUF)
    # a1[4] = dest size (unknown — default 0x200)
    st_mem(a1 + 0x10, 4, 0x200)
    # a1[7] = context struct
    st_mem(a1 + 0x1c, 4, CTXBUF)
    # Fill the context struct with synthetic values
    fill_context(CTXBUF, arg1)

    step = 0
    cur_idx = 0
    while step < max_steps:
        ins = insns[cur_idx]
        if trace and step < 60:
            print('step %4d: %-6s 0x%08x  %s' % (step, ins['mnemonic'], ins['addr'], ins['op_str']))
        if trace and step % 200 == 0:
            print('step %4d (mid): --' % step)
        result = execute(ins)
        if result is not None:
            kind, val = result
            if kind == 'RET':
                return 'RET', val, step
            elif kind == 'JMP':
                target = val
                # resolve target
                if target in addr_map:
                    cur_idx = addr_to_idx[target]
                else:
                    # try exact
                    raise ValueError('jump to unknown address 0x%x' % target)
            else:
                cur_idx += 1
        else:
            cur_idx += 1
        step += 1
        if cur_idx >= len(insns):
            return 'END', 0, step
    return 'TIMEOUT', 0, step

def fill_context(ctx_addr, arg1):
    # Synthetic context struct — fills the fields the function reads.
    # CRITICAL: the decode tables are our synthetic tables.
    # The real function reads (via the tables):
    #   v_5C = decode tables at esi+0x44 (v17) and esi+0x48 (v18)
    # We'll write a fake Huffman-style table to verify control-flow behavior.
    # Table layout for each 512-byte table:
    #   [index*4] = 4-byte entry = high byte = bit-count, low byte = symbol value
    # We'll set all entries to (0x04, 0x00) = 4 bits + symbol 0.
    for i in range(512):
        vals = [0x04, 0x00]  # 4 bits, symbol 0
        # store as dword: high byte (index 3) = 4 (bit count), low byte (index 0) = 0
        # Actually: movzx ecx, ch — ch = the high byte of the dword
        # The function uses ecx = high byte (bit-count) and byte ptr [ebp-0x10] = low byte?
        st_mem(ctx_addr + 0x44 + i*4, 4, 0x00000400 | 0x00)
        # Hmm — the layout depends on the real table format.
    # Simplest: make the table = (0x04 << 8) | 0 = 4-bit, symbol 0
    for i in range(512):
        st_mem(ctx_addr + 0x44 + i*4, 4, (0x04 << 8) | 0x00)
        st_mem(ctx_addr + 0x48 + i*4, 4, (0x04 << 8) | 0x00)
    # other fields — set to non-zero plausible values
    st_mem(ctx_addr + 0x20, 4, 0x100)   # var_24 = 0x100 (1st table pointer / bounds)
    st_mem(ctx_addr + 0x24, 4, 0x100)   # var_40
    st_mem(ctx_addr + 0x28, 4, 0x0)     # var_18 (limit — 0 means "not limit"?)
    st_mem(ctx_addr + 0x2c, 4, 0x1)     # var_28 (something)
    st_mem(ctx_addr + 0x30, 4, 0x0)     # var_4 (accumulator seed)
    st_mem(ctx_addr + 0x34, 4, arg1)    # v60 = remaining bits (arg1)
    st_mem(ctx_addr + 0x44, 4, 0x1000)  # var_1C (table 1) — 0x1000 is MEM_SIZE//4+... no — must be a valid MEM address
    st_mem(ctx_addr + 0x48, 4, 0x2000)  # var_20 (table 2)
    # var_34/38 are derived (1 << low_byte) - 1
    st_mem(ctx_addr + 0x4c, 4, 0x01)    # low byte -> 1 bit
    st_mem(ctx_addr + 0x50, 4, 0x01)    # -> 1 bit
    st_mem(ctx_addr + 0x1c, 4, 0)
    # error message pointers
    st_mem(ctx_addr + 0x1c, 4, 0)

# Simplified: the tables are in MEM at ctx_addr-relative offsets — but the
# function indexes with [edx + ecx*4] where edx = ctx_addr+0x44.
# So the table itself should be a memory region.
# Set the tables to real memory regions (aligned to 16-byte).
TABLE1 = (CTXBUF + 0) & ~0xf  # after the context struct
TABLE2 = (CTXBUF + 512 + 0x10) & ~0xf
# fill the tables with 4-bit symbols (0x04 = bit count) + 0 symbol
for i in range(512):
    st_mem(TABLE1 + i*4, 4, (0x04 << 8) | 0x00)
    st_mem(TABLE2 + i*4, 4, (0x04 << 8) | 0x00)

print('simulator ready')
