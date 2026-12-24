/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Decryption and MAC check wrappers around sceAmctrl_driver. */

#include <iofilemgr_kernel.h>
#include <sysmem_kdebug.h>

#include "psheet_int.h"

/* Subroutine drmbb_decrypt - Address 0x00002134 */
s32 drmbb_decrypt(void *buf, SceSize size, u32 seed, u8 *versionKey, u8 *headerKey)
{
    s32 ret;

    ret = sceDrmBBCipherInit(&g_work.decKey, 1, 2, headerKey, versionKey, seed);
    if (ret >= 0) {
        ret = sceDrmBBCipherUpdate(&g_work.decKey, buf, size);
        if (ret >= 0) {
            ret = sceDrmBBCipherFinal(&g_work.decKey);
            if (ret >= 0)
                return 0;
        }
    }

    Kprintf("%s: %s(): error 0x%08X\n\n", "decrypt_wrapper.c", "drmbb_decrypt", ret);
    return SCE_PSHEET_ERROR_CRYPTO;
}

/* Subroutine drmbb_mac_check - Address 0x000021F0 */
s32 drmbb_mac_check(SceUID fd, s32 offset, u32 size, u8 *versionKey, u8 *mac)
{
    s32 ret;
    u32 pos;
    u32 readSize;

    ret = sceIoLseek32(fd, offset, SCE_SEEK_SET);
    if (ret < offset)
        goto error;

    ret = sceDrmBBMacInit(&g_work.macKey, 1);
    if (ret < 0)
        goto error;

    for (pos = 0; pos < size; pos += g_ctrl.bufSize) {
        readSize = size - pos;
        if (readSize > g_ctrl.bufSize)
            readSize = g_ctrl.bufSize;
        ret = sceIoRead(fd, g_ctrl.buf, readSize);
        if (ret < (s32)readSize)
            goto error;

        ret = sceDrmBBMacUpdate(&g_work.macKey, g_ctrl.buf, readSize);
        if (ret < 0)
            goto error;

        ret = get_state();
        if (ret == 1)
            ret = SCE_PSHEET_ERROR_ABORTED;
        if (ret < 0)
            goto error;
    }

    /* Without a MAC given, it follows the data in the file. */
    if (mac == NULL) {
        ret = sceIoRead(fd, g_ctrl.buf, 16);
        if (ret < 16)
            goto error;
        mac = g_ctrl.buf;
    }

    ret = sceDrmBBMacFinal2(&g_work.macKey, mac, versionKey);
    if (ret >= 0)
        return 0;
    ret = SCE_PSHEET_ERROR_INVALID_MAC;

error:
    Kprintf("%s: error %08x\n", "decrypt_wrapper.c", ret);
    if (ret == (s32)SCE_AMCTRL_ERROR_MAC_MISMATCH)
        return SCE_PSHEET_ERROR_INVALID_MAC;
    if ((ret & ~0xFF) == (s32)SCE_AMCTRL_ERROR_MAC_MISMATCH)
        return SCE_PSHEET_ERROR_CRYPTO;
    return (ret < 0) ? ret : (s32)SCE_PSHEET_ERROR_INVALID_MAC;
}
