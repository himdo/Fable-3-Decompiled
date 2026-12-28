# One-off recovery: the live Fable3.exe.i64 failed to open (IDA internal error
# 1228), so Fable3.exe.i64 was restored from the 2026-12-26 22:22 snapshot and
# every "IDA renamed X -> Y" record in the source tree is replayed here to
# bring the database's function names back up to date.
import json
import sys
import traceback
import ida_name
import idc

LOG = open(r'D:\projects\hacking\Windows\Fable 3\Fable 3 Decomp Project\_replay_renames.log', 'w')


def say(*a):
    print(*a, file=LOG)
    LOG.flush()


PAIRS = json.load(open(r'D:\projects\hacking\Windows\Fable 3\Fable 3 Decomp Project\_rename_pairs_all.json'))

applied = []
skipped_same = []
collisions = []
missing = []
errors = []

for old in sorted(PAIRS):
    new = PAIRS[old][-1]
    try:
        say('TRY %s -> %s' % (old, new))
        if old.startswith('0x'):
            ea = int(old, 16)
        else:
            ea = idc.get_name_ea_simple(old)
            if ea == idc.BADADDR:
                missing.append(old)
                continue
        cur = ida_name.get_name(ea)
        if cur == new:
            skipped_same.append(old)
            continue
        occupant = idc.get_name_ea_simple(new)
        if occupant != idc.BADADDR:
            collisions.append((old, new, hex(ea), hex(occupant)))
            continue
        ida_name.set_name(ea, new, ida_name.SN_FORCE)
        applied.append((old, new, hex(ea)))
    except BaseException:
        errors.append((old, traceback.format_exc().strip().splitlines()[-1]))

say('applied=%d skipped_same=%d collisions=%d missing=%d errors=%d' % (
    len(applied), len(skipped_same), len(collisions), len(missing), len(errors)))
say('--- collisions ---')
for c in collisions[:80]:
    say('  %s -> %s  ea=%s occupant=%s' % c)
say('--- missing (no such name in db) ---')
for m in missing[:150]:
    say('  %s' % m)
say('--- errors ---')
for e in errors[:40]:
    say('  %s : %s' % e)
say('--- applied ---')
for a in applied[:400]:
    say('  %s -> %s  ea=%s' % a)
say('DONE')
LOG.close()
