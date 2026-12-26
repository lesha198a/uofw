/*	$NetBSD: tcp_usrreq.c,v 1.51.2.2 2000/10/09 02:25:26 enami Exp $	*/

/*
 * Copyright (C) 1995, 1996, 1997, and 1998 WIDE Project.
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the project nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE PROJECT AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE PROJECT OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

/*-
 * Copyright (c) 1997, 1998 The NetBSD Foundation, Inc.
 * All rights reserved.
 *
 * This code is derived from software contributed to The NetBSD Foundation
 * by Jason R. Thorpe and Kevin M. Lahey of the Numerical Aerospace Simulation
 * Facility, NASA Ames Research Center.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. All advertising materials mentioning features or use of this software
 *    must display the following acknowledgement:
 *	This product includes software developed by the NetBSD
 *	Foundation, Inc. and its contributors.
 * 4. Neither the name of The NetBSD Foundation nor the names of its
 *    contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE NETBSD FOUNDATION, INC. AND CONTRIBUTORS
 * ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
 * TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE FOUNDATION OR CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (c) 1982, 1986, 1988, 1993, 1995
 *	The Regents of the University of California.  All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. All advertising materials mentioning features or use of this software
 *    must display the following acknowledgement:
 *	This product includes software developed by the University of
 *	California, Berkeley and its contributors.
 * 4. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 *
 *	@(#)tcp_usrreq.c	8.5 (Berkeley) 6/21/95
 */

/*
 * This is NetBSD 1.5's sys/netinet/tcp_usrreq.c as Sony ships it in pspnet_inet.prx 6.60, changed as follows:
 *  - struct proc, the privilege checks, IPv6 and the call of tcp_trace() are gone,
 *  - a SOCK_STREAM_P2P socket goes over UDPP2P; its virtual ports are in sin_zero of the sockaddr_in,
 *  - the TCP_USERMSS option is new,
 *  - TCPCTL_STATS returns the statistics, and the drop rate limit variables are gone.
 */

#include "inet_int.h"

#include "queue.h"
#include "socket.h"
#include "select.h"
#include "uio.h"
#include "protosw.h"
#include "socketvar.h"
#include "domain.h"
#include "radix.h"
#include "if.h"
#include "route.h"
#include "in.h"
#include "in_var.h"
#include "ip.h"
#include "ip_var.h"
#include "in_pcb.h"
#include "if_types.h"
#include "if_dl.h"
#include "if_ether.h"
#include "if_arp.h"
#include "if_inarp.h"
#include "ethertypes.h"
#include "raw_cb.h"
#include "slcompress.h"
#include "igmp.h"
#include "igmp_var.h"
#include "ip_icmp.h"
#include "icmp_var.h"
#include "tcp.h"
#include "tcp_timer.h"
#include "tcpip.h"
#include "tcp_var.h"
#include "tcp_seq.h"
#include "tcp_fsm.h"
#include "udpp2p.h"
#include "udp.h"
#include "udp_var.h"
#include "sockio.h"
#include "sysctl.h"
#include "uio.h"
#include "poll.h"

/*
 * TCP protocol interface to socket abstraction.
 */
#define TCP_SENDSPACE (1024 * 16)
s32 tcp_sendspace = TCP_SENDSPACE;
#define TCP_RECVSPACE (1024 * 16)
s32 tcp_recvspace = TCP_RECVSPACE;

/* Sony: the virtual port of a sockaddr_in is in the first two bytes of sin_zero. */
#define SIN_VPORT(sin)  (*(u16 *)(sin)->sin_zero)

/* Sony: makes a connection of a SOCK_STREAM_P2P socket go over UDPP2P. */
#define TCP_SET_UDPP2P(so, tp)                                      \
    do {                                                            \
        (tp)->t_flags |= TF_UDPP2P;                                 \
        if ((so)->so_options & SO_UDPP2P_CRYPT)                      \
            (tp)->t_flags |= TF_UDPP2P_CRYPT;                        \
        if ((so)->so_options & SO_UDPP2P_SIGN)                      \
            (tp)->t_flags |= TF_UDPP2P_SIGN;                        \
    } while (0)

/*
 * Process a TCP user request for TCP tb.  If this is a send request
 * then m is the mbuf chain of send data.  If this is a timer expiration
 * (called from the software clock routine), then timertype tells which timer.
 */
/*ARGSUSED*/
/* Subroutine tcp_usrreq - Address 0x00028358 */
s32 tcp_usrreq(struct socket *so, s32 req, struct mbuf *m, struct mbuf *nam, struct mbuf *control)
{
    struct inpcb *inp;
    struct tcpcb *tp = NULL;
    s32 s;
    s32 error = 0;
    s32 family; /* family of the socket */

    family = so->so_proto->pr_domain->dom_family;

    if (req == PRU_CONTROL) {
        switch (family) {
        case PF_INET:
            return in_control(so, (s32)m, (char *)nam, (struct ifnet *)control);
        default:
            return EAFNOSUPPORT;
        }
    }

    if (req == PRU_PURGEIF) {
        switch (family) {
        case PF_INET:
            in_purgeif((struct ifnet *)control);
            in_pcbpurgeif(&tcbtable, (struct ifnet *)control);
            break;
        default:
            return EAFNOSUPPORT;
        }
        return 0;
    }

    s = _sce_pspnet_spllock();
    switch (family) {
    case PF_INET:
        inp = sotoinpcb(so);
        break;
    default:
        _sce_pspnet_splunlock(s);
        return EAFNOSUPPORT;
    }

    /*
     * When a TCP is attached to a socket, then there will be
     * a (struct inpcb) pointed at by the socket, and this
     * structure will point at a subsidary (struct tcpcb).
     */
    if (inp == 0 && req != PRU_ATTACH) {
        error = EINVAL;
        goto release;
    }
    if (inp)
        tp = intotcpcb(inp); /* WHAT IF TP IS 0? */

    switch (req) {
    /*
     * TCP attaches to socket via PRU_ATTACH, reserving space,
     * and an internet control block.
     */
    case PRU_ATTACH:
        if (inp != 0) {
            error = EISCONN;
            break;
        }
        error = tcp_attach(so);
        if (error)
            break;
        if ((so->so_options & SO_LINGER) && so->so_linger == 0)
            so->so_linger = TCP_LINGERTIME;
        tp = sototcpcb(so);
        break;

    /*
     * PRU_DETACH detaches the TCP protocol from the socket.
     */
    case PRU_DETACH:
        tp = tcp_disconnect(tp);
        break;

    /*
     * Give the socket an address.
     */
    case PRU_BIND:
        switch (family) {
        case PF_INET:
            error = in_pcbbind(inp, nam);
            if (error == 0 && so->so_type == SOCK_STREAM_P2P) {
                if (SIN_VPORT(mtod(nam, struct sockaddr_in *)) == 0)
                    tp->t_udpp2p_sport = htons(UDPP2P_DEFAULT_PORT);
                else
                    tp->t_udpp2p_sport = SIN_VPORT(mtod(nam, struct sockaddr_in *));
            }
            break;
        }
        break;

    /*
     * Prepare to accept connections.
     */
    case PRU_LISTEN:
        if (inp) {
            if (inp->inp_lport == 0) {
                error = in_pcbbind(inp, (struct mbuf *)0);
                if (error)
                    break;
            }
            if (so->so_type == SOCK_STREAM_P2P) {
                if (tp->t_udpp2p_sport == 0)
                    tp->t_udpp2p_sport = htons(UDPP2P_DEFAULT_PORT);
                TCP_SET_UDPP2P(so, tp);
            }
        }
        tp->t_state = TCPS_LISTEN;
        break;

    /*
     * Initiate connection to peer.
     * Create a template for use in transmissions on this connection.
     * Enter SYN_SENT state, and mark socket as connecting.
     * Start keep-alive timer, and seed output sequence space.
     * Send initial segment on connection.
     */
    case PRU_CONNECT:
        if (inp) {
            if (inp->inp_lport == 0) {
                error = in_pcbbind(inp, (struct mbuf *)0);
                if (error)
                    break;
            }
            error = in_pcbconnect(inp, nam);
            if (error)
                break;
            if (so->so_type == SOCK_STREAM_P2P) {
                if (tp->t_udpp2p_sport == 0)
                    tp->t_udpp2p_sport = htons(UDPP2P_DEFAULT_PORT);
                if (SIN_VPORT(mtod(nam, struct sockaddr_in *)) == 0)
                    tp->t_udpp2p_dport = htons(UDPP2P_DEFAULT_PORT);
                else
                    tp->t_udpp2p_dport = SIN_VPORT(mtod(nam, struct sockaddr_in *));
                TCP_SET_UDPP2P(so, tp);
            }
        }
        if (error)
            break;
        tp->t_template = tcp_template(tp);
        if (tp->t_template == 0) {
            if (inp)
                in_pcbdisconnect(inp);
            error = ENOBUFS;
            break;
        }
        /* Compute window scaling to request.  */
        while (tp->request_r_scale < TCP_MAX_WINSHIFT && (u32)(TCP_MAXWIN << tp->request_r_scale) < so->so_rcv.sb_hiwat)
            tp->request_r_scale++;
        soisconnecting(so);
        tcpstat.tcps_connattempt++;
        tp->t_state = TCPS_SYN_SENT;
        TCP_TIMER_ARM(tp, TCPT_KEEP, TCPTV_KEEP_INIT);
        tp->iss = tcp_new_iss(tp, sizeof(struct tcpcb), 0);
        tcp_sendseqinit(tp);
        error = tcp_output(tp);
        break;

    /*
     * Create a TCP connection between two sockets.
     */
    case PRU_CONNECT2:
        error = EOPNOTSUPP;
        break;

    /*
     * Initiate disconnect from peer.
     * If connection never passed embryonic stage, just drop;
     * else if don't need to let data drain, then can just drop anyways,
     * else have to begin TCP shutdown process: mark socket disconnecting,
     * drain unread data, state switch to reflect user close, and
     * send segment (e.g. FIN) to peer.  Socket will be really disconnected
     * when peer sends FIN and acks ours.
     *
     * SHOULD IMPLEMENT LATER PRU_CONNECT VIA REALLOC TCPCB.
     */
    case PRU_DISCONNECT:
        tp = tcp_disconnect(tp);
        break;

    /*
     * Accept a connection.  Essentially all the work is
     * done at higher levels; just return the address
     * of the peer, storing through addr.
     */
    case PRU_ACCEPT:
    case PRU_PEERADDR:
        if (inp) {
            in_setpeeraddr(inp, nam);
            if (so->so_type == SOCK_STREAM_P2P)
                SIN_VPORT(mtod(nam, struct sockaddr_in *)) = tp->t_udpp2p_dport;
        }
        break;

    /*
     * Mark the connection as being incapable of further output.
     */
    case PRU_SHUTDOWN:
        socantsendmore(so);
        tp = tcp_usrclosed(tp);
        if (tp)
            error = tcp_output(tp);
        break;

    /*
     * After a receive, possibly send window update to peer.
     */
    case PRU_RCVD:
        (void)tcp_output(tp);
        break;

    /*
     * Do a send by putting data in output queue and updating urgent
     * marker if URG set.  Possibly send more data.
     */
    case PRU_SEND:
        if (control && control->m_len) {
            sceNetMFreem(control);
            sceNetMFreem(m);
            error = EINVAL;
            break;
        }
        sbappend(&so->so_snd, m);
        error = tcp_output(tp);
        break;

    /*
     * Abort the TCP.
     */
    case PRU_ABORT:
        tp = tcp_drop(tp, ECONNABORTED);
        break;

    case PRU_SENSE:
        /*
         * stat: don't bother with a blocksize.
         */
        _sce_pspnet_splunlock(s);
        return 0;

    case PRU_RCVOOB:
        if (control && control->m_len) {
            sceNetMFreem(control);
            sceNetMFreem(m);
            error = EINVAL;
            break;
        }
        if ((so->so_oobmark == 0 && (so->so_state & SS_RCVATMARK) == 0) || so->so_options & SO_OOBINLINE
            || tp->t_oobflags & TCPOOB_HADDATA) {
            error = EINVAL;
            break;
        }
        if ((tp->t_oobflags & TCPOOB_HAVEDATA) == 0) {
            error = EAGAIN;
            break;
        }
        m->m_len = 1;
        *mtod(m, char *) = tp->t_iobc;
        if (((s32)nam & MSG_PEEK) == 0)
            tp->t_oobflags ^= (TCPOOB_HAVEDATA | TCPOOB_HADDATA);
        break;

    case PRU_SENDOOB:
        if (sbspace(&so->so_snd) < -512) {
            sceNetMFreem(m);
            error = ENOBUFS;
            break;
        }
        /*
         * According to RFC961 (Assigned Protocols),
         * the urgent pointer points to the last octet
         * of urgent data.  We continue, however,
         * to consider it to indicate the first octet
         * of data past the urgent section.
         * Otherwise, snd_up should be one lower.
         */
        sbappend(&so->so_snd, m);
        tp->snd_up = tp->snd_una + so->so_snd.sb_cc;
        tp->t_force = 1;
        error = tcp_output(tp);
        tp->t_force = 0;
        break;

    case PRU_SOCKADDR:
        if (inp) {
            in_setsockaddr(inp, nam);
            if (so->so_type == SOCK_STREAM_P2P)
                SIN_VPORT(mtod(nam, struct sockaddr_in *)) = tp->t_udpp2p_sport;
        }
        break;

    /*
     * TCP slow timer went off; going through this
     * routine for tracing's sake.
     */
    case PRU_SLOWTIMO:
        tp = tcp_timers(tp, (s32)nam);
        break;
    }

release:
    _sce_pspnet_splunlock(s);
    return error;
}

/* Subroutine tcp_ctloutput - Address 0x000289B0 */
s32 tcp_ctloutput(s32 op, struct socket *so, s32 level, s32 optname, struct mbuf **mp)
{
    s32 error = 0, s;
    struct inpcb *inp;
    struct tcpcb *tp;
    struct mbuf *m;
    s32 i;
    s32 family; /* family of the socket */

    family = so->so_proto->pr_domain->dom_family;

    s = _sce_pspnet_spllock();
    switch (family) {
    case PF_INET:
        inp = sotoinpcb(so);
        break;
    default:
        _sce_pspnet_splunlock(s);
        return EAFNOSUPPORT;
    }
    if (inp == NULL) {
        _sce_pspnet_splunlock(s);
        if (op == PRCO_SETOPT && *mp)
            (void)sceNetMFree(*mp);
        return ECONNRESET;
    }
    if (level != IPPROTO_TCP) {
        switch (family) {
        case PF_INET:
            error = ip_ctloutput(op, so, level, optname, mp);
            break;
        }
        _sce_pspnet_splunlock(s);
        return error;
    }
    if (inp)
        tp = intotcpcb(inp);
    else
        tp = NULL;

    switch (op) {
    case PRCO_SETOPT:
        m = *mp;
        switch (optname) {
        case TCP_NODELAY:
            if (m == NULL || m->m_len < (s32)sizeof(s32))
                error = EINVAL;
            else if (*mtod(m, s32 *))
                tp->t_flags |= TF_NODELAY;
            else
                tp->t_flags &= ~TF_NODELAY;
            break;

        case TCP_MAXSEG:
            if (m && (i = *mtod(m, s32 *)) > 0 && i <= tp->t_peermss)
                tp->t_peermss = i; /* limit on send size */
            else
                error = EINVAL;
            break;

        case TCP_USERMSS:
            if (m == NULL)
                error = EINVAL;
            else
                tp->t_usermss = *mtod(m, u16 *);
            break;

        default:
            error = ENOPROTOOPT;
            break;
        }
        if (m)
            (void)sceNetMFree(m);
        break;

    case PRCO_GETOPT:
        *mp = m = sceNetMGet(M_WAIT, MT_SOOPTS);
        if (m == NULL) {
            error = ENOBUFS;
            break;
        }
        m->m_len = sizeof(s32);

        switch (optname) {
        case TCP_NODELAY:
            *mtod(m, s32 *) = tp->t_flags & TF_NODELAY;
            break;
        case TCP_MAXSEG:
            *mtod(m, s32 *) = tp->t_peermss;
            break;
        case TCP_USERMSS:
            *mtod(m, u16 *) = tp->t_usermss;
            break;
        default:
            error = ENOPROTOOPT;
            break;
        }
        break;
    }
    _sce_pspnet_splunlock(s);
    return error;
}

/*
 * Attach TCP protocol to socket, allocating
 * internet protocol control block, tcp control block,
 * bufer space, and entering LISTEN state if to accept connections.
 */
/* Subroutine tcp_attach - Address 0x00028C0C */
s32 tcp_attach(struct socket *so)
{
    struct tcpcb *tp;
    struct inpcb *inp;
    s32 error;
    s32 family; /* family of the socket */

    family = so->so_proto->pr_domain->dom_family;

    if (so->so_snd.sb_hiwat == 0 || so->so_rcv.sb_hiwat == 0) {
        error = soreserve(so, tcp_sendspace, tcp_recvspace);
        if (error)
            return error;
    }
    switch (family) {
    case PF_INET:
        error = in_pcballoc(so, &tcbtable);
        if (error)
            return error;
        inp = sotoinpcb(so);
        break;
    default:
        return EAFNOSUPPORT;
    }
    if (inp)
        tp = tcp_newtcpcb(family, (void *)inp);
    else
        tp = NULL;

    if (tp == 0) {
        s32 nofd = so->so_state & SS_NOFDREF; /* XXX */

        so->so_state &= ~SS_NOFDREF; /* don't free the socket yet */
        if (inp)
            in_pcbdetach(inp);
        so->so_state |= nofd;
        return ENOBUFS;
    }
    tp->t_state = TCPS_CLOSED;
    return 0;
}

/*
 * Initiate (or continue) disconnect.
 * If embryonic state, just send reset (once).
 * If in ``let data drain'' option and linger null, just drop.
 * Otherwise (hard), mark socket disconnecting and drop
 * current input data; switch states based on user close, and
 * send segment to peer (with FIN).
 */
/* Subroutine tcp_disconnect - Address 0x00028CF8 */
struct tcpcb *tcp_disconnect(struct tcpcb *tp)
{
    struct socket *so;

    if (tp->t_inpcb)
        so = tp->t_inpcb->inp_socket;
    else
        so = NULL;

    if (TCPS_HAVEESTABLISHED(tp->t_state) == 0)
        tp = tcp_close(tp);
    else if ((so->so_options & SO_LINGER) && so->so_linger == 0)
        tp = tcp_drop(tp, 0);
    else {
        soisdisconnecting(so);
        sbflush(&so->so_rcv);
        tp = tcp_usrclosed(tp);
        if (tp)
            (void)tcp_output(tp);
    }
    return tp;
}

/*
 * User issued close, and wish to trail through shutdown states:
 * if never received SYN, just forget it.  If got a SYN from peer,
 * but haven't sent FIN, then go to FIN_WAIT_1 state to send peer a FIN.
 * If already got a FIN from peer, then almost done; go to LAST_ACK
 * state.  In all other cases, have already sent FIN to peer (e.g.
 * after PRU_SHUTDOWN), and just have to play tedious game waiting
 * for peer to send FIN or not respond to keep-alives, etc.
 * We can let the user exit from the close as soon as the FIN is acked.
 */
/* Subroutine tcp_usrclosed - Address 0x00028DAC */
struct tcpcb *tcp_usrclosed(struct tcpcb *tp)
{
    switch (tp->t_state) {
    case TCPS_CLOSED:
    case TCPS_LISTEN:
    case TCPS_SYN_SENT:
        tp->t_state = TCPS_CLOSED;
        tp = tcp_close(tp);
        break;

    case TCPS_SYN_RECEIVED:
    case TCPS_ESTABLISHED:
        tp->t_state = TCPS_FIN_WAIT_1;
        break;

    case TCPS_CLOSE_WAIT:
        tp->t_state = TCPS_LAST_ACK;
        break;
    }
    if (tp && tp->t_state >= TCPS_FIN_WAIT_2) {
        struct socket *so;
        if (tp->t_inpcb)
            so = tp->t_inpcb->inp_socket;
        else
            so = NULL;
        soisdisconnected(so);
        /*
         * If we are in FIN_WAIT_2, we arrived here because the
         * application did a shutdown of the send side.  Like the
         * case of a transition from FIN_WAIT_1 to FIN_WAIT_2 after
         * a full close, we start a timer to make sure sockets are
         * not left in FIN_WAIT_2 forever.
         */
        if ((tp->t_state == TCPS_FIN_WAIT_2) && (tcp_maxidle > 0))
            TCP_TIMER_ARM(tp, TCPT_2MSL, tcp_maxidle);
    }
    return tp;
}

static struct {
    u32 valid:1;
    u32 rdonly:1;
    s32 *var;
    s32 val;
} tcp_ctlvars[] = TCPCTL_VARIABLES;

/*
 * Sysctl for tcp variables.
 */
/* Subroutine tcp_sysctl - Address 0x00028E78 */
s32 tcp_sysctl(s32 *name, u32 namelen, void *oldp, u32 *oldlenp, void *newp, u32 newlen)
{
    /* All sysctl names at this level are terminal. */
    if (namelen != 1)
        return ENOTDIR;

    if (name[0] < (s32)(sizeof(tcp_ctlvars) / sizeof(tcp_ctlvars[0])) && tcp_ctlvars[name[0]].valid) {
        if (tcp_ctlvars[name[0]].rdonly)
            return sysctl_rdint(oldp, oldlenp, newp, tcp_ctlvars[name[0]].val);
        else
            return sysctl_int(oldp, oldlenp, newp, newlen, tcp_ctlvars[name[0]].var);
    }

    if (name[0] == TCPCTL_STATS)
        return sysctl_rdstruct(oldp, oldlenp, newp, &tcpstat, sizeof(tcpstat));

    return ENOPROTOOPT;
}
