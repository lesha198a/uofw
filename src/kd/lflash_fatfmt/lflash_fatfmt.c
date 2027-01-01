/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceLflashFatfmt (lflash_fatfmt.prx): writes an empty FAT12/FAT16 file system on a partition of the internal flash
 * ("lflash0:0,0" and the like). Its only export takes a command line, in the style of a Unix newfs_msdos: options
 * that override the boot sector fields, then the device. It writes the boot sector, the FATs (first entries only)
 * and an empty root directory, one cluster at a time, from a buffer of one cluster allocated in a VPL.
 */

#include <common_imp.h>

#include <interruptman.h>
#include <iofilemgr_kernel.h>
#include <lfatfs.h>
#include <lflash_fatfmt.h>
#include <sysmem_sysclib.h>
#include <sysmem_user.h>
#include <threadman_kernel.h>

SCE_MODULE_INFO("sceLflashFatfmt", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_START
    | SCE_MODULE_ATTR_EXCLUSIVE_LOAD, 1, 4);
SCE_SDK_VERSION(SDK_VERSION);

/* Firmware version handed to lfatfs and used as the volume ID. */
#define LFLASH_FATFMT_FW_VERSION            0x06060010

/* Values of the end-of-chain FAT entry, used to name the FAT type. */
#define FAT12_EOC                           0xFFF
#define FAT16_EOC                           0xFFFF
#define FAT32_EOC                           0x0FFFFFFF

/* Cluster counts at which FAT12, then FAT16 stop being usable. */
#define FAT12_MAX_CLUSTERS                  4085
#define FAT16_MAX_CLUSTERS                  65525

#define FAT_DIR_ENTRY_SIZE                  32

/* Geometry of the device. */
#define LFLASH_IOCTL_GET_GEOMETRY           0x0003D001
/* The first sector of the partition: the number of hidden sectors. */
#define LFLASH_IOCTL_GET_START_SECTOR       0x554D5302

#define FATFMT_OPEN_RETRIES                 10
#define FATFMT_OPEN_RETRY_DELAY             500000 /* us */

/* Output of LFLASH_IOCTL_GET_GEOMETRY. */
typedef struct {
    u32 unk0[5];
    u32 numSectors; /* 20 */
    u32 sectorSize; /* 24 */
    u32 sectorShift; /* 28: log2(sectorSize) */
    u32 unk32[9];
} SceLflashGeometry; /* size = 68 */

/* An unaligned 32-bit field of the boot sector. */
typedef struct __attribute__((packed)) {
    u32 val;
} SceFatfmtU32;

#define FATFMT_SET16(p, v)                  do { (p)[0] = (u8)(v); (p)[1] = (u8)((v) >> 8); } while (0)
#define FATFMT_SET32(p, v)                  (((SceFatfmtU32 *)(p))->val = (v))

static u32 g_fwVersion = LFLASH_FATFMT_FW_VERSION; /* 0x00001480 */
/* Total sectors field at offset 32: left at 4 when the count fits in the 16-bit field. */
static u32 g_numSectors32 = 4; /* 0x00001484 */
static s32 g_clusterAlign = 1; /* 0x00001488 */
static s32 g_debug; /* 0x00001490 */
/* The BIOS parameter block fields, written in the boot sector (16-bit values little endian, unaligned). */
static u16 g_bytesPerSector; /* 0x00001494 */
static u8 g_sectorsPerCluster; /* 0x00001496 */
static u16 g_reservedSectors; /* 0x00001498 */
static u8 g_numFats; /* 0x0000149A */
static u16 g_rootEntries; /* 0x0000149C */
static u16 g_numSectors16; /* 0x0000149E */
static u8 g_media; /* 0x000014A0 */
static u16 g_fatSectors; /* 0x000014A2 */
static u16 g_sectorsPerTrack; /* 0x000014A4 */
static u16 g_numHeads; /* 0x000014A6 */
static u32 g_hiddenSectors; /* 0x000014A8 */
static u32 g_numSectors; /* 0x000014AC */
static u32 g_clusterSize; /* 0x000014B0: in bytes */
static u32 g_clusterShift; /* 0x000014B4: log2(sectors per cluster) */
static u32 g_clusterMask; /* 0x000014B8: sectors per cluster - 1 */
static u8 *g_buf; /* 0x000014BC: one cluster */
static SceLflashGeometry g_geometry; /* 0x000014C0 */
static u32 g_volumeId; /* 0x00001504 */
static u8 g_volumeLabel[11]; /* 0x00001508 */
static u8 g_oemName[8]; /* 0x00001514 */

/* Subroutine sub_00000000 - Address 0x00000000 */
static void fatfmtInit(void)
{
    g_debug = 0;
    bzero(&g_geometry, sizeof g_geometry);
    g_numSectors32 = 4;
    g_bytesPerSector = 0;
    g_sectorsPerCluster = 0;
    g_reservedSectors = 0;
    g_numFats = 0;
    g_rootEntries = 0;
    g_numSectors16 = 0;
    g_media = 0;
    g_fatSectors = 0;
    g_sectorsPerTrack = 0;
    g_numHeads = 0;
    g_hiddenSectors = 0;
    g_volumeId = 0;
    bzero(g_volumeLabel, sizeof g_volumeLabel);
    bzero(g_oemName, sizeof g_oemName);
    g_clusterAlign = 1;
    g_numSectors = 0;
    g_clusterSize = 0;
    g_clusterShift = 0;
    g_clusterMask = 0;
    g_buf = NULL;
}

/*
 * Write numSectors sectors of g_buf at sector sector.
 *
 * Subroutine sub_000000EC - Address 0x000000EC
 */
static s32 fatfmtWrite(SceUID fd, s32 sector, s32 numSectors)
{
    s32 offset = sector << g_geometry.sectorShift;
    s32 size = numSectors << g_geometry.sectorShift;

    if (offset != sceIoLseek(fd, offset, SCE_SEEK_SET))
        return -1;
    if (size != sceIoWrite(fd, g_buf, size))
        return -1;
    return 1;
}

/*
 * Choose the FAT type and size, then write the boot sector, the FATs and the root directory.
 *
 * Subroutine sub_00000188 - Address 0x00000188
 */
static s32 fatfmtFormat(SceUID fd)
{
    u32 fatType;
    u32 rootSectors;
    u32 numClusters;
    s32 fatBytes;
    s32 fatAreaSectors;
    s32 rootStart;
    s32 reserved;
    s32 ret;
    s32 left;
    s32 n;
    s32 sector;
    s32 i;
    u8 *buf;
    u8 *ebpb;
    char *fsType;

    fatType = FAT12_EOC;
    rootSectors = (g_rootEntries * FAT_DIR_ENTRY_SIZE) / g_bytesPerSector;
    /* Over-estimate: as if there were no FAT. */
    numClusters = (g_numSectors - g_reservedSectors - rootSectors + g_sectorsPerCluster - 1)
        / g_sectorsPerCluster;

    for (;;) {
        if (fatType == FAT16_EOC)
            fatBytes = numClusters * 2;
        else if (fatType == FAT32_EOC)
            fatBytes = numClusters * 4;
        else if (fatType == FAT12_EOC)
            fatBytes = (s32)(numClusters * 3 + 1) / 2;
        else
            return SCE_LFLASH_FATFMT_ERROR_FAT_TYPE;

        /* The FAT is a whole number of clusters. */
        g_fatSectors = ((fatBytes + g_clusterSize - 1) / g_clusterSize) * g_sectorsPerCluster;
        fatAreaSectors = g_fatSectors * g_numFats;
        n = (g_numSectors - (g_reservedSectors + fatAreaSectors + rootSectors)) / g_sectorsPerCluster;
        if (n < FAT12_MAX_CLUSTERS) {
            if (fatType == FAT12_EOC)
                break;
        } else if (n < FAT16_MAX_CLUSTERS) {
            if (fatType == FAT16_EOC)
                break;
        } else if (fatType == FAT32_EOC)
            break;

        if (fatType == FAT12_EOC)
            fatType = FAT16_EOC;
        else if (fatType == FAT16_EOC)
            fatType = FAT32_EOC;
        else
            return -1;
    }

    /* Boot sector */
    reserved = g_reservedSectors;
    rootStart = reserved + fatAreaSectors;
    bzero(g_buf, g_clusterSize);
    buf = g_buf;
    buf[0] = 0xEB; /* jmp short +0 */
    buf[1] = 0;
    buf[2] = 0x90; /* nop */
    bcopy(g_oemName, &buf[3], sizeof g_oemName);
    FATFMT_SET16(&buf[11], g_bytesPerSector);
    buf[13] = g_sectorsPerCluster;
    FATFMT_SET16(&buf[14], g_reservedSectors);
    buf[16] = g_numFats;
    FATFMT_SET16(&buf[17], g_rootEntries);
    FATFMT_SET16(&buf[19], g_numSectors16);
    buf[21] = g_media;
    FATFMT_SET16(&buf[22], g_fatSectors);
    FATFMT_SET16(&buf[24], g_sectorsPerTrack);
    FATFMT_SET16(&buf[26], g_numHeads);
    if (fatType == FAT12_EOC) {
        if (g_hiddenSectors > 0xFFFF)
            return SCE_LFLASH_FATFMT_ERROR_INVALID_ARG;
        FATFMT_SET16(&buf[28], g_hiddenSectors);
        FATFMT_SET32(&buf[32], g_numSectors32);
        fsType = "FAT12   ";
    } else if (fatType == FAT16_EOC) {
        FATFMT_SET32(&buf[28], g_hiddenSectors);
        FATFMT_SET32(&buf[32], g_numSectors32);
        fsType = "FAT16   ";
    } else {
        /* FAT32 is not supported. */
        return SCE_LFLASH_FATFMT_ERROR_INVALID_ARG;
    }

    /* Extended BIOS parameter block */
    ebpb = &g_buf[36];
    bcopy(fsType, &g_buf[54], 8);
    ebpb[0] = 0x80; /* drive number */
    ebpb[2] = 0x29; /* signature */
    FATFMT_SET32(&ebpb[3], g_volumeId);
    bcopy(g_volumeLabel, &ebpb[7], sizeof g_volumeLabel);

    FATFMT_SET16(&g_buf[g_bytesPerSector - 2], 0xAA55);

    /* Its cluster is zeroed too. */
    ret = fatfmtWrite(fd, 0, g_clusterAlign ? g_sectorsPerCluster : 1);
    if (ret < 0)
        return ret;

    /* FATs: the entries of clusters 0 (media) and 1 (end of chain), the rest free. */
    left = g_fatSectors;
    sector = 0;
    while (left > 0) {
        n = g_sectorsPerCluster;
        if (left < n)
            n = left;
        bzero(g_buf, g_clusterSize);
        if (sector == 0) {
            g_buf[0] = g_media;
            g_buf[1] = 0xFF;
            g_buf[2] = 0xFF;
            if (fatType == FAT16_EOC)
                g_buf[3] = 0xFF;
            else if (fatType == FAT32_EOC) {
                g_buf[3] = 0x0F;
                g_buf[7] = 0x0F;
                g_buf[4] = 0xFF;
                g_buf[6] = 0xFF;
                g_buf[5] = 0xFF;
            }
        }
        for (i = 0; i < g_numFats; i++) {
            ret = fatfmtWrite(fd, reserved + g_fatSectors * i + sector, n);
            if (ret < 0)
                return ret;
        }
        left -= n;
        sector += n;
    }

    /* Root directory. Every chunk is written at its start: only its first cluster is cleared. */
    bzero(g_buf, g_clusterSize);
    left = rootSectors;
    while (left > 0) {
        n = g_sectorsPerCluster;
        if (left < n)
            n = left;
        ret = fatfmtWrite(fd, rootStart, n);
        left -= n;
        if (ret < 0)
            return ret;
    }
    return 0;
}

/*
 * log2(val) for a power of two, -1 otherwise.
 *
 * Subroutine sub_000006B4 - Address 0x000006B4
 */
static s32 fatfmtLog2(s32 val)
{
    s32 i;

    for (i = 0; i < 32; i++) {
        if ((1 << i) == val)
            return i;
    }
    return -1;
}

/*
 * Parse a decimal, octal (leading 0) or hexadecimal (leading 0x, lower case digits only) number, negated once per
 * leading '-'.
 *
 * Subroutine sub_000006E4 - Address 0x000006E4
 */
static s32 fatfmtParseNum(const char *str, u32 *val)
{
    const char *s = str;
    s32 base = 10;
    s32 neg = 0;
    s32 num;

    while (*s == '-') {
        neg ^= 1;
        s++;
    }
    if (*s == '0' && s[1] != '\0') {
        base = 8;
        s++;
        if (*s == 'x') {
            s++;
            base = 16;
        }
    }
    if (*s == '\0')
        goto error;
    num = 0;
    while (*s != '\0') {
        s32 digit;

        if (*s >= '0' && *s <= '9')
            digit = *s - '0';
        else if (*s >= 'a' && *s <= 'f')
            digit = *s - 'a' + 10;
        else
            goto error;
        if (digit >= base)
            goto error;
        num = num * base + digit;
        s++;
    }
    if (neg)
        num = -num;
    *val = num;
    return 0;

error:
    return -1;
}

/*
 * Subroutine sub_000007D4 - Address 0x000007D4
 */
static s32 fatfmtUsage(s32 error)
{
    return error;
}

/*
 * Subroutine sub_000007DC - Address 0x000007DC
 */
static s32 fatfmtMain(s32 argc, char *argv[])
{
    SceUID fd;
    SceUID vplId;
    s32 intr;
    s32 retries;
    s32 ret;
    u32 val;
    char *str;

    retries = 0;
    argc--;
    argv++;
    fatfmtInit();
    g_fwVersion = LFLASH_FATFMT_FW_VERSION;
    sceLFatFs_driver_F1FBA85F(LFLASH_FATFMT_FW_VERSION);

    for (; argc > 0 && argv[0][0] == '-'; argc--, argv++) {
        if (strcmp(argv[0], "-debug") == 0)
            g_debug++;
        else if (strcmp(argv[0], "-c") == 0) {
            if (--argc <= 0 || fatfmtParseNum(*++argv, &val) != 0)
                return fatfmtUsage(SCE_LFLASH_FATFMT_ERROR_INVALID_ARG);
            g_sectorsPerCluster = val;
        } else if (strcmp(argv[0], "-r") == 0) {
            if (--argc <= 0 || fatfmtParseNum(*++argv, &val) != 0)
                return fatfmtUsage(SCE_LFLASH_FATFMT_ERROR_INVALID_ARG);
            g_reservedSectors = val;
        } else if (strcmp(argv[0], "-n") == 0) {
            if (--argc <= 0 || fatfmtParseNum(*++argv, &val) != 0)
                return fatfmtUsage(SCE_LFLASH_FATFMT_ERROR_INVALID_ARG);
            g_numFats = val;
        } else if (strcmp(argv[0], "-e") == 0) {
            if (--argc <= 0 || fatfmtParseNum(*++argv, &val) != 0)
                return fatfmtUsage(SCE_LFLASH_FATFMT_ERROR_INVALID_ARG);
            g_rootEntries = val;
        } else if (strcmp(argv[0], "-m") == 0) {
            if (--argc <= 0 || fatfmtParseNum(*++argv, &val) != 0)
                return fatfmtUsage(SCE_LFLASH_FATFMT_ERROR_INVALID_ARG);
            g_media = val;
        } else if (strcmp(argv[0], "-u") == 0) {
            if (--argc <= 0 || fatfmtParseNum(*++argv, &val) != 0)
                return fatfmtUsage(SCE_LFLASH_FATFMT_ERROR_INVALID_ARG);
            g_sectorsPerTrack = val;
        } else if (strcmp(argv[0], "-h") == 0) {
            if (--argc <= 0 || fatfmtParseNum(*++argv, &val) != 0)
                return fatfmtUsage(SCE_LFLASH_FATFMT_ERROR_INVALID_ARG);
            g_numHeads = val;
        } else if (strcmp(argv[0], "-o") == 0) {
            if (--argc <= 0 || fatfmtParseNum(*++argv, &val) != 0)
                return fatfmtUsage(SCE_LFLASH_FATFMT_ERROR_INVALID_ARG);
            g_hiddenSectors = val;
        } else if (strcmp(argv[0], "-I") == 0) {
            if (--argc <= 0 || fatfmtParseNum(*++argv, &val) != 0)
                return fatfmtUsage(SCE_LFLASH_FATFMT_ERROR_INVALID_ARG);
            g_volumeId = val;
        } else if (strcmp(argv[0], "-L") == 0) {
            if (argc - 1 <= 0)
                return fatfmtUsage(SCE_LFLASH_FATFMT_ERROR_INVALID_ARG);
            argc--;
            str = *++argv;
            val = strlen(str);
            if (val > sizeof g_volumeLabel)
                val = sizeof g_volumeLabel;
            bcopy(str, g_volumeLabel, val);
        } else if (strcmp(argv[0], "-O") == 0) {
            if (argc - 1 <= 0)
                return fatfmtUsage(SCE_LFLASH_FATFMT_ERROR_INVALID_ARG);
            argc--;
            str = *++argv;
            val = strlen(str);
            if (val > sizeof g_oemName)
                val = sizeof g_oemName;
            bcopy(str, g_oemName, val);
        } else if (strcmp(argv[0], "-s") == 0) {
            if (--argc <= 0 || fatfmtParseNum(*++argv, &val) != 0)
                return fatfmtUsage(SCE_LFLASH_FATFMT_ERROR_INVALID_ARG);
            g_numSectors = val;
        } else if (strcmp(argv[0], "-cluster_align") == 0)
            g_clusterAlign = 1;
        else if (strcmp(argv[0], "-nocluster_align") == 0)
            g_clusterAlign = 0;
        else
            return fatfmtUsage(SCE_LFLASH_FATFMT_ERROR_INVALID_ARG);
    }
    if (argc != 1)
        return fatfmtUsage(SCE_LFLASH_FATFMT_ERROR_INVALID_ARG);

    /* The device may not be registered yet. */
    for (;;) {
        fd = sceIoOpen(argv[0], SCE_O_RDWR | SCE_O_EXCL, 0);
        if (fd >= 0)
            break;
        if (fd != (SceUID)SCE_ERROR_KERNEL_NO_SUCH_DEVICE || retries++ >= FATFMT_OPEN_RETRIES)
            return fd;
        sceKernelDelayThread(FATFMT_OPEN_RETRY_DELAY);
    }

    ret = sceIoIoctl(fd, LFLASH_IOCTL_GET_GEOMETRY, NULL, 0, &g_geometry, sizeof g_geometry);
    if (ret < 0)
        goto end;

    if (g_geometry.sectorSize != (u32)(1 << g_geometry.sectorShift) || g_geometry.sectorShift < 9
        || g_geometry.sectorShift >= 13)
        goto invalid;
    g_bytesPerSector = g_geometry.sectorSize;

    if (g_sectorsPerCluster == 0)
        g_sectorsPerCluster = 32;
    g_clusterShift = fatfmtLog2(g_sectorsPerCluster);
    if (g_clusterShift >= 8)
        goto invalid;
    g_clusterSize = g_sectorsPerCluster * g_bytesPerSector;
    g_clusterMask = (1 << g_clusterShift) - 1;

    if (g_reservedSectors == 0)
        g_reservedSectors = 1;
    if (g_reservedSectors == 0)
        goto invalid;
    if (g_clusterAlign)
        g_reservedSectors = (g_reservedSectors + g_clusterMask) & ~g_clusterMask;

    if (g_numFats == 0)
        g_numFats = 2;
    if (g_numFats < 2)
        goto invalid;

    if (g_rootEntries == 0)
        g_rootEntries = 512;
    if (g_rootEntries == 0)
        goto invalid;
    if (g_clusterAlign) {
        /* In sectors, rounded up to a whole number of clusters. */
        val = (((s32)(g_rootEntries * FAT_DIR_ENTRY_SIZE) >> g_geometry.sectorShift) + g_clusterMask)
            & ~g_clusterMask;
        g_rootEntries = (val << g_geometry.sectorShift) / FAT_DIR_ENTRY_SIZE;
    }

    if (g_numSectors == 0)
        g_numSectors = g_geometry.numSectors;
    else if (g_numSectors < g_sectorsPerCluster * 5U || g_geometry.numSectors < g_numSectors)
        goto invalid;
    if (g_numSectors <= 0xFFFF)
        g_numSectors16 = g_numSectors;
    else
        g_numSectors32 = g_numSectors;

    if (g_media == 0)
        g_media = 0xF8;
    if (g_media != 0xF0 && g_media < 0xF8)
        goto invalid;

    if (g_sectorsPerTrack == 0)
        g_sectorsPerTrack = 32;
    if (g_numHeads == 0)
        g_numHeads = 64;
    if (g_hiddenSectors == 0 && sceIoIoctl(fd, LFLASH_IOCTL_GET_START_SECTOR, NULL, 0, &g_hiddenSectors,
        sizeof g_hiddenSectors) != 0)
        g_hiddenSectors = 0;

    /* Pad the label and the OEM name with spaces. */
    if (g_volumeLabel[0] == '\0')
        bcopy("NO NAME", g_volumeLabel, sizeof g_volumeLabel); /* reads 3 bytes past the string */
    for (val = 0; val < sizeof g_volumeLabel; val++) {
        if (g_volumeLabel[val] == '\0') {
            for (; val < sizeof g_volumeLabel; val++)
                g_volumeLabel[val] = ' ';
        }
    }
    if (g_oemName[0] == '\0') {
        if (g_fwVersion >= 0x03000000) {
            g_oemName[0] = '6';
            g_oemName[1] = '6';
            g_oemName[2] = '0';
            g_oemName[3] = '0';
            g_oemName[4] = '-';
            g_oemName[5] = 'F';
            g_oemName[6] = 'A';
            g_oemName[7] = 'T';
        } else
            bcopy("FATFMT-0", g_oemName, sizeof g_oemName);
    }
    for (val = 0; val < sizeof g_oemName; val++) {
        if (g_oemName[val] == '\0') {
            for (; val < sizeof g_oemName; val++)
                g_oemName[val] = ' ';
        }
    }

    /* Overrides -I. */
    g_volumeId = LFLASH_FATFMT_FW_VERSION;

    intr = sceKernelCpuSuspendIntr();
    vplId = sceKernelCreateVpl("SceLflashFatFmt", SCE_KERNEL_PRIMARY_KERNEL_PARTITION, 0x101, g_clusterSize * 2,
        NULL);
    g_buf = NULL;
    /* The VPL is not deleted when this fails. */
    if (vplId > 0 && (ret = sceKernelTryAllocateVpl(vplId, g_clusterSize, (void **)&g_buf)) < 0)
        g_buf = NULL;
    sceKernelCpuResumeIntr(intr);

    if (g_buf != NULL) {
        ret = fatfmtFormat(fd);
        intr = sceKernelCpuSuspendIntr();
        sceKernelDeleteVpl(vplId);
        sceKernelCpuResumeIntr(intr);
    }
    goto end;

invalid:
    ret = SCE_LFLASH_FATFMT_ERROR_INVALID_ARG;
end:
    sceIoClose(fd);
    return ret;
}

/* Subroutine sceLflashFatfmtStartFatfmt - Address 0x00001168 */
s32 sceLflashFatfmtStartFatfmt(s32 argc, char *argv[])
{
    return fatfmtMain(argc, argv);
}

/* Subroutine module_start - Address 0x00001184 */
s32 module_start(SceSize argSize __attribute__((unused)), const void *argBlock __attribute__((unused)))
{
    return SCE_KERNEL_RESIDENT;
}
