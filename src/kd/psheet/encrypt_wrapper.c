/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Encryption and MAC wrappers around sceAmctrl_driver. */

#include <sysmem_kdebug.h>

#include "psheet_int.h"

/* Subroutine data_encrypt - Address 0x00001F4C */
s32 data_encrypt(void *buf, SceSize size, u8 *versionKey, u8 *headerKey)
{
    s32 ret;

    ret = sceDrmBBCipherInit(&g_work.encKey, 2, 1, headerKey, versionKey, 0);
    if (ret >= 0) {
        ret = sceDrmBBCipherUpdate(&g_work.encKey, buf, size);
        if (ret >= 0) {
            ret = sceDrmBBCipherFinal(&g_work.encKey);
            if (ret >= 0)
                return 0;
        }
    }

    Kprintf("%s: %s(): error 0x%08X\n\n", "encrypt_wrapper.c", "data_encrypt", ret);
    return SCE_PSHEET_ERROR_CRYPTO;
}

/* Subroutine create_mac - Address 0x00002000 */
s32 create_mac(void *buf, SceSize size, u8 *versionKey, u8 *mac)
{
    s32 ret;

    ret = sceDrmBBMacInit(&g_work.macKey, 2);
    if (ret >= 0) {
        ret = sceDrmBBMacUpdate(&g_work.macKey, buf, size);
        if (ret >= 0) {
            ret = sceDrmBBMacFinal(&g_work.macKey, mac, versionKey);
            if (ret >= 0)
                return 0;
        }
    }

    Kprintf("%s: %s(): error 0x%08X\n\n", "encrypt_wrapper.c", "create_mac", ret);
    return SCE_PSHEET_ERROR_CRYPTO;
}

/* Subroutine encrypt_and_mac - Address 0x000020C8 */
s32 encrypt_and_mac(void *buf, SceSize size, u8 *versionKey, u8 *headerKey, u8 *mac)
{
    s32 ret;

    ret = data_encrypt(buf, size, versionKey, headerKey);
    if (ret >= 0)
        ret = pspMin(create_mac(buf, size, versionKey, mac), 0);

    return ret;
}
