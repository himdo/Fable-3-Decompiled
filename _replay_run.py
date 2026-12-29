def run(db):
    import json, idc, ida_name
    PAIRS = json.load(open(r'D:\projects\hacking\Windows\Fable 3\Fable 3 Decomp Project\_rename_pairs_merged.json'))
    applied=[]; same=0; collide=[]; missing=[]
    for oldk in sorted(PAIRS):
        new = PAIRS[oldk]
        if oldk.startswith('0x'):
            ea = int(oldk,16)
        else:
            ea = idc.get_name_ea_simple(oldk)
            if ea == idc.BADADDR:
                missing.append(oldk); continue
        cur = ida_name.get_name(ea)
        if cur == new:
            same += 1; continue
        occ = idc.get_name_ea_simple(new)
        if occ != idc.BADADDR and occ != ea:
            collide.append((oldk,new,hex(ea),hex(occ))); continue
        ida_name.set_name(ea, new, ida_name.SN_FORCE)
        applied.append((oldk,new,hex(ea)))
    return "applied=%d same=%d collide=%d missing=%d\nMISSING:%s\nCOLLIDE:%s" % (
        len(applied), same, len(collide), len(missing), missing[:40], collide[:20])
