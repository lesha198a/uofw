/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceNet_Library (pspnet.prx): initialization and the thread which handles the events of the interfaces.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet), checked against and corrected for the 6.60 module.
 */

#include "pspnet_int.h"

SCE_MODULE_INFO("sceNet_Library", SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 3);
SCE_SDK_VERSION(SDK_VERSION);

static s32 netintr_thread(SceSize args, void *argp);
static s32 netintr_init(s32 priority, SceUID partition, SceSize stackSize);
static void netintr_term(void);

/* Only its address is used, to find the memory partition of the module. */
static u32 g_memAnchor;

static SceUID g_netintrThid = -1;
static SceUID g_netintrEvf = -1;
static u32 g_netisrBits;

/* The hooks of pspnet_inet, pspnet_adhoc and the PPPoE code. */
static s32 g_ipHooked;
static s32 g_adhocHooked;
static s32 g_ipv6Hooked;
static s32 g_pppoeHooked;

static void (*g_ipIntr)(void);
static void (*g_arpIntr)(void);
static void (*g_ipv6Intr)(void);
static void (*g_pppoeIntr)(void);
static void (*g_adhocIntr)(void);
static void (*g_adhocSent)(struct ifnet *ifp);

/* Subroutine sceNetInit - Address 0x00002300 */
s32 sceNetInit(SceSize poolSize, s32 calloutPriority, SceSize calloutStack, s32 netintrPriority, SceSize netintrStack)
{
    SceUID partition;
    s32 ret;
    (void)calloutStack;
    (void)netintrStack;

    if (_sceKernelCheckThreadStack() < 976)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;

    net_prng_seed(sceKernelGetSystemTimeLow());
    ret = sceKernelQueryMemoryInfo(&g_memAnchor, &partition, NULL);
    if (ret >= 0) {
        ret = net_ifhandle_init(partition, poolSize);
        if (ret >= 0) {
            sceNetIfhandle_lib_0FB8AE0D();
            ret = callout_init(calloutPriority, partition, 4096);
            if (ret >= 0) {
                ret = spl_init();
                if (ret >= 0) {
                    ret = slpque_init();
                    if (ret >= 0) {
                        ret = threadlist_init();
                        if (ret >= 0) {
                            ret = netintr_init(netintrPriority, partition, 4096);
                            if (ret >= 0) {
                                ifinit();
                                bpf_init(8);
                                sceWlanDrv_lib_8D5F551B(0x20000);
                                return 0;
                            }
                        }
                    }
                }
            }
        }
    }

    netintr_term();
    threadlist_term();
    slpque_term();
    spl_term();
    callout_term();
    net_ifhandle_term();
    sceWlanDrv_lib_8D5F551B(0x10000);
    return ret;
}

/* Subroutine sceNetTerm - Address 0x0000245C */
s32 sceNetTerm(void)
{
    if (_sceKernelCheckThreadStack() < 1008)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    netintr_term();
    threadlist_term();
    slpque_term();
    spl_term();
    callout_term();
    net_ifhandle_term();
    sceWlanDrv_lib_8D5F551B(0x10000);
    return 0;
}

/* Subroutine netintr_thread - Address 0x000024C8 */
static s32 netintr_thread(SceSize args, void *argp)
{
    u32 bits;
    SceNetIfnet *drvIfp;
    SceUID sema;
    (void)args;
    (void)argp;

    for (;;) {
        sceKernelWaitEventFlag(g_netintrEvf, 0xFFFFFFFFu, 17, &bits, NULL);
        s32 s = _sce_pspnet_spllock();

        if (bits & SCE_NET_IFHANDLE_EVENT_ATTACH_ETHER) {
            if (sceNetIfhandleGetAttachEther(&drvIfp, &sema) == 0) {
                struct ifnet *ifp = (struct ifnet *)drvIfp;
                ifp->if_start = ether_start;
                ifp->if_ioctl = ether_ioctl;
                ifp->if_flags = 0x8822;
                ifp->if_ev_tail = &ifp->if_ev_head;
                ifp->if_drv_up = sceNetIfhandleIfUp;
                ifp->if_drv_down = sceNetIfhandleIfDown;
                ifp->if_drv_ioctl = sceNetIfhandleIfIoctl;
                ifp->if_ev_head = NULL;
                _sce_pspnet_if_attach(ifp);
                ether_ifattach(ifp, ifp->if_enaddr);
                bpf_attach(&ifp->if_bpf, ifp, 1, 14);
                sceKernelSignalSema(sema, 1);
            }
        }

        if (bits & SCE_NET_IFHANDLE_EVENT_DETACH_ETHER) {
            if (sceNetIfhandleGetDetachEther(&drvIfp, &sema) == 0) {
                struct ifnet *ifp = (struct ifnet *)drvIfp;
                bpf_detach(ifp);
                ether_ifdetach(ifp);
                _sce_pspnet_if_detach(ifp);
                if (g_adhocHooked > 0)
                    g_adhocSent(ifp);
                if_free_events(ifp);
                sceKernelSignalSema(sema, 1);
            }
        }

        if (bits & SCE_NET_IFHANDLE_EVENT_RECEIVED) {
            for (;;) {
                struct mbuf *m = sceNetIfhandleIfDequeue();
                if (m == NULL)
                    break;
                struct ifnet *ifp = m->m_pkthdr.rcvif;
                if (ifp == NULL)
                    break;
                if (ifp->if_bpf != NULL)
                    bpf_mtap(ifp->if_bpf, m);
                ifp->if_input(ifp, m);
            }
        }

        if ((bits & SCE_NET_IFHANDLE_EVENT_SENT) && g_adhocHooked > 0) {
            struct ifnet *ifp = g_ifnet.tqh_first;
            while (ifp != NULL) {
                g_adhocSent(ifp);
                ifp = ifp->if_next;
            }
        }

        if (bits & SCE_NET_IFHANDLE_EVENT_ATTACH_PPP) {
            if (sceNetIfhandleGetAttachPpp(&drvIfp, &sema) == 0) {
                struct ifnet *ifp = (struct ifnet *)drvIfp;
                ifp->if_ev_tail = &ifp->if_ev_head;
                ifp->if_drv_up = sceNetIfhandleIfUp;
                ifp->if_drv_down = sceNetIfhandleIfDown;
                ifp->if_drv_ioctl = sceNetIfhandleIfIoctl;
                ifp->if_ev_head = NULL;
                _sce_pspnet_if_attach(ifp);
                ppp_attach(ifp);
                bpf_attach(&ifp->if_bpf, ifp, 0, 0);
                sceKernelSignalSema(sema, 1);
            }
        }

        if (bits & SCE_NET_IFHANDLE_EVENT_DETACH_PPP) {
            if (sceNetIfhandleGetDetachPpp(&drvIfp, &sema) == 0) {
                struct ifnet *ifp = (struct ifnet *)drvIfp;
                bpf_detach(ifp);
                ppp_detach(ifp);
                _sce_pspnet_if_detach(ifp);
                if_free_events(ifp);
                sceKernelSignalSema(sema, 1);
            }
        }

        /* The same variable as the event bits: a failed wait sees the pending netisrs again. */
        bits = g_netisrBits;
        if (g_ipHooked > 0) {
            if (bits & (1 << NETISR_IP)) {
                g_netisrBits &= ~(1 << NETISR_IP);
                g_ipIntr();
            }
            if (bits & (1 << NETISR_ARP)) {
                g_netisrBits &= ~(1 << NETISR_ARP);
                g_arpIntr();
            }
        }
        if (g_pppoeHooked > 0 && (bits & (1 << NETISR_PPPOE))) {
            g_netisrBits &= ~(1 << NETISR_PPPOE);
            g_pppoeIntr();
        }
        if (g_adhocHooked > 0 && (bits & (1 << NETISR_EAPOL))) {
            g_netisrBits &= ~(1 << NETISR_EAPOL);
            g_adhocIntr();
        }

        _sce_pspnet_splunlock(s);
    }
    return 0;
}

/* Subroutine netintr_init - Address 0x00002944 */
static s32 netintr_init(s32 priority, SceUID partition, SceSize stackSize)
{
    SceKernelThreadOptParam opt;
    s32 ret;

    g_netisrBits = 0;
    ret = sceKernelCreateEventFlag("SceNetNetintr", 0, 0, NULL);
    if (ret >= 0) {
        g_netintrEvf = ret;
        opt.size = sizeof(opt);
        opt.stackMpid = partition;
        ret = sceKernelCreateThread("SceNetNetintr", netintr_thread, priority, stackSize, 0, &opt);
        if (ret >= 0) {
            g_netintrThid = ret;
            ret = sceKernelStartThread(g_netintrThid, 0, NULL);
            if (ret >= 0) {
                sceNetIfhandleInit(g_netintrEvf);
                return 0;
            }
        }
    }

    if (g_netintrThid >= 0) {
        sceKernelTerminateThread(g_netintrThid);
        sceKernelDeleteThread(g_netintrThid);
    }
    g_netintrThid = -1;
    if (g_netintrEvf >= 0)
        sceKernelDeleteEventFlag(g_netintrEvf);
    g_netintrEvf = -1;
    sceNetIfhandleTerm();
    return ret;
}

/* Subroutine _sce_pspnet_schednetintr - Address 0x00002A7C */
void _sce_pspnet_schednetintr(s32 isr)
{
    g_netisrBits |= (1u << isr);
}

/* Subroutine _sce_pspnet_schednetintr_with_evf - Address 0x00002A98 */
s32 _sce_pspnet_schednetintr_with_evf(s32 isr)
{
    g_netisrBits |= (1u << isr);
    return sceKernelSetEventFlag(g_netintrEvf, NETINTR_EVENT_ISR);
}

/* Subroutine netintr_term - Address 0x00002AD8 */
static void netintr_term(void)
{
    if (g_netintrThid >= 0) {
        sceKernelTerminateThread(g_netintrThid);
        sceKernelDeleteThread(g_netintrThid);
    }
    g_netintrThid = -1;
    if (g_netintrEvf >= 0)
        sceKernelDeleteEventFlag(g_netintrEvf);
    g_netintrEvf = -1;
    sceNetIfhandleTerm();
}

/* Subroutine _sce_pspnet_start_of_inet_module_in_netintr - Address 0x00002B4C */
s32 _sce_pspnet_start_of_inet_module_in_netintr(void (*ip_fn)(void), void (*arp_fn)(void))
{
    g_ipIntr = ip_fn;
    g_arpIntr = arp_fn;
    g_ipHooked = 1;
    return 0;
}

/* Subroutine _sce_pspnet_stop_of_inet_module_in_netintr - Address 0x00002B70 */
s32 _sce_pspnet_stop_of_inet_module_in_netintr(void)
{
    g_ipHooked = 0;
    g_ipIntr = NULL;
    g_arpIntr = NULL;
    return 0;
}

/* Subroutine _sce_pspnet_start_of_ipv6_module_in_netintr - Address 0x00002B90 */
s32 _sce_pspnet_start_of_ipv6_module_in_netintr(void (*fn)(void))
{
    g_ipv6Intr = fn;
    g_ipv6Hooked = 1;
    return 0;
}

/* Subroutine _sce_pspnet_stop_of_ipv6_module_in_netintr - Address 0x00002BAC */
s32 _sce_pspnet_stop_of_ipv6_module_in_netintr(void)
{
    g_ipv6Hooked = 0;
    g_ipv6Intr = NULL;
    return 0;
}

/* Subroutine _sce_pspnet_start_of_pppoe_module_in_netintr - Address 0x00002BC4 */
s32 _sce_pspnet_start_of_pppoe_module_in_netintr(void (*fn)(void))
{
    g_pppoeIntr = fn;
    g_pppoeHooked = 1;
    return 0;
}

/* Subroutine _sce_pspnet_stop_of_pppoe_module_in_netintr - Address 0x00002BE0 */
s32 _sce_pspnet_stop_of_pppoe_module_in_netintr(void)
{
    g_pppoeHooked = 0;
    g_pppoeIntr = NULL;
    return 0;
}

/* Subroutine _sce_pspnet_start_of_adhoc_module_in_netintr - Address 0x00002BF8 */
s32 _sce_pspnet_start_of_adhoc_module_in_netintr(void (*intr_fn)(void), void (*updown_cb)(struct ifnet *))
{
    g_adhocIntr = intr_fn;
    g_adhocSent = updown_cb;
    g_adhocHooked = 1;
    return 0;
}

/* Subroutine _sce_pspnet_stop_of_adhoc_module_in_netintr - Address 0x00002C1C */
s32 _sce_pspnet_stop_of_adhoc_module_in_netintr(void)
{
    g_adhocHooked = 0;
    g_adhocIntr = NULL;
    g_adhocSent = NULL;
    return 0;
}
