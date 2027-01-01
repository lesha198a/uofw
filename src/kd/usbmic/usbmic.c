/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * uOFW/trunk/src/kd/usbmic/usbmic.c
 *
 * sceUSBMic_Driver: the USB driver of the "USB Accessory Mic", a USB audio class microphone (one AudioControl
 * interface, one AudioStreaming interface with an isochronous IN endpoint: 16-bit mono PCM at 44100 Hz).
 *
 * The microphone is driven in one of two ways, depending on sceUsbAccGetAuthStat():
 *  - 0 (the USB accessory link is up): the driver tells the microphone to start or stop streaming with interrupt
 *    reports sent through sceUsbAccIntrInReq();
 *  - otherwise: the host selects the streaming alternate setting itself (busEvent()).
 * Either way, the data arrives in 128-byte packets on endpoint 1 (recvComplete()), is collected in two 128-byte
 * buffers, and the capture thread (micThread()) copies them into the caller's buffer, downsampling if asked to.
 */

#include <common_imp.h>
#include <interruptman.h>
#include <sysmem_kernel.h>
#include <sysmem_sysclib.h>
#include <sysmem_utils_kernel.h>
#include <threadman_kernel.h>
#include <usbbus.h>
#include <usbmic.h>

SCE_MODULE_INFO("sceUSBMic_Driver", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_LOAD
    | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 1);
SCE_SDK_VERSION(SDK_VERSION);

/* Event flag bits. */
#define USBMIC_EVF_INPUT        0x001 /* an input is requested or in progress */
#define USBMIC_EVF_INPUT_END    0x002 /* the input ended */
#define USBMIC_EVF_DATA         0x004 /* a buffer is full, or the thread has a state change to handle */
#define USBMIC_EVF_STREAM_ON    0x010 /* the streaming alternate setting was selected */
#define USBMIC_EVF_STREAM_OFF   0x020 /* streaming stopped */
#define USBMIC_EVF_DETACHED     0x100 /* the microphone was unplugged */
#define USBMIC_EVF_EXIT         0x200 /* the capture thread must exit */

/* g_mic.state values. */
#define USBMIC_STATE_DONE       0 /* no input in progress */
#define USBMIC_STATE_INPUT      1 /* an input is in progress */
#define USBMIC_STATE_STOP       2 /* stop streaming (also the state before the first attach) */
#define USBMIC_STATE_RESTART    3 /* restart streaming at another sample rate, then go on with the input */

#define USBMIC_PACKET_SIZE      128 /* bytes in a data packet, i.e. 64 samples */
#define USBMIC_PACKET_SAMPLES   64
#define USBMIC_DEVICE_RATE      44 /* the rate the microphone sends at, in kHz */

/* sceUsbAccRegisterType() type of the microphone. */
#define USBMIC_ACC_TYPE         1

/* Interrupt report sent to the microphone. */
#define USBMIC_REPORT_START     1 /* followed by the 14-byte settings */
#define USBMIC_REPORT_STOP      2

/* sceUsbAcc_internal / sceUsbBus_driver imports no uOFW header declares. */
s32 sceUsbAccGetInfo(u64 *info);
s32 sceUsbAccGetAuthStat(void);
s32 sceUsbAccIntrInReq(struct UsbdDeviceReq *req);
s32 sceUsbAccRegisterType(u16 type);
s32 sceUsbAccUnregisterType(u16 type);
int sceUsbbdReqRecv(struct UsbdDeviceReq *req);

/* Interface descriptor followed by its endpoint / class-specific descriptors, as the bus driver reads them. */
typedef struct {
    struct InterfaceDescriptor desc;
    void *epDesc;
    void *csDesc;
    u32 csLen;
} UsbMicIfEntry;

/* Configuration descriptor and its interface list. */
typedef struct {
    u8 desc[9];
    struct UsbInterfaces *intfList;
    void *unk16;
    u32 unk20;
} UsbMicCfgEntry;

/* Endpoint descriptor and its class-specific descriptor. */
typedef struct {
    u8 desc[8];
    void *csDesc;
    u32 csLen;
    u8 unk16[16];
} UsbMicEpEntry;

/* What UsbDriver.confp / confp_hi point to. */
typedef struct {
    UsbMicCfgEntry *cfg;
    struct UsbInterfaces *intfList;
    UsbMicIfEntry *ifList;
    UsbMicEpEntry *ep;
} UsbMicConf;

/* One speed's descriptor set, built in the FPL block by buildDescriptors(). */
typedef struct {
    UsbMicCfgEntry cfg;
    struct UsbInterfaces intf[2];
    UsbMicIfEntry ifList[4];
    UsbMicEpEntry ep;
} UsbMicDescSet;

/* What UsbDriver.intp points to. */
typedef struct {
    s32 first;
    s32 unk4;
    s32 num;
} UsbMicIntp;

/* The microphone settings sent in a USBMIC_REPORT_START report. */
typedef struct {
    s16 unk[6];
    s16 rateKHz; /* sample rate asked by sceUsbMicInput(), in kHz */
} UsbMicCfg;

typedef struct {
    u8 *data;
    s32 fill; /* bytes received */
} UsbMicBuf;

typedef struct {
    s32 started; /* 0 */
    s32 initDone; /* 4 */
    s32 attached; /* 8 */
    s32 streaming; /* 12 */
    s32 state; /* 16 */
    UsbMicCfg cfg; /* 20 */
    s32 total; /* 36: samples asked */
    s32 remaining; /* 40: samples still to record */
    s16 *out; /* 44: where the next samples go */
    struct UsbdDeviceReq intrReq; /* 48: interrupt report to the microphone */
    u8 *report; /* 88 */
    struct UsbdDeviceReq recvReq; /* 92: data packet from endpoint 1 */
    u8 *recvBuf; /* 132 */
    UsbMicBuf bufs[2]; /* 136 */
    s32 readIdx; /* 152 */
    s32 writeIdx; /* 156 */
    SceUID threadId; /* 160 */
    SceUID evfId; /* 164 */
    SceUID fplId; /* 168 */
    s32 threadPrio; /* 172 */
} UsbMicState;

static s32 setConfig(const UsbMicCfg *cfg);
static s32 startInput(s32 maxSamples, s32 sampleRate, s16 *buf);
static int busEvent(int interface, int altSetting, int unused);
static int attach(int speed, void *arg2, void *arg3);
static int detach(int arg1, int arg2, int arg3);
static int accumCallback(int arg1, int arg2, int arg3);
static int driverStart(int size, void *args);
static int driverStop(int size, void *args);
static void intrComplete(struct UsbdDeviceReq *req);
static void recvComplete(struct UsbdDeviceReq *req);
static u8 *buildDescriptors(s32 speed, u8 *devDesc, UsbMicConf *conf, UsbMicDescSet *set);
static s32 micThread(SceSize args, void *argp);

/* Descriptor templates, copied into the FPL block for each speed. */
static const u8 g_devDescTemplate[20] = {
    0x12, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x00
};

static const UsbMicCfgEntry g_cfgTemplate = {
    { 0x09, 0x02, 0x64, 0x00, 0x02, 0x01, 0x00, 0xC0, 0x00 }, NULL, NULL, 0
};

static const struct UsbInterfaces g_intfTemplate[2] = {
    { { NULL, NULL }, 1 },
    { { NULL, NULL }, 2 }
};

/* Class-specific descriptors. */
static u8 g_acCsDesc[32] = { /* AudioControl: header, input terminal, output terminal */
    0x09, 0x24, 0x01, 0x00, 0x01, 0x1E, 0x00, 0x01, 0x01, 0x0C, 0x24, 0x02, 0x01, 0x01, 0x01, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x09, 0x24, 0x03, 0x02, 0x01, 0x03, 0x00, 0x01, 0x00
};

static u8 g_asCsDesc[20] = { /* AudioStreaming: general, format type I (1 channel, 16 bits, 44100 Hz) */
    0x07, 0x24, 0x01, 0x01, 0x01, 0x01, 0x00, 0x0B, 0x24, 0x02, 0x01, 0x01, 0x02, 0x10, 0x01, 0x44,
    0xAC, 0x00
};

/* The 7-byte audio endpoint descriptor, after two zero bytes counted in csLen. */
static u8 g_epCsDesc[12] = {
    0x00, 0x00, 0x07, 0x25, 0x01, 0x00, 0x00, 0x00, 0x00
};

static const UsbMicIfEntry g_ifTemplate[4] = {
    { { 0x09, 0x04, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x01 }, NULL, g_acCsDesc, 0x1E },
    { { 0x09, 0x04, 0x01, 0x00, 0x00, 0x01, 0x02, 0x00, 0x01 }, NULL, NULL, 0 },
    { { 0x09, 0x04, 0x01, 0x01, 0x01, 0x01, 0x02, 0x00, 0x01 }, NULL, g_asCsDesc, 0x12 },
    { { 0, 0, 0, 0, 0, 0, 0, 0, 0 }, NULL, NULL, 0 }
};

static const UsbMicEpEntry g_epTemplate = {
    { 0x09, 0x05, 0x01, 0x05, 0x00, 0x00, 0x00, 0x00 }, g_epCsDesc, 9, { 0 }
};

/* sceUsbAccGetInfo() data of the microphones that send their samples big-endian. */
static const u8 g_swapAccInfo[8] = { 0x4C, 0x05, 0x5B, 0x02, 0x01, 0x10, 0x01, 0x00 };

static struct {
    u8 bLength;
    u8 bDescriptorType;
    u16 bString[63];
} g_strDesc = {
    0x24, 0x03, { 'U', 'S', 'B', ' ', 'A', 'c', 'c', 'e', 's', 's', 'o', 'r', 'y', ' ', 'M', 'i', 'c' }
};

static struct UsbEndpoint g_endpoints[2] = {
    { 0, 0, 0 },
    { 1, 0, 0 }
};

static UsbMicIntp g_intp = { -1, 0, 2 };

static struct UsbDriver g_driver = {
    .name = "USBMicDriver",
    .endpoints = 2,
    .endp = g_endpoints,
    .intp = (struct UsbInterface *)&g_intp,
    .devp_hi = NULL,
    .confp_hi = NULL,
    .devp = NULL,
    .confp = NULL,
    .str = (struct StringDescriptor *)&g_strDesc,
    .recvctl = NULL,
    .func28 = busEvent,
    .attach = attach,
    .detach = detach,
    .unk34 = (int)accumCallback,
    .start_func = driverStart,
    .stop_func = driverStop,
    .link = NULL
};

/* Games whose capture thread runs at a higher priority. */
static const char *g_fastGames[18] = {
    "UCKS45012", "UCKS45044", "UCJS10009", "UCJS10033", "UCJS10034", "UCJS10035", "UCJS10050", "UCJS10051",
    "UCJS10053", "UCJS10054", "UCJS10066", "UCES00254", "UCAS40045", "UCAS40077", "UCAS40078", "NPUG80155",
    "NPUG80161", "NPUG80162"
};

static UsbMicState g_mic;

/* Set when the samples arrive big-endian (see g_swapAccInfo). */
static s32 g_swapSamples;

/* Subroutine sceUsbMicInputInitEx - Address 0x00000000 */
s32 sceUsbMicInputInitEx(SceUsbMicInputInitExParam *param)
{
    s32 oldK1;
    s32 ret;
    UsbMicCfg cfg; /* the original leaves cfg.rateKHz uninitialized */

    if (!g_mic.started)
        return SCE_ERROR_USBMIC_NOT_STARTED;

    oldK1 = pspShiftK1();
    ret = SCE_ERROR_USBMIC_INVALID_POINTER;
    if (param == NULL || !pspK1StaBufOk(param, sizeof(*param))) {
        pspSetK1(oldK1);
        return ret;
    }
    cfg.unk[0] = param->unk0;
    cfg.unk[1] = param->unk4;
    cfg.unk[2] = param->unk8;
    cfg.unk[3] = param->unk12;
    cfg.unk[4] = param->unk16;
    cfg.unk[5] = param->unk20;
    ret = setConfig(&cfg);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceUsbMicInputBlocking - Address 0x000000A4 */
s32 sceUsbMicInputBlocking(s32 maxSamples, s32 sampleRate, s16 *buf)
{
    s32 oldK1;
    s32 ret;
    u32 bits;

    if (!g_mic.started)
        return SCE_ERROR_USBMIC_NOT_STARTED;

    oldK1 = pspShiftK1();
    ret = startInput(maxSamples, sampleRate, buf);
    if (ret >= 0) {
        ret = sceKernelWaitEventFlag(g_mic.evfId, USBMIC_EVF_INPUT_END | USBMIC_EVF_DETACHED, SCE_KERNEL_EW_OR,
                                     &bits, NULL);
        if (ret >= 0) {
            ret = maxSamples;
            if (bits & USBMIC_EVF_DETACHED)
                ret = SCE_ERROR_USBMIC_NOT_CONNECTED;
        }
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceUsbMicGetInputLength - Address 0x00000140 */
s32 sceUsbMicGetInputLength(void)
{
    s32 intr;
    s32 ret;

    if (!g_mic.started)
        return SCE_ERROR_USBMIC_NOT_STARTED;

    ret = SCE_ERROR_USBMIC_NO_INPUT;
    intr = sceKernelCpuSuspendIntr();
    if (g_mic.total != 0)
        ret = g_mic.total - g_mic.remaining;
    sceKernelCpuResumeIntr(intr);
    return ret;
}

/* Subroutine sceUsbMicWaitInputEnd - Address 0x000001AC */
s32 sceUsbMicWaitInputEnd(void)
{
    s32 oldK1;
    s32 ret;
    u32 bits;

    if (!g_mic.started)
        return SCE_ERROR_USBMIC_NOT_STARTED;

    if (g_mic.total == 0)
        return SCE_ERROR_USBMIC_NO_INPUT;

    oldK1 = pspShiftK1();
    ret = sceKernelWaitEventFlag(g_mic.evfId, USBMIC_EVF_INPUT_END | USBMIC_EVF_DETACHED, SCE_KERNEL_EW_OR, &bits,
                                 NULL);
    pspSetK1(oldK1);
    if (ret >= 0 && (bits & USBMIC_EVF_DETACHED))
        ret = SCE_ERROR_USBMIC_NOT_CONNECTED;
    return ret;
}

/* Subroutine sceUsbMicPollInputEnd - Address 0x00000238 */
s32 sceUsbMicPollInputEnd(void)
{
    s32 oldK1;
    s32 intr;
    s32 ret;

    if (!g_mic.started)
        return SCE_ERROR_USBMIC_NOT_STARTED;

    oldK1 = pspShiftK1();
    intr = sceKernelCpuSuspendIntr();
    ret = SCE_ERROR_USBMIC_NOT_CONNECTED;
    if (g_mic.attached)
        ret = (g_mic.state != USBMIC_STATE_DONE);
    sceKernelCpuResumeIntr(intr);
    pspSetK1(oldK1);
    return ret;
}

/*
 * Stores the settings and forgets the last input. Over the accessory link, a streaming microphone is told to stop
 * (by the thread, see micThread()) and this waits until it has.
 */
/* Subroutine sub_000002B8 - Address 0x000002B8 */
static s32 setConfig(const UsbMicCfg *cfg)
{
    s32 intr;
    s32 ret;
    u32 bits;

    intr = sceKernelCpuSuspendIntr();
    g_mic.cfg = *cfg;
    g_mic.total = 0;
    g_mic.remaining = 0;
    g_mic.out = NULL;
    if (sceUsbAccGetAuthStat() == 0 && g_mic.streaming) {
        sceKernelSetEventFlag(g_mic.evfId, USBMIC_EVF_DATA);
        g_mic.state = USBMIC_STATE_STOP;
    }
    sceKernelCpuResumeIntr(intr);

    ret = 0;
    if (sceUsbAccGetAuthStat() == 0)
        ret = sceKernelWaitEventFlag(g_mic.evfId, USBMIC_EVF_STREAM_OFF | USBMIC_EVF_DETACHED, SCE_KERNEL_EW_OR,
                                     &bits, NULL);
    g_mic.initDone = 1;
    return ret;
}

/*
 * Starts an input of maxSamples samples at sampleRate into buf (NULL: stop the input). Runs with the caller's K1
 * shifted.
 */
/* Subroutine sub_000003C4 - Address 0x000003C4 */
static s32 startInput(s32 maxSamples, s32 sampleRate, s16 *buf)
{
    s32 intr;
    s32 ret;
    s16 oldRate;

    intr = sceKernelCpuSuspendIntr();
    if (!g_mic.initDone)
        ret = SCE_ERROR_NOT_INITIALIZED;
    else if (!g_mic.attached)
        ret = SCE_ERROR_USBMIC_NOT_CONNECTED;
    else if (maxSamples <= 0 || (maxSamples % USBMIC_PACKET_SAMPLES) != 0)
        ret = SCE_ERROR_USBMIC_INVALID_MAX_SAMPLES;
    else if (sampleRate != 44100 && sampleRate != 22050 && sampleRate != 11025)
        ret = SCE_ERROR_USBMIC_INVALID_SAMPLERATE;
    else if (!pspK1DynBufOk(buf, maxSamples * sizeof(s16)))
        ret = SCE_ERROR_USBMIC_INVALID_POINTER;
    else if (g_mic.state != USBMIC_STATE_DONE)
        ret = SCE_ERROR_USBMIC_BUSY;
    else {
        oldRate = g_mic.cfg.rateKHz;
        g_mic.remaining = maxSamples;
        g_mic.total = maxSamples;
        g_mic.out = buf;
        g_mic.cfg.rateKHz = sampleRate / 1000;
        sceKernelClearEventFlag(g_mic.evfId, ~USBMIC_EVF_INPUT_END);
        sceKernelSetEventFlag(g_mic.evfId, USBMIC_EVF_INPUT);
        if (buf == NULL) {
            g_mic.state = USBMIC_STATE_STOP;
            sceKernelSetEventFlag(g_mic.evfId, USBMIC_EVF_DATA);
        } else if (g_mic.streaming && g_mic.cfg.rateKHz != oldRate) {
            /* The microphone was told the old rate: restart its streaming. */
            g_mic.state = USBMIC_STATE_RESTART;
            sceKernelSetEventFlag(g_mic.evfId, USBMIC_EVF_DATA);
        } else
            g_mic.state = USBMIC_STATE_INPUT;
        ret = 0;
    }
    sceKernelCpuResumeIntr(intr);
    return ret;
}

/* The host selected an alternate setting: setting 1 of interface 1 starts streaming, setting 0 stops it. */
/* Subroutine sub_00000558 - Address 0x00000558 */
static int busEvent(int interface, int altSetting, int unused __attribute__((unused)))
{
    s32 i;

    if (interface != 1)
        return 0;

    if (altSetting != 0) {
        sceKernelClearEventFlag(g_mic.evfId, ~(USBMIC_EVF_DATA | USBMIC_EVF_STREAM_OFF));
        sceKernelSetEventFlag(g_mic.evfId, USBMIC_EVF_STREAM_ON);
        for (i = 0; i < 2; i++)
            g_mic.bufs[i].fill = 0;
        g_mic.readIdx = 0;
        g_mic.writeIdx = 0;
        sceKernelDcacheInvalidateRange(g_mic.recvBuf, USBMIC_PACKET_SIZE);
        sceUsbbdReqRecv(&g_mic.recvReq);
    } else {
        sceKernelClearEventFlag(g_mic.evfId, ~USBMIC_EVF_STREAM_ON);
        sceKernelSetEventFlag(g_mic.evfId, USBMIC_EVF_STREAM_OFF);
    }
    g_mic.streaming = altSetting;
    return 0;
}

/* Subroutine sub_00000624 - Address 0x00000624 */
static int attach(int speed __attribute__((unused)), void *arg2 __attribute__((unused)),
                  void *arg3 __attribute__((unused)))
{
    u8 info[8];

    if (g_mic.attached)
        return 0;

    g_mic.attached = 1;
    g_mic.state = USBMIC_STATE_DONE;
    sceKernelClearEventFlag(g_mic.evfId, 0);
    sceKernelSetEventFlag(g_mic.evfId, USBMIC_EVF_STREAM_OFF);
    if (sceUsbAccGetInfo((u64 *)info) == 0 && memcmp(info, g_swapAccInfo, sizeof(info)) == 0)
        g_swapSamples = 1;
    return 0;
}

/* Subroutine sub_000006B4 - Address 0x000006B4 */
static int driverStart(int size __attribute__((unused)), void *args __attribute__((unused)))
{
    s32 i;
    u8 *block;
    u8 *p;

    /*
     * One block for everything: the interrupt report (64 bytes), the receive packet (128), the two sample buffers
     * (2 x 128), then the high-speed and full-speed descriptors (2 x (20 + 16 + 176)).
     */
    g_mic.fplId = sceKernelCreateFpl("SceUsbMic", 1, 0x100, 872, 1, NULL);
    if (g_mic.fplId < 0)
        return -1;

    if (sceKernelTryAllocateFpl(g_mic.fplId, (void **)&block) < 0)
        goto fail_fpl;

    g_mic.report = block;
    g_mic.recvBuf = block + 64;
    p = block + 192;
    for (i = 0; i < 2; i++) {
        g_mic.bufs[i].data = p;
        p += USBMIC_PACKET_SIZE;
        g_mic.bufs[i].fill = 0;
    }

    g_driver.devp_hi = p;
    g_driver.confp_hi = p + 20;
    p = buildDescriptors(2, p, (UsbMicConf *)(p + 20), (UsbMicDescSet *)(p + 36));
    g_driver.devp = p;
    g_driver.confp = p + 20;
    buildDescriptors(1, p, (UsbMicConf *)(p + 20), (UsbMicDescSet *)(p + 36));

    g_mic.threadId = sceKernelCreateThread("SceUsbMic", micThread, g_mic.threadPrio, 0x1000, 0x00100001, NULL);
    if (g_mic.threadId < 0)
        goto fail_fpl;

    g_mic.evfId = sceKernelCreateEventFlag("SceUsbMic", SCE_KERNEL_EA_MULTI | 0x1, USBMIC_EVF_DETACHED, NULL);
    if (g_mic.evfId < 0)
        goto fail_thread;

    g_mic.intrReq.endp = NULL;
    g_mic.intrReq.data = g_mic.report;
    g_mic.intrReq.size = 64;
    g_mic.intrReq.unkc = 0;
    g_mic.intrReq.func = intrComplete;
    g_mic.intrReq.recvsize = 0;
    g_mic.intrReq.retcode = 0;
    g_mic.intrReq.unk1c = 0;
    g_mic.intrReq.arg = NULL;

    g_mic.recvReq.endp = &g_endpoints[1];
    g_mic.recvReq.data = g_mic.recvBuf;
    g_mic.recvReq.size = USBMIC_PACKET_SIZE;
    g_mic.recvReq.unkc = 0;
    g_mic.recvReq.func = recvComplete;
    g_mic.recvReq.recvsize = 0;
    g_mic.recvReq.retcode = 0;
    g_mic.recvReq.unk1c = 0;
    g_mic.recvReq.arg = NULL;

    g_mic.initDone = 0;
    g_mic.attached = 0;
    g_mic.streaming = 0;
    for (i = 0; i < 6; i++)
        g_mic.cfg.unk[i] = 0;
    g_mic.cfg.rateKHz = 0;
    g_mic.total = 0;
    g_mic.remaining = 0;
    g_mic.out = NULL;
    g_mic.readIdx = 0;
    g_mic.writeIdx = 0;
    g_mic.state = USBMIC_STATE_STOP;
    for (i = 0; i < 2; i++)
        g_endpoints[i].transferred = 0;

    *(u16 *)g_mic.report = 1;
    if (sceUsbAccRegisterType(USBMIC_ACC_TYPE) < 0) {
        sceKernelDeleteEventFlag(g_mic.evfId);
        goto fail_thread;
    }

    sceKernelStartThread(g_mic.threadId, 0, NULL);
    g_mic.started = 1;
    g_swapSamples = 0;
    return 0;

fail_thread:
    sceKernelDeleteThread(g_mic.threadId);
fail_fpl:
    sceKernelDeleteFpl(g_mic.fplId);
    return -1;
}

/* Subroutine sub_00000958 - Address 0x00000958 */
static int driverStop(int size __attribute__((unused)), void *args __attribute__((unused)))
{
    sceUsbAccUnregisterType(USBMIC_ACC_TYPE);
    sceKernelSetEventFlag(g_mic.evfId, USBMIC_EVF_EXIT);
    sceKernelWaitThreadEnd(g_mic.threadId, NULL);
    sceKernelDeleteThread(g_mic.threadId);
    sceKernelDeleteEventFlag(g_mic.evfId);
    sceKernelDeleteFpl(g_mic.fplId);
    g_mic.started = 0;
    return 0;
}

/* Subroutine module_start - Address 0x000009C4 */
s32 module_start(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    SceGameInfo *info;
    u32 i;

    g_mic.threadPrio = 16;
    info = sceKernelGetGameInfo();
    if (info != NULL) {
        for (i = 0; i < 18; i++) {
            if (strncmp((char *)info->param_product_string, g_fastGames[i], 9) == 0) {
                g_mic.threadPrio--;
                break;
            }
        }
    }

    if (sceUsbbdRegister(&g_driver) < 0)
        return SCE_KERNEL_NO_RESIDENT;

    g_mic.started = 0;
    return SCE_KERNEL_RESIDENT;
}

/* Subroutine sceUsbMicInputInit - Address 0x00000A7C */
s32 sceUsbMicInputInit(s32 unk1, s32 unk2, s32 unk3)
{
    s32 oldK1;
    s32 ret;
    UsbMicCfg cfg; /* the original leaves cfg.rateKHz uninitialized */

    if (!g_mic.started)
        return SCE_ERROR_USBMIC_NOT_STARTED;

    oldK1 = pspShiftK1();
    cfg.unk[0] = unk1;
    cfg.unk[1] = unk2;
    cfg.unk[2] = unk3;
    cfg.unk[3] = 0;
    cfg.unk[4] = 3;
    cfg.unk[5] = 2;
    ret = setConfig(&cfg);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceUsbMicInput - Address 0x00000AE4 */
s32 sceUsbMicInput(s32 maxSamples, s32 sampleRate, s16 *buf)
{
    s32 oldK1;
    s32 ret;

    if (!g_mic.started)
        return SCE_ERROR_USBMIC_NOT_STARTED;

    oldK1 = pspShiftK1();
    ret = startInput(maxSamples, sampleRate, buf);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine module_stop - Address 0x00000B24 */
s32 module_stop(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    if (sceUsbbdUnregister(&g_driver) < 0)
        return SCE_KERNEL_STOP_FAIL;
    return SCE_KERNEL_STOP_SUCCESS;
}

/* Subroutine sub_00000B48 - Address 0x00000B48 */
static void intrComplete(struct UsbdDeviceReq *req __attribute__((unused)))
{
}

/*
 * A data packet arrived: append it to the current sample buffer. A full buffer wakes the thread up; when both are
 * full, the oldest is dropped. Then receive the next packet, unless the input is being stopped.
 */
/* Subroutine sub_00000B50 - Address 0x00000B50 */
static void recvComplete(struct UsbdDeviceReq *req)
{
    UsbMicBuf *buf;
    u8 *src;
    s32 left;
    s32 n;

    if (req->retcode < 0)
        return;

    buf = &g_mic.bufs[g_mic.writeIdx];
    left = req->recvsize;
    src = req->data;
    while (left != 0) {
        n = USBMIC_PACKET_SIZE - buf->fill;
        if ((u32)left < (u32)n)
            n = left;
        memcpy(buf->data + buf->fill, src, n);
        buf->fill += n;
        left -= n;
        src += n;
        if ((u32)buf->fill >= USBMIC_PACKET_SIZE) {
            g_mic.writeIdx ^= 1;
            buf = &g_mic.bufs[g_mic.writeIdx];
            sceKernelSetEventFlag(g_mic.evfId, USBMIC_EVF_DATA);
            if (g_mic.writeIdx == g_mic.readIdx) {
                g_mic.bufs[g_mic.writeIdx].fill = 0;
                g_mic.readIdx ^= 1;
            }
        }
    }

    if ((u32)g_mic.state < USBMIC_STATE_STOP) {
        sceKernelDcacheInvalidateRange(req->data, USBMIC_PACKET_SIZE);
        sceUsbbdReqRecv(req);
    }
}

/* Subroutine sub_00000CA8 - Address 0x00000CA8 */
static int detach(int arg1 __attribute__((unused)), int arg2 __attribute__((unused)), int arg3 __attribute__((unused)))
{
    s32 i;

    if (!g_mic.attached)
        return 0;

    g_mic.state = USBMIC_STATE_STOP;
    g_mic.attached = 0;
    g_mic.streaming = 0;
    for (i = 0; i < 2; i++)
        g_endpoints[i].transferred = 0;
    sceKernelClearEventFlag(g_mic.evfId, 0);
    sceKernelSetEventFlag(g_mic.evfId, USBMIC_EVF_DETACHED);
    g_swapSamples = 0;
    return 0;
}

/* Subroutine sub_00000D2C - Address 0x00000D2C */
static int accumCallback(int arg1 __attribute__((unused)), int arg2 __attribute__((unused)), int arg3)
{
    u8 *p = *(u8 **)arg3;
    u8 *q = *(u8 **)(p + 16);

    q[8] += (u8)g_intp.unk4;
    return 0;
}

/*
 * Builds one speed's descriptors from the templates: the device descriptor in devDesc, the descriptor set in set,
 * and the pointers to its parts in conf. Returns the end of set.
 */
/* Subroutine sub_00000D4C - Address 0x00000D4C */
static u8 *buildDescriptors(s32 speed, u8 *devDesc, UsbMicConf *conf, UsbMicDescSet *set)
{
    conf->cfg = &set->cfg;
    conf->intfList = set->intf;
    conf->ifList = set->ifList;
    conf->ep = &set->ep;

    __builtin_memcpy(devDesc, g_devDescTemplate, sizeof(g_devDescTemplate));
    __builtin_memcpy(conf->cfg, &g_cfgTemplate, sizeof(g_cfgTemplate));
    __builtin_memcpy(conf->intfList, g_intfTemplate, sizeof(g_intfTemplate));
    __builtin_memcpy(conf->ifList, g_ifTemplate, sizeof(g_ifTemplate));
    __builtin_memcpy(conf->ep, &g_epTemplate, sizeof(g_epTemplate));

    conf->cfg->intfList = conf->intfList;
    conf->intfList[0].infp[0] = &conf->ifList[0].desc;
    conf->intfList[1].infp[0] = &conf->ifList[1].desc;
    conf->ifList[2].epDesc = conf->ep;
    *(u16 *)&conf->ep->desc[4] = USBMIC_PACKET_SIZE; /* wMaxPacketSize */

    devDesc[7] = 64; /* bMaxPacketSize0 */
    conf->ep->desc[6] = (speed == 2) ? 4 : 1; /* bInterval */
    return (u8 *)(set + 1);
}

/*
 * The capture thread: once an input is requested, starts the microphone, copies each full sample buffer into the
 * caller's buffer, then stops the microphone at the end of the input or on a STOP / RESTART request.
 */
/* Subroutine sub_00000FC8 - Address 0x00000FC8 */
static s32 micThread(SceSize args __attribute__((unused)), void *argp __attribute__((unused)))
{
    s32 intr;
    s32 i;
    s32 j;
    s32 step;
    s32 sum;
    s16 *src;
    UsbMicBuf *buf;
    u32 bits;

    for (;;) {
        if (sceKernelWaitEventFlag(g_mic.evfId, USBMIC_EVF_INPUT | USBMIC_EVF_EXIT, SCE_KERNEL_EW_OR, &bits,
                                   NULL) < 0)
            break;
        if (bits & USBMIC_EVF_EXIT)
            break;

        /* Start the microphone. */
        intr = sceKernelCpuSuspendIntr();
        if (!g_mic.attached) {
            sceKernelCpuResumeIntr(intr);
            continue;
        }
        if (sceUsbAccGetAuthStat() != 0) {
            if (g_mic.streaming && g_mic.recvReq.retcode <= 0)
                sceUsbbdReqRecv(&g_mic.recvReq);
        } else {
            if (g_mic.intrReq.retcode > 0) {
                sceKernelCpuResumeIntr(intr);
                continue;
            }
            g_mic.report[2] = USBMIC_REPORT_START;
            g_mic.report[3] = 14;
            memcpy(g_mic.report + 4, &g_mic.cfg, 14);
            if (sceUsbAccIntrInReq(&g_mic.intrReq) < 0) {
                sceKernelCpuResumeIntr(intr);
                continue;
            }
            g_mic.streaming = 1;
        }
        sceKernelCpuResumeIntr(intr);

        if (sceKernelWaitEventFlag(g_mic.evfId, USBMIC_EVF_STREAM_ON | USBMIC_EVF_DETACHED, SCE_KERNEL_EW_OR, &bits,
                                   NULL) < 0)
            break;
        if (bits & USBMIC_EVF_DETACHED)
            continue;

        /* Copy the samples. */
        if ((u32)(g_mic.state - USBMIC_STATE_STOP) >= 2) {
            for (;;) {
                if (sceKernelWaitEventFlag(g_mic.evfId, USBMIC_EVF_DATA | USBMIC_EVF_DETACHED, SCE_KERNEL_EW_OR,
                                           &bits, NULL) < 0 || (bits & USBMIC_EVF_DETACHED))
                    break;

                intr = sceKernelCpuSuspendIntr();
                if ((u32)(g_mic.state - USBMIC_STATE_STOP) < 2) {
                    sceKernelCpuResumeIntr(intr);
                    break;
                }
                if (g_mic.out == NULL) {
                    sceKernelClearEventFlag(g_mic.evfId, ~USBMIC_EVF_INPUT);
                    sceKernelSetEventFlag(g_mic.evfId, USBMIC_EVF_INPUT_END);
                    sceKernelCpuResumeIntr(intr);
                    break;
                }

                buf = &g_mic.bufs[g_mic.readIdx];
                if (sceUsbAccGetAuthStat() == 0) {
                    if (g_swapSamples) {
                        /* This microphone sends big-endian samples. */
                        u32 *in = (u32 *)buf->data;
                        u32 *out = (u32 *)g_mic.out;

                        for (i = 0; i < USBMIC_PACKET_SIZE / 4; i++)
                            *out++ = pspWsbh(*in++);
                    } else
                        __builtin_memcpy(g_mic.out, buf->data, USBMIC_PACKET_SIZE);
                    g_mic.out += USBMIC_PACKET_SAMPLES;
                    g_mic.remaining -= USBMIC_PACKET_SAMPLES;
                } else if (g_mic.cfg.rateKHz == USBMIC_DEVICE_RATE) {
                    __builtin_memcpy(g_mic.out, buf->data, USBMIC_PACKET_SIZE);
                    g_mic.out += USBMIC_PACKET_SAMPLES;
                    g_mic.remaining -= USBMIC_PACKET_SAMPLES;
                } else {
                    /* Downsample: average each group of step samples. */
                    step = USBMIC_DEVICE_RATE / g_mic.cfg.rateKHz;
                    src = (s16 *)buf->data;
                    for (i = 0; i < USBMIC_PACKET_SAMPLES; i += step) {
                        sum = 0;
                        for (j = 0; j < step; j++)
                            sum += *src++;
                        *g_mic.out++ = sum / step;
                    }
                    g_mic.remaining -= USBMIC_PACKET_SAMPLES / step;
                }
                buf->fill = 0;
                g_mic.readIdx ^= 1;
                if (g_mic.readIdx == g_mic.writeIdx)
                    sceKernelClearEventFlag(g_mic.evfId, ~USBMIC_EVF_DATA);
                if (g_mic.remaining == 0) {
                    sceKernelClearEventFlag(g_mic.evfId, ~USBMIC_EVF_INPUT);
                    sceKernelSetEventFlag(g_mic.evfId, USBMIC_EVF_INPUT_END);
                    g_mic.out = NULL;
                    g_mic.state = USBMIC_STATE_DONE;
                }
                sceKernelCpuResumeIntr(intr);
            }
        }

        /* Stop the microphone. */
        intr = sceKernelCpuSuspendIntr();
        if (!g_mic.attached) {
            sceKernelCpuResumeIntr(intr);
            continue;
        }
        if (sceUsbAccGetAuthStat() != 0) {
            sceKernelClearEventFlag(g_mic.evfId, ~USBMIC_EVF_DATA);
            for (i = 0; i < 2; i++)
                g_mic.bufs[i].fill = 0;
            g_mic.readIdx = 0;
            g_mic.writeIdx = 0;
        } else {
            if (g_mic.intrReq.retcode > 0) {
                sceKernelCpuResumeIntr(intr);
                continue;
            }
            g_mic.report[2] = USBMIC_REPORT_STOP;
            g_mic.report[3] = 0;
            if (sceUsbAccIntrInReq(&g_mic.intrReq) < 0) {
                sceKernelCpuResumeIntr(intr);
                continue;
            }
            sceKernelCpuResumeIntr(intr);

            if (sceKernelWaitEventFlag(g_mic.evfId, USBMIC_EVF_STREAM_OFF | USBMIC_EVF_DETACHED, SCE_KERNEL_EW_OR,
                                       &bits, NULL) < 0)
                break;
            if (bits & USBMIC_EVF_DETACHED)
                continue;
            intr = sceKernelCpuSuspendIntr();
        }
        if (g_mic.state == USBMIC_STATE_STOP) {
            sceKernelClearEventFlag(g_mic.evfId, ~USBMIC_EVF_INPUT);
            sceKernelSetEventFlag(g_mic.evfId, USBMIC_EVF_INPUT_END);
            g_mic.state = USBMIC_STATE_DONE;
        } else
            g_mic.state = (g_mic.state == USBMIC_STATE_RESTART) ? USBMIC_STATE_INPUT : USBMIC_STATE_DONE;
        sceKernelCpuResumeIntr(intr);
    }
    return 0;
}
