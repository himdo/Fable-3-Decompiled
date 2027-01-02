(sub_19E25B0 0x19E25C0 has left the list -- it is `GuiMistSpriteRefresh`
0x19E25C0 (0x19E25C0 - 0x19E260D, 77 bytes), the mist-instance record refresh --
the deferred / direct twin of `KoreFinishMistInstance` that `GuiMistSpriteCreate`
pairs with -- now implemented in engine/luavm.cpp (exported through luavm.h) in
place of the two-argument engine/gamemain_gui.cpp helper of the same name that
only modelled its `a3 = 1` path.  49 call sites, cdecl (value, object, mode):
`mode > 0` (32 sites push the literal 1) posts worker command 5 through
`WorkerChannelPostUpdate` with value = a1 / channel = mode / the vt[3] dispatch
object = a2 and returns the command-word pointer; `mode <= 0` (the seven
sub_ED1280 sites pass 0) runs `WorkerWaitAndFlush()`, the retime and
`WorkerCommit()`.  The retime is the new module-static `WorkerStepRetime`
sub_19D5CF0 0x19D5D00 (0x19D5D00 - 0x19D5D82, 130 bytes) -- the opcode-5 /
direct sibling of `WorkerStepApply` (sub_19D5C50), which it differs from in three
kept ways: the step index rides in EAX rather than ECX with the step object
handed over as the *stack* argument rather than in EAX, the element dispatch is
vtable slot 5 (offset 0x14) rather than slot 4 (offset 0x10), and the owner chain
(`sub_1959690(owner + 0x51C, element)` [remaining stub] /
`WorkerOwnerTrackElement(owner + 0x52C, element)`) is gated by the element's
+0x3C flag alone instead of also asking `object->vt[1]` for its completion state.
Its other caller is the channel executor's opcode-5 case at 0x19D6A43.
`GuiPersistentTargetSpriteUpdate`'s live-handle branch now calls the real
`GuiMistSpriteRefresh` with mode 1.  [NOT byte-identical] placement-dependent:
the relative E8 calls plus the usercall-to-cdecl parameter reshuffle (the
original keeps the object in EDI for the emitter and re-pushes it for the retime
path).  IDA renamed sub_19E25B0 -> `GuiMistSpriteRefresh` and sub_19D5CF0 ->
`WorkerStepRetime`; see the README byte-identity table row.)

(sub_1_D89250 0xD89260 has left the list -- it is `GuiElementTick`
0xD89260 (0xD89260 - 0xD893F8, 408 bytes), the per-tick GUI element step, now
implemented in engine/gamemain_gui.cpp in place of its one-line no-op stub.
The entity's `+0xA8` GUI-element descriptor rides in ECX but **the body never
reads it** -- all five call sites (the `GuiInputManagerUpdate` `+0x44` slot-6
latch at 0xBB196E, `sub_1_6AD080` 0x6AD0E2, `sub_1_119BF10`'s tail `jmp`
0x119BFA8, `sub_1_135A230` 0x135A267 and `sub_1_D893F0` 0xD89459) load
`entity->+0xA8` and, except the last two, discard the result.  The body:
(1) republishes the GUI counter collection -- the `GetCGuiPauseDebugSub` `+0x24`
vector's `+0x20` block chain with the single-pass `(end-begin)>>2 <= 9` range
check (`F3InvalidParam` on the exit; the inlined single-pass sibling of
`GuiCounterCollection(9, 0x24)`, which keeps walking instead), then
`CounterEntryRepublish` over `*(*(p+0xC)+0x24)` with the new `0x1DD4754`
"PCIconEnable" FNV tag word (the startup hash init sub_1_1A79950 / 0x1A79960
stays a [remaining stub], so the .data `-1` seed holds -- the
`g_dword_1DD37C8` convention) and `VmSideFlagByte() == 0`; (2) runs the CGUI
`+0x44` element object's `GuiElementModePublish` sub_1_D73780 mode publish
([remaining stub]); (3) latches that flag into
`EngineSlotA0((int)GetGameEngine())+0xEC`; (4) rebuilds the input-callback
element list over `GetCGuiPauseDebugSub()+0x4C` through
`CGUIInputCallbackEntryRebuild` sub_1_C15A10 ([remaining stub]); (5) under the
VM-side-clear / `VMStateByte` / `+0xAC` bit-1 / `+0x2C` bit-5 gates, re-resolves
the VM-core entity twice exactly like the original and drains the input devices
through `InputDeviceIdleWaitDrain(EntityFieldAt(entity, 37))`; (6) tails into
the `+0x1C` mini-game bar's enabled publish through the new
`MiniGameBarEnabledPublishGuarded` sub_1_B81930 (0xB81940, 20 bytes -- the
`cmp byte[ecx+8],0` / `mov ecx,[ecx]` / `jmp sub_1_B81770` guard, now its only
caller) and returns that result, else the element object.  `MiniGameBarEnabledPublish`
sub_1_B81770 now returns `ReleaseSharedSlot`'s result instead of `void` so the
guard can forward it.  [NOT byte-identical] placement-dependent: the ~14
relative E8 calls, the `push esi` / `push ebx` prologue and the
`__security_cookie` epilogue.  IDA renamed sub_1_D73780 / sub_1_C15A10 /
sub_1_B81930 -> `GuiElementModePublish` / `CGUIInputCallbackEntryRebuild` /
`MiniGameBarEnabledPublishGuarded` (and sub_1_B81770 ->
`MiniGameBarEnabledPublish`, sub_1_B6CB20 -> `VmSideFlagByte`; `GuiElementTick`
was already named).  See the README byte-identity table row.)

(sub_1_BB1280 has left the message-screen leaf cluster's stub list -- it is
`EntitySubModeNotify` 0xBB1290 (0xBB1290 - 0xBB12D4, 68 bytes), the
entity-sub-object mode-switch notify (thiscall + `retn 4`: the sub-object in
ECX, the mode word on the stack), now implemented in
engine/gamemain_gui.cpp: on a match between the mode arg and the sub-object's
+0x28 word it latches +0x28 = 1 / +0x2C = 0, plays the new `g_slot_1DD8BBC`
sound slot (IDA `dword_4_1DD8B7C`, image-initialised -1) over the CGui with the
8-byte { record, dispatch handle } out-buffer through
`PauseDebugPlaySoundOwn` / `GetCGuiThisObject`, and releases the returned
handle through its own vt[1] (0x04) when non-null -- the `ManagerSubClose` /
`RefPairClear` play-then-release idiom, except the buffer's first word is left
alone.  The mismatch and null-handle paths leave EAX as the incoming mode word /
`PauseDebugPlaySoundOwn`'s buffer return, which the implementation mirrors.
Its only call site is the 0x7D5829 `MessageScreenDispatch` mode-1 arm (which
passes the +0x28 word itself and discards the result).  [NOT byte-identical]
placement-dependent: the relative E8 calls + the high-VA `g_slot_1DD8BBC` ref.
(IDA already carried the name -- no rename was needed.)  See the README
byte-identity table row for the message-screen cluster.)

(sub_1_DA89B0 0xDA89C0 has left the list -- it is `CGuiUiPanelPauseDebugSer`
0xDA89C0 (0xDA89C0 - 0xDA8AAA, 234 bytes), the packet-0x17B (379) SERIALISE
half of the pair `CGuiUiPanelPauseDebugBind` 0xDA88B0 registers on the net
packet manager beside `CGuiUiPanelPauseDebugSer`'s receive callback
`CGuiUiPanelPauseDebugRecv` 0xDA89B0, now implemented in
engine/gamemain_gui.cpp: build the 16-byte `CNetCrimeTimerPacket` on the stack
(`sub_9EDBB0` / `CApplicationPacketCtor` installs the `CApplicationPacket`
vftable, immediately overwritten with the 0x1B2C624 derived vftable through the
zeroed `g_CNetCrimeTimerPacketVtable` placeholder, then the +0x04 / +0x08 words
and the +0x0C flag byte are cleared in place), dispatch that vftable[0] --
0xDA8590 `sub_1_DA8580`, the outer object's vftable slot 11 (0x2C) over
packet+4 and packet+8 then slot 16 (0x40) over packet+12, the same three-
dispatch fill shape `sub_6AC410` has, left a documented [STUB] exactly like the
four sibling serialize handlers `CGuiPauseDebugSer1` / `CGuiPauseDebugSer2` /
`CGuiPauseDebugSer3` / `PauseDebugSer519` -- then bracket the 379 id with the
two `PauseDebugSer519LowerSearch` / `-UpperSearch` binary searches (sub_651F70 /
sub_651F00) over the packet-state object's sorted 20-byte entry list and walk it
from `upperSearch[1]` (the found entry) to `lowerSearch[1]` (the list end): each
live entry's +0x10 serialise slot is thiscalled over the packet with
`*(**holder + 8)`, a dead entry's node goes through
`PauseDebugSharedNodeRelease`, and the a3 +0xAC flag byte's bit 1 gates the loop
tail.  The scope ends with the `CApplicationPacketDtor` (0x9EDB40) vftable reset
and NO shared-slot releases -- unlike the 541 handler, this packet owns no string
slots.  The handler is never called in this build (the packet manager is 0, so
only its address is registered).  [NOT byte-identical] placement-dependent: the
relative E8 calls, the two indirect dispatches and the high-VA 0x1B2C624 vftable
immediate.  (IDA had already named the function -- no rename was needed.)  See
the README byte-identity table.)

(sub_57B160 has left the list -- it is `RecordArrayInsertAbsent` 0x57B160
(0x57B160 - 0x57B255, 245 bytes), the engine-service impl worker (the
ForwardEngineServiceImpl tail-jump target plus the direct target of the
inlined SetEngineService refresh in sub_1979610), now implemented in
engine/gamemain_gui.cpp together with the record-vector append chain:
`CountedRecordVectorAppend` 0x57CF60 (the capacity-vs-used gate, the
copy-construct into the slot at `last` over `RecordSlotCopyConstruct`
0x580E40 + the 36-byte advance, or the grow path `CountedRecordVectorInsert`
0x57DF40 republishing the {index, slot} iterator around the
`CountedRecordVectorInsertShift` 0x57EEB0 leaf -- the latter joins the list
as a [remaining stub] with its sub_1_5803A0 / sub_1_5803F0 / sub_1_5804A0 /
sub_1_581050 / sub_1_57BE00 / sub_1_582D60 / sub_1_57F9E0 / sub_1_57DFE0 /
sub_1_580D90 chain unimplemented) and the pair-vector helpers
`CountedPairVectorClone` 0x57EDF0 / `CountedPairVectorBufferAlloc` 0x5801B0 /
`CountedPairRangeCopy` 0x581C30 + `CountedPairRangeRelease` 0x5807D0.  Under
the impl's +0x70 critical section it lower_bound-searches the impl's +0x28
sorted record vector and -- exactly when the key has no record -- appends a
fresh {key, key, listener, thread-id, empty pair-vector} 36-byte record and
re-sorts via `RecordArraySort`: the sibling of `EngineServiceInsertInner`
(which publishes the listener under an EXISTING record).  See the README
byte-identity table.  IDA renamed sub_1_57B150 -> RecordArrayInsertAbsent /
sub_1_57CF50 -> CountedRecordVectorAppend / sub_1_57DF30 ->
CountedRecordVectorInsert / sub_1_57EEA0 -> CountedRecordVectorInsertShift /
sub_1_580E30 -> RecordSlotCopyConstruct / sub_1_57EDE0 ->
CountedPairVectorClone / sub_1_5801A0 -> CountedPairVectorBufferAlloc /
sub_1_581C20 -> CountedPairRangeCopy / sub_1_5807C0 ->
CountedPairRangeRelease.)

(sub_1_9694C0 has left the list -- it is `FieldElementChildNotifyAll`
0x9694D0 (0x9694D0 - 0x969557, 136 bytes), the field element's per-child hook
fan-out (thiscall, no stack args), now implemented in engine/gamemain_gui.cpp:
walk the +0x20 intrusive node list (the +0x20 word is the list's sentinel node;
the walk starts at sentinel->next and stops on the walk-back to the sentinel,
node +0 next / +8 the child element) and run every child element's vtable slot 2
in order, with the MSVC debug-iterator guards (the hoisted +0xC cursor handle
re-validated against its own slot every step and `LockCursorGuard` re-checking
the cursor target's +0x14 word against the current node both before and after
the dispatch -- the hook may unlink the node it stands on, which is why the
original re-reads the +0xC slot and the +0x20 sentinel each iteration).  It is
one member of the same-list / different-slot fan-out family (the sub_1_969080
vt[0x28] query and the sub_1_969390 vt[0x1C] query over the +0x88 scale stay
[remaining stubs]) and the 10-call-site "run it once, then latch +0xA4 bit
0x400" front behind Field3VisibilityPublish.  The child elements' own vtable[2]
targets live in the unimplemented high-VA cluster, so the dispatch stays
indirect.  [NOT byte-identical] placement-dependent.  Replaces the
sub_1_9694C0_stub; IDA renamed sub_1_9694C0 -> FieldElementChildNotifyAll.)

(sub_96B590 has left the list -- it is `Field3VisibilityPublish`
0x96B5A0 (0x96B5A0 - 0x96B64B, 172 bytes), the field-3 element's
CMessageOnChangedVisible publish (thiscall + `retn 4`; the field object, the
packet-suppression flag), now implemented in engine/gamemain_gui.cpp together
with its a2 == 0 tail `DrawabilityChangedPacketSend` 0x96AD30 (the sub_1_96AD20
CNetDrawabilityChangedPacket send): the +0xF5 visible byte captured but forced
to 0 while the +0x138/+0x154 owner tree chain is non-empty, the
FieldElementChildNotifyAll first-publish chain + the +0xA4 0x400 latch (with the ResolveTrackedEntity /
TrackedEntityOwnerRegister tracked-entity registration when the flags word was
clear), the
NECMessages::CMessageOnChangedVisible (0x1B07790) 8-byte stack-message build /
EntityMessageDispatch / ResetBaseClassVtable reset (the
OwnershipTransferredPublish message idiom), the second registration when the
visible byte is set, and the drawability packet send.  The Field3OwnerKeyErase
Republish erase-path publish and the sub_1_96CD30 / sub_1_96CDA0 /
sub_1_96D3A0 / sub_1_976230 / sub_1_96D1E0 / sub_1_96DA40 visibility setters are
its 8-call-site family.  Both EntityMessageDispatch leaves have left the list --
sub_1_6C74C0 is `EntityKeyEntryDispatch` and sub_1_826480 is
`EntityFieldTreeMessageDispatch` (0x826490, with the
`FieldKeyTypeArrayLowerBound` / `FieldKeyTypeElementSlot` /
`EntityFieldTreeIterAdvance` leaf cluster) -- and sub_1_9694C0 has left the list too (it is
`FieldElementChildNotifyAll` above) and so has sub_1_6C3820 (it is
`TrackedEntityOwnerRegister` below).  See the README byte-identity table.)

(sub_1_6C3820 has left the list -- it is 0x6C3830 (0x6C3830 - 0x6C387F,
81 bytes) `TrackedEntityOwnerRegister`, the resolved tracked-entity
owner-register step (thiscall + `retn 4`; the `ResolveTrackedEntity(field)`
result in ECX, the field element's +4 entity on the stack), now implemented in
engine/gamemain_gui.cpp together with its whole 15-function
NTools::CTrackingPointer<CEntity> owner-vector cluster: `TrackedEntityOwnerVectorHas`
0x6BDEA0 (the sub_1_6BDE90 0x1DC25B8 / 0x1DC25C4 / 0x1DC25C8 membership probe)
over `TrackingPointerFind` 0x698C30, and `TrackingPointerVectorPushBack`
0x6DF460 -- the capacity-vs-count gate, the at-live-end construct-and-advance
fast path and the `TrackingPointerVectorInsertAtEnd` 0x6DD3B0 grow tail over the
506-byte `TrackingPointerVectorInsertN` 0x6DBCA0 (the stack temporary copy, the
`TrackingPointerVectorTooLong` 0x6BA9E0 "myvector<T> too long" thrower, the
in-capacity tail-duplicate / shift-right / fill trio and the
max(cap + cap / 2, newSize) `TrackingPointerVectorAlloc` 0x6603A0 reallocate
chain over `TrackingPointerRangeCopy` 0x6668A0 / `TrackingPointerRangeCopyThunk`
0x6DA810 / `TrackingPointerFillN` 0x668490 / `TrackingPointerFillRangeEnd`
0x6D5050 / `TrackingPointerShareFill` 0x6639E0 /
`TrackingPointerShareFillReverse` 0x663CF0 /
`TrackingPointerShareFillReverseRange` 0x6699B0 /
`TrackingPointerRangeRelease` 0x6B9F50 / LHFree), every element-copy step
re-sharing the source's +4 block word through PauseDebugSharedNodeRef (the
shared idiom factored into `TrackingPointerSharedWord`, as sub_661B50 already
does for the two-word build).  The container is the "myvector" of 8-byte
tracking pointers over a 20-byte header whose {base, live end, allocated end}
triple sits at +8 / +0xC / +0x10.  Its 29-call-site register front: both
`Field3VisibilityPublish` registrations, the sub_1_9697F0 .. sub_1_96A280
field-element publish family and sub_1_AC75A0's four registrations.  See the
README byte-identity table.)

(sub_E61210 has left the list -- it is 0xE61210 (0xE61210 - 0xE61284,
116 bytes) `EngineLuaInvokeFnWithArgString`, the GDB upvalue marshallers'
value-marshalling thunk: the idx-th VM argument's formatted byte string
(KoreGetArgStringBytes) into a shared slot (SetSharedSlot / ReleaseSharedSlot),
the resolved target called as fn(out, slot) -- the GdbGetHashFromString shape --
the returned out word dereferenced as the int result, and the {result, tag 2}
pair pushed onto the VM value stack (the ctx + 0x1C cursor, advanced by 8);
returns 1.  Implemented in engine/luavm.cpp; the only real caller is
EngineLuaHashFnUpvalue (sub_E61A60, idx = 1).

(sub_5E4500 / sub_5E4570 have left the list -- they are 0x5E4500 (0x5E4500 -
0x5E4563, 99 bytes) `KoreTableGetClosure` and 0x5E4570 (0x5E4570 - 0x5E45D4,
100 bytes) `KoreTableGetStruct`, the closure / struct fast arms of the gettable
family: the 7-arg cdecl twins read the object's __index name slot at +0 / +8,
a null or uninterned name yields the zero nil pair, otherwise the name is
interned (`KoreLookupInternedString(vmcore, name, 1)`) and `KoreGettableString`
continues the __index chain with the interned pair. Both are implemented in
engine/luavm.cpp and wired into the opcode-0x43 miss arms and the
`KoreBuiltinStringOp` (0x5E4EE0) tag-5 / tag-12 lookup misses -- which now also
return the full {value, type} pair (every original call site stores the
original's edx type word into the result cell). The sub_5E45E0
(`KoreTableGetGeneric`) fail path stays a documented stub here: the per-type
name cells (host + 8*type + 372) are not seeded in this build, so the
resolver's panic-message formatter path crashes in pre-existing machinery
(`KoreConcatValues` reads a clobbered nil cell during the heap grow the message
allocation drives); see the README byte-identity table.)


(sub_19D1AC0 has left the list -- it is 0x19D1AC0 (0x19D1AC0 - 0x19D1BAD, 237
bytes), the descriptor -> NEngine::CPrimitiveInstance register, now implemented
in engine/luavm.cpp as PrimitiveInstanceRegister: the descriptor vt[2] (offset
0x08) CreateInstance dispatch, the index == -1 handle pop off the 0x20B6A24
per-index handle pool's entry 0 (the same pop WorkerChannelPostPooledSlot
performs, refilled by KoreHandlePoolRefill), the primitive-instance table grow +
slot store + the instance's +0x10 handle stamp, the instance vt[5] (offset 0x14)
bind-to-descriptor dispatch and the vt[13] (offset 0x34) a2-keyed follow-up, and
the owner group list append over the 0x20B6B68 + 20 * group records when the
descriptor's +0x04 flag byte carries bit 2.  Its two callees left the list with
it: sub_1_42D590 (0x42D5A0, the std::vector<DWORD> resize of the 0x20B685C table)
is PrimitiveTableResize and sub_1_42D1B0 (0x42D1C0, the dword-list push-back over
a 20-byte record's +8 vector) is DwordListPushBack -- the latter still has 13
unimplemented call sites (0x73C06D, 0x73CAC0, 0x73CFBB, 0x75288D, 0xD01048,
0xDD6343, 0xDD643D, 0xDD6571, 0xED38EE, 0x1917811, 0x1917A8F, 0x1917E17,
0x19D1DE1).  The pool refill sub_1A38600 stays a [remaining stub] here, so the
pop keeps its -1 sentinel and the table store is guarded on a non-negative index;
see the README byte-identity table.)



# Fable 3 — functions still to implement (2026-12-15, post crash #49)

(sub_19D19C0 has left the list -- it is 0x19D19C0 (0x19D19C0 - 0x19D1AB8, 248
bytes), the opcode-3 worker-command post that takes a record handle off the
per-index handle pool, now implemented in engine/luavm.cpp as
WorkerChannelPostPooledSlot: the record buffer's vt[4] (offset 0x10) live
query, the 0x20B6A24 20-byte-entry pool pop (the (begin, end) pair at
0x20B6A2C / 0x20B6A30 + 20 * i, refilled by KoreHandlePoolRefill sub_1A38600
when the entry is empty and popped back by one word), the four
WorkerChannelAlloc ring words (opcode 3, the command-word pointer, the pooled
handle and the caller's state word), the emitter's inline vt[3] (offset 0x0C)
dispatch and the closing command-word / record-cursor stamps.  The pool refill
sub_1A38600 (0x1A38600 - 0x1A38745, 325 bytes -- the free-list transfer / the
64 fresh ids from the +0xA4 counter) stays a [remaining stub] here, so the pop
keeps its -1 sentinel; see the README byte-identity table.)


(ResourceContextMapReselect has left the list -- it is sub_44A2C0
0x44A2C0 (0x44A2C0 - 0x44A442, 386 bytes), the resource-context map's
red-black hinted-insert / lower-bound dispatcher behind ResourceContextMeshSlot,
now implemented in engine/luavm.cpp together with the whole map cluster it
drives: ResourceContextMapInsertNode (sub_44B740, the node build + link + MSVC
insert fix-up), ResourceContextMapLowerBoundInsert (sub_44B540),
ResourceContextMapIterPrev (sub_44D120), ResourceContextMapIterNext (sub_44C4D0),
ResourceContextMapIterEqual (sub_44AD00), ResourceContextMapValueCopy (sub_44D890,
the refcounted +0x10 value AddRef), ResourceContextMapRotateLeft (sub_44A530) and
ResourceContextMapRotateRight (sub_44A5E0).  The map object is the fixed 0x20B74F0
block (the head tag at +0x00, the sentinel node at +0x18, the node count at
+0x1C), so -- unlike engine/banktree's bank tree -- every helper reads those
globals instead of an obj argument.  The tree init (0x44B6F0) is still
unimplemented, so the map stays empty and the re-select stays dormant in this
build.  See the README byte-identity table.)


(KoreBuiltinValueMetaSlotWrite has left the list -- it is sub_5E1960
0x5E1960 (0x5E1960 - 0x5E19C4, 100 bytes), the meta-slot number write that
closes the builtin-value ctrl-block chain, now implemented in
engine/luavm.cpp: the negative-result no-op guard, the [-9999, 0]
relative-index re-base (`index + ((cursor - base) >> 3) + 1` -- the same
re-base `KoreLookupSlotByIndex` sub_5E18A0 applies at 0x5E191D) and the
`KoreSlotPush` sub_407970 / `KoreSlotSet` sub_407A90 pair wrapped around a
fresh { float(result), tag 3 } cell stamped over the value-stack cursor.
Every call site passes the index -10000 over an object's {buffer, index}
pair -- the ctrl-block release callback `KoreBuiltinValueCtrlBlockRelease`
sub_67C7B0 (call at 0x67C7C5) plus the releasing thunks at 0x67BA20 /
0x67C770 / 0x9F6BD0.  IDA also renamed sub_407970 -> `KoreSlotPush` /
sub_407A90 -> `KoreSlotSet` to match the code.  See the README
byte-identity table.)

(CNetLiveSystemCtor / CNetLiveSystemDtor have left the list -- they are the
global CNetLiveSystem (0x1DBDDA8) build / dispose pair, now implemented in
engine/netinit.cpp.  CNetLiveSystemDtor (0xB76AD0 - 0xB76C35 + the 0xC2A330
- 0xC2A382 session-delete tail) is the atexit teardown CNetLiveSystemAtExit
(0x1AC2490) runs: the +0x478 59-flag map whole-range clear + head / owner
frees, the +0x458 1D-flag map clear, the +0x454 ref-block release, the +0x450 /
+0x44C timer-block releases, the +0x3DC wide-array drop, the +0x3C0 ref-list
release, the +0x120 cache erase and the XNetQosListen / NetDebugPrintf /
XSessionDelete (ordinal 5330) / CloseHandle tail.  CNetLiveSystemCtor
(0xB76DF0 - 0xB77072) builds the object (the +0x18 session block, the +0x120
cache, the +0x3C0 / +0x3DC owner blocks, the two maps, the +0x454 ref block
and the +0x44C / +0x450 timer blocks).  Both run over their support cluster:
NetDebugPrintf 0x181DD80 (the byte_1DBD006-gated JDBUG printer), the three
NetMap* red-black map cluster instantiations (the 59 / 19 / 1D-flag erase-range
/ node-erase / subtree-free / iter-next / leftmost / rightmost / rotate pairs
-- implemented once with the flag offsets as parameters; the 1D head sentinel
carries a documented +0x1D leaf-flag deviation), RefListRelease 0xB7B730 +
RefListReleaseDup 0xB7AAF0, NetLiveWideArrayRelease 0xB7B040, NetLiveCacheEraseAll
0xB7D5B0 (over the exported NetSaveMapTreeRangeErase), SessionBlockInit
0xC29FE0, CacheBlockBuild 0xB7D520, Map1DInit 0x89C240 / Map59Init 0xB7B520 and
TimerBlockBuild 0x131E1F0 / TimerCountBump 0x131E0F0.  The same pass fixed the
pre-existing int* + byte-offset flag reads across the NetSaveMap* / OwnerTree*
/ bank / audio / package / luavm tree clusters (the (char *) casts).  See the
README byte-identity table.)

(sub_D825B0 has left the list -- it is `CouchPlayerPauseAttrPublish`
0xD825B0 (0xD825B0 - 0xD82664, 180 bytes), the couch-player pause-debug
attribute publish the CGUIInputCallback element transitions drive, now
implemented in engine/gamemain_gui.cpp: it RefSharedSlots the two couch key
slots (0x1DD458C / 0x1DD4590) into two owner-attribute resolves
(SimValueResolveOwnerKey, keyId 0) and -- when both hit -- reads the first
player's current attribute (AttributeCheck), runs the mode-2 /
other-mode element sub-attribute step (CouchPlayerSubAttrApplyInit 0xD81FF0 /
CouchPlayerSubAttrApplyReset 0xD821B0, both [remaining stubs] over their
sub_1_BCB010 / sub_1_D81CC0 chains) plus the two AttributePublish republishes
over the current AttributeCheck values.  The CGuiInputCallbackClose step-2 call
site now runs the real publish (mode 1); the init sibling sub_D832C0 is real
now too -- `DpadInitPublish` 0xD832C0 (0xD832C0 - 0xD83358, 152 bytes), the
"SE_CONTEXT_SENSITIVE_DPAD_INIT" publish CGuiInputCallbackInitStep's state-0
closure runs with mode 2.  See the README byte-identity table.)

(sub_D689E0 has left the list -- it is `OwnershipReleaseListErase`
0xD689E0 (0xD689E0 - 0xD68A69, 137 bytes), the probe + erase step of the
ReleaseOwnershipPacketSend chain over the packet manager's second
ownership-list pair: the +0xAC bit-1 liveness gate, then the OwnershipKeyProbe
over the +0x50 map-end / +0x3C key pair locates the entity's node and, past
the owner-echo assert, a found node != map end runs the OwnershipListErase
unlink (the OwnershipTransferredPublish twin with no message dispatch).  The
ReleaseOwnershipPacketSend chain-step call site now runs the real step.  See
the README byte-identity table.)

(sub_D68860 has left the list -- it is `OwnershipTransferredPublish` 0xD68860
(0xD68860 - 0xD68919, 185 bytes), the CMessageOnNetOwnershipTransferred
publish step of the ReleaseOwnershipPacketSend chain, now implemented in
engine/gamemain_gui.cpp together with its `OwnershipListErase` 0x6D45C0
(the sub_1_6D45B0 shared-node-list unlink twin of OwnerListNodeErase): when
the entity is live (+0xAC bit 1), the OwnershipKeyProbe over the +0x18
map-end / +4 key pair locates the entity's node, OwnershipListErase unlinks
it, then the stack-message build (the ResetBaseClassVtable base write + the
0x1B0AE70 vftable overwrite + the EntityMessageDispatch (both of its dispatch leaves are implemented now -- sub_1_6C74C0 `EntityKeyEntryDispatch`, sub_1_826480 `EntityFieldTreeMessageDispatch`) + the reset).  The
ReleaseOwnershipPacketSend call site now runs the real publish.  See the
README byte-identity table.)

(sub_CB2610 has left the list -- it is `CarryingPairOwnerKeyClear` 0xCB2610
(0xCB2610 - 0xCB26BD, 173 bytes), the pair-resolve owner-key clear step of
the InteractionField37Publish chain (3 stack args, `retn 0Ch`; the first
stack arg is the CECCarrying `this`), now implemented in
engine/gamemain_gui.cpp together with its two callee helpers
`CarryingSlotCrcResolve` 0x8C3F50 (the sub_1_8C3F40 "CRC an F3SharedBuffer
slot, then resolve" wrapper over `BytesCrc32` + `CarryingEntryResolveCrc`)
and `Field3OwnerKeyEraseRepublish` 0x96CD80 (the sub_1_96CD70
`OwnerKeyEraseThunk` + sub_1_96B590 CMessageOnChangedVisible publish front
-- sub_1_96B590 is `Field3VisibilityPublish` now, see its own entry above):
CRC-resolve the name pair
slot against the carrying component, and when the resolved entity is live
(+0xAC bit 1) with the +0x28 bit-3 word, erase the pending owner key from
the entity's field-3 (visibility) element's +0x138 owner map and republish,
then reset the key slot to -1.  The InteractionField37Publish +0x68 / +0x6C
call sites now run the real step.  See the README byte-identity table.)

(sub_BD9C00 has left the list -- it is `TutorialStopFieldNotify` 0xBD9C00
(0xBD9C00 - 0xBD9CF9, 249 bytes), the TutorialStoppedStep chain's TUTORIAL
publish step (cdecl, no params -- the TutorialStoppedStep / sub_1_BDA210 /
sub_1_BDA6E0 thiscall callers and the sub_1_BDA200 wrapper feed it a dead
`this`), now implemented in engine/gamemain_gui.cpp together with its
field-record TUTORIAL notify chain `FieldStringNotify` 0x947F90 (the +0x2C
hash-chain erase-and-fire dispatch + the +0x36-flagged field-112
EntitySoundStopPacketSend), `KeyedChainEraseDispatch` 0x18F9CC0 / `KeyedChainNodeUnlink`
0x55C1E0 (the 0x20FC8AC critical-section chain walk), `NetGatedPlayerHolderSlot4`
0x6B71E0 (the net-gated key 2 / 1 player-list entry) and
`HolderSlot28GetRelease` 0x857E70 (the ListEntryGetRelease +0x28/+0x24 twin).
The TutorialStoppedStep call site now runs the real step.  See the README
byte-identity table.)

(sub_BD96C0 has left the list -- it is `TutorialQueueRemoveKey` 0xBD96C0
(0xBD96C0 - 0xBD97C3, 259 bytes), the CTutorialManager inner object's
pending-tutorial queue removal (thiscall + `retn 4`; obj = the inner object
the `mov ecx,[ecx+4]` thunks hand TutorialStoppedStep, a2 = the tutorial key),
now implemented in engine/gamemain_gui.cpp together with its queue-node unlink
helper `TutorialQueueEraseNode` 0xBE0E20 (the sub_1_BE0E10 rename -- the
cursor-box / sentinel validation, the prev->next / next->prev unlink, the
LHFree and the --count over the +0x20 circular doubly-linked queue, shared
with the sub_1_BE1390 pop-front wrapper, itself a [remaining stub]).  The
TutorialStoppedStep (0xBD9E11) code call site now runs the real step (the
sub_1_BDA6E0 (0xBDA733) caller is itself unimplemented).  See the README
byte-identity table.)

(sub_BD9160 has left the list -- it is `KeyedEntryTextGate` 0xBD9160 (0xBD9160
- 0xBD928C, 300 bytes), the VM-core slot-58 keyed-entry text-publish gate, now
implemented in engine/gamemain_gui.cpp together with its three helper leaves
`MessageKeyStringForId` 0xBD6880 (the 376-case TUTORIAL_* / AI_SHOP_KEEPER_* /
GUI_* message-key string table), `NameTableCategoryHasKey` 0xC13720 (the
byte-identical name-table category probe) and `PairBoxKeySearchGate` 0xBBD360
(the pause-debug pair's two NUI box-key container search).  The
TutorialStoppedStep else branch now runs the real gate.  See the README
byte-identity table.)

(sub_91D470 has left the list -- it is `Field27Notify` 0x91D470 (0x91D470 - 0x91D505, 149 bytes), the entity's field-27 event notify, now implemented in engine/gamemain_gui.cpp: the field object's +4 entity's +0x28 bit-27 gate (clear -> return the entity), else the shared EntityFieldAt(entity, 27) field-27 resolve (+0xA8 descriptor byte at +27 into the +0x58 array, else the +0x50 VectorLowerBoundKeyed lower-bound with the +0x5C end fallback) fed to the field record event handler sub_1_815C80 (0x815C90, now a documented [remaining stub] in the same file).  The ToggleFlag241 call sites now run the real step; the sub_9209F0 / sub_920AA0 / sub_923820 / sub_9458B0 callers stay [remaining stubs] -- sub_920AA0 (0x920AB0) has since left the list as `NodeChainRebuild`, the NodeChainRefresh rebuild step (implemented in engine/gamemain_gui.cpp over its helper cluster).  See the README byte-identity table.)

(sub_913C10 has left the list -- it is `InteractionModeLockedPacketSend` 0x913C10 (0x913C10 - 0x913C65, 86 bytes), the +0x241 "interaction mode locked" flag publish, now implemented in engine/gamemain_gui.cpp: builds the 5-byte CNetInteractionModeLockedPacket on the stack (the sub_9EDBB0 CApplicationPacket base vftable thunk + the 0x1B04288 vftable overwrite -- vt[0] the one-byte serialize, vt[1] the 378 type id), the +4 byte = obj+0x241, then the NetManagerSendUniqueID send over *(int *)(obj + 4) and the CApplicationPacketDtor vftable reset.  The ToggleFlag241 (sub_91E1B0) call sites now run the real step; the sub_1_9209F0 / sub_920AB0 / sub_1_922540 / sub_1_923820 refresh stubs stay [remaining stubs] -- sub_920AB0 (0x920AB0) has since left the list as `NodeChainRebuild`, the NodeChainRefresh rebuild step (implemented in engine/gamemain_gui.cpp over its helper cluster).  See the README byte-identity table.)

(sub_72F820 has left the list -- it is `PauseDebugTimeStep` (0x72F830), the
pause-debug time step, now implemented in engine/gamemain_gui.cpp with its
callee `GuardedTimeRecordSync` 0x72EF80 (the sub_1_72EF70 rename): the
forwarder hands the mode object's *(this + 4) sub-record to the guarded sync,
which under the record's +0x30 critical section re-stamps the record's +0xA0
time double, +0x7C / +0x80 word pair and clears the +0xA8 flag byte whenever
the cached pair differs from (a4, a3).  The `PauseDebugSyncMode` /
`EngineLockRelease` / `sub_1_7338C0` VM-state notify call sites now run the
real step; the sub_1_679800 / sub_1_67E4C0 / sub_1_71E9F0 / sub_1_73FA60 /
sub_1_B6A390 / sub_1_B6ADF0 / sub_1_ED4240 / sub_1_11B0C70 sites stay
[remaining stubs].  See the README byte-identity table.)

(FindIntOptionValue + the Int map's insert machinery have left the list --
FindIntOptionValue 0x777150 (0x777150 - 0x777220), the int-option map's
get-or-insert, is now fully implemented in engine/gamemain_videopts.cpp:
its insert path drives the int map's hinted red-black insert
`IntOptionInsertHinted` 0x776BF0 (0x776BF0 - 0x776DD6, the sub_1_776BE0
rename), the node builder `IntOptionInsertNode` 0x776470 (0x776470 -
0x7766CF, the sub_1_776460 rename -- the +0x10 value word copied RAW out
of the caller's slot pair, the int map's value being a plain int) and the
generic fallback `IntOptionSearchInsert` 0x776930 (0x776930 - 0x776A8A,
the sub_1_776920 rename).  All three are byte-shape clones of the Detail
trio, so their bodies live once as `OptionInsertNodeCore` /
`OptionSearchInsertCore` / `OptionInsertHintedCore` with the per-map node
builder passed in as an `F3OptionInsertNodeFn` pointer and one thin named
wrapper per original address; the int map's rotation /
predecessor / successor / pair-equality clones (sub_1_410B30 / sub_1_410BC0
/ sub_1_776170 / sub_1_411410 / sub_1_4108B0) are byte-identical to the
shared helpers and are not ported separately.  FindIntOptionValue is
exported cross-TU and test_engine.cpp's OptionInsertProbe now drives both
maps (six out-of-order inserts, the hit re-reads, a null-key lookup and
the in-order walk).  See the README byte-identity table.)

(The Float map's clone family has left the list too -- the float-option map's
get-or-insert `FindFloatOptionValue` 0x777220 now drives its own hinted
red-black insert `FloatOptionInsertHinted` 0x776DE0 (0x776DE0 - 0x776FC6,
the sub_1_776DD0 rename), the node builder `FloatOptionInsertNode`
0x7766D0 (0x7766D0 - 0x77692F, the sub_1_7766C0 rename -- the +0x10 value
word copied RAW out of the caller's slot pair, the float map's value being a
plain float) and the generic fallback `FloatOptionSearchInsert` 0x776A90
(0x776A90 - 0x776BEA, the sub_1_776A80 rename).  All three are byte-shape
clones of the Detail / Int trios, so their bodies live once in the same
`OptionInsertNodeCore` / `OptionSearchInsertCore` / `OptionInsertHintedCore`
cores with one thin named wrapper per original address; `FindFloatOptionValue`
is exported cross-TU and OptionInsertProbe now drives all three maps.  The
float map's pair-walk clones (`FloatOptionPairEqual` 0x410970 /
`FloatOptionPairSuccessor` 0x411490 / `FloatOptionPairPredecessor` 0x776210)
were already ported and are now bound; its rotation clones sub_1_410D40 /
sub_1_410DD0 are byte-identical to the shared `OptionTreeRotateLeft` /
`OptionTreeRotateRight` and are not ported separately.  See the README
byte-identity table.)

(FindDetailOptionValue + its insert machinery have left the list --
FindDetailOptionValue 0x75FE80 (0x75FE80 - 0x75FF75), the detail-option
map's get-or-insert, is now fully implemented in
engine/gamemain_videopts.cpp: its insert path drives the hinted
red-black insert `DetailOptionInsertHinted` 0x75EE80 (0x75EE80 -
0x75F066, the sub_75EE70 rename; the min / sentinel / inner-hint
dispatch with the two wrapper re-validations and the searched
fallback), the node builder `DetailOptionInsertNode` 0x75C9D0
(0x75C9D0 - 0x75CC38, the sub_75C9C0 rename; the LHAlloc(24) node +
the RefSharedSlot key / value copies + the splice + the CLRS fixup +
the root-black paint, the count guard throwing
std::length_error), the generic fallback `DetailOptionSearchInsert`
0x75DC10 (0x75DC10 - 0x75DD6A, the sub_75DC00 rename; the descend +
predecessor-refined candidate + insert-or-hit) and the shared tree
helpers `OptionTreeRotateLeft` 0x410F20 / `OptionTreeRotateRight`
0x410FB0 [byte-identical naked asm, the sub_410F10 / sub_410FA0
renames -- C++ callers go through the F3OptionRotateFn __thiscall
pointer cast], `OptionPairPredecessor` 0x755CD0 / `OptionPairSuccessor`
0x411500 / `DetailOptionPairEqual` 0x410A20 (the sub_1_755CC0 /
sub_1_4114F0 / sub_1_410A10 renames) and `OptionKeyLess` 0x412180
(the sub_412170 rename, 66 original call sites).  test_engine.cpp's
OptionInsertProbe drives six out-of-order inserts, the hit re-reads
and the in-order walk.  See the README byte-identity table.)

(VirtualFileSystemRebuildNodeMap has left the list -- it is the 490-byte
LHVFS::CVirtualFileSystem node-map rebuild 0x18AA2D0 (0x18AA2D0 - 0x18AA4BA),
now implemented in engine/gamemain_vfs.cpp together with `TickRateCalibrate`
0x18A2820 (0x18A2820 - 0x18A28DB, the QueryPerformanceFrequency / QPC / `__rdtsc` /
500 ms Sleep tick-rate calibration) and `VfsNameKeyEraseRange` 0x5B3080
(0x5B3080 - 0x5B310E, the erase tail of the `VfsNameKeyEnsureRoom` dispatcher
0x5B2F30): the +0x38 name index is emptied, +0x50 is set and
`VirtualFileSystemReindexArchives` is re-dispatched over every +0x20 archive
entry, 0x80004005 on a failed re-index.  See the README byte-identity table.)

(CBasicRequestManagerDeletingDtor has left the list -- it is the 35-byte
LHVFS::CBasicRequestManager vt[0] deleting dtor 0x5BBD20 (0x5BBD20 - 0x5BBD43,
thiscall + `retn 4`), now implemented in engine/gamemain_vfs.cpp over the
complete-object dtor `CBasicRequestManagerDtor` 0x18A4740 (0x18A4740 - 0x18A479D:
both vtable re-stores, the embedded `CBasicRequestFinalizerDtor` 0x5BBD60, the
+0x40 queue-item free walk, `RequestListHolderRelease` 0x5BC4F0 and
`CThreadKillThread` 0x18C5A20) plus the free-flag `LHFree`.  See the README
byte-identity table.)

(CPackageDataParsePackageXml / sub_EECA60 has left the list -- it is the
nested "package" element parser 0xEECA60 (0xEECA60 - 0xEECE07, 935 bytes),
now implemented in engine/gamemain_package.cpp together with its 25-helper
chain (the CPackageDataSub88Init / CPackageDataSub88Dtor /
CPackageDataSub88Release / CPackageDataHoldSub88 88-byte sub-object family,
PackageEntryReplacePair / CPackageDataSetSub88Flag / CPackageDataLookupBank,
the CPackageDataParsePackageInfoXml package_info.xml walker +
CPackageDataValidatePackageInfo + PackageDataSplitSlot + the SlotTrim*
string helpers, the F3ListDrainNodes / F3ListAppendSlot / F3ListSlotStruct*
list machinery, and the F3ListTreeLowerBound / F3ListTreePairNe / PairEq /
AssignPair / StepPrev / LowerOrInsert / InsertFind / ValueSlot F3ListTree28
probes) plus the 0x1DD5B8C..0x1DD5BB8 name-slot table.  See the README
byte-identity table.)

(CPackageDataInsertPair / sub_76F000 / sub_7678E0 have left the list -- they are
`CPackageDataInsertPair` 0x76F7C0 (0x76F7C0 - 0x76F8AD), its hinted-insert
helper `F3ListTreeInsertHinted` 0x76F000 (0x76F000 - 0x76F196) and the
iterator-equality twin `F3ListTreeIterEq` 0x7678E0 (0x7678E0 - 0x767909), now
implemented in engine/gamemain_package.cpp: the F3ListTree28 anchor descent +
the `{key, 0, 0}` value splice, returning the node's +0x10 value slot for
`CPackageDataCopyRefPair`.  `F3ListTreeInsertHinted` is the exact twin of
`BankCacheTreeInsertHinted` 0x626AA0 (engine/gamemain_banks.cpp) over the
28-byte nodes.  See the README byte-identity table.)

(sub_E312C0 has left the list -- it is `SlotEntryPairEquals` 0xE312C0
(0xE312C0 - 0xE312D0, 16 bytes), the slot-entry 2-word identity compare
wrapper (thiscall + `retn 4`: the search key in ECX, the entry's value block
on the stack; the original tail-calls `PauseDebugCompare` 0x77DD10 on the
value block's +0x24 identity), now implemented in engine/gamemain_gui.cpp --
the inlined duplicate there is now the real wrapper signature and
`SlotTableEntryFind`'s call site passes the value block like the original.
The other seven call sites (sub_6DF880 / sub_9FAC80 / sub_9FACF0 /
sub_9FAD40 / sub_9FBFC0 / sub_9FC310 / sub_9FC3D0) stay [remaining stubs].
See the README byte-identity table.)

(sub_7D59E0 0x7D59E0 has left the list -- it is `ContextSensitiveSoundPublish`
0x7D59E0 (0x7D59E0 - 0x7D5AED), the context-sensitive prompt sound publish
behind the DPAD close / init / change transitions, now implemented in
engine/gamemain_gui.cpp with its sound-event cluster: `GetPlayerEntityEntry`
0x6AC720 (the key-1 player-entity entry resolve -- it also replaces
sub_6AC720_stub at the PauseDebugSubUpdate release tail),
`PauseDebugRecordInitFill` 0x1460170 (engine/gamemain_manager.cpp -- the
PauseDebugRecordInit + PauseDebugRecordFill shape), `SoundEventDispatch`
0x947200 / `SoundEventDispatchHashed` 0x9472E0 / `SoundEventNameListed`
0x947120 (engine/gamemain_gui.cpp) and the `SoundEventFaderGate` 0x18F9650 /
`AudioDelegateFaderGate` 0x14836A0 fader gate (engine/gamemain_audio.cpp, the
folded sub_145D650 / sub_14603E0 / sub_146DFE0 thunk chain).  The
CGuiInputCallbackClose prompt-slot call site now runs the real publish.  See
the README byte-identity table.)

(sub_749A00 has left the list -- it is `NetSaveGameLockRelease`, the CNetSaveGame post-publish engine-lock release tail, now implemented in engine/gamemain_gui.cpp with its holder-release cluster (`EngineLockRelease` 0x733610 / `EngineLockDelayArm` 0x732420 / `EngineLockDelayStamp` 0x733D90 / `EngineLockHeroIdRefresh` 0x732900 / `CoreSubObjC8Double` 0x674170); the deep holder leaf sub_7D6E50 has since left the list as `GuiMessageScreenFlush` (0x7D6E60), the message-screen flush step (the StartupComponentGateByte || VMStateByte gate over the `BankMessageWideResolve` 0x7D65B0 bank-wide-key resolve + the `MessageScreenDispatch` 0x7D57B0 screen/notification dispatch + the ReleaseSharedSlotWide drop, with the `MessageKeyConvert` / `MessageKeySeedHash` / `MessageKeyFormatBuild` / `MessageKeyNumberCheck` / `MessageKeyNumberInt` / `SeedWordStore` / `EngineHolderB8Slot` / `EntitySubModeNotify` / `MessageScreenBoxShow` / `MessageBoxCtor` / `MessageBoxButtonSet` / `CountedRefPairAssignNode` / `CountedRefPairRelease` / `NotifyBoxPush` / `NotifyBoxSweep` / `MessageScreenTailBuild` leaf cluster); sub_73C720 stays [remaining stub] -- sub_733F90 has since left the list as `TargetStateSweep` (0x733FA0), the target state-sweep step (the VMStateByte gate, the dead VM-entity resolve + the HeapManagerNotifyTimeout(a2, 1000) arm over the manager node-list vt[6]/vt[5] dispatch, the 7-slot HeapManagerBucketSweep gate sweep and the +0x1D0 MUSIC_LOAD_SCREEN bucket-2 cache over the HeapManagerBucketAcquireKeyed / HeapManagerBucketLoad / HeapManagerBucketRelease cluster + PauseDebugRecordAssign) -- and sub_733570 has since left the list as `EngineLockWorkerJoin` (0x733580), the worker-join step (the CsGuardLeave drop, the channel-1 flushed-flag resume gate, the +0xD4 event join, the CsGuardEnter re-acquire and the `EngineLockWorkerDestroy` 0x73AA50 + LHFree teardown of the +4 worker, with the channel-1 GetEngineTime re-stamp) over its `EngineLockWorkerDestroy` helper cluster (`WideSlotVecRelease` 0x738A30 / `SlotPairVecRelease` 0x738AC0 / `SlotVecRelease` 0x738DB0+0x738E00 / `PairCtrlBlockRelease` 0x739650 over `PairCtrlVecRelease` 0x737FA0 / `NodeSentinelListRelease` 0x736600 / `CEnginePrimitiveVtableReset` 0x19E0DB0) plus the `CsGuardLeave`/`CsGuardEnter` guard pair (0x1A22440/0x1A22420) and the luavm `WorkerChannelFlushedFlag`/`WorkerChannelResumeIndex`/`WorkerChannelFlushIndex` channel-1 wrappers (0x19E1AD0/0x19E1D40/0x19E1BA0) -- sub_732A80 has since left the list as `EngineLockPairStore` (0x732A90), the dead-this +0x184/+0x188 hero-entity keyed-slot pair store over the `VectorLowerBoundKeyed` 0x640AC0 lower-bound / `SetPairFields38` 0x86BFD0 record writers, and sub_732020 has since left the list as `SubObjTypeCWord0` (0x732030), the VM sub-object type-0xC host word-0 query feeding the PauseDebugTimeStep cached-word pair, and sub_732070 has since left the list as `SubObjTypeCWord20` (0x732080), its +0x20-word twin over the sub_1_7E2480 tail; see the README byte-identity table
(sub_72F820 has since left the list as `PauseDebugTimeStep` -- see above).  See the README byte-identity table.)

(sub_67CD10 has left the list -- it is `PauseDebugSyncMode`, the pause-debug mode-sync step (0x67CD20), now implemented in engine/gamemain_gui.cpp with its `sub_72F880` guarded sub-object word-read helper (0x72F890): under the pause-debug instance's +0x34 critical section it compares the live *( *(a2 + 4) + 0x80 ) count word against the instance's cached +0 word and, on a mismatch, forwards to the sub_72F820 pause-debug time step.  See the README byte-identity table.)

(sub_6B4A20 has left the list -- it is `SlotBlockEraseRange`, the +0xEC
slot-block container's _Rb_tree range erase, now implemented in
engine/gamemain_gui.cpp beside the slot-node container cluster; its whole-range
fast path is the clear-all branch `CGuiSlotBlockFree` already inlined.  See
the README byte-identity table.)

(sub_6B52D0 has left the list -- it is `SlotContainerEraseRange`, the +0x74
slot container's _Rb_tree range erase and the exact twin of
`SlotBlockEraseRange`, now implemented in engine/gamemain_gui.cpp beside the
slot-node container cluster; its whole-range fast path is the clear-all branch
`CGuiSlotBlockFree` already inlined, and its generic-path node-erase callee
sub_6B4E20 (`SlotContainerNodeErase`, the `SlotBlockNodeErase` twin) stays a
[remaining stub] here.  See the README byte-identity table.)

(sub_6B3310 has left the list -- it is `AttrChainListInit`, implemented in
engine/gamemain_gui.cpp beside the attribute-chain element release cluster;
see the README byte-identity table.)

(sub_57CEB0 has left the list -- the function containing 0x57CEB0 is the
80-byte thiscall wrapper `RecordArraySort` 0x57CE70 (0x57CE70 - 0x57CEC0),
now implemented in engine/gamemain_gui.cpp: it reads the engine-service impl
worker's +0x28 record-vector descriptor {first = +8, last = +0xC}, computes
(last - first) / 36 and forwards to the 412-byte merge-sort worker
`RecordMergeSort` 0x580880 (the sub_1_580870 name; (last - first) in ECX plus
the {count, temp, 0, first, 0, last} stack block -- `temp` being the
original's read of the never-written [esp-8] stack slot, modelled as an
uninitialized local).  Called from the sub_1_57B160 impl worker's insert
tail (0x57B231 -- the worker is now `RecordArrayInsertAbsent`, see the top
of this list) and from the orphan 4-byte thunk at 0x57C020 (no references
in the image).  `RecordMergeSort` itself joins the list as a new [remaining
stub] -- its sub_1_5816F0 / sub_1_582260 / sub_1_5821E0 / sub_1_582F00 /
sub_1_582B20 / sub_1_57BE00 / sub_1_5807C0 chain is unimplemented too.
Not byte-identical: the relative E8 call, the imul-magic signed divide by 36
and the __security_cookie prologue.  See the README byte-identity table.
IDA renamed sub_1_57CE60 -> RecordArraySort / sub_1_580870 -> RecordMergeSort.)

(sub_57B710 has left the list -- the function containing 0x57B710 is the
30-byte orphan `RecordInit` 0x57B700 (0x57B700 - 0x57B71E), now implemented
as **BYTE-IDENTICAL** naked asm in engine/gamemain_gui.cpp: it initializes
an engine-service registry record node -- out[+0] = ECX, out[+4] = EDX,
out[+8] = the second stack argument, and the pair-vector {begin, cursor,
end} triple at +0x14 / +0x18 / +0x1C zeroed (the empty listener pair-vector
descriptor), returning the out pointer.  usercall in the original (the out
pointer + the second value on the stack, the first two words in ECX / EDX,
callee-cleanup `retn 8`).  It carries no call or data references anywhere in
the image (orphan initializer sitting between the engine-service impl ctor
sub_1_57B420 and `RecordListenerPublish` 0x57B720).  See the README
byte-identity table.)

(sub_576480 has left the list -- it is implemented as
`CollectionRangeMoveSlot` 0x576480 (0x576480 - 0x576506, 134 B), the
usercall pair-move leaf of the collection-range slot family: `ecx` carries
the SOURCE slot and `esi` the DESTINATION slot (each an 8-byte
{key +0, shared-object pointer +4} pair).  It copies the source pair over
the destination and -- only when the two slots' shared objects differ --
rebalances the refcounts: the destination object is dropped
(`InterlockedDecrement` at `[+4]`, its vtable slot 1 thiscalled through
`ecx` when that reaches zero) and its destination object word cleared,
then the source object is lifted and its refcount bumped
(`InterlockedIncrement` at `[+4]` when non-null).  Returns the
destination slot.  All 15 call sites already route through it: the
collection-range cluster (`CollectionRangeConsume` 0x576EC0 x3,
`CollectionRangeReDispatchInner` 0x5775A0,
`CollectionRangeReDispatchTailInner` 0x577550,
`CollectionRangePopulateWorker` 0x577160 x2,
`CollectionRangePopulateUpWorker` 0x577380 x2 and
`CollectionRangeKeySwap_0` 0x577090) plus the five unnamed slot-shift
helpers sub_1_575AD0 0x575AE0 / sub_1_576160 0x576170 /
sub_1_576400 0x576410 / sub_1_576960 0x576970 / sub_1_576A40 0x576A50,
each of which loads `ecx`/`esi` and calls it in a shift loop.  Not
byte-identical: the `___security_cookie` global at 0x1D81668, the
relative `E8` to `@__security_check_cookie@4` (0x1519C2D) and the
`ecx`/`esi` usercall convention (reproduced here as an explicit
two-parameter function).  See the README byte-identity table.)



(sub_1A6DD30 has left the list -- it is implemented now as
`PauseLiteKeySlotInit` 0x1A6DD30 (0x1A6DD30 - 0x1A6DD4D, 29 B), the startup
static-initializer entry (the CRT _initterm table slot at 0x1AD70D0, between the
"Unnamed" 0x1A6DD10 and "DebugPause" 0x1A6DD50 entries): assigns the "PauseLite"
literal into the NUI box key slot g_dword_1DD3060 (SetSharedSlot(slot, lit, -1))
and registers the atexit release handler `PauseLiteKeySlotAtExit`
(0x1AC6100 - 0x1AC610A, the `mov ecx, 0x1DD3060; jmp ReleaseSharedSlot` thunk --
the sibling of the 0x1AC60F0 ("Unnamed", 0x1DD305C) and 0x1AC6110 ("DebugPause",
0x1DD3064) thunks that the neighbouring 0x1A6DD10 / 0x1A6DD50 initializers
register, and of `VideoQueryBoxKeySlotAtExit` sub_1AC2850), driven from a
static initializer object in engine\gamemain_gui.cpp (the same pattern as
`F3VideoQueryBoxKeySlotInit`).
Same shape as `VideoQueryBoxKeySlotInit` sub_1A5DAC0: the original's trailing
`pop ecx` discards the atexit handler argument the CRT's caller-cleanup _atexit
leaves on the stack.  g_dword_1DD3060 changes from the `int *` null model to a
real `F3SharedBuffer *` slot, so NuiBoxAttach's key compare now reads the real
9-byte "PauseLite" block -- it still fails the length / equality test against
the box's 13-byte "VideoQueryBox" key, so the same no-match branch runs as in
the original.  Not byte-identical: the relative E8 calls to SetSharedSlot /
atexit / ReleaseSharedSlot and the high-VA slot address.  See the README
byte-identity table.  IDA renamed sub_1_1A6DD20 -> PauseLiteKeySlotInit /
sub_1_1AC60F0 -> PauseLiteKeySlotAtExit.)

(sub_1A5DAC0 0x1A5DAC0 has left the list -- it is implemented now as
`VideoQueryBoxKeySlotInit` 0x1A5DAC0 (0x1A5DAC0 - 0x1A5DADD), the startup
static-initializer entry (the CRT _initterm table slot at 0x1AD5A58): assigns
the "VideoQueryBox" literal into the +0x130 video-query-box key slot
(g_unk_1DC2580, SetSharedSlot(slot, lit, -1)) and registers the atexit release
handler `VideoQueryBoxKeySlotAtExit` sub_1AC2850 (0x1AC2860 - 0x1AC286A, the
`mov ecx, 0x1DC2580; jmp ReleaseSharedSlot` thunk), driven from a static
initializer object in engine\gamemain_gui.cpp (the same pattern as
gamemain_package.cpp's F3OfferDataSlotsInit).  The original's trailing
`pop ecx` discards the atexit handler argument the CRT's caller-cleanup
_atexit leaves on the stack (verified at runtime under cdb: after startup the
slot holds the 13-byte "VideoQueryBox" shared block, refcount 1).  The
g_dword_1DD3060 "PauseLite" model flips from -1 to null in the same change --
NuiBoxAttach's key compare short-circuits on the null cur side into the same
no-match branch (the -1 model would fault reading *(cur+4) at VA 3 now that the
"VideoQueryBox" key block is real).  Not byte-identical: the relative E8 calls
and the high-VA slot address.  IDA renamed sub_1A5DAC0 ->
VideoQueryBoxKeySlotInit / sub_1AC2850 -> VideoQueryBoxKeySlotAtExit.)

(sub_19FAF90 0x19FAF90 has left the list -- it is implemented now as
`KoreKeyRecord` 0x19FAF90 (0x19FAF90 - 0x19FAF94), the 4-byte key object's
record getter (thiscall, plain `retn`): returns the Kore value record stored at
the object's +0x04.  Its only caller is `SlotElementPublish` sub_D6FE10
(0xD6FE10 - 0xD6FE6D, engine\gamemain_gui.cpp), which null-checks the record
before publishing the slot element -- the inlined `((DWORD **)key)[1]` read is
now a real call.  **Byte-identical**: `__declspec(naked)` inline asm of the
original's exact 4 bytes (`mov eax,[ecx+4]; retn`) -- no calls, no jumps, no
data refs, so the bytes match at any placement.  Defined in
engine\luavm.cpp and exported through engine\luavm.h with the
`KoreKeyRecordFn` thiscall function-pointer cast its call site dispatches
through.  See the README byte-identity table.  IDA renamed sub_1_19FAF80 ->
KoreKeyRecord.)

(sub_1346E60 0x1346E60 has left the list -- it is implemented now as
`ManagerSubTick` 0x1346E60 (0x1346E60 - 0x1346FC5), the +0x3C pad sub-object's
frame step (thiscall, plain `retn`), driven from `GuiInputManagerUpdate`'s
non-VM-state block after `FloatTimerDecrement` / `PadSubTick40`: the +0 armed
byte and the +4 pending state (-1 idle, 1 / 2 / 3 the three action arms) gate
the body, then the engine's pending-action queue is read through
`sub_658EE0(VmCoreSlot1C(KoreGetVMCore()))` (+0x40C count gate, the +0x408 /
+0x3F4 head / end validation with its +0x14 block compare, the +0x28
watermark) and only a queue count past the +8 watermark advances it; a head
+0x24 kind of 1 then dispatches the state -- 1: `ManagerSubClose(obj)` +
`NetSaveGamePublishFlags(saveGame, 0, 0, 1)`; 2: the 0x1DD8AD4 sound + `RefPairClear` +
`NetSaveGamePublishFlags(saveGame, 0, 0, 0)` + `CoreCloseStep(core)`; 3: `ManagerSubClose`
+ the sound + `RefPairClear` + `CoreCloseStep` -- every arm clearing +4 back to
-1. With it: `ManagerSubClose` sub_1346940 (0x1346940 - 0x13469B6, the object's
close step), `RefPairClear` sub_55B7D0 (0x55B7D0 - 0x55B7F0, the 153-call-site
{ owner, holder } pair reset), `CoreCloseStep` sub_674370 (0x674370 - 0x67439D),
`PauseDebugPlaySoundOwn` sub_6AD700 (0x6AD700 - 0x6AD7B7, the 212-call-site
2-arg sibling of `PauseDebugPlaySound`, == `PauseDebugPlaySound(obj, buffer,
srcSlot, obj + 0xCC)`) and the key-parameterised `MiniGameBarColorKeyPublish`
sub_1015550; `QuitToFrontEnd` sub_677320 (0x677320 - 0x6775DA) stays a
[remaining stub] behind `CoreCloseStep`. Not byte-identical: the relative E8
calls and the 0x10-byte stack scratch. Replaces the `ManagerSubTick` stub in
engine\gamemain_gui.cpp. See the README byte-identity table. IDA renamed
sub_1_1346930 -> ManagerSubClose / sub_1_55B7C0 -> RefPairClear /
sub_1_674360 -> CoreCloseStep / sub_1_677310 -> QuitToFrontEnd /
PauseDebugPlaySound_0 -> PauseDebugPlaySoundOwn / sub_1_1015540 ->
MiniGameBarColorKeyPublish.)

(sub_D87380 0xD87380 has left the list -- it is implemented now as
`CounterCollectionInvalidate` 0xD87380 (0xD87380 - 0xD8738E), the +0x48 counter
collection's deferred invalidation (thiscall): runs the new `CounterEntryClearAll`
sub_D86F90 (0xD86F90 - 0xD86FF5) over the whole entry list -- every non-null entry
loses its +4 active flag and, when its +8 publish flag was set, that flag is
cleared too and the entry republishes through CounterEntryRepublish over the
pause-debug sub's first +0x24 vector element's +0x24 owner (the count <= 9
F3InvalidParam guard) -- and then raises the collection's +0x1C rebuild-pending
flag (the flag CounterEntryUpdate raises and the collection's per-frame time tick
sub_1_D88060 at 0xD88070 -- implemented now as `CounterCollectionTick` --
consumes by rebuilding through CounterCollectionRebuild sub_D87CA0).
GuiDeferredFlush
(sub_6ACF00) is the only caller binary-wide. [NOT byte-identical]
placement-dependent (the relative E8 calls). Replaces the sub_D87380_stub in
engine\gamemain_gui.cpp. IDA renamed sub_1_D87370 -> CounterCollectionInvalidate
and sub_1_D86F80 -> CounterEntryClearAll; sub_D86F90 has left the list with it.
See the README byte-identity table.)

(sub_D81C40 0xD81C40 has left the list -- it is implemented now as
`CGuiInputCallbackActive` 0xD81C40 (0xD81C40 - 0xD81CCF), the context-sensitive
"active" gate over a CGUIInputCallback element (thiscall): resolves the element
through its +0x35 linked byte to the gui's current element
(sub_849D10(*(GetCGuiThisObject()+0x1C), 1, 0) == *(*(gui+0x1C)+0x30)), then
returns 1 only when the resolved element's +0x30 byte is set, its +0x31 / +0x32
bytes are both clear, and the CGui +0x44 pair-block's +0x18 object's vt[6]
query does not veto (gated on the block's +0x40 != 1). The sub_1_D82A70 element
walker (its type 1/2 elements) and the InteractionMenuClose sub_849D10 /
CGuiInputCallbackActive / sub_D82AC0 gate chain gate on it. [NOT byte-identical]
placement-dependent (the relative E8 calls to GetCGuiThisObject / sub_849D10 /
the vt[6] dispatch + the high-VA GetCGuiThisObject global). Replaces the
sub_D81C40_stub in engine\gamemain_gui.cpp; IDA renamed sub_1_D81C30 ->
CGuiInputCallbackActive. See the README byte-identity table.)

(sub_D827F0 0xD827F0 has left the list -- the CGUIInputCallback "DPAD close"
transition is real now: `CGuiInputCallbackClose` 0xD827F0 (0xD827F0 - 0xD828C5)
latches the element's +0x20 state word to 3 and the +0x24 timer float to 0.1f
(the 0x1D1512C .rdata constant), runs the couch-player attribute publish
sub_D825B0(obj, 1), publishes the "UI" / "SE_CONTEXT_SENSITIVE_DPAD_CLOSE"
shared-slot pair (SetSharedSlot x2 -> ContextSensitiveSoundPublish -> ReleaseSharedSlot x2) and
stops the 212 / 211 tutorial entries over VmCoreSlot58(KoreGetVMCore()), each
only while its KeyedEntryFlag67Get flag byte is clear -- the twin of the init
sibling sub_D832C0 (which latches +0x20 = 1 and publishes
"SE_CONTEXT_SENSITIVE_DPAD_INIT"). Reached from GuiDeferredFlush's two
per-player resets and sub_D833B0. Not byte-identical: the relative E8 calls,
the two 8-byte stack slots and the SSE movss latch. Replaces the
sub_D827F0_stub in engine\gamemain_gui.cpp; IDA renamed sub_1_D827E0 ->
CGuiInputCallbackClose. See the README byte-identity table.)

(sub_BD9480 0xBD9480 has left the list -- it is implemented now as
`KeyedEntryFlag67Get` 0xBD9480 (0xBD9480 - 0xBD94B2), the thiscall + retn 4
(obj, key) lookup of a keyed entry's +0x43 flag byte: it resolves the obj's +4
sub-object's 8-byte-node entry list (begin *(list+0x84), end *(list+0x88)) and
returns the first entry whose +0 key word equals the key's +67 byte, 0 on a
miss -- the same **node == key scan TutorialStoppedStep runs inline over this
list. CGuiInputCallbackClose's 212 / 211 gates use it (12 call sites
binary-wide, sub_D82C90's tutorial tail among them). Byte-identical:
`__declspec(naked)` emits the 50 bytes exactly (the original's do-while loop
shape reproduced, no calls / long conditionals / global refs); the C++ call
sites dispatch through the `KeyedEntryFlag67GetCall` `__thiscall` shim that
zero-extends AL. IDA renamed sub_1_BD9480 -> KeyedEntryFlag67Get. See the
README byte-identity table.)

(sub_D72D90 0xD72D90 has left the list -- the byte[this+0x94] one-shot menu
publish is real now: `InteractionMenuUpdate_0` 0xD72D90 (0xD72D90 - 0xD72EB2)
builds the 20-byte "ControlMethodIcon" element record (the +0 tag =
g_dword_1DD4320, the +4 slot shared from the menu's +0x90 wide-string slot,
+8 = 1 / +9 = 0 / +0xC = 0 / +0x10 = 14.0), push_backs it onto a local element
vector, then runs the two pause-debug publishes over the same owner
([[CGuiPauseDebugSub+0x24]+0x2C]+0x1C): the tagged collection's float reset
(sub_101A3C0) and -- over a copied element vector -- the tagged collection's
element apply + in-place teardown (sub_101AA70); the tail releases the slot
ref and destroys the vector. The five callees sub_7D87F0 / sub_101A3C0 /
sub_7D8280 / sub_101AA70 / sub_7D7E40 stayed on the list as [remaining stubs]
at the time; sub_101A3C0, sub_101AA70, sub_7D7E40, sub_7D8280 and sub_7D87F0
have since left it (see below).
Not byte-identical: the relative E8 calls, the __security_cookie prologue and
the high-VA g_dword_1DD4320 / g_float_1B29DEC globals are placement-dependent.
See the README byte-identity table. IDA renamed sub_D72D90 ->
InteractionMenuUpdate_0.)

Generated from the `[remaining stub]` markers in the decompile source:
*defined* = a stub function already exists in the source (no-op/partial body);
*leaf* = an original `sub_XXXXXX` referenced by stub markers but not yet defined at all.

**Total: 384 unique functions** (172 defined stubs, 220 leaf subs, before cross-module dedup).

(sub_10AA5A0 0x10AA5A0 has left the list -- the interaction-menu pair-collection
erase is real now: `PairCollectionEraseEntry` 0x10AA5A0 (0x10AA5A0 - 0x10AA627),
reached binary-wide only through the `PairCollectionEraseEntryThunk` 5-byte jmp at
sub_1019E40 (0x1019E40 - 0x1019E45), is the thiscall + `retn 8` publish target of
`InteractionMenuClose`'s +0x44 step (this = [*[CGuiPauseDebugSub+0x24]+0x2C]+0x1C,
the pair key (g_dword_1DD4360, [menu])): it lower-bounds the pair-key red-black map
at [obj+0x24] for {key1, key2} (`PairCollectionLowerBound` sub_1_10AA6F0 -- the
`PairCollectionDescend` descent plus the found-node-collapses-to-the-header rule),
keeps the MSVC debug assert (the descent's head lane non-zero and equal to [self]),
and -- when the descent lands off the map header -- erases that node with
`PairTreeEraseNode` sub_1_8542A0 and purges the descriptor lists through
`PairCollectionDescPurge` sub_1_10AA340 (its result is the return value); on a
header hit it just returns the header lane. The 24-helper pair-map / collection-tree
cluster it fans out into (`PairCollectionDescend` 0x10A9490 / `PairTreeRotateLeft`
0x8524F0 / `PairTreeRightmost` 0x852540 / `PairTreeLeftmost` 0x852560 /
`PairTreeRotateRight` 0x852580 / `PairTreeIterNext` 0x852730 / `CollTreeRotateLeft`
0x8523F0 / `CollTreeRightmost` 0x852440 / `CollTreeLeftmost` 0x852460 /
`CollTreeRotateRight` 0x852480 / `CollTreeIterNext` 0x8526C0 / `CollTreeEraseNode`
0x854FA0 / `CollTreeFreeSubtree` 0x8552F0 / `CollTreeEraseRange` 0x855370 /
`DescSpanReset` 0x10AAF70 / `DescSpanPushBack` 0x10AB0C0 / `CollTreeEqualRangeProbe`
0x10A9AB0 / `CollTreeEqualRangeCount` 0x10A9BF0 / `CollEraseTagRange` 0x10AB1E0 /
`CollTreeEntryBlock` 0x10AB770 / `DescSpanAssign` 0x10AAE80) left the list with it;
both first rejoin as defined no-op stubs since they are only reachable from the
purge's never-taken "span non-empty" branch, and both are real now (the
DescSpanAssign entry below). Not
byte-identical: the relative E8 calls, the __security_cookie prologue and the
high-VA exception machinery are placement-dependent. Replaces the sub_1019E40_stub
in `engine\gamemain_gui.cpp`; IDA renamed sub_1_1019E30 ->
PairCollectionEraseEntryThunk / sub_1_10AA590 -> PairCollectionEraseEntry plus the
24 cluster helpers as listed. See the README byte-identity table.)

(sub_10AB770 0x10AB770 has left the list -- `CollTreeEntryBlock` is real now:
0x10AB770 - 0x10AB866 (246 B) is the collection tree's resolve-or-insert of an
entry block for `*tag` -- the single-key lower-bound descent over the +0x25 nil
marker, the `DescSpanReserve` cap-0 window plus the `CollTreeInsertEntry` insert
on a miss, and the found node's +0x10 value block as the result (both debug
asserts kept).  It drags in the ten-helper collection-tree insert chain it is
built on: `CollTreeInsertEntry` sub_1_10AB5C0 0x10AB5D0 - 0x10AB765 (405 B --
the hint-based attach-point resolver) / `CollTreeInsertSlot` sub_1_10AB4E0
0x10AB4F0 - 0x10AB5C8 (216 B -- the 0x10AAB00 PairTreeInsertSlot twin) /
`CollTreeAttachNode` sub_1_10AB290 0x10AB2A0 - 0x10AB4E4 (580 B -- the
0x10AA7D0 PairTreeAttachNode twin over the 40-byte node, its count guard being
the original's >= 0xAAAAAA9) / `CollTreeNodeInit` sub_1_10AB110 0x10AB170 -
0x10AB1DB (107 B) / `CollTreeSlotNext` sub_1_10A8ED0 0x10A8EF0 - 0x10A8F79
(137 B -- the 0x10A8FB0 PairTreeSlotNext twin) / `CollTreeSlotEqual`
sub_1_852300 0x852310 - 0x852339 (41 B), and the span-window helpers
`DescSpanReserve` sub_1_10AAC10 0x10AAC20 - 0x10AAC6F / `DescSpanCopyRange`
sub_1_10A9E50 0x10A9E60 - 0x10A9E99 / `DescSpanAllocBuffer` sub_1_10A9140
0x10A9150 - 0x10A91BE / `DescSpanTooLongThrow` sub_1_10AAA10 0x10AAA20 -
0x10AAAAA.  Not byte-identical: the relative E8 calls and the
__security_cookie prologues are placement-dependent.  Replaces the
CollTreeEntryBlock no-op stub in `engine\gamemain_gui.cpp`; IDA renamed
sub_1_10AB760 -> CollTreeEntryBlock and the ten chain helpers as listed.
`DescSpanAssign` (0x10AAE80) was the other half of the same never-taken purge
branch and has left the list too -- see the next entry.  See the README
byte-identity table.)

(sub_10AAE80 0x10AAE80 has left the list -- `DescSpanAssign` is real now:
0x10AAE80 - 0x10AAF67 (231 B) is the 20-byte descriptor span's assign operator,
thiscall + `retn 4` over the {begin +0x08, end +0x0C, cap-end +0x10} window --
the self-assign no-op, the empty-source in-place clear, the in-place prefix
overwrite, the capacity append and the free-and-regrow path over
`DescSpanReserve`, returning the destination.  It drags in the three span-copy
leaves it is built on: `DescSpanClear` sub_1_10A9DC0 0x10A9DD0 - 0x10A9E07
(55 B -- the end word back to the begin word, the buffer kept; the original's
`end - end` count makes its memmove_s dead code) / `DescSpanCopyBlock`
sub_1_10A98D0 0x10A98E0 - 0x10A9912 (50 B -- the cdecl memmove_s block copy,
the caller pops the three words, a signed non-positive count skips it) /
`DescSpanCopyBlockEnd` sub_1_10A9910 0x10A9920 - 0x10A9954 (52 B -- the stdcall
`retn 0Ch` twin whose returned lane the caller stores as the new end, skipping
only a zero count).  Not byte-identical: the relative E8 calls and the
ebx / ebp / edi push-pop frame are placement-dependent.  Replaces the
DescSpanAssign no-op stub in `engine\gamemain_gui.cpp` -- the
`PairCollectionDescPurge` "span non-empty" branch runs the real assign; IDA
renamed sub_1_10A9DC0 -> DescSpanClear / sub_1_10A98D0 -> DescSpanCopyBlock /
sub_1_10A9910 -> DescSpanCopyBlockEnd.  See the README byte-identity table.)

(sub_10AA630 0x10AA630 has left the list -- the pair-map INSERT half of the
same cluster is real now: `PairCollectionInsertEntryForOwner` 0x10AA630
(0x10AA630 - 0x10AA650, 32 B) is the thiscall + `retn 8` shim its eleven HUD
binding call sites reach (`HolderTextBoxNodeInsert` 0x830F70 / `CGuiUiPanelBindingListAppend` 0x8312B0 /
sub_BED580 / CGuiUiPanelCounterBlockBuild / CounterCollectionBindingAppend / sub_138E540): it takes only (obj, key1,
desc) and supplies the pair map's key2 lane itself -- the pause-debug-sub's +0
owner object (`*GetCGuiPauseDebugSub()`) -- then tails into
`PairCollectionInsertEntry` sub_1_10AA490 0x10AA4A0 (0x10AA4A0 - 0x10AA597, 247 B),
which lower-bounds the pair map at obj+0x24 for {key1, key2}
(`PairCollectionLowerBound` 0x10AA700) and -- on a header landing (the pair
absent) -- allocates the 20-byte descriptor block (DescSpanReset over its +0x08 /
+0x0C / +0x10 lane words), runs `DescSpanPushBack` 0x10AB0C0 over it (the cap-0
drop path) and attaches the {key1, key2, block} triple through
`PairTreeInsertSlot` sub_1_10AAAF0 0x10AAB00 (0x10AAB00 - 0x10AAC19, 281 B --
the ordered descent, then either the equal node (out = {head, node}, flag 0) or
the attach slot through `PairTreeAttachNode` sub_1_10AA7C0 0x10AA7D0 (0x10AA7D0 -
0x10AAA1C, 588 B -- another compilation of the MSVC _Rb_tree insert template
already present as `MapInsertNode` sub_1_652B60, over the 28-byte node: color
+0x18 / nil flag +0x19 / the pair at +0x0C,+0x10 / the value lane at +0x14)); the
leftmost lane attaches straight away with side 1, a left descent landing
elsewhere first steps its {head, node} slot pair through `PairTreeSlotNext`
sub_1_10A8FA0 0x10A8FB0 (0x10A8FB0 - 0x10A9039, 137 B -- the 0x10A8FB0 twin of
`PairTreeIterNext` 0x852730, where a sentinel node steps to its +0x08 lane
instead of tripping the invalid-iterator path). On a hit the found node's +0x14
descriptor block takes `desc` instead. Either way the tail purges the
collection tree's descriptor lists for key1 (`PairCollectionDescPurge` 0x10AA350,
whose result is the return value); both debug asserts are kept. Not
byte-identical: the relative E8 calls, the __security_cookie prologues and the
high-VA ___security_cookie global are placement-dependent. Replaces the
sub_10AA630_stub in `engine\gamemain_gui.cpp` --
`CGuiUiPanelBindingListAppend`'s binding append now runs the real insert; IDA
renamed sub_1_10AA620 -> PairCollectionInsertEntryForOwner / sub_1_10AA490 ->
PairCollectionInsertEntry / sub_1_10AAAF0 -> PairTreeInsertSlot /
sub_1_10AA7C0 -> PairTreeAttachNode / sub_1_10A8FA0 -> PairTreeSlotNext. See
the README byte-identity table.)

(sub_C14180 0xC14180 has left the list -- the global name table's whole-table
clear + idle-time tick is real now together with its bucket free:
`NameTableFlushAndIdleTick` 0xC14180 (0xC14180 - 0xC141D0) runs
`NameTableBucketFreeAll` sub_C13A60 (0xC13A60 - 0xC13B5D -- the whole-bucket
clear: each head entry of the bucket's [+0x08, +0x0C) span is published as a
SendRemoveHudTopBoxPacket under the `NetHostSideActive` + `NetManagerHeld` pair,
has its +0x08 / +0x0C owned pointers released and is freed, and the tail slides
down through memmove_s until the bucket is empty) over every bucket of the
[+0x50, +0x54) span, then -- while the +0x00 / +0x01 state bytes are both clear
-- resets the +0x10 idle float to 0.01f and clears the +0x02 "entry set changed"
latch, and always adds 10.0 to the +0x10 float. `GuiDeferredFlush`'s +0x4C
flush step now runs the real clear + tick (the other three call sites sub_6AE980
/ sub_1_A13610 / sub_1_EB8CB0 are not yet ported and ignore the result). Not
byte-identical: the relative E8 calls, the SSE float moves and the high-VA float
constants dword_1B20208 (0.01f) / dword_1AEA70C (10.0f) are placement-dependent.
See the README byte-identity table. IDA renamed sub_1_C14170 ->
NameTableFlushAndIdleTick / sub_1_C13A50 -> NameTableBucketFreeAll.)

(sub_C7BDA0 0xC7BDA0 has left the list -- the GUI sub-object X
(*(*(CGUI+0x1C)+0x1C)) entity-ref queue drain is real now:
`EntityFieldQueueFlush` 0xC7BDA0 (0xC7BDA0 - 0xC7BECF) walks X's +0x10
threaded shared-handle queue (sentinel *(X+0x24), first node **(X+0x24), the
MSVC debug box re-validations kept as F3InvalidParam no-ops) and, per node,
resolves the +8 refbox's +0x14/+0x18 shared slot -- a dead shared object
releases the slot (PauseDebugSharedNodeRelease) while a live one passing the
(r+0xAC & 2) / (r+0x28 bit-27) entity gates has its field-27 object (the shared
EntityFieldAt(entity, 27) lookup) fed to sub_811CA0 [remaining stub] (the two
+0x9C byte-map flag zeroes); then both the +0x10 and +0x5C queues are freed
through `SharedHandleListClear` 0xC7FE80 (its identical twin sub_C7FF20 0xC7FF30
keeps its sub_ name, the sub_640AC0 / FieldArray8LowerBound precedent) and the
+0x84 list walk (PublishNodeListDrain, sub_1_C7B450 -- implemented, see the README
byte-identity table) runs (void; the ported function returns 0, every call site
ignores it). The `GuiDeferredFlush` +0x1C map-walk step
and the sub_D31530 / sub_C7C150-180-1B0 / sub_7EB280 call sites now run the
real drain. Not byte-identical: the relative E8 calls and the
__security_cookie prologue are placement-dependent. See the README
byte-identity table. IDA renamed sub_C7BDA0 -> EntityFieldQueueFlush /
sub_C7FE80 -> SharedHandleListClear.)

(sub_C13F60 0xC13F60 has left the list -- the name table's counter gate is real
now: `NameTableCounterGate` 0xC13F60 (0xC13F60 - 0xC13F93) returns 1 when the
[CGui+0x1C]+0x4C table's last entry (`NameTableLastEntry` sub_C13C60 -- which
had already left the list with the NameTableBucketTouch chain; its stale word
in the lists below is removed with this note) exists and either counter slot
fires -- the table's +0x03 / +0x04 counter-enable bytes gated against the
entry's +0x1D / +0x20 counter-value bytes (the same pair CGUIInputCallbackCounterRamp reads to
publish the two counters). Its one call site, `CGuiPauseStatusGate` step 4, now
runs the real gate; the no-op `sub_C13F60_stub` is gone. Not byte-identical:
the relative E8 call to `NameTableLastEntry` is placement-dependent. See the
README byte-identity table. IDA renamed sub_1_C13F50 -> NameTableCounterGate.)

(sub_BA83B0 0xBA83B0 and sub_132F250 0x132F250 have left the list -- they are
implemented now. `ElementProgressGate` 0xBA83B0 (0xBA83B0 - 0xBA83D5) is the
progress gate over the CGUI +0x1C sub-object's +0x18 child element, the
receiver `CGuiPauseStatusGate`'s step 5 passes: 1 only while `Flag49Byte()`
is set AND `*(float *)(obj + 0x54) > 1e-4f` (the shared `g_f32_1BCEB1C`
epsilon -- the same constant `CGuiGateCheckFull` subtracts from
`g_f32_1AE4618`); the original's `comiss` + `jbe` pair leaves a NaN progress
reading false, which the C++ `>` reproduces. The +0x54 float is the 0..1
progress value `PauseEntryProgressUpdate` (sub_1_BABC10, 0xBABC20 --
implemented, see the README byte-identity table) accumulates from the frame
delta on this same element layout (the +0x4C / +0x4D / +0x4E / +0x50 / +0x52
flag bytes, clamped to [0, 1] and posted as event 84 on reaching 1.0).
`Flag49Byte` 0x132F250 (0x132F250 - 0x132F256) is the `mov al,
byte_1D5C531` / `retn` getter of the +0x31 (49) flag byte of the 0x40-byte
static GUI record at 0x1D5C500 -- one of three sibling records (0x1D5C4C0 /
0x1D5C500 / 0x1D5C540) that `ContentsRecordTickAll` (sub_132F3C0,
0x132F3C0 -- implemented, see the README byte-identity table) walks
alongside every 64-byte-strided record over [0x1DDA800, 0x1DDAC00), running
`ContentsRecordTick` (sub_132F2D0, 0.0) whenever a record's +49 byte is
clear. The record
constructor `sub_132F280` (0x132F280) zeroes the first six dwords then sets
the +48 / +49 / +50 bytes to 1 / 0 / 1 -- exactly the `01 00 01 00` word pair
the original's .data holds at 0x1D5C530 -- and no instruction in .text ever
writes the +49 byte again (its only three references are reads), so it stays 0
in this build and the gate stays shut. Neither is byte-identical: `Flag49Byte`
carries the high-VA 0x1D5C531 moffs operand and the gate adds the relative E8
call plus the two high-VA global refs. Replaces the `sub_BA83B0_stub` in
`engine\gamemain_gui.cpp`; the `CGuiPauseStatusGate` step-5 call site now runs
the real gate. The sibling 0xBA83E0 thunk (a bare 5-byte tail forward to
`Flag49Byte`) stays a [remaining stub]. See the README byte-identity table.
IDA renamed sub_1_BA83A0 -> ElementProgressGate / sub_1_132F240 ->
Flag49Byte.)

(sub_8AF220 0x8AF220, sub_F32B40 0xF32B40, sub_F32D20 0xF32D20,
sub_F32C20 0xF32C20, sub_F47400 0xF47400 and sub_F47440 0xF47440 have left the
list -- they are implemented now as `ExpressionPerforming` 0x8AF220
(0x8AF220 - 0x8AF308) plus its field-57 handle cluster. `ExpressionPerforming` is
`CECExpressionPerformer`'s "is an expression performing" state getter (thiscall
-> BYTE; the class is the RTTI-confirmed `CECExpressionPerformer`,
`??_7CECExpressionPerformer@@6B@` 0x1B015FC): the +0x17 cached byte
short-circuits and returns +0x16 (the setter sub_8AE590 writes both), otherwise
the +4 owner must carry its +0x2C bit-25 field-array flag, the owner's field-57
object (the shared `EntityFieldAt` / sub_69BE50 lookup) builds the 12-byte
`{vftable, shared-node block, index}` handle through its vt[35] (offset 0x8C),
and when `Field57HandleReady` (sub_F32D20 -- the +8 index is not negative and
the handle resolves) accepts it the return is `Field57HandleNotify(handle, 11)`
(sub_F32C20), with the handle pair always released through
`PauseDebugSharedNodeFinalize`. `Field57HandleTarget` (sub_F32B40) is the
resolve half -- the handle's +4 `{object, refcount}` shared-node block (the
null-object path runs `PauseDebugSharedNodeRelease` first), the resolved
owner's bit-25 check, its own field-57 lookup, then a vt[0xB8] dispatch with
the handle's index -- and `FieldArray12Has` (sub_1_F47430, 0xF47440, the
tail-jump target) tests the target's 12-byte keyed entry array at +0x14 through
this module's `FieldArray12LowerBound` (the 0xF49240 twin of 0x6BA3D0),
returning 1 only when a slot's +0 key equals the message id. The neighbouring
`Field57TargetNotify` (sub_F47400, five other call sites) is the walk that
visits every entry object's vt[6] over the same [+0x1C, +0x20) range, then sets
the target's +0x4A byte and runs its vt[25] tail. The gate drives the CECExpressionPerformer update's
(sub_8AFC00, vtable slot 18) blend-weight ramp and
`ExpressionPerformingPacket` broadcast, the sub_8B0200 start path's +0x74 gate,
and -- ported here -- `CGuiPauseStatusGate`'s field-177 gate over the player
entity, which now runs the real check. [NOT byte-identical] placement-dependent
(the relative E8 calls, the `__security_cookie` prologues, and the indirect
vt[35] / vt[0xB8] / vt[6] / vt[25] dispatches + the `FieldArray12Has`
security-cookie prologue). Replaces the `sub_8AF220_stub` in
`engine\gamemain_gui.cpp`; IDA renamed sub_1_8AF210 -> ExpressionPerforming /
sub_1_F32B30 -> Field57HandleTarget / sub_1_F32D10 -> Field57HandleReady /
sub_1_F32C10 -> Field57HandleNotify / sub_1_F473F0 -> Field57TargetNotify /
sub_1_F47430 -> FieldArray12Has / sub_1_F49230 -> FieldArray12LowerBound_1.
See the README byte-identity table.)

(sub_9F8AB0 0x9F8AB0, sub_9FAF70 0x9FAF70 and sub_9FD880 0x9FD880 have left
the list -- they are implemented now as `EventQueuePost` 0x9F8AB0
(0x9F8AB0 - 0x9F8C93), the 68-byte record ctor `EventRecordCtor` 0x9FAF70
(0x9FAF70 - 0x9FAFD3), the record copy ctor `EventRecordAssign` 0x9FB950
(0x9FB950 - 0x9FB9F3), the count step `EventListCountAdd` 0x9FD3D0
(0x9FD3D0 - 0x9FD4C8) and the 76-byte-node push `EventListPushRecord` 0x9FD880
(0x9FD880 - 0x9FD8E6). `EventQueuePost` is the engine's 211-caller typed-event
post over the event system every call site resolves through
`sub_658EE0(VmCoreSlot1C(KoreGetVMCore()))`; see the README byte-identity
table.)

(sub_9EE3E0 0x9EE3E0 and sub_9EE270 0x9EE270 have left the list -- they are
implemented now as `VmCoreField1CWhenSlot6` 0x9EE3E0 (0x9EE3E0 - 0x9EE418),
its mirror `VmCoreField1CWhenNoSlot6` 0x9EE420 (0x9EE420 - 0x9EE458) and the
switch-guarded reader `SwitchedVmCoreSlot1C` 0x9EE270 (0x9EE270 - 0x9EE2F5).
The two readers are the 56-byte thiscall VM-state-driven +0x1C field-reader
pair (the unused *(obj + 4) load, the VM core's vtable-slot-6 dispatch -- the
CMainGameComponent slot-6 stub, always 0 in this binary -- and the
VMStateByte / VmCoreSlot1C(KoreGetVMCore()) direct read); `SwitchedVmCoreSlot1C`
is the cdecl, no-arg VmCoreSwitchEnter-guarded reader (the saved-core restore
on both exits) -- the former "[remaining stub]" sub_9EE270, whose "~8-callee
entity-chain walker" note was stale. All three live in
`engine\gamemain_gui.cpp`; the two readers are exported through
gamemain_internal.h and replace the gamemain_net.cpp combined
`VmCoreSlot9EE3E0Or420` copy. [NOT byte-identical] placement-dependent.
IDA renamed sub_1_9EE3D0 -> VmCoreField1CWhenSlot6 /
sub_1_9EE410 -> VmCoreField1CWhenNoSlot6 / sub_1_9EE260 ->
SwitchedVmCoreSlot1C. See the README byte-identity table.)

(sub_8606A0 0x8606A0 and sub_860370 0x860370 have left the list -- they are
implemented now as `HasMode` 0x8606A0 (0x8606A0 - 0x8606DD) and `FindModeEntry`
0x860370 (0x860370 - 0x86043C): the `CECEntityModeManager` mode queries.
`FindModeEntry` (thiscall + `retn 8`; the 2-word out pair and the
`NEntityModes::EEntityModeType` key on the stack) walks the manager's circular
`+0x00`-linked mode chain -- `+0x14` = the chain's "prev / begin" anchor,
`+0x28` = the head / end sentinel whose `*sentinel` is the first entry --
starting at `*(*manager + 0x28)`, comparing each entry's mode object
(`entry + 0x08`) vtable slot 1 (the mode-type getter the 0x862A20 serialiser
publishes as "ModeType"), and returning `{anchor, entry}` on a hit or
`{anchor, sentinel}` (the not-found marker callers test against
`*(manager + 0x28)`) otherwise. `HasMode` (thiscall + `retn 4`) is
`CECEntityModeManager::HasMode` -- the manager's "HasMode" Lua method the
0x863B30 binder registers through
`CLuaECFunction1Parameter<CECEntityModeManager, bool, EEntityModeType>` -- and
answers whether `FindModeEntry`'s result differs from the end sentinel. Its only
ported caller is `CGuiPauseStatusGate`'s field-25 quad-check (mode types
8 / 9 / 32 / 20), which now runs the real search. [NOT byte-identical]
placement-dependent (the relative E8 calls + the indirect vt[1] dispatch + the
`__security_cookie` prologue `FindModeEntry` carries); the original's per-pass
MSVC invalid-iterator assert over the anchor is an `F3InvalidParam` no-op.
Replaces the `sub_8606A0_stub` in `engine\gamemain_gui.cpp`; IDA renamed
sub_1_860360 -> FindModeEntry / sub_1_860690 -> HasMode. See the README
byte-identity table.)

(sub_7D5FA0 0x7D5FA0 has left the list -- it is implemented now as
`EitherPlayerField37Gate` 0x7D5FA0 (0x7D5FA0 - 0x7D5FEB), the CGuiPauseStatusGate
ladder's gate 12: `Field37Gate(GetPlayerEntity(1))` and, only while that is 0,
`Field37Gate(GetPlayerEntity(0))`, returning 1 when either player's entity
answers non-zero. Its whole chain leaves the list with it --
`Field37Gate` (sub_7D5AF0 -- the entity's +0xAC bit-1 / +0x2C bit-5 flag gate
over `EntityFieldAt(entity, 37)`), `Field312FlagByte` (sub_918500 -- the
field-312 flag byte over the field object's owning entity's +0x4F bit-0 flag)
and `ByteAt0D` (sub_1141CA0 -- the +0x0D byte getter). [NOT byte-identical]
placement-dependent (the relative E8 calls + the `__security_cookie`
prologues); `ByteAt0D` is kept as plain C++ per the trivial-getter convention.
Replaces the sub_7D5FA0_stub in `engine\gamemain_gui.cpp`; IDA renamed
sub_1_7D5F90 -> EitherPlayerField37Gate / sub_1_7D5AE0 -> Field37Gate /
sub_1_9184F0 -> Field312FlagByte / sub_1_1141C90 -> ByteAt0D. See the README
byte-identity table.)

(sub_6A8A90 0x6A8A90 has left the list -- it is implemented now as
`NetSessionIsLocalPlayer` 0x6A8A90 (0x6A8A90 - 0x6A8AAA), the net-manager
local-player gate: GetNetManager() -> NetManagerSlot10 (the +0x10 session
object) -> the session's Id field (+0xB8, read by
Concurrency::details::SchedulingRing::Id) == 1, returned as a branchless 0/1.
The pervasive boolean predicate behind the player-slot / display-mode selectors
(sub_849D10 / GuiSetDisplayMode_0 / sub_1_849D00) and the
GuiDeferredFlush player-slot reset. (sub_1_849DC0 has since left the list too --
it is implemented now as `GetPlayerSlotElement74` 0x849DD0 (0x849DD0 - 0x849DF7,
39 B), the byte-for-byte twin of `GetPlayerSlotElement` over the same selector's
+0x74 / +0x78 field pair; see the README byte-identity table.) [NOT byte-identical] placement-dependent
(the relative E8 calls to GetNetManager / NetManagerSlot10 / SchedulingRing::Id).
Replaces the sub_6A8A90_stub in `engine\gamemain_gui.cpp`; IDA renamed
sub_6A8A90 -> NetSessionIsLocalPlayer. See the README byte-identity table.)

(sub_10A9EA0 0x10A9EA0 has left the list -- it is implemented now as
`CounterCollectionTimeTick` 0x10A9EA0 (0x10A9EA0 - 0x10A9F94), the counter
collection's frame-time tick (thiscall + `retn 4`): the in-order walk of the tag
map at [obj+4] over `CollTreeIterNext` (the map's head lane is [obj+4] and its
header block *([obj+4]+0x18) == [obj+0x1C] -- the layout `CounterCollectionFind`
/ `CounterTagEntryBlock` resolve a tag through), and for every map node every
4-byte entry of that node's value-block entry list ([node+0x18, node+0x1C), the
block's {+8 begin, +0xC end} window) is dispatched as `entry->vt[4]() == 1` ->
the entry value-state recompute else `entry->vt[3](entry, dt)`; the per-node and
per-entry _Stl_checked re-validations stay F3InvalidParam no-ops. Its callee
`sub_10DE7D0` has left the list too -- it is implemented now as
`CounterEntryValueRefresh` (see the next note). The sibling walkers
that fan out vt[1] (0x10A9FA0) and vt[2] (0x10AA040) over the same map were never
on the list and stay unimplemented. Replaces the sub_10A9EA0_stub in
`engine\gamemain_gui.cpp`; IDA renamed sub_1_10A9E90 -> CounterCollectionTimeTick.
See the README byte-identity table.)

(sub_10DE7D0 0x10DE7D0 has left the list -- it is implemented now as
`CounterEntryValueRefresh` 0x10DE7D0 (0x10DE7D0 - 0x10DEA16, 582 B), the
counter-collection entry's value-state recompute (thiscall + `retn 8`: the
entry in ECX -- both callers hand it the entry pointer minus 8 -- the frame
time on the stack, which the body never reads, and a changed-flag out
pointer): it re-resolves the entry's {+0x0C, +0x10} attribute pair through
the `sub_1014550` / `SimValueOpacityScaleGet` / `SimValueColorResolve`
readers, clamps the resolved opacity into (0, 1] and writes it to +0x30
(publishing the idx-15 particle-collection float), writes the resolved
colour's lane 0 into +0x34 (publishing idx-9; the g_byte_1D3FF04 force byte
republishes unconditionally) and -- behind the StateBlockRectProbe rect-probe gate
over the core-state block -- writes the colour triple into +0x20 (publishing
the idx-6 Vec3); each publish fires only while the entry carries a particle
collection (+0x38). The tail re-attaches / detaches the collection
(`CounterEntryCollectionSync` sub_1_10DE3D0, 0x10DE3E0 - 0x10DE576 -- the
CTrackingPointer shared node + `ParticleCollectionCreate` + the idx-9 /
idx-1 / VM-core `VmCoreSubBlockSplice` / g_byte_1D3FF03-gated quat reset /
Vec3 / opacity seed, or `ParticleCollectionDetach0` + `ParticleCollectionRelease11`
+ the +0x38 clear) when the had-collection flag flips against the validity
flag. The `SimValueColorResolve` (sub_1_1014D80, 0x1014D90) /
`SimValueColorTint` (sub_1_1014C80, 0x1014C90) / `ColourChannel0Seed`
(sub_1_417C40, 0x417C50) colour-reader pair, the NParticleSystem::ThreadedInterface
poster family (`ParticleCollectionValueSet15` / `...Set9` / `...SetVec3` /
`...SetQuat` / `...Set1` / `ParticleCollectionRelease11` / `ParticleCollectionDetach0`
/ `ParticleMessagePost` / `ParticleCollectionResolve` / `ParticleCollectionCreate`
-- the 0x20FC364 queue spinlock + the hHandle wakeup) and the
`QuatBlendFromAngleAxis` / `VmCoreSubBlockSplice` / `FallbackFlagByte` leaves
are implemented with it; the message pool (`ParticleMessageAlloc` /
`ParticleMessageQueuePush`), the collection slot resolver
(`ParticleCollectionSlotResolve` / `ParticleSetTrackingMessage19` /
`QueueNodeSplice`) and the resample chain (`SimValueTransformSample` /
`StateBlockResample` / `VecComponentDouble` / `ComponentVecLength` /
`StateBlockColourWrite`) stay documented no-op stubs, so the posters post
null messages and the attach resolves no collection. SpinlockAcquire /
SpinlockRelease (gamemain_audio.cpp) became non-static for the poster queue
tail. Replaces the sub_10DE7D0_stub in `engine\gamemain_gui.cpp`; the
CounterCollectionTimeTick vt[4]() == 1 call site now runs the real recompute.
See the README byte-identity table.)

(sub_1016720 0x1016720 has left the list -- it is implemented now as
`AttrChainElementRelease` 0x1016720 (0x1016720 - 0x1016848), the attribute-chain
element release (the sub_1016AB0 owner-attribute-write tail and the sub_119C7A0
+0x24 settings re-resolve): null-checks the value / owner pair, builds the
28-byte collection list (`AttrChainListInit` sub_1_6B3300 0x6B3310 -- the +0x00
4-byte owner box / the +0x14 12-byte self-referencing header / the +0x18 count,
whose count step `AttrChainListCountAdd` sub_1_6B3520 0x6B3530 and 12-byte node
push `AttrChainListPush` sub_1_6B39D0 0x6B39E0 are new too), walks the tree under
the value argument collecting every node whose +0x04 attribute entry is kind 2 or
kind 5 with a live value (`AttrNodeCollect` sub_1_1016430 0x1016440, its child
enumeration `AttrNodeChildFill` sub_1_10154E0 0x10154F0 over the +0x34 table's
sub_D30110 resolver), releases each collected kind-2 value through
`HandlePairRelease` sub_1_1327EC0 0x1327ED0 or kind-5 value through
`HandleVectorRelease` sub_1_13A77D0 0x13A77E0 (both over `HandleQuadRelease`
sub_1_10ABB40 0x10ABB50) and tears the list down through the existing
`SlotBlockSublistFree`. Three leaves left the list with it: sub_1327ED0 and
sub_13A77E0 (the OwnerElementRelease kind-2 / kind-5 element steps, previously no-op stubs
-- that owner element walk now really releases) and sub_10ABB40 (the deferred
handle quad release). Of the AK::Memory pool pair behind the "CArray<T>" child array,
`AkMemoryManagerGet` (sub_1_19EB570 0x19EB580 - 0x19EB5AB) has left the list too --
the 43-byte pool singleton accessor (the one-time AK-pool init +
`atexit(AkPoolAtExit)` registration the `AkDebugAlloc` / `AkDebugFree` path shares
through `g_dword_4_2127278`, then the manager object at 0x2124188 as the thiscall
`this` of `AkPoolAlloc` / `AkMemoryManagerFree`), while its block-return sibling
`AkMemoryManagerFree` (sub_1_19EAF30 0x19EAF40 - 0x19EB0C0, the 12-bucket free-list
/ allocation-counter bookkeeping) stays a documented no-op. Replaces the sub_1016720_stub
in `engine\gamemain_gui.cpp`; see the README byte-identity table.)

(sub_1016850 0x1016850 has left the list -- it is implemented now as
`AttrChainElementInvalidate` 0x1016850 (0x1016850 - 0x101697A), the attribute-chain
element-invalidate step (the `g_dword_1DD4280` ".BuildingInfo" / `g_dword_1DD4284`
"LowerElements.InteractionMenuRight" SimValue resolve pair in
`InteractionMenuUpdate`'s g_byte_1D14F87 gate, and the PauseDebugModeRefresh (sub_10DAB50) per-frame step's
live-VM-core pause path): it runs the SAME null-checked collection walk as the
`AttrChainElementRelease` note above (the 28-byte list build + the tree walk under the
value argument with the owner as the attribute-entry slot) but only MARKS each
collected element instead of releasing it -- a kind-2 value through
`PairElementSetResetFlag` sub_1_132AC30 0x132AC40 (the thiscall + `retn 4` setter of
the element's +0x22C reset byte, byte-identical naked asm over the original 13 bytes;
it leaves the list too) and a kind-5 value by writing its +0x84 reset byte directly
(the tail step `HandleVectorRelease` runs once the {object, refcount} pair vector has
been released) -- then the list is torn down through the existing
`SlotBlockSublistFree` and the owner box freed. The third sibling sub_1016980 stays on
the list (its `sub_13A7630` "TextID" refresh callee is still missing). Replaces the
sub_1016850_stub in `engine\gamemain_gui.cpp`; IDA renamed sub_1_1016840 ->
`AttrChainElementInvalidate` / sub_1_132AC30 -> `PairElementSetResetFlag`. See the
README byte-identity table.)

(sub_1015190 0x1015190 has left the list -- it is implemented now as
`SimValueOpacityScaleSet` 0x1015190 (0x1015190 - 0x1015213), the resolved-SimValue
opacity rescaler: it tests the stored opacity's scale (`SimValueOpacityIsRaw`
sub_1014630 -- the keyed-map "opacity" entry above the 0.09765625f g_f32_1D37A1C
bound) against the scale-flag byte and returns the test when the scales already
match or an object is null; otherwise it reads the opacity normalized to the raw
0..1024 scale (`SimValueOpacityRawGet` sub_1014440, the fraction -> `*1024.0f`
migration below the bound) and -- flag set: at or below the bound scale up by
1024.0f, flag clear: above the bound scale down by 1/1024 (the new
`g_f32_1B43C80` global) -- writes it back through `SimValueOpacityWrite`. Both
helpers left the list with it. The GuiNodeListTimeTick call site now runs the
real rescale; see the README byte-identity table.)

(sub_10143B0 0x10143B0 has left the list -- it is implemented now as
`SimValueOpacityWrite` 0x10143B0 (0x10143B0 - 0x101443A), the resolved-SimValue
opacity writer and the `SimValueNumberSet` tail: validates the resolved value
and the owner, reads the owner attribute interface's keyed-map "opacity" entry
(the `hash("opacity")` key global, now named g_dword_20B6180 by its
sub_1A4A9F0 / 0x1A4AA00 init) and writes the new opacity back through the
interface's vt[18] (`retn 0Ch`). It keeps the original's scale migration --
below the 0.09765625f bound (g_f32_1D37A1C = 100/1024) the incoming 0..1
fraction is scaled by 1024.0f (g_f32_1AF4B6C), at or above it the stored
opacity is re-written unchanged -- and reuses the `KeyedMapGetInt` / `KeyedMapFindEntry` pair from the
sub_1013B00 pass. Replaces the sub_10143B0_stub in
`engine\gamemain_gui.cpp`; the SimValueNumberSet call site now runs the real
write. See the README byte-identity table.)

(sub_1013B00 0x1013B00 has left the list -- it is implemented now as
`SimValuePointGet` 0x1013B00 (0x1013B00 - 0x1013BC1), the resolved-SimValue
point fetch and the `SimValueAnchorGet` head: zeroes the out vector, then
walks the value through the owner attribute interface's vt[22] chain (at most
101 steps), accumulating the command point of every element whose interface
vt[3] named-int query (the COMMAND_PLAY key) hits. It brings the whole helper
chain with it: `SimValueCommandPointGet` 0x1013A50 (the keyed-map
{COMMAND_PLAY, COMMAND_PAUSE, COMMAND_GOTOTIME} point read, passed through by
bit pattern), the shared keyed-map pair `KeyedMapFindEntry` 0x19EA6C0 /
`KeyedMapGetInt` 0x19EA730 (the +0x1C flag bit 0 selects the +0x44 bucket
array over the +0x20 one, the +0x1F count byte, the 8-byte entries compared
on their first word masked to 0x7FFFFFF), and the three CVector3 helpers
`Vector3Set` 0x19F9A50 / `Vector3Zero` 0x19F9A70 / `Vector3Accumulate`
0x19F99A0 (the last three plus KeyedMapFindEntry are byte-identical naked
asm; the Vector3Add name stays with the luavm.cpp CVector3 "__add" member).
The three COMMAND_* hash globals (g_dword_20B6184 / g_dword_20B6188 /
g_dword_20B618C) keep their startup-init values -- the sub_1A4A640 /
sub_1A4A680 / sub_1A4A6C0 init-pointer-table inits stay [remaining leafs].
Replaces the sub_1013B00_stub in `engine\gamemain_gui.cpp`; the
SimValueAnchorGet call site now runs the real point fetch. See the README
byte-identity table.)

(`SaveGameValueAppend` 0x753EB0 has left the list -- the 12-byte constant-argument
thiscall thunk over the engine's CNetSaveGame is implemented now (`push 0 / 1 / 1`
then the relative call into NetSaveGamePublishFlags, i.e. `NetSaveGamePublishFlags(saveGame, 0, 1, 1)`;
the 0x754880 binder registers it as the Lua "DoHeroSaveOnly" binding, and the +0x44
value-publish tail -- `ValuePublish` / sub_CC44B0 / sub_CC4810 / InteractionMenuValueOwnerWrite
(sub_CC4B70) / sub_CC6F60 / sub_CC7290 / sub_CC7570 / sub_D0BD90 / sub_1081B70 -- reaches it from
`ValuePublish`'s save-game branch). It joins `NetSaveGamePublishFlags` 0x753A80 (0x753A80 -
0x753DB0 -- the Lua "SaveGame" publish body and the shared target of the whole
0x753xxx save-game thunk family; the 3-flag sibling of `NetSaveGamePublish`, now fully
implemented -- the sub_753A80_stub is gone and the real body runs the whole publish chain)
under `engine\gamemain_gui.cpp`. See the README byte-identity table.)

(EngineServiceInsert 0x18E8C40 is implemented -- the 17-byte engine-service
 registration wrapper (thiscall + `retn 8`: `edi = *(this+4)` = the impl, then
 the inner with the registry key and the listener object) -- together with
 `EngineServiceInsertInner` 0x57B3A0 and its whole registry chain:
 `RecordArrayLowerBound` 0x57CEC0 (the classic lower_bound over the impl's +0x28
 sorted 36-byte record array, publishing the running pointer through the 8-byte
 {index, record} iterator), `RecordListenerPublish` 0x57B720,
 `CountedPairVectorAppend` 0x57BF60, `CountedPairVectorInsert` 0x57CCE0 and
 `DisposeObjectWithFlagOne` 0x57D350 (the generic `obj->vt[0](obj, 1)` SEH
 handler). `CountedPairVectorInsertShift` 0x57DBC0 -- the 538-byte
 pair-vector splice/grow leaf under `CountedPairVectorInsert` -- has left the
 stub list together with its whole chain: sub_57DDD0 ->
 `CountedPairVectorTooLongThrow` 0x57DDE0 (the 0x1FFFFFFF length guard) /
 sub_5801A0 -> `CountedPairVectorBufferAlloc` 0x5801B0 and sub_5807C0 ->
 `CountedPairRangeRelease` 0x5807D0 (already real) / sub_5813F0 ->
 `CountedPairRangeConstruct` 0x581400 / sub_580820 -> `CountedPairRangeFill`
 0x580830 / sub_580100 -> `CountedPairRangeConstructTo` 0x580110 / sub_580CB0
 -> `CountedPairRangeAssign` 0x580CC0, plus the splice shift worker sub_580150
 -> `CountedPairShiftAssignUp` 0x580160 over sub_582770 ->
 `CountedPairRangeShiftAssign` 0x582780. See the README byte-identity table.)

(`GuiInputManagerFlush` 0xBB15D0 has joined the list -- it is the *second*
method on the +0x18 GUI input-manager object (the one `GuiInputManagerUpdate`
0xBB17C0 runs over), the "session / network state changed, flush the input
manager" step. Its +0x44 map-lookup head and its +0x24 pending-reset block are
real now, and `MenuModeFieldSet` 0xD2F650 / `MenuSlotAllowed` 0xD2F6A0 /
`MenuSlotElementRelease` 0xD2F8E0 / `SlotIdentityInstall` 0xC0F930 are
implemented, and its last two callees have since left the list too
(`AudioEmitterNotify` 0xBA9250, `GuiDeferredElementDetach` 0x6AFA50,
`MenuElementOwnerLookup` 0x851850, `HeapManagerBucketRelease` 0x18FB5B0 and
`HeapManagerNamedSlotAcquire` 0x18FAAF0 are all implemented -- see the README).

(`HeapManagerBucketRelease` 0x18FB5B0 has left the list -- the heap manager's
single-bucket release is real now (thiscall + `retn 8` over the manager:
under the stru_20FC8AC section, the +0x20 bucket block's per-bucket +0x21C
pending-load clear or the entry's vt[4](a3, 2500) unload, then the +0x1C
current-bucket park at 7 plus the rebuild), together with the rebuild it tails
into: `HeapManagerBucketRepark` sub_1_18F9170 (0x18F9180 - 0x18F934F, 463 B --
the +0x224 global-pending gate, the pending-load drain + the vt[2] unload sweep,
the +0x223-remapped live/state target scan, the bucket-6 idle unload with its
recursion, and the cached/forced release-down + the +0x1C write). The rebuild's
other four call sites (`sub_1_18F9340` 0x18F9350 / `sub_1_18FA540` 0x18FA550 /
`sub_1_18FB130` 0x18FB140 and the unanalysed 0x18F90A0 tail) are still
[remaining stubs]. See the README byte-identity table.)

Its five call sites
(`sub_68A8F0` 0x68D54C / `sub_68EF70` 0x68F144 / `sub_1344D50` 0x1344DAF +
0x1344E02 / `sub_1344E20` 0x1344FAD) are all still stubs, so it has no call
site in this build. See the README byte-identity table.)

(PauseDebugSubTick 0xDA6780 has left the list -- the pause-debug sub-object per-frame tick is real now together with
its whole leaf cluster: `CountedPairAssign` sub_6937F0 (the thiscall + `retn 4` counted-pair copy),
`PauseSubStaleGate` sub_DA5CB0 (the VM-state / engine-lock staleness gate over the +0x28 / +0x2C watermark pair),
`PauseSubFrontValue` sub_DA80D0 (the container's front-node value pair behind the two `_STL_VERIFY` cursor checks)
and `PauseSubUnlinkFront` sub_DA8370 (the 8-byte-out-pair wrapper over `PauseSubUnlinkEntry` sub_DA81F0, which was
already implemented). Its only remaining callee is `PauseDebugSubGate` sub_D7EB60, also already real. See the README
byte-identity table.)

(NameTableBucketTouch 0xC141D0 has left the list -- the global name table's per-hash
bucket touch is real now together with its whole helper chain: `NameTableLastEntry`
sub_C13C60 (the [+0x50, +0x54) bucket-span last-entry probe), `NameTableBucketRemoveId`
sub_C13960 (the per-bucket entry removal -- each matching entry of the bucket's
[+0x08, +0x0C) span releases its +0x08 / +0x0C owned pointers, is freed and the tail
slides down through memmove_s -- plus the SendRemoveHudTopBoxPacket send under
`NetHostSideActive`), `NameTableCounterPublish` sub_C13410, `CounterIdValueGet`
sub_135DA40 / `CounterIdValueSet` sub_135DA80 / `CounterTagEntryBlock` sub_10AA100 (the
sub_10AA190 twin) and `NameTableNodeChainFree` sub_C17EE0 / `NameTableCounterListClear`
sub_C18060 (the +0x5C counter-list free + self-link re-init). The packet-send callee
`sub_686DE0` 0x686DE0 has joined the list as `PacketManagerSendPacket` -- the real
staging (the +0x94 / +0x40 gate, `PacketTypeClientBand` 0x6A8730, the
CApplicationPacketHeader + CNetEntityUniqueID build over `NetEntityUniqueIDSetPair`
0xC0FD30 and the LIONHEAD CStaticBuffer<2048> / CBinaryStreaming / CWriteStream frame
over the CBuffer / CStreamingMethod ctors) -- but its four vftable dispatches and the
`sub_685920` / `sub_685A90` record-append paths stay documented no-op stubs, so the
send still has no observable effect. `PauseDebugSubDropKey`
0xDA6320 is the one caller that hashes a key and touches the table, so the pause-debug
pair's key drop now really mutates the name table. See the README byte-identity table.)

(CollectionRangeTailWorker 0x577430 has left the list -- the per-step heap-pop of
`CollectionRangeConsumeTail` 0x576E70 is real now over the [a3, a5) slot span, and
so is its whole chain: `CollectionRangeEntryCopy` sub_574D10 (the refcount
pair-copy leaf -- lifts a {key, object} pair and bumps the object's +4
refcount), `CollectionRangeReDispatchTailInner` 0x577550 (IDA's
`CollectionRangeReDispatchInner_0` -- moves the root slot over the vacated hole,
copies the caller's entry, re-populates from index 0 through
`CollectionRangePopulateWorker` 0x577160 and releases the entry again) and
`CollectionRangeEntryRelease` sub_56E380 (the refcount pair-release leaf -- the
vtable-slot-1 dispatch at zero plus the entry's object-word clear). The only
callee left without a body of its own is the already-implemented
`CollectionRangeMoveSlot` 0x576480. See the README byte-identity table.)

(CGuiTick 0x6ADF50 is implemented -- the NUI::CGUI vtable slot 3 per-frame tick,
 `engine/gamemain_gui.cpp` (0x6ADF50 - 0x6AE0EE, 417 B). Its whole slot chain is
 real now: the +0x48 tick-time store (`SetTickTimeDouble`, sub_D951A0 -- IDA
 renamed it, its only caller being the tick itself), `GuiSubObjectTick`
 sub_D2F740, the engine-time delta, the `VMStateByte` /
 `StartupComponentGateByte` gate pair with
 the +0x11C / pause-debug BL probe (`GuiMapLookup` sub_BB1420 /
 `PauseDebugPairHasEntry` sub_BBD6E0) and the shared vt[12] /
 `PauseLabelRefresh` sub_7D5650 dispatch, then the `GuiRootSlotTickNoop`
 nullsub_3625 / `GuiPendingModeApply` sub_D9B560 / `CGuiContainerWalk` sub_6ADDF0
 tail. The tick-rate double getter sub_673C70 is implemented now (`GetTickRate`,
 see the "has left the list" note below), so the slot calls it instead of reading
 `g_dbl_1C94068` directly. See the README byte-identity table.)

(sub_673C70 has left the list -- it is implemented as `GetTickRate` 0x673C70
(0x673C70 - 0x673C77, 7 B), the game tick-rate double getter: `fld qword ptr
[0x1C94068]` / `retn`, cdecl with the double returned in ST(0). The `.data`
slot holds **15.0** in the original (`g_dbl_1C94068` -- this build had it at 1.0
under an "unknown original value" note); the engine-init path
`EngineLuaFnUpvalue_0` sub_67B250 overwrites it at 0x67B2E6 with a `movsd` from
the 0x1C86BF8 settings double (itself defaulted to 15.0, writable through the
sub_616420 option setter), beside its 30.0 sibling at 0x1C94070 -- the sibling
getter sub_673C80 stays a leaf. The main tick loop sub_1_679800 divides by the
30.0 sibling for the frame cadence and uses 1.0 / this value for the 15 Hz logic
cadence (the "GameTick" vs "HFOnlyTick" alternation), and the Lua `Timing` table
exposes it as `"GetTickRate"` through the 0x6EEBA0 `jmp` thunk (renamed
`JmpGetTickRate`; still a documented no-op stub). 619 call sites in 465
functions binary-wide; the three implemented ones (`CGuiTick` 0x6ADF9F, the
core-value time scale; `NetSaveGameBusyRelease` 0x7536D9, the
`ceil(GetTickRate() * 5.0)` frame grace; `MiniGameBarResetArm` 0xB82C11 /
0xB82C77, the two countdown re-arm steps that had hard-coded 15.0) now call it.
Not byte-identical: the disp32 of the high-VA `g_dbl_1C94068` global (the
instruction shape is the original's exactly, emitted as naked asm). See the
README byte-identity table. IDA renamed sub_1_673C60 -> GetTickRate.)

(CGuiTeardown's tail is now closed out: sub_6B6670 -> `CGuiSubObjectTeardown`
(the NUI::CGUI +0x08 sub-object teardown) and its whole release cluster are
implemented -- `GuiEdgeCueBlockRelease` sub_1_D7D690, `GuiRelationshipBarBlockRelease`
sub_1_D7C650, `GuiRefTripleBlockRelease` sub_1_D7BD70, `GuiWideSlotPairRelease`
sub_1_D7B980, `GuiPendingQueueBlockRelease` sub_1_D7A4B0, `GuiCallbackHubBlockRelease`
sub_1_B9F960, `GuiInputCallbackManagerRelease` sub_1_D78F20, `GuiNodeListDrain`
sub_1_D79200, `GuiDeferredHandleRelease` sub_1_6B19F0, `GuiRootSlotTextRelease`
sub_1_489540, `GuiBankBlockRelease` sub_1_6B4D30 and `GuiInnerSlotRelease`
sub_1_79EFE0, over the two synthesised idioms `GuiRefBlockRelease` /
`GuiVtableSlotRelease`. `GuiTextSlotProbe` sub_1_434050 has left the list too --
it is the (ANSI) shared-slot range release, implemented as the `[slot, slotEnd)`
walk (per element: InterlockedDecrement the block's +12 refcount,
`SharedBufferFree` at zero, null the slot, drop `g_Addend`) in
engine/gamemain_gui.cpp -- the range / vector twin of `ReleaseSharedSlot`
(0x1A01320), used by `SharedSlotVecTruncate` / `GuiRootSlotTextRelease`.
The `GuiSlotTreeClear` slot-tree clear family (sub_1_497790 /
sub_1_43CCA0 / sub_1_BA7930 / sub_1_BA67E0 / sub_1_D7B4C0) has left it too: it
is the exported `GuiSlotTreeClear` body in engine/gamemain_banks.cpp over the
new `SlotTreeDestroySubtree` sub_1_499A40 (the dormant generic-path erase leaf
`SlotTreeEraseNode` sub_1_498980 stays a [remaining stub]; see the README
byte-identity row).
`GuiQueueStep` sub_1_D7A2F0 has left the list too -- it is the pending-queue
block reset, implemented as `GuiPendingQueueBlockReset` (the +0x5C request
cancel, the +0x34 / +0x38 entry-list drain, the atlas-tree handle / header
release walk and the tree destroy / sentinel-reset tail over the new
`GuiTreeNodeChainDestroy` sub_1_D7ACF0; see the README byte-identity table).
`GuiQueueLoaderStep` sub_1_76AFF0 has left the list too -- it is the loader's
queue-entry list release (the head-sentinel drain plus the fused sentinel free /
head clear), implemented as `GuiQueueLoaderListRelease` (see the README
byte-identity table).  `GuiInnerSlotStep` sub_1_80AF40 has left the
list too -- it is the inner-slot owner-list release step, implemented as a
`ListEraseByKey` delegation over the owner's +0x38 pair block (see the README
byte-identity row).  The hub
node-list family is now complete: `GuiHubNodeClear` sub_1_BA4DE0, `GuiHubStep`
sub_1_BA5190 and its byte-identical clone `GuiHubSubStep` sub_1_BA5210 all run
over one shared `GuiHubNodeDrain` body (whole-list unlink + per-node
PauseDebugSharedNodeFinalize / LHFree drain; `GuiHubNodeClear` is the 20-byte-node
variant that adds the per-node ReleaseSharedSlot).  The family's four hub wrapper
thunks have now left the list too: `GuiHubNodeListRelease` 0xBA5580 (29 B) and
`GuiHubSubNodeListRelease` 0xBA5600 (29 B) -- `GuiHubStep` / `GuiHubSubStep` plus
the free of the +0x14 list-head sentinel and its clear -- and
`GuiHubBlockRelease` 0xBA59A0 / `GuiHubSubBlockRelease` 0xBA5AA0 (37 B each), the
same plus the free of the block's +0x00 head allocation.  All four are plain
thiscalls with no stack arguments and all four are dormant in this build (no code
or data reference to any of them survives in the image; IDA had no function over
them -- 16-byte-aligned orphan code between two recognised hub helpers -- until
this pass created and named the four).
See the README byte-identity table.)

(XApiErrorReport 0x18C42C0 is implemented -- the whole `LHVFS` front-end error
report logger (the `Win32DeviceLogErrorHandler` twin) in
`engine/gamemain_package.cpp`; see the README byte-identity table. It appeared
here under both gamemain_filesys.cpp and gamemain_package.cpp because the
sibling `Win32DeviceLogErrorHandler` doc comment cross-references it.)

(CollectionRangePopulate's per-entry worker is now implemented -- sub_577160
 `CollectionRangePopulateWorker` (the heap sift-down that opens the hole for the
 entry) and its sub_577380 sift-up companion `CollectionRangePopulateUpWorker`
 (IDA renamed it off the duplicate `CollectionRangeTailWorker_0`), over the
 already-implemented `CollectionRangeMoveSlot` leaf. Both leave the
 list; see the README byte-identity table.)

(FormatSharedSlotWide is now implemented, and with it the `sub_404A80` /
`sub_404DA0` / `sub_404E30` wide scratch-vector family it grows its long-format
buffer through -- `WcharVectorResize` / `WcharVectorTruncate` /
`WcharVectorInsertGrow` plus the `WcharArrayAlloc` / `WcharFillN` /
`WcharFillRange` / `WcharCopyRange` / `WcharShiftRange` / `WcharThrowVectorTooLong`
leaves, all file-local in `engine/gamemain_filesys.cpp`; see the README
byte-identity table. It only appeared here because FormatSharedSlotWide's doc
comment carried the `[remaining stub]` marker for the family.)

(sub_1893DA0 is now implemented as `PumpStreamChunksToMemoryOutput` -- see the README byte-identity table.)

(FileSubsysDocumentOpen is now implemented -- see the README byte-identity table.)

(SpeechBankWideResize 0x436730 is implemented -- the three per-TU file-local
`static` copies in gamemain_banks / gamemain_filesys / gamemain_gui only appear
here because other stubs' doc markers cross-reference it; see the README
byte-identity table.)

(CGuiShutdown 0x6AFC90 is implemented -- the NUI::CGUI vtable slot 4 shutdown
 dispatch, `engine/gamemain_gui.cpp` (0x6AFC90 - 0x6AFD4B). All four of its chain
 helpers are implemented too, so they no longer appear as stubs here:
 `GuiElementBlockRelease` sub_D73BC0 (the +0x44 block), `CGuiMaybeReleaseHandle`
 sub_D9AFA0 (the +0x40 handle), `GuiPauseSubBlockRelease` sub_84AD90 (the +0x1C
 block) and `GuiPanelSlotBlockRelease` sub_6B6190 (the +0x18 block), over the
 implemented `CGuiContainerWalk` sub_6ADDF0 tail. Their own leaf callees
 (sub_138C7B0 / ...) still appear below as leaves -- sub_D80E20 has left the
 list too: it is `PadWidgetBlockRelease` (0xD80E30 - 0xD80E5C), the panel
 slot's +0x40 164-byte pad-widget child block's release (the empty +0x3C pad
 sub-object destructor nullsub_117 + the four `ReleaseSharedSlotWide` drops
 over +0x38 / +0x34 / +0x30 / +0x2C), now implemented over the new
 `PadSubObjectNullDtor` leaf -- see the README byte-identity table.  sub_D7F150 has left the
 list too: it is `GuiMenuSelectBlockRelease` (0xD7F160 - 0xD7F1C0 + the
 0xD80640 - 0xD8068D tail), the panel slot block's +0x38 60-byte menu-select
 child's block release, now implemented over the new `EntryVecTruncate` /
 `EntryVecRangeRelease` / `EntryVecRangeCopy` 8-byte shared-entry-vector
 family; see the README byte-identity table.  (sub_B81810 has left the list -- it is
 `MiniGameBarHolderReset` (0xB81820 - 0xB8182B, 11 B), the +0x1C mini-game-bar
 holder's pre-free reset (byte[obj+8] = 0; *obj = 0), now implemented as a
 byte-identical naked thiscall; see the README byte-identity table.)
 (sub_6B4B40 has left the list -- it is
 `GuiKingsScheduleBlockRelease` (0x6B4B50), the panel slot block's +0x34 field's
 160-byte block release, now implemented over `CNetPacketCallbackDtor`,
 `GuiSlotTreeClear` (sub_1_424810) and the new `PauseDebugSubRelease`
 sub_1_DA6700 (0xDA6710, the `PauseDebugSubTick` destructor twin); see the
 README byte-identity table.)  (sub_6B4610 has left the list -- it is `GuiMapEraseRange`,
 the GUI-map tree range-erase leaf, now implemented over `GuiMapTailFree`
 sub_1_6B3DD0 and the `GuiMapNodeErase` sub_1_6B3A70 [remaining stub]; see the
 README byte-identity table.)  (sub_138E330 has left the list -- it is the +0x20 /
 +0x24 overlay-button panel's reset / destructor, now implemented as
 `COverlayButtonsBaseDtor` 0x138E340 (0x138E340 - 0x138E358, 24 B, byte-
 identical naked asm): the COverlayButtonsBase vftable store (0x1B66FD8) over
 +0x00 + the five zero words +0x04..+0x14, returning 0.  It replaces the
 `sub_138E330_stub` and the earlier address-named `sub_138E340` copy in
 `engine/gamemain_gui.cpp`; see the README byte-identity table.)
 (sub_138C7B0 has left the list -- it is the +0x28
 interaction-menu panel's block release, now implemented as
 `InteractionMenuPanelBlockRelease` 0x138C7C0 (0x138C7C0 - 0x138C831, 113 B):
 the +0x0C armed-byte clear + the descending `ReleaseSharedSlot` run over the
 twelve `F3SharedBuffer *` slots at +0x5C..+0x88, tail-jumping into the last
 release for the return value.  It replaces the `sub_138C7B0_stub` in
 `engine/gamemain_gui.cpp` (both `GuiElementBlockRelease` +0x28 free sites)
 and supersedes the earlier address-named `sub_138C7C0` copy; see the README
 byte-identity table.)

(XmlParseEntryBlock 0x17E69D0 is now implemented, with its whole
`CXMLDocumentParser` front end: `CXMLParserCtor` 0x17E5370, `XmlParseEntrySource`
0x17E56C0, `XmlFileBlockAdopt` 0x17E6940, `GetXmlWriteStreamBlock` 0x17DB2E0,
`XmlBufferReset` 0x17E4930, `XmlSetCurrentName` 0x17E4560, `XmlParserInitManager`
0x17E5560 + the manager hook family, and `XmlReportFormat` 0x17E4FA0 +
`XmlReportStderr` 0x17E4E80 -- all in `engine/gamemain_xml.cpp`; see the README
byte-identity table. It only appeared here because the sibling `OpenXmlFile` /
`ReopenXmlFileBlock` stub markers cross-reference it.

(XmlParseChunk 0x17E51C0 is now implemented, with its error-context cluster:
`XmlReportError` sub_17E5030, `XmlManagerErrorCode` sub_17F3750,
`XmlManagerParseOffset` sub_17F3760, `XmlManagerLineNumber` sub_17F37D0 and
`XmlErrorText` sub_17F38D0 over the 0x1D94E68 Expat error-text table -- the
element-name / line_number / source-line + "^" caret report behind every failed
chunk; see the README byte-identity table. Its `XmlParseChunkFeed` (sub_17F6050)
plus the manager ctor sub_17FCAC0 / table build sub_17F7140 / manager teardown
sub_17F5EA0 stay the remaining stubs -- the three element hooks sub_17E52F0 /
sub_17E53E0 / sub_17E54D0 are implemented -- so no element tree is ever produced.)

(BankStringLookupAssign 0x720310 and its whole lookup chain are now implemented --
the bank-string lookup / assign behind `BankStringForId` in `engine/gamemain_gui.cpp`:
`BankEntryFind` sub_727170 / `BankEntrySearchFirst_1` sub_725D80 (the byte-identical
naked-asm duplicate of the sub_725D10 lower-bound) / `BankEntryTextFill` sub_72D4B0 /
`BankTextRecordRender` sub_72D290 / `BankEntryTextFillInit` sub_72D8F0 /
`BankEntrySlotPairCopy` sub_724FA0 / `BankRecordMaterialize` sub_722690 (over the
now-exported ZlibCompressorInit / ZlibCompressorCopy / ZlibCompressorReset trio) /
`BankMemoryStreamSync` sub_72CBA0; see the README byte-identity table. They -- and the
already-implemented `BankStringForId` sub_7D40C0 -- still appear in the lists below
only because this file is the pre-implementation snapshot; no `[remaining stub]`
marker references them any more.)

(XmlInternElementValue 0x17DC1C0 is now implemented -- the trimmed-value
interning reader behind the package-data XML walkers, in
`engine/gamemain_xml.cpp` beside the other value readers (`XmlReadAttrValue64` /
`XmlReadBoolImpl` / `XmlReadInt`): it resolves the current node's +0x0C value
string *before* taking the thread-shared scratch lock, then under the lock
inline-strlen's the resolved text, grows the scratch buffer to strlen+1
(`XmlScratchEnsure`), copies it in (`_strcpy_s`), trims the surrounding
whitespace / one enclosing quote pair (`XmlTrimValueString`) and interns the
trimmed text into the caller's out handle (`InternXmlString`), leaving the lock
and returning the out slot. thiscall + `retn 4` in the original; not
byte-identical (the eight relative E8 calls down the scratch chain). Its eleven
call sites (`CPackageDataParsePackageInfoXml` x6 / `CPackageDataParsePackageXml`
x2 / `CPackageDataParseCollectionXml` x3) already pass the stream plus a local
handle. No element is ever current in this build, so the resolved value is always
"" -- the same [remaining stub] behavior as every value reader here. See the
README byte-identity table.)

Suggested work order: gamemain_filesys/banks (BankFileSystemOpen chain) -> videopts -> luavm -> package/xml -> gui (the bulk) -> netinit/audio/videos/gamethread.

## engine\gamemain.cpp (0)

(none -- sub_718250 is now implemented as RegisterAssetLanguages)

## engine\gamemain_audio.cpp (0)

(none -- `AudioFaderVectorGroupSet` 0x146DA70 (0x146DA70 - 0x146DA96, 38 bytes) has
left the list: it is the CEngineFader +0x300/+0x310/+0x320 float4-vector group +
the +0x330 scalar setter (`__stdcall`, `retn 0x10`) that stages the
`NLHAudio::NMixer::NComms::SetListenerSpatialData(Vec3 const&, Vec3 const&,
Vec3 const&, float)` command over `SetListenerSpaceCmd` (0x148DB20), the dead
`AudioCommsRwLockGet` (0x1495860) + `SetListenerSpaceCmdThunk` (0x1495700) frame
folded per its own precedent.  Implemented in
`engine/gamemain_audio.cpp`; its sole caller `AudioEngineFaderDtor` (0x14833E0)
discards the result.  `sub_1464490` has also left the list -- it is
`AudioZoneEmitterFind` (0x1464490 - 0x146453A), implemented in this file with
`AudioZoneContainsPoint` / `AudioZoneEmitterPick` / `AudioEmitterPolygonHit` /
`FileSubsysZoneTreeIterNext` -- and `sub_150B9B0` is `MapFirstNode`
(0x150B9B0 - 0x150B9D6), implemented in `engine/gamemain_banks.cpp`
(`sub_150C1E0` had already left as `MapSuccessorEntry`).  See the README
byte-identity table.)

## engine\gamemain_banks.cpp (3)

OpenDataStreamFile SpeechBankWideResize WideLoadStream

(sub_407440 is now implemented as KoreValueStackSetDepth in luavm.cpp -- it
only appeared here because SpeechBankMountReportError's doc comment
cross-references its depth restore; see the README byte-identity table.)

(SpeechBankMountReportError 0x616660 is implemented -- its doc comment only
cross-referenced sub_604CF0's stub marker, which is counted under luavm.cpp;
see the README byte-identity table.)

(FileSubsysVectorAppendAnsi and its sub_1_146BB20 grow path are now implemented -- FileSubsysVectorAppendAnsi 0x146C370 drives FileSubsysVectorInsertElement 0x146BB30 / FileSubsysVectorInsertN 0x146B2C0 plus the FileSubsysVectorFillNewSlots / FillSlotsEnd / FillAssignRange / ReverseCopyAssign leaves; see the README byte-identity table.)

(SyncSubNodeCollection 0x720250 has left the list -- the +0x74 SubNode-collection member replay is
implemented in `engine/gamemain_gui.cpp`: the outer in-order walk from the container tree's leftmost
node (the sentinel's left link) to the sentinel, the per-node key extraction (node + 0x0C) and the
in-order iterator advance through `SubNodeIterNext` 0x61EBC0, plus the deep replay of each key into
the impl's tree via `SubNodeTreeFindOrInsert` 0x72D7A0 (`engine/subnode.cpp`) and the append of the
container node's own +0x10 payload vector through `SubNodeVectorAppend` 0x72A800
(`engine/gamemain_filesys.cpp`). It is called from `SyncImplWithBankContainer` 0x7217B0 and stays
dormant in this build because `InitBankContainer` leaves the +0x74 member empty, so the walk exits at
the first node. IDA renamed sub_720250 -> SyncSubNodeCollection. See the README byte-identity table.)

(RecordArrayAppend's overflow growth chain is now implemented -- `RecordArrayInsertOne` 0x571B10 and its
insert core `RecordArrayInsertN` 0x5733C0 plus the eleven chain leaves (`ThrowVectorTooLong` 0x573600 /
`VtableRefAssign` 0x574870 / `BankCacheAppendRangeSlot` 0x575950 / `BankCacheMoveRangeBack` 0x577020 /
`BankCacheMoveRangeEnd` 0x5759A0 / `BankCacheFillValueRange` 0x576340 / `VectorValueFill` 0x5761D0 /
`VectorValueFillEnd` 0x571C40 / `VectorDescEndAdvance` 0x5752C0 / `VectorDescPairPublish` 0x573B10), all in
`engine/gamemain_banks.cpp` (the entry exported through `engine/gamemain_internal.h`). The chain is dormant in
this build -- the bank handle is 0, so the append's overflow path never fires. See the README byte-identity
table.)

## engine\gamemain_filesys.cpp (3)

SpeechBankWideResize StreamReadByteFlag XmlParseEntryBlock

(StreamReadByteFlag 0x4C7220 no longer carries the `[remaining stub]` marker --
its vt[3] dispatch is real now: the `LHVFS::CBasicUncachedStream` vftable is a
real array (`g_CBasicUncachedStreamVtable`) whose vt[3]
(`BankUncachedStreamRead` 0x18072C0) forwards into the `CMemoryFile` vt[3] read
`MemoryFileRead` 0x18A8CA0; see the README byte-identity table. StreamReadUnits
0x17DE990 has left the list too -- its two vt[3] dispatches are real now over
the same +0x00 stream, and the whole 126-byte body is byte-identical naked asm;
see the README byte-identity table. `StreamReadByteFlag`'s thiscall `this` was
fixed at the same time (it passed the `{stream, flagA, flagB}` block instead of
the +0x00 stream it loads. StreamReadWord8 0x4C5DA0 has left the list too --
its vt[3] dispatch is real now over the same +0x00 stream (8-byte count, the
`{buffer, 0}` descriptor) with the +0x05-gated `Swap8Bytes` rearrange and the
`(result == 0)` success flag the callers store back into the +0x04 gate byte;
see the README byte-identity table.)

(sub_10AA190 has left the list -- the counter-collection lookup is
`CounterCollectionFind` 0x10AA190 now, implemented over the ordered-tree
lower-bound descent `CounterCollectionLowerBound` sub_10AA650 (the container at
`[obj+4]`, the header/sentinel node at `+0x18`, the node key at `+0xC`, the
leaf-marker byte at `+0x25`). `CounterRepublishAll` / `CounterEntryRepublish` /
`sub_D9AA70` gained the forwarded owner object their callers load out of the
pause-debug sub's first `+0x24` vector element. See the README byte-identity
table.)

(sub_101A3D0 has left the list -- the tagged collection's float reset is
`CounterKeyedEntriesFloatSet` 0x101A3D0 (0x101A3D0 - 0x101A405) now:
`CounterCollectionFind(key)` and every non-null entry of the found block's
[+0x08, +0x0C] list gets its +0x10 float overwritten with the value
(thiscall + retn 8; the result -- 0 on a key miss / the block pointer on an
empty list / the last entry pointer otherwise -- is ignored by both call
sites, `InteractionMenuUpdate_0` sub_D72D90 and CounterKeyedEntryCreate). The float-set
sibling of `CounterKeyedEntriesActivate` / `CounterKeyedEntriesDeactivate`.
Not byte-identical: the relative E8 call to `CounterCollectionFind` is
placement-dependent. See the README byte-identity table. IDA renamed
sub_101A3D0 -> CounterKeyedEntriesFloatSet; the `sub_101A3C0_stub` in
engine/gamemain_gui.cpp is real code now -- the other three InteractionMenuUpdate_0
callees (sub_7D87F0 / sub_7D8280 / sub_7D7E40) stay on the list.)

(sub_101AA70 has left the list -- the tagged collection's element apply is
`CounterKeyedEntriesElementApply` 0x101AA70 (0x101AA70 - 0x101AAFB) now:
`CounterCollectionFind(obj, tag)` and, for each entry of the found block's
[+0x08, +0x0C] list, the entry's +9 byte is stamped from (tag ==
g_dword_1DD6FA4, the "Subtitles" FNV-1a hash 0x44D6B09E published by
sub_1A82E10), the record's element vector is copy-constructed into a local
(sub_7D8280) and applied to the entry through `CounterEntryElementsLayout`
sub_101A640 (0x101A640 - 0x101A9E9, the 937 B element renderer -- now
implemented) with the two floats; then the passed [begin, end)
20-byte element range is torn down in place (each element's +4 slot released
through ReleaseSharedSlotWide, the block freed through LHFree when the range
was non-null). Thiscall + retn 20h; the result (the last
CounterEntryElementsLayout value /
the CounterCollectionFind result on a miss / empty list) is ignored by the
call site. Not byte-identical: the relative E8 calls and the high-VA
g_dword_1DD6FA4 global are placement-dependent. See the README byte-identity
table. IDA renamed sub_1_101AA60 -> CounterKeyedEntriesElementApply /
dword_4_1DD6F64 -> g_dword_1DD6FA4; the `sub_101AA70_stub` in
engine/gamemain_gui.cpp is real code now -- the remaining three
InteractionMenuUpdate_0 callees (sub_7D87F0 / sub_7D8280 / sub_7D7E40) stay
on the list.)

(sub_7D7E40 has left the list -- the element-vector destroy is
`ElementVectorDestroy` 0x7D7E40 (0x7D7E40 - 0x7D7E8A) now: while the
begin pointer is non-null, release each element's +4 slot
(ReleaseSharedSlotWide, 20-byte stride), free the block (LHFree) and zero
the {begin, end, cap} header. Thiscall; the result (whatever EAX the
original's LHFree tail call leaves / the caller's stale EAX on the empty
path, modelled 0) is dropped by every call site. Not byte-identical: the
relative E8 calls to ReleaseSharedSlotWide / LHFree are
placement-dependent. See the README byte-identity table. IDA renamed
sub_1_7D7E30 -> ElementVectorDestroy; the `sub_7D7E40_stub` in
engine/gamemain_gui.cpp is real code now -- the remaining two
InteractionMenuUpdate_0 callees (sub_7D87F0 / sub_7D8280) stay on the
list.)

(sub_7D8280 has left the list -- the element-vector assign /
copy-construct is `ElementVectorAssign` 0x7D8280 (0x7D8280 - 0x7D82E6) now:
count = the signed (srcEnd - srcBegin) / 20 span of the source's [+8, +0xC]
range, the dest is resized through `ElementVectorReserve` 0x7D7FB0 (zero the
{begin, end, capEnd} header without freeing, the "myvector<T> too long"
throw over 0xCCCCCCC via `MyVectorTooLongThrow` 0x7D7E90, the `LHAlloc20`
0x7D7330 bad_alloc-guarded LHAlloc(20 * count) block) and -- when the
reserve took a block -- the 20-byte elements are copied through
`CopyElementRange` 0x7D79B0 (per element {+0 dword, +4 slot ref via
CopySharedSlotWide, +8 / +9 bytes, +0xC dword, +0x10 float}) with the
advanced destination end stored into the dest's +0xC slot. Thiscall +
retn 4; returns the dest vector (every call site drops the result). Not
byte-identical: the relative E8 calls to ElementVectorReserve /
CopyElementRange are placement-dependent. See the README byte-identity
table. IDA renamed sub_1_7D8270 -> ElementVectorAssign / sub_1_7D7FA0 ->
ElementVectorReserve / sub_1_7D79A0 -> CopyElementRange / sub_1_7D7320 ->
LHAlloc20 / sub_1_7D7E80 -> MyVectorTooLongThrow; the `sub_7D8280_stub` in
engine/gamemain_gui.cpp is real code now -- the remaining
InteractionMenuUpdate_0 callee (sub_7D87F0) stays on the list.)

(sub_7D87F0 has left the list -- the element-vector push_back is
`ElementVectorPushBack` 0x7D87F0 (0x7D87F0 - 0x7D8881) now: the unsigned
(end - begin) / 20 capacity (zero for a null begin) against the unsigned
(end - begin) / 20 element count -- the at-capacity path grows through
`ElementVectorInsertOne` 0x7D82F0 (the pre-insert index, one copy of the
element at pos via `ElementVectorInsert` 0x7D8010, the {0, newBegin + 20 *
index} out pair), else constructs one copy of the element at the end through
`CopyElements` 0x7D7BE0 and bumps the end by 20. ElementVectorInsert is the
591 B insert workhorse (the local refcounted element copy, the 0xCCCCCCC
count-overflow check, the in-capacity tail-copy / right-align-assign / fill
trio and the move-up / fill-gap / assign trio, and the
max(capacity / 2 + capacity, newTotal) reallocate chain over
`CopyElementsTo` 0x7D7A10 / `FillElements` 0x7D7DA0 / `AssignElements`
0x7D7660 / `ReleaseElements` 0x7D7DE0 / `AssignElementsEndAligned` 0x7D7500 /
LHAlloc20 / LHFree); the template adapters sub_1_7D7D00 / sub_1_7D7F60 /
sub_1_7D7700 / sub_1_7D7B60 forward straight to those helpers. Thiscall +
retn 4; the ten call sites all drop the result. Not byte-identical: the
relative E8 calls are placement-dependent. See the README byte-identity
table. IDA renamed sub_1_7D87E0 -> ElementVectorPushBack / sub_1_7D82E0 ->
ElementVectorInsertOne / sub_1_7D8000 -> ElementVectorInsert / sub_1_7D7BD0
-> CopyElements / sub_1_7D7A00 -> CopyElementsTo / sub_1_7D7D90 ->
FillElements / sub_1_7D7650 -> AssignElements / sub_1_7D7DD0 ->
ReleaseElements / sub_1_7D74F0 -> AssignElementsEndAligned; the
`sub_7D87F0_stub` in engine/gamemain_gui.cpp is real code now -- all five
InteractionMenuUpdate_0 callees have left the list.)

(nullsub_3628 has left the list -- the CGUI +0x28 sub-object's empty per-frame
step is `GuiSlot28FrameNoop` 0xDAA660 now, a byte-identical naked-asm `retn`
(the object is the 128-byte `sub_DAA6A0` value-ramp block `sub_1_B9C750`'s
CGUI+8 chain stores at +0x28; no vtable, so it is a plain member call). Its
only call site, `CGuiFrameUpdate`'s shared tail, is the `FrameUpdateTail`
fragment -- the tail itself is fully implemented over `GamerpicCacheUpdate`
0xD7A690 and the `GetEngineTime` -> [this+0xA8] stamp, so `FrameUpdateTail`
stays listed only for its sibling leaves. See the README byte-identity table.)

(`MenuIndexTest` 0xD2FF40 has left the list -- the menu-index membership test
is implemented over the 31-id list `MenuIndexListFill` 0xD2FCC0 seeds (the ids
{0 .. 0x1F} minus 8, pushed through `MenuIndexListPush` sub_1_D31340 whose
rebuild half is `MenuIndexListRebuild` sub_1_D31080 over `MenuIndexListAlloc`
sub_1_D30780). It returns 0 for an id in the list and 1 otherwise, so
`MenuIndexSelect` 0xD300E0 now takes its +0xA0 fallback element only for index
8 and the indices >= 0x20, and the `sub_D2FF40_stub` gate inside `sub_D30110`
0xD30110 (the IDA name `ManagerTickA_0`) is the real test now. `sub_D2FCC0` / `sub_1_D30780` / `sub_1_D31080` /
`sub_1_D31340` are renamed to those names in IDA; the insert-at-range wrapper
sub_1_D312B0 and the list resize sub_1_D31030 stay stubs (the first is folded
into `MenuIndexListRebuild`). Covered by the `MenuIndexProbe` in
`test_engine.cpp`. See the README byte-identity table.)

(`ThumbstickLeftStore` 0xB9B240 is implemented -- the left-thumbstick value store
(thiscall over the input slot + two floats, `retn 8`) in `engine/gamemain_gui.cpp`,
together with the named-script-slot publish cluster it drove: `MenuIndexPublishesSlot`
0xBB0F30 (the 32-entry menu-index publish gate over the 0xBB0F5C byte table),
`HashString100` 0x407BE0 (the engine's capped 100-character string hash),
`SlotNameKey` 0x408830 (`HashString100(s) & 0x07FFFFFF`), `SlotRecordFindByKey`
0x1015210 (the vt[14] owner + vt[1] count + vt[3] record walk) and `SlotValueInvoke`
0x131F410 (the vt[8] invoker + vt[18] value dispatch). So `sub_131F410`,
`sub_407BE0` and `sub_BB0F30` have left the list; `ThumbstickLeftStore` stays on it
while its `SlotMethodInvoke` named-method invoke has since been implemented (see below). IDA renamed
sub_1_407BD0 -> HashString100 / sub_1_408820 -> SlotNameKey / sub_1_1015210 ->
SlotRecordFindByKey / sub_1_131F400 -> SlotValueInvoke / sub_1_BB0F20 ->
MenuIndexPublishesSlot. See the README byte-identity table.)

(`SlotMethodInvoke` 0x10146D0 has left the list -- the named-method invoke is implemented in
`engine/gamemain_gui.cpp` together with its dispatch `SlotMethodDispatch` 0x6AFAF0 (the CGui's
+0x94-byte-set path publishes the target's vt[5] key through `SlotElementPublish`; the other path
locates the target's entry in the CGui's +0x74 keyed tree and appends the slot to that entry's list
via the local `F3ListAppendNode` sub_55EAF0 twin) and the tree-locate helper `SlotTreeListLocate`
0x6B62D0 (still a [remaining stub] over the sub_6B4510 / sub_6B5E50 / sub_55F120 insert chain, so
the +0x94-clear path is guarded). So `sub_10146D0` and `sub_6AFAF0` have left the list;
`sub_6B62D0` stays a documented stub. IDA renamed sub_1_10146C0 -> SlotMethodInvoke /
sub_1_6AFAE0 -> SlotMethodDispatch / sub_1_6B62C0 -> SlotTreeListLocate. See the README
byte-identity table.)

(`EngineComponentPrev` 0x61ABB0 has left the list -- the CGameEngine component-list predecessor
lookup is implemented in `engine/gamemain_gui.cpp` together with its private walk
`ComponentListFindByValue` 0x623110: the unsigned `count > 1` gate over the engine's +0x18
component count, the `head[0]` -> `head` prev-link search for the node whose +0x08 value is the
given component, and the predecessor's value (wrapping to the list's last entry when the match
is the first entry). It replaces the `sub_61ABB0_stub` no-op behind `PendingEntityCount`
0x659380 / `VmCoreSwitchEnter` 0x9EDDB0 / the CPlayerManager ctor 0x6B7BD0 / the saved-cursor
lookup 0x61AF40, so those "the engine's other / sub core" resolves now run for real. IDA
renamed sub_1_61ABA0 -> EngineComponentPrev / sub_1_623100 -> ComponentListFindByValue. See the
README byte-identity table.)

(`GuiDeferredElementDetach` 0x6AFA50 has left the list -- the deferred element detach is real now in
`engine/gamemain_gui.cpp`, together with its cheap leaf chain: `SlotBlockLowerBound` 0x6B2E70 (the +0xEC
slot-block lower-bound lookup) and the `CountedPairEntryErase` 0xD95650 / `CountedPairVectorErase`
0xD98710 / `CountedPairShiftDown` 0xD97300 / `CountedPairRangeRelease` 0xD980E0 CGUI+8 counted-pair
unregister chain. The two deep container-chain callees stay documented [remaining stubs]
(`SlotContainerElementDetach` 0x6B5A20 / `SlotBlockNodeErase` 0x6B4140), and the duplicate
`sub_6AFA50_stub` behind `InteractionMenuClose`'s UI refresh now runs the real detach. IDA renamed
sub_1_6B5A10 -> SlotContainerElementDetach / sub_1_6B2E60 -> SlotBlockLowerBound / sub_1_6B4130 ->
SlotBlockNodeErase / sub_1_D95640 -> CountedPairEntryErase / sub_1_D98700 -> CountedPairVectorErase /
sub_1_D972F0 -> CountedPairShiftDown / sub_1_D980D0 -> CountedPairRangeRelease. See the README
byte-identity table.)

## engine\gamemain_gui.cpp (272)

(`sub_1_D84320` has left the list -- it is `InnerSlotEntryVecResize`
0xD84330 (0xD84330 - 0xD84405, 213 B): the 40-byte-entry inner-slot
vector's index step, a `std::vector<T>::resize(index, descriptor)`
(thiscall + `retn 2Ch` over the by-value descriptor) -- inside the live
count it truncates via `InnerSlotVecElementAt` (sub_1_D83AB0) +
`InnerSlotVecEraseTo` (sub_1_D83E70), otherwise it grows through
`InnerSlotEntryVecInsertFill` (sub_1_D84030: the capacity check, the
107374182-element `length_error` guard, the in-place shift/fill branches
and the realloc branch), and either way releases the descriptor's own
+0x04 inner slot.  Its whole MSVC insert / erase machinery left the list
with it as one dependency-ordered cluster in `engine/gamemain_gui.cpp`:
`InnerSlotEntryAssignCopyRange` / `InnerSlotEntryAssignCopyStep` /
`InnerSlotEntryAssignCopyStepBack` / `InnerSlotEntryAssignCopyRangeBack`
/ `InnerSlotEntryAssignCopyRangeBackCall` / `InnerSlotEntryReinitCopyStep`
/ `InnerSlotEntryReinitCopyRangeCall` / `InnerSlotEntryFillStep` /
`InnerSlotEntryFillCount` / `InnerSlotEntryFillCountCall` /
`InnerSlotVecAllocate` / `InnerSlotVecReleaseRange` /
`InnerSlotEntryClone` / `GuiInnerSlotAssign` / `GuiInnerSlotReinitAssign`
/ `GuiInnerSlotRegister` / `GuiInnerSlotListFind` / `GuiInnerSlotListPush`.
The `PauseDebugCallbackBlockCtor` descriptor step now allocates and fills
the four entries (the vector owns a live 4-entry array that
`PauseDebugCallbackBlockRelease`'s `InnerSlotEntryVecRelease` tears down);
`sub_1_D84400` (0xD84410, the 29-byte InnerSlotEntryCtor + resize wrapper,
no call sites) stays unported.  Not byte-identical: the relative E8 calls,
the prologues / security cookies and the bad_alloc / length_error throws
modelled as plain C++ throws.  See the README byte-identity table.

(`sub_1_D83980` has left the list -- it is `PauseDebugCallbackKeyCallback`
0xD83990 (0xD83990 - 0xD839AB, 27 B): the GUI-input 12 / 13 callback
`PauseDebugCallbackBlockCtor` registers on the CGUI's `+0x48` input-callback
manager over each pause-debug callback block's `+0x40` holder.  The input
manager invokes it as `cb(keyCell, senderId, owner)`; the thunk moves the owner
into ECX and tail-calls the block's own key handler
(`return a3 ? sub_1_D81D50(a1, a2) : 0;`) -- the same this-in-the-third-arg
shape as the `PauseDebugPanelKeyCallback` / `CEmotionUIKeyCallback` /
`CGUIInputCallbackKeyCallback` thunks.  Its handler and the owned-child pad
cluster it drives are implemented with it in `engine/gamemain_gui.cpp`: `PauseDebugCallbackKeyHandler`
0xD81D60 (0xD81D60 - 0xD81DCF, 111 B; thiscall + `retn 8`; hex-rays cannot
lower it, so the body is read off the disassembly), `PadSlotIndexForKey`
0x13A6CF0 (56 B), `OwnedChildPadHoldStep` 0x13A6F40 (137 B),
`OwnedChildPadReleaseStep` 0x13A6FD0 (82 B), `CGuiInputCallbackStateArmed`
0xD81540 (19 B), `InnerSlotPairReset` 0x1133670 (26 B) and
`InnerSlotPairRelease` 0x79F010 (37 B).  `OwnedChildSlotBind` 0x13A6E80 (116 B)
stays a documented [remaining stub] over the `sub_1_D81B60` / `sub_1_79F200`
chain.  Replaces the `sub_1_D83980_stub`; the `PauseDebugCallbackBlockCtor`
GUI-input 12 / 13 registration now runs the real callback.  Not byte-identical:
the relative `E8` calls throughout.  See the README byte-identity table.  IDA
renamed sub_1_D83980 -> PauseDebugCallbackKeyCallback / sub_1_D81D50 ->
PauseDebugCallbackKeyHandler / sub_1_13A6CE0 -> PadSlotIndexForKey /
sub_1_13A6F30 -> OwnedChildPadHoldStep / sub_1_13A6FC0 ->
OwnedChildPadReleaseStep / sub_1_D81530 -> CGuiInputCallbackStateArmed /
sub_1_1133660 -> InnerSlotPairReset / sub_1_79F000 -> InnerSlotPairRelease /
sub_1_13A6E70 -> OwnedChildSlotBind.)

(`sub_1_11332E0` has left the list -- it is `InnerSlotEntryCtor`
0x11332F0 (0x11332F0 - 0x113331E, 46 B): the ctor of one 40-byte inner-slot
entry, the empty-entry template every 40-byte entry array / vector is seeded
with (the element type `InnerSlotEntryVecRelease` walks and the `sub_1_940D50`
/ `sub_1_D84320` resize-and-copy steps insert), thiscall + plain `retn`,
returning the entry.  It latches the `+0x00` entry kind tag to 0 (the sibling
record-filling ctor 0x1133350 later overwrites it with 2 / 3 / 4), clears the
`+0x04` / `+0x08` inner-slot words, runs the 8-byte `_ReaderWriterLock` ctor
over `+0x0C`, clears the `+0x14` / `+0x18` record word pair and the `+0x1C`
record slot value, stamps `+0x20` = -1 the "unbound" sentinel and clears the
`+0x24` flag byte.  Eight call sites (0x91EF7F / 0x940D02 / 0xD8323A /
0xD8342D / 0xD834FD / 0xD84418 / 0x13A6D9E / 0x13A6DA6), the one in this build
being `PauseDebugCallbackBlockCtor`'s descriptor step, which now runs the real
ctor.  Replaces the `sub_1_11332E0_stub` in `engine\gamemain_gui.cpp`.  Not
byte-identical: the relative E8 call to the `_ReaderWriterLock` ctor plus the
push ebx / esi prologue.  See the README byte-identity table.  IDA renamed
sub_1_11332E0 -> InnerSlotEntryCtor.)

(`sub_1_D83180` has left the list -- it is `PauseDebugCallbackBlockCtor`
0xD83190 (0xD83190 - 0xD832B1, 289 B): the ctor of the 0x5C-byte pause-debug
callback block the pause-debug sub holds at `+0x30` / `+0x34` (the release twin
of `PauseDebugCallbackBlockRelease`), thiscall + `retn 4` over the 0 / 1
selector, returning the block.  `GuiPauseSubBlockCtor`'s two rebuild steps
(0x84A77F / 0x84A7B6) are the sole call sites.  It latches the `+0x00` live
word, allocates the `+0x04` vector self-tag cell, zeroes the empty
40-byte-entry vector triple plus the `+0x1C` / `+0x20` words, seeds `+0x24` =
0.0f and the `+0x28` / `+0x2C` mood-overlay path pointers
(`Art\GUI\mapoverlays\unhappy.tex` / `...veryunhappy.tex`), sets the `+0x30`
flag byte / the `+0x31`..`+0x34` clears / the `+0x35` selector byte and the
`+0x38` / `+0x3C` sentinel pair, builds the `+0x40` CGUIInputCallback and the
`+0x50` CNetPacketCallback DNameNode pair over the placeholder vtables, runs
the 40-byte entry descriptor and the vector index step, then registers the
`+0x40` holder on the CGUI's `+0x48` input-callback manager through the
`sub_1_D78F70` insert keyed `(selector != 0) + 12` and the `+0x50` callback on
the net manager's packet manager as packet 309 through
`PauseDebugRegisterPacket`.  Replaces the `sub_1_D83180_stub` in
`engine\gamemain_gui.cpp`.  Not byte-identical: the relative E8 calls plus the
high-VA vftable / `.rdata` path stores.  Its four remaining callees stay on the
list as new file-local stubs -- `sub_1_D84320` 0xD84330 (the vector index /
insert step, thiscall + `retn 2Ch` over the by-value descriptor), `sub_1_D83980`
0xD83990 (the GUI-input handler -- since implemented, see the
`PauseDebugCallbackKeyCallback` entry above) and `sub_1_D83F10` 0xD83F20 (the packet-309 ser handler).  `sub_1_D83780`
0xD83790 (the packet-309 recv handler) has left the list -- it is now
`SetDPadSuggestionModeRecv`, a [BYTE-IDENTICAL] 14-byte naked-asm body
(`*a2 = *(a1 + 4); return a1;`) in `engine/gamemain_gui.cpp`, registered by
`PauseDebugCallbackBlockCtor` as the packet-309 recv handler.  See the README
byte-identity table.  IDA renamed sub_1_D83780 -> SetDPadSuggestionModeRecv.
`sub_1_D83F10` 0xD83F20 (the packet-309 ser handler) has left the list too -- it
is now `SetDPadSuggestionModeSer` (the 8-byte CGUISetDPadSuggestionModePacket
build over the 0xD814E0 vftable[0] fill thunk + the `0x135` (309)-keyed
`PauseDebugSer519LowerSearch` / `-UpperSearch` search / walk /
`CApplicationPacketDtor` tail) in `engine/gamemain_gui.cpp`, registered by
`PauseDebugCallbackBlockCtor` as the packet-309 ser handler; see the README
byte-identity table.  IDA renamed sub_1_D83F10 -> SetDPadSuggestionModeSer.  See the
README byte-identity table.  IDA renamed sub_1_D83180 ->
PauseDebugCallbackBlockCtor.)

(`sub_458F90` has left the list -- the option-key set's red-black insert
cluster is implemented: `OptionMapTreePredecessor` 0x458F90 (0x458F90 - 0x459019)
the in-place {head tag, node} predecessor advance, plus `OptionMapFindOrInsert`
sub_4542A0 (0x4542A0 - 0x454408), `OptionMapTreeInsert` sub_455170 (0x455170 -
0x4553B3) and the rotate helpers `OptionMapTreeRotateLeft` sub_4250D0 /
`OptionMapTreeRotateRight` sub_425120 (all also off the list), with the new
file-local `F3OptionSetNode` / `F3OptionSetTree` types and the
`OptionSetRoot` accessor in `engine\gamemain_gui.cpp`.  `PausePairDropOrRegister`'s
+0x68 register path now really inserts.  Not byte-identical: the relative E8
calls to LHAlloc / RefSharedSlot / SpeechBankStrCompare / the rotate helpers and
the __security_cookie prologues.  See the README byte-identity table.  IDA
renamed sub_455170 -> OptionMapTreeInsert / sub_458F90 ->
OptionMapTreePredecessor / sub_4250D0 -> OptionMapTreeRotateLeft /
sub_425120 -> OptionMapTreeRotateRight.)

(`sub_D7B7F0` has left the list -- the gamerpic-cache tree's find-or-insert
entry resolver is `TreeFindOrInsertEntry` 0xD7B7F0 (0xD7B7F0 - 0xD7B8C4) now:
the `TreeLowerBound` walk, the find-or-insert through `TreeEmplace` over a
null-valued {key, triple} record and the owner-echo validation, returning the
entry's +0x18 value-triple slot (the structural twin of `KeyedMapEntryResolver`).
It brings the whole sorted-tree cluster with it -- the per-module copies of the
KeyedMap* family over the 48-byte {header, hash, handle} value-triple nodes:
`AtlasRecordAssignAddRef` 0xD79840 / `TreeLowerBound` 0xD798A0 / `TreePrevNode`
0xD79A80 / `TreeRotateLeft` 0xD799D0 / `TreeRotateRight` 0xD79A20 /
`TreePairMatch` 0xD79510 / `TreeInsertNode` 0xD7ADC0 / `TreeInsertPositioned`
0xD7B3B0 / `TreeEmplace` 0xD7B5C0 (all also off the list). Replaces the
`sub_D7B7F0_stub` in `engine\gamemain_gui.cpp`; the GamerpicCacheCommitEntry +
GamerpicCacheUpdate state-2/3 call sites now run the real find-or-insert.
IDA renamed sub_1_D7B7E0 -> TreeFindOrInsertEntry plus the nine helpers above.
See the README byte-identity table.)

(`sub_D7A540` has left the list -- the gamerpic cache entry commit is
`GamerpicCacheCommitEntry` 0xD7A540 now, over the atlas-update record helper
cluster `CustomAtlasTextureRecordCtor` 0x19DAE80 / `AtlasUpdateRecordCtor`
0x19DAEF0 / `AtlasUpdateRecordAlloc` 0x19DB0B0 / `AtlasRecordRelease`
0xD79B90 (also off the list) / `AtlasRecordAssign` 0xD79BF0; the sorted-tree
find-or-insert `sub_D7B7F0` has left the list too (`TreeFindOrInsertEntry`
0xD7B7F0, see above). See the README byte-identity
table.)

(`MiniGameBarHideStep` 0xB82870 has left the list -- the mini-game-bar hide step is real now in
`engine/gamemain_gui.cpp`: when the holder's +4 script target is live and its +8 pending flag
is set it publishes the "g_MiniGameBar:Hide()" named-method slot (SetSharedSlot ->
SlotMethodInvoke -> ReleaseSharedSlot), then clears byte[obj+8] and tail-calls
MiniGameBarRemoveAllButtons (sub_B827E0 -- also left the list: the hide/clear tail is real
now in `engine/gamemain_gui.cpp`, gating on the VM-core release object's byte[+0xAC] bit 1,
removing every pip button and clearing the pip vector through the new VectorEraseFrom
sub_1_B85490 erase-range helper) over the +0 bar. IDA renamed sub_1_B82860 ->
MiniGameBarHideStep / sub_1_B827D0 -> MiniGameBarRemoveAllButtons / sub_1_B85490 ->
VectorEraseFrom. See the README byte-identity table.)

(`MiniGameBarStepIfShown` 0xB83D50 has left the list -- the guarded mini-game-bar
step is real now in `engine/gamemain_gui.cpp`: the 14-byte thiscall over the +0x1C
mini-game-bar holder that swaps the receiver to holder+0 and tail-jumps into the
implemented `MiniGameBarStep` (0xB83380) while the holder's +8 shown flag is set,
otherwise returning straight away. Emitted as naked asm; only its 5-byte E9 tail jmp
is placement-dependent. IDA renamed sub_1_B83D40 -> MiniGameBarStepIfShown. See the
README byte-identity table.)

(`sub_C0FCD0` 0xC0FCD0 has left the list -- with the rest of the value-publish
holder chain (`sub_CBA750` 0xCBA750, `sub_CBA220` 0xCBA220 and `sub_6A8640`
0x6A8640), all real now in `engine/gamemain_gui.cpp`.
`NetEntityUniqueIDCtor` 0xC0FCD0 (0xC0FCD0 - 0xC0FCE0, 17 bytes) is the
thiscall `CNetEntityUniqueID` ctor: `mov eax, ecx / xor ecx, ecx` then the
`CNetEntityUniqueID` vftable store over +0 and the two zero words over +8 /
+0xC, returning the object -- the +4 word is deliberately left untouched by the
original, and the C++ reproduces that by simply not writing it. Not
byte-identical: the `1AF0A28h` imm32 vftable ref is a high-VA global, so it goes
through the zeroed `g_CNetEntityUniqueIDVtable` placeholder like the other
vtables in this build. Its three siblings are `NetEntityUniqueIDSetEntity`
0xC0FD10 (the `PtrFieldSetFlag` (0x77DBF0) null-test flag over `entity + 0x18`
into the inner object's +8, plus the original's stale-EDX +0xC write), the
explicit-word `NetEntityUniqueIDSetPair` 0xC0FD30 (the +8 / +0xC pair straight
from the caller -- `PacketManagerSendPacket` 0x686DE0's id-pair form) and the
fused `NetEntityUniqueIDFromEntity` 0xC102B0, which `NetManagerSendUniqueID`
0x6A8640 runs to build the holder before the `sub_A1A2D0` thunk tail; the packet
build in `MarriageGeneralPacketSend` 0xCBA220 takes the two halves separately
instead. All are placement-dependent (the high-VA vftable refs and the relative
E8 calls). `PacketManagerSendWithUniqueID` 0x686F20 -- the LIONHEAD
`CBuffer` / `CBinaryStreaming` / `CWriteStream` staging the send lands in -- is
real now too: it is the holder-object twin of `PacketManagerSendPacket`
0x686DE0, and the two bodies differ only in where the staged unique-id pair
comes from (the caller's `holder->+8` / `+0xC` words, read inline, versus the
`NetEntityUniqueIDSetPair` call the explicit-id form makes), so the
implementation forwards to `PacketManagerSendPacket` and keeps one copy of the
staging. The flag-0 half of the wrapper pair is implemented with it --
`PacketManagerSendUniqueIDUnreliable` 0xA1A310 (the byte-for-byte twin of
`PacketManagerSendUniqueIDReliable` 0xA1A2E0 with the flag word cleared, so the
packet lands in the per-entity record container at mgr+0x140) and
`NetManagerSendPacketUnreliable` 0x6A86E0 (`NetManagerSendPacket` 0x6A8690's twin
routed through that flag-0 wrapper; its two call sites, 0x857510 / 0x858600, are
still unimplemented). `NetManagerSendUniqueID` 0x6A8640 now goes through the real
reliable wrapper like its sibling instead of feeding the send directly, with the
holder as the `CNetEntityUniqueID` itself rather than a local 4 bytes off.
IDA renamed sub_1_C0FCC0 -> NetEntityUniqueIDCtor / sub_1_C0FD00 ->
NetEntityUniqueIDSetEntity / sub_1_C102A0 -> NetEntityUniqueIDFromEntity /
sub_1_6A8630 -> NetManagerSendUniqueID / sub_1_77DBE0 -> PtrFieldSetFlag /
sub_1_CBA210 -> MarriageGeneralPacketSend / sub_1_CBA740 -> ValueIdentityReset /
sub_1_A1A300 -> PacketManagerSendUniqueIDUnreliable / sub_1_6A86D0 ->
NetManagerSendPacketUnreliable.
See the README byte-identity table.)

(sub_D2F7F0 0xD2F7F0 has left the list -- the lazy element create-and-cache
step is real now in `engine/gamemain_gui.cpp`: `SlotElementLazyCreate` 0xD2F7F0
(0xD2F7F0 - 0xD2F88C, 156 bytes) is a cdecl + `retn 8` two-argument step (the
caller's handle slot in a1, the resource path slot in a2) that, while `*a1` is
null, concats the 0x1DBE2C4 prefix slot onto the path slot (`SharedSlotConcat`),
opens the result as a 16-byte `LHSFS::CLegacyFile` (`LegacyFileCtor`, mode 1 /
flag 2) and -- when the file exists (`LegacyFileHasData`) -- creates the element
through the CGUI +0x10 holder's vt[7] with the path string and caches it in
`*a1`, tearing the file block and the concatenated slot down either way. The
four call sites are `CGuiUiPanelsRefresh` (the 0x1DCA540 key), `MenuIndexSelect_0`,
`sub_1_D30360` and `InteractionMenuBankLoad`; the two implemented ones now run the real
create instead of the three-argument no-op stub. Not byte-identical: the
`__security_cookie` prologue, the relative E8 calls and the high-VA
`g_dword_1DBE2C4` global. IDA renamed sub_1_D2F7E0 -> SlotElementLazyCreate.
See the README byte-identity table.)

(sub_D2F9E0 0xD2F9E0 has left the list -- the GUI startup publish step is real
now in `engine/gamemain_gui.cpp`: `ManagerTickB_0` 0xD2F9E0 (0xD2F9E0 -
0xD2FB01, 289 bytes) is a thiscall + `retn 4` step (the sub-object in ECX --
the CGUI +0x34 object from `InteractionMenuBankLoad` / `CGuiUiPanelsRefresh`, the
menu-index table from `MenuIndexSelect_0` -- and the element / owner on the
stack) that publishes the "GUI:SetAsNotRunningInAnarkStudio()" method over the
element, refs the 0x1DBE2D0 scripts-directory slot and -- when the new
`ResolvedPathSlotKind` 0x18B03A0 directory gate passes (1 = directory, 2 = not
found, 6 = exists but not a directory; never 0) -- publishes the resolved
directory through the "String1" slot (`MiniGameBarButtonStringSet`), the
"GUI:StoreScriptsDirectoryAndLoadAppropriateScripts()" method and the
`GuiIsWidescreen`-selected widescreen display method, then the new
`GuiSubObjectHolderLatch` 0xD2F890 tail (the holder value seed through the
element's vt[1] and the this+0xCC latch `GuiSubObjectTick` consumes). The
directory slot is released either way and its g_Addend count returned. Six call
sites: `CGuiUiPanelsRefresh`, `MenuIndexSelect_0`, `sub_1_D30360` (three) and
`InteractionMenuBankLoad`; the two implemented ones now run the real publish. Not
byte-identical: the relative E8 calls, the `__security_cookie` prologue, the
high-VA string literals and the `g_dword_1DBE2D0` global. IDA renamed
sub_1_D2F9E0 -> ManagerTickB_0 (already named) / sub_1_D2F880 ->
GuiSubObjectHolderLatch / sub_1_18B0390 -> ResolvedPathSlotKind. See the README
byte-identity table.)

(sub_D68EE0 0xD68EE0 has left the list -- the packet manager's owner-node
key teardown is real now: `OwnershipKeyNodeRemove` 0xD68EE0 (0xD68EE0 -
0xD69020) walks the sub_6A6840 packet manager's +0x58 owner-node list (the
+0x6C sentinel) and, on the first node whose +0x10 red-black map contains
the handle, erases it through the ownership-map cluster (`OwnerKeyContains`
sub_7A4C70 / `OwnerTreeLowerBound` sub_75AD50 / `OwnerKeyEraseThunk`
sub_7A4E60 / `OwnerKeyErase` sub_75ED80 / `OwnerKeyRange` sub_759BC0 /
`OwnerKeyRangeCount` sub_758AD0 / `OwnerTreeIterAdvance` sub_534730 /
`OwnerTreeRangeErase` sub_533B50 / `OwnerTreeNodeErase` sub_534110 /
`OwnerTreeFreeAll` sub_534610 / `OwnerTreeLeftmost` sub_534650 /
`OwnerTreeRightmost` sub_5300D0 / `OwnerTreeRotateLeft` sub_52FB70 /
`OwnerTreeRotateRight` sub_52FBC0 / `OwnerListNodeDestroy` sub_1_D6A1E0 /
`OwnerListNodeErase` sub_1_D6A280), releasing the node (the
ReleaseOwnershipPacketSend / PauseDebugSharedNodeRelease pair) when its map
empties and unlinking it.  The four call sites (InteractionMenuClose /
CharacterInteractionStop / CharacterInteractionTeardown / sub_1_EB5DA0) +
NodeChainRefresh's sub_7A4E60 thunk now run the real code.  Not
byte-identical: the relative E8 calls and the __security_cookie prologues.
See the README byte-identity table. IDA renamed sub_1_D68ED0 ->
OwnershipKeyNodeRemove and the helper names above.)

(sub_6A8760 0x6A8760 has left the list -- it is implemented now as
`NetClientSideActive` 0x6A8760 (0x6A8760 - 0x6A8773), the client-side
net-role gate: `NetSessionClientReady` (sub_6835F0, the session object's
+0x3C / +0x3E byte pair) over `NetManagerSlot10` (sub_6A68A0, the net
manager's +0x10 session object) over `GetNetManager` (sub_6A66C0).  The
original is a 19-byte no-frame tail-call chain (`call GetNetManager` /
`mov ecx, eax` / `call NetManagerSlot10` / `mov ecx, eax` /
`jmp NetSessionClientReady`) with no null check on the net manager; the
reimplementation is plain C++ in that exact shape, so it is [NOT
byte-identical] placement-dependent (the three relative E8 / E9
displacements).  Its `NetHostSideActive` twin is 0x6A8780 (0x6A8780 -
0x6A8793), the same chain over `NetSessionHostReady` (sub_6835D0, the
+0x3C / +0x3D pair).  Both live in `engine\gamemain_gui.cpp` next to the
IsCutsceneInEffect tracked-slot cluster -- see the README byte-identity
table.)

(sub_84A390 0x84A390 has left the list -- `CGuiUiPanelsRefresh` 0x84A390 (0x84A390 -
0x84A4B7, 295 bytes) is real now in `engine/gamemain_gui.cpp`, and seven of its
per-panel leaves came with it: `CGuiUiPanelSubObjectPublish` 0xD846E0 (the
8-byte `push 0; call sub_D845A0` thiscall forwarder),
`CGuiUiPanelFlagGateSet` 0xBA8390 (the +0x4C latch behind `g_byte_1C86B9C`
+ the `ContentsRecordsRebind` probe), `CGuiUiPanelBindingListAppend` 0x8312B0 (the
pause-debug-sub +0x24 vector guard, the `LHAlloc(48)` record, the
`CHUDTextBoxCtor` resolve and the `PairCollectionInsertEntryForOwner` append),
`CGuiUiPanelOpacityPublish`
0x10DC4D0 + `CGuiUiPanelOpacityPublishPair` 0x10DC580 (the three-key slot
resolve, the mode-4 `AttributePublish` and the 0.0f `SimValueOpacityWrite`),
`CGuiUiPanelTargetPublishPair` 0x10DC8A0 (the +0x14 / +0x18 resolves and the
two +0x2C holder publishes), `CGuiUiPanelSlotPublishQuad` 0x10DAA80 (the four
key resolves) and `CGuiUiPanelPauseDebugBind` 0xDA88B0 with its
`CGuiUiPanelPauseDebugRecv` / `CGuiUiPanelPauseDebugSer` 0xDA89B0 / 0xDA89C0
(packet 0x17B `_ReaderWriterLock` registration + the three key resolves).  All
are [NOT byte-identical]: the relative E8 calls and the high-VA key-slot
globals.  Still on the list: `CGuiUiPanelHudManagerBuild` 0x8519D0 (1520 B --
the thirteen `NUI::*Manager` blocks behind the "Layer" resolve) and
`CGuiUiPanelBindingLoop` 0x10D7F40 (538 B -- the two ten-iteration binding-name
loops), plus the `sub_D845B0` leaf
(`sub_830F70` has left the list too -- it is `HolderTextBoxNodeInsert` 0x830F70
(0x830F70 - 0x830FB1), the +0x2C node holder's 48-byte CHUDTextBox node insert
(LHAlloc(48) + CHUDTextBoxCtor + PairCollectionInsertEntryForOwner), now
implemented in `engine/gamemain_gui.cpp`; and `sub_132FE40` has left the list --
it is `ContentsRecordsRebind` 0x132FE40
(0x132FE40 - 0x133001D), the "Contents" record rebind the flag gate runs:
the owner + vector-element-3 gates, the `AttrNodeChildFill` "CArray<T>"
child fill and -- on exactly 16 children -- the sixteen 0x1DDA840 record
rebinds plus the 0x1D5C500 / 0x1D5C540 / 0x1D5C580 static-record rebinds,
implemented in `engine/gamemain_gui.cpp` together with `ContentsRecordBind`
0x132F6A0 / `ContentsRecordBindTitle` 0x132F780 / `ContentsRecordTick`
0x132F2E0 / `F3NamedArrayReset` 0x4088F0 / `AttrChainValueTimeGet`
0x1014920 -- see the README byte-identity table; and `sub_10AA630` has left
the list -- it is `PairCollectionInsertEntryForOwner`
0x10AA630, see above; and `sub_101A350` has left the list -- it is
`CounterKeyedEntriesFlagSet` 0x101A350 (0x101A350 - 0x101A385), the tagged
collection's +8 flag-byte step over the `CounterCollectionFind(key)` block's
[+0x08, +0x0C] entry list, now implemented in `engine/gamemain_gui.cpp`; and
`sub_101A5F0` has left the list too -- it is `CHUDTextBoxCtor` 0x101A5F0
(0x101A5F0 - 0x101A636), the NUI::CHUDTextBox 48-byte record ctor (thiscall +
`retn 4`: the 0x1B44234 vftable + the key at +4 + the flag bytes + the
0.0f / 37.0f float seed + the trailing zeroed dwords) the eight binding-record
call sites run over their `LHAlloc(48)` block, now implemented in
`engine/gamemain_gui.cpp`).  See the README byte-identity table.)

(sub_1926D10 0x1926D10 has left the list -- it is `SplitRecordBlockFree`
0x1926D20 (0x1926D20 - 0x1926D3C, 28 bytes), the `SplitRecordBlockBuild`
(sub_1926EE0) 12-byte-record splitter's dtor, now implemented in `engine/gamemain_gui.cpp`: the record array
(`block[0]`) is freed through the `[dword_4_2075AE4 + 0x10]` heap-table free
slot (the `LHFreeCore` idiom) and the block word is then zeroed.  It is the
tail step of `CGuiEntityMapFill` (sub_B9FB50, 0xB9FB50 - 0xB9FC11), which is
also real now -- the +0xF0 target latch, the 0x1DD2FD4 delimiter-slot split and
the entity-map insert at +0xB8.  [NOT byte-identical]
(the high-VA heap-table absolute ref + the indirect slot call).  `sub_BA8070`
has left the list too -- it is `EntityMapValueSlot` 0xBA8080 (0xBA8080 -
0xBA8140, 192 bytes), the +0xB8 entity-map find-or-insert value-slot resolver,
now implemented in `engine/gamemain_gui.cpp` together with its whole tree
cluster (`EntityMapInsertNode` sub_1_BA6B20 0xBA6B30 / `EntityMapInsertPositioned`
sub_1_BA7840 0xBA7850 / `EntityMapEmplace` sub_1_BA7D10 0xBA7D20 /
`EntityMapRotateLeft` sub_1_BA3590 0xBA35A0 / `EntityMapRotateRight`
sub_1_BA1BC0 0xBA1BD0 / `EntityMapNextNode` sub_1_BA3040 0xBA3050 /
`EntityMapPrevNode` sub_1_BA3610 0xBA3620 / `EntityMapPairMatch`
sub_1_BA15C0 0xBA15D0) -- the per-module copy of the gamerpic-cache `Tree*`
family over 24-byte nodes with the +0x14 colour / +0x15 sentinel flags.  See
the README byte-identity table.)

(sub_85F360 0x85F360 has left the list -- it is `GdbRecordSlotFromName`
0x85F370 (0x85F370 - 0x85F3BC, 76 bytes), the GDB record-slot build from the
ANSI record name, now implemented in `engine/gamemain_gui.cpp` together with
its chain (`GdbRecordIdFromName` 0x1A196B0 / `GdbRecordTableFind` 0x1A195F0 /
`GdbReaderRecordFind` 0x1A197C0 / `GdbEntryPairFind` 0x50CC90 /
`GdbEntryLowerBound` 0x50CF10): the FNV-1a hash of the name + the MSVC
node-list walk over the reader's +0x14 head pointer (type 6 = the wildcard)
into the node's sorted {key, value} table search, then the reader's +0x20 /
+0x2C `GdbHashTableFind` resolve into the {record id, chain head} pair -- the
"ANSI -> wide slot conversion" of the earlier notes, and the
`CGuiEntityMapFill` delimiter-slot step's front end.  [NOT byte-identical]
(the E8 calls + the `__security_cookie` frames + the
`__invalid_parameter_noinfo` paths).  See the README byte-identity table.)

(sub_1926EE0 0x1926EE0 has left the list -- it is `SplitRecordBlockBuild`
0x1926EF0 (0x1926EF0 - 0x19274FF, 1551 bytes), the 12-byte-record splitter
ctor, now implemented in `engine/gamemain_gui.cpp` together with its
splitter-chain leaves `SplitSegTableFind` 0x1926490 / `SplitChainNext`
0x19278F0 / `SplitChainFindChar` 0x1927CA0 / `SplitChainCount` 0x1928070 and
`GdbHashTableFind` 0x50A400 (engine/gamemain_videos.cpp): the chain walk
counts segments and effective characters, allocates the zeroed record array
and the segment-pointer array, then emits one {kind, id, value-ptr} record
per unseen (segment, position) dedup key (the original's MSVC std::set tree
cluster is modelled by a sorted LHAlloc'd key array).  [NOT byte-identical]
(the E8 calls + the high-VA globals; the set-tree model).  See the README
byte-identity table.)

AnimsBankMount BankStringForId BankStringImplPhase CGuiActivate CGuiFrameUpdate CGuiShutdown CGuiSlotBlockFree CGuiTeardown CGuiTick CollectionRangeTailWorker ContainerDecodeCodec CounterEntryClear CounterRemoveById CounterRepublishAll EngineServiceInsert EngineServiceInsertInner FrameUpdateTail GuiDeferredFlush GuiInputManagerUpdate GuiIsWidescreen GuiPersistentTargetRefresh HeroIdEnsureTagString InteractionMenuValuePublish KeyedEntrySetString MenuIndexTest ObjectFlagCodec PauseDebugRecv3Worker PauseDebugSubTick PausePairCurrentEntryId PauseTextCacheAcquire PayloadSync PayloadWrite PendingEntityCount RecordArrayAppend RelationshipBarUpdate SaveGameValueAppend SendFullPauseMenuStatusPacket SlotDispatchCodec SlotElementPublish SlotOutBufferWordMutate SpeechBankMountCallback SpeechBankWideResize SubNodePayloadSync SubNodePayloadSyncChecked SyncBankStringCollection SyncImplWithBankContainer SyncNameMapCollection SyncStringMemberReplay SyncSubNodeMemberReplay ThumbstickLeftStore ThumbstickRightStore ValuePublish VmCoreField2C VmCoreSwitchEnter WideLoadElementDispatch WideLoadElementDispatch2 WideLoadStream WorkerStepDispatch sub_1016720 sub_1019E40 sub_10DE7D0 sub_1327ED0 sub_13A77E0 sub_1912350 WorkerChannelPostStep sub_19D1570 WorkerStepApply AttrChainValueResolve sub_1A00210 sub_463220 NetManagerSendPacket sub_7033E0 sub_720310 NetSaveGamePublish MenuElementOwnerPublish NodeListOwnerPublish sub_8606A0 sub_9F8AB0 sub_B83380 sub_BA0860 sub_C28C00 sub_D2F7F0 sub_D2FF40 NetNameMapHasCharacterInteraction KeyedMapEntryResolver sub_D70040 InteractionMenuBankLoad sub_D72D90 TreeFindOrInsertEntry sub_D82670 sub_D827F0 OwnerElementRelease AttributePublish sub_1016440 sub_101A3D0 sub_101AA70 sub_10AA5A0 sub_1805950 sub_18A64F0 sub_19D0C00 sub_19D1140 sub_19E2430 sub_1A00310 sub_1A174F0 sub_1A1BFD0 sub_1A76C80 sub_1A7ABD0 sub_1A7AC00 sub_1A7AC30 sub_404370 sub_404C40 sub_417D40 Swap4Bytes OwnerListValidate sub_56FB30 sub_574D10 sub_576640 sub_576C60 sub_576E70 sub_5770C0 sub_577430 sub_5775F0 sub_57B710 sub_57CEB0 sub_604D50 sub_61A280 sub_61ABB0 sub_6321F0 sub_659320 sub_664860 sub_6835B0 sub_6937F0 sub_69BE50 sub_6AC5B0 CguiTimerAccumulate CguiTimerElapsed sub_6ACB90 sub_6ACBE0 CGuiPauseStatusRefresh sub_6ADDF0 sub_6ADF50 sub_6AF270 sub_6AFAF0 sub_6AFC90 sub_6B0C60 sub_6B0DC0 sub_6B29B0 sub_6B6190 sub_6B6670 sub_7217B0 sub_721F60 sub_724C40 sub_724FA0 sub_725D80 sub_727170 sub_72A800 sub_72B660 sub_72B820 sub_72BD10 sub_72C5F0 sub_72D290 sub_72D4B0 sub_72D8F0 sub_7D40C0 sub_7D5330 sub_7D7E40 sub_7D8280 sub_7D87F0 sub_849D10 sub_84A4C0 sub_84AD90 sub_851660 sub_8526C0 sub_860370 CApplicationPacketDtor sub_9FAF70 sub_9FD880 sub_B6CAD0 sub_B6D4E0 MiniGameBarRemoveAllButtons sub_B9CC60 sub_B9FB50 sub_BB1420 sub_BB2FC0 sub_BB38D0 sub_BB3BB0 sub_BB3CF0 sub_BBD710 sub_BBDAE0 sub_BD9480 sub_C0F9C0 sub_C13410 sub_C13960 sub_C18060 sub_C27790 sub_CC6F60 sub_D2F740 sub_D2FB10 sub_D2FCC0 sub_D30170 KeyedMapLowerBound KeyedMapInsertNode KeyedMapInsertPositioned KeyedMapEmplace sub_D6FD80 sub_D6FDF0 sub_D73BC0 sub_D7A690 sub_D82A80 CounterCollectionRebuild sub_D9AFA0 sub_D9B560 sub_D9DA50 sub_DA5CB0 sub_DA80D0 sub_DA8370 sub_AA3640 sub_AAA250 sub_AD3EE0 sub_80EF20 sub_D4A260 sub_D68860 sub_D689E0 sub_BD9C00

(sub_6E7F20 0x6E7F20 has left the list -- it is `CoreScriptHandleManager` 0x6E7F20 (0x6E7F20 - 0x6E7F2D, 13 bytes), the VM-core thunk `call KoreGetVMCore; mov ecx,[ecx+8]; jmp EngineScriptHandleManager` -- the engine (the VM core's +8 slot) entity-script-handle manager, now implemented in `engine/luavm.cpp` together with the `EngineScriptHandleManager` sub_61A2C0 (0x61A2C0 - 0x61A2C7, 7 bytes) +0xC4 slot getter it tail-jumps into (the PDB's SchedulerProxy::GetNumNestedThreadSubscriptions slot; ReinitEngineLua stores the 80-byte CEntityScriptHandleManager sub_6E9620 there).  [NOT byte-identical] (the E8 call + the E9 tail jmp).  See the README byte-identity table.  sub_6E8E90 has left the list -- it is `ScriptValueConverter` 0x6E8E90 (0x6E8E90 - 0x6E90A6, 535 bytes), the value converter its result feeds, now implemented in `engine/luavm.cpp` together with the thirteen-helper handle-map cluster (HandleWrapperInit / HandleWrapperCopy / HandleWrapperAssign / HandleEntryInit / HandleEntryMove / HandleTreeLowerBound / HandleTreeFindExact / HandleNodeInit / HandleTreeRotateLeft / HandleTreeRotateRight / HandleTreeInsertNew / HandleTreeAdvanceLast / HandleTreeFindOrInsert).  [NOT byte-identical] (the relative E8 calls + the __security_cookie prologue).  See the README byte-identity table.)

(sub_C27800 0xC27800 has left the list -- `SlideFaderEntryFlush` 0xC27800
(0xC27800 - 0xC278EE, 222 bytes) is real, and so is the counter-attribute
clear it called as a stub: `CounterEntryAttributeClear` 0x10DF6C0 (0x10DF6C0 -
0x10DF6FE, 62 bytes), the mode-forwarding twin of `CounterRepublishAll`
sub_10AB910 / `CounterEntryRepublish` sub_10AB9B0.  The slide-fader entry flush
(HudScriptFlush sub_C28C00's first loop) builds and sends the
`ScriptedSlideFaderPacket` under `NetHostSideActive`, erases the entry through
`ListEraseByValue` sub_C27790, clears the entry's counter attributes through
`CounterEntryAttributeClear(collection(+8), entry, 2)` and republishes through
`CounterRepublishAll(collection(+0xC), entry, 3)`, both collections resolved by
the `GuiCounterCollection` guard.  Not byte-identical (the relative E8 calls and
the __security_cookie prologue).  Still on the list around it: sub_C278D0 /
sub_C27E40 / sub_C27330 (the three other `CounterEntryAttributeClear` callers).

(sub_D2FB10 has left the list -- `ManagerTickB` 0xD2FB10 (0xD2FB10 - 0xD2FCB7,
423 bytes) is real, with its whole deep chain: the `GuiRootSlotVecClearA/B`
sub_1_D9B610 / sub_1_D9B650 + `GuiRootSlotVecPushA` sub_1_D9B720 root-slot
forwarders over the `SharedSlotVecTruncate` sub_1_5190A0 / `SharedSlotRangeShift`
sub_1_459920 / `SharedSlotRangeRefCopy` sub_1_45A900 family, the
`SuggestionFlagBlockBuild` sub_1_1389FC0 + the five `SuggestionFlagPair*`
builders, the `PairVecPush` / `PairVecInsert` 8-byte-pair vector cluster and
the `VmEntitySubModeOne` sub_1_BB0EB0 / `PausePairHasCurrent` sub_1_BBD3D0 /
`PausePairNoVmSecondHasCurrent` sub_1_BBD440 / `PausePairSecondEntryId`
sub_1_BBD4E0 gates.  See the README byte-identity table's `ManagerTickB` row.)
See the README byte-identity table. IDA renamed sub_1_10DF6B0 ->
CounterEntryAttributeClear.)

`TextElementRepublish` sub_C28020 (0xC28020 - 0xC2810D, 237 bytes) has left
the list too: thiscall over the HUD-script container (the bank id + the
text-tag hash on the stack, `retn 8`), it stores `map[bankId] = textTag` into
the container's +0x34 tree through `MapValueSlotFor` sub_1_655700 (the
0x652-0x655 map cluster -- `MapHintedInsert` sub_1_6550B0 / `MapInsertNode`
sub_1_652B60 / `MapIterPrev` sub_1_64C7D0 / `MapLowerBoundInsert`
sub_1_6542E0 / `MapIterEqual` sub_1_61E770, all in engine/banktree.cpp,
reusing the BankTreeRotateLeft / BankTreeRotateRight helpers), then builds the
bank's text-tag shared slot (the `GuiCounterCollection(6, +0x18)` guard +
`KoreGetVMCore` -> sub_673BB0 -> `BankStringLookupAssign` sub_720310), assigns
it into the counter block's entries with the +0xC dirty latch through
`CounterEntryTextTagAssign` sub_1_C0E1D0, and releases the slot.  HudScriptFlush
sub_C28C00's bank-tree walk now passes its own container as ECX.  Not
byte-identical (the relative E8 calls and the __security_cookie prologue).
See the README byte-identity table. IDA renamed sub_1_655700 ->
MapValueSlotFor / sub_1_6550B0 -> MapHintedInsert / sub_1_652B60 ->
MapInsertNode / sub_1_64C7D0 -> MapIterPrev / sub_1_6542E0 ->
MapLowerBoundInsert / sub_1_61E770 -> MapIterEqual / sub_1_C0E1D0 ->
CounterEntryTextTagAssign.)


## engine\gamemain_package.cpp (10)

CPackageDataBuildCollectionEntry CPackageDataParsePackageXml CPackageDataWriteConfig sub_1801350 sub_1801990 sub_76B780 sub_76DB90 sub_76E7B0 sub_76F610 sub_EEBB10

## engine\gamemain_vfs.cpp (0)

(none -- sub_1C6E044 is resolved as RTTI data, not a function: 0x1C6E044 is
the original image's ??_R4 Complete Object Locator for the COM base class
CSingletonAddRelQueryImp<IRequestOperationManager@LHVFS, CNULLCompose@LHCOMUtils,
CNULLCompose, CNULLCompose, LHCOMUtils>, referenced only by the vtable slot
0x1BF7B10 (the COM base vt[5]) that the earlier model carried as a stub
literal.  It is now the named static kRttiColRequestOperationManagerComBase in
engine/gamemain_vfs.cpp (an F3CompleteObjectLocator), alongside its siblings
sub_1C6E058 / sub_1C6E06C -- the manager and finalizer vtables' other two stub
targets, also ??_R4 locators.)

(AudioSystemShutdown has left the list -- `AudioSystemShutdown`
0x14938C0 (0x14938C0 - 0x1493A83) is the CLSystemXAudio2 vtable[28] teardown
(the +0x14C element-list drain plus the three +0x70/+0x78/+0x80 voice-list and
the three +0x88/+0x90/+0x98 releasing-delete drains); it is now implemented in
engine/gamemain_vfs.cpp together with `AudioMixListErase` 0x1493BE0
(0x1493BE0 - 0x1493C4D) / `AudioMixListUnlink` 0x1493D30 (0x1493D30 - 0x1493D9D)
(the two intrusive-list node unlinks), `AudioMixVoiceRelease` 0x1512E20
(0x1512E20 - 0x1512E60) / `AudioMixElementRelease` 0x15133E0 (0x15133E0 -
0x1513435) (the two node teardowns) and `AudioMixElementVectorPush` 0x1495120
(0x1495120 - 0x1495184), plus the two inlined drain loops
(AudioMixVoiceListDrain / AudioMixReleaseListDrain).  sub_1_1492A20 0x1492A30
and sub_1_1492760 0x1492770 and the grow helper sub_1_1495070 0x1495070 stay
[remaining stub]s -- they are reached only through this chain.  See the README
byte-identity table.  IDA renamed sub_1_14938B0 -> AudioSystemShutdown /
sub_1_1493BD0 -> AudioMixListErase / sub_1_1493D20 -> AudioMixListUnlink /
sub_1512E10 -> AudioMixVoiceRelease / sub_15133D0 -> AudioMixElementRelease /
sub_1495110 -> AudioMixElementVectorPush.)

(AudioEngineCreateChain / sub_148FE80 have left the list -- `AudioEngineCreateChain`
0x1490060 (0x1490060 - 0x14902D3) is the XMA2 engine create chain and
`AudioEngineParamsConvert` 0x148FE90 (0x148FE90 - 0x1490060) is the 52-byte
parameter-block conversion; both are now implemented in engine/gamemain_vfs.cpp
together with `AudioEngineChainBuild` 0x14902E0 (0x14902E0 - 0x14903B5), the
gated engine-object chain bring-up that the old `AudioEngineCreateChain` stub
actually stood in for, and the inlined `AudioEngineParamsLevel` clamp helper.
See the README byte-identity table.  IDA renamed sub_1_14902D0 ->
AudioEngineChainBuild / sub_1_148FE80 -> AudioEngineParamsConvert.)

## engine\gamemain_videopts.cpp (1)

(sub_410970 has left the list -- it is `FloatOptionPairEqual` 0x410970 -
0x410999, the float-option map's {wrapper, node} pair-equality clone, now
implemented in engine/gamemain_videopts.cpp as a thin wrapper over the shared
`OptionPairEqualCore` body (byte-identical to `DetailOptionPairEqual` 0x410A20
and `IntOptionPairEqual` 0x4108C0, both also renamed in IDA).  Its only caller
is the float map's hinted insert `FloatOptionInsertHinted` sub_776DE0, itself
now implemented.)

(sub_411490 has left the list -- it is `FloatOptionPairSuccessor` 0x411490 -
0x4114F3, the float-option map's in-place pair-successor clone, now
implemented in engine/gamemain_videopts.cpp as a thin wrapper over the shared
`OptionPairSuccessorCore` body (`OptionPairSuccessor` 0x411500's body,
extracted; byte-identical apart from the two invalid-parameter rel32
displacements -- the int map's clone sub_1_411410 stays unported).  Its
callers are the float map's erase cluster sub_1_40EED0 / sub_1_40FDB0 (still
stubs) and the float map's hinted insert `FloatOptionInsertHinted` sub_776DE0,
itself now implemented.)

(sub_776210 has left the list -- it is `FloatOptionPairPredecessor` 0x776210 -
0x776299, the float-option map's in-place pair-predecessor clone, now
implemented in engine/gamemain_videopts.cpp as a thin wrapper over the shared
`OptionPairPredecessorCore` body (`OptionPairPredecessor` 0x755CD0's body,
extracted; 137 bytes, byte-identical to it and to the int map's clone
sub_1_776170 0x776180 apart from the two invalid-parameter rel32
displacements -- the int clone stays unported).  Its callers are the float
map's own insert machinery, the searched fallback `FloatOptionSearchInsert`
sub_776A80 and the hinted insert `FloatOptionInsertHinted` sub_776DE0 (both
now implemented), which call it exactly where
`OptionSearchInsertCore` / `OptionInsertHintedCore` call
`OptionPairPredecessor`.)

XmlCheckRootSection

## engine\gamemain_videos.cpp (0)

(All eight have left the list -- the GDB file-reader chain is complete in
engine/gamemain_videos.cpp: `GdbReaderLookup` 0x1A19D70 (0x1A19D70 -
0x1A19E04), the file lookup the GDB loader drives (the 4-byte block + the
64-byte lookup block grown through `GdbLookupBlockInit` 0x1926A10, the
`GdbFileLookup` 0x1926AA0 lookup, then -- on success -- the `GdbReaderRebuildHash`
0x1A198D0 rebuild and the `GdbReaderPublishSelfRefBlock` 0x50AA60 heap-publish),
`GdbFileLookup` 0x1926AA0 (0x1926AA0 - 0x1926C7D), the `GdbStateHashInsert`
0x50CA60 hash-insert with its `GdbStateEntryInsert` 0x50C9F0 +
`GdbStateEntryInsertWorker` 0x50C8D0 entry-insert step (plus the entry-span
growth chain below), `GdbReaderHashGrow`
0x50A160, `GdbFileReaderCtor` 0x50A540 and `GdbReaderStateCtor` 0x50C740 -- all
named in IDA and in the code, all with their README byte-identity rows.  The two
family members that are not separate ports: sub_50AD00 is `F3AStringAppend`
0x50AD00 (0x50AD00 - 0x50AE08, implemented in engine/XLip.cpp -- the mid-buffer
insert fast path and the reserve / throw chain are approximated) and sub_50AEA0
is `AStringCountBump` 0x50AEA0 (0x50AEA0 - 0x50AF99), inlined into
`GdbReaderPublishSelfRefBlock` as the documented +0x18 count-bump with the
std::length_error("list<T> too long") throw.  The entry-insert's deep
span-growth chain is now implemented too as the 0x4F2xxx "span vector" family
in engine/gamemain_videos.cpp -- `SpanVectorResize` 0x4F2420 (sub_1_4F2410),
`SpanVectorReserve` 0x4F2650 (sub_1_4F2640), `SpanVectorFill` 0x4F2E00
(sub_1_4F2DF0), `SpanVectorMoveSpan` 0x4F30C0 (sub_1_4F30B0),
`SpanVectorMoveSpanBack` 0x4F3100 (the ChunkBufferMoveSpanBack twin),
`SpanVectorThrowTooLong` 0x4804A0 (sub_1_480490), the `SpanVectorRangeCheck`
0x4F2C70 / `SpanVectorTailInsert` 0x4831D0 truncate helpers (folded into
`SpanVectorResize`) and the `GdbStateEntryRebase` 0x50C8B0 (sub_1_50C8A0)
entry re-base -- so the worker now appends the {key, string, NUL} record into
the state block's +0x14..+0x1C entry span instead of allocating it fresh.  See
the README byte-identity table.)

## engine\gamemain_xml.cpp (6)

XmlCheckRootSection XmlParseEntryBlock XmlReadBoolImpl sub_17E5370 sub_17E56C0 sub_17E6AD0

## engine\luavm.cpp (13)

KoreBuiltinStringOp KoreFinishMistInstance KoreLookupInternedString KoreMaterialUpdateVec4 ResourceContextMeshSlot sub_1980490 sub_19C0400 sub_19C0660 sub_19D0FC0 sub_19D1070 sub_19C0350 sub_5E3290 sub_5E45E0

## engine\netinit.cpp (2)

CNetLiveSystemCtor CNetLiveSystemDtor

## Flat list (all unique)

OpenDataStreamFile SpeechBankWideResize WideLoadStream StreamReadByteFlag StreamReadWord8 XmlParseEntryBlock AnimsBankMount BankStringForId BankStringImplPhase CGuiActivate CGuiFrameUpdate CGuiShutdown CGuiSlotBlockFree CGuiTeardown CGuiTick CollectionRangeTailWorker ContainerDecodeCodec CounterEntryClear CounterRemoveById CounterRepublishAll EngineServiceInsert EngineServiceInsertInner FrameUpdateTail GuiDeferredFlush GuiInputManagerUpdate GuiIsWidescreen GuiPersistentTargetRefresh HeroIdEnsureTagString InteractionMenuValuePublish KeyedEntrySetString MenuIndexTest ObjectFlagCodec PauseDebugRecv3Worker PauseDebugSubTick PausePairCurrentEntryId PauseTextCacheAcquire PayloadSync PayloadWrite PendingEntityCount RecordArrayAppend RelationshipBarUpdate SaveGameValueAppend SendFullPauseMenuStatusPacket SlotDispatchCodec SlotElementPublish SlotOutBufferWordMutate SpeechBankMountCallback SubNodePayloadSync SubNodePayloadSyncChecked SyncBankStringCollection SyncImplWithBankContainer SyncNameMapCollection SyncStringMemberReplay SyncSubNodeMemberReplay ThumbstickLeftStore ThumbstickRightStore ValuePublish VmCoreField2C VmCoreSwitchEnter WideLoadElementDispatch WideLoadElementDispatch2 WorkerStepDispatch sub_1016720 sub_1019E40 sub_10DE7D0 sub_1327ED0 sub_13A77E0 sub_1912350 WorkerChannelPostStep sub_19D1570 WorkerStepApply AttrChainValueResolve sub_1A00210 sub_463220 NetManagerSendPacket sub_7033E0 sub_720310 NetSaveGamePublish MenuElementOwnerPublish NodeListOwnerPublish sub_8606A0 sub_9F8AB0 sub_B83380 sub_BA0860 sub_C28C00 sub_D2F7F0 sub_D2FF40 NetNameMapHasCharacterInteraction KeyedMapEntryResolver sub_D70040 InteractionMenuBankLoad sub_D72D90 TreeFindOrInsertEntry sub_D82670 sub_D827F0 OwnerElementRelease AttributePublish sub_1016440 sub_101A3D0 sub_101AA70 sub_10AA5A0 sub_1805950 sub_18A64F0 sub_19D0C00 sub_19D1140 sub_19E2430 sub_1A00310 sub_1A174F0 sub_1A1BFD0 sub_1A76C80 sub_1A7ABD0 sub_1A7AC00 sub_1A7AC30 sub_404370 sub_404C40 sub_417D40 Swap4Bytes OwnerListValidate sub_56FB30 sub_574D10 sub_576640 sub_576C60 sub_576E70 sub_5770C0 sub_577430 sub_5775F0 sub_57B710 sub_57CEB0 sub_604D50 sub_61A280 sub_61ABB0 sub_6321F0 sub_659320 sub_664860 sub_6835B0 sub_6937F0 sub_69BE50 sub_6AC5B0 CguiTimerAccumulate CguiTimerElapsed sub_6ACB90 sub_6ACBE0 CGuiPauseStatusRefresh sub_6ADDF0 sub_6ADF50 sub_6AF270 sub_6AFAF0 sub_6AFC90 sub_6B0C60 sub_6B0DC0 sub_6B29B0 sub_6B6190 sub_6B6670 sub_7217B0 sub_721F60 sub_724C40 sub_724FA0 sub_725D80 sub_727170 sub_72A800 sub_72B660 sub_72B820 sub_72BD10 sub_72C5F0 sub_72D290 sub_72D4B0 sub_72D8F0 sub_7D40C0 sub_7D5330 sub_7D7E40 sub_7D8280 sub_7D87F0 sub_849D10 sub_84A4C0 sub_84AD90 sub_851660 sub_8526C0 sub_860370 CApplicationPacketDtor sub_9FAF70 sub_9FD880 sub_B6CAD0 sub_B6D4E0 MiniGameBarRemoveAllButtons sub_B9CC60 sub_B9FB50 sub_BB1420 sub_BB2FC0 sub_BB38D0 sub_BB3BB0 sub_BB3CF0 sub_BBD710 sub_BBDAE0 sub_BD9480 sub_C0F9C0 sub_C13410 sub_C13960 sub_C18060 sub_C27790 sub_CC6F60 sub_D2F740 sub_D2FB10 sub_D2FCC0 sub_D30170 KeyedMapLowerBound KeyedMapInsertNode KeyedMapInsertPositioned KeyedMapEmplace sub_D6FD80 sub_D6FDF0 sub_D73BC0 sub_D7A690 sub_D82A80 CounterCollectionRebuild sub_D9AFA0 sub_D9B560 sub_D9DA50 sub_DA5CB0 sub_DA80D0 sub_DA8370 CPackageDataBuildCollectionEntry CPackageDataParsePackageXml CPackageDataWriteConfig XmlInternElementValue sub_1801350 sub_1801990 sub_76B780 sub_76DB90 sub_76E7B0 sub_76F610 sub_EEBB10 sub_EED450 CBasicRequestManagerDeletingDtor VirtualFileSystemRebuildNodeMap XmlCheckRootSection FloatOptionPairEqual FloatOptionPairPredecessor sub_7766D0 sub_776A90 sub_776DE0 XmlReadBoolImpl sub_17E5370 sub_17E56C0 sub_17E6AD0 KoreBuiltinStringOp KoreFinishMistInstance KoreLookupInternedString KoreMaterialUpdateVec4 ResourceContextMeshSlot sub_1980490 sub_19C0400 sub_19C0660 sub_19D0FC0 sub_19D1070 sub_19C0350 sub_5E3290 sub_5E45E0 CNetLiveSystemCtor CNetLiveSystemDtor sub_AA3640 sub_AAA250 sub_AD3EE0 sub_80EF20 sub_D4A260 sub_D68860 sub_D689E0 sub_BD9C00

(sub_D4A260 0xD4A260 has left the list -- `ReleaseInteractingEntityLocks`
0xD4A260 (sub_1_D4A250, 0xD4A260 - 0xD4A4B3, 595 bytes), the
interacting-entity-lock release over the `NetManagerSlot48` (sub_6A6860)
sub-object of `GetNetManager`: the +0x20 lock-list walk erasing every node
whose +0x1C matches the id, with the `InteractingLockEntryPrune`
0xD498C0 (sub_1_D498B0) name-map prune, the `InteractingLockNodeErase`
0xD4D290 (sub_1_D4D280) / `LockSubKeyNodeErase` 0xD4D150 (sub_1_D4D140) /
`LockEntryNodeErase` 0xD4DE20 (sub_1_D4DE10) / `LockEntryNodeFinalize`
0xD4D420 (sub_1_D4D410) / `LockSubListClear` 0xD4C820 (sub_1_D4C810) list
helpers and the `LockCursorGuard` debug-iterator guard shape, all implemented
in engine/gamemain_gui.cpp together; the `CharacterInteractionStop` /
`CharacterInteractionTeardown` call sites now pass the +0x98 lock id.  See
the README byte-identity table.)

(sub_197F540 has left the list -- it is 0x197F550 (0x197F550 - 0x197FB23,
1491 bytes) `MeshFileHeaderDecode`, the NEngine::CResourceInfoMesh file-header
decode over an open NFile::CMemoryDataInputStream (the "sub_197F540 decode"
the ResourceInfoMeshLoadData stub note referred to; the list entry carries the
project's address-minus-0x10 name convention), now implemented in
engine/luavm.cpp: the stream vtable-slot-2 (offset 8) tell, the 8-byte file
tag pull (the inline +0x0C/+0x14/+0x04 window drain or the StreamBufferRead
refill -- a module-private copy now lives in engine/luavm.cpp too), the
"DefMeshF" default-file warning / "MeshFile" accept / unknown-header fail
arms, the +0x18-flag byte-swapped 4-byte version word with the [46, 47] range
check and the chained "Invalid mesh file version: <v> Should be at least 46
and at most 47 Mesh: #<key>" message over the RefSharedSlot / CopySharedSlot /
AppendSharedSlot slot chain, and the success path storing the version at
mesh+0xB0 and dataOffset + (tellNow - startTell) at mesh+0xB4, the
ResourceBoundsInit re-init over mesh+0x30, the mesh+0x8E byte zero and the
mesh+0x70 clamp to at most 3.  Its two callers stay [remaining stubs] here:
ResourceInfoMeshLoadData (0x197FB30, the ctor-tail stream open) and the
lazy-load twin sub_1_197FE90 (0x197FEA0); see the README byte-identity table.)
