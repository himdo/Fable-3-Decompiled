import io, re

path = "Fable 3/README.md"
with io.open(path, "r", encoding="utf-8", newline="") as f:
    text = f.read()

row = ("| `HeapManagerNamedSlotAcquire` (sub_18FAAF0, 0x18FAAF0 - 0x18FAB52, 98 B) "
       "| 98 | no | [NOT byte-identical] placement-dependent (the four relative `E8` calls to the "
       "identity ctor sub_145D7C0 / `ApplyMasteringProfile` / the `nullsub_124` empty dtor / "
       "`__security_check_cookie`, plus the high-VA `stru_20FC8AC` disp32). The heap manager's "
       "named-slot acquire, replacing the `return out` no-op stub: a **plain stdcall with `retn 8`** "
       "(the out slot + the source path on the stack -- every call site first runs `GetHeapManager` "
       "with the out slot pushed, so the manager lands in ECX and is ignored, the same "
       "decompiler mis-attribution `sub_18FA3E0` has). Under the `MgrCs()` section it takes the "
       "address of the compiler-generated 4-byte temp slot (whose \"ctor\" is the identity "
       "`mov eax, ecx; retn` sub_145D7C0) and runs `ApplyMasteringProfile` (0x145D890) over "
       "`(temp, source, 1)`: that copy-constructs the global GAME-path slot (`dword_1DDC81C`) into "
       "the caller's OUT slot through `RefSharedSlot`, stages the `CApplyMasteringProfile` command "
       "into the audio-comms pool and re-publishes `source` as the new global path. The temp is then "
       "dropped through the `nullsub_124` (0x145D7D0 -- a bare `retn`) empty dtor, so the block "
       "reference `ApplyMasteringProfile` took is **never released** (unlike `LoadApplyMasteringProfile` "
       "sub_18FB930, which decrements and frees it). Returns the OUT slot pointer. Four call sites: "
       "`sub_1_BB1090`'s second entry at 0xBB10A0 (the \"PAUSE_GAME\" 0x1B1A674 slot copied into the "
       "CGUI +0x64 save-game slot), `PausePairMenuCloseStep` (0xBB22BF, the \"GAME\" 0x1B1A680 "
       "re-acquire), `sub_1_D48350` (0xD48377, the record-name slot string) and `GuiInputManagerFlush` "
       "(0xBB177D) -- only the last has a live call site in this port. `engine/gamemain_gui.cpp`; the "
       "`ApplyMasteringProfile` (sub_145D890) wrapper in `engine/gamemain_mastering.cpp` is now "
       "non-static and exported through `gamemain_internal.h`. IDA renamed sub_18FAAF0 -> "
       "`HeapManagerNamedSlotAcquire`. |\n")

lines = text.split("\n")
# find the HeapManagerBucketRelease row and insert after it
idx = None
for i, ln in enumerate(lines):
    if ln.startswith("| `HeapManagerBucketRelease` (sub_18FB5B0"):
        idx = i
        break
assert idx is not None, "anchor row not found"
lines.insert(idx + 1, row.rstrip("\n"))
text = "\n".join(lines)

# fix the stale sub_18FAAE0 references (the function really lives at 0x18FAAF0)
before = text.count("sub_18FAAE0")
text = text.replace("sub_18FAAE0 -> HeapManagerNamedSlotAcquire",
                    "sub_18FAAF0 -> HeapManagerNamedSlotAcquire")
text = text.replace("`HeapManagerNamedSlotAcquire` sub_18FAAE0",
                    "`HeapManagerNamedSlotAcquire` sub_18FAAF0")

# the GuiInputManagerFlush row: the callee is implemented now
old = ("/ `HeapManagerNamedSlotAcquire` sub_18FAAF0 / `HeapManagerBucketRelease` sub_18FB5B0); "
       "the four cheap ones")
new = ("/ `HeapManagerNamedSlotAcquire` sub_18FAAF0 -- NOTE: now implemented, see the "
       "HeapManagerNamedSlotAcquire row below -- / `HeapManagerBucketRelease` sub_18FB5B0); "
       "the four cheap ones")
assert old in text
text = text.replace(old, new)

with io.open(path, "w", encoding="utf-8", newline="") as f:
    f.write(text)

print("renamed refs:", before, "->", text.count("sub_18FAAE0"))
print("inserted row after line", idx + 1)
