// Fable 3 — networking init module (InitNetworking, 0x6A7210).
//
// InitNetworking is the network-subsystem bootstrap that RunFrontEnd runs
// first (right after InitEngineTime): it builds the XLive settings and calls
// XLiveInitializeEx, installs XLivePreTranslateMessage as the worker's
// pre-translate hook, brings up the LIONHEAD networking stack
// (XNet / XOnline / Winsock), constructs the global CNetLiveSystem (once,
// with an atexit teardown) and runs its presence / notification init, then
// allocates + constructs the 80-byte CNetManager, publishes it as the
// current net-manager pair (dword_1DC2550 / dword_1DC2554), and starts it.
#ifndef F3_NETINIT_H
#define F3_NETINIT_H

#include <windows.h>

// int InitNetworking(void)   (0x6A7210 - 0x6A72EF)
//
// Returns the result of the CNetManager start call (CNetManagerStart); the
// sole caller (RunFrontEnd) discards it.
int InitNetworking(void);

// The current CNetManager (80 bytes) + its 12-byte SEH cleanup block pair.
// Set by InitNetworking (SetNetManager), torn down by CGameEngineCleanup
// (CNetManagerShutdown + SEH release + pair clear).
extern DWORD g_dword_1DC2550;   // 0x1DC2550: the current CNetManager
extern DWORD g_dword_1DC2554;   // 0x1DC2554: its SEH cleanup block

// void *GetNetManager(void)   (sub_6A66C0) -- the current CNetManager getter:
// returns g_dword_1DC2550 (0 when no net manager is installed).
void *GetNetManager(void);

// void NetDebugPrintf(const char *format, ...)   (sub_1_181DD70, 0x181DD80 -
// 0x181DDE0) -- the gated JDBUG debug printer, defined in netinit.cpp:
// when the byte_1DBD006 gate (0x1DBD006, .data, 0xFF-seeded) is non-zero,
// vsnprintf the format over a 2048-byte stack buffer and
// OutputDebugStringA it.  cdecl varargs.  Exported for the CLivePresence
// message senders in gamemain_gui.cpp (SendPacket / SendOrbJoinRequestMessage
// and the rest of the sub_1_B8Axxxx cluster log their JDBUG lines through it).
void NetDebugPrintf(const char *format, ...);

// void *CNetManagerGetUserManager(void *obj)   (0x6A6960, byte-identical)
// -- the CNetManager's +0x28 getter: returns the 60-byte CNetUserManager
// (the XLive 4-user sign-in-state object built by CNetManagerStart via
// LHAlloc(60) + sub_772E50; its methods are the sub_771xxx / sub_772xxx
// cluster). ~100 call sites, all `CNetUserManager = CNetManagerGetUserManager(
// GetNetManager())`.
void *CNetManagerGetUserManager(void *obj);

// void *CNetManagerGetVoiceManager(void *obj)   (0x6A69A0, byte-identical)
// -- the CNetManager's +0x30 getter: returns the 104-byte CNetVoiceManager
// (the XLive voice object built by CNetManagerStart via LHAlloc(104) +
// sub_7425C0; its methods are the sub_741xxx / sub_742xxx cluster, incl.
// the XNotify/XHV voice bring-up CNetVoiceManagerInit (sub_741E50), which
// RunFrontEnd calls on it). ~5 call sites, all `CNetManagerGetVoiceManager(
// GetNetManager())`.
void *CNetManagerGetVoiceManager(void *obj);

// ---------------------------------------------------------------------------
// int CNetVoiceManagerInit(void *obj)   (sub_741E50 - 0x741F1B, thiscall)
//
// The CNetVoiceManager (the 104-byte CNetManager +0x30 sub-object)'s voice
// bring-up:
//   1. XNotifyCreateListener(3, 0) -> this+0x60 (the voice-notification
//      listener handle).
//   2. Build a 28-byte XHV_CONFIG on the stack (a 4-byte header word + seven
//      config words; the two self-pointers reference the header word).
//   3. GetManager() -> manager vtable[8] (CManagerWin32_GetWindow), result
//      stored in a local and never used.
//   4. XHVCreateEngine(config, 0, this+0x08)  (create the Havoc voice engine
//      at this+0x08).
//   5. On success (>= 0): nm = GetNetManager();
//         state = CNetManagerGetSlot24(nm);   (the CNetManager +0x24 object)
//         CNetVoiceRouteInit(state, this+0x04);
//         CNetVoiceEnableUsers(this);
//         return CNetVoiceResetUsers(this);
//      Else return the XHVCreateEngine error code.
//
// [NOT byte-identical] C++ reimplementation (relative calls to the xlive
// imports and the callees). A null guard (obj == 0) is added: in this build
// the CNetVoiceManager is not constructed (CNetManagerStart is a partial stub
// that leaves +0x30 = 0), so the voice manager is absent and this returns
// immediately -- the same observable behavior as the no-op stub it replaces
// (in the real game the voice manager is always present and the body runs).
// ---------------------------------------------------------------------------
int  CNetVoiceManagerInit(void *obj);

// ---------------------------------------------------------------------------
// void *CNetManagerGetSlot24(void *obj)   (sub_6A6940 - 0x6A6944, thiscall)
//
// The CNetManager's +0x24 sub-object getter (the CNetConnectionManager whose
// voice route list CNetVoiceManagerInit's CNetVoiceRouteInit searches). Byte-identical naked
// thiscall: `mov eax, [ecx+24h]; retn`.
// ---------------------------------------------------------------------------
void *CNetManagerGetSlot24(void *obj);

// CNetManagerShutdown (0x6A70F0 - 0x6A720C) — the 80-byte CNetManager teardown:
// sub_6834D0(slot+0x10, 0) + LHFree(slot+0x38) up front (unconditional), then
// sub_6A84C0 + LHFree of slot+0x34, vtable[0](slot, 1) releases of
// +0x20/+0x1C/+0x18/+0x14/+0x0C/+0x48/+0x08/+0x04, sub_692830 + LHFree of
// slot+0x10, and vtable[0](slot, 1) releases of +0x2C/+0x24/+0x28 — every
// slot zeroed. thiscall, no stack args.
void CNetManagerShutdown(void *obj);

// CNetPacketCallbackDtor (0x1898510 - 0x1898553) -- the CNetPacketCallback
// (DNameNode base) dtor: the CBaseObject vtable store, the +4 node release
// through the heap (LHFree when the node's +4 field is 0), then the
// CBaseClass vtable store + node zero. Called from CNetManagerDtorBody (the
// +0x3C callback) and from CNetSaveGameDtor (0x627690, the +0x2C0 callback).
// thiscall; returns the node (discarded).
void *CNetPacketCallbackDtor(void *obj);

// The 32-byte per-user sign-in record held in the CNetUserManager's sign-in
// array (CNetUserManager +0x14 .. +0x18, 32-byte elements, one per local
// user). Offsets are the ones CNetUserManagerRefreshSignin (0x772190) reads
// and writes.
typedef struct F3NetUserSignin
{
    unsigned char signState2;   // +0x00: 1 when the sign-in state == 2
    unsigned char signState1;   // +0x01: 1 when the sign-in state == 1
    unsigned char signFlag;     // +0x02: 1 when (sign-in flags & 2)
    unsigned char pad3;         // +0x03
    unsigned int  savePath;     // +0x04: F3SharedBuffer* save-game path (cleared here)
    unsigned int  xuidHi;       // +0x08: effective XUID high (sign-in B, or A when B is 0)
    unsigned int  xuidLo;       // +0x0C: effective XUID low
    unsigned int  xuidA_hi;     // +0x10: XUID high from XUserGetSigninInfo(0, 2, ...)
    unsigned int  xuidA_lo;     // +0x14: XUID low  from XUserGetSigninInfo(0, 2, ...)
    unsigned int  xuidB_hi;     // +0x18: XUID high from XUserGetSigninInfo(0, 1, ...)
    unsigned int  xuidB_lo;     // +0x1C: XUID low  from XUserGetSigninInfo(0, 1, ...)
} F3NetUserSignin;   // 32 bytes

// void CNetUserManagerRefreshSignin(void *obj)   (0x772190 - 0x772421, thiscall)
//
// Re-reads the XLive sign-in state of local user 0 (XUserGetSigninInfo with
// WhichSignin 2 then 1) and refreshes the CNetUserManager's first (element
// 0) 32-byte sign-in record (F3NetUserSignin): the sign-in state / flag
// bytes, the effective + per-sign-in XUIDs, and a cleared save-game path.
// obj = the 60-byte CNetUserManager (CNetManagerGetUserManager). Called by
// RunFrontEnd (0x61D1B3, right after local sign-in), the XNotify pump
// (0x7724BA, on a sign-in event) and the listener setup (0x772EFA).
void CNetUserManagerRefreshSignin(void *obj);

// DWORD *CNetLuaEventManagerListReset(void *obj)   (sub_6AA2C0, thiscall)
// -- the CNetManager's +0x1C sub-object (the 52-byte CNetLuaEventManager,
// built by CNetManagerStart) event-list reset: dispose the registered net-
// event nodes (NetLuaEventNodeDtor, sub_6AB810) and restore the 48-byte
// head node at +0x20 to the empty self-linked state ({head, head, head},
// count at +0x24 := 0). Returns the head node (discarded by both callers:
// ReinitEngineLua 0x61A4AA and CGameEngineCleanup 0x61AEFC).
DWORD *CNetLuaEventManagerListReset(void *obj);

// 0x770960 - seed the global net-state factory map (0x1DC4AA4) with the four
// net matchmaking state factories (id 2..5). Called by RunFrontEnd after
// CreateHeapManager; a later net-state transition looks a state id up in
// this map and calls the factory. See the implementation in netinit.cpp.
void RegisterNetStateFactoryRegs(void);

// void EnsureCNetLiveSystemInstalled(void)  (the one-time lazy CNetLiveSystem
// ctor + atexit teardown -- the "install once" block shared by InitNetworking
// (0x6A7210) and the multi-player pause-send handler
// (NetOtherPlayerUIPause, 0x684710).  When the 0x1DBE280 one-time flag is
// clear, it sets bit 0, constructs the global CNetLiveSystem (CNetLiveSystemCtor,
// 0xB76DF0) and registers the atexit teardown (CNetLiveSystemAtExit ->
// CNetLiveSystemDtor, 0xB76AD0).
void EnsureCNetLiveSystemInstalled(void);

// 0x1DBDDA8 - the global CNetLiveSystem (spans 0x1DBDDA8..0x1DBE280; the
// ctor / dtor touch up through +0x4D7).  Exposed read-only-ish (the pause
// handler fills a shared text slot from the +0x2D1 text / the +0x3A0 flag).
extern BYTE g_CNetLiveSystem[0x4D8];

#endif  // F3_NETINIT_H
