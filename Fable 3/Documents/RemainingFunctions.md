# Fable 3 — functions still to implement (2026-12-15, post crash #49)

Generated from the `[remaining stub]` markers in the decompile source:
*defined* = a stub function already exists in the source (no-op/partial body);
*leaf* = an original `sub_XXXXXX` referenced by stub markers but not yet defined at all.

**Total: 392 unique functions** (178 defined stubs, 222 leaf subs, before cross-module dedup).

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
then the relative call into sub_753A80, i.e. `sub_753A80(saveGame, 0, 1, 1)`;
the 0x754880 binder registers it as the Lua "DoHeroSaveOnly" binding, and the +0x44
value-publish tail -- `ValuePublish` / sub_CC44B0 / sub_CC4810 / sub_CC4B70 /
sub_CC6F60 / sub_CC7290 / sub_CC7570 / sub_D0BD90 / sub_1081B70 -- reaches it from
`ValuePublish`'s save-game branch). It joins `sub_753A80` 0x753A80 (0x753A80 -
0x753DB0 -- the Lua "SaveGame" publish body and the shared target of the whole
0x753xxx save-game thunk family; the 3-flag sibling of `sub_753010`) as the new
*leaf* under `engine\gamemain_gui.cpp`. See the README byte-identity table.)

(EngineServiceInsert 0x18E8C40 is implemented -- the 17-byte engine-service
 registration wrapper (thiscall + `retn 8`: `edi = *(this+4)` = the impl, then
 the inner with the registry key and the listener object) -- together with
 `EngineServiceInsertInner` 0x57B3A0 and its whole registry chain:
 `RecordArrayLowerBound` 0x57CEC0 (the classic lower_bound over the impl's +0x28
 sorted 36-byte record array, publishing the running pointer through the 8-byte
 {index, record} iterator), `RecordListenerPublish` 0x57B720,
 `CountedPairVectorAppend` 0x57BF60, `CountedPairVectorInsert` 0x57CCE0 and
 `DisposeObjectWithFlagOne` 0x57D350 (the generic `obj->vt[0](obj, 1)` SEH
 handler). The one callee left without a body of its own is
 `CountedPairVectorInsertShift` 0x57DBC0 -- the 538-byte pair-vector
 splice/grow leaf under `CountedPairVectorInsert`, whose own sub_57DDD0 /
 sub_5801A0 / sub_5813F0 / sub_5807C0 / sub_580820 / sub_580100 / sub_580CB0
 chain is unimplemented too. See the README byte-identity table.)

(`GuiInputManagerFlush` 0xBB15D0 has joined the list -- it is the *second*
method on the +0x18 GUI input-manager object (the one `GuiInputManagerUpdate`
0xBB17C0 runs over), the "session / network state changed, flush the input
manager" step. Its +0x44 map-lookup head and its +0x24 pending-reset block are
real now, and `MenuModeFieldSet` 0xD2F650 / `MenuSlotAllowed` 0xD2F6A0 /
`MenuSlotElementRelease` 0xD2F8E0 / `SlotIdentityInstall` 0xC0F930 are
implemented, but five of its callees are new [remaining stubs]:
`AudioEmitterNotify` 0xBA9250, `GuiDeferredElementDetach` 0x6AFA50,
`MenuElementOwnerLookup` 0x851850, `HeapManagerNamedSlotAcquire` 0x18FAAE0 and
`HeapManagerBucketRelease` 0x18FB5B0. Its five call sites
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
sub_C18060 (the +0x5C counter-list free + self-link re-init). The only callee left
without a body of its own is `sub_686DE0` 0x686DE0 -- the net-manager packet-send
staging chain, already a documented no-op in gamemain_net.cpp. `PauseDebugSubDropKey`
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
 tail. The only callee left without a body of its own is the tick-rate double
 getter sub_673C70 -- the slot reads its global (`g_dbl_1C94068`) directly, so it
 stays listed here as a leaf. See the README byte-identity table.)

(CGuiTeardown's tail is now closed out: sub_6B6670 -> `CGuiSubObjectTeardown`
(the NUI::CGUI +0x08 sub-object teardown) and its whole release cluster are
implemented -- `GuiEdgeCueBlockRelease` sub_1_D7D690, `GuiRelationshipBarBlockRelease`
sub_1_D7C650, `GuiRefTripleBlockRelease` sub_1_D7BD70, `GuiWideSlotPairRelease`
sub_1_D7B980, `GuiPendingQueueBlockRelease` sub_1_D7A4B0, `GuiCallbackHubBlockRelease`
sub_1_B9F960, `GuiInputCallbackManagerRelease` sub_1_D78F20, `GuiNodeListDrain`
sub_1_D79200, `GuiDeferredHandleRelease` sub_1_6B19F0, `GuiRootSlotTextRelease`
sub_1_489540, `GuiBankBlockRelease` sub_1_6B4D30 and `GuiInnerSlotRelease`
sub_1_79EFE0, over the two synthesised idioms `GuiRefBlockRelease` /
`GuiVtableSlotRelease`. Its own leaves stay listed below: the `GuiSlotTreeClear`
slot-tree clear family (sub_1_497790 / sub_1_43CCA0 / sub_1_BA7930 / sub_1_BA67E0 /
sub_1_D7B4C0), `GuiInnerSlotStep` sub_1_80AF40, `GuiTextSlotProbe` sub_1_434050,
`GuiQueueStep` sub_1_D7A2F0, `GuiQueueLoaderStep` sub_1_76AFF0, `GuiHubStep` /
`GuiHubSubStep` sub_1_BA5190 / sub_1_BA5210 and `GuiHubNodeClear` sub_1_BA4DE0.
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
 already-implemented sub_576480 `CollectionRangeMoveSlot` leaf. Both leave the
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
 (sub_6B4610 / sub_D80E20 / sub_D7F150 / sub_6B4B40 / sub_B81810 / sub_138E330 /
 sub_138C7B0 / sub_D77EE0 / ...) still appear below as leaves. See the README
 byte-identity table.)

(XmlParseEntryBlock 0x17E69D0 is now implemented, with its whole
`CXMLDocumentParser` front end: `CXMLParserCtor` 0x17E5370, `XmlParseEntrySource`
0x17E56C0, `XmlFileBlockAdopt` 0x17E6940, `GetXmlWriteStreamBlock` 0x17DB2E0,
`XmlBufferReset` 0x17E4930, `XmlSetCurrentName` 0x17E4560, `XmlParserInitManager`
0x17E5560 + the manager hook family, and `XmlReportFormat` 0x17E4FA0 +
`XmlReportStderr` 0x17E4E80 -- all in `engine/gamemain_xml.cpp`; see the README
byte-identity table. It only appeared here because the sibling `OpenXmlFile` /
`ReopenXmlFileBlock` stub markers cross-reference it. The LHXML parse core stays a
remaining stub (`XmlParseChunk` 0x17E51C0 over sub_17F6050, the manager ctor
sub_17FCAC0 / table build sub_17F7140, the manager teardown sub_17F5EA0 and the
three element hooks sub_17E52F0 / sub_17E53E0 / sub_17E54D0), so no element tree is
ever produced.)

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

Suggested work order: gamemain_filesys/banks (BankFileSystemOpen chain) -> videopts -> luavm -> package/xml -> gui (the bulk) -> netinit/audio/videos/gamethread.

## engine\gamemain.cpp (0)

(none -- sub_718250 is now implemented as RegisterAssetLanguages)

## engine\gamemain_audio.cpp (2)

sub_1464490 sub_150B9B0 (sub_150C1E0 now implemented as MapSuccessorEntry in gamemain_banks.cpp)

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
0xBB0F30 (the 32-entry menu-index publish gate over the 0x1BB0F5C byte table),
`HashString100` 0x407BE0 (the engine's capped 100-character string hash),
`SlotNameKey` 0x408830 (`HashString100(s) & 0x07FFFFFF`), `SlotRecordFindByKey`
0x1015210 (the vt[14] owner + vt[1] count + vt[3] record walk) and `SlotValueInvoke`
0x131F410 (the vt[8] invoker + vt[18] value dispatch). So `sub_131F410`,
`sub_407BE0` and `sub_BB0F30` have left the list; `ThumbstickLeftStore` stays on it
while its `sub_10146D0` named-method invoke is still a stub. IDA renamed
sub_1_407BD0 -> HashString100 / sub_1_408820 -> SlotNameKey / sub_1_1015210 ->
SlotRecordFindByKey / sub_1_131F400 -> SlotValueInvoke / sub_1_BB0F20 ->
MenuIndexPublishesSlot. See the README byte-identity table.)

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

## engine\gamemain_gui.cpp (296)

AnimsBankMount BankStringForId BankStringImplPhase CGuiActivate CGuiFrameUpdate CGuiShutdown CGuiSlotBlockFree CGuiTeardown CGuiTick CollectionRangeTailWorker ContainerDecodeCodec CounterEntryClear CounterRemoveById CounterRepublishAll EngineServiceInsert EngineServiceInsertInner FrameUpdateTail GuiDeferredFlush GuiInputManagerUpdate GuiIsWidescreen GuiPersistentTargetRefresh HeroIdEnsureTagString InteractionMenuValuePublish KeyedEntrySetString MenuIndexTest ObjectFlagCodec OptionMapFindOrInsert PauseDebugRecv3Worker PauseDebugSubTick PausePairCurrentEntryId PauseTextCacheAcquire PayloadSync PayloadWrite PendingEntityCount RecordArrayAppend RelationshipBarUpdate SaveGameValueAppend SendFullPauseMenuStatusPacket SlotDispatchCodec SlotElementPublish SlotOutBufferWordMutate SpeechBankMountCallback SpeechBankWideResize SubNodePayloadSync SubNodePayloadSyncChecked SyncBankStringCollection SyncImplWithBankContainer SyncNameMapCollection SyncStringMemberReplay SyncSubNodeMemberReplay ThumbstickLeftStore ThumbstickRightStore ValuePublish VmCoreField2C VmCoreSwitchEnter WideLoadElementDispatch WideLoadElementDispatch2 WideLoadStream WorkerStepDispatch sub_10143B0 sub_10146D0 sub_1015190 sub_1015300 sub_1016720 sub_1016850 sub_1019E40 sub_10A9EA0 sub_1327ED0 sub_13A77E0 sub_1912350 WorkerChannelPostStep sub_19D1570 WorkerStepApply sub_19F9340 sub_1A00210 sub_463220 sub_6A8690 sub_6A8A90 sub_6AFA50 sub_7033E0 sub_720310 sub_753010 sub_7D5FA0 sub_851820 sub_851850 sub_8606A0 sub_8AF220 sub_9EE3E0 sub_9F8AB0 sub_B82870 sub_B83380 sub_B83D50 sub_BA0860 sub_BA83B0 sub_C0FCD0 sub_C13F60 sub_C14180 sub_C28C00 sub_C7BDA0 sub_CB2D00 sub_CBA220 sub_CBA750 sub_CC4B70 sub_D2F7F0 sub_D2F9E0 sub_D2FF40 sub_D49520 KeyedMapEntryResolver sub_D68EE0 sub_D70040 sub_D701B0 sub_D72D90 sub_D7A540 sub_D7B7F0 sub_D81C40 sub_D82670 sub_D827F0 sub_D87380 sub_D95470 sub_D9AC80 sub_10146F0 sub_1016440 sub_101A3D0 sub_101AA70 sub_10AA5A0 sub_1141CA0 sub_132AC40 sub_132F250 sub_1346E60 sub_1805950 sub_18A64F0 sub_19D0C00 sub_19D1140 sub_19E2430 sub_19FAF90 sub_1A00310 sub_1A174F0 sub_1A1BFD0 sub_1A5DAC0 sub_1A6DD30 sub_1A76C80 sub_1A7ABD0 sub_1A7AC00 sub_1A7AC30 sub_404370 sub_404C40 sub_417D40 sub_455170 sub_458F90 Swap4Bytes sub_548EC0 sub_56FB30 sub_574D10 sub_576480 sub_576640 sub_576C60 sub_576E70 sub_5770C0 sub_577430 sub_5775F0 sub_57B710 sub_57CEB0 sub_604D50 sub_61A280 sub_61ABB0 sub_626EF0 sub_6321F0 sub_659320 sub_664860 sub_673C70 sub_674030 sub_6835B0 sub_6937F0 sub_69BE50 sub_6A8640 sub_6A8760 sub_6AC5B0 sub_6ACAD0 sub_6ACB40 sub_6ACB90 sub_6ACBE0 sub_6ACC40 sub_6ADDF0 sub_6ADF50 sub_6AF270 sub_6AFAF0 sub_6AFC90 sub_6B0C60 sub_6B0DC0 sub_6B29B0 sub_6B3310 sub_6B4A20 sub_6B52D0 sub_6B6190 sub_6B6670 sub_7217B0 sub_721F60 sub_724C40 sub_724FA0 sub_725D80 sub_727170 sub_72A800 sub_72B660 sub_72B820 sub_72BD10 sub_72C5F0 sub_72D290 sub_72D4B0 sub_72D8F0 sub_749A00 sub_7D40C0 sub_7D5330 sub_7D59E0 sub_7D5AF0 sub_7D7E40 sub_7D8280 sub_7D87F0 sub_825100 sub_849D10 sub_84A390 sub_84A4C0 sub_84AD90 sub_851660 sub_8526C0 sub_860370 sub_918500 sub_9EDB40 sub_9EE270 sub_9FAF70 sub_9FD880 sub_B6CAD0 sub_B6D4E0 sub_B827E0 sub_B9C6C0 sub_B9C760 sub_B9CC60 sub_B9FB50 sub_BB1420 sub_BB2FC0 sub_BB38D0 sub_BB3BB0 sub_BB3CF0 sub_BBD710 sub_BBDAE0 sub_BD9480 sub_BDA140 sub_C0F9C0 sub_C13410 sub_C13960 sub_C13A60 sub_C13C60 sub_C18060 sub_C27790 sub_C27800 sub_C28020 sub_CB0460 sub_CB4BE0 sub_CB4D00 sub_CC6F60 sub_D2F740 sub_D2FB10 sub_D2FCC0 sub_D30170 KeyedMapLowerBound KeyedMapInsertNode KeyedMapInsertPositioned KeyedMapEmplace sub_D6FD80 sub_D6FDF0 sub_D73BC0 sub_D78D30 sub_D79B90 sub_D7A690 sub_D82A80 sub_D86F90 sub_D87CA0 sub_D9AFA0 sub_D9B560 sub_D9DA50 sub_DA5CB0 sub_DA80D0 sub_DA8370 sub_E312C0 sub_F32C20 sub_F32D20

## engine\gamemain_package.cpp (15)

CPackageDataBuildCollectionEntry CPackageDataInsertPair CPackageDataParsePackageXml CPackageDataWriteConfig XmlInternElementValue sub_1801350 sub_1801990 sub_7678E0 sub_76B780 sub_76DB90 sub_76E7B0 sub_76F000 sub_76F610 sub_EEBB10 sub_EED450

## engine\gamemain_vfs.cpp (6)

AudioEngineCreateChain AudioSystemShutdown CBasicRequestManagerDeletingDtor VirtualFileSystemRebuildNodeMap sub_148FE80 sub_1C6E044

## engine\gamemain_videopts.cpp (19)

FindDetailOptionValue FindIntOptionValue XmlCheckRootSection sub_410970 sub_410A20 sub_411490 sub_411500 sub_412180 sub_755CD0 sub_75C9D0 sub_75DC10 sub_75EE80 sub_776210 sub_776470 sub_7766D0 sub_776930 sub_776A90 sub_776BF0 sub_776DE0

## engine\gamemain_videos.cpp (8)

GdbFileLookup GdbReaderLookup GdbStateEntryInsertWorker sub_50A160 sub_50A540 sub_50AD00 sub_50AEA0 sub_50C740

## engine\gamemain_xml.cpp (7)

XmlCheckRootSection XmlInternElementValue XmlParseEntryBlock XmlReadBoolImpl sub_17E5370 sub_17E56C0 sub_17E6AD0

## engine\luavm.cpp (23)

KoreBuiltinStringOp KoreBuiltinValueMetaSlotWrite KoreFinishMistInstance KoreLookupInternedString KoreMaterialUpdateVec4 ResourceContextMapReselect ResourceContextMeshSlot sub_1980490 sub_19C0400 sub_19C0660 sub_19D0FC0 sub_19D1070 sub_19D19C0 sub_19D1AC0 sub_19D1C00 sub_431FF0 sub_197F540 sub_19C0350 sub_5E3290 sub_5E4500 sub_5E4570 sub_5E45E0 sub_E61210

## engine\netinit.cpp (2)

CNetLiveSystemCtor CNetLiveSystemDtor

## Flat list (all unique)

AudioFaderVectorGroupSet sub_1464490 sub_150B9B0 OpenDataStreamFile SpeechBankWideResize WideLoadStream StreamReadByteFlag StreamReadWord8 XmlParseEntryBlock AnimsBankMount BankStringForId BankStringImplPhase CGuiActivate CGuiFrameUpdate CGuiShutdown CGuiSlotBlockFree CGuiTeardown CGuiTick CollectionRangeTailWorker ContainerDecodeCodec CounterEntryClear CounterRemoveById CounterRepublishAll EngineServiceInsert EngineServiceInsertInner FrameUpdateTail GuiDeferredFlush GuiInputManagerUpdate GuiIsWidescreen GuiPersistentTargetRefresh HeroIdEnsureTagString InteractionMenuValuePublish KeyedEntrySetString MenuIndexTest ObjectFlagCodec OptionMapFindOrInsert PauseDebugRecv3Worker PauseDebugSubTick PausePairCurrentEntryId PauseTextCacheAcquire PayloadSync PayloadWrite PendingEntityCount RecordArrayAppend RelationshipBarUpdate SaveGameValueAppend SendFullPauseMenuStatusPacket SlotDispatchCodec SlotElementPublish SlotOutBufferWordMutate SpeechBankMountCallback SubNodePayloadSync SubNodePayloadSyncChecked SyncBankStringCollection SyncImplWithBankContainer SyncNameMapCollection SyncStringMemberReplay SyncSubNodeMemberReplay ThumbstickLeftStore ThumbstickRightStore ValuePublish VmCoreField2C VmCoreSwitchEnter WideLoadElementDispatch WideLoadElementDispatch2 WorkerStepDispatch sub_10143B0 sub_10146D0 sub_1015190 sub_1015300 sub_1016720 sub_1016850 sub_1019E40 sub_10A9EA0 sub_1327ED0 sub_13A77E0 sub_1912350 WorkerChannelPostStep sub_19D1570 WorkerStepApply sub_19F9340 sub_1A00210 sub_463220 sub_6A8690 sub_6A8A90 sub_6AFA50 sub_7033E0 sub_720310 sub_753010 sub_7D5FA0 sub_851820 sub_851850 sub_8606A0 sub_8AF220 sub_9EE3E0 sub_9F8AB0 sub_B82870 sub_B83380 sub_B83D50 sub_BA0860 sub_BA83B0 sub_C0FCD0 sub_C13F60 sub_C14180 sub_C28C00 sub_C7BDA0 sub_CB2D00 sub_CBA220 sub_CBA750 sub_CC4B70 sub_D2F7F0 sub_D2F9E0 sub_D2FF40 sub_D49520 KeyedMapEntryResolver sub_D68EE0 sub_D70040 sub_D701B0 sub_D72D90 sub_D7A540 sub_D7B7F0 sub_D81C40 sub_D82670 sub_D827F0 sub_D87380 sub_D95470 sub_D9AC80 sub_10146F0 sub_1016440 sub_101A3D0 sub_101AA70 sub_10AA5A0 sub_1141CA0 sub_132AC40 sub_132F250 sub_1346E60 sub_1805950 sub_18A64F0 sub_19D0C00 sub_19D1140 sub_19E2430 sub_19FAF90 sub_1A00310 sub_1A174F0 sub_1A1BFD0 sub_1A5DAC0 sub_1A6DD30 sub_1A76C80 sub_1A7ABD0 sub_1A7AC00 sub_1A7AC30 sub_404370 sub_404C40 sub_417D40 sub_455170 sub_458F90 Swap4Bytes sub_548EC0 sub_56FB30 sub_574D10 sub_576480 sub_576640 sub_576C60 sub_576E70 sub_5770C0 sub_577430 sub_5775F0 sub_57B710 sub_57CEB0 sub_604D50 sub_61A280 sub_61ABB0 sub_626EF0 sub_6321F0 sub_659320 sub_664860 sub_673C70 sub_674030 sub_6835B0 sub_6937F0 sub_69BE50 sub_6A8640 sub_6A8760 sub_6AC5B0 sub_6ACAD0 sub_6ACB40 sub_6ACB90 sub_6ACBE0 sub_6ACC40 sub_6ADDF0 sub_6ADF50 sub_6AF270 sub_6AFAF0 sub_6AFC90 sub_6B0C60 sub_6B0DC0 sub_6B29B0 sub_6B3310 sub_6B4A20 sub_6B52D0 sub_6B6190 sub_6B6670 sub_7217B0 sub_721F60 sub_724C40 sub_724FA0 sub_725D80 sub_727170 sub_72A800 sub_72B660 sub_72B820 sub_72BD10 sub_72C5F0 sub_72D290 sub_72D4B0 sub_72D8F0 sub_749A00 sub_7D40C0 sub_7D5330 sub_7D59E0 sub_7D5AF0 sub_7D7E40 sub_7D8280 sub_7D87F0 sub_825100 sub_849D10 sub_84A390 sub_84A4C0 sub_84AD90 sub_851660 sub_8526C0 sub_860370 sub_918500 sub_9EDB40 sub_9EE270 sub_9FAF70 sub_9FD880 sub_B6CAD0 sub_B6D4E0 sub_B827E0 sub_B9C6C0 sub_B9C760 sub_B9CC60 sub_B9FB50 sub_BB1420 sub_BB2FC0 sub_BB38D0 sub_BB3BB0 sub_BB3CF0 sub_BBD710 sub_BBDAE0 sub_BD9480 sub_BDA140 sub_C0F9C0 sub_C13410 sub_C13960 sub_C13A60 sub_C13C60 sub_C18060 sub_C27790 sub_C27800 sub_C28020 sub_CB0460 sub_CB4BE0 sub_CB4D00 sub_CC6F60 sub_D2F740 sub_D2FB10 sub_D2FCC0 sub_D30170 KeyedMapLowerBound KeyedMapInsertNode KeyedMapInsertPositioned KeyedMapEmplace sub_D6FD80 sub_D6FDF0 sub_D73BC0 sub_D78D30 sub_D79B90 sub_D7A690 sub_D82A80 sub_D86F90 sub_D87CA0 sub_D9AFA0 sub_D9B560 sub_D9DA50 sub_DA5CB0 sub_DA80D0 sub_DA8370 sub_E312C0 sub_F32C20 sub_F32D20 CPackageDataBuildCollectionEntry CPackageDataInsertPair CPackageDataParsePackageXml CPackageDataWriteConfig XmlInternElementValue sub_1801350 sub_1801990 sub_7678E0 sub_76B780 sub_76DB90 sub_76E7B0 sub_76F000 sub_76F610 sub_EEBB10 sub_EED450 AudioEngineCreateChain AudioSystemShutdown CBasicRequestManagerDeletingDtor VirtualFileSystemRebuildNodeMap sub_148FE80 sub_1C6E044 FindDetailOptionValue FindIntOptionValue XmlCheckRootSection sub_410970 sub_410A20 sub_411490 sub_411500 sub_412180 sub_755CD0 sub_75C9D0 sub_75DC10 sub_75EE80 sub_776210 sub_776470 sub_7766D0 sub_776930 sub_776A90 sub_776BF0 sub_776DE0 GdbFileLookup GdbReaderLookup GdbStateEntryInsertWorker sub_50A160 sub_50A540 sub_50AD00 sub_50AEA0 sub_50C740 XmlReadBoolImpl sub_17E5370 sub_17E56C0 sub_17E6AD0 KoreBuiltinStringOp KoreBuiltinValueMetaSlotWrite KoreFinishMistInstance KoreLookupInternedString KoreMaterialUpdateVec4 ResourceContextMapReselect ResourceContextMeshSlot sub_1980490 sub_19C0400 sub_19C0660 sub_19D0FC0 sub_19D1070 sub_19D19C0 sub_19D1AC0 sub_19D1C00 sub_431FF0 sub_197F540 sub_19C0350 sub_5E3290 sub_5E4500 sub_5E4570 sub_5E45E0 sub_E61210 CNetLiveSystemCtor CNetLiveSystemDtor
