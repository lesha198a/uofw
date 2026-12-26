/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * The PPP interfaces.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet), checked against and corrected for the 6.60 module.
 */

#include "pspnet_int.h"

/* The link parameters given to the driver. */
struct ppp_sync {
    u32 tx_accm_ctl; /* 0 */
    u32 rx_accm_ctl; /* 4 */
    u32 drv_cfg[4]; /* 8 */
    u32 xaccm[8]; /* 24 */
    u32 raccm; /* 56 */
}; /* size: 60 */

static s32 ppp_ioctl(struct ifnet *ifp, u32 cmd, void *req_ptr);
static s32 ppp_output(struct ifnet *ifp, struct mbuf *mbuf, struct sockaddr *dst, struct rtentry *rt);
static void ppp_input(struct ifnet *ifp, struct mbuf *mbuf);
static void ppp_start(struct ifnet *ifp);
static void ppp_sync_to_drv(struct ppp_softc *sc);
static void ppp_sync_from_drv(struct ppp_softc *sc);

/* The PPP functions of pspnet_inet (if_spppsubr.c), registered while it is loaded. */
static void (*g_pppAttach)(struct ifnet *ifp);
static void (*g_pppDetach)(struct ifnet *ifp);
static s32 (*g_pppOutput)(struct ifnet *ifp, struct mbuf *mbuf, struct sockaddr *dst, struct rtentry *rt);
static void (*g_pppInput)(struct ifnet *ifp, struct mbuf *mbuf);
static s32 (*g_pppIoctl)(struct ifnet *ifp, u32 cmd, void *data);
static struct mbuf *(*g_pppDequeue)(struct ifnet *ifp);
static s32 g_pppHooked;

/* Subroutine ppp_ioctl - Address 0x00008168 */
static s32 ppp_ioctl(struct ifnet *ifp, u32 cmd, void *req_ptr)
{
    struct ppp_softc *sc = (struct ppp_softc *)ifp->if_softc;
    struct ifreq *ifr = (struct ifreq *)req_ptr;

    switch (cmd) {
    case 0x80206986u: {
        void (*fn)(struct ppp_softc *) = ifr->ifr_value ? sc->sc_start_link : sc->sc_stop_link;
        fn(sc);
        return 0;
    }
    case 0x80146983u:
        sc->sc_xaccm[0] = ifr->ifr_value;
        return 0;
    case 0x80146985u:
        sc->sc_raccm_cfg = ifr->ifr_value;
        return 0;
    case 0xC0146982u:
        ifr->ifr_value = sc->sc_xaccm[0];
        return 0;
    case 0xC0146984u:
        ifr->ifr_value = sc->sc_raccm_cfg;
        return 0;
    default:
        break;
    }

    s32 err = 95;
    if (g_pppHooked > 0)
        err = g_pppIoctl(ifp, cmd, req_ptr);
    if (err == 0) {
        if (cmd == 0x80206931u) {
            ifp->if_ioctl_pending++;
            sceNetIfhandleIfIoctl((SceNetIfnet *)ifp, 2, req_ptr);
        } else if (cmd == 0x80206932u) {
            ifp->if_ioctl_pending++;
            sceNetIfhandleIfIoctl((SceNetIfnet *)ifp, 3, req_ptr);
        }
    }
    return err;
}

/* Subroutine ppp_attach - Address 0x000082D8 */
void ppp_attach(struct ifnet *ifp)
{
    struct ppp_softc *sc = (struct ppp_softc *)ifp;
    ifp->if_data.ifi_type = 23;
    ifp->if_data.ifi_hdrlen = 4;
    ifp->if_data.ifi_mtu = 1500;
    ifp->if_flags = 0x8010;
    ifp->if_output = ppp_output;
    ifp->if_input = ppp_input;
    ifp->if_start = ppp_start;
    ifp->if_ioctl = ppp_ioctl;
    sc->sc_flags |= 1;
    sc->sc_sync_to_drv = ppp_sync_to_drv;
    sc->sc_sync_from_drv = ppp_sync_from_drv;
    ifp->if_softc = ifp;
    sceNetBzero(sc->sc_xaccm, sizeof(sc->sc_xaccm));
    sc->sc_xaccm[0] = 0xFFFFFFFFu;
    sc->sc_xaccm[3] = 0x60000000u;
    sc->sc_raccm_cfg = 0;
    if (g_pppHooked > 0)
        g_pppAttach(ifp);
}

/* Subroutine ppp_detach - Address 0x000083B8 */
void ppp_detach(struct ifnet *ifp)
{
    if (g_pppHooked > 0)
        g_pppDetach(ifp);
}

/* Subroutine _sce_pspnet_start_of_inet_module_in_if_ppp - Address 0x000083E8 */
s32 _sce_pspnet_start_of_inet_module_in_if_ppp(void (*att)(struct ifnet *), void (*det)(struct ifnet *),
                        s32 (*out)(struct ifnet *, struct mbuf *, struct sockaddr *, struct rtentry *),
                        void (*in)(struct ifnet *, struct mbuf *),
                        s32 (*ioc)(struct ifnet *, u32, void *),
                        struct mbuf *(*deq)(struct ifnet *))
{
    g_pppAttach = att;
    g_pppDetach = det;
    g_pppOutput = out;
    g_pppInput = in;
    g_pppIoctl = ioc;
    g_pppDequeue = deq;
    g_pppHooked = 1;
    return 0;
}

/* Subroutine _sce_pspnet_stop_of_inet_module_in_if_ppp - Address 0x0000842C */
s32 _sce_pspnet_stop_of_inet_module_in_if_ppp(void)
{
    g_pppHooked = 0;
    g_pppAttach = NULL;
    g_pppDetach = NULL;
    g_pppOutput = NULL;
    g_pppInput = NULL;
    g_pppIoctl = NULL;
    return 0;
}

/* Subroutine ppp_output - Address 0x00008464 */
static s32 ppp_output(struct ifnet *ifp, struct mbuf *mbuf, struct sockaddr *dst, struct rtentry *rt)
{
    if (g_pppHooked > 0)
        return g_pppOutput(ifp, mbuf, dst, rt);
    return 0;
}

/* Subroutine ppp_input - Address 0x00008498 */
static void ppp_input(struct ifnet *ifp, struct mbuf *mbuf)
{
    if (g_pppHooked > 0)
        g_pppInput(ifp, mbuf);
}

/* Subroutine ppp_start - Address 0x000084C8 */
static void ppp_start(struct ifnet *ifp)
{
    if (g_pppHooked <= 0)
        return;
    for (;;) {
        struct mbuf *mbuf = g_pppDequeue(ifp);
        if (mbuf == NULL)
            break;
        if (ifp->if_bpf != NULL)
            bpf_mtap(ifp->if_bpf, mbuf);
        sceNetIfhandleIfStart((SceNetIfnet *)ifp, mbuf);
    }
}

/* Subroutine ppp_sync_to_drv - Address 0x00008550 */
static void ppp_sync_to_drv(struct ppp_softc *sc)
{
    struct ppp_sync pkt;
    sc->sc_raccm = sc->sc_raccm_cfg;
    sc->sc_xaccm_lo = sc->sc_xaccm[0];
    sceKernelMemset(&pkt, 0, sizeof(pkt));
    pkt.tx_accm_ctl = sc->sc_tx_accm_ctl;
    pkt.rx_accm_ctl = sc->sc_rx_accm_ctl;
    pkt.drv_cfg[0] = sc->sc_drv_cfg[0];
    pkt.drv_cfg[1] = sc->sc_drv_cfg[1];
    pkt.drv_cfg[2] = sc->sc_drv_cfg[2];
    pkt.drv_cfg[3] = sc->sc_drv_cfg[3];
    sceKernelMemcpy(pkt.xaccm, sc->sc_xaccm, sizeof(pkt.xaccm));
    pkt.raccm = sc->sc_raccm_cfg;
    sceNetIfhandleIfIoctl((SceNetIfnet *)sc, 100, &pkt);
}

/* Subroutine ppp_sync_from_drv - Address 0x000085E8 */
static void ppp_sync_from_drv(struct ppp_softc *sc)
{
    struct ppp_sync pkt;
    sc->sc_raccm_cfg = sc->sc_raccm;
    sc->sc_xaccm[0] = sc->sc_xaccm_lo;
    sceKernelMemset(&pkt, 0, sizeof(pkt));
    pkt.tx_accm_ctl = sc->sc_tx_accm_ctl;
    pkt.rx_accm_ctl = sc->sc_rx_accm_ctl;
    pkt.drv_cfg[0] = sc->sc_drv_cfg[0];
    pkt.drv_cfg[1] = sc->sc_drv_cfg[1];
    pkt.drv_cfg[2] = sc->sc_drv_cfg[2];
    pkt.drv_cfg[3] = sc->sc_drv_cfg[3];
    sceKernelMemcpy(pkt.xaccm, sc->sc_xaccm, sizeof(pkt.xaccm));
    pkt.raccm = sc->sc_raccm_cfg;
    sceNetIfhandleIfIoctl((SceNetIfnet *)sc, 100, &pkt);
}
