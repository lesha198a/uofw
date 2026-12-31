/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNet_Service (ifhandle.prx): the kernel side of the network libraries. It keeps the table of the network interfaces
 * with their send queues, the common receive queue, and the heap and the mbufs (mbuf.c, mbuf2.c) shared with the user
 * mode libraries.
 */

#include <common_imp.h>
#include <interruptman.h>
#include <modulemgr_init.h>
#include <modulemgr_kernel.h>
#include <net/ifhandle.h>
#include <net/psp_net_error.h>
#include <net/pspnet.h>
#include <sysmem_kdebug.h>
#include <sysmem_kernel.h>
#include <sysmem_sysclib.h>
#include <threadman_kernel.h>

SCE_MODULE_INFO("sceNet_Service", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START,
    1, 7);
SCE_SDK_VERSION(SDK_VERSION);

/* Interface types of NetBSD (net/if_types.h). */
#define IFT_ETHER               6
#define IFT_PPP                 23

#define ETHER_ADDR_LEN          6
#define ETHER_HDR_LEN           14

/* The packets of pspnet_adhoc_auth: after the Ethernet header, a type and data. */
#define ETHERTYPE_ADHOC_AUTH    0x88C8
#define ADHOC_AUTH_CONTROL      1
#define ADHOC_AUTH_DATA         2
#define ADHOC_AUTH_DATA_MIN     48

#define IFNET_SIZE_ETHER        sizeof(SceNetIfnet)
#define IFNET_SIZE_PPP          0x23B8

#define ntohs(x)                ((u16)__builtin_allegrex_wsbh(x))

struct ether_header {
    u8 ether_dhost[ETHER_ADDR_LEN]; /* 0 */
    u8 ether_shost[ETHER_ADDR_LEN]; /* 6 */
    u16 ether_type; /* 12 */
} __attribute__((packed));

/* Special parameters of a game. */
typedef struct {
    const char *productId; /* 0 */
    u32 umd : 1; /* 4: use them if the game doesn't run from a disc image */
    u32 discImage : 1; /* 4: use them if it does */
    u32 : 30;
    s32 params[4]; /* 8 */
} GameParams; /* size: 24 */

/* sceWlanDrv_driver, no known names. */
s32 sceWlanDrv_driver_2519EAA7(void); /* > 0: drop all packets */
s32 sceWlanDrv_driver_325F7172(u32 dropRate, u32 dropDuration);
s32 sceWlanDrv_driver_B6A9700D(u32 *dropRate, u32 *dropDuration);

static const u8 g_etherBroadcastAddr[ETHER_ADDR_LEN] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF }; /* 0x3AA8 */

/*
 * 0x3C44. Parameter 1: send only every nth packet with M_ADHOC_AUTH and drop the others. The other parameters are not
 * used here (pspnet_adhoc imports the getter).
 */
static const GameParams g_gameParams[] = {
    { "ULKS46138", 1, 1, { 500000, 0, 0, 0 } },
    { "UCAS40142", 1, 1, { 500000, 0, 0, 0 } },
    { "ULJM05217", 1, 1, { 500000, 0, 0, 0 } },
    { "ULJS00007", 1, 1, { 0, 3, 0, 0 } },
    { "ULES00647", 1, 1, { 0, 0, 10000, 0 } },
    { "ULUS10217", 1, 1, { 0, 0, 10000, 0 } },
    { "ULES00776", 1, 1, { 0, 0, 0, 8000000 } },
};

static SceUID g_vpl = -1; /* 0x3CF0: the heap of the network libraries */
static s32 g_maxUsed = -1; /* 0x3CF4 */

static SceUID g_eventFlag; /* 0x3D00 */

/* The interface a driver is waiting to attach/detach, and the semaphore it waits for. */
static SceNetIfnet *g_attachIfp; /* 0x3D04 */
static SceUID g_attachSema; /* 0x3D08 */
static SceNetIfnet *g_detachIfp; /* 0x3D0C */
static SceUID g_detachSema; /* 0x3D10 */

static s32 g_authEnabled; /* 0x3D14 */
static SceNetAdhocAuthHook g_authReceived; /* 0x3D18 */
static SceNetAdhocAuthHook g_authSending; /* 0x3D1C */
static SceNetAdhocAuthHook g_authControl; /* 0x3D20 */

static u32 g_startCount; /* 0x3D24 */
static SceNetIfHandle *g_handles[SCE_NET_IFHANDLE_MAX]; /* 0x3D28 */
static SceNetIfQueue g_recvQueue; /* 0x3D48 */

static const GameParams *g_curGameParams; /* 0x3D74 */

/* The macros of NetBSD (net/if.h). */
#define IF_ENQUEUE(ifq, m)                  \
    do {                                    \
        (m)->m_nextpkt = NULL;              \
        if ((ifq)->tail == NULL)            \
            (ifq)->head = (m);              \
        else                                \
            (ifq)->tail->m_nextpkt = (m);   \
        (ifq)->tail = (m);                  \
        (ifq)->len++;                       \
    } while (0)

#define IF_PREPEND(ifq, m)                  \
    do {                                    \
        (m)->m_nextpkt = (ifq)->head;       \
        if ((ifq)->tail == NULL)            \
            (ifq)->tail = (m);              \
        (ifq)->head = (m);                  \
        (ifq)->len++;                       \
    } while (0)

#define IF_DEQUEUE(ifq, m)                              \
    do {                                                \
        (m) = (ifq)->head;                              \
        if ((m) != NULL) {                              \
            if (((ifq)->head = (m)->m_nextpkt) == NULL) \
                (ifq)->tail = NULL;                     \
            (m)->m_nextpkt = NULL;                      \
            (ifq)->len--;                               \
        }                                               \
    } while (0)

static s32 getAttach(SceNetIfnet **ifp, SceUID *sema);
static s32 getDetach(SceNetIfnet **ifp, SceUID *sema);
static s32 createHandle(SceNetIfHandle *handle, SceSize size);
static s32 attachHandle(SceNetIfHandle *handle, const SceNetIfEtherAddr *addr, const char *name, u32 event);
static s32 detachHandle(SceNetIfHandle *handle, u32 event);
static void enqueue(SceNetIfHandle *handle, struct mbuf *m, s32 type);

/* Looks up the handle of an interface; i is SCE_NET_IFHANDLE_MAX afterwards if there is none. */
#define FIND_IFP(handle, i, ifp_)                           \
    do {                                                    \
        for (i = 0; i < SCE_NET_IFHANDLE_MAX; i++) {        \
            handle = g_handles[i];                          \
            if (handle != NULL && handle->ifp == (ifp_))    \
                break;                                      \
        }                                                   \
    } while (0)

/* Returns the index of a handle, or SCE_NET_IFHANDLE_MAX. */
static inline s32 findHandle(const SceNetIfHandle *handle)
{
    s32 i;

    for (i = 0; i < SCE_NET_IFHANDLE_MAX; i++) {
        if (g_handles[i] == handle)
            break;
    }
    return i;
}

/* Returns whether a semaphore is one of those user mode may use. */
static inline s32 isOurSema(SceUID sema)
{
    s32 i;

    for (i = 0; i < SCE_NET_IFHANDLE_MAX; i++) {
        SceNetIfHandle *handle = g_handles[i];

        if (handle == NULL || handle->ifp == NULL)
            continue;
        if (sema == handle->ifp->ioctlSema)
            return SCE_TRUE;
        if (sema == handle->ifp->ioctlOkSema)
            return SCE_TRUE;
    }
    if (sema == g_attachSema || sema == g_detachSema)
        return SCE_TRUE;
    return SCE_FALSE;
}

/* Subroutine sceNetIfhandleTerm - Address 0x00000000 */
void sceNetIfhandleTerm(void)
{
    s32 oldK1 = pspShiftK1();
    struct mbuf *m;
    s32 i;

    for (;;) {
        IF_DEQUEUE(&g_recvQueue, m);
        if (m == NULL)
            break;
        sceNetMFreem(m);
    }
    for (i = 0; i < SCE_NET_IFHANDLE_MAX; i++)
        g_handles[i] = NULL;
    g_eventFlag = 0;
    sceNetConsistentTerm();

    pspSetK1(oldK1);
}

/* Subroutine sceNetIfhandleIfStart - Address 0x000000A0 */
void sceNetIfhandleIfStart(SceNetIfnet *ifp, struct mbuf *m)
{
    s32 oldK1 = pspShiftK1();
    SceNetIfHandle *handle;
    s32 i;
    u32 dropCount;
    s32 intr;

    if (ifp == NULL || !pspK1PtrOk(ifp) || m == NULL || (s32)m < 0) {
        pspSetK1(oldK1);
        return;
    }

    FIND_IFP(handle, i, ifp);
    if (i == SCE_NET_IFHANDLE_MAX) {
        pspSetK1(oldK1);
        return;
    }

    dropCount = sceNetConsistentGetValue(1);
    if (dropCount != 0 && (m->m_flags & M_ADHOC_AUTH) && g_startCount++ % dropCount != 0) {
        sceNetMFreem(m);
        pspSetK1(oldK1);
        return;
    }

    intr = sceKernelCpuSuspendIntr();
    IF_ENQUEUE(&handle->sendQueue, m);
    sceKernelCpuResumeIntr(intr);
    handle->start(handle);

    pspSetK1(oldK1);
}

/* Subroutine sceNetIfhandleIfIoctl - Address 0x000001CC */
void sceNetIfhandleIfIoctl(SceNetIfnet *ifp, s32 cmd, void *data)
{
    s32 oldK1 = pspShiftK1();
    SceNetIfHandle *handle;
    void *ptrs[2];
    void **args = data;
    s32 i;

    if (ifp == NULL || !pspK1PtrOk(ifp) || data == NULL || !pspK1PtrOk(data)) {
        pspSetK1(oldK1);
        return;
    }

    FIND_IFP(handle, i, ifp);
    if (i == SCE_NET_IFHANDLE_MAX) {
        pspSetK1(oldK1);
        return;
    }

    /* The commands differ in where data has pointers. */
    ptrs[0] = NULL;
    ptrs[1] = NULL;
    switch (cmd) {
    case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07:
    case 0x38: case 0x39: case 0x3A: case 0x3B: case 0x3C: case 0x3D:
    case 0x42: case 0x43: case 0x45: case 0x46: case 0x64:
        break;
    case 0x32: case 0x33: case 0x35: case 0x36: case 0x37: case 0x40: case 0x41: case 0x47:
        ptrs[0] = args[4];
        break;
    case 0x34:
        ptrs[0] = args[4];
        ptrs[1] = args[6];
        break;
    case 0x3E: case 0x3F:
        ptrs[0] = args[6];
        break;
    case 0x44:
        ptrs[0] = args[4];
        ptrs[1] = args[5];
        break;
    default:
        data = NULL;
        break;
    }

    if ((ptrs[0] != NULL && !pspK1PtrOk(ptrs[0])) || (ptrs[1] != NULL && !pspK1PtrOk(ptrs[1]))) {
        pspSetK1(oldK1);
        return;
    }
    handle->ioctl(handle, cmd, data, ptrs);

    pspSetK1(oldK1);
}

/* Subroutine sceNetFlagIfEvent - Address 0x000002F8 */
void sceNetFlagIfEvent(SceNetIfHandle *handle, s32 event, s32 arg)
{
    SceNetIfEvent *newEvent = NULL;
    SceNetIfnet *ifp;
    s32 intr;

    if (handle == NULL)
        return;

    ifp = handle->ifp;
    intr = sceKernelCpuSuspendIntr();
    if (ifp->eventFlag != 0 && ifp->eventFlagBits != 0) {
        newEvent = sceNetMallocInternal(sizeof(SceNetIfEvent));
        if (newEvent != NULL) {
            newEvent->event = event;
            newEvent->arg = arg;
            /* TAILQ_INSERT_TAIL */
            newEvent->next = NULL;
            newEvent->prev = ifp->eventTail;
            *ifp->eventTail = newEvent;
            ifp->eventTail = &newEvent->next;
        }
    }
    sceKernelCpuResumeIntr(intr);
    if (newEvent != NULL)
        sceKernelSetEventFlag(ifp->eventFlag, ifp->eventFlagBits);
}

/* Subroutine sceNetIfDequeue - Address 0x000003B4 */
struct mbuf *sceNetIfDequeue(SceNetIfHandle *handle)
{
    struct mbuf *m;
    s32 intr;

    if (handle == NULL)
        return NULL;

again:
    intr = sceKernelCpuSuspendIntr();
    IF_DEQUEUE(&handle->sendQueue, m);
    sceKernelCpuResumeIntr(intr);
    sceKernelSetEventFlag(g_eventFlag, SCE_NET_IFHANDLE_EVENT_SENT);

    if (m != NULL && (m->m_flags & M_ADHOC_AUTH)) {
        if (g_authEnabled <= 0 || g_authSending(m) < 0) {
            sceNetMFreem(m);
            goto again;
        }
    }

    if (sceWlanDrv_driver_2519EAA7() > 0) {
        sceNetMFreem(m);
        m = NULL;
    }
    return m;
}

/* Subroutine sceNetIfhandleInit - Address 0x0000049C */
s32 sceNetIfhandleInit(SceUID eventFlag)
{
    s32 oldK1 = pspShiftK1();
    SceSysmemUidCB *cb;
    s32 i;

    /* For a user mode caller, attribute 2 of the event flag must be set. */
    if (sceKernelGetUIDcontrolBlock(eventFlag, &cb) != 0 || (pspK1IsUserMode() ? cb->attr & 2 : 2) == 0) {
        pspSetK1(oldK1);
        return SCE_NET_ERROR_INVALID_ARG;
    }

    g_eventFlag = eventFlag;
    for (i = 0; i < SCE_NET_IFHANDLE_MAX; i++)
        g_handles[i] = NULL;
    g_recvQueue.head = NULL;
    g_recvQueue.tail = NULL;
    g_recvQueue.len = 0;
    g_recvQueue.maxLen = 0;
    g_recvQueue.drops = 0;
    sceNetConsistentInit();

    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceNetIfhandleGetAttachEther - Address 0x0000055C */
s32 sceNetIfhandleGetAttachEther(SceNetIfnet **ifp, SceUID *sema)
{
    return getAttach(ifp, sema);
}

/* Subroutine sceNetIfhandleGetDetachEther - Address 0x00000578 */
s32 sceNetIfhandleGetDetachEther(SceNetIfnet **ifp, SceUID *sema)
{
    return getDetach(ifp, sema);
}

/* Subroutine sceNetIfhandleIfUp - Address 0x00000594 */
void sceNetIfhandleIfUp(SceNetIfnet *ifp)
{
    s32 oldK1 = pspShiftK1();
    SceNetIfHandle *handle;
    s32 i;

    if (ifp != NULL && pspK1PtrOk(ifp)) {
        FIND_IFP(handle, i, ifp);
        if (i != SCE_NET_IFHANDLE_MAX)
            handle->up(handle);
    }

    pspSetK1(oldK1);
}

/* Subroutine sceNetIfhandleIfDown - Address 0x00000620 */
void sceNetIfhandleIfDown(SceNetIfnet *ifp)
{
    s32 oldK1 = pspShiftK1();
    SceNetIfHandle *handle;
    s32 i;

    if (ifp != NULL && pspK1PtrOk(ifp)) {
        FIND_IFP(handle, i, ifp);
        if (i != SCE_NET_IFHANDLE_MAX)
            handle->down(handle);
    }

    pspSetK1(oldK1);
}

/* Subroutine sceNetIfhandleIfDequeue - Address 0x000006AC */
struct mbuf *sceNetIfhandleIfDequeue(void)
{
    s32 oldK1 = pspShiftK1();
    struct mbuf *m;
    s32 intr;

    intr = sceKernelCpuSuspendIntr();
    IF_DEQUEUE(&g_recvQueue, m);
    sceKernelCpuResumeIntr(intr);

    pspSetK1(oldK1);
    return m;
}

/* Subroutine sceNetIfhandleSignalSema - Address 0x00000720 */
s32 sceNetIfhandleSignalSema(SceUID sema, s32 signal)
{
    s32 oldK1 = pspShiftK1();
    s32 ret = SCE_NET_ERROR_INVALID_ARG;

    if (isOurSema(sema) == SCE_TRUE)
        ret = sceKernelSignalSema(sema, signal);

    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNetIfhandleWaitSema - Address 0x000007DC */
s32 sceNetIfhandleWaitSema(SceUID sema, s32 signal, u32 *timeout)
{
    s32 oldK1 = pspShiftK1();
    s32 ret = SCE_NET_ERROR_INVALID_ARG;

    if (pspK1PtrOk(timeout) && isOurSema(sema) == SCE_TRUE)
        ret = sceKernelWaitSema(sema, signal, timeout);

    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNetIfhandlePollSema - Address 0x000008AC */
s32 sceNetIfhandlePollSema(SceUID sema, s32 signal)
{
    s32 oldK1 = pspShiftK1();
    s32 ret = SCE_NET_ERROR_INVALID_ARG;

    if (isOurSema(sema) == SCE_TRUE)
        ret = sceKernelPollSema(sema, signal);

    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNetCreateIfhandleEther - Address 0x00000968 */
s32 sceNetCreateIfhandleEther(SceNetIfHandle *handle)
{
    return createHandle(handle, IFNET_SIZE_ETHER);
}

/* Subroutine sceNetDestroyIfhandleEther - Address 0x00000984 */
s32 sceNetDestroyIfhandleEther(SceNetIfHandle *handle)
{
    SceNetIfnet *ifp;
    s32 i;

    if (handle == NULL)
        return SCE_ERROR_INVALID_POINTER;

    i = findHandle(handle);
    if (i == SCE_NET_IFHANDLE_MAX)
        return SCE_ERROR_NOT_FOUND;

    ifp = handle->ifp;
    sceKernelDeleteSema(ifp->ioctlSema);
    sceKernelDeleteSema(ifp->ioctlOkSema);
    sceNetFreeInternal(handle->ifp);
    g_handles[i] = NULL;
    return 0;
}

/* Subroutine sceNetAttachIfhandleEther - Address 0x00000A34 */
s32 sceNetAttachIfhandleEther(SceNetIfHandle *handle, const SceNetIfEtherAddr *addr, const char *name)
{
    if (handle == NULL || addr == NULL || name == NULL)
        return SCE_ERROR_INVALID_POINTER;
    return attachHandle(handle, addr, name, SCE_NET_IFHANDLE_EVENT_ATTACH_ETHER);
}

/* Subroutine sceNetDetachIfhandleEther - Address 0x00000A78 */
s32 sceNetDetachIfhandleEther(SceNetIfHandle *handle)
{
    return detachHandle(handle, SCE_NET_IFHANDLE_EVENT_DETACH_ETHER);
}

/* Subroutine sceNetSendIfEvent - Address 0x00000A94 */
void sceNetSendIfEvent(SceNetIfHandle *handle, s32 unused __attribute__((unused)), s32 result)
{
    if (handle != NULL) {
        handle->ifp->ioctlResult = result;
        sceKernelSignalSema(handle->ifp->ioctlSema, 1);
    }
}

/* Subroutine sceNetIfEnqueue - Address 0x00000AC0 */
void sceNetIfEnqueue(SceNetIfHandle *handle, struct mbuf *m)
{
    enqueue(handle, m, IFT_ETHER);
}

/* Subroutine sceNetIfEnqueuePpp - Address 0x00000ADC */
void sceNetIfEnqueuePpp(SceNetIfHandle *handle, struct mbuf *m)
{
    enqueue(handle, m, IFT_PPP);
}

/* Subroutine sceNetIfPrepend - Address 0x00000AF8 */
void sceNetIfPrepend(SceNetIfHandle *handle, struct mbuf *m)
{
    s32 intr;

    if (handle != NULL) {
        intr = sceKernelCpuSuspendIntr();
        IF_PREPEND(&handle->sendQueue, m);
        sceKernelCpuResumeIntr(intr);
    }
}

/* Subroutine sceNetSetIfhandleOpt - Address 0x00000B5C */
s32 sceNetSetIfhandleOpt(SceNetIfHandle *handle, void *driverData)
{
    if (handle == NULL)
        return SCE_ERROR_INVALID_POINTER;
    handle->driverData = driverData;
    return 0;
}

/* Subroutine sceNetGetIfhandleOpt - Address 0x00000B78 */
void *sceNetGetIfhandleOpt(SceNetIfHandle *handle)
{
    if (handle == NULL)
        return NULL;
    return handle->driverData;
}

/* Subroutine _sce_pspnet_ifhandle_start_of_adhoc_auth_module_in_ifhandle - Address 0x00000B8C */
s32 _sce_pspnet_ifhandle_start_of_adhoc_auth_module_in_ifhandle(SceNetAdhocAuthHook received,
                                                                SceNetAdhocAuthHook sending,
                                                                SceNetAdhocAuthHook control)
{
    s32 intr = sceKernelCpuSuspendIntr();

    g_authReceived = received;
    g_authSending = sending;
    g_authControl = control;
    g_authEnabled = 1;
    sceKernelCpuResumeIntr(intr);
    return 0;
}

/* Subroutine _sce_pspnet_ifhandle_stop_of_adhoc_auth_module_in_ifhandle - Address 0x00000BF8 */
s32 _sce_pspnet_ifhandle_stop_of_adhoc_auth_module_in_ifhandle(void)
{
    s32 intr = sceKernelCpuSuspendIntr();

    g_authEnabled = 0;
    g_authReceived = NULL;
    g_authSending = NULL;
    g_authControl = NULL;
    sceKernelCpuResumeIntr(intr);
    return 0;
}

/* Subroutine _sce_pspnet_ifhandle_by_name - Address 0x00000C40 */
SceNetIfHandle *_sce_pspnet_ifhandle_by_name(const char *name)
{
    s32 i;

    for (i = 0; i < SCE_NET_IFHANDLE_MAX; i++) {
        if (g_handles[i] != NULL && g_handles[i]->ifp != NULL && strcmp(g_handles[i]->ifp->name, name) == 0)
            return g_handles[i];
    }
    return NULL;
}

/* Subroutine _sce_pspnet_ifhandle_mac_addr - Address 0x00000CC0 */
s32 _sce_pspnet_ifhandle_mac_addr(SceNetIfHandle *handle, SceNetIfEtherAddr *addr)
{
    s32 i;

    for (i = 0; i < SCE_NET_IFHANDLE_MAX; i++) {
        if (g_handles[i] == handle) {
            *addr = g_handles[i]->ifp->etherAddr;
            return 0;
        }
    }
    return SCE_ERROR_NOT_FOUND;
}

/* Subroutine sceNetGetDropRate - Address 0x00000D24 */
s32 sceNetGetDropRate(u32 *dropRate, u32 *dropDuration)
{
    s32 oldK1 = pspShiftK1();
    s32 ret = SCE_NET_ERROR_INVALID_ARG;

    if (dropRate != NULL && pspK1PtrOk(dropRate) && dropDuration != NULL && pspK1PtrOk(dropDuration))
        ret = sceWlanDrv_driver_B6A9700D(dropRate, dropDuration);

    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNetSetDropRate - Address 0x00000D8C */
s32 sceNetSetDropRate(u32 dropRate, u32 dropDuration)
{
    s32 oldK1 = pspShiftK1();
    s32 ret = sceWlanDrv_driver_325F7172(dropRate, dropDuration);

    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceNetIfhandleGetAttachPpp - Address 0x00000DB8 */
s32 sceNetIfhandleGetAttachPpp(SceNetIfnet **ifp, SceUID *sema)
{
    return getAttach(ifp, sema);
}

/* Subroutine sceNetIfhandleGetDetachPpp - Address 0x00000DD4 */
s32 sceNetIfhandleGetDetachPpp(SceNetIfnet **ifp, SceUID *sema)
{
    return getDetach(ifp, sema);
}

/* Subroutine sceNetCreateIfhandlePpp - Address 0x00000DF0 */
s32 sceNetCreateIfhandlePpp(SceNetIfHandle *handle)
{
    return createHandle(handle, IFNET_SIZE_PPP);
}

/* Subroutine sceNetDestroyIfhandlePpp - Address 0x00000E0C */
s32 sceNetDestroyIfhandlePpp(SceNetIfHandle *handle)
{
    SceNetIfnet *ifp;
    s32 i;

    if (handle == NULL)
        return SCE_ERROR_INVALID_POINTER;

    i = findHandle(handle);
    if (i == SCE_NET_IFHANDLE_MAX)
        return SCE_ERROR_NOT_FOUND;

    ifp = handle->ifp;
    sceKernelDeleteSema(ifp->ioctlSema);
    sceKernelDeleteSema(ifp->ioctlOkSema);
    sceNetFreeInternal(handle->ifp);
    g_handles[i] = NULL;
    return 0;
}

/* Subroutine sceNetAttachIfhandlePpp - Address 0x00000EBC */
s32 sceNetAttachIfhandlePpp(SceNetIfHandle *handle, const char *name)
{
    if (handle == NULL || name == NULL)
        return SCE_ERROR_INVALID_POINTER;
    return attachHandle(handle, NULL, name, SCE_NET_IFHANDLE_EVENT_ATTACH_PPP);
}

/* Subroutine sceNetDetachIfhandlePpp - Address 0x00000EFC */
s32 sceNetDetachIfhandlePpp(SceNetIfHandle *handle)
{
    return detachHandle(handle, SCE_NET_IFHANDLE_EVENT_DETACH_PPP);
}

/* Subroutine getAttach - Address 0x00000F18 */
static s32 getAttach(SceNetIfnet **ifp, SceUID *sema)
{
    s32 oldK1 = pspShiftK1();

    if (ifp == NULL || !pspK1PtrOk(ifp) || sema == NULL || !pspK1PtrOk(sema)) {
        pspSetK1(oldK1);
        return SCE_NET_ERROR_INVALID_ARG;
    }
    if (g_attachIfp == NULL) {
        pspSetK1(oldK1);
        return SCE_NET_ERROR_NO_REQUEST;
    }
    *ifp = g_attachIfp;
    *sema = g_attachSema;

    pspSetK1(oldK1);
    return 0;
}

/* Subroutine getDetach - Address 0x00000F80 */
static s32 getDetach(SceNetIfnet **ifp, SceUID *sema)
{
    s32 oldK1 = pspShiftK1();

    if (ifp == NULL || !pspK1PtrOk(ifp) || sema == NULL || !pspK1PtrOk(sema)) {
        pspSetK1(oldK1);
        return SCE_NET_ERROR_INVALID_ARG;
    }
    if (g_detachIfp == NULL) {
        pspSetK1(oldK1);
        return SCE_NET_ERROR_NO_REQUEST;
    }
    *ifp = g_detachIfp;
    *sema = g_detachSema;

    pspSetK1(oldK1);
    return 0;
}

/* Subroutine createHandle - Address 0x00000FE8 */
static s32 createHandle(SceNetIfHandle *handle, SceSize size)
{
    SceNetIfnet *ifp;
    SceUID sema;
    s32 i;

    if (handle == NULL)
        return SCE_ERROR_INVALID_POINTER;

    for (i = 0; i < SCE_NET_IFHANDLE_MAX; i++) {
        if (g_handles[i] == NULL)
            break;
    }
    if (i == SCE_NET_IFHANDLE_MAX)
        return SCE_ERROR_OUT_OF_MEMORY;

    handle->ifp = sceNetMallocInternal(size);
    if (handle->ifp == NULL)
        return SCE_ERROR_OUT_OF_MEMORY;
    memset(handle->ifp, 0, size);

    ifp = handle->ifp;
    sema = sceKernelCreateSema("SceNetIoctlSema", 7, 0, 255, NULL);
    if (sema >= 0) {
        ifp->ioctlSema = sema;
        sema = sceKernelCreateSema("SceNetIoctlOKSema", 7, 1, 1, NULL);
        if (sema >= 0) {
            ifp->ioctlOkSema = sema;
            g_handles[i] = handle;
            return 0;
        }
        sceKernelDeleteSema(ifp->ioctlSema);
    }
    sceNetFreeInternal(handle->ifp);
    return sema;
}

/* Subroutine attachHandle - Address 0x0000111C */
static s32 attachHandle(SceNetIfHandle *handle, const SceNetIfEtherAddr *addr, const char *name, u32 event)
{
    SceNetIfnet *ifp;
    SceUID sema;
    s32 ret;

    if (g_attachIfp != NULL)
        return SCE_ERROR_BUSY;
    if (findHandle(handle) == SCE_NET_IFHANDLE_MAX)
        return SCE_ERROR_NOT_FOUND;

    ifp = handle->ifp;
    handle->sendQueue.head = NULL;
    handle->sendQueue.tail = NULL;
    handle->sendQueue.len = 0;
    handle->sendQueue.maxLen = 0;
    handle->sendQueue.drops = 0;
    strncpy(ifp->name, name, SCE_NET_IFHANDLE_NAME_SIZE);
    if (addr != NULL)
        ifp->etherAddr = *addr;

    sema = sceKernelCreateSema("SceNetAttachIfhandle", 3, 0, 1, NULL);
    if (sema < 0)
        return sema;

    g_attachIfp = ifp;
    g_attachSema = sema;
    ret = sceKernelSetEventFlag(g_eventFlag, event);
    if (ret >= 0)
        ret = sceKernelWaitSema(sema, 1, NULL);
    sceKernelDeleteSema(sema);
    g_attachSema = 0;
    g_attachIfp = NULL;
    return ret;
}

/* Subroutine detachHandle - Address 0x0000127C */
static s32 detachHandle(SceNetIfHandle *handle, u32 event)
{
    SceNetIfQueue queue;
    struct mbuf *m;
    SceNetIfnet *ifp;
    SceUID sema;
    s32 intr;
    s32 ret;

    if (handle == NULL)
        return SCE_ERROR_INVALID_POINTER;
    if (g_detachIfp != NULL)
        return SCE_ERROR_BUSY;
    if (findHandle(handle) == SCE_NET_IFHANDLE_MAX)
        return SCE_ERROR_NOT_FOUND;
    ifp = handle->ifp;

    /* Remove the packets of this interface from the receive queue. */
    queue.head = NULL;
    queue.tail = NULL;
    queue.len = 0;
    queue.maxLen = 0;
    queue.drops = 0;
    for (;;) {
        intr = sceKernelCpuSuspendIntr();
        IF_DEQUEUE(&g_recvQueue, m);
        sceKernelCpuResumeIntr(intr);
        if (m == NULL)
            break;
        if (m->m_pkthdr.rcvif == ifp)
            sceNetMFreem(m);
        else
            IF_ENQUEUE(&queue, m);
    }
    for (;;) {
        IF_DEQUEUE(&queue, m);
        if (m == NULL)
            break;
        intr = sceKernelCpuSuspendIntr();
        IF_ENQUEUE(&g_recvQueue, m);
        sceKernelCpuResumeIntr(intr);
    }

    sema = sceKernelCreateSema("SceNetDetachIfhandle", 3, 0, 1, NULL);
    if (sema < 0)
        return sema;

    g_detachIfp = ifp;
    g_detachSema = sema;
    ret = sceKernelSetEventFlag(g_eventFlag, event);
    if (ret >= 0) {
        ret = sceKernelWaitSema(sema, 1, NULL);
        for (;;) {
            IF_DEQUEUE(&handle->sendQueue, m);
            if (m == NULL)
                break;
            sceNetMFreem(m);
        }
    }
    sceKernelDeleteSema(sema);
    g_detachSema = 0;
    g_detachIfp = NULL;
    return ret;
}

/* Subroutine enqueue - Address 0x000014E8 */
static void enqueue(SceNetIfHandle *handle, struct mbuf *m, s32 type)
{
    struct ether_header *eh;
    u16 etherType;
    u16 authType;
    s32 intr;

    if (handle == NULL)
        return;

    if (type == IFT_ETHER && sceWlanDrv_driver_2519EAA7() > 0)
        goto drop;

    m->m_pkthdr.rcvif = handle->ifp;
    if (type == IFT_ETHER) {
        eh = mtod(m, struct ether_header *);
        if ((s32)eh < 0)
            goto drop;

        etherType = ntohs(eh->ether_type);
        if (eh->ether_dhost[0] & 1) {
            if (memcmp(g_etherBroadcastAddr, eh->ether_dhost, ETHER_ADDR_LEN) == 0)
                m->m_flags |= M_BCAST;
            else
                m->m_flags |= M_MCAST;
        }

        if (etherType == ETHERTYPE_ADHOC_AUTH) {
            if (m->m_pkthdr.len < (s32)(ETHER_HDR_LEN + sizeof(authType)))
                goto drop;
            sceNetMCopydata(m, ETHER_HDR_LEN, sizeof(authType), (u8 *)&authType);
            switch (ntohs(authType)) {
            case ADHOC_AUTH_CONTROL:
                if (g_authEnabled > 0 && g_authControl(m) >= 0)
                    return;
                goto drop;
            case ADHOC_AUTH_DATA:
                if (m->m_pkthdr.len < ADHOC_AUTH_DATA_MIN || g_authEnabled <= 0 || g_authReceived(m) < 0)
                    goto drop;
                break;
            default:
                goto drop;
            }
        }
    }

    intr = sceKernelCpuSuspendIntr();
    IF_ENQUEUE(&g_recvQueue, m);
    sceKernelCpuResumeIntr(intr);
    sceKernelSetEventFlag(g_eventFlag, SCE_NET_IFHANDLE_EVENT_RECEIVED);
    return;

drop:
    sceNetMFreem(m);
}

/* Subroutine _sce_pspnet_arch_malloc_init - Address 0x000016C8 */
s32 _sce_pspnet_arch_malloc_init(s32 partition, s32 size)
{
    s32 oldK1 = pspShiftK1();
    SceKernelModuleInfo info;
    SceUID modId;
    s32 ret;

    modId = sceKernelSearchModuleByName("sceNet_Library");
    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    ret = sceKernelQueryModuleInfo(modId, &info);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }

    /* Version 1.1 passes only the size. */
    if (info.version[0] == 1 && info.version[1] == 1) {
        size = partition;
        partition = 2;
    }
    if (partition != 2 && partition != 5) {
        pspSetK1(oldK1);
        return SCE_NET_CORE_ERROR_INVALID_ARG;
    }

    ret = sceKernelCreateVpl("SceNet", partition, 1, size, NULL);
    if (ret >= 0) {
        g_vpl = ret;
        g_maxUsed = 0;
    }

    pspSetK1(oldK1);
    return ret;
}

/* Subroutine _sce_pspnet_arch_malloc_term - Address 0x000017C0 */
s32 _sce_pspnet_arch_malloc_term(void)
{
    s32 oldK1 = pspShiftK1();

    if (g_vpl > 0) {
        sceKernelDeleteVpl(g_vpl);
        g_vpl = -1;
    }

    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceNetGetMallocStatInternal - Address 0x00001814 */
s32 sceNetGetMallocStatInternal(SceNetIfMallocStat *stat)
{
    s32 oldK1 = pspShiftK1();
    SceKernelVplInfo info;
    s32 ret;

    if (stat == NULL || !pspK1PtrOk(stat)) {
        pspSetK1(oldK1);
        return SCE_NET_CORE_ERROR_INVALID_ARG;
    }

    info.size = sizeof(info);
    ret = sceKernelReferVplStatus(g_vpl, &info);
    if (ret < 0) {
        pspSetK1(oldK1);
        return ret;
    }
    stat->poolSize = info.poolSize;
    stat->freeSize = info.freeSize;
    stat->maxUsed = g_maxUsed;

    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceNetMallocInternal - Address 0x000018B4 */
void *sceNetMallocInternal(SceSize size)
{
    s32 oldK1 = pspShiftK1();
    SceKernelVplInfo info;
    void *ptr;

    if (sceKernelTryAllocateVpl(g_vpl, size, &ptr) < 0) {
        pspSetK1(oldK1);
        return NULL;
    }

    info.size = sizeof(info);
    if (sceKernelReferVplStatus(g_vpl, &info) == 0)
        g_maxUsed = pspMax(g_maxUsed, info.poolSize - info.freeSize);

    pspSetK1(oldK1);
    return ptr;
}

/* Subroutine sceNetFreeInternal - Address 0x0000193C */
void sceNetFreeInternal(void *ptr)
{
    s32 oldK1 = pspShiftK1();
    s32 ret;

    if (ptr != NULL && pspK1PtrOk(ptr)) {
        ret = sceKernelFreeVpl(g_vpl, ptr);
        if (ret < 0)
            Kprintf("sceNetFree: invalid ptr 0x%p, ret = 0x%08x\n", ptr, ret);
    }

    pspSetK1(oldK1);
}

/* Subroutine sceNetConsistentInit - Address 0x000030AC */
void sceNetConsistentInit(void)
{
    s32 oldK1 = pspShiftK1();
    SceGameInfo *gameInfo;
    s32 discImage;
    u32 i;

    g_curGameParams = NULL;
    gameInfo = sceKernelGetGameInfo();
    if (gameInfo != NULL) {
        discImage = sceKernelInitDiscImage() != NULL;
        for (i = 0; i < sizeof(g_gameParams) / sizeof(g_gameParams[0]); i++) {
            if (strcmp((char *)gameInfo->param_product_string, g_gameParams[i].productId) == 0
                && ((g_gameParams[i].umd && !discImage) || (g_gameParams[i].discImage && discImage)))
                g_curGameParams = &g_gameParams[i];
        }
    }

    pspSetK1(oldK1);
}

/* Subroutine sceNetConsistentTerm - Address 0x00003178 */
void sceNetConsistentTerm(void)
{
    s32 oldK1 = pspShiftK1();

    g_curGameParams = NULL;
    pspSetK1(oldK1);
}

/* Subroutine sceNetConsistentGetValue - Address 0x00003190 */
s32 sceNetConsistentGetValue(s32 index)
{
    if (g_curGameParams != NULL && index >= 0 && index < 4)
        return g_curGameParams->params[index];
    return 0;
}

/* Subroutine module_start - Address 0x000031D0 */
s32 module_start(SceSize args __attribute__((unused)), const void *argp __attribute__((unused)))
{
    return 0;
}

/* Subroutine module_stop - Address 0x000031D8 */
s32 module_stop(SceSize args __attribute__((unused)), const void *argp __attribute__((unused)))
{
    return 0;
}
