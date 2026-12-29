import sys
import idapro

DB = sys.argv[1]
rc = idapro.open_database(DB, run_auto_analysis=False)
print("opened", rc, flush=True)

import ida_funcs, ida_name, idautils, idc, ida_segment

names = [
    "Field12InMenuBand", "TimedEntityWidgetBlockPublish", "HeldEntityLaneGate",
    "RequestInteractingEntityLock", "FieldCSwitchKeyPublish", "WideSlotFormatInt",
    "FieldElementChildNotifyAll", "MultiSourceTextWideRender",
    "TimedEntityRecordGate", "WidgetBlockParticlePublish", "Field3VisibilityPublish",
    "CarryingSlotCrcResolve", "TutorialQueueEraseNode", "PrimitiveTableResize",
    "OwnerEntryEraseRepublish", "FieldObjectLookup", "GetEngineTime",
]
print("DB:", DB)
for k in names:
    ea = ida_name.get_name_ea(0xFFFFFFFFFFFFFFFF, k)
    print("  %-34s %s" % (k, hex(ea) if ea != 0xFFFFFFFFFFFFFFFF else "-"))

# count functions in .text
nsub = 0
ntot = 0
s = ida_segment.get_segm_by_name(".text")
print("seg", hex(s.start_ea), hex(s.end_ea), flush=True)
ea = s.start_ea
while ea < s.end_ea:
    f = ida_funcs.get_func(ea)
    if f and f.start_ea == ea:
        ntot += 1
        if idc.get_func_name(ea).startswith("sub_"):
            nsub += 1
        ea = f.end_ea
    else:
        ea += 1
print("text funcs total=%d  sub_=%d" % (ntot, nsub))

print("closing", flush=True)
idapro.close_database(False)
print("closed", flush=True)
