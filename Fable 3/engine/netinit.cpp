// Fable 3 — networking init module implementation (InitNetworking, 0x6A7210,
// plus the CNetManager / CNetLiveSystem globals, the LIONHEAD::StartupNetworking
// network bring-up, and its unimplemented engine callees).

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS   // original used memset / the CRT directly
#endif

#include "netinit.h"
#include "common/common.h"        // LHAlloc / LHFree
#include "worker.h"               // CWorkerWin32 / GetWorker / SetPreTranslate
#include "object_registry.h"      // F3SehBlock
#include "manager.h"              // GetManager (the CNetVoiceManagerInit manager dispatch)
#include "xlive.h"                // the xlive.dll (XLiveAPI) import declarations
#include "save/save.h"            // SetSaveGamePath (the shared-slot string setter)

#include <windows.h>
#include <process.h>              // atexit
#include <string.h>
#include <stdio.h>                // _vsnprintf_s (NetDebugPrintf)
#include <stdarg.h>               // va_list (NetDebugPrintf)
#include <stdexcept>              // std::out_of_range (the map-erase guard throw)

// Cross-module helpers (defined in engine/gamemain_gui.cpp; the local
// extern-declaration idiom gamemain_banks.cpp uses for F3InvalidParam).
void F3InvalidParam(void);                    // the __invalid_parameter_noinfo no-op
void CGuiSelfRefBlockRelease(DWORD *slot);    // the +0x14/+0x18 self-ref container release
int *NetSaveMapTreeRangeErase(int *map, int *out, int a3, int a4, int a5, int a6);

// ============================================================
//  Globals referenced by InitNetworking (kept at their original IDs)
// ============================================================
// LIONHEAD::StartupNetworking start count (bumped on success / re-calls).
static DWORD g_dword_1E2D8C0 = 0;   // 0x1E2D8C0
// CNetLiveSystem "constructed once" flag (bit 0 = done).
static DWORD g_dword_1DBE280 = 0;   // 0x1DBE280
// The enable flag handed to LIONHEAD::StartupNetworking (0 = disabled).
static BYTE  g_byte_1C86C17 = 0;    // 0x1C86C17
// The current CNetManager + its SEH cleanup block (the manager pair).
// Non-static (declared extern in netinit.h): CGameEngineCleanup tears the
// pair down at the end of the game thread.
DWORD g_dword_1DC2550 = 0;   // 0x1DC2550
DWORD g_dword_1DC2554 = 0;   // 0x1DC2554

// 0x1DBDDA8 - the global CNetLiveSystem (spans 0x1DBDDA8..0x1DBE280; the
// ctor / dtor touch up through +0x4D7). CNetLiveSystemCtor / CNetLiveSystemDtor
// below build / dispose it in place (the vtable store stays a placeholder --
// the original's CNetLiveSystem::`vftable' at 0x1B1827C is not built here).
BYTE g_CNetLiveSystem[0x4D8] = { 0 };   // 0x1DBDDA8 (extern in netinit.h)

// Placeholder vtables for the objects the ctors construct.
static void *g_CNetLiveSystemVtable[8]       = { 0 };
static void *g_NToolsCBaseObjectVtable[1]    = { 0 };   // NTools::CBaseObject::`vftable' (0x01BF901C)
static void *g_NToolsCBaseClassVtable[1]     = { 0 };   // NTools::CBaseClass::`vftable' (0x01AF6E74)
static void *g_CNetPacketCallbackVtable[8]   = { 0 };

// Forward declarations so the vtable (below) can reference the deleting
// dtor (defined further down).
static void *CNetManagerDtorBody(void *obj);
static void *CNetManagerDtor(void *obj, int freeIt);

// CNetManager vftable: slot 0 = the deleting dtor (sub_6A8600); the rest are
// zero (nothing implemented yet dispatches through them).
static void *g_CNetManagerVtable[8] = { CNetManagerDtor, 0, 0, 0, 0, 0, 0, 0 };
static void *GetCNetManagerVtable(void) { return g_CNetManagerVtable; }

// ============================================================
//  xlive.dll imports
//
//  XLiveInitializeEx / XNetStartup / XOnlineStartup / XPresenceInitialize /
//  XNotifyCreateListener / XLivePreTranslateMessage are the real
//  link-time imports from the bundled xlive.dll (XLiveAPI) -- see
//  engine/xlive.{h,def}: the build links an import library generated from
//  xlive.def (lib /def -> xlive.lib). XLivePreTranslateMessage
//  is installed as the worker's pre-translate hook by InitNetworking;
//  returning FALSE means "not handled" so the worker still translates /
//  dispatches the message.
// ============================================================

// ============================================================
//  LIONHEAD::StartupNetworking  (0x181F4A0 - 0x181F569)
//  [NOT byte-identical] refs the XNetStartup / XOnlineStartup / WSAStartup /
//  WSACleanup IAT slots and the high-VA g_dword_1E2D8C0.
//
//  void LIONHEAD_StartupNetworking(int enable)
//
//  Brings the networking stack up once (later calls only bump the start
//  count): XNetStartup(&cfg) + XOnlineStartup() with the static XNETCONFIG
//  {0D 02 00 00 20 20 FF FF} (byte 1 = 0A when disabled), then
//  WSAStartup(MAKEWORD(2,2)) with a wVersion == 2.2 check (WSACleanup on
//  mismatch). The original passes the config to XNetStartup only and calls
//  XOnlineStartup with no arguments (0x181F506-0x181F50b).
// ============================================================
static void LIONHEAD_StartupNetworking(int enable)
{
    if (g_dword_1E2D8C0 != 0)
    {
        g_dword_1E2D8C0++;
        return;
    }
    BYTE cfg[8] = { 0x0D, 0x02, 0x00, 0x00, 0x20, 0x20, 0xFF, 0xFF };
    if (enable == 0)
        cfg[1] = 0x0A;
    XNetStartup(cfg);
    XOnlineStartup();   // zero-arg call, matching the original (0x181F50b)
    WSADATA wsadata;
    if (WSAStartup(MAKEWORD(2, 2), &wsadata) != 0)
        return;
    if (wsadata.wVersion != MAKEWORD(2, 2))
    {
        WSACleanup();
        return;
    }
    g_dword_1E2D8C0++;
}

// ============================================================
//  CNetLiveSystem support cluster -- the CNetLiveSystemCtor /
//  CNetLiveSystemDtor closures (the NetSessionManager.cpp net-session
//  object at 0x1DBDDA8)
// ============================================================

// byte_4_1DBD006  (0x1DBD006, .data) -- the NetDebugPrintf output gate
// (initialized to 0xFF).
static BYTE g_byte_1DBD006 = 0xFF;   // 0x1DBD006

// dword_4_1CE5638 / dword_4_1CE5634  (0x1CE5638 / 0x1CE5634, .rdata) -- the
// two timer-block seed constants CNetLiveSystemCtor feeds to the
// TimerBlockBuild steps (+0x44C / +0x450).
static DWORD g_dword_1CE5638 = 0xF12B7A16;
static DWORD g_dword_1CE5634 = 0x234FF628;

//  NetDebugPrintf  (sub_1_181DD70, 0x181DD80 - 0x181DDE0, 96 bytes) --
//  the gated JDBUG debug printer: when byte_1DBD006 is non-zero, vsnprintf
//  the format over the 2048-byte stack buffer and OutputDebugStringA it.
//  cdecl varargs.  The CNetLiveSystemDtor session-delete tail logs through
//  it ("...NetSessionManager.cpp(95): JDBUG: XSessionDelete(%x)\n").
//  Exported via netinit.h for the CLivePresence message senders in
//  gamemain_gui.cpp (LivePresenceSendPacket / SendOrbJoinRequestMessage).
//  [NOT byte-identical] placement-dependent (the __security_cookie prologue
//  + the __vsnprintf_s / OutputDebugStringA IAT slots + the high-VA global).
void __cdecl NetDebugPrintf(const char *format, ...)
{
    CHAR out[2048];
    va_list va;
    va_start(va, format);
    if (g_byte_1DBD006 != 0)
    {
        _vsnprintf_s(out, sizeof(out), 0xFFFFFFFFu, format, va);
        va_end(va);
        OutputDebugStringA(out);
    }
    else
        va_end(va);
}

// ---- the three CNetLiveSystem red-black map clusters ----
//
//  Every cluster shares the same node shape (+0x00 left, +0x04 parent,
//  +0x08 right, +colorOff the colour byte, +leafOff the leaf flag) and the
//  same map shape (+0x00 the owner backpointer block, +0x18 the head
//  sentinel, +0x1C the node count); only the two flag offsets differ:
//
//    cluster 59: colour 0x58 / leaf 0x59 -- 96-byte RICH nodes (the +0x30
//                wide shared slot, the +0x38 child-map owner, the +0x50
//                child-map head); the object's +0x478 map.  Built by
//                Map59Init (sub_1_B7B510).
//    cluster 19: colour 0x18 / leaf 0x19 -- plain nodes; the rich nodes'
//                +0x38 child maps.
//    cluster 1D: colour 0x1C / leaf 0x1D -- plain nodes; the object's +0x458
//                map.  Built by Map1DInit (sub_1_89C230).
//
//  Each cluster's five functions (leftmost / rightmost / rotate-left /
//  rotate-right / iter-next / subtree-free / node-erase / range-erase) are
//  byte-shape identical across clusters modulo the flag offsets, so they are
//  implemented once below with the offsets as parameters; the IDA database
//  keeps the per-cluster names (NetMap*59 / NetMap*19 / NetMap*1D).

#define NETMAP_COLOR59 0x58
#define NETMAP_LEAF59  0x59
#define NETMAP_COLOR19 0x18
#define NETMAP_LEAF19  0x19
#define NETMAP_COLOR1D 0x1C
#define NETMAP_LEAF1D  0x1D

// The flag-byte accessor: the cluster functions carry the nodes as int*
// (the {left, parent, right} words) while the colour / leaf flags are BYTE
// offsets, so every flag read / write casts through char*.
#define MT_FLAG(p, off)   (*(unsigned char *)((char *)(p) + (off)))

//  the shared out-of-range throw the node-erase guard reuses -- the original
//  builds the "invalid map/set<T> iterator" record over the CRT
//  source-string machinery (F3AStringAssign + the dword_4_1DDCF88 report
//  hook + the vftable dtor + std::_Throw); the leaf-node erase it guards
//  never fires in this build, so a plain std::out_of_range throw is
//  functionally equivalent (the OwnerKeyEraseThrow pattern in
//  gamemain_gui.cpp).
static __declspec(noreturn) void NetMapEraseThrow(void)
{
    throw std::out_of_range("invalid map/set<T> iterator");
}

//  NetMapLeftmost  (sub_1_B77790 0xB777A0 / sub_1_B779C0 0xB779D0 /
//  sub_1_8867E0 0x8867F0) -- cdecl: the leftmost (minimum) node of the
//  subtree rooted at a1.  [NOT byte-identical] placement-dependent.
static int *NetMapLeftmost(int *a1, int leafOff)
{
    int *result = a1;
    int *v2 = (int *)*a1;
    if (MT_FLAG(*a1, leafOff) == 0)
    {
        do
        {
            result = v2;
            v2 = (int *)*v2;
        } while (MT_FLAG(v2, leafOff) == 0);
    }
    return result;
}

//  NetMapRightmost  (sub_1_B77770 0xB77780 / sub_1_B779A0 0xB779B0 /
//  sub_1_8867C0 0x8867D0) -- cdecl: the rightmost (maximum) node.  [NOT
//  byte-identical] placement-dependent.
static int NetMapRightmost(int a1, int leafOff)
{
    int result = a1;
    for (int i = *(int *)(a1 + 8); MT_FLAG(i, leafOff) == 0; i = *(int *)(i + 8))
        result = i;
    return result;
}

//  NetMapRotateLeft  (sub_1_B78A20 0xB78A30 / sub_1_B78AE0 0xB78AF0 /
//  sub_1_88D5D0 0x88D5E0) -- thiscall + `retn 4` (the map, the node): the
//  red-black rotate-left.  [NOT byte-identical] placement-dependent.
static int *NetMapRotateLeft(int *map, int *x, int leafOff)
{
    int *y = (int *)x[2];                  // y = x->right
    x[2] = (int)*y;                        // x->right = y->left
    if (MT_FLAG(*y, leafOff) == 0)
        *(int *)(*y + 4) = (int)x;         // y->left->parent = x
    y[1] = x[1];                           // y->parent = x->parent
    int *head = (int *)map[6];
    if (x == (int *)head[1])               // x was the root
    {
        head[1] = (int)y;
        *y = (int)x;
        x[1] = (int)y;
    }
    else
    {
        int *p = (int *)x[1];
        if (x == (int *)p[0]) p[0] = (int)y;
        else p[2] = (int)y;
        *y = (int)x;
        x[1] = (int)y;
    }
    return y;
}

//  NetMapRotateRight  (sub_1_B777D0 0xB777E0 / sub_1_B77A00 0xB77A10 /
//  sub_1_885ED0 0x885EE0) -- thiscall + `retn 4`: the mirror rotate-right.
//  [NOT byte-identical] placement-dependent.
static int *NetMapRotateRight(int *map, int *x, int leafOff)
{
    int *y = (int *)*x;                    // y = x->left
    x[0] = (int)y[2];                      // x->left = y->right
    if (MT_FLAG(y[2], leafOff) == 0)
        *(int *)(y[2] + 4) = (int)x;       // y->right->parent = x
    y[1] = x[1];                           // y->parent = x->parent
    int *head = (int *)map[6];
    if (x == (int *)head[1])               // x was the root
    {
        head[1] = (int)y;
        y[2] = (int)x;
        x[1] = (int)y;
    }
    else
    {
        int *p = (int *)x[1];
        if (x == (int *)p[2]) p[2] = (int)y;
        else p[0] = (int)y;
        y[2] = (int)x;
        x[1] = (int)y;
    }
    return y;
}

//  NetMapIterNext  (sub_1_B77C60 0xB77C70 / sub_1_B77CF0 0xB77D00 /
//  sub_1_88DBE0 0x88DBF0) -- thiscall over the {owner, node} iterator
//  pair: the in-order successor, pair[1] rewritten in place.  The owner word
//  must be live and the node internal (the F3InvalidParam no-ops).
//  [NOT byte-identical] placement-dependent.
static void NetMapIterNext(int *pair, int leafOff)
{
    if (pair[0] == 0)
        F3InvalidParam();
    int *node = (int *)pair[1];
    if (MT_FLAG(node, leafOff) != 0)     // leaf
    {
        F3InvalidParam();
        return;
    }
    int *right = (int *)node[2];
    if (MT_FLAG(right, leafOff) != 0)    // right is a leaf: climb
    {
        int *i = (int *)node[1];
        while (MT_FLAG(i, leafOff) == 0)
        {
            if (pair[1] != i[2])
                break;
            pair[1] = (int)i;
            i = (int *)i[1];
        }
        pair[1] = (int)i;
    }
    else
    {
        int *v3 = right;
        int *j = (int *)*right;
        while (MT_FLAG(j, leafOff) == 0)
        {
            v3 = j;
            j = (int *)*j;
        }
        pair[1] = (int)v3;
    }
}

//  NetMapSubtreeFree  (sub_1_B79010 0xB79020 / sub_1_892BB0 0x892BC0) --
//  stdcall @4 + thiscall (the map in ECX, carried through the recursion but
//  never read): frees every internal node of the subtree (the right subtree
//  first, then the node itself, then the left -- the leaf sentinels stay)
//  through the direct LHFree call.  Clusters 19 / 1D.  [NOT byte-identical]
//  placement-dependent.
static void NetMapSubtreeFree(int *node, int leafOff)
{
    while (MT_FLAG(node, leafOff) == 0)
    {
        NetMapSubtreeFree((int *)node[2], leafOff);   // the right subtree
        int *next = (int *)*node;                     // the left
        LHFree((void *)node);
        node = next;
    }
}

static int *NetMapEraseRange(int *map, int *out, int a3, int a4, int a5, int a6,
                             int colorOff, int leafOff);   // defined below

//  NetMap59NodeTeardown  -- the rich node's member teardown shared by
//  NetMap59SubtreeFree and the NetMapNodeErase 59 tail: clear the +0x38
//  child map (the 19-flag cluster) over its whole range, free the child
//  head / owner blocks, drop the +0x30 wide shared slot.  The node itself is
//  freed by the callers.
static void NetMap59NodeTeardown(int *node)
{
    int *childMap = (int *)((char *)node + 0x38);
    int *childHead = (int *)node[0x14];               // +0x50
    int out[2];
    NetMapEraseRange(childMap, out, (int)childMap[0], (int)*childHead,
                     (int)childMap[0], (int)childHead,
                     NETMAP_COLOR19, NETMAP_LEAF19);
    LHFree((void *)childHead);                        // the child head
    childMap[6] = 0;                                  // +0x50
    childMap[7] = 0;                                  // +0x54
    LHFree((void *)childMap[0]);                      // the child owner
    ReleaseSharedSlotWide((F3SharedBuffer **)((char *)node + 0x30));
}

//  NetMap59SubtreeFree  (sub_1_B7DAF0 0xB7DB00) -- the rich cluster's
//  free-all: like NetMapSubtreeFree(59) but every internal node also runs
//  NetMap59NodeTeardown (the child-map clear + the wide-slot drop) before
//  its LHFree.  stdcall @4 + thiscall (the map in ECX, carried but unused).
//  [NOT byte-identical] placement-dependent.
static void NetMap59SubtreeFree(int *node)
{
    while (MT_FLAG(node, NETMAP_LEAF59) == 0)
    {
        NetMap59SubtreeFree((int *)node[2]);          // the right subtree
        int *next = (int *)*node;                     // the left
        NetMap59NodeTeardown(node);
        LHFree((void *)node);
        node = next;
    }
}

//  NetMapNodeErase  (sub_1_B7DC70 0xB7DC80 / sub_1_B7B980 0xB7B990 /
//  sub_1_89F790 0x89F7A0) -- thiscall + `retn 0Ch` (the map, the out pair,
//  the owner word, the node): the red-black node erase.  The node must be
//  internal (the NetMapEraseThrow guard); the local {owner, node} iterator
//  is advanced to the successor.  The splice: with a leaf child the other
//  child takes the node's place (the two-internal-children case splices the
//  right child); the head's root / leftmost / rightmost links are re-pointed
//  (the leftmost / rightmost fixups falling back to the parent when the
//  replacement is a leaf).  Then -- when the erased node is colour 1 -- the
//  delete-rebalance loop; every exit latches the fix node to colour 1.
//  The 59-cluster instantiation (colourOff 0x58) additionally runs
//  NetMap59NodeTeardown before the node free.  Finally the node is freed
//  through the direct LHFree call, the +0x1C count drops (unsigned guard)
//  and the out pair becomes {map[+0x00], the successor}.
//  [NOT byte-identical] placement-dependent.
static int *NetMapNodeErase(int *map, int *out, int owner, int node_,
                            int colorOff, int leafOff)
{
    int *node = (int *)node_;
    if (MT_FLAG(node, leafOff) != 0)
        NetMapEraseThrow();

    //  the local {owner, node} iterator advance -- the successor lands in pair[1]
    int pair[2];
    pair[0] = owner;
    pair[1] = (int)node;
    NetMapIterNext(pair, leafOff);
    int succ = pair[1];

    //  the splice: the replacement child + the parent/head re-links.
    int *left = (int *)*node;
    int *right = (int *)node[2];
    int *repl;
    if (MT_FLAG(left, leafOff) != 0)
        repl = right;                           // left is a leaf
    else if (MT_FLAG(right, leafOff) != 0)
        repl = left;                            // right is a leaf
    else
        repl = right;                           // both internal: the right child
    int *par = (int *)node[1];
    if (MT_FLAG(repl, leafOff) == 0)
        repl[1] = (int)par;                     // repl->parent = node->parent
    int *head = (int *)map[6];
    if (head[1] == (int)node) head[1] = (int)repl;      // node was the root
    else if (par[0] == (int)node) par[0] = (int)repl;   // node was a left child
    else par[2] = (int)repl;                           // node was a right child
    if (head[0] == (int)node)                      // node was the leftmost
        head[0] = (MT_FLAG(repl, leafOff) != 0) ? (int)par
                        : (int)NetMapLeftmost(repl, leafOff);
    if (head[8] == (int)node)                      // node was the rightmost
        head[8] = (MT_FLAG(repl, leafOff) != 0) ? (int)par
                        : (int)NetMapRightmost((int)repl, leafOff);

    //  the delete rebalance (the colour-1 fix loop; fix = repl, par2 climbs).
    if (MT_FLAG(node, colorOff) == 1)
    {
        int *fix = repl;
        int *par2 = par;
        for (;;)
        {
            if (fix == (int *)((int *)map[6])[1])     // the loop condition
                break;
            if (MT_FLAG(fix, colorOff) != 1)
                break;
            int *ea = (int *)par2[0];
            if (fix == ea)
            {
                //  A: fix is par2's left child -- ea = the uncle (par2's right).
                ea = (int *)par2[2];
                if (MT_FLAG(ea, colorOff) == 0)
                {
                    MT_FLAG(ea, colorOff) = 1;
                    MT_FLAG(par2, colorOff) = 0;
                    NetMapRotateLeft(map, par2, leafOff);
                    ea = (int *)par2[2];              // reload
                }
                if (MT_FLAG(ea, leafOff) != 0)
                {
                    fix = par2; par2 = (int *)par2[1];   // LABEL_56 + the climb
                    continue;
                }
                if (MT_FLAG(ea[0], colorOff) != 1 ||
                    MT_FLAG(ea[2], colorOff) != 1)
                {
                    if (MT_FLAG(ea[2], colorOff) == 1)
                    {
                        MT_FLAG(ea[0], colorOff) = 1;
                        MT_FLAG(ea, colorOff) = 0;
                        NetMapRotateRight(map, ea, leafOff);
                        ea = (int *)par2[2];          // reload
                    }
                    MT_FLAG(ea, colorOff) = MT_FLAG(par2, colorOff);
                    MT_FLAG(par2, colorOff) = 1;
                    MT_FLAG(ea[2], colorOff) = 1;
                    NetMapRotateLeft(map, par2, leafOff);
                    break;
                }
            }
            else
            {
                //  B: fix is par2's right child -- ea = the sibling.
                if (MT_FLAG(ea, colorOff) == 0)
                {
                    MT_FLAG(ea, colorOff) = 1;
                    MT_FLAG(par2, colorOff) = 0;
                    NetMapRotateRight(map, par2, leafOff);
                    ea = (int *)par2[0];              // reload
                }
                if (MT_FLAG(ea, leafOff) != 0)
                {
                    fix = par2; par2 = (int *)par2[1];
                    continue;
                }
                if (MT_FLAG(ea[2], colorOff) != 1 ||
                    MT_FLAG(ea[0], colorOff) != 1)
                {
                    if (MT_FLAG(ea[0], colorOff) == 1)
                    {
                        MT_FLAG(ea[2], colorOff) = 1;
                        MT_FLAG(ea, colorOff) = 0;
                        NetMapRotateLeft(map, ea, leafOff);
                        ea = (int *)par2[0];          // reload
                    }
                    MT_FLAG(ea, colorOff) = MT_FLAG(par2, colorOff);
                    MT_FLAG(par2, colorOff) = 1;
                    MT_FLAG(ea[0], colorOff) = 1;
                    NetMapRotateRight(map, par2, leafOff);
                    break;
                }
            }
            MT_FLAG(ea, colorOff) = 0;
            fix = par2; par2 = (int *)par2[1];        // LABEL_56 + the climb
        }
        MT_FLAG(fix, colorOff) = 1;
    }

    //  the 59-cluster member teardown + the node free + the count drop.
    if (colorOff == NETMAP_COLOR59)
        NetMap59NodeTeardown(node);
    LHFree((void *)node);
    unsigned int cnt = (unsigned int)map[7];
    if (cnt != 0)
        map[7] = (int)(cnt - 1);
    out[1] = succ;
    out[0] = map[0];
    return out;
}

//  NetMapEraseRange  (sub_1_B7E010 0xB7E020 / sub_1_B7C6B0 0xB7C6C0 /
//  sub_1_8A2DF0 0x8A2E00) -- thiscall + `retn 14h` (the map, the out pair,
//  the owner word, the first node, the owner word, the end node): the range
//  erase.  With the first node the head's leftmost link and the end node the
//  head itself, the whole tree is cleared (the cluster free-all over the
//  root + the head self-links + the count reset, the out pair
//  {0 -> owner, *head}); otherwise the {owner, node} iterator is advanced
//  and each old node erased until the end node is reached; the out pair
//  becomes {map[+0x00], the final node}.  The two owner-word asserts are the
//  original's __invalid_parameter_noinfo no-ops.  [NOT byte-identical]
//  placement-dependent.
static int *NetMapEraseRange(int *map, int *out, int a3, int a4, int a5, int a6,
                             int colorOff, int leafOff)
{
    int *head = (int *)map[6];
    int first = *(int *)(*head);                    // the leftmost node
    int owner = map[0];
    if (a3 == 0 || a3 != owner)
        F3InvalidParam();
    if (a4 == first)
    {
        if (a5 == 0 || a5 != owner)
            F3InvalidParam();
        if (a6 == (int)head)
        {
            if (colorOff == NETMAP_COLOR59)
                NetMap59SubtreeFree((int *)head[1]);
            else
                NetMapSubtreeFree((int *)head[1], leafOff);
            head[1] = (int)head;
            map[7] = 0;
            *head = (int)head;
            head[2] = (int)head;
            out[0] = 0;
            out[1] = *head;
            out[0] = owner;
            return out;
        }
    }
    for (;;)                                        // the [a4, a6) node erase
    {
        if (a3 == 0 || a3 != a5)
            F3InvalidParam();
        int oldNode = a4;
        if (a4 == a6)
            break;
        int pair[2];
        pair[0] = a3;
        pair[1] = a4;
        NetMapIterNext(pair, leafOff);
        a3 = pair[0];
        a4 = pair[1];
        int scratch[2];                             // the original's dead out buffer
        NetMapNodeErase(map, scratch, a3, oldNode, colorOff, leafOff);
    }
    out[0] = owner;
    out[1] = a4;
    return out;
}

//  RefListRelease  (sub_1_B7B720 0xB7B730; the byte-identical twin
//  sub_1_B7AAE0 0xB7AAF0 -- the CNetLiveSystemDtor runs both on the +0x454
//  ref block and the +0x3C0 block) -- thiscall (the block in ECX, no stack
//  args): release the block's +0x14 self-referencing list container.  The
//  header is rebuilt empty (header[0] = header[1] = header) and the +0x18
//  count zeroed, but -- unlike CGuiSelfRefBlockRelease -- the header itself
//  is NOT freed (the callers free block[+0x14] themselves).  Each element
//  node carries a +0xC ref block: when non-null its count is
//  InterlockedDecrement'ed and, at zero, dispatched through the block's
//  {fn @+4, arg @+8} pair (cdecl with the arg also in ECX) and freed; the
//  node's +0x08 / +0x0C words are then zeroed and the node LHFree'd, walking
//  the saved +0x00 chain until it comes back round to the header.  The
//  return is the EAX leftover (never read).  [NOT byte-identical]
//  placement-dependent.
static void RefListRelease(void *block)
{
    DWORD *dw = (DWORD *)block;
    DWORD *header = (DWORD *)dw[5];                 // +0x14 container header
    DWORD *first = (DWORD *)header[0];
    header[0] = (DWORD)header;                      // rebuild as empty
    header[1] = (DWORD)header;
    dw[6] = 0;                                      // +0x18 count = 0
    if (first != header)
    {
        do
        {
            DWORD *next = (DWORD *)first[0];
            DWORD *ref = (DWORD *)first[3];         // +0xC the ref block
            if (ref != 0 && InterlockedDecrement((volatile LONG *)ref) == 0)
            {
                ((void (__cdecl *)(void *))ref[1])((void *)ref[2]);
                LHFree((void *)ref);
            }
            first[2] = 0;
            first[3] = 0;
            LHFree((void *)first);
            first = next;
        } while (first != (DWORD *)dw[5]);
    }
}

//  NetLiveWideArrayRelease  (sub_1_B7B030 0xB7B040) -- thiscall (the array
//  object in ECX, no stack args): the +0x3DC wide shared-slot array drop.
//  While the +0xC begin pointer is non-null: release each element's +0x30
//  slot (ReleaseSharedSlotWide, 0x38-byte stride) over [begin, +0x10 end),
//  free the block (LHFree) and zero the {begin, end, cap} triple.  [NOT
//  byte-identical] placement-dependent (the relative E8 calls).
static void NetLiveWideArrayRelease(void *obj)
{
    DWORD *dw = (DWORD *)obj;
    DWORD *begin = (DWORD *)dw[3];                  // +0xC
    if (begin != 0)
    {
        DWORD *end = (DWORD *)dw[4];                // +0x10
        while (begin != end)
        {
            ReleaseSharedSlotWide((F3SharedBuffer **)(begin + 12));   // +0x30
            begin += 14;                            // +0x38 = 56 bytes
        }
        LHFree((void *)dw[3]);
    }
    dw[3] = 0;
    dw[4] = 0;
    dw[5] = 0;
}

//  NetLiveCacheEraseAll  (sub_1_B7D5A0 0xB7D5B0) -- thiscall (the CNetLiveSystem
//  in ECX, no stack args): the +0x120 cache teardown.  Four
//  NetSaveMapTreeRangeErase whole-range clears (the shared 0x624730 range
//  erase over the four CacheBlockBuild slots at +0x220 / +0x240 / +0x260 /
//  +0x280 -- each {owner block @+0x00, cache node @+0x18}), then each
//  slot's node + owner block are LHFree'd and the {node, count} pair
//  zeroed.  Returns the EAX leftover (the CNetLiveSystemDtor carries it).
//  [NOT byte-identical] placement-dependent.
static int NetLiveCacheEraseAll(void *obj)
{
    int *v1 = (int *)obj + 0x180 / 4;               // the slot past the last one
    int result = 0;
    for (int i = 3; i >= 0; --i)
    {
        int *cacheNode = (int *)v1[-2];             // [esi-8]  the +0x18 node word
        int *ownerBlk = (int *)v1[-8];              // [esi-0x20] the +0x00 owner word
        int firstNode = *cacheNode;
        v1 -= 8;                                    // the slot base
        int out[2];
        NetSaveMapTreeRangeErase(v1, out, (int)ownerBlk, firstNode,
                                 (int)ownerBlk, (int)cacheNode);
        LHFree((void *)v1[6]);                      // free the cache node
        v1[6] = 0;
        LHFree((void *)v1[0]);                      // free the owner block
        v1[7] = 0;
    }
    return result;
}

//  SessionBlockInit  (sub_1_C29FD0 0xC29FE0) -- thiscall + `retn 8` (the
//  XSession block in ECX, two unused stack args): initialize the object's
//  +0x18 session block -- the field zeroing, the +0xD0 byte flag, the -1
//  session handle, the +0x90 word 46, the +0xB8 / +0xBC flags, the +0xC
//  60-byte memset and the +0x88 qword clear.  [NOT byte-identical]
//  placement-dependent.
static void SessionBlockInit(char *obj)
{
    DWORD *dw = (DWORD *)obj;
    obj[0xD1] = 0;
    dw[51] = 0;                                     // +0xCC
    dw[38] = 0;                                     // +0x98
    dw[1] = 0;                                      // +0x04
    dw[2] = 0;                                      // +0x08
    dw[37] = 0;                                     // +0x94
    dw[50] = 0;                                     // +0xC8
    obj[0xD0] = 1;
    dw[0] = (DWORD)-1;                              // +0x00 the session handle
    dw[36] = 46;                                    // +0x90
    dw[46] = 1;                                     // +0xB8
    dw[47] = 1;                                     // +0xBC
    memset(obj + 12, 0, 0x3C);                      // +0x0C .. +0x47
    dw[34] = 0;                                     // +0x88 (the qword clear)
    dw[35] = 0;
}

//  CacheBlockBuild  (sub_1_B7D510 0xB7D520) -- thiscall (the CNetLiveSystem
//  in ECX): build the +0x120 cache -- zero the 0x100-byte block, then four
//  cache slots (32 bytes each at +0x220 / +0x240 / +0x260 / +0x280): each
//  gets a 4-byte owner backpointer block (owner[0] = the slot) and a
//  32-byte cache node (the +0x18 word) self-linked at [0] / [+4] / [+8]
//  with the +0x18 / +0x19 flag bytes set and the slot +0x1C word cleared.
//  [NOT byte-identical] placement-dependent.
static void CacheBlockBuild(char *obj)
{
    memset(obj, 0, 0x100);
    char *v2 = obj + 0x100;
    for (int i = 3; i >= 0; --i)
    {
        void *p = LHAlloc(4);
        if (p != 0)
            *(void **)p = (void *)v2;
        else
            p = 0;
        *(void **)v2 = p;
        char *node = (char *)LHAlloc(32);
        if (node != 0)
            *(DWORD *)node = 0;
        *(DWORD *)(node + 4) = 0;                   // the original's dead (v5 != -4) check
        *(DWORD *)(node + 8) = 0;                   // the original's dead (v5 != -8) check
        *(unsigned char *)(node + 24) = 1;
        *(int *)(v2 + 24) = (int)node;              // the +0x18 node word
        *(unsigned char *)(node + 25) = 1;
        *(int *)(node + 4) = (int)node;             // the self-links
        *(int *)node = (int)node;
        *(int *)(node + 8) = (int)node;
        *(int *)(v2 + 28) = 0;                      // the +0x1C count word
        v2 += 32;
    }
}

//  Map1DInit  (sub_1_89C230 0x89C240) -- thiscall + `retn 8` (the map in
//  ECX, two unused stack args): construct the 1D-flag map -- the +0x00
//  owner backpointer block (LHAlloc(4), owner[0] = the map) and the +0x18
//  head sentinel (LHAlloc(28): the [0] / [+4] / [+8] words cleared, the
//  +0x18 byte 1 / +0x19 byte 1, then self-linked at [0] / [+4] / [+8]) and
//  the +0x1C count clear.  [NOT byte-identical] placement-dependent.
static void Map1DInit(char *map)
{
    DWORD *dw = (DWORD *)map;
    void *p = LHAlloc(4);
    if (p != 0)
        *(void **)p = (void *)map;
    else
        p = 0;
    dw[0] = (DWORD)p;
    char *head = (char *)LHAlloc(28);
    if (head != 0)
    {
        *(DWORD *)head = 0;
        *(DWORD *)(head + 4) = 0;
        *(DWORD *)(head + 8) = 0;
    }
    *(unsigned char *)(head + 25) = 0;
    *(unsigned char *)(head + 24) = 1;
    dw[6] = (DWORD)head;
    *(unsigned char *)(head + 25) = 1;
    //  DEVIATION (documented): the original 89C230 leaves the head's
    //  +0x1C / +0x1D words untouched -- they sit past the 28-byte
    //  LHAlloc(28) block, so the empty-map whole-range clear (892BB0 over
    //  head[1] = head) reads an out-of-range garbage byte there.  The
    //  cluster's own leaf flag (+0x1D) is latched to 1 here so the clear
    //  terminates deterministically on the empty map.
    *(unsigned char *)(head + 28) = 0;
    *(unsigned char *)(head + 29) = 1;
    *(int *)(head + 4) = (int)head;
    *(int *)head = (int)head;
    *(int *)(head + 8) = (int)head;
    dw[7] = 0;
}

//  Map59Init  (sub_1_B7B510 0xB7B520) -- thiscall + `retn 8`: the 59-flag
//  map constructor -- the Map1DInit shape with the 96-byte head sentinel
//  and the +0x58 / +0x59 flag bytes.  [NOT byte-identical] placement-
//  dependent.
static void Map59Init(char *map)
{
    DWORD *dw = (DWORD *)map;
    void *p = LHAlloc(4);
    if (p != 0)
        *(void **)p = (void *)map;
    else
        p = 0;
    dw[0] = (DWORD)p;
    char *head = (char *)LHAlloc(96);
    if (head != 0)
    {
        *(DWORD *)head = 0;
        *(DWORD *)(head + 4) = 0;
        *(DWORD *)(head + 8) = 0;
    }
    *(unsigned char *)(head + 89) = 0;
    *(unsigned char *)(head + 88) = 1;
    dw[6] = (DWORD)head;
    *(unsigned char *)(head + 89) = 1;
    *(int *)(head + 4) = (int)head;
    *(int *)head = (int)head;
    *(int *)(head + 8) = (int)head;
    dw[7] = 0;
}

//  TimerBlockBuild  (sub_1_131E1E0 0x131E1F0) -- thiscall + `retn 4` (the
//  48-byte timer block in ECX, the seed word on the stack): construct the
//  timer block -- the +0x00 owner backpointer block, the +0x14 12-byte
//  self-referencing head ({head[0] = head, head[1] = head}), the +0x18 /
//  +0x1C count words clear, the +0x2C seed store and the three +0x20 /
//  +0x24 / +0x28 time words from (int)(GetEngineTime() * 1000.0).  Returns
//  the block.  [NOT byte-identical] placement-dependent.
static void *TimerBlockBuild(void *block, int seed)
{
    DWORD *dw = (DWORD *)block;
    void *p = LHAlloc(4);
    if (p != 0)
        *(void **)p = (void *)block;
    else
        p = 0;
    dw[0] = (DWORD)p;
    char *v4 = (char *)LHAlloc(12);
    if (v4 != 0)
        *(void **)v4 = (void *)v4;
    *(void **)(v4 + 4) = (void *)v4;                // the original's dead (v4 != -4) check
    dw[6] = 0;                                      // +0x18
    dw[7] = 0;                                      // +0x1C
    dw[5] = (DWORD)v4;                              // +0x14 the self-ref head
    dw[11] = (DWORD)seed;                           // +0x2C
    int t = (int)(GetEngineTime() * 1000.0);
    dw[10] = (DWORD)t;                              // +0x28
    dw[8] = (DWORD)t;                               // +0x20
    dw[9] = (DWORD)(t - seed);                      // +0x24
    return block;
}

//  TimerCountBump  (sub_1_131E0E0 0x131E0F0) -- thiscall (the timer block
//  in ECX): the +0x1C counter pre-increment -- returns the old value.  The
//  CNetLiveSystemCtor publishes it into the object's +0x10 word.  [NOT
//  byte-identical] placement-dependent.
static int TimerCountBump(void *block)
{
    DWORD *dw = (DWORD *)block;
    int result = (int)dw[7];                        // +0x1C
    dw[7] = (DWORD)(result + 1);
    return result;
}

// ============================================================
//  CNetLiveSystemCtor  (0xB76DF0 - 0xB77072)  -- construct the global
//  CNetLiveSystem (0x1DBDDA8): the vtable, the +0x18 session block
//  (SessionBlockInit), the +0x120 cache (CacheBlockBuild), the +0x2A0
//  0x100-byte zeroing, the +0x3C0 / +0x3DC owner blocks with the +0x3D4
//  self-referencing head, the +0x458 1D-flag map (Map1DInit) and the +0x478
//  59-flag map (Map59Init), the +0x454 28-byte ref block and the +0x44C /
//  +0x450 timer blocks (TimerBlockBuild over the 0x1CE5638 / 0x1CE5634
//  seeds), the +0x10 TimerCountBump publish and the tail zeroing.  The
//  original returns the object (the callers discard it).
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  high-VA vtable global).
//
//  void CNetLiveSystemCtor(void *obj)
// ============================================================
static void CNetLiveSystemCtor(void *obj)
{
    char *o = (char *)obj;
    DWORD *dw = (DWORD *)obj;
    *dw = (DWORD)g_CNetLiveSystemVtable;            // +0x00 vtable
    o[4] = 0; o[5] = 0; o[6] = 0; o[7] = 0;         // the +0x04..+0x0A bytes
    o[8] = 0; o[9] = 0; o[0xA] = 0;
    dw[3] = 0;                                      // +0x0C
    dw[5] = 0;                                      // +0x14
    SessionBlockInit(o + 0x18);                     // sub_1_C29FD0
    dw[0x3C] = 0;                                   // +0xF0
    dw[0x3D] = 0;                                   // +0xF4
    dw[0x3E] = 0;                                   // +0xF8
    dw[0x46] = 0;                                   // +0x118
    CacheBlockBuild(o + 0x120);                     // sub_1_B7D510
    memset(o + 0x2A0, 0, 0x100);
    dw[0xE8] = 0;                                   // +0x3A0
    //  the +0x3C0 block: the owner backpointer + the +0x3D4 self-ref head.
    {
        void *p = LHAlloc(4);
        if (p != 0)
            *(void **)p = (void *)(o + 0x3C0);
        else
            p = 0;
        *(void **)(o + 0x3C0) = p;
        char *v4 = (char *)LHAlloc(16);
        if (v4 != 0)
            *(void **)v4 = (void *)v4;
        *(void **)(v4 + 4) = (void *)v4;            // the original's dead check
        *(void **)(o + 0x3D4) = v4;
        dw[0xF6] = 0;                               // +0x3D8
    }
    //  the +0x3DC block: the owner backpointer + the zeroed tail words.
    {
        void *p = LHAlloc(4);
        if (p != 0)
            *(void **)p = (void *)(o + 0x3DC);
        else
            p = 0;
        *(void **)(o + 0x3DC) = p;
        dw[0xFA] = 0;                               // +0x3E8
        dw[0xFB] = 0;                               // +0x3EC
        dw[0xFC] = 0;                               // +0x3F0
    }
    dw[0x112] = 0;                                  // +0x448
    dw[0x113] = 0;                                  // +0x44C
    dw[0x114] = 0;                                  // +0x450
    dw[0x115] = 0;                                  // +0x454
    Map1DInit(o + 0x458);                           // sub_1_89C230
    Map59Init(o + 0x478);                           // sub_1_B7B510
    o[0x498] = 0; o[0x499] = 0; o[0x49A] = 0;       // the tail bytes
    o[0x4D7] = 0;
    dw[0xEE] = 1;                                   // +0x3B8
    dw[0xEF] = 1;                                   // +0x3BC
    dw[0xE9] = 0; dw[0xEA] = 0;                     // +0x3A4 (the qword clear)
    dw[0xEB] = 0; dw[0xEC] = 0;                     // +0x3AC
    //  the +0x454 28-byte ref block (the old value -- zero here -- is
    //  released first, exactly like the CNetLiveSystemDtor's +0x454 step).
    {
        char *blk = (char *)LHAlloc(28);
        if (blk != 0)
        {
            void *p = LHAlloc(4);
            if (p != 0)
                *(void **)p = (void *)blk;
            else
                p = 0;
            *(void **)blk = p;
            char *v4 = (char *)LHAlloc(16);
            if (v4 != 0)
                *(void **)v4 = (void *)v4;
            *(void **)(v4 + 4) = (void *)v4;        // the original's dead check
            *(void **)(blk + 0x14) = v4;
            *(DWORD *)(blk + 0x18) = 0;
        }
        else
            blk = 0;
        int *old = (int *)dw[0x115];                // +0x454
        if (old != 0)
        {
            RefListRelease((void *)old);
            LHFree((void *)old[5]);                 // +0x14
            LHFree((void *)old[0]);                 // +0x00
            old[5] = 0;
            LHFree((void *)old);
        }
        dw[0x115] = (DWORD)blk;
        //  the +0x44C / +0x450 timer blocks (the old values -- zero here --
        //  are released first, like the dtor's steps).
        int *t1;
        {
            void *b = LHAlloc(48);
            t1 = (b != 0) ? (int *)TimerBlockBuild(b, (int)g_dword_1CE5638) : 0;
        }
        int *oldT = (int *)dw[0x113];               // +0x44C
        if (oldT != 0)
        {
            CGuiSelfRefBlockRelease((DWORD *)oldT);
            LHFree((void *)oldT[0]);
            LHFree((void *)oldT);
        }
        dw[0x113] = (DWORD)t1;
        int *t2;
        {
            void *b = LHAlloc(48);
            t2 = (b != 0) ? (int *)TimerBlockBuild(b, (int)g_dword_1CE5634) : 0;
        }
        oldT = (int *)dw[0x114];                    // +0x450
        if (oldT != 0)
        {
            CGuiSelfRefBlockRelease((DWORD *)oldT);
            LHFree((void *)oldT[0]);
            LHFree((void *)oldT);
        }
        dw[0x114] = (DWORD)t2;
        dw[4] = (DWORD)TimerCountBump((void *)t2);  // +0x10
    }
    memset(o + 0x49B, 0, 0x3C);
}


// ============================================================
//  CNetLiveSystemDtor  (0xB76AD0 - 0xB76C35 + the 0xC2A330 - 0xC2A382
//  tail chunk)  -- dispose the global CNetLiveSystem: the vtable store,
//  the +0x478 59-flag map whole-range clear (+ the head / owner frees), the
//  +0x458 1D-flag map clear, the +0x454 ref-block release, the +0x450 /
//  +0x44C timer-block releases, the +0x3DC wide-array drop, the +0x3C0
//  ref-list release, the +0x120 cache erase (NetLiveCacheEraseAll), then
//  the session-delete tail: the QoS listener stop (XNetQosListen over
//  session+0x0C), the JDBUG log (NetDebugPrintf), XSessionDelete,
//  CloseHandle and the -1 handle reset.  The tail chunk lives at 0xC2A330
//  (a tail-jump target shared with nothing else); the session handle word
//  is the block's +0x18 and the QoS flag its +0x20.  Returns the EAX
//  leftover (the atexit thunk discards it).
//  [NOT byte-identical] placement-dependent (the relative E8 calls, the
//  tail E9 jmp, the high-VA vtable global + the JDBUG string).
//
//  int CNetLiveSystemDtor(void *obj)
// ============================================================
static int CNetLiveSystemDtor(void *obj)
{
    char *o = (char *)obj;
    DWORD *dw = (DWORD *)obj;
    int result = 0;
    *dw = (DWORD)g_CNetLiveSystemVtable;            // +0x00 vtable

    //  +0x478: the 59-flag map -- the whole-range clear, then the head +
    //  owner block frees (sub_1_B7E010 over {map[0], *head, map[0], head}).
    {
        int *map = (int *)(o + 0x478);
        int *head = (int *)map[6];
        int out[2];
        NetMapEraseRange(map, out, (int)map[0], *(int *)head,
                         (int)map[0], (int)head, NETMAP_COLOR59, NETMAP_LEAF59);
        LHFree((void *)head);
        map[6] = 0;
        map[7] = 0;
        LHFree((void *)map[0]);
    }
    //  +0x458: the 1D-flag map -- the same shape (sub_1_8A2DF0).
    {
        int *map = (int *)(o + 0x458);
        int *head = (int *)map[6];
        int out[2];
        NetMapEraseRange(map, out, (int)map[0], *(int *)head,
                         (int)map[0], (int)head, NETMAP_COLOR1D, NETMAP_LEAF1D);
        LHFree((void *)head);
        map[6] = 0;
        map[7] = 0;
        LHFree((void *)map[0]);
    }
    //  +0x454: the ref-block release + the +0x14 / +0x00 / block frees.
    if (dw[0x115] != 0)                             // +0x454
    {
        int *blk = (int *)dw[0x115];
        RefListRelease((void *)blk);
        LHFree((void *)blk[5]);                     // +0x14
        LHFree((void *)blk[0]);                     // +0x00
        blk[5] = 0;
        LHFree((void *)blk);
        dw[0x115] = 0;
    }
    //  +0x450 / +0x44C: the timer-block releases (the self-ref list + the
    //  owner block + the block).
    if (dw[0x114] != 0)                             // +0x450
    {
        int *blk = (int *)dw[0x114];
        CGuiSelfRefBlockRelease((DWORD *)blk);
        LHFree((void *)blk[0]);
        LHFree((void *)blk);
        dw[0x114] = 0;
    }
    if (dw[0x113] != 0)                             // +0x44C
    {
        int *blk = (int *)dw[0x113];
        CGuiSelfRefBlockRelease((DWORD *)blk);
        LHFree((void *)blk[0]);
        LHFree((void *)blk);
    }
    dw[0x113] = 0;
    //  +0x3DC: the wide-array drop + the owner block free.
    NetLiveWideArrayRelease(o + 0x3DC);
    LHFree((void *)dw[0x3DC / 4]);
    //  +0x3C0: the ref-list release + the +0x3D4 / owner frees.
    RefListRelease(o + 0x3C0);                      // sub_1_B7AAE0
    LHFree((void *)dw[0x3D4 / 4]);
    dw[0x3D4 / 4] = 0;
    LHFree((void *)dw[0x3C0 / 4]);
    //  +0x120: the cache erase.
    result = NetLiveCacheEraseAll(o + 0x120);
    //  the 0xC2A330 session-delete tail (ecx = the object).
    {
        DWORD *sess = dw + 6;                       // +0x18 the session handle
        if (*sess != (DWORD)-1)
        {
            if (sess[2] != 0)                       // +0x20 the QoS flag
            {
                XNetQosListen((void *)(sess + 3), 0, 0, 0, 0x10);
                sess[2] = 0;
            }
            NetDebugPrintf("F:\\p4\\Fable3\\PCBranch\\SourceCode\\Game\\NetSessionManager.cpp(%d): JDBUG: XSessionDelete(%x)\n", 95);
            XSessionDelete((int)*sess, 0);
            result = (int)CloseHandle((HANDLE)*sess);
            *sess = (DWORD)-1;
        }
    }
    return result;
}

//  CNetLiveSystemAtExit  (0x1AC2490 - 0x1AC249A)  -- the atexit thunk:
//  dispose the global CNetLiveSystem when the process exits.
static void __cdecl CNetLiveSystemAtExit(void)
{
    CNetLiveSystemDtor((void *)g_CNetLiveSystem);
}

//  EnsureCNetLiveSystemInstalled  -- the one-time lazy CNetLiveSystem
//  ctor + atexit teardown: sets bit 0 of the 0x1DBE280 flag (when clear),
//  runs the stubbed ctor and registers the atexit hook.  Shared by
//  InitNetworking (0x6A7210) and NetOtherPlayerUIPause (0x684710).
void EnsureCNetLiveSystemInstalled(void)
{
    if ((g_dword_1DBE280 & 1) == 0)
    {
        g_dword_1DBE280 |= 1;
        CNetLiveSystemCtor((void *)g_CNetLiveSystem);
        atexit(CNetLiveSystemAtExit);
    }
}

// ============================================================
//  CNetLiveSystemNotifyInit  (0xB73150 - 0xB73171)
//  [NOT byte-identical] refs the XNotifyCreateListener / XPresenceInitialize
//  IAT slots.
//
//  int CNetLiveSystemNotifyInit(void *obj)
//
//  Publishes the self pointer at +0xE4, creates the system notification
//  listener (type 2) at +0xF0, and returns XPresenceInitialize(100).
// ============================================================
static int CNetLiveSystemNotifyInit(void *obj)
{
    DWORD *dw = (DWORD *)obj;
    dw[0xE4 / 4] = (DWORD)obj;
    dw[0xF0 / 4] = (DWORD)XNotifyCreateListener(2, 0);
    return XPresenceInitialize(100);
}

// ============================================================
//  CNetManagerCtor  (0x6A6C10 - 0x6A6C6B)  -- construct the 80-byte
//  CNetManager in place (placeholder vtables in this build)
//
//  void *CNetManagerCtor(void *obj)
//
//  The original's +0x3C block is built by a real DNameNode base ctor
//  (sub_18984B0: `mov [ecx], CBaseObject vftable; mov [ecx+4], 0`) and *then*
//  has +0x3C overwritten with the CNetPacketCallback vtable, so the pair ends
//  up {CNetPacketCallback vftable, 0}.  +0x40 must be cleared explicitly: the
//  caller LHAlloc(80)s the block without zeroing it, and CNetPacketCallbackDtor
//  dereferences the +0x40 node pointer (`mov [eax], 0`), so an uninitialised
//  +0x40 faults there at teardown (crash #17).
// ============================================================
static void *CNetManagerCtor(void *obj)
{
    DWORD *dw = (DWORD *)obj;
    // The original first calls sub_18984D0 (an identity no-op).
    dw[0] = (DWORD)g_CNetManagerVtable;                    // +0x00 vtable
    memset(&dw[1], 0, 14 * sizeof(DWORD));                 // +0x04 .. +0x38
    dw[0x3C / 4] = (DWORD)g_CNetPacketCallbackVtable;      // +0x3C CNetPacketCallback (DNameNode base)
    dw[0x40 / 4] = 0;                                      // +0x40 DNameNode node pointer (the original's `mov [edi+8], ebx`)
    dw[0x44 / 4] = 0;                                      // +0x44
    dw[0x48 / 4] = 0;                                      // +0x48
    dw[0x4C / 4] = 0;                                      // +0x4C
    return obj;
}

// ============================================================
//  DisposeNetManager  (0x6A76C0 - 0x6A76D1)  -- the net-manager SEH handler
//  [NOT byte-identical]
//
//  int DisposeNetManager(int arg)   (arg = the CNetManager, or 0)
//
//  Deleting-destructor dispatch: vtable[0](arg, 1).
//
//  The original is a 17-byte thiscall thunk (obj at [esp+4], `push 1; call
//  [vtable[0]]; retn`) that the caller invokes thiscall-style. This build is
//  driven through the SEH block as `block->handler(block->arg)` (a plain
//  cdecl call, like the sibling DisposeManager/DisposeWorker), so the obj is
//  read from the cdecl arg slot and the deleting destructor is dispatched
//  as a plain call. Functionally identical (destroys + frees the CNetManager).
// ============================================================
static int DisposeNetManager(int arg)
{
    if (arg == 0)
        return 0;
    void **vt = (void **)*(void **)(void *)arg;
    return ((int (*)(void *, int))vt[0])((void *)arg, 1);
}

// ============================================================
//  SetNetManager  (0x6A7A30 - 0x6A7A9E)
//  [NOT byte-identical] refs the InterlockedDecrement / LHFree IAT slots and
//  the relative call to DisposeNetManager.
//
//  void *SetNetManager(void *obj)   (obj = the new CNetManager, or 0)
//
//  The __thiscall + retn 4 setter for the global net-manager pair
//  (dword_1DC2550 / dword_1DC2554). Releases the old pair's SEH block
//  (handler + LHFree when the refcount hits zero), stores the new manager,
//  and — if non-null — wraps it in a fresh 12-byte SEH block (refcount 1,
//  DisposeNetManager, arg). Returns the block (0 when unallocated).
// ============================================================
static void *SetNetManager(void *obj)
{
    if (g_dword_1DC2554 != 0 &&
        InterlockedDecrement((volatile LONG *)g_dword_1DC2554) == 0)
    {
        void *block = (void *)g_dword_1DC2554;
        DisposeNetManager((int)((DWORD *)block)[2]);
        LHFree(block);
    }
    g_dword_1DC2550 = (DWORD)obj;
    g_dword_1DC2554 = 0;
    void *result = 0;
    if (obj != 0)
    {
        F3SehBlock *block = (F3SehBlock *)LHAlloc(12);
        if (block != 0)
        {
            block->refcount = 1;
            block->handler  = DisposeNetManager;
            block->arg      = (int)obj;
            g_dword_1DC2554 = (DWORD)block;
            result = block;
        }
    }
    return result;
}

// ============================================================
//  The CNetLuaEventManager -- the CNetManager's +0x1C sub-object (52 bytes)
//  and its net-event node list
// ============================================================
//
//  Layout (built by CNetLuaEventManagerCtor, sub_6AA3C0):
//    +0x00  vtable (CNetLuaEventManager)
//    +0x04  0
//    +0x08  32-byte internal list object (NetLuaEventListCtor, sub_6AAC00):
//        +0x00  4-byte heap owner wrapper (back-pointer to the list object)
//        +0x18  the 48-byte head node (list head)
//        +0x1C  node count (0 when empty)
//    +0x28  12-byte CNetPacketCallback (DNameNode base): vtable + 0
//    +0x30  back-pointer to the CNetLuaEventManager
//
//  The 48-byte event node (one per registered Lua net event) is a circular
//  list element:
//    +0x00  next       / +0x04  prev       / +0x08  child node
//    +0x0C  F3SharedBuffer* shared slot (released via ReleaseSharedSlot)
//    +0x10  20-byte SEH wrapper list object (see SehBlockListClear)
//    +0x24  payload block (LHFreed on dispose)
//    +0x2C  kind byte (1 at construction)
//    +0x2D  dispose flag: 1 = sentinel (never disposed), 0 = disposable
//
//  The head node is constructed with the kind + flag bytes set, so an empty
//  list is the self-linked head with flag 1.

// Placeholder vtable for the CNetLuaEventManager (the same trick as the
// CNetManager vtable above): slot 0 must be a callable no-op so the
// deleting-dtor dispatch (vt[0](slot, 1)) in CNetManagerDtorBody /
// CNetManagerStart never dereferences an unconstructed table.
static void F3NetStubRelease(void *obj, int freeIt) { (void)obj; (void)freeIt; }
static void *g_CNetLuaEventManagerVtable[2] = { (void *)F3NetStubRelease, 0 };

// ============================================================
//  SehBlockListClear  (0x6AAA50 - 0x6AAAB7)  -- release an SEH-block
//  circular list and reset it to empty
//  [NOT byte-identical] placement-dependent (relative calls to the
//  InterlockedDecrement IAT slot and to LHFree).
//
//  void SehBlockListClear(void *obj)   (thiscall in the original)
//
//  obj:
//    +0x14  circular list of 20-byte wrapper nodes ({+0x00 next, +0x10
//           payload (zeroed), +0x14 F3SehBlock*}), or 0
//    +0x18  node count
//  Re-self-links the head, zeroes the count, then walks the old list from
//  the last element: for each node, InterlockedDecrement the block's
//  refcount (skipping null blocks) and, on zero, call
//  block->handler(block->arg); LHFree the block; zero the node's +0x10 / +0x14;
//  LHFree the node. Stops when the next pointer wraps back to the head (the
//  head itself is never freed).
// ============================================================
static void SehBlockListClear(void *obj)
{
    DWORD *dw = (DWORD *)obj;
    DWORD *head = (DWORD *)dw[0x14 / 4];
    if (head == 0)
        return;
    DWORD *cur = (DWORD *)head[0];
    head[0] = (DWORD)head;
    head[1] = (DWORD)head;
    dw[0x18 / 4] = 0;
    while (cur != head)
    {
        F3SehBlock *block = (F3SehBlock *)cur[0x14 / 4];
        DWORD *next = (DWORD *)cur[0];
        if (block != 0)
        {
            if (InterlockedDecrement((volatile long *)&block->refcount) == 0)
                block->handler(block->arg);
            LHFree(block);
        }
        cur[0x10 / 4] = 0;
        cur[0x14 / 4] = 0;
        LHFree(cur);
        cur = next;
    }
}

// ============================================================
//  NetLuaEventNodeDtor  (0x6AB810 - 0x6AB87A)  -- recursively dispose
//  net-event nodes
//  [NOT byte-identical] placement-dependent (relative self-call + the
//  calls to SehBlockListClear / LHFree / ReleaseSharedSlot).
//
//  The original is thiscall + `retn 4`: the internal list object in ECX
//  (obj+8 of the CNetLuaEventManager) + the node on the stack, callee
//  cleans the arg. This build takes the list object + node as plain
//  arguments (same order, plain call).
//
//  void NetLuaEventNodeDtor(void *listObj, DWORD *node)
//
//  Skips the node when its dispose flag (+0x2D) is set (the sentinel).  A
//  disposable node: recursively dispose the child (+0x08), clear the node's
//  SEH wrapper list (SehBlockListClear on +0x10), LHFree the +0x24 payload
//  (zeroed), LHFree the +0x10 wrapper, ReleaseSharedSlot the +0x0C slot,
//  LHFree the node -- then step to the next (+0x00) and stop when its flag
//  is set (the head).
// ============================================================
static void NetLuaEventNodeDtor(void *listObj, DWORD *node)
{
    for (;;)
    {
        if (((BYTE *)node)[0x2D] != 0)
            break;
        NetLuaEventNodeDtor(listObj, (DWORD *)node[0x08 / 4]);
        DWORD *next = (DWORD *)node[0];
        SehBlockListClear((char *)node + 0x10);
        LHFree((void *)node[0x24 / 4]);
        node[0x24 / 4] = 0;
        LHFree((void *)node[0x10 / 4]);
        ReleaseSharedSlot((F3SharedBuffer **)((char *)node + 0x0C));
        LHFree(node);
        node = next;
    }
}

// ============================================================
//  CNetLuaEventManagerListReset  (0x6AA2C0 - 0x6AA2EC)  -- reset the
//  CNetLuaEventManager's event list to empty
//  [NOT byte-identical] placement-dependent (relative call to
//  NetLuaEventNodeDtor).
//
//  DWORD *CNetLuaEventManagerListReset(void *obj)   (thiscall in the
//  original; returns the head node, discarded by both callers)
//
//  obj = the 52-byte CNetLuaEventManager (the CNetManager's +0x1C
//  sub-object).  Disposes the nodes on the list (NetLuaEventNodeDtor on
//  the list object at +0x08, starting at the head node's next field), then
//  restores the 48-byte head node at +0x20 to the empty self-linked state
//  ({head, head, head}) and zeroes the count at +0x24.
// ============================================================
DWORD *CNetLuaEventManagerListReset(void *obj)
{
    DWORD *node = (DWORD *)((DWORD *)obj)[0x20 / 4];
    NetLuaEventNodeDtor((char *)obj + 0x08, (DWORD *)node[1]);
    node[1] = (DWORD)node;
    ((DWORD *)obj)[0x24 / 4] = 0;
    node[0] = (DWORD)node;
    node[2] = (DWORD)node;
    return node;
}

// ============================================================
//  NetLuaEventListCtor  (sub_6AAC00, 0x6AAC00 - 0x6AAC72)  -- construct
//  the 32-byte internal list object in place
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc).
//
//  The original is thiscall + `retn 8` (the list object in ECX + two
//  stack args). The 4-byte heap owner wrapper at +0x00 (back-pointer to
//  the list object), the 48-byte head node at +0x18 (the first three
//  words zeroed -- the game's LHAlloc zeroes the rest of the 48 bytes --
//  byte +0x2C = 1, then the dispose flag +0x2D = 1), the count at +0x1C =
//  0, and the head self-linked ({node, node, node}). This build memsets
//  the node because the test heap (malloc) is not zeroed.
// ============================================================
static void NetLuaEventListCtor(void *obj)
{
    DWORD *dw = (DWORD *)obj;
    void *wrap = LHAlloc(4);
    if (wrap != 0)
        *(DWORD *)wrap = (DWORD)obj;
    dw[0] = (DWORD)wrap;
    DWORD *node = (DWORD *)LHAlloc(48);
    if (node != 0)
    {
        memset(node, 0, 48);
        ((BYTE *)node)[0x2C] = 1;
        dw[6] = (DWORD)node;
        ((BYTE *)node)[0x2D] = 1;
        node[1] = (DWORD)node;
        node[0] = (DWORD)node;
        node[2] = (DWORD)node;
    }
    else
        dw[6] = 0;
    dw[7] = 0;
}

// ============================================================
//  CNetLuaEventManagerCtor  (sub_6AA3C0, 0x6AA3C0 - 0x6AA438)  --
//  construct the 52-byte CNetLuaEventManager in place
//  [NOT byte-identical] placement-dependent (relative calls to
//  CBaseClassNonCopyableCtor / NetLuaEventListCtor / DNameNode / GetNetManager).
//
//  void *CNetLuaEventManagerCtor(void *obj)
//
//  The original: the base ctor + CNetLuaEventManager vtable, +0x04 = 0,
//  NetLuaEventListCtor at +0x08, the DNameNode base at +0x28 (vtable
//  re-stored to CNetPacketCallback, +0x08 = 0), GetNetManager() +
//  sub_6A6820 (registration -- remaining stub, no-op), the +0x30
//  back-pointer, and a reader-writer-lock + PauseDebugRegisterPacket(386, ...) global
//  registration (unimplemented registry -- skipped here). This build
//  stores the placeholder vtable instead of the CNetLuaEventManager one.
// ============================================================
static void *CNetLuaEventManagerCtor(void *obj)
{
    *(void **)obj = (void *)g_CNetLuaEventManagerVtable;   // +0x00 vtable
    ((DWORD *)obj)[1] = 0;                                 // +0x04
    NetLuaEventListCtor((char *)obj + 0x08);               // +0x08 internal list
    ((DWORD *)obj)[0x28 / 4] = (DWORD)g_CNetPacketCallbackVtable;  // +0x28 DNameNode base vtable
    ((DWORD *)obj)[0x2C / 4] = 0;                          // +0x2C node (0)
    ((DWORD *)obj)[0x30 / 4] = (DWORD)obj;                 // +0x30 back-pointer
    return obj;
}

// ============================================================
//  CNetManagerStart  (0x6A6DB0 - 0x6A70E3)  -- [partial stub]
//
//  The real function is 0x333 bytes: it constructs the CNetManager's ~15
//  sub-objects (LHAlloc + a per-class ctor into each +0x04..+0x5C slot,
//  releasing the old one through its deleting destructor), wires the packet
//  callback + reader-writer lock, and returns PauseDebugRegisterPacket(535, ...).
//  This build constructs only the +0x1C sub-object (the 52-byte
//  CNetLuaEventManager, sub_6AA3C0) -- the slot CNetLuaEventManagerListReset
//  (sub_6AA2C0) reads -- and leaves the rest stubbed. Returns 0 (success).
//
//  int CNetManagerStart(void *obj)
// ============================================================
static int CNetManagerStart(void *obj)
{
    DWORD *dw = (DWORD *)obj;
    if (dw[0x1C / 4] != 0)
    {
        void **vt = (void **)*(void **)dw[0x1C / 4];
        ((void (*)(void *, int))vt[0])((void *)dw[0x1C / 4], 1);   // deleting dtor
    }
    void *sub = LHAlloc(52);
    if (sub != 0)
        CNetLuaEventManagerCtor(sub);
    dw[0x1C / 4] = (DWORD)sub;
    return 0;
}

// The CNetManagerShutdown direct-release callees (remaining stubs): the
// +0x10 sub-object release (thiscall + a 0 flag), the +0x34 sub-object
// release, and the +0x10 sub-object dtor. All slots are zero in this build,
// so the only observable effect is the slot zeroing + LHFree calls below.
static void CNetMgr10Release(void *obj, int flag) { (void)flag; (void)obj; }   // sub_6834D0
static void CNetMgr34Release(void *obj) { (void)obj; }                          // sub_6A84C0
static void CNetMgr10Dtor(void *obj) { (void)obj; }                             // sub_692830

// Release a vtable object through vtable slot 0 with a 1 (the original's
// `obj->vtable[0](obj, 1)` dispatch).
static void CNetReleaseOne(void *o)
{
    void **vt = (void **)*(void **)o;
    ((void (*)(void *, int))vt[0])(o, 1);
}

// ============================================================
//  CNetManagerShutdown  (0x6A70F0 - 0x6A720C)  -- the 80-byte CNetManager
//  teardown (CGameEngineCleanup's net-manager stop)
//  [NOT byte-identical] placement-dependent (relative calls to
//  CNetMgr10Release / CNetMgr34Release / CNetMgr10Dtor / LHFree and the
//  sub-object vtable dispatches).
//
//  void CNetManagerShutdown(void *obj)
//
//  Tears the net manager down in place: releases the +0x10 sub-object
//  (sub_6834D0(slot, 0), unconditional) and LHFrees the +0x38 sub-object
//  (unconditional), then releases the +0x34 sub-object (sub_6A84C0 + LHFree),
//  +0x20/+0x1C/+0x18/+0x14/+0x0C/+0x48/+0x08/+0x04 (vtable[0](slot, 1)), the
//  +0x10 sub-object (sub_692830 + LHFree), and +0x2C/+0x24/+0x28
//  (vtable[0](slot, 1)) -- every slot zeroed. Returns nothing (the return
//  register is discarded by the sole caller).
// ============================================================
void CNetManagerShutdown(void *obj)
{
    DWORD *dw = (DWORD *)obj;

    CNetMgr10Release((void *)dw[0x10 / 4], 0);
    LHFree((void *)dw[0x38 / 4]);
    dw[0x38 / 4] = 0;

    if (dw[0x34 / 4] != 0)
    {
        CNetMgr34Release((void *)dw[0x34 / 4]);
        LHFree((void *)dw[0x34 / 4]);
    }
    dw[0x34 / 4] = 0;

    if (dw[0x20 / 4] != 0) { CNetReleaseOne((void *)dw[0x20 / 4]); } dw[0x20 / 4] = 0;
    if (dw[0x1C / 4] != 0) { CNetReleaseOne((void *)dw[0x1C / 4]); } dw[0x1C / 4] = 0;
    if (dw[0x18 / 4] != 0) { CNetReleaseOne((void *)dw[0x18 / 4]); } dw[0x18 / 4] = 0;
    if (dw[0x14 / 4] != 0) { CNetReleaseOne((void *)dw[0x14 / 4]); } dw[0x14 / 4] = 0;
    if (dw[0x0C / 4] != 0) { CNetReleaseOne((void *)dw[0x0C / 4]); } dw[0x0C / 4] = 0;
    if (dw[0x48 / 4] != 0) { CNetReleaseOne((void *)dw[0x48 / 4]); } dw[0x48 / 4] = 0;
    if (dw[0x08 / 4] != 0) { CNetReleaseOne((void *)dw[0x08 / 4]); } dw[0x08 / 4] = 0;
    if (dw[0x04 / 4] != 0) { CNetReleaseOne((void *)dw[0x04 / 4]); } dw[0x04 / 4] = 0;

    if (dw[0x10 / 4] != 0)
    {
        CNetMgr10Dtor((void *)dw[0x10 / 4]);
        LHFree((void *)dw[0x10 / 4]);
    }
    dw[0x10 / 4] = 0;

    if (dw[0x2C / 4] != 0) { CNetReleaseOne((void *)dw[0x2C / 4]); } dw[0x2C / 4] = 0;
    if (dw[0x24 / 4] != 0) { CNetReleaseOne((void *)dw[0x24 / 4]); } dw[0x24 / 4] = 0;
    if (dw[0x28 / 4] != 0) { CNetReleaseOne((void *)dw[0x28 / 4]); } dw[0x28 / 4] = 0;
}

// ============================================================
//  CNetPacketCallbackDtor  (0x1898510 - 0x1898553)  -- the CNetPacketCallback
//  (DNameNode base) dtor
//  [NOT byte-identical] refs the high-VA vtables (NTools::CBaseObject at
//  0x01BF901C, NTools::CBaseClass at 0x01AF6E74) and the heap table
//  (dword_2075B24, 0x02075B24) at their original high VAs.
//
//  void *CNetPacketCallbackDtor(void *obj)
//
//  thiscall on the 8-byte DNameNode-base object (the CNetManager's +0x3C / the
//  CNetSaveGame's +0x2C0 CNetPacketCallback: +0x00 vtable, +0x04 name-node
//  pointer). The shared base dtor of the whole CNetPacketCallback class family
//  (~500 call sites in the original): store the NTools::CBaseObject vtable;
//  if the +4 node is live, store 0 into the node's own vtable slot (the
//  dead-object marker) and, when the node's +4 field is 0, free the node
//  through the heap table's free slot (the original's
//  `mov eax, dword_2075B24; mov ecx, [eax+10h]; call ecx` -- LHFree here),
//  then zero the +4 slot; store the NTools::CBaseClass vtable and zero +4
//  again. thiscall; returns the tracked EAX (0 if the node was null, else the
//  node -- in the free branch the original returns the free's eax, which is
//  unobservable: every caller discards it). Called from CNetManagerDtorBody
//  (the +0x3C callback) and CNetSaveGameDtor (the +0x2C0 callback); the
//  extern declaration is in netinit.h.
// ============================================================
void *CNetPacketCallbackDtor(void *obj)
{
    char *b = (char *)obj;
    void *node = *(void **)(b + 4);

    *(void **)b = g_NToolsCBaseObjectVtable;   // NTools::CBaseObject::`vftable' (0x01BF901C)
    if (node != 0)
    {
        *(void **)node = 0;                    // dead-object marker in the node
        node = *(void **)(b + 4);              // reloaded (same value)
        if (*(void **)((char *)node + 4) == 0)
            LHFree(node);                      // the original's [dword_2075B24+16] indirect free
        *(void **)(b + 4) = 0;
    }
    *(void **)b = g_NToolsCBaseClassVtable;    // NTools::CBaseClass::`vftable' (0x01AF6E74)
    *(void **)(b + 4) = 0;
    return node;
}

// 0x18984C0 -- the NTools::CBaseClass base dtor (vtable store).
static void CNetBaseClassDtor(void *obj)
{
    *(void **)obj = g_NToolsCBaseClassVtable;
}

// ============================================================
//  CNetManagerDtorBody  (0x6A6C70 - 0x6A6DAA)  -- the 80-byte CNetManager
//  dtor body (restores the vtable first, runs the base dtor last)
//  [NOT byte-identical] placement-dependent (relative calls to the
//  CNetPacketCallback dtor, LHFree, the sub-object vtable dispatches, and
//  the tail jmp CBaseClassDtor).
//
//  void *CNetManagerDtorBody(void *obj)
//
//  Restores the CNetManager vtable, then releases in order: +0x48
//  (vtable[0](slot, 1)), the +0x3C packet callback (CNetPacketCallbackDtor),
//  the +0x38 sub-object (LHFree, unconditional), +0x34 (sub_6A84C0 + LHFree),
//  +0x30/+0x2C/+0x28/+0x24/+0x20/+0x1C/+0x18/+0x14 (vtable[0](slot, 1)),
//  +0x10 (sub_692830 + LHFree), and +0x0C/+0x08/+0x04
//  (vtable[0](slot, 1)) -- every slot zeroed -- and tail-calls the
//  NTools::CBaseClass base dtor.
// ============================================================
static void *CNetManagerDtorBody(void *obj)
{
    DWORD *dw = (DWORD *)obj;
    *(void **)obj = GetCNetManagerVtable();   // restore the CNetManager vtable

    if (dw[0x48 / 4] != 0) { CNetReleaseOne((void *)dw[0x48 / 4]); } dw[0x48 / 4] = 0;
    CNetPacketCallbackDtor((char *)obj + 0x3C);   // sub_1898510
    LHFree((void *)dw[0x38 / 4]);
    dw[0x38 / 4] = 0;
    if (dw[0x34 / 4] != 0)
    {
        CNetMgr34Release((void *)dw[0x34 / 4]);
        LHFree((void *)dw[0x34 / 4]);
    }
    dw[0x34 / 4] = 0;
    if (dw[0x30 / 4] != 0) { CNetReleaseOne((void *)dw[0x30 / 4]); } dw[0x30 / 4] = 0;
    if (dw[0x2C / 4] != 0) { CNetReleaseOne((void *)dw[0x2C / 4]); } dw[0x2C / 4] = 0;
    if (dw[0x28 / 4] != 0) { CNetReleaseOne((void *)dw[0x28 / 4]); } dw[0x28 / 4] = 0;
    if (dw[0x24 / 4] != 0) { CNetReleaseOne((void *)dw[0x24 / 4]); } dw[0x24 / 4] = 0;
    if (dw[0x20 / 4] != 0) { CNetReleaseOne((void *)dw[0x20 / 4]); } dw[0x20 / 4] = 0;
    if (dw[0x1C / 4] != 0) { CNetReleaseOne((void *)dw[0x1C / 4]); } dw[0x1C / 4] = 0;
    if (dw[0x18 / 4] != 0) { CNetReleaseOne((void *)dw[0x18 / 4]); } dw[0x18 / 4] = 0;
    if (dw[0x14 / 4] != 0) { CNetReleaseOne((void *)dw[0x14 / 4]); } dw[0x14 / 4] = 0;
    if (dw[0x10 / 4] != 0)
    {
        CNetMgr10Dtor((void *)dw[0x10 / 4]);
        LHFree((void *)dw[0x10 / 4]);
    }
    dw[0x10 / 4] = 0;
    if (dw[0x0C / 4] != 0) { CNetReleaseOne((void *)dw[0x0C / 4]); } dw[0x0C / 4] = 0;
    if (dw[0x08 / 4] != 0) { CNetReleaseOne((void *)dw[0x08 / 4]); } dw[0x08 / 4] = 0;
    if (dw[0x04 / 4] != 0) { CNetReleaseOne((void *)dw[0x04 / 4]); } dw[0x04 / 4] = 0;

    CNetBaseClassDtor(obj);   // tail jmp CBaseClassDtor
    return obj;
}

// ============================================================
//  CNetManagerDtor  (0x6A8600 - 0x6A861B)  -- the CNetManager deleting dtor
//  (vtable slot 0; DisposeNetManager's dispatch target)
//  [NOT byte-identical] placement-dependent (relative calls to the dtor body
//  and LHFree; thiscall + `retn 4`).
//
//  The original is thiscall + `retn 4` (obj in ECX, freeIt on the stack,
//  callee cleans the arg). This build dispatches it as a plain call through
//  the vtable (see DisposeNetManager), so it is a plain function taking the
//  obj explicitly. The body + free step matches the original.
// ============================================================
static void *CNetManagerDtor(void *obj, int freeIt)
{
    CNetManagerDtorBody(obj);
    if (freeIt & 1)
        LHFree(obj);
    return obj;
}

// ============================================================
//  InitNetworking  (0x6A7210 - 0x6A72EF)  -- the network-subsystem
//  bootstrap (RunFrontEnd calls it first, right after InitEngineTime)
//  [NOT byte-identical] refs the GetUserDefaultLangID / XLiveInitializeEx /
//  atexit IAT slots and the high-VA globals byte_1C86C17 / dword_1DBE280 /
//  unk_1DBDDA8 / dword_1DC2550.
//
//  int InitNetworking(void)
// ============================================================
int InitNetworking(void)
{
    // 1. Build the 32-byte XLive settings block (dwSize = 28, wLanguageId =
    //    the user's default language id) and call XLiveInitializeEx
    //    (XNA 3.2 version flags).
    DWORD settings[8];
    memset(settings, 0, sizeof(settings));
    settings[0] = 28;
    settings[0x10 / 4] = (DWORD)GetUserDefaultLangID();
    XLiveInitializeEx(settings, 0x32000300);

    // 2. Install XLivePreTranslateMessage as the worker's pre-translate hook.
    //    (The original assumes the live worker RunGame created before
    //    spawning the game thread; the standalone test harness calls
    //    GameThread with no worker, so skip when there is none.)
    void *worker = GetWorker();
    if (worker != 0)
        SetPreTranslate(worker, (F3PreTranslateFn)XLivePreTranslateMessage);

    // 3. Bring up the LIONHEAD networking stack (XNet / XOnline / Winsock).
    LIONHEAD_StartupNetworking((int)g_byte_1C86C17);

    // 4. One-time CNetLiveSystem construction + process-exit teardown, then
    //    the presence / notification init.
    EnsureCNetLiveSystemInstalled();
    CNetLiveSystemNotifyInit((void *)g_CNetLiveSystem);

    // 5. Allocate + construct the 80-byte CNetManager, publish it as the
    //    current net-manager pair, and start it.
    void *mgr = LHAlloc(80);
    mgr = (mgr != 0) ? CNetManagerCtor(mgr) : 0;
    SetNetManager(mgr);
    return CNetManagerStart((void *)g_dword_1DC2550);
}

// ============================================================
//  GetNetManager  (sub_6A66C0)  -- the current CNetManager getter
//  [NOT byte-identical] placement-dependent (absolute ref to the global).
//
//  void *GetNetManager(void)
//
//  Returns the current CNetManager (g_dword_1DC2550), or 0 when no net
//  manager is installed.
// ============================================================
void *GetNetManager(void)
{
    return (void *)g_dword_1DC2550;
}

// ============================================================
//  CNetManagerGetUserManager  (0x6A6960 - 0x6A6964)  -- the
//  CNetManager's +0x28 CNetUserManager getter
//
//  void *CNetManagerGetUserManager(void *obj)   (obj = the CNetManager)
//
//  thiscall getter: returns *(obj + 0x28), the 60-byte CNetUserManager
//  (the XLive 4-user sign-in-state object; CNetManagerStart constructs it
//  with LHAlloc(60) + sub_772E50). ~100 call sites, all of the form
//  GetNetManager() -> this getter -> a CNetUserManager method (the
//  sub_771xxx / sub_772xxx cluster: user sign-in / connection queries,
//  XNotify pumping). The offset siblings (0x6A6900..0x6A69F0, two per
//  offset) are the compiler-generated const overloads; 0x6A6960 is the
//  live one for +0x28 (its twin 0x6A6970 is unreferenced).
//
//  Byte-identical: the original 4 bytes are `mov eax,[ecx+28h]; retn`
//  (no calls, no globals, no absolute refs). `__declspec(naked)` inline
//  asm so /Ob2 doesn't swap the out-of-line body for a 5-byte stack-
//  argument thunk.
// ============================================================
__declspec(naked)
void *CNetManagerGetUserManager(void *obj)
{
    __asm {
        mov eax, [ecx+28h]
        retn
    }
}

// ============================================================
//  CNetManagerGetVoiceManager  (0x6A69A0 - 0x6A69A4)  -- the
//  CNetManager's +0x30 CNetVoiceManager getter
//
//  void *CNetManagerGetVoiceManager(void *obj)   (obj = the CNetManager)
//
//  thiscall getter: returns *(obj + 0x30), the 104-byte CNetVoiceManager
//  (the XLive voice object; CNetManagerStart constructs it with
//  LHAlloc(104) + sub_7425C0). Its methods are the sub_741xxx / sub_742xxx
//  cluster: the XNotify-listener + XHV-engine init (sub_741E50), the
//  4-user voice enable pass (sub_741DD0) and the voice packet handlers.
//  5 call sites: RunFrontEnd (0x61D48E: GetNetManager() -> this getter ->
//  sub_741E50 init) and four Lua/net-state handlers (0x1330B4F, 0x13E6D95,
//  0x13E7155, 0x13E728D) that stage the manager in ECX and read it back.
//  The offset siblings (0x6A69A0 / 0x6A69B0, two per offset) are the
//  compiler-generated const overloads; 0x6A69A0 is the live one for +0x30
//  (its twin 0x6A69B0 is unreferenced).
//
//  Byte-identical: the original 4 bytes are `mov eax,[ecx+30h]; retn`
//  (no calls, no globals, no absolute refs). `__declspec(naked)` inline
//  asm so /Ob2 doesn't swap the out-of-line body for a 5-byte stack-
//  argument thunk.
// ============================================================
__declspec(naked)
void *CNetManagerGetVoiceManager(void *obj)
{
    __asm {
        mov eax, [ecx+30h]
        retn
    }
}

// ============================================================
//  CNetUserManagerRefreshSignin  (0x00772190 - 0x00772421)  --
//  Re-read local user 0's XLive sign-in state and refresh the
//  CNetUserManager's first 32-byte sign-in record
//
//  void CNetUserManagerRefreshSignin(void *obj)   (obj = the 60-byte
//  CNetUserManager, the CNetManager's +0x28; thiscall in the original)
//
//  [NOT byte-identical] refs the xlive.dll IAT slot (XUserGetSigninInfo,
//  ordinal 5267), calls SetSaveGamePath, and the original's MSVC
//  prologue/epilogue (__security_check_cookie, __invalid_parameter_noinfo
//  bounds checks) all relocate to different offsets in this build.
//
//  The CNetUserManager keeps its sign-in records in an array of 32-byte
//  elements (obj+0x14 = start, obj+0x18 = end). The original MSVC build
//  bounds-checks element 0 before every store: when (end-start) holds no
//  full 32-byte element it calls __invalid_parameter_noinfo and keeps
//  going. The CNetUserManager always holds the 4-user array, so the check
//  always passes; it is reproduced here as a single up-front guard.
//
//  XUserGetSigninInfo's sign-in buffer, first 16 bytes used (the original
//  zeroes a 32-byte local before the calls):
//      +0  XUID high     +4  XUID low
//      +8  flags  (bit 1 -> record+0x02)
//      +12 state  (== 1 / == 2 -> record+0x01 / +0x00)
//
//  Behavior (user index 0 throughout):
//    1. XUserGetSigninInfo(0, 2, info). When it fails (nonzero return),
//       the record is cleared: the state / flag bytes and all XUID words
//       zeroed, and the save-game path slot assigned the empty string.
//       The original passes byte_1BCE523 (a zeroed .rdata region read as
//       an empty string); either way SetSaveGamePath releases the previous
//       block and stores null.
//    2. On success:
//         record+0x10 / +0x14 <- info's XUID;
//         the save-game path slot <- the empty string (the original's
//         16-byte zeroed stack buffer);
//         signState2 = (state == 2), signState1 = (state == 1),
//         signFlag   = (flags & 2) != 0;
//         when XUserGetSigninInfo(0, 1, info) succeeds, record+0x18 /
//         +0x1C <- that call's XUID;
//         record+0x08 / +0x0C <- (the +0x18/+0x1C XUID nonzero) ? it :
//         (the +0x10/+0x14 XUID).
//
//  Callers: RunFrontEnd (0x61D1B3: right after the local user signs in,
//  CNetUserManagerRefreshSignin(CNetManagerGetUserManager(GetNetManager()))),
//  the XNotify sign-in pump (0x7724BA, event type 10) and the listener
//  setup tail call (0x772EFA, sub_772ED0).
// ============================================================
void CNetUserManagerRefreshSignin(void *obj)
{
    // The original unconditionally dereferences the CNetUserManager that
    // CNetManagerStart (0x6A6DB0) constructs (LHAlloc(60) + sub_772E50,
    // published at the CNetManager's +0x28). In this build CNetManagerStart
    // is a remaining stub, so the user manager is absent (the slot stays 0)
    // and the object is null; the original would fault reading +0x14/+0x18
    // in that case, so an absent manager is treated as a no-op.
    if (obj == 0)
        return;

    unsigned char *o = (unsigned char *)obj;
    unsigned int  start = *(unsigned int *)(o + 0x14);   // sign-in array start
    unsigned int  end   = *(unsigned int *)(o + 0x18);   // sign-in array end
    F3NetUserSignin *rec = (F3NetUserSignin *)start;     // element 0

    // The 16-byte sign-in buffer XUserGetSigninInfo fills (zeroed up front,
    // as the original does).
    unsigned int info[4] = { 0, 0, 0, 0 };

    // The original's per-store element-0 bounds check ((end-start) >> 5 must
    // be nonzero, else __invalid_parameter_noinfo). Guarded once here; the
    // 4-user array is always present, so this never fires.
    if (((end - start) >> 5) == 0)
        return;

    if (XUserGetSigninInfo(0, 2, info) != 0)
    {
        // No sign-in info (or error): clear the record.
        rec->signState2 = 0;                     // +0x00
        rec->signState1 = 0;                     // +0x01
        rec->xuidHi     = 0;  rec->xuidLo     = 0;   // +0x08 / +0x0C
        rec->xuidB_hi   = 0;  rec->xuidB_lo   = 0;   // +0x18 / +0x1C
        rec->xuidA_hi   = 0;  rec->xuidA_lo   = 0;   // +0x10 / +0x14
        SetSaveGamePath((F3SharedBuffer **)&rec->savePath, "");   // +0x04 <- empty
        rec->signFlag   = 0;                     // +0x02
    }
    else
    {
        rec->xuidA_hi = info[0];                 // +0x10 <- info XUID high
        rec->xuidA_lo = info[1];                 // +0x14 <- info XUID low
        SetSaveGamePath((F3SharedBuffer **)&rec->savePath, "");   // +0x04 <- empty
        rec->signState2 = (info[3] == 2);        // +0x00
        rec->signState1 = (info[3] == 1);        // +0x01
        rec->signFlag   = (info[2] & 2) != 0;    // +0x02

        if (XUserGetSigninInfo(0, 1, info) == 0) {
            rec->xuidB_hi = info[0];             // +0x18 <- previous XUID high
            rec->xuidB_lo = info[1];             // +0x1C <- previous XUID low
        }

        if ((rec->xuidB_hi | rec->xuidB_lo) != 0) {
            rec->xuidHi = rec->xuidB_hi;         // +0x08
            rec->xuidLo = rec->xuidB_lo;         // +0x0C
        }
        else {
            rec->xuidHi = rec->xuidA_hi;         // +0x08
            rec->xuidLo = rec->xuidA_lo;         // +0x0C
        }
    }
}

// ============================================================
//  CNetVoiceManager  (the CNetManager's +0x30 104-byte voice manager)
//
//  CNetVoiceManagerInit (sub_741E50 - 0x741F1B, thiscall): the voice bring-up
//  (XNotifyCreateListener + XHVCreateEngine + the 4-user voice enable/reset
//  pass). See netinit.h for the full description.
//
//  CNetManagerGetSlot24 (sub_6A6940 - 0x6A6944, thiscall): the CNetManager
//  +0x24 sub-object getter (byte-identical).
//
//  The success-path callees CNetVoiceRouteInit (sub_C1AC70),
//  CNetVoiceEnableUsers (sub_741DD0) and CNetVoiceResetUsers (sub_741440)
//  are faithful ports of the original control flow; CNetVoiceRouteInit's
//  route-list find (CNetVoiceRouteListFind, sub_C1D950) and push-front
//  (CNetVoiceRouteListPushFront, sub_C1DDD0 + its count step
//  CNetVoiceRouteListCountAdd, sub_C1DB80) are implemented -- their remaining
//  deep callees (the sign-in / mute-list cluster) are the no-op stubs below.
// ============================================================

__declspec(naked) void *CNetManagerGetSlot24(void *obj)
{
    __asm {
        mov eax, [ecx+24h]   // sub_6A6940: mov eax, [ecx+24h]; retn
        retn
    }
}

// --- the deep callees (remaining no-op stubs; the push-front / sign-in /
//     mute-list cluster is out of scope). Signatures match the original
//     thiscall + retn-N conventions so the faithful ports above compile. ---

//  CNetVoiceRouteListFind  (0xC1D950 - 0xC1D99C)  -- the route-list find
//
//  DWORD *CNetVoiceRouteListFind(DWORD *out, DWORD *wrapper, DWORD *cursor,
//                                DWORD unusedArg, DWORD *sentinel,
//                                DWORD *keyPtr)
//
//  The CNetConnectionManager (the CNetManager's +0x24 sub-object, vtable
//  CNetConnectionManager) route-list lookup -- CNetVoiceRouteInit is the sole
//  caller. The route list is a circular doubly-linked list of 12-byte nodes
//  { prev +0x00, next +0x04, value +0x08 } with a self-linked sentinel head
//  (the sub_C1D8F0 twin is the same walk with its value word at +0x10 over
//  the manager's 192-byte connection-node list; the list template also owns
//  the push-front CNetVoiceRouteListPushFront (sub_C1DDD0) and the size bump
//  CNetVoiceRouteListCountAdd (sub_C1DB70)). `wrapper` is the
//  list's 4-byte heap owner block: wrapper[0] points at the manager's +0x24
//  wrapper slot, whose content is wrapper itself.
//
//  1. Compute v9 = *(*wrapper) (the original dereferences the dword at
//     address 0 when wrapper == 0 -- the null-page read).
//  2. Walk cursor = cursor->prev (the [0] links) from the caller-supplied
//     start (the sentinel's prev = the tail node) towards the head, stopping
//     at the sentinel (not found) or when cursor->value == *keyPtr.
//  3. Trap (F3InvalidParam) when wrapper != v9 -- the owner-wrapper
//     round-trip check (the original's __invalid_parameter_noinfo).
//  4. *out = { wrapper, cursor-or-sentinel }; return out.
//
//  [NOT byte-identical] placement-dependent (the relative call to the
//  F3InvalidParam stand-in for __invalid_parameter_noinfo).
//  IDA renamed C1D950Lookup -> CNetVoiceRouteListFind.
static DWORD *CNetVoiceRouteListFind(DWORD *out, DWORD *wrapper, DWORD *cursor,
                                     DWORD unusedArg, DWORD *sentinel,
                                     DWORD *keyPtr)
{
    (void)unusedArg;
    DWORD **slot = (wrapper != 0) ? (DWORD **)*(DWORD **)wrapper : 0;
    DWORD *v9 = *slot;   // the original reads the dword at [0] when wrapper == 0
    while (cursor != sentinel && cursor[2] != *keyPtr)
        cursor = (DWORD *)*cursor;
    if (wrapper != v9)
        F3InvalidParam();   // the original: __invalid_parameter_noinfo (no return)
    out[0] = (DWORD)wrapper;
    out[1] = (DWORD)cursor;
    return out;
}

//  CNetVoiceRouteListCountAdd  (0xC1DB80 - 0xC1DC92, 274 B)  -- the route-list
//  element-count guard / bump.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  F3AStringAssign / AStringAssignRange and the std::length_error vftable +
//  `_Throw` path the throw record is built through; the guard idiom itself is
//  the original's).
//
//  unsigned CNetVoiceRouteListCountAdd(char *list, unsigned delta)
//  -- usercall: the list object in ECX, the delta pushed (the original's
//  second register argument only feeds the throw's context word), returning
//  `delta` in EAX; every caller drops it.  The MSVC std::list capacity check:
//  when 0x3FFFFFFF - list[+0x18] < delta throw std::length_error("list<T> too
//  long"), else add delta to the +0x18 element count.
//
//  A byte-for-byte duplicate instantiation of engine/gamethread.cpp's
//  ListCountInc (0x624360) -- the same bytes as gamemain_gui.cpp's
//  ListCountInc (0xB71180) -- kept as this module's own copy, the same idiom
//  as `OwnerListCountAdd` (0xC85BB0) / `EventListCountAdd` (0x9FD3D0) /
//  `AttrChainListCountAdd` (0x6B3530).  Sole caller:
//  CNetVoiceRouteListPushFront below.  IDA renamed sub_1_C1DB70 ->
//  CNetVoiceRouteListCountAdd.
static unsigned CNetVoiceRouteListCountAdd(char *list, unsigned delta)
{
    if (0x3FFFFFFFu - *(unsigned *)(list + 0x18) < delta)
        throw std::length_error("list<T> too long");
    *(unsigned *)(list + 0x18) += delta;
    return delta;
}

//  CNetVoiceRouteListPushFront  (0xC1DDD0 - 0xC1DE28, 88 B)  -- push a value in
//  front of the CNetConnectionManager's route list.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to LHAlloc /
//  CNetVoiceRouteListCountAdd).
//
//  void *CNetVoiceRouteListPushFront(void *container, int unused, void *head,
//                                    void *value)
//  -- thiscall (the list container in ECX) + `retn 0Ch` (three stack args,
//  callee cleanup).  CNetVoiceRouteInit calls it as
//  `ECX = obj + 0x24`, `a1 = *(obj + 0x24)` (container[0], the list's owner
//  wrapper -- dead, never read), `a2 = *(obj + 0x38)` (the container's +0x14
//  head block / sentinel) and `a3 = &valueWord`.
//
//  `head` is the container's +0x14 sentinel: head[0] = the last node, head[1]
//  = the first node (the sentinel itself when the list is empty) -- the same
//  circular list CNetVoiceRouteListFind walks.  Reads the old first node
//  (head[1]) *before* the allocation, LHAlloc(12)s the node and fills it
//  {node[0] = the sentinel, node[1] = the old first, node[2] = *value}, bumps
//  the container's +0x18 count through CNetVoiceRouteListCountAdd, then
//  splices the node in as the new first (head[1] := node and the old first's
//  prev := node -- when the list is empty the old first is the sentinel
//  itself, so head[0] picks up the new node) and returns the old first node
//  (every caller drops it).  The original's three MSVC null-offset guards
//  (`test node` / `node+4` / `node+8` before each word store) are kept as the
//  pointer-arithmetic tests.
//
//  The 88-byte twin of engine/gamethread.cpp's ListPushFront (0x624BF0) and of
//  gamemain_gui.cpp's ListPushFront (0xB714B0) over the same {head, first,
//  value} node shape, this instantiation's count step being
//  CNetVoiceRouteListCountAdd above (0xC1DB80).  The other caller is the
//  un-analysed 0xC1DF80 thunk (`container[0]`, `container[+0x14]`, the value
//  -- no xrefs).  IDA renamed C1DDD0List -> CNetVoiceRouteListPushFront.
static void *CNetVoiceRouteListPushFront(void *container, int unused,
                                         void *head, void *value)
{
    (void)unused;
    void *first = *(void **)((char *)head + 4);          // head[1] -- old first
    void *node  = LHAlloc(12);
    if (node != 0)
        *(void **)node = head;                           // node[0] = sentinel
    if ((char *)node + 4 != 0)
        *(void **)((char *)node + 4) = first;            // node[1] = old first
    if ((char *)node + 8 != 0)
        *(void **)((char *)node + 8) = *(void **)value;  // node[2] = *value

    CNetVoiceRouteListCountAdd((char *)container, 1);

    *(void **)((char *)head + 4) = node;                 // head[1] = the node
    *(void **)first = node;              // old first's prev = the node
    return first;                       // the old first (callers drop it)
}

// sub_771DB0 (thiscall + retn 4): is the user present and unmuted? The
// CNetUserManager 32-byte record (start = *(um+0x14), end = *(um+0x18),
// 32-byte elements): state byte != 0 and sign-in flag byte == 0.
static int CNetUserManagerUserPresent(void *um, int idx)
{
    if (um == 0 || idx > 3) return 0;
    DWORD *umdw = (DWORD *)um;
    DWORD start = umdw[5];   // *(um+0x14): user array start
    DWORD end   = umdw[6];   // *(um+0x18): user array end
    if ((DWORD)idx >= (end - start) / 32) return 0;   // bounds
    const unsigned char *r = (const unsigned char *)(start + 32 * idx);
    return (r[0] != 0 && r[2] == 0) ? 1 : 0;
}

// sub_741770 (thiscall + retn 4): enable voice for user idx.
static void CNetVoiceEnableUser(void *obj, int idx)
{
    (void)obj; (void)idx;
}

// sub_7412C0 (thiscall + retn 4): clear/reset the user voice slot for idx.
static void CNetVoiceClearUser(void *obj, int idx)
{
    (void)obj; (void)idx;
}

// sub_740430 (thiscall + retn 8): is the source user muted for this route?
static int CNetVoiceMutedCheck(void *obj, int slot, int child)
{
    (void)obj; (void)slot; (void)child;
    return 0;
}

// sub_740790 (thiscall + retn 12): is the (child, child1) route present in
// the user's +0x10 packet list?
static int CNetVoiceFindRoute(void *obj, unsigned i, unsigned child, unsigned child1)
{
    (void)obj; (void)i; (void)child; (void)child1;
    return 0;
}

// sub_740CE0 (thiscall + retn 12): erase the (child, child1) route from the
// user's +0x10 packet list.
static void CNetVoiceEraseRoute(void *obj, unsigned i, int child, int child1)
{
    (void)obj; (void)i; (void)child; (void)child1;
}

// sub_745970 (thiscall + retn 4): append the route to the user's +0x10
// packet list (growable; sub_7455E0).
static int CNetVoiceListAppend(void *obj, void *val)
{
    (void)obj; (void)val;
    return 0;
}

// ---------------------------------------------------------------------------
// F3VoiceRouteIter  --  the two-word route-list iterator that CNetVoiceListNext
// (sub_742BE0) advances in place.  Both callers build it on the stack as two
// adjacent words and pass its address in ECX (CNetVoiceResetUsers sub_741440
// at 0x741667, CNetVoiceSyncRoutes sub_740DB0 at 0x740F6C):
//   [+0x00]  the route-list anchor (obj+0x28) -- null-checked only
//   [+0x04]  the current route node
// ---------------------------------------------------------------------------
typedef struct F3VoiceRouteIter
{
    void *anchor;   // +0x00  the route-list anchor (obj+0x28)
    void *node;     // +0x04  the current route node
} F3VoiceRouteIter;

// The node's +0x2D byte is the leaf / sentinel flag every step of the route
// walk tests (a null node reads as a leaf so the walks below stay safe).
static int F3VoiceNodeIsLeaf(void *node)
{
    return (node != 0 && *(unsigned char *)((char *)node + 0x2D) != 0) ? 0 : 1;
}

// The repeated `hdr = *node[0x10]; if (elem >= *(hdr+0x10))
// __invalid_parameter_noinfo` element-capacity check the two route walks run
// before and after each 40-byte element.
static void F3VoiceElemCapCheck(void *base, char *elem)
{
    void *hdr = (base != 0) ? *(void **)base : 0;
    if (hdr == 0)
    {
        F3InvalidParam();
        return;
    }
    if ((unsigned)elem >= *(unsigned *)((char *)hdr + 0x10))
        F3InvalidParam();
}

// ---------------------------------------------------------------------------
// void CNetVoiceListNext(F3VoiceRouteIter *iter)   (sub_742BE0 - 0x742C41,
// 99 B, thiscall over the iterator pair): step iter->node to the next route
// node of the voice route tree.
//
// iter->anchor is only null-checked (the original's first guard).  Then, over
// the current node (whose +0x2D byte must be clear -- a leaf/sentinel node
// traps) and its +0x08 child:
//   * the child is a leaf -> walk *up* the +0x04 parent chain to the first
//     parent that is not the current node's own parent link, and land on it;
//   * otherwise -> descend to the last node of the child subtree
//     (j = child[0]; while leaf(j) == 0 { last = j; j = j[0] }) and land on the
//     node above it.
// The original's redundant in-loop `this[1] = i` store in the parent walk is
// kept (the post-loop store makes it unobservable).
// [NOT byte-identical] C++ reimplementation (relative calls to the
// F3InvalidParam stand-in).  A null-node guard is added: the original reads
// node+0x2D unconditionally.
// ---------------------------------------------------------------------------
static void CNetVoiceListNext(F3VoiceRouteIter *iter)
{
    void *node = iter->node;
    if (node == 0)
        return;                             // added null guard
    if (iter->anchor == 0)
        F3InvalidParam();                   // the original: __invalid_parameter_noinfo

    if (!F3VoiceNodeIsLeaf(node))
    {
        void *child = *(void **)((char *)node + 8);
        if (!F3VoiceNodeIsLeaf(child))
        {
            // Live child: descend to the bottom of its subtree.
            void *j    = *(void **)child;
            void *last = child;
            while (!F3VoiceNodeIsLeaf(j))
            {
                last = j;
                j    = *(void **)j;
            }
            iter->node = last;
        }
        else
        {
            // Leaf child: walk up the parent chain.
            void *p = *(void **)((char *)node + 4);
            while (!F3VoiceNodeIsLeaf(p))
            {
                if (iter->node != *(void **)((char *)p + 8))
                    break;
                iter->node = p;
            }
            iter->node = p;
        }
    }
    else
    {
        F3InvalidParam();                   // a leaf node traps
    }
}

// sub_741160 (thiscall + retn 4): send the CNetVoiceMuteListPacket for user
// idx (iterates the voice packet list, sub_740580 per node).
static int CNetVoiceSendMuteList(void *obj, int idx)
{
    (void)obj; (void)idx;
    return 0;
}

// sub_740A60 (stdcall @8, 140 B): the per-route staleness check -- it runs the
// route-position resolver (sub_744360, out = {child, child1} over the element's
// +0x0C / +0x18 fields and the user slot's +0x08) and returns
// `out[1] != elem[+0x1C]`.  CNetVoiceSyncRoutes turns a true result into the
// -1 "no route" marker.  [remaining stub] returns 0 (the element's stored
// result word is then passed through untouched).
static int CNetVoiceRouteStaleCheck(void *userSlot, void *elem)
{
    (void)userSlot; (void)elem;
    return 0;
}

// ---------------------------------------------------------------------------
// void CNetVoiceSyncRoutes(void *obj)   (sub_740DB0 - 0x740FB8, 520 B, thiscall,
// no stack args): the per-user voice route *report* pass -- the call
// CNetVoiceResetUsers (sub_741440 at 0x7416B0) makes after its own add/erase
// pass over the same 4 user slots.
//
// Same 4-user walk as CNetVoiceResetUsers (48-byte slots at obj+0x1C, each
// gated on the slot's +4 flag, off = 0 / 48 / 96 / 144), but instead of
// editing the user's packet list it reports every route to the Havoc voice
// engine (obj+0x08, the XHVCreateEngine output record) through its API-table
// slot 18 (offset 0x48):
//
//   walk the route nodes with the iterator pair {anchor = obj+0x28, node =
//   *(*(obj+0x40))}; every step re-checks anchor == obj+0x28 (the original's
//   structural assertion) and node != *(anchor+0x18), stops when
//   node == *(obj+0x40) (the list end marker), advances anchor through
//   `anchor = *anchor` and node through CNetVoiceListNext;
//
//   for each node, walk its element range [node+0x1C, node+0x20) in 40-byte
//   steps (node+0x10 = the element array base, dereferenced for the
//   capacity word the F3VoiceElemCapCheck bounds check reads):
//       result = *(elem+0x24);
//       if (CNetVoiceRouteStaleCheck(slot, elem))            result = -1;
//       if (CNetVoiceFindRoute(obj, *slot, *elem, elem[1]))  result = -1;
//       engine->api[18](engine, *elem, elem[1], *slot, result);
//
// The API dispatch is `mov ecx, [engine]` (the table into ECX) with the engine
// pointer pushed as argument 1 and the callee cleaning the 20 bytes of args --
// a C-style function-table call, not a thiscall.
// [NOT byte-identical] C++ reimplementation (relative calls to the
// F3InvalidParam stand-in / CNetVoiceFindRoute / CNetVoiceListNext /
// CNetVoiceRouteStaleCheck and the engine API-table dispatch, plus the
// __security_cookie prologue).  Three null guards are added (obj == 0, the
// route-list container and the engine pointer) that the original leaves
// unchecked -- unreachable in this build because CNetVoiceManagerInit returns
// early while the CNetVoiceManager is absent.
// ---------------------------------------------------------------------------
static void CNetVoiceSyncRoutes(void *obj)
{
    if (obj == 0) return;
    DWORD *dw = (DWORD *)obj;

    for (int i = 0, off = 0; off < 0xC0; off += 48, ++i)
    {
        if ((unsigned)i >= (dw[8] - dw[7]) / 48)
            F3InvalidParam();               // the original: __invalid_parameter_noinfo
        if (*(unsigned char *)(dw[7] + off + 4) == 0)
            continue;                       // the user slot is not flagged
        if ((unsigned)i >= (dw[8] - dw[7]) / 48)
            F3InvalidParam();

        char *slot = (char *)dw[7] + off;   // the 48-byte user slot

        // The route-node walk: anchor = obj+0x28, node = *(*(obj+0x40)).
        F3VoiceRouteIter it;
        void *listEnd = (void *)dw[16];     // obj+0x40: the list end marker
        it.anchor = (void *)dw[10];         // obj+0x28
        it.node   = (listEnd != 0) ? *(void **)listEnd : 0;

        for (;;)
        {
            if (it.anchor == 0 || it.anchor != (void *)dw[10])
                F3InvalidParam();
            if (it.node == listEnd)
                break;                      // walked past the last route node
            if (it.anchor != 0) it.anchor = *(void **)it.anchor;
            else                F3InvalidParam();
            if (it.node == *(void **)((char *)it.anchor + 0x18))
                F3InvalidParam();

            char  *node = (char *)it.node;
            char  *elem = (char *)*(void **)(node + 0x1C);
            void  *base = *(void **)(node + 0x10);
            if ((unsigned)elem > (unsigned)*(void **)(node + 0x20))
                F3InvalidParam();

            for (;;)
            {
                void *end = *(void **)(node + 0x20);
                if (*(void **)(node + 0x1C) > end)      // unsigned
                    F3InvalidParam();
                if (base == 0 || base != *(void **)(node + 0x10))
                    F3InvalidParam();
                if ((void *)elem == end)
                    break;                      // node done -> next route node
                F3VoiceElemCapCheck(base, elem);

                int result = *(int *)(elem + 0x24);
                if (CNetVoiceRouteStaleCheck((void *)slot, (void *)elem))
                    result = -1;
                if (CNetVoiceFindRoute(obj, (unsigned)*(int *)slot,
                                       (unsigned)*(int *)elem, ((int *)elem)[1]))
                    result = -1;

                void *engine = (void *)dw[2];  // obj+0x08: the XHV engine record
                if (engine != 0)
                {
                    void **api = (void **)*(void **)engine;
                    ((void (__stdcall *)(void *, int, int, int, int))api[18])(
                        engine, *(int *)elem, ((int *)elem)[1],
                        *(int *)slot, result);
                }

                elem += 40;                    // the next 40-byte route element
            }

            CNetVoiceListNext(&it);
        }
    }
}

static void CNetVoiceRouteInit(void *obj, int a2);
static int  CNetVoiceEnableUsers(void *obj);
static int  CNetVoiceResetUsers(void *obj);

// ---------------------------------------------------------------------------
// void CNetVoiceRouteInit(void *obj, int a2)   (sub_C1AC70 - 0xC1ACE8,
// thiscall + retn 4): the voice route-init lookup.
//
// obj = the CNetManager's +0x24 CNetConnectionManager sub-object. Reads
// v7 = *(obj+0x24) (the route-list owner wrapper == the container's +0x00
// word) and v8 = *(obj+0x38) (the container's +0x14 route-list sentinel), runs
// the route-list find (CNetVoiceRouteListFind, starting at the sentinel's
// prev = the tail node), and -- only when the walk ran off the end at the
// sentinel (not found) -- pushes a fresh route node carrying a2 (the
// CNetVoiceManager's +0x04 sub-object pointer) through
// CNetVoiceRouteListPushFront (ECX = obj + 0x24, the list container). The
// value word lives in a2's own stack slot and is passed by address to both
// callees, exactly as the original does. Faithful port of the original control
// flow (the __invalid_parameter_noinfo guard fires and then continues, as in
// the original); a null guard (obj == 0) is added.
// ---------------------------------------------------------------------------
static void CNetVoiceRouteInit(void *obj, int a2)
{
    if (obj == 0) return;
    DWORD *dw = (DWORD *)obj;
    DWORD v7 = dw[9];       // *(obj+0x24): the route-list owner wrapper
    DWORD v8 = dw[14];      // *(obj+0x38): the route-list sentinel
    DWORD v9[8];
    DWORD *v4 = CNetVoiceRouteListFind(v9, (DWORD *)v7, *(DWORD **)v8, v7,
                                       (DWORD *)v8, (DWORD *)&a2);
    if (*v4 == 0 || *v4 != v7)
        F3InvalidParam();   // the original: __invalid_parameter_noinfo (then continues)
    if (v4[1] == v8)
    {
        // sub_C1DDD0(thiscall ECX = obj + 0x24, *(obj+0x24) [dead],
        //             *(obj+0x38) [the sentinel], &a2): front-push the route.
        CNetVoiceRouteListPushFront((char *)obj + 0x24, (int)v7,
                                    (void *)v8, &a2);
    }
}

// ---------------------------------------------------------------------------
// int CNetVoiceEnableUsers(void *obj)   (sub_741DD0 - 0x741E4E, thiscall):
// the 4-user voice enable pass.
//
// For each of the 4 local users (48-byte slots in the CNetVoiceManager's
// user array, start at obj+0x1C, end at obj+0x20): if the user is present
// (CNetUserManagerUserPresent), enable voice for the slot (CNetVoiceEnable-
// User); otherwise, if the slot's +4 flag is set, clear the slot
// (CNetVoiceClearUser). Tail-calls CNetVoiceResetUsers (sub_741440).
// Faithful port of the original control flow.
// ---------------------------------------------------------------------------
static int CNetVoiceEnableUsers(void *obj)
{
    if (obj == 0) return 0;
    DWORD *dw = (DWORD *)obj;
    void *um = CNetManagerGetUserManager(GetNetManager());   // the +0x28 user manager
    for (int i = 0; i < 4; ++i)
    {
        if (CNetUserManagerUserPresent(um, i))
        {
            CNetVoiceEnableUser(obj, i);   // sub_741770
        }
        else
        {
            if ((DWORD)i >= (dw[8] - dw[7]) / 48)
                return 0;   // __invalid_parameter_noinfo in the original
            if (*(unsigned char *)(dw[7] + (DWORD)i * 48 + 4) != 0)
                CNetVoiceClearUser(obj, i);   // sub_7412C0
        }
    }
    return CNetVoiceResetUsers(obj);   // tail jmp sub_741440
}

// ---------------------------------------------------------------------------
// int CNetVoiceResetUsers(void *obj)   (sub_741440 - 0x74176F, thiscall):
// the 4-user voice route sync/reset pass (the CNetVoiceEnableUsers tail call).
//
// For each of the 4 local users (48-byte slots at obj+0x1C): if the slot's +4
// flag is set, walk the voice route nodes with the iterator pair
// {anchor = obj+0x28, node = *(*(obj+0x40))} -- the same walk CNetVoiceSync-
// Routes runs -- and, for every 40-byte element of every node, decide
// (CNetVoiceMutedCheck + CNetVoiceFindRoute) whether to add (CNetVoiceList-
// Append, re-checked) or remove (CNetVoiceEraseRoute) the (child, child1)
// route pair from the user's +0x10 packet list, and mark the changed flag.
// When the flag is set, send the mute list (CNetVoiceSendMuteList, sub_741160).
// After the 4-user loop, run the per-user voice route report pass
// (CNetVoiceSyncRoutes, sub_740DB0).
//
// Faithful port of the original control flow; the deep callees are remaining
// no-op stubs. The route-node / element traversal and the structural
// __invalid_parameter_noinfo assertions now mirror the original (unreachable
// in this build because the route lists are empty while the voice manager is
// absent).  The element-capacity checks run through F3VoiceElemCapCheck.
// ---------------------------------------------------------------------------
static int CNetVoiceResetUsers(void *obj)
{
    if (obj == 0) return 0;
    DWORD *dw = (DWORD *)obj;
    int i  = 0;      // user index
    int v2 = 0;      // user byte offset (0, 48, 96, 144)
    while (v2 < 0xC0)
    {
        if ((DWORD)i >= (dw[8] - dw[7]) / 48)
            return 0;   // __invalid_parameter_noinfo
        if (*(unsigned char *)(dw[7] + (DWORD)v2 + 4) != 0)
        {
            int  changed = 0;
            char *slot   = (char *)dw[7] + (DWORD)v2;    // the 48-byte user slot
            void *listEnd = (void *)dw[16];              // obj+0x40: the end marker

            // The route-node walk (the same iterator pair CNetVoiceSyncRoutes
            // uses): anchor = obj+0x28, node = *(*(obj+0x40)).
            F3VoiceRouteIter it;
            it.anchor = (void *)dw[10];                  // obj+0x28
            it.node   = (listEnd != 0) ? *(void **)listEnd : 0;

            for (;;)
            {
                if (it.anchor == 0 || it.anchor != (void *)dw[10])
                    F3InvalidParam();
                if (it.node == listEnd)
                    break;                              // past the last route node
                if (it.anchor != 0) it.anchor = *(void **)it.anchor;
                else                F3InvalidParam();
                if (it.node == *(void **)((char *)it.anchor + 0x18))
                    F3InvalidParam();

                char  *node = (char *)it.node;
                char  *elem = (char *)*(void **)(node + 0x1C);
                void  *base = *(void **)(node + 0x10);
                if ((unsigned)elem > (unsigned)*(void **)(node + 0x20))
                    F3InvalidParam();

                for (;;)
                {
                    void *end = *(void **)(node + 0x20);
                    if (*(void **)(node + 0x1C) > end)      // unsigned
                        F3InvalidParam();
                    if (base == 0 || base != *(void **)(node + 0x10))
                        F3InvalidParam();
                    if ((void *)elem == end)
                        break;                             // node done
                    F3VoiceElemCapCheck(base, elem);

                    unsigned child  = *(unsigned *)elem;
                    unsigned child1 = *(unsigned *)(elem + 4);
                    if (CNetVoiceMutedCheck(obj, (int)(DWORD)slot, (int)(DWORD)elem))   // sub_740430
                    {
                        if (!CNetVoiceFindRoute(obj, (unsigned)i, child, child1))        // sub_740790
                        {
                            unsigned pair[2];
                            pair[0] = child;
                            pair[1] = child1;
                            if ((unsigned)i >= (dw[8] - dw[7]) / 48)
                                F3InvalidParam();
                            if (!CNetVoiceFindRoute(obj, (unsigned)i, child, child1))    // re-check
                                CNetVoiceListAppend((void *)(slot + 0x10), (void *)pair);   // sub_745970
                            changed = 1;
                        }
                    }
                    else if (CNetVoiceFindRoute(obj, (unsigned)i, child, child1))        // sub_740790
                    {
                        CNetVoiceEraseRoute(obj, (unsigned)i, (int)child, (int)child1);  // sub_740CE0
                        changed = 1;
                    }

                    F3VoiceElemCapCheck(base, elem);
                    elem += 40;                            // the next route element
                }

                CNetVoiceListNext(&it);                    // sub_742BE0
            }
            if (changed != 0)
                CNetVoiceSendMuteList(obj, i);   // sub_741160
        }
        v2 += 48;
        i++;
    }
    CNetVoiceSyncRoutes(obj);   // sub_740DB0
    return 0;
}

// ---------------------------------------------------------------------------
// int CNetVoiceManagerInit(void *obj)   (sub_741E50 - 0x741F1B, thiscall):
// the CNetVoiceManager's voice bring-up. See netinit.h for the full
// description. [NOT byte-identical] C++ reimplementation.
// ---------------------------------------------------------------------------
int CNetVoiceManagerInit(void *obj)
{
    if (obj == 0)
        return 0;   // voice manager absent in this build (CNetManagerStart leaves +0x30 = 0)

    DWORD *dw = (DWORD *)obj;
    char *cobj = (char *)obj;

    // 1. The voice-notification listener (type 3, sync) -> this+0x60 (dw[24]).
    dw[24] = (DWORD)XNotifyCreateListener(3, 0);

    // 2. The 28-byte XHV_CONFIG (a 4-byte header word + 7 config words), built
    //    on the stack. XHVCreateEngine's arg 1 is &cfg[1] (B+4); the two
    //    self-pointers (cfg[3], cfg[5]) reference the header word (B = &cfg[0]).
    DWORD cfg[8];
    cfg[0] = 2;                       // B+0  (header)
    cfg[1] = 0x1E;                    // B+4  = 30
    cfg[2] = 1;                       // B+8
    cfg[3] = (DWORD)&cfg[0];          // B+0C = B (self pointer)
    cfg[4] = 1;                       // B+10
    cfg[5] = (DWORD)&cfg[0];          // B+14 = B (self pointer)
    cfg[6] = 1;                       // B+18
    cfg[7] = 0;                       // B+1C

    // 3. GetManager() -> manager vtable[8] (CManagerWin32_GetWindow), result
    //    stored in a local and never used (the original discards it).
    void *mgr = GetManager();
    if (mgr != 0)
    {
        void **vt = (void **)*(void **)mgr;
        (void)((DWORD (*)(void *))vt[8])(mgr);
    }

    // 4. XHVCreateEngine(config, 0, this+0x08) -- create the Havoc voice engine
    //    at this+0x08.
    int result = XHVCreateEngine((void *)&cfg[1], 0, (void *)(cobj + 8));

    if (result >= 0)
    {
        void *nm    = GetNetManager();
        void *state = CNetManagerGetSlot24(nm);                       // sub_6A6940: the +0x24 sub-object
        CNetVoiceRouteInit(state, (int)(DWORD)(cobj + 4));           // sub_C1AC70(state, this+0x04)
        CNetVoiceEnableUsers(obj);                                   // sub_741DD0(obj)
        return CNetVoiceResetUsers(obj);                             // sub_741440(obj)
    }
    return result;
}

// ============================================================
//  Net-state factory map  (std::map<int, factory>) at 0x1DC4AA4
//
//  The global net-state factory registry: an MSVC std::map keyed by net-state
//  id holding a factory function pointer as the value. RegisterNetStateFactory-
//  Regs (sub_770960, called by RunFrontEnd right after CreateHeapManager) seeds
//  it with the four net matchmaking state factories (id 2..5); a later net-state
//  transition looks a state id up in this map and calls the factory to build
//  the CState object.
//
//  The map is a 56-byte object (0x1DC4AA4..0x1DC4AD3): a 4-byte owner tag (a
//  heap block holding a back-pointer to the map) at +0x00, the sentinel head
//  node at +0x18 (dword_1DC4ABC), and the node count at +0x1C (dword_1DC4AC0).
//  Each node is 24 bytes: { next +0x00, prev +0x04, right +0x08, key +0x0C,
//  value(factory) +0x10, color +0x14, sentinel +0x15 }. The head sentinel is
//  color=1, sentinel=1 and self-links while the map is empty. The binary search
//  (sub_7707E0 / sub_771120) walks from the head using the in-order next /
//  right-child links; the nodes form a red-black tree (color 1 = black, 0 = red).
//
//  The original constructs this map at static init (sub_1A5F2C0:
//  sub_770FB0(&map) + atexit(sub_1AC2DE0)); the static-initializer object at
//  the end of this section reproduces that timing. LHAlloc is safe at static
//  init -- it routes through the CRT process heap, which is ready before any
//  dynamic ctor runs. The atexit teardown (sub_1AC2DE0) is not reproduced (it
//  needs the map's erase-all, sub_771030, which is out of scope).
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc / the
//  rotate helpers) and refs the global map at its original high VA 0x01DC4AA4.
// ============================================================

// A real node: next = LEFT child (smaller keys), prev = PARENT, right = RIGHT
// child (larger keys). The sentinel `head` reuses the same three slots to hold
// the tree book-keeping pointers: head->prev = the ROOT, head->next = the MIN
// (leftmost) node, head->right = the MAX (rightmost) node; a null child of a
// real node is a pointer back to head (the sentinel).
typedef struct F3NetStateNode
{
    unsigned int  next;      // +0x00  left child (head: min node)
    unsigned int  prev;      // +0x04  parent     (head: root node)
    unsigned int  right;     // +0x08  right child (head: max node)
    unsigned int  key;       // +0x0C  net-state id
    unsigned int  value;     // +0x10  factory function pointer
    unsigned char color;     // +0x14  red-black color (1 = black, 0 = red)
    unsigned char sentinel;  // +0x15  1 for the head sentinel, 0 for real nodes
    unsigned char pad[2];    // +0x16
} F3NetStateNode;   // 24 bytes

typedef struct F3NetStateMap
{
    unsigned int ownerTag;   // +0x00  4-byte heap block holding a back-pointer
    unsigned int pad[5];     // +0x04 .. +0x14
    unsigned int head;       // +0x18  the sentinel head node
    unsigned int count;      // +0x1C  node count
    unsigned int tail[6];    // +0x20 .. +0x34
} F3NetStateMap;   // 56 bytes

static F3NetStateMap g_netStateMap;   // 0x1DC4AA4

// F3NetStateMapCtor  (0x770FB0 - 0x77101F)  -- construct the (empty) map in place.
static void F3NetStateMapCtor(F3NetStateMap *m)
{
    unsigned int *tag = (unsigned int *)LHAlloc(4);
    if (tag != 0) *tag = (unsigned int)m;   // else tag stays 0
    m->ownerTag = (unsigned int)tag;

    F3NetStateNode *h = (F3NetStateNode *)LHAlloc(24);
    if (h != 0) h->next = 0;
    if (h != 0) h->prev = 0;
    if (h != 0) h->right = 0;
    if (h != 0) h->sentinel = 0;
    if (h != 0) h->color = 1;
    m->head = (unsigned int)h;
    if (h != 0)
    {
        h->sentinel = 1;
        h->prev  = (unsigned int)h;
        h->next  = (unsigned int)h;
        h->right = (unsigned int)h;
    }
    m->count = 0;
}

// F3RbRotateLeft  (0x76FEC0 - 0x770020)  -- red-black LEFT rotation around X
// (promote X->right in place of X).
static F3NetStateNode *F3RbRotateLeft(F3NetStateMap *m, F3NetStateNode *x)
{
    F3NetStateNode *y    = (F3NetStateNode *)x->right;
    x->right             = y->next;
    if (((F3NetStateNode *)y->next)->sentinel == 0)
        ((F3NetStateNode *)y->next)->prev = (unsigned int)x;
    y->prev              = x->prev;
    F3NetStateNode *head = (F3NetStateNode *)m->head;
    if (x == (F3NetStateNode *)head->prev)   // X is the root
    {
        head->prev = (unsigned int)y;
        y->next    = (unsigned int)x;
        x->prev    = (unsigned int)y;
    }
    else
    {
        F3NetStateNode *p = (F3NetStateNode *)x->prev;
        if (x == (F3NetStateNode *)p->next)
            p->next = (unsigned int)y;
        else
            p->right = (unsigned int)y;
        y->next = (unsigned int)x;
        x->prev = (unsigned int)y;
    }
    return y;
}

// F3RbRotateRight  (0x76FF50 - 0x76FFB6)  -- red-black RIGHT rotation around X
// (promote X->next in place of X).
static F3NetStateNode *F3RbRotateRight(F3NetStateMap *m, F3NetStateNode *x)
{
    F3NetStateNode *z    = (F3NetStateNode *)x->next;
    x->next              = z->right;
    F3NetStateNode *r    = (F3NetStateNode *)z->right;
    if (r->sentinel == 0)
        r->prev = (unsigned int)x;
    z->prev              = x->prev;
    F3NetStateNode *head = (F3NetStateNode *)m->head;
    if (x == (F3NetStateNode *)head->prev)   // X is the root
    {
        head->prev = (unsigned int)z;
        z->right   = (unsigned int)x;
        x->prev    = (unsigned int)z;
    }
    else
    {
        F3NetStateNode *p = (F3NetStateNode *)x->prev;
        if (x == (F3NetStateNode *)p->right)
            p->right = (unsigned int)z;
        else
            p->next = (unsigned int)z;
        z->right = (unsigned int)x;
        x->prev  = (unsigned int)z;
    }
    return z;
}

// F3NetStateMapInsert  (0x770D60 - 0x771210)  -- insert a fresh node (key, value)
// at the position the search found, rebalancing the red-black tree. `flag`
// selects the link: 0 = new is prevNode's right child, 1 = new is prevNode's
// in-order successor. `iterOut` (a { tag, node, flag } scratch) is filled with
// { ownerTag, newNode } and `pair` = { key, value }. Returns the new node.
static F3NetStateNode *F3NetStateMapInsert(F3NetStateMap *m, unsigned int *iterOut,
                                           unsigned char flag, unsigned int prevNodeAddr,
                                           const unsigned int *pair)
{
    F3NetStateNode *head = (F3NetStateNode *)m->head;
    if (m->count >= 0x1FFFFFFE)   // throw std::length_error("map/set<T> too long")
        return 0;                 // (unreachable for the four net states)

    F3NetStateNode *n = (F3NetStateNode *)LHAlloc(0x18);
    if (n != 0)
    {
        n->next = (unsigned int)head;
        n->prev = prevNodeAddr;
        n->right = (unsigned int)head;
        n->key = pair[0];
        n->value = pair[1];
        n->color = 0;
        n->sentinel = 0;
    }
    m->count++;
    if (prevNodeAddr == (unsigned int)head)
    {
        head->prev = (unsigned int)n;
        head->next = (unsigned int)n;
        head->right = (unsigned int)n;
    }
    else if (flag != 0)
    {
        ((F3NetStateNode *)prevNodeAddr)->next = (unsigned int)n;
        if (prevNodeAddr == head->next) head->next = (unsigned int)n;
    }
    else
    {
        ((F3NetStateNode *)prevNodeAddr)->right = (unsigned int)n;
        if (prevNodeAddr == head->right) head->right = (unsigned int)n;
    }

    // Red-black rebalance (color 1 = black, 0 = red); runs only while the
    // parent of the running node is red. Ported instruction-for-instruction
    // from the original (the guard at 0x770EB9, the two rotation branches, and
    // the recolor/fixup cases below).
    F3NetStateNode *node = n;
    F3NetStateNode *p = (F3NetStateNode *)n->prev;
    if (p->color == 0)
    {
        for (;;)
        {
            p = (F3NetStateNode *)node->prev;
            F3NetStateNode *g = (F3NetStateNode *)p->prev;
            // P's sibling (the uncle): G's other child. P is G's left child
            // (p == g->next) when the uncle is G's right child, else the uncle
            // is G's left child (g->next). (next=left, prev=parent, right=right.)
            F3NetStateNode *uncle =
                (p == (F3NetStateNode *)g->next) ? (F3NetStateNode *)g->right
                                                 : (F3NetStateNode *)g->next;
            if (uncle->color == 0)
            {
                // Uncle red: recolor the node, the uncle and the grandparent,
                // then climb to the grandparent.
                p->color = 1;
                uncle->color = 1;
                g->color = 0;
                node = g;
            }
            else if (p == (F3NetStateNode *)g->next)
            {
                if (node == (F3NetStateNode *)p->right)
                {
                    node = p;
                    F3RbRotateLeft(m, node);
                }
                F3NetStateNode *pn = (F3NetStateNode *)node->prev;
                pn->color = 1;
                F3NetStateNode *gn = (F3NetStateNode *)pn->prev;
                gn->color = 0;
                F3RbRotateRight(m, gn);
            }
            else
            {
                if (node == (F3NetStateNode *)p->next)
                {
                    node = p;
                    F3RbRotateRight(m, node);
                }
                F3NetStateNode *pn = (F3NetStateNode *)node->prev;
                pn->color = 1;
                F3NetStateNode *gp = (F3NetStateNode *)pn->prev;
                gp->color = 0;
                F3NetStateNode *gr  = (F3NetStateNode *)gp->right;
                F3NetStateNode *grn = (F3NetStateNode *)gr->next;
                gp->right = (unsigned int)grn;
                if (grn->sentinel == 0) grn->prev = (unsigned int)gp;
                F3NetStateNode *gpp = (F3NetStateNode *)gp->prev;
                gr->prev = (unsigned int)gpp;
                if (gp == (F3NetStateNode *)head->prev)      head->prev = (unsigned int)gr;
                else if (gp == (F3NetStateNode *)gpp->next)  gpp->next  = (unsigned int)gr;
                else                                          gpp->right = (unsigned int)gr;
                gr->next = (unsigned int)gp;
                gp->prev = (unsigned int)gr;
            }
            if (((F3NetStateNode *)node->prev)->color != 0) break;
        }
    }
    ((F3NetStateNode *)head->prev)->color = 1;   // the root goes black
    iterOut[0] = m->ownerTag;
    iterOut[1] = (unsigned int)n;
    return n;
}

// F3NetStateMapIteratorDec  (0x770300 - 0x770390)  -- move the iterator's node
// to its in-order predecessor (handling the sentinel and the tree links). Only
// reached for non-ascending lookups; not exercised by the four ascending net-
// state inserts but ported faithfully.
static void F3NetStateMapIteratorDec(unsigned int *iter)   // iter = { tag, node }
{
    F3NetStateNode *node = (F3NetStateNode *)iter[1];
    if (node->sentinel != 0)
    {
        F3NetStateNode *r = (F3NetStateNode *)node->right;
        iter[1] = (unsigned int)r;
        if (r->sentinel != 0) return;   // _invalid_parameter_noinfo
        return;
    }
    F3NetStateNode *nxt = (F3NetStateNode *)node->next;
    if (nxt->sentinel != 0)
    {
        F3NetStateNode *i = (F3NetStateNode *)node->prev;
        while (i->sentinel == 0)
        {
            if (iter[1] != i->right) break;
            iter[1] = (unsigned int)i;
            i = (F3NetStateNode *)i->prev;
        }
        if (((F3NetStateNode *)iter[1])->sentinel != 0) return;   // _invalid_parameter_noinfo
        iter[1] = (unsigned int)i;
    }
    else
    {
        F3NetStateNode *j = (F3NetStateNode *)nxt->right;
        F3NetStateNode *last = nxt;
        while (j->sentinel == 0)
        {
            last = j;
            j = (F3NetStateNode *)j->right;
        }
        iter[1] = (unsigned int)last;
    }
}

// F3NetStateMapFindOrInsert  (0x771120 - 0x771210)  -- the std::map operator[]:
// search the map for `pair[0]`; when absent, insert { key, factory } and point
// the returned iterator at the new node (flag 1), otherwise point it at the
// existing node (flag 0). `iterOut` is the 12-byte { tag, node, flag } result.
static F3NetStateNode *F3NetStateMapFindOrInsert(F3NetStateMap *m, unsigned int *iterOut,
                                                 const unsigned int *pair)
{
    unsigned int key = pair[0];
    F3NetStateNode *head = (F3NetStateNode *)m->head;
    F3NetStateNode *lastReal = head;                          // the last real node (or head)
    F3NetStateNode *node = (F3NetStateNode *)head->prev;      // the search cursor
    unsigned char flag = 1;

    while (node->sentinel == 0)
    {
        if (key < node->key)
        {
            flag = 1;
            lastReal = node;
            node = (F3NetStateNode *)node->next;
        }
        else
        {
            flag = 0;
            lastReal = node;
            node = (F3NetStateNode *)node->right;
        }
    }

    unsigned int localIter[3] = { m->ownerTag, (unsigned int)lastReal, 0 };   // { tag, node }

    if (flag != 0)   // key < lastReal.key: the position is at / before lastReal
    {
        if (lastReal == (F3NetStateNode *)head->next)
        {
            // Empty map (or before the head): insert at the head position.
            F3NetStateMapInsert(m, localIter, 1, (unsigned int)lastReal, pair);
            iterOut[0] = localIter[0];
            iterOut[1] = localIter[1];
            iterOut[2] = 1;
        }
        else
        {
            F3NetStateMapIteratorDec(localIter);
            if (lastReal->key < key)
            {
                F3NetStateMapInsert(m, localIter, flag, (unsigned int)lastReal, pair);
                iterOut[0] = localIter[0];
                iterOut[1] = localIter[1];
                iterOut[2] = 1;
            }
            else
            {
                iterOut[0] = localIter[0];
                iterOut[1] = (unsigned int)lastReal;
                iterOut[2] = 0;
            }
        }
    }
    else   // key >= lastReal.key
    {
        if (lastReal->key >= key)   // found (key == lastReal.key)
        {
            iterOut[0] = m->ownerTag;
            iterOut[1] = (unsigned int)lastReal;
            iterOut[2] = 0;
        }
        else
        {
            F3NetStateMapInsert(m, localIter, flag, (unsigned int)lastReal, pair);
            iterOut[0] = localIter[0];
            iterOut[1] = localIter[1];
            iterOut[2] = 1;
        }
    }
    return (F3NetStateNode *)iterOut[1];
}

// ---- the four net-state factories -------------------------------------------
//
//  Each factory (sub_770090 / sub_7700B0 / sub_7700D0 / sub_7700F0) builds a
//  20-byte net-state object: LHAlloc(20), a shared-slot string (the state name)
//  referenced at +0x08 (RefSharedSlot), the CBaseState ctor (sub_138C630) at
//  +0x00/+0x04, the +0x0C/+0x10 zeros, then the derived vtable at +0x00. The
//  full NStateSystem::CState* vtables (and their methods) are out of scope; the
//  placeholder vtables below give each object a valid, non-null vtable pointer.
static void *g_CBaseStateVtable[4]                       = { 0 };
static void *g_CStateNetMatchmakingDataVtable[8]         = { 0 };
static void *g_CStateNetStartMatchmakingVtable[8]        = { 0 };
static void *g_CStateNetSearchingForSessionVtable[8]     = { 0 };
static void *g_CStateNetFailedToFindSessionVtable[8]     = { 0 };
static void *g_CStateNetJoinSessionVtable[8]             = { 0 };

// sub_770090 - build a CStateNetStartMatchmaking object.
static void *CreateNetStartMatchmakingState(void)
{
    unsigned int *obj = (unsigned int *)LHAlloc(20);
    if (obj == 0) return 0;
    F3SharedBuffer *slot = 0;
    SetSharedSlot(&slot, "NetStartMatchmaking", -1);
    obj[0] = (unsigned int)&g_CBaseStateVtable;                     // +0x00
    obj[1] = 0;                                                     // +0x04
    RefSharedSlot((F3SharedBuffer **)&obj[2], &slot);               // +0x08
    obj[0] = (unsigned int)&g_CStateNetMatchmakingDataVtable;       // +0x00
    obj[3] = 0;                                                     // +0x0C
    obj[4] = 0;                                                     // +0x10
    ReleaseSharedSlot(&slot);
    obj[0] = (unsigned int)&g_CStateNetStartMatchmakingVtable;      // +0x00
    return obj;
}

// sub_7700B0 - build a CStateNetSearchingForSession object.
static void *CreateNetSearchingForSessionState(void)
{
    unsigned int *obj = (unsigned int *)LHAlloc(20);
    if (obj == 0) return 0;
    F3SharedBuffer *slot = 0;
    SetSharedSlot(&slot, "NetSearchingForSession", -1);
    obj[0] = (unsigned int)&g_CBaseStateVtable;
    obj[1] = 0;
    RefSharedSlot((F3SharedBuffer **)&obj[2], &slot);
    obj[0] = (unsigned int)&g_CStateNetMatchmakingDataVtable;
    obj[3] = 0;
    obj[4] = 0;
    ReleaseSharedSlot(&slot);
    obj[0] = (unsigned int)&g_CStateNetSearchingForSessionVtable;
    return obj;
}

// sub_7700D0 - build a CStateNetFailedToFindSession object.
static void *CreateNetFailedToFindSessionState(void)
{
    unsigned int *obj = (unsigned int *)LHAlloc(20);
    if (obj == 0) return 0;
    F3SharedBuffer *slot = 0;
    SetSharedSlot(&slot, "NetFailedToFindSession", -1);
    obj[0] = (unsigned int)&g_CBaseStateVtable;
    obj[1] = 0;
    RefSharedSlot((F3SharedBuffer **)&obj[2], &slot);
    obj[0] = (unsigned int)&g_CStateNetMatchmakingDataVtable;
    obj[3] = 0;
    obj[4] = 0;
    ReleaseSharedSlot(&slot);
    obj[0] = (unsigned int)&g_CStateNetFailedToFindSessionVtable;
    return obj;
}

// sub_7700F0 - build a CStateNetJoinSession object.
static void *CreateNetJoinSessionState(void)
{
    unsigned int *obj = (unsigned int *)LHAlloc(20);
    if (obj == 0) return 0;
    F3SharedBuffer *slot = 0;
    SetSharedSlot(&slot, "NetJoinSession", -1);
    obj[0] = (unsigned int)&g_CBaseStateVtable;
    obj[1] = 0;
    RefSharedSlot((F3SharedBuffer **)&obj[2], &slot);
    obj[0] = (unsigned int)&g_CStateNetMatchmakingDataVtable;
    obj[3] = 0;
    obj[4] = 0;
    ReleaseSharedSlot(&slot);
    obj[0] = (unsigned int)&g_CStateNetJoinSessionVtable;
    return obj;
}

// ============================================================
//  RegisterNetStateFactoryRegs  (0x770960 - 0x7709F3)  -- seed the global
//  net-state factory map with the four net matchmaking state factories.
//
//  void RegisterNetStateFactoryRegs(void)   -- cdecl, no args
//
//  Registers { 2 -> CStateNetStartMatchmaking, 3 -> CStateNetSearchingFor-
//  Session, 4 -> CStateNetFailedToFindSession, 5 -> CStateNetJoinSession } into
//  g_netStateMap (0x1DC4AA4) via F3NetStateMapFindOrInsert (sub_771120), reusing
//  a single 12-byte iterator out buffer and a { id, factory } pair, exactly as
//  the original. Sole caller: RunFrontEnd (0x61D269), right after
//  CreateHeapManager and before the engine's member-0x98 sorted map is built.
//  [NOT byte-identical] placement-dependent (relative calls to the four
//  factories and to F3NetStateMapFindOrInsert) and refs the global map and the
//  factory VAs at their original high addresses.
// ============================================================
void RegisterNetStateFactoryRegs(void)
{
    unsigned int iter[3] = { 0, 0, 0 };   // the 12-byte iterator out buffer
    unsigned int pair[2];                 // { id, factory }

    pair[0] = 2; pair[1] = (unsigned int)CreateNetStartMatchmakingState;
    F3NetStateMapFindOrInsert(&g_netStateMap, iter, pair);
    pair[0] = 3; pair[1] = (unsigned int)CreateNetSearchingForSessionState;
    F3NetStateMapFindOrInsert(&g_netStateMap, iter, pair);
    pair[0] = 4; pair[1] = (unsigned int)CreateNetFailedToFindSessionState;
    F3NetStateMapFindOrInsert(&g_netStateMap, iter, pair);
    pair[0] = 5; pair[1] = (unsigned int)CreateNetJoinSessionState;
    F3NetStateMapFindOrInsert(&g_netStateMap, iter, pair);
}

// Static initializer: construct the global net-state factory map at startup
// (reproducing the original's sub_1A5F2C0 static ctor timing). Runs before
// WinMain; LHAlloc is safe at this point (CRT process heap, ready pre-ctor).
namespace {
struct F3NetStateMapInit
{
    F3NetStateMapInit() { F3NetStateMapCtor(&g_netStateMap); }
};
F3NetStateMapInit g_f3NetStateMapInit;
}
