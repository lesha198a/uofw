/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * The WLAN and interface configuration functions: thin wrappers around the interface ioctls.
 *
 * Based on the reimplementation of the 6.61 module by shoui520 (https://github.com/shoui520/psp2,
 * sys661/kernel/src/pspnet), checked against and corrected for the 6.60 module.
 */

#include "pspnet_int.h"

/* The requests of the WLAN driver (uOFW names). */

struct wlan_scan_req {
    u32 bssType; /* 0 */
    u8 bssid[6]; /* 4 */
    u8 channels[14]; /* 10 */
    u8 ssidLen; /* 24 */
    u8 unk25[3]; /* 25 */
    u8 ssid[32]; /* 28 */
    u32 scanType; /* 60 */
    u32 probeDelay; /* 64 */
    u32 minDwell; /* 68 */
    u32 maxDwell; /* 72 */
}; /* size: 76 */

struct wlan_bss {
    u8 bssid[6]; /* 0 */
    u8 channel; /* 6 */
    u8 ssidLen; /* 7 */
    u8 ssid[32]; /* 8 */
    u32 bssType; /* 40 */
    u32 beaconPeriod; /* 44 */
    u8 rates[14]; /* 48 */
    u16 capability; /* 62 */
    u8 ie[8]; /* 64 */
    s16 rssi; /* 72 */
    u8 unk74[18]; /* 74 */
}; /* size: 92 */

struct wlan_scan_entry {
    struct wlan_scan_entry *next; /* 0 */
    struct wlan_bss desc; /* 4 */
};

struct wlan_join_req {
    struct wlan_bss bss; /* 0 */
    u8 unk92[20]; /* 92 */
}; /* size: 112 */

struct wlan_wep_key {
    u32 type; /* 0 */
    u8 key[16]; /* 4 */
};

struct wlan_wep {
    u32 mode; /* 0 */
    u32 txKey; /* 4 */
    u32 unk8; /* 8 */
    struct wlan_wep_key keys[4]; /* 12 */
    u8 unk92[68]; /* 92 */
}; /* size: 160 */

struct wlan_link_stat {
    char name[IFNAMSIZ]; /* 0 */
    u8 rssi; /* 16 */
    u8 linkQuality; /* 17 */
    u16 txRate; /* 18 */
    u16 rxRate; /* 20 */
    u8 channel; /* 22 */
    u8 unk23; /* 23 */
}; /* size: 24 */

/* The last scan, and the BSS joined by sceNetConfig80211ScanJoinRequestWithBssType(). */
static u8 g_wlanScanBuf[1536];
static struct wlan_scan_entry *g_wlanCurBss;

/* Compares two BSSIDs as numbers. */
static inline s32 bssid_less(const u8 *lhs, const u8 *rhs)
{
    u32 l = (lhs[0] << 16) | (lhs[1] << 8) | lhs[2];
    u32 r = (rhs[0] << 16) | (rhs[1] << 8) | rhs[2];

    if (l != r)
        return l < r;

    l = (lhs[3] << 16) | (lhs[4] << 8) | lhs[5];
    r = (rhs[3] << 16) | (rhs[4] << 8) | rhs[5];
    return l < r;
}

/* Subroutine sceNetConfig80211ScanJoinRequestWithBssType - Address 0x00000B20 */
s32 sceNetConfig80211ScanJoinRequestWithBssType(const char *ifname, const void *ssid, u32 ssid_len,
                                                void *wep_cfg, void *auth_cfg, u32 bss_type)
{
    struct wlan_scan_req scan_req;
    struct wlan_join_req join_req;
    u8 ssid_cmp[32];
    struct {
        char ifname[16];
        struct wlan_scan_req *req;
        u32 buf_len;
        void *buf;
    } io_scan;
    struct {
        char ifname[16];
        struct wlan_join_req *req;
        u32 unused;
    } io_join;
    struct wlan_scan_entry *sorted_head = NULL;
    u32 res_len = 1536;
    s32 idx, ret;

    sceKernelMemset(&scan_req, 0, sizeof(scan_req));
    if (ssid != NULL)
        sceKernelMemcpy(scan_req.ssid, ssid, ssid_len);
    scan_req.ssidLen = (u8)ssid_len;
    scan_req.bssType = bss_type;
    for (idx = 0; idx < 14; idx++)
        scan_req.channels[idx] = (u8)(idx + 1);
    scan_req.scanType = 1;
    scan_req.probeDelay = 0;
    scan_req.minDwell = 6;
    scan_req.maxDwell = 100;

    sceKernelMemset(g_wlanScanBuf, 0, sizeof(g_wlanScanBuf));
    sceKernelMemset(&io_scan, 0, sizeof(io_scan));
    sceNetStrncpy(io_scan.ifname, ifname, 16);
    io_scan.req = &scan_req;
    io_scan.buf_len = 1536;
    io_scan.buf = g_wlanScanBuf;

    ret = _sce_pspnet_ifioctl(NULL, 0xC02069D4u, &io_scan, 1);
    if (ret == 0)
        res_len = io_scan.buf_len;
    if (ret < 0)
        return ret;
    if (res_len == 0)
        return SCE_NET_CORE_ERROR_NO_SCAN_RESULT;

    sceKernelMemset(ssid_cmp, 0, sizeof(ssid_cmp));
    if (ssid != NULL)
        sceKernelMemcpy(ssid_cmp, ssid, ssid_len);

    {
        struct wlan_scan_entry *cur = (struct wlan_scan_entry *)g_wlanScanBuf;
        while (cur != NULL) {
            struct wlan_scan_entry *next = cur->next;
            if (ssid_len != 0 && sceNetMemcmp(cur->desc.ssid, ssid_cmp, 32) != 0) {
                cur = next;
                continue;
            }
            if (bss_type != 0 && cur->desc.bssType != bss_type) {
                cur = next;
                continue;
            }
            /* Insert sorted by RSSI descending */
            struct wlan_scan_entry **pp = &sorted_head;
            while (*pp != NULL && (*pp)->desc.rssi >= cur->desc.rssi)
                pp = &(*pp)->next;
            cur->next = *pp;
            *pp = cur;
            cur = next;
        }
    }

    ret = SCE_NET_CORE_ERROR_JOIN_FAILED;
    while (sorted_head != NULL) {
        struct wlan_scan_entry *bss = sorted_head;
        ret = sceNetConfig80211SetAuth(ifname, wep_cfg);
        if (ret < 0)
            break;
        ret = sceNetConfig80211SetPowerSave(ifname, auth_cfg);
        if (ret < 0)
            break;

        sceKernelMemset(&join_req, 0, sizeof(join_req));
        sceKernelMemcpy(&join_req.bss, &bss->desc, sizeof(struct wlan_bss));
        g_wlanCurBss = bss;

        sceKernelMemset(&io_join, 0, sizeof(io_join));
        sceNetStrncpy(io_join.ifname, ifname, 16);
        io_join.req = &join_req;
        ret = _sce_pspnet_ifioctl(NULL, 0xC01869D6u, &io_join, 1);
        if (ret == 0)
            break;
        g_wlanCurBss = NULL;
        sorted_head = bss->next;
    }
    return ret;
}

/* Subroutine sceNetConfig80211ScanJoinRequest - Address 0x00000E14 */
s32 sceNetConfig80211ScanJoinRequest(const char *ifname, const void *ssid, u32 ssid_len,
                        const void *key, u32 key_len, void *auth_cfg)
{
    struct wlan_wep wep;
    s32 idx;

    sceKernelMemset(&wep, 0, sizeof(wep));
    if (key != NULL) {
        if (key_len != 5 && key_len != 13)
            return SCE_NET_CORE_ERROR_INVALID_ARG;
        wep.mode = 1;
        wep.txKey = 1;
        for (idx = 0; idx < 4; idx++) {
            if (key_len == 5)
                wep.keys[idx].type = 1;
            else if (key_len == 13)
                wep.keys[idx].type = 2;
            sceKernelMemcpy(wep.keys[idx].key, key, key_len);
        }
    } else {
        wep.mode = 0;
        wep.txKey = 0;
    }
    return sceNetConfig80211ScanJoinRequestWithBssType(ifname, ssid, ssid_len, &wep, auth_cfg, 1);
}

/* Subroutine sceNetConfig80211ScanCreateRequest - Address 0x00000F3C */
s32 sceNetConfig80211ScanCreateRequest(const char *ifname, const void *ssid, u32 ssid_len, u32 channel)
{
    struct wlan_scan_req scan_req;
    struct wlan_join_req bss_req;
    struct wlan_bss cur_bss;
    u8 ssid_cmp[32];
    struct {
        char ifname[16];
        struct wlan_scan_req *req;
        u32 buf_len;
        void *buf;
        u32 status;
    } io_scan;
    struct {
        char ifname[16];
        struct wlan_join_req *req;
        u32 status;
    } io_cmd;
    u32 status = 0;
    u32 res_len = 1536;
    u32 start_us, scan_us;
    struct wlan_bss *best = NULL;
    s32 ret, attempt;

    if ((channel - 1) >= 14u || ssid == NULL || ssid_len == 0)
        return SCE_NET_CORE_ERROR_INVALID_ARG;

    sceKernelMemset(&scan_req, 0, sizeof(scan_req));
    sceKernelMemcpy(scan_req.ssid, ssid, ssid_len);
    scan_req.bssType = 2;
    scan_req.channels[0] = (u8)channel;
    scan_req.channels[1] = 0;
    scan_req.ssidLen = (u8)ssid_len;
    scan_req.scanType = 1;
    scan_req.probeDelay = 0;
    scan_req.minDwell = 6;
    scan_req.maxDwell = 100;

    sceKernelMemset(g_wlanScanBuf, 0, sizeof(g_wlanScanBuf));
    start_us = sceKernelGetSystemTimeLow();
    sceKernelMemset(&io_scan, 0, 32);
    sceNetStrncpy(io_scan.ifname, ifname, 16);
    io_scan.req = &scan_req;
    io_scan.buf_len = 1536;
    io_scan.buf = g_wlanScanBuf;
    ret = _sce_pspnet_ifioctl(NULL, 0xC02069D4u, &io_scan, 1);
    if (ret == 0) {
        res_len = io_scan.buf_len;
        status = io_scan.status;
    }
    if (ret < 0)
        return ret;

    scan_us = sceKernelGetSystemTimeLow() - start_us;
    if (res_len != 0) {
        sceKernelMemset(ssid_cmp, 0, sizeof(ssid_cmp));
        sceKernelMemcpy(ssid_cmp, ssid, ssid_len);
        struct wlan_scan_entry *cur = (struct wlan_scan_entry *)g_wlanScanBuf;
        while (cur != NULL) {
            if (sceNetMemcmp(cur->desc.ssid, ssid_cmp, 32) == 0 && cur->desc.bssType == 2) {
                if (best == NULL || bssid_less(cur->desc.bssid, best->bssid))
                    best = &cur->desc;
            }
            cur = cur->next;
        }
    }

    if (best != NULL) {
        sceKernelMemset(&bss_req, 0, sizeof(bss_req));
        sceKernelMemcpy(&bss_req.bss, best, sizeof(struct wlan_bss));
        status = 0;
        sceKernelMemset(&io_cmd, 0, sizeof(io_cmd));
        sceNetStrncpy(io_cmd.ifname, ifname, 16);
        io_cmd.req = &bss_req;
        ret = _sce_pspnet_ifioctl(NULL, 0xC01869D6u, &io_cmd, 1);
        if (ret == 0)
            status = io_cmd.status;
    } else {
        sceKernelMemset(&bss_req, 0, sizeof(bss_req));
        bss_req.bss.channel = (u8)channel;
        bss_req.bss.ssidLen = (u8)ssid_len;
        sceKernelMemcpy(bss_req.bss.ssid, ssid, ssid_len);
        bss_req.bss.bssType = 2;
        bss_req.bss.beaconPeriod = 100;
        bss_req.bss.capability = 34;
        sceKernelMemset(&io_cmd, 0, sizeof(io_cmd));
        sceNetStrncpy(io_cmd.ifname, ifname, 16);
        io_cmd.req = &bss_req;
        ret = _sce_pspnet_ifioctl(NULL, 0xC01869D5u, &io_cmd, 1);
        if (ret == 0) {
            status = io_cmd.status;
            sceKernelDelayThread(500000);
        }
    }

    if (ret < 0) {
        status = 0;
        sceNetConfig80211LeaveRequest(ifname, &status);
        return ret;
    }

    for (attempt = 0; attempt < 3; attempt++) {
        u32 rand_delay = 0;
        if (scan_us < 1000000u) {
            u32 span = 1000000u - scan_us;
            rand_delay = (u32)sceNetRand() / (0xFFFFFFFFu / span + 1);
            sceKernelDelayThread(rand_delay);
        }
        ret = sceNetConfig80211GetBssDesc(ifname, &cur_bss);
        if (ret < 0) {
            status = 0;
            sceNetConfig80211LeaveRequest(ifname, &status);
            return ret;
        }

        sceKernelMemset(g_wlanScanBuf, 0, sizeof(g_wlanScanBuf));
        status = 0;
        sceKernelMemset(&io_scan, 0, 32);
        sceNetStrncpy(io_scan.ifname, ifname, 16);
        res_len = 1536;
        io_scan.req = &scan_req;
        io_scan.buf_len = 1536;
        io_scan.buf = g_wlanScanBuf;
        ret = _sce_pspnet_ifioctl(NULL, 0xC02069D4u, &io_scan, 1);
        if (ret == 0) {
            res_len = io_scan.buf_len;
            status = io_scan.status;
        }
        if (ret == (s32)SCE_NET_WLAN_ERROR_CANCELED)
            return 0;
        if (ret < 0) {
            status = 0;
            sceNetConfig80211LeaveRequest(ifname, &status);
            return ret;
        }

        struct wlan_bss *better = NULL;
        if (res_len != 0) {
            struct wlan_scan_entry *cur = (struct wlan_scan_entry *)g_wlanScanBuf;
            while (cur != NULL) {
                if (sceNetMemcmp(cur->desc.ssid, cur_bss.ssid, 32) == 0 && cur->desc.bssType == 2) {
                    const u8 *ref = (better != NULL) ? better->bssid : cur_bss.bssid;
                    if (bssid_less(cur->desc.bssid, ref))
                        better = &cur->desc;
                }
                cur = cur->next;
            }
        }

        if (better != NULL) {
            status = 0;
            ret = sceNetConfig80211LeaveRequest(ifname, &status);
            if (ret < 0) {
                status = 0;
                sceNetConfig80211LeaveRequest(ifname, &status);
                return ret;
            }
            sceKernelDelayThread(3000000);
            sceKernelMemset(&bss_req, 0, sizeof(bss_req));
            sceKernelMemcpy(&bss_req.bss, better, sizeof(struct wlan_bss));
            status = 0;
            sceKernelMemset(&io_cmd, 0, sizeof(io_cmd));
            sceNetStrncpy(io_cmd.ifname, ifname, 16);
            io_cmd.req = &bss_req;
            ret = _sce_pspnet_ifioctl(NULL, 0xC01869D6u, &io_cmd, 1);
            if (ret == 0)
                status = io_cmd.status;
            if (ret < 0) {
                status = 0;
                sceNetConfig80211LeaveRequest(ifname, &status);
                return ret;
            }
        } else {
            if (attempt < 2 && scan_us < 1000000u)
                sceKernelDelayThread(1000000u - scan_us - rand_delay);
        }
    }
    return ret;
}

/* Subroutine sceNetConfig80211LeaveRequest - Address 0x00001678 */
s32 sceNetConfig80211LeaveRequest(const char *ifname, u32 *out)
{
    struct { char name[16]; u32 val; } req;
    sceKernelMemset(&req, 0, 20);
    sceNetStrncpy(req.name, ifname, 16);
    s32 ret = _sce_pspnet_ifioctl(NULL, 0xC01469D8u, &req, 1);
    g_wlanCurBss = NULL;
    if (ret == 0)
        *out = req.val;
    return ret;
}

/* Subroutine sceNetConfig80211SetAuth - Address 0x000016F0 */
s32 sceNetConfig80211SetAuth(const char *ifname, void *arg)
{
    struct { char name[16]; void *arg; } req;
    sceKernelMemset(&req, 0, 20);
    sceNetStrncpy(req.name, ifname, 16);
    req.arg = arg;
    return _sce_pspnet_ifioctl(NULL, 0x801469E4u, &req, 1);
}

/* Subroutine sceNetConfig80211SetPowerSave - Address 0x00001758 */
s32 sceNetConfig80211SetPowerSave(const char *ifname, void *arg)
{
    struct { char name[16]; void *arg; } req;
    sceKernelMemset(&req, 0, 20);
    sceNetStrncpy(req.name, ifname, 16);
    req.arg = arg;
    return _sce_pspnet_ifioctl(NULL, 0x801469DFu, &req, 1);
}

/* Subroutine sceNetConfig80211GetIfInfo - Address 0x000017C0 */
s32 sceNetConfig80211GetIfInfo(const char *ifname, s32 stat_type, void *out)
{
    if (stat_type >= 6) {
        struct { char name[16]; u32 val; } req;
        sceKernelMemset(&req, 0, 20);
        sceNetStrncpy(req.name, ifname, 16);
        s32 ret = _sce_pspnet_ifioctl(NULL, 0x401469DAu, &req, 1);
        if (ret >= 0)
            *(u32 *)out = req.val;
        return ret;
    } else {
        struct wlan_link_stat req;
        sceKernelMemset(&req, 0, sizeof(req));
        sceNetStrncpy(req.name, ifname, 16);
        s32 ret = _sce_pspnet_ifioctl(NULL, 0x401869D9u, &req, 1);
        if (ret >= 0) {
            switch (stat_type) {
            case 1: *(u8 *)out = req.rssi; break;
            case 2: *(u8 *)out = req.linkQuality; break;
            case 3: *(u16 *)out = req.txRate; break;
            case 4: *(u16 *)out = req.rxRate; break;
            case 5: *(u8 *)out = req.channel; break;
            default: ret = SCE_NET_CORE_ERROR_INVALID_ARG; break;
            }
        }
        return ret;
    }
}

/* Subroutine sceNetConfig80211GetBssDesc - Address 0x000018F0 */
s32 sceNetConfig80211GetBssDesc(const char *ifname, void *arg)
{
    struct { char name[16]; void *arg; } req;
    sceKernelMemset(&req, 0, 20);
    sceNetStrncpy(req.name, ifname, 16);
    req.arg = arg;
    return _sce_pspnet_ifioctl(NULL, 0xC01469D7u, &req, 1);
}

/* Subroutine sceNetConfig80211ScanRequest - Address 0x00001958 */
s32 sceNetConfig80211ScanRequest(const char *ifname, void *scan_req, u32 *len_inout, void *buf, u32 *status_out)
{
    struct { char name[16]; void *req; u32 len; void *buf; u32 status; } req;
    sceKernelMemset(&req, 0, 32);
    sceNetStrncpy(req.name, ifname, 16);
    req.req = scan_req;
    req.len = *len_inout;
    req.buf = buf;
    s32 ret = _sce_pspnet_ifioctl(NULL, 0xC02069D4u, &req, 1);
    if (ret != 0)
        goto end;
    *len_inout = req.len;
    *status_out = req.status;
end:
    return ret;
}

/* Subroutine sceNetConfig80211CreateRequest - Address 0x00001A04 */
s32 sceNetConfig80211CreateRequest(const char *ifname, void *arg, u32 *out)
{
    struct { char name[16]; void *arg; u32 val; } req;
    sceKernelMemset(&req, 0, 24);
    sceNetStrncpy(req.name, ifname, 16);
    req.arg = arg;
    s32 ret = _sce_pspnet_ifioctl(NULL, 0xC01869D5u, &req, 1);
    if (ret != 0)
        goto end;
    *out = req.val;
end:
    return ret;
}

/* Subroutine sceNetConfig80211JoinRequest - Address 0x00001A84 */
s32 sceNetConfig80211JoinRequest(const char *ifname, void *arg, u32 *out)
{
    struct { char name[16]; void *arg; u32 val; } req;
    sceKernelMemset(&req, 0, 24);
    sceNetStrncpy(req.name, ifname, 16);
    req.arg = arg;
    s32 ret = _sce_pspnet_ifioctl(NULL, 0xC01869D6u, &req, 1);
    if (ret != 0)
        goto end;
    *out = req.val;
end:
    return ret;
}

/* Subroutine sceNetConfig80211InfraScanJoinRequest - Address 0x00001B04 */
s32 sceNetConfig80211InfraScanJoinRequest(const char *ifname, const void *ssid, u32 ssid_len, void *wep_cfg, void *auth_cfg)
{
    return sceNetConfig80211ScanJoinRequestWithBssType(ifname, ssid, ssid_len, wep_cfg, auth_cfg, 1);
}

/* Subroutine sceNetConfig80211GetScanJoiningBSS - Address 0x00001B20 */
s32 sceNetConfig80211GetScanJoiningBSS(const char *ifname, void *out)
{
    (void)ifname;
    if (g_wlanCurBss == NULL)
        return SCE_NET_CORE_ERROR_NOT_JOINED;
    sceKernelMemcpy(out, &g_wlanCurBss->desc, sizeof(struct wlan_bss));
    return 0;
}

/* Subroutine sceNetConfig80211SetConf - Address 0x00001B68 */
s32 sceNetConfig80211SetConf(const char *ifname, void *arg)
{
    struct { char name[16]; void *arg; } req;
    sceKernelMemset(&req, 0, 20);
    sceNetStrncpy(req.name, ifname, 16);
    req.arg = arg;
    return _sce_pspnet_ifioctl(NULL, 0x801469D2u, &req, 1);
}

/* Subroutine sceNetConfig80211GetConf - Address 0x00001BD0 */
s32 sceNetConfig80211GetConf(const char *ifname, void *arg)
{
    struct { char name[16]; void *arg; } req;
    sceKernelMemset(&req, 0, 20);
    sceNetStrncpy(req.name, ifname, 16);
    req.arg = arg;
    return _sce_pspnet_ifioctl(NULL, 0x401469D3u, &req, 1);
}

/* Subroutine sceNetConfig80211GetAuth - Address 0x00001C38 */
s32 sceNetConfig80211GetAuth(const char *ifname, void *arg)
{
    struct { char name[16]; void *arg; } req;
    sceKernelMemset(&req, 0, 20);
    sceNetStrncpy(req.name, ifname, 16);
    req.arg = arg;
    return _sce_pspnet_ifioctl(NULL, 0x401469DEu, &req, 1);
}

/* Subroutine sceNetConfig80211GetPowerSave - Address 0x00001CA0 */
s32 sceNetConfig80211GetPowerSave(const char *ifname, u32 *out)
{
    struct { char name[16]; u32 val; } req;
    sceKernelMemset(&req, 0, 20);
    sceNetStrncpy(req.name, ifname, 16);
    s32 ret = _sce_pspnet_ifioctl(NULL, 0x401469E0u, &req, 1);
    if (ret != 0)
        goto end;
    *out = req.val;
end:
    return ret;
}

/* Subroutine sceNetConfig80211EnterGameMode - Address 0x00001D10 */
s32 sceNetConfig80211EnterGameMode(const char *ifname, u32 key_type, u32 key_flags, u32 *out)
{
    struct { char name[16]; u32 key_type; u32 key_flags; u32 out; } req;
    sceKernelMemset(&req, 0, 28);
    sceNetStrncpy(req.name, ifname, 16);
    req.key_type = key_type;
    req.key_flags = key_flags;
    s32 ret = _sce_pspnet_ifioctl(NULL, 0xC01C69E1u, &req, 1);
    if (ret != 0)
        goto end;
    *out = req.out;
end:
    return ret;
}

/* Subroutine sceNetConfig80211SetPwkKey - Address 0x00001DA0 */
s32 sceNetConfig80211SetPwkKey(const char *ifname, const void *arg)
{
    struct { char name[16]; u8 key_material[32]; } req;
    sceKernelMemset(&req, 0, 48);
    sceNetStrncpy(req.name, ifname, 16);
    sceKernelMemcpy(req.key_material, arg, 32);
    return _sce_pspnet_ifioctl(NULL, 0x803069E2u, &req, 1);
}

/* Subroutine sceNetConfig80211SetGrpKey - Address 0x00001E14 */
s32 sceNetConfig80211SetGrpKey(const char *ifname, const void *arg)
{
    struct { char name[16]; u8 key_material[32]; } req;
    sceKernelMemset(&req, 0, 48);
    sceNetStrncpy(req.name, ifname, 16);
    sceKernelMemcpy(req.key_material, arg, 32);
    return _sce_pspnet_ifioctl(NULL, 0x803069E3u, &req, 1);
}

/* Subroutine sceNetConfigUpInterface - Address 0x00001E88 */
s32 sceNetConfigUpInterface(const char *ifname)
{
    struct { char name[16]; u16 flags; u8 pad[14]; } req;
    sceKernelMemset(&req, 0, 32);
    sceNetStrncpy(req.name, ifname, 16);
    s32 ret = _sce_pspnet_ifioctl(NULL, 0xC0206911u, &req, 1);
    if (ret != 0)
        goto end;
    req.flags |= 1;
    ret = _sce_pspnet_ifioctl(NULL, 0x80206910u, &req, 1);
end:
    return ret;
}

/* Subroutine sceNetConfigDownInterface - Address 0x00001F08 */
s32 sceNetConfigDownInterface(const char *ifname)
{
    struct { char name[16]; u16 flags; u8 pad[14]; } req;
    sceKernelMemset(&req, 0, 32);
    sceNetStrncpy(req.name, ifname, 16);
    s32 ret = _sce_pspnet_ifioctl(NULL, 0xC0206911u, &req, 1);
    if (ret != 0)
        goto end;
    req.flags &= ~1u;
    ret = _sce_pspnet_ifioctl(NULL, 0x80206910u, &req, 1);
end:
    return ret;
}

/* Subroutine sceNetConfigGetEtherAddr - Address 0x00001F88 */
s32 sceNetConfigGetEtherAddr(const char *ifname, u8 *addr)
{
    struct ifnet *ifp = _sce_pspnet_ifunit(ifname);
    if (ifp == NULL)
        return SCE_NET_CORE_ERROR_NO_INTERFACE;
    struct sockaddr_dl *sdl = ifp->if_sadl;
    sceKernelMemcpy(addr, sdl->sdl_data + sdl->sdl_nlen, 6);
    return 0;
}

/* Subroutine sceNetGetLocalEtherAddr - Address 0x00001FE0 */
s32 sceNetGetLocalEtherAddr(u8 *addr)
{
    struct ifnet *ifp;
    s32 ret;

    if (_sceKernelCheckThreadStack() < 1008)
        return SCE_NET_ERROR_INSUFFICIENT_STACK;
    ret = 0;
    ifp = _sce_pspnet_ifunit("wlan");
    if (ifp == NULL)
        ret = SCE_NET_CORE_ERROR_NO_INTERFACE;
    else
        sceKernelMemcpy(addr, LLADDR(ifp->if_sadl), 6);
    return ret;
}

/* Subroutine sceNetConfigGetIfEvent - Address 0x00002060 */
s32 sceNetConfigGetIfEvent(const char *ifname, u32 *code_out, u32 *value_out)
{
    struct { char name[16]; void *ptr; u32 pad[3]; } req;
    u32 vals[2];
    sceKernelMemset(&req, 0, 32);
    sceNetStrncpy(req.name, ifname, 16);
    req.ptr = vals;
    sceKernelMemset(vals, 0, 8);
    s32 ret = _sce_pspnet_ifioctl(NULL, 0xC020693Du, &req, 1);
    if (ret != 0)
        goto end;
    *code_out = vals[0];
    *value_out = vals[1];
end:
    return ret;
}

/* Subroutine sceNetConfigSetIfEventFlag - Address 0x000020FC */
s32 sceNetConfigSetIfEventFlag(const char *ifname, u32 ev_mask, u32 ev_arg)
{
    struct { char name[16]; void *ptr; u32 pad[3]; } req;
    u32 vals[2];
    sceKernelMemset(&req, 0, 32);
    sceNetStrncpy(req.name, ifname, 16);
    vals[0] = ev_mask;
    vals[1] = ev_arg;
    req.ptr = vals;
    return _sce_pspnet_ifioctl(NULL, 0x8020693Eu, &req, 1);
}

/* Subroutine sceNetConfigGetIfEventFlag - Address 0x0000217C */
s32 sceNetConfigGetIfEventFlag(const char *ifname, u32 *mask_out, u32 *arg_out)
{
    struct { char name[16]; void *ptr; u32 pad[3]; } req;
    u32 vals[2];
    sceKernelMemset(&req, 0, 32);
    sceNetStrncpy(req.name, ifname, 16);
    req.ptr = vals;
    sceKernelMemset(vals, 0, 8);
    s32 ret = _sce_pspnet_ifioctl(NULL, 0xC020693Eu, &req, 1);
    if (ret != 0)
        goto end;
    *mask_out = vals[0];
    *arg_out = vals[1];
end:
    return ret;
}

/* Subroutine sceNetConfigAddMulticastAddr - Address 0x00002218 */
s32 sceNetConfigAddMulticastAddr(const char *ifname, const u8 *mac)
{
    struct { char name[16]; u8 mac[6]; } req;
    sceKernelMemset(&req, 0, 22);
    sceNetStrncpy(req.name, ifname, 16);
    sceKernelMemcpy(req.mac, mac, 6);
    return _sce_pspnet_ifioctl(NULL, 0x801669FAu, &req, 1);
}

/* Subroutine sceNetConfigDelMulticastAddr - Address 0x0000228C */
s32 sceNetConfigDelMulticastAddr(const char *ifname, const u8 *mac)
{
    struct { char name[16]; u8 mac[6]; } req;
    sceKernelMemset(&req, 0, 22);
    sceNetStrncpy(req.name, ifname, 16);
    sceKernelMemcpy(req.mac, mac, 6);
    return _sce_pspnet_ifioctl(NULL, 0x801669FBu, &req, 1);
}
