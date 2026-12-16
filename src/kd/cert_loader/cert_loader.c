/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * sceCert_Loader (cert_loader.prx): reads the CA certificates the network libraries trust out of
 * flash0:/data/cert/CA_LIST.cer. The file is a concatenation of PEM certificates at fixed offsets; which offset
 * belongs to which (type, mask bit) pair is hard-coded here.
 */

#include <common_imp.h>

#include <cert_loader.h>
#include <iofilemgr_kernel.h>
#include <sysmem_kernel.h>

SCE_MODULE_INFO("sceCert_Loader", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_EXCLUSIVE_START
    | SCE_MODULE_ATTR_EXCLUSIVE_LOAD, 1, 2);
SCE_SDK_VERSION(SDK_VERSION);

#define CERT_LIST_PATH          "flash0:/data/cert/CA_LIST.cer"

#define CERT_TYPE_ALL           0
#define CERT_TYPE_MAX           10

#define CERT_MASK_DEFAULT       0xFFFFFFFF

/* Size of a certificate in the output buffer: the data, its NUL, padding to 4 bytes and its list entry. */
#define CERT_PAD(size)          (-((size) + 1) & 3)

/* Select the certificate of mask bit @bit, at @off in the file and of @sz bytes, if that bit is still to load. */
#define CERT_PICK(bit, off, sz) \
    if (mask & (bit)) { \
        offset = (off); \
        size = (sz); \
        mask ^= (bit); \
    }

/* Subroutine sub_000007B4 - Address 0x000007B4 */
static s32 __attribute__((noinline)) certLoadType(u32 type, u32 mask, SceCertListEntry **list, u8 *buf,
    SceSize bufSize, SceSize *outSize, s32 copy)
{
    SceUID fd;
    s32 ret;
    s32 count;
    s32 done;
    SceOff offset;
    SceSize size;
    SceSize pad;
    SceSize used;
    char *data;
    SceCertListEntry *entry;
    SceCertListEntry *head;
    SceCertListEntry *last;

    offset = 0;
    size = 0;
    count = 0;
    done = 0;
    used = 0;
    data = NULL;
    head = NULL;
    last = NULL;

    fd = sceIoOpen(CERT_LIST_PATH, SCE_O_ENCRYPTED | SCE_O_RDONLY, 0);
    if (fd < 0)
        return fd;

    /* Note: until the first read, ret is the file descriptor, which is what a failing seek returns. */
    ret = fd;
    while (done != 1) {
        switch (type) {
        case 1:
            CERT_PICK(0x1, 0x7098, 0x43C)
            else CERT_PICK(0x2, 0x74E4, 0x4E6)
            else done = 1;
            break;
        case 2:
            CERT_PICK(0x1, 0x3DA8, 0x356)
            else CERT_PICK(0x8, 0x3324, 0x462)
            else CERT_PICK(0x80, 0x37A4, 0x5E4)
            /* Same offset as bit 0x1, 6 bytes shorter. */
            else CERT_PICK(0x2, 0x3DA8, 0x350)
            else CERT_PICK(0x10, 0x411C, 0x466)
            else CERT_PICK(0x100, 0x45A4, 0x5E0)
            else CERT_PICK(0x4, 0x5998, 0x350)
            else CERT_PICK(0x20, 0x4F14, 0x462)
            else CERT_PICK(0x200, 0x5394, 0x5E4)
            else CERT_PICK(0x40, 0x5D08, 0x462)
            else CERT_PICK(0x400, 0x618C, 0x5E4)
            else CERT_PICK(0x1000, 0x6794, 0x348)
            else CERT_PICK(0x800, 0x6B04, 0x57A)
            else CERT_PICK(0x2000, 0xACA0, 0x6E0)
            else done = 1;
            break;
        case 3:
            CERT_PICK(0x1, 0x79E0, 0x582)
            else CERT_PICK(0x2, 0x7F78, 0x582)
            else CERT_PICK(0x4, 0x8510, 0x582)
            else CERT_PICK(0x8, 0x8AA8, 0x582)
            else CERT_PICK(0x10, 0x9040, 0x582)
            else done = 1;
            break;
        case 4:
            CERT_PICK(0x1, 0x18, 0x4D4)
            else CERT_PICK(0x2, 0x504, 0x48A)
            else CERT_PICK(0x4, 0x9B0, 0x3B4)
            else CERT_PICK(0x8, 0xA8C0, 0x3C4)
            else done = 1;
            break;
        case 5:
            CERT_PICK(0x1, 0xD88, 0x6E8)
            else done = 1;
            break;
        case 6:
            CERT_PICK(0x1, 0x1488, 0x43C)
            else done = 1;
            break;
        case 7:
            CERT_PICK(0x1, 0x18E8, 0x502)
            else CERT_PICK(0x2, 0x1E0C, 0x37A)
            else CERT_PICK(0x4, 0x21A4, 0x2F6)
            else CERT_PICK(0x8, 0x24C0, 0x502)
            else done = 1;
            break;
        case 8:
            CERT_PICK(0x1, 0x29E0, 0x496)
            else CERT_PICK(0x2, 0x2E8C, 0x47A)
            else done = 1;
            break;
        case 9:
            CERT_PICK(0x1, 0x95E4, 0x60A)
            else CERT_PICK(0x2, 0x9C10, 0x606)
            else CERT_PICK(0x4, 0xA238, 0x660)
            else done = 1;
            break;
        case 10:
            CERT_PICK(0x1, 0xB3A8, 0x56E)
            else CERT_PICK(0x2, 0xB938, 0x55C)
            else CERT_PICK(0x4, 0xBEB0, 0x550)
            else done = 1;
            break;
        default:
            ret = SCE_ERROR_NOT_FOUND;
            goto end;
        }
        if (done == 1)
            continue;

        pad = CERT_PAD(size);
        if (sceIoLseek(fd, offset, SCE_SEEK_SET) < 0)
            goto end;

        if (copy == 1) {
            if (bufSize - used < size + pad + 1 + sizeof(SceCertListEntry)) {
                ret = SCE_ERROR_OUT_OF_MEMORY;
                goto end;
            }
            ret = sceIoRead(fd, buf, size);
            if (ret < 0)
                goto end;
            buf[size] = '\0';
            data = (char *)buf;
            buf += size + 1 + pad;
        }
        used += size + pad + 1;
        count++;

        if (copy == 1) {
            entry = (SceCertListEntry *)buf;
            if (last != NULL)
                last->next = entry;
            else
                head = entry;
            last = entry;
            entry->next = NULL;
            entry->data = data;
            buf += sizeof(SceCertListEntry);
        }
        used += sizeof(SceCertListEntry);
    }

    if (copy == 1) {
        if (*list == NULL)
            *list = head;
        else {
            entry = *list;
            while (entry->next != NULL)
                entry = entry->next;
            entry->next = head;
        }
    }
    if (outSize != NULL)
        *outSize += used;
    ret = count;

end:
    if (fd != 0)
        sceIoClose(fd);
    return ret;
}

/* Subroutine sub_000006D8 - Address 0x000006D8 */
static s32 __attribute__((noinline)) certLoad(u32 type, u32 mask, SceCertListEntry **list, u8 *buf,
    SceSize bufSize, SceSize *outSize, s32 copy)
{
    return certLoadType(type, mask, list, buf, bufSize, outSize, copy);
}

/* Subroutine sub_000006F4 - Address 0x000006F4 */
static u32 __attribute__((noinline)) certGetDefaultMask(u32 type)
{
    u32 sdkVer = sceKernelGetCompiledSdkVersion();

    switch (type) {
    case 1:
    case 8:
        return 0x3;
    case 2:
        return (sdkVer > 0x0602FFFF) ? 0x3FFF : 0x1FFF;
    case 3:
        return 0x1F;
    case 4:
        return (sdkVer > 0x05050510) ? 0xF : 0x7;
    case 5:
    case 6:
        return 0x1;
    case 7:
        return 0xF;
    case 9:
    case 10:
        return 0x7;
    default:
        return 0;
    }
}

/*
 * Load the certificates of @type (with its default mask when @type is CERT_TYPE_ALL) if @cond holds, and add the
 * count and size to the totals. Types come in the order 1, 3, 2, 4..10.
 */
#define CERT_LOAD_TYPE(t, cond) \
    if (type == (t) || (cond)) { \
        if (type == CERT_TYPE_ALL) \
            mask = certGetDefaultMask(t); \
        ret = certLoad((t), mask, list, buf, bufSize - totalSize, &size, copy); \
        if (ret < 0) { \
            pspSetK1(oldK1); \
            return ret; \
        } \
        count += ret; \
        totalSize += size; \
        buf += size; \
        size = 0; \
    }

/* Subroutine sceLoadCertFromFlash - Address 0x00000000 */
s32 sceLoadCertFromFlash(u32 type, u32 mask, SceCertListEntry **list, u8 *buf, SceSize bufSize, SceSize *outSize)
{
    s32 oldK1;
    s32 ret;
    s32 count;
    s32 copy;
    u32 sdkVer;
    u32 badBits;
    SceSize size;
    SceSize totalSize;

    oldK1 = pspShiftK1();
    count = 0;
    totalSize = 0;
    size = 0;
    copy = 0;

    if (list != NULL && buf != NULL) {
        if (!pspK1DynBufOk(buf, bufSize) || !pspK1PtrOk(list)) {
            pspSetK1(oldK1);
            return SCE_ERROR_PRIV_REQUIRED;
        }
        *list = NULL;
        copy = 1;
    }
    if (outSize != NULL) {
        if (!pspK1PtrOk(outSize)) {
            pspSetK1(oldK1);
            return SCE_ERROR_PRIV_REQUIRED;
        }
        *outSize = 0;
    }
    if (type > CERT_TYPE_MAX) {
        pspSetK1(oldK1);
        return SCE_ERROR_NOT_FOUND;
    }
    if (type != CERT_TYPE_ALL && mask == CERT_MASK_DEFAULT)
        mask = certGetDefaultMask(type);

    sdkVer = sceKernelGetCompiledSdkVersion();

    /* Only bits of certificates the type has may be set (type 2 accepts its bit 0x2000 for every SDK). */
    if (type == 1)
        badBits = mask & ~0x3;
    else if (type == 3)
        badBits = mask & ~0x1F;
    else if (type == 2)
        badBits = mask & ~0x3FFF;
    else if (type == 4)
        badBits = (sdkVer > 0x05050510) ? (mask & ~0xF) : (mask & ~0x7);
    else if (type == 5 || type == 6)
        badBits = mask & ~0x1;
    else if (type == 7)
        badBits = mask & ~0xF;
    else if (type == 8)
        badBits = mask & ~0x3;
    else if (type == 9 || type == 10)
        badBits = mask & ~0x7;
    else if (type != CERT_TYPE_ALL) {
        pspSetK1(oldK1);
        return SCE_ERROR_NOT_FOUND;
    } else
        badBits = 0;
    if (badBits != 0) {
        pspSetK1(oldK1);
        return SCE_ERROR_NOT_FOUND;
    }

    /* For CERT_TYPE_ALL, a type is only loaded for callers built with an SDK newer than the one it came with. */
    CERT_LOAD_TYPE(1, type == CERT_TYPE_ALL)
    CERT_LOAD_TYPE(3, type == CERT_TYPE_ALL && sdkVer > 0x03030010)
    CERT_LOAD_TYPE(2, type == CERT_TYPE_ALL)
    CERT_LOAD_TYPE(4, type == CERT_TYPE_ALL && sdkVer > 0x0200000F)
    CERT_LOAD_TYPE(5, type == CERT_TYPE_ALL && sdkVer > 0x02000010)
    CERT_LOAD_TYPE(6, type == CERT_TYPE_ALL && sdkVer > 0x02000010)
    CERT_LOAD_TYPE(7, type == CERT_TYPE_ALL && sdkVer > 0x02000010)
    CERT_LOAD_TYPE(8, type == CERT_TYPE_ALL && sdkVer > 0x02060010)
    CERT_LOAD_TYPE(9, type == CERT_TYPE_ALL && sdkVer > 0x04010010)
    CERT_LOAD_TYPE(10, type == CERT_TYPE_ALL && sdkVer > 0x0605FFFF)

    if (outSize != NULL)
        *outSize = totalSize;

    pspSetK1(oldK1);
    return count;
}

/* Subroutine sceLoadCertInit - Address 0x000007A4 */
s32 sceLoadCertInit(void)
{
    return SCE_ERROR_OK;
}

/* Subroutine sceLoadCertEnd - Address 0x000007AC */
s32 sceLoadCertEnd(void)
{
    return SCE_ERROR_OK;
}
