/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceUSB_Stor_Boot_Driver (usbstorboot.prx): activation of the PSP for PlayStation Store content over USB, while the
 * PSP is in USB mode. It registers two handlers with the USB mass storage driver for vendor SCSI commands: opcode
 * 0xFC, bytes 3-6 "PSPi", the command code in byte 2.
 *
 * - From a PS3 (0x92-0x99): a two-step mutual authentication with sceSemawm, then commands to read the IDPS, query,
 *   write (encrypted with the session key) or remove the activation file flash2:/act.dat, and set the secure clock.
 * - From a PC (0x9F-0xA2, Media Go): an authentication with scePcact, then the activation data is written to
 *   flash2:/act.dat; or its account ID is read back.
 *
 * On failure the handlers fill the sense data: key 5 / code 0x24 (invalid field in CDB) for a malformed command,
 * 4 / 0x44 (internal target failure) for an I/O error, and vendor key 9 with codes 0x80-0x8B for the rest.
 */

#include <common_imp.h>

#include <iofilemgr_kernel.h>
#include <rtc.h>
#include <semawm.h>
#include <sysmem_sysclib.h>
#include <sysmem_user.h>
#include <threadman_kernel.h>
#include <usbstor.h>

SCE_MODULE_INFO("sceUSB_Stor_Boot_Driver", SCE_MODULE_KERNEL | SCE_MODULE_KIRK_SEMAPHORE_LIB
    | SCE_MODULE_ATTR_EXCLUSIVE_START | SCE_MODULE_ATTR_EXCLUSIVE_LOAD, 1, 6);
SCE_SDK_VERSION(0x06060002); /* not SDK_VERSION: this module was built with 6.60.0002 */

/* Imports without a header yet. */
s32 sceNpDrmGetIDps(u8 *idps);
s32 sceNpDrmVerifyAct(void *act);
s32 sceNpDrmDecActivation(void *act, void *key);
s32 scePcactAuth1BB(u8 type, u8 *idps, void *in, u64 *time, void *out, void *ctx);
s32 scePcactAuth2BB(void *in, void *ctx, void *key);
s32 sceRtc_driver_66054C2A(u64 *tick); /* the same function as sceRtcSetCurrentSecureTick() */
s32 sceRtc_driver_89FA4262(u64 *destTick, const u64 *srcTick, u64 numSecs); /* sceRtcTickAddSeconds() */
s32 sceRtc_driver_CEEF238F(u64 *tick); /* sceRtcGetCurrentSecureTick() */

#define ACT_PATH                    "flash2:/act.dat"
#define ACT_SIZE                    0x1038 /* size of the activation file */

#define USB_TIMEOUT                 1000000

/* The vendor command block. */
#define CDB_OPCODE                  0
#define CDB_CODE                    2
#define CDB_SIGNATURE               3 /* 4 bytes, "PSPi" */
#define VENDOR_OPCODE               0xFC

#define CDB_LEN16(cdb)              (((cdb)[7] << 8) | (cdb)[8])
#define CDB_LEN32(cdb)              (((cdb)[8] << 24) | ((cdb)[9] << 16) | ((cdb)[10] << 8) | (cdb)[11])

/* PS3 commands. */
#define PS3_CMD_AUTH_RECV           0x92 /* receive the challenge of step cdb[10] (1 or 2) */
#define PS3_CMD_AUTH_SEND           0x93 /* send the answer of the last step */
#define PS3_CMD_GET_IDPS            0x94
#define PS3_CMD_GET_ACT_INFO        0x95 /* send the size and the account ID of act.dat */
#define PS3_CMD_SET_ACT             0x96
#define PS3_CMD_REMOVE_ACT          0x97
#define PS3_CMD_SET_TIME            0x99

/* PC commands. */
#define PC_CMD_AUTH1                0x9F /* receive the request of type cdb[9] */
#define PC_CMD_AUTH1_RESULT         0xA0 /* send its answer */
#define PC_CMD_SET_ACT              0xA1
#define PC_CMD_GET_ACT_ID           0xA2

/* Sense data. */
#define SENSE_KEY                   1
#define SENSE_ASC                   2
#define SENSE_ASCQ                  3
#define SENSE_KEY_HARDWARE_ERROR    4
#define SENSE_KEY_ILLEGAL_REQUEST   5
#define SENSE_KEY_VENDOR            9
#define SENSE_ASC_INVALID_FIELD     0x24
#define SENSE_ASC_INTERNAL_FAILURE  0x44
#define SENSE_ASC_AUTH_FAILED       ((s8)0x80)
#define SENSE_ASC_BAD_STATE         ((s8)0x81)
#define SENSE_ASC_NO_ACT            ((s8)0x82)
#define SENSE_ASC_ACT_EXISTS        ((s8)0x83)
#define SENSE_ASC_BAD_ACT           ((s8)0x84)
#define SENSE_ASC_BAD_TIME          ((s8)0x85)
#define SENSE_ASC_NO_TIME           ((s8)0x89)
#define SENSE_ASC_LOCKED            ((s8)0x8A)
#define SENSE_ASC_BAD_REQUEST       ((s8)0x8B)

/* State of the PS3 protocol. */
enum {
    PS3_STATE_IDLE = 0,
    PS3_STATE_SESSION,      /* sceSemawm session started */
    PS3_STATE_STEP1_DONE,   /* answer of step 1 ready */
    PS3_STATE_STEP1_SENT,
    PS3_STATE_STEP2_DONE,
    PS3_STATE_AUTHENTICATED
};

/* State of the PC protocol. */
enum {
    PC_STATE_IDLE = 0,
    PC_STATE_AUTH1_DONE,    /* answer of an auth1 request ready */
    PC_STATE_AUTH1_SENT     /* answer of an auth1 request of type 0 sent: act data expected */
};

/* Microseconds from 0001-01-01 (an RTC tick) to 1970-01-01. */
#define UNIX_EPOCH_TICK             62135596800000000ULL

/* The first 16 bytes of an activation file: the account ID. */
typedef struct {
    u8 id[16];
} SceActId;

/* Answer of PS3_CMD_GET_ACT_INFO. */
typedef struct {
    u32 size;       /* big endian: ACT_SIZE, or -1 without an activation file */
    SceActId id;    /* zeroed without an activation file */
} SceActInfo;

s32 ps3Command(void *unk, u8 *cdb, s8 *sense);
s32 ps3Event(u32 event);
s32 ps3Start(void);
s32 ps3Stop(void);
s32 pcCommand(void *unk, u8 *cdb, s8 *sense);
s32 pcEvent(u32 event);
s32 pcStart(void);
s32 pcStop(void);

/* 0x00001AEC, 0x00001B14 */
static const u8 g_signature[4] = { 'P', 'S', 'P', 'i' };

/* 0x00001B50 */
SceUsbstorHandler g_ps3Handler = { 0x40, 0, 0, 1, ps3Command, ps3Event, ps3Start, ps3Stop };
/* 0x00001B64 */
SceUsbstorHandler g_pcHandler = { 0x40, 0, 0, 1, pcCommand, pcEvent, pcStart, pcStop };

/* 0x00001B80 */
struct {
    s32 state;
    u8 *buf;        /* 0x1040 bytes: received data */
    u8 *out;        /* 64 bytes: data to send */
    SceUID fpl;
} g_ps3;

/* 0x00001B90 */
struct {
    s32 state;
    u32 type;       /* type of the last auth1 request */
    u64 lockTick;   /* no auth1 request of type 0 before this secure tick */
    u8 *out;        /* 128 bytes: data to send */
    u8 *buf;        /* 0x1090 bytes: received data */
    SceUID fpl;
} g_pc;

/* 0x00001BB0 */
u8 g_semawmCtx[64];
/* 0x00001BF0 */
u8 g_pcactCtx[64];
/* 0x00001C30 */
u8 g_actKey[16];

s32 ps3OpenSession(void);
s32 ps3CloseSession(void);
s32 ps3AuthStep1(void *in, void *out);
s32 ps3AuthStep2(void *in, void *out);
s32 ps3Decrypt(void *buf, SceSize size);
s32 pcAuth1(u32 type, u8 *idps, void *in, u64 *tick, void *out);
s32 pcAuth2(void *in);
s32 pcDecAct(void *act);

/* Subroutine sub_00000000 - Address 0x00000000 */
static s32 ps3ReadAct(void *buf, SceSize size)
{
    SceUID fd;
    s32 ret;

    fd = sceIoOpen(ACT_PATH, SCE_O_RDONLY, 0);
    ret = fd;
    if (fd >= 0) {
        ret = sceIoRead(fd, buf, size);
        sceIoClose(fd);
    }
    return ret;
}

/* Subroutine sub_00000074 - Address 0x00000074 */
static s32 pcReadAct(void *buf, SceSize size)
{
    SceUID fd;
    s32 ret;

    fd = sceIoOpen(ACT_PATH, SCE_O_RDONLY, 0);
    ret = fd;
    if (fd >= 0) {
        ret = sceIoRead(fd, buf, size);
        sceIoClose(fd);
    }
    return ret;
}

/* Subroutine sub_000000E8 - Address 0x000000E8 */
static s32 ps3WriteAct(void *buf, SceSize size)
{
    SceUID fd;
    s32 ret;

    fd = sceIoOpen(ACT_PATH, SCE_O_RDWR | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    ret = fd;
    if (fd >= 0) {
        ret = sceIoWrite(fd, buf, size);
        sceIoClose(fd);
    }
    return ret;
}

/* Subroutine sub_0000015C - Address 0x0000015C */
static s32 pcWriteAct(void *buf, SceSize size)
{
    SceUID fd;
    s32 ret;

    fd = sceIoOpen(ACT_PATH, SCE_O_RDWR | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    ret = fd;
    if (fd >= 0) {
        ret = sceIoWrite(fd, buf, size);
        sceIoClose(fd);
    }
    return ret;
}

static s32 ps3CmdAuthRecv(u8 *cdb, s8 *sense);
static s32 ps3CmdAuthSend(u8 *cdb, s8 *sense);
static s32 ps3CmdGetIdps(u8 *cdb, s8 *sense);
static s32 ps3CmdGetActInfo(u8 *cdb, s8 *sense);
static s32 ps3CmdSetAct(u8 *cdb, s8 *sense);
static s32 ps3CmdRemoveAct(u8 *cdb, s8 *sense);
static s32 ps3CmdSetTime(u8 *cdb, s8 *sense);
static s32 pcCmdAuth1(u8 *cdb, s8 *sense);
static s32 pcCmdAuth1Result(u8 *cdb, s8 *sense);
static s32 pcCmdSetAct(u8 *cdb, s8 *sense);
static s32 pcCmdGetActId(u8 *cdb, s8 *sense);

/* Subroutine sub_000001D0 - Address 0x000001D0 */
s32 ps3Command(void *unk __attribute__((unused)), u8 *cdb, s8 *sense)
{
    s32 ret;

    if (cdb[CDB_OPCODE] != VENDOR_OPCODE)
        return SCE_USBSTOR_CMD_NOT_HANDLED;
    if (memcmp(&cdb[CDB_SIGNATURE], g_signature, sizeof(g_signature)) != 0)
        return SCE_USBSTOR_CMD_NOT_HANDLED;

    switch (cdb[CDB_CODE]) {
    case PS3_CMD_AUTH_RECV:
        ret = ps3CmdAuthRecv(cdb, sense);
        break;
    case PS3_CMD_AUTH_SEND:
        ret = ps3CmdAuthSend(cdb, sense);
        break;
    case PS3_CMD_GET_IDPS:
        ret = ps3CmdGetIdps(cdb, sense);
        break;
    case PS3_CMD_GET_ACT_INFO:
        ret = ps3CmdGetActInfo(cdb, sense);
        break;
    case PS3_CMD_SET_ACT:
        ret = ps3CmdSetAct(cdb, sense);
        break;
    case PS3_CMD_REMOVE_ACT:
        ret = ps3CmdRemoveAct(cdb, sense);
        break;
    case PS3_CMD_SET_TIME:
        ret = ps3CmdSetTime(cdb, sense);
        break;
    default:
        return SCE_USBSTOR_CMD_NOT_HANDLED;
    }

    /* Any failure ends the session. */
    if (ret < 0 && g_ps3.state != PS3_STATE_IDLE) {
        ps3CloseSession();
        g_ps3.state = PS3_STATE_IDLE;
    }
    return ret;
}

/* Subroutine sub_00000308 - Address 0x00000308 */
s32 pcCommand(void *unk __attribute__((unused)), u8 *cdb, s8 *sense)
{
    s32 ret;

    if (cdb[CDB_OPCODE] != VENDOR_OPCODE)
        return SCE_USBSTOR_CMD_NOT_HANDLED;
    if (memcmp(&cdb[CDB_SIGNATURE], g_signature, sizeof(g_signature)) != 0)
        return SCE_USBSTOR_CMD_NOT_HANDLED;

    switch (cdb[CDB_CODE]) {
    case PC_CMD_AUTH1:
        ret = pcCmdAuth1(cdb, sense);
        break;
    case PC_CMD_AUTH1_RESULT:
        ret = pcCmdAuth1Result(cdb, sense);
        break;
    case PC_CMD_SET_ACT:
        ret = pcCmdSetAct(cdb, sense);
        break;
    case PC_CMD_GET_ACT_ID:
        ret = pcCmdGetActId(cdb, sense);
        break;
    default:
        return SCE_USBSTOR_CMD_NOT_HANDLED;
    }

    /* Any failure starts over. */
    if (ret < 0) {
        g_pc.state = PC_STATE_IDLE;
        g_pc.type = 0;
    }
    return ret;
}

/* Subroutine sub_000003FC - Address 0x000003FC */
s32 ps3Event(u32 event)
{
    switch (event) {
    case 2:
        break;
    case 1:
        if (g_ps3.state != PS3_STATE_IDLE) {
            ps3CloseSession();
            g_ps3.state = PS3_STATE_IDLE;
        }
        break;
    }
    return 0;
}

/* Subroutine sub_00000458 - Address 0x00000458 */
s32 pcEvent(u32 event)
{
    switch (event) {
    case 2:
        break;
    case 1:
    case 4:
        g_pc.state = PC_STATE_IDLE;
        g_pc.type = 0;
        break;
    }
    return 0;
}

/* Subroutine sub_00000490 - Address 0x00000490 */
s32 ps3Start(void)
{
    SceUID fpl;
    void *block;

    g_ps3Handler.unk2 = 0;
    g_ps3.state = PS3_STATE_IDLE;
    fpl = sceKernelCreateFpl("SceUsbstorPs3", SCE_KERNEL_PRIMARY_KERNEL_PARTITION, 0, 0x1040 + 64, 1, NULL);
    if (fpl < 0)
        return SCE_ERROR_USBSTOR_NO_MEMORY;
    g_ps3.fpl = fpl;
    if (sceKernelTryAllocateFpl(fpl, &block) >= 0) {
        g_ps3.buf = block;
        g_ps3.out = (u8 *)block + 0x1040;
        return SCE_ERROR_OK;
    }
    sceKernelDeleteFpl(g_ps3.fpl);
    return SCE_ERROR_USBSTOR_NO_MEMORY;
}

/* Subroutine sub_0000052C - Address 0x0000052C */
s32 pcStart(void)
{
    SceUID fpl;
    void *block;

    g_pcHandler.unk2 = 0;
    g_pc.state = PC_STATE_IDLE;
    g_pc.type = 0;
    fpl = sceKernelCreateFpl("SceUsbstorPc", SCE_KERNEL_PRIMARY_KERNEL_PARTITION, 0, 128 + 0x1090, 1, NULL);
    if (fpl < 0)
        return SCE_ERROR_USBSTOR_NO_MEMORY;
    g_pc.fpl = fpl;
    if (sceKernelTryAllocateFpl(fpl, &block) >= 0) {
        g_pc.out = block;
        g_pc.buf = (u8 *)block + 128;
        return SCE_ERROR_OK;
    }
    sceKernelDeleteFpl(g_pc.fpl);
    return SCE_ERROR_USBSTOR_NO_MEMORY;
}

/* Subroutine sub_000005CC - Address 0x000005CC */
static s32 ps3Register(void)
{
    if (sceUsbstorRegisterHdlr(&g_ps3Handler) < 0)
        return 1;
    return 0;
}

/* Subroutine sub_000005F0 - Address 0x000005F0 */
static s32 ps3Unregister(void)
{
    if (sceUsbstorUnregisterHdlr(&g_ps3Handler) < 0)
        return 1;
    return 0;
}

/* Subroutine sub_00000614 - Address 0x00000614 */
static s32 ps3CmdAuthRecv(u8 *cdb, s8 *sense)
{
    u8 *in = g_ps3.buf;
    u8 *out = g_ps3.out;
    u32 step = cdb[10];

    if ((step != 1 && step != 2) || CDB_LEN16(cdb) != 32) {
        sense[SENSE_KEY] = SENSE_KEY_ILLEGAL_REQUEST;
        sense[SENSE_ASC] = SENSE_ASC_INVALID_FIELD;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (sceUsbstorRecvData(in, 32, USB_TIMEOUT) < 0)
        return -1;

    if (step == 1) {
        /* Step 1 starts a new session. */
        if (g_ps3.state != PS3_STATE_IDLE) {
            ps3CloseSession();
            g_ps3.state = PS3_STATE_IDLE;
        }
        if (ps3OpenSession() < 0)
            goto fail;
        g_ps3.state = PS3_STATE_SESSION;
        if (ps3AuthStep1(in, out) != 0)
            goto fail;
        g_ps3.state = PS3_STATE_STEP1_DONE;
    } else if (step == 2) {
        if (g_ps3.state != PS3_STATE_STEP1_SENT || ps3AuthStep2(in, out) != 0)
            goto fail;
        g_ps3.state = PS3_STATE_STEP2_DONE;
    }
    return 0;

fail:
    sense[SENSE_KEY] = SENSE_KEY_VENDOR;
    sense[SENSE_ASC] = SENSE_ASC_AUTH_FAILED;
    sense[SENSE_ASCQ] = 0;
    return -1;
}

/* Subroutine sub_00000778 - Address 0x00000778 */
static s32 ps3CmdAuthSend(u8 *cdb, s8 *sense)
{
    if (g_ps3.state != PS3_STATE_STEP1_DONE && g_ps3.state != PS3_STATE_STEP2_DONE) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_BAD_STATE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (CDB_LEN16(cdb) != 32) {
        sense[SENSE_KEY] = SENSE_KEY_ILLEGAL_REQUEST;
        sense[SENSE_ASC] = SENSE_ASC_INVALID_FIELD;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (sceUsbstorSendData(g_ps3.out, 32, USB_TIMEOUT) < 0)
        return -1;
    if (g_ps3.state == PS3_STATE_STEP1_DONE)
        g_ps3.state = PS3_STATE_STEP1_SENT;
    else if (g_ps3.state == PS3_STATE_STEP2_DONE)
        g_ps3.state = PS3_STATE_AUTHENTICATED;
    return 0;
}

/* Subroutine sub_0000084C - Address 0x0000084C */
static s32 ps3CmdGetIdps(u8 *cdb __attribute__((unused)), s8 *sense)
{
    u8 *out = g_ps3.out;

    if (g_ps3.state != PS3_STATE_AUTHENTICATED) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_BAD_STATE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (sceNpDrmGetIDps(out) < 0) {
        g_ps3Handler.unk2 = 0x80;
        sense[SENSE_KEY] = SENSE_KEY_HARDWARE_ERROR;
        sense[SENSE_ASC] = SENSE_ASC_INTERNAL_FAILURE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (sceUsbstorSendData(out, 16, USB_TIMEOUT) < 0)
        return -1;
    return 0;
}

/* Subroutine sub_00000900 - Address 0x00000900 */
static s32 ps3CmdGetActInfo(u8 *cdb __attribute__((unused)), s8 *sense)
{
    SceIoStat stat;
    SceActInfo *out = (SceActInfo *)g_ps3.out;
    u8 *act = g_ps3.buf;
    u32 size;
    s32 ret;

    if (g_ps3.state != PS3_STATE_AUTHENTICATED) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_BAD_STATE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }

    ret = sceIoGetstat(ACT_PATH, &stat);
    if (ret >= 0) {
        if (stat.st_size == ACT_SIZE) {
            if (ps3ReadAct(act, ACT_SIZE) < 0)
                goto io_error;
            if (sceNpDrmVerifyAct(act) >= 0) {
                size = ACT_SIZE;
                out->id = *(SceActId *)act;
                goto send;
            }
        }
        /* A broken activation file is removed. */
        if (sceIoRemove(ACT_PATH) < 0)
            goto io_error;
    } else if (ret != (s32)SCE_ERROR_ERRNO_FILE_NOT_FOUND)
        goto io_error;

    size = -1;
    ((u32 *)&out->id)[0] = 0;
    ((u32 *)&out->id)[1] = 0;
    ((u32 *)&out->id)[2] = 0;
    ((u32 *)&out->id)[3] = 0;
send:
    out->size = pspWsbw(size);
    if (sceUsbstorSendData(out, sizeof(*out), USB_TIMEOUT) < 0)
        return -1;
    return 0;

io_error:
    g_ps3Handler.unk2 = 0x40;
    sense[SENSE_KEY] = SENSE_KEY_HARDWARE_ERROR;
    sense[SENSE_ASC] = SENSE_ASC_INTERNAL_FAILURE;
    sense[SENSE_ASCQ] = 0;
    return -1;
}

/* Subroutine sub_00000A98 - Address 0x00000A98 */
static s32 ps3CmdSetAct(u8 *cdb, s8 *sense)
{
    SceIoStat stat;
    u8 *buf = g_ps3.buf;
    s32 ret;

    if (g_ps3.state != PS3_STATE_AUTHENTICATED) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_BAD_STATE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    ret = sceIoGetstat(ACT_PATH, &stat);
    if (ret >= 0) {
        /* The activation must be removed first. */
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_ACT_EXISTS;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (ret != (s32)SCE_ERROR_ERRNO_FILE_NOT_FOUND) {
        g_ps3Handler.unk2 = 0x40;
        sense[SENSE_KEY] = SENSE_KEY_HARDWARE_ERROR;
        sense[SENSE_ASC] = SENSE_ASC_INTERNAL_FAILURE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if ((u32)CDB_LEN32(cdb) != 0x1040) {
        sense[SENSE_KEY] = SENSE_KEY_ILLEGAL_REQUEST;
        sense[SENSE_ASC] = SENSE_ASC_INVALID_FIELD;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (sceUsbstorRecvData(buf, 0x1040, USB_TIMEOUT) < 0)
        return -1;
    if (ps3Decrypt(buf, 0x1040) < 0 || sceNpDrmVerifyAct(buf) < 0) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_BAD_ACT;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (ps3WriteAct(buf, ACT_SIZE) < 0) {
        g_ps3Handler.unk2 = 0x40;
        sense[SENSE_KEY] = SENSE_KEY_HARDWARE_ERROR;
        sense[SENSE_ASC] = SENSE_ASC_INTERNAL_FAILURE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    return 0;
}

/* Subroutine sub_00000C28 - Address 0x00000C28 */
static s32 ps3CmdRemoveAct(u8 *cdb __attribute__((unused)), s8 *sense)
{
    SceIoStat stat;
    s32 ret;

    if (g_ps3.state != PS3_STATE_AUTHENTICATED) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_BAD_STATE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    ret = sceIoGetstat(ACT_PATH, &stat);
    if (ret < 0) {
        if (ret == (s32)SCE_ERROR_ERRNO_FILE_NOT_FOUND) {
            sense[SENSE_KEY] = SENSE_KEY_VENDOR;
            sense[SENSE_ASC] = SENSE_ASC_NO_ACT;
            sense[SENSE_ASCQ] = 0;
            return -1;
        }
        g_ps3Handler.unk2 = 0x40;
        sense[SENSE_KEY] = SENSE_KEY_HARDWARE_ERROR;
        sense[SENSE_ASC] = SENSE_ASC_INTERNAL_FAILURE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (sceIoRemove(ACT_PATH) < 0) {
        g_ps3Handler.unk2 = 0x40;
        sense[SENSE_KEY] = SENSE_KEY_HARDWARE_ERROR;
        sense[SENSE_ASC] = SENSE_ASC_INTERNAL_FAILURE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    return 0;
}

/* Subroutine sub_00000D14 - Address 0x00000D14 */
static s32 ps3CmdSetTime(u8 *cdb __attribute__((unused)), s8 *sense)
{
    u32 *buf = (u32 *)g_ps3.buf;
    u32 tick[2];

    if (g_ps3.state != PS3_STATE_AUTHENTICATED) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_BAD_STATE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (sceUsbstorRecvData(buf, 16, USB_TIMEOUT) < 0)
        return -1;
    /* Two copies of the new secure tick, a big-endian u64. */
    if (ps3Decrypt(buf, 16) < 0) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_BAD_TIME;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    tick[0] = pspWsbw(buf[1]);
    tick[1] = pspWsbw(buf[0]);
    if (tick[0] != pspWsbw(buf[3]) || tick[1] != pspWsbw(buf[2])) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_BAD_TIME;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (sceRtc_driver_66054C2A((u64 *)tick) < 0) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_BAD_TIME;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    return 0;
}

/* Subroutine sub_00000E1C - Address 0x00000E1C */
s32 ps3Stop(void)
{
    if (g_ps3.state != PS3_STATE_IDLE)
        ps3CloseSession();
    sceKernelDeleteFpl(g_ps3.fpl);
    return 0;
}

/* Subroutine sub_00000E64 - Address 0x00000E64 */
s32 pcStop(void)
{
    sceKernelDeleteFpl(g_pc.fpl);
    return 0;
}

/* Subroutine sub_00000E8C - Address 0x00000E8C */
static s32 pcSetAct(u8 *buf, s8 *sense)
{
    u8 *act = buf + 80;

    if (pcAuth2(buf) < 0) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_AUTH_FAILED;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (pcDecAct(act) < 0) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_BAD_ACT;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (sceNpDrmVerifyAct(act) < 0) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_BAD_ACT;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (pcWriteAct(act, ACT_SIZE) < 0) {
        g_pcHandler.unk2 = 0x40;
        sense[SENSE_KEY] = SENSE_KEY_HARDWARE_ERROR;
        sense[SENSE_ASC] = SENSE_ASC_INTERNAL_FAILURE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    return 0;
}

/* Subroutine sub_00000F50 - Address 0x00000F50 */
static s32 pcRemoveAct(s8 *sense)
{
    s32 ret;

    ret = sceIoRemove(ACT_PATH);
    if (ret < 0) {
        if (ret == (s32)SCE_ERROR_ERRNO_FILE_NOT_FOUND)
            return 0;
        g_pcHandler.unk2 = 0x40;
        sense[SENSE_KEY] = SENSE_KEY_HARDWARE_ERROR;
        sense[SENSE_ASC] = SENSE_ASC_INTERNAL_FAILURE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    return 0;
}

/* Subroutine sub_00000FBC - Address 0x00000FBC */
static s32 pcRegister(void)
{
    g_pc.lockTick = 0;
    if (sceUsbstorRegisterHdlr(&g_pcHandler) < 0)
        return 1;
    return 0;
}

/* Subroutine sub_00000FF8 - Address 0x00000FF8 */
static s32 pcUnregister(void)
{
    if (sceUsbstorUnregisterHdlr(&g_pcHandler) < 0)
        return 1;
    return 0;
}

/* Subroutine sub_0000101C - Address 0x0000101C */
static s32 pcCmdAuth1(u8 *cdb, s8 *sense)
{
    u8 *out = g_pc.out;
    u8 *in = g_pc.buf;
    u32 type = cdb[9];
    u16 len = CDB_LEN16(cdb);
    u8 idps[16];
    u64 now;

    if (sceRtc_driver_CEEF238F(&now) < 0) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_NO_TIME;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (sceNpDrmGetIDps(idps) < 0) {
        g_pcHandler.unk2 = 0x80;
        sense[SENSE_KEY] = SENSE_KEY_HARDWARE_ERROR;
        sense[SENSE_ASC] = SENSE_ASC_INTERNAL_FAILURE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (len != 48 || type >= 3) {
        sense[SENSE_KEY] = SENSE_KEY_ILLEGAL_REQUEST;
        sense[SENSE_ASC] = SENSE_ASC_INVALID_FIELD;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (type == 0 && now < g_pc.lockTick) {
        /* For 30 seconds after a request of type 1, no request of type 0 is taken. */
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_LOCKED;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (sceUsbstorRecvData(in, len, USB_TIMEOUT) < 0)
        return -1;
    if (in[0] != 0x10 || in[1] != 0) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_BAD_REQUEST;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (pcAuth1(type, idps, in, &now, out) < 0) {
        sense[SENSE_KEY] = SENSE_KEY_HARDWARE_ERROR;
        sense[SENSE_ASC] = SENSE_ASC_INTERNAL_FAILURE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    g_pc.state = PC_STATE_AUTH1_DONE;
    g_pc.type = type;
    if (type == 1)
        sceRtc_driver_89FA4262(&g_pc.lockTick, &now, 30);
    return 0;
}

/* Subroutine sub_00001208 - Address 0x00001208 */
static s32 pcCmdAuth1Result(u8 *cdb, s8 *sense)
{
    u32 type = cdb[9];
    u32 len = CDB_LEN16(cdb);
    u8 *out = g_pc.out;
    s32 ret;

    if (len != 128 || type >= 3) {
        sense[SENSE_KEY] = SENSE_KEY_ILLEGAL_REQUEST;
        sense[SENSE_ASC] = SENSE_ASC_INVALID_FIELD;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (g_pc.state != PC_STATE_AUTH1_DONE || g_pc.type != type) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_BAD_STATE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    /* A request of type 1 removes the activation. */
    if (type == 1) {
        ret = pcRemoveAct(sense);
        if (ret < 0)
            return ret;
    }
    if (sceUsbstorSendData(out, len, USB_TIMEOUT) < 0)
        return -1;
    if (type == 0)
        g_pc.state = PC_STATE_AUTH1_SENT;
    else
        g_pc.state = PC_STATE_IDLE;
    return 0;
}

/* Subroutine sub_00001314 - Address 0x00001314 */
static s32 pcCmdSetAct(u8 *cdb, s8 *sense)
{
    s32 ret;
    u8 *buf = g_pc.buf;

    if (cdb[9] != 0 || CDB_LEN16(cdb) != 0x1090) {
        sense[SENSE_KEY] = SENSE_KEY_ILLEGAL_REQUEST;
        sense[SENSE_ASC] = SENSE_ASC_INVALID_FIELD;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (g_pc.state != PC_STATE_AUTH1_SENT || g_pc.type != 0) {
        sense[SENSE_KEY] = SENSE_KEY_VENDOR;
        sense[SENSE_ASC] = SENSE_ASC_BAD_STATE;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }
    if (sceUsbstorRecvData(buf, 0x1090, USB_TIMEOUT) < 0)
        return -1;
    ret = pcSetAct(buf, sense);
    if (ret < 0)
        return ret;
    g_pc.state = PC_STATE_IDLE;
    return 0;
}

/* Subroutine sub_000013F4 - Address 0x000013F4 */
static s32 pcCmdGetActId(u8 *cdb, s8 *sense)
{
    SceIoStat stat;
    u8 *out = g_pc.out;
    u8 *act = g_pc.buf;
    s32 ret;

    g_pc.state = PC_STATE_IDLE;
    g_pc.type = 0;
    if (CDB_LEN16(cdb) != 16) {
        sense[SENSE_KEY] = SENSE_KEY_ILLEGAL_REQUEST;
        sense[SENSE_ASC] = SENSE_ASC_INVALID_FIELD;
        sense[SENSE_ASCQ] = 0;
        return -1;
    }

    ret = sceIoGetstat(ACT_PATH, &stat);
    if (ret < 0) {
        if (ret == (s32)SCE_ERROR_ERRNO_FILE_NOT_FOUND)
            goto no_act;
        goto io_error;
    }
    if (stat.st_size == ACT_SIZE) {
        if (pcReadAct(act, ACT_SIZE) < 0)
            goto io_error;
        if (sceNpDrmVerifyAct(act) >= 0) {
            *(SceActId *)out = *(SceActId *)act;
            if (sceUsbstorSendData(out, sizeof(SceActId), USB_TIMEOUT) < 0)
                return -1;
            return 0;
        }
    }
    /* A broken activation file is removed. */
    ret = pcRemoveAct(sense);
    if (ret < 0)
        return ret;
no_act:
    sense[SENSE_KEY] = SENSE_KEY_VENDOR;
    sense[SENSE_ASC] = SENSE_ASC_NO_ACT;
    sense[SENSE_ASCQ] = 0;
    return -1;

io_error:
    g_pcHandler.unk2 = 0x40;
    sense[SENSE_KEY] = SENSE_KEY_HARDWARE_ERROR;
    sense[SENSE_ASC] = SENSE_ASC_INTERNAL_FAILURE;
    sense[SENSE_ASCQ] = 0;
    return -1;
}

/* Subroutine sub_00001580 - Address 0x00001580 */
s32 ps3OpenSession(void)
{
    return sceSemawm_D5907D5D();
}

/* Subroutine sub_0000159C - Address 0x0000159C */
s32 ps3CloseSession(void)
{
    sceSemawm_9C751D09();
    return 0;
}

/* Subroutine sub_000015BC - Address 0x000015BC */
s32 ps3AuthStep1(void *in, void *out)
{
    return sceSemawm_0ABCA2E5(g_semawmCtx, in, out);
}

/* Subroutine sub_000015E8 - Address 0x000015E8 */
s32 ps3AuthStep2(void *in, void *out)
{
    return sceSemawm_82469912(g_semawmCtx, in, out);
}

/* Subroutine sub_00001614 - Address 0x00001614 */
s32 ps3Decrypt(void *buf, SceSize size)
{
    return sceSemawm_BA4684DB(g_semawmCtx, buf, size);
}

/* Subroutine sub_00001640 - Address 0x00001640 */
s32 pcAuth1(u32 type, u8 *idps, void *in, u64 *tick, void *out)
{
    u64 time;

    /* UNIX time in milliseconds. */
    time = (*tick - UNIX_EPOCH_TICK) / 1000;
    return scePcactAuth1BB(type, idps, in, &time, out, g_pcactCtx);
}

/* Subroutine sub_000016EC - Address 0x000016EC */
s32 pcAuth2(void *in)
{
    return scePcactAuth2BB(in, g_pcactCtx, g_actKey);
}

/* Subroutine sub_00001714 - Address 0x00001714 */
s32 pcDecAct(void *act)
{
    return sceNpDrmDecActivation(act, g_actKey);
}

/* Subroutine module_start - Address 0x00001734 */
s32 module_start(SceSize argSize __attribute__((unused)), const void *argBlock __attribute__((unused)))
{
    if (ps3Register() == 1)
        return SCE_KERNEL_NO_RESIDENT;
    if (pcRegister() == 1) {
        ps3Unregister();
        return SCE_KERNEL_NO_RESIDENT;
    }
    return SCE_KERNEL_RESIDENT;
}

/* Subroutine module_stop - Address 0x00001784 */
s32 module_stop(SceSize argSize __attribute__((unused)), const void *argBlock __attribute__((unused)))
{
    if (pcUnregister() == 1)
        return SCE_KERNEL_STOP_FAIL;
    return ps3Unregister() == 1;
}
