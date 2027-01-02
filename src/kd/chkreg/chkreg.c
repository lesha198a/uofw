/* Copyright (C) The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * uofw/src/kd/chkreg/chkreg.c
 *
 * Check Region
 * 
 * The chkreg module is used as a resident library to provide several APIs to kernel modules to get hardware-specific
 * information about the calling PSP system:
 *
 *    • The Ps code (a unique 16-byte value for the PSP system including hardware information like unit type
 *      (debug/retail/...) and equipped motherboard version)
 *    • The Ps flags which, for example, indicate whether special test/debug functionalities are available in the system
 *      (QA flag)
 *    • The PSP series the PSP model belongs to (PSP-1000 series,...)
 *    • Whether or not specific region-protected UMD content can be played on the PSP system
 */

#include <common_imp.h>

#include <chkreg.h>
#include <idstorage.h>
#include <memlmd.h>
#include <threadman_kernel.h>

SCE_MODULE_INFO(
    "sceChkreg", 
    SCE_MODULE_KERNEL | SCE_MODULE_KIRK_SEMAPHORE_LIB | 
    SCE_MODULE_ATTR_EXCLUSIVE_LOAD | SCE_MODULE_ATTR_EXCLUSIVE_START, 
    1, 9);

SCE_MODULE_BOOTSTART("_sceChkregInit");
SCE_MODULE_STOP("_sceChkregEnd");

SCE_SDK_VERSION(0x06060002); /* not SDK_VERSION: this module was built with 6.60.0002 */

#define CHKREG_HASH_DATA_PAYLOAD_SIZE (0x34)

typedef struct {
	u32 hashSize; // 0;
	u8 hashData[CHKREG_HASH_DATA_PAYLOAD_SIZE];
} SceChkregHashData; // Size = 0x38 bytes

/*
 * The UMD-region codes are an array of SceIdStorageUMDRegionCodeInfo. The original computes the address of its second
 * word with an OR, which the compiler only does for an array of words.
 */
#define CHKREG_REGION_CODE_INFO_COUNT \
    (SCE_ID_STORAGE_LEAF_CONSOLE_ID_OPEN_PSID_3_UMD_1_OFFSET_REGION_CODES_SIZE / sizeof(SceIdStorageUMDRegionCodeInfo))
#define REGION_CODE(p, i)     ((p)[(i) * 2])
#define REGION_FLAGS(p, i)    ((p)[(i) * 2 | 1])

#define CHKREG_UNK9BC_SIZE    (0x14)
const u8 g_unk9BC[CHKREG_UNK9BC_SIZE] =
{
    0x5F, 0x7C, 0x9B, 0x91,
    0x60, 0xFF, 0xB3, 0xCE,
    0x41, 0x9E, 0xBD, 0x2A,
    0x4E, 0x4B, 0x1B, 0x15,
    0x2C, 0x2A, 0xDF, 0xA0,
}; // 0x000009BC

/*
 * The number of SceIdStorageUMDRegionCodeInfo blocks existing in the IDStorage starting at leaf
 * SCE_ID_STORAGE_LEAF_CONSOLE_ID_OPEN_PSID_3_UMD_1_OFFSET_REGION_CODES.
 * 
 * Note: This might span continuous IDStorage leafs.
 */
u32 g_numUMDRegionCodeInfoEntries; // 0x00000A40
u32 g_isUMDRegionCodesObtained; // 0x00000A44
u32 g_isConsoleIdCertificateObtained; // 0x00000A48

#define CHKREG_ID_STORAGE_UMD_CONFIG_SIZE    (5 * SCE_ID_STORAGE_LEAF_SIZE)
u8 g_idStorageUMDConfig[CHKREG_ID_STORAGE_UMD_CONFIG_SIZE]; // 0x00000A80

SceIdStorageConsoleIdCertificate g_ConsoleIdCertificate; // 0x00001480

SceUID g_semaId; // 0x00001538

SceChkregHashData g_unk1540; // 0x00001540

u8 *g_pIdStorageUMDConfig = (u8 *)&g_idStorageUMDConfig; // 0x00000A00
SceChkregHashData *g_pWorkBuffer = &g_unk1540; // 0x00000A04

// Subroutine sub_00000000 - Address 0x00000000
/* Reads UMD-region code related info from ID-Storage. */
s32 _sceChkregLookupUMDRegionCodeInfo(void)
{
    const u32 *pRegionCodeInfo =
        (u32 *)&g_idStorageUMDConfig[SCE_ID_STORAGE_LEAF_CONSOLE_ID_OPEN_PSID_3_UMD_1_OFFSET_REGION_CODES];
    s32 isFound;
    s32 i;

    /* Read UMD ID Storage leafs and store them for later use, such as region checking. */
    for (i = 0; i < SCE_ID_STORAGE_LEAF_ID_UMD_COUNT; i++) {
        u8 *pLeaf = &g_pIdStorageUMDConfig[i * SCE_ID_STORAGE_LEAF_SIZE];

        if (sceIdStorageReadLeaf(SCE_ID_STORAGE_LEAF_CONSOLE_ID_OPEN_PSID_3_UMD_1 + i, pLeaf) < SCE_ERROR_OK
            && sceIdStorageReadLeaf(SCE_ID_STORAGE_LEAF_ID_BACKUP_CONSOLE_ID_OPEN_PSID_3_UMD_1 + i, pLeaf) < SCE_ERROR_OK)
            return SCE_ERROR_NOT_FOUND;
    }

    /* The last used UMD-region-code entry gives the number of entries. */
    isFound = SCE_FALSE;
    for (i = 0; i < (s32)CHKREG_REGION_CODE_INFO_COUNT; i++) {
        if (REGION_CODE(pRegionCodeInfo, i) == 1 && REGION_FLAGS(pRegionCodeInfo, i) == 0) {
            isFound = SCE_TRUE;
            break;
        }
        if (REGION_CODE(pRegionCodeInfo, i) == 1 && REGION_FLAGS(pRegionCodeInfo, i) == 0x70000000) {
            isFound = SCE_TRUE;
            break;
        }
    }
    if (!isFound)
        return SCE_ERROR_OUT_OF_MEMORY;

    g_numUMDRegionCodeInfoEntries = i + 1;
    g_isUMDRegionCodesObtained = SCE_TRUE;

    return SCE_ERROR_OK;
}

// Subroutine sub_00000128 - Address 0x00000128
/* Checks whether the specified UMD-media type and region ID is valid. */
s32 _sceChkregCheckRegion(u32 arg0, u32 umdMediaTypeRegionId)
{
    const u32 *pRegionCodeInfo =
        (u32 *)&g_idStorageUMDConfig[SCE_ID_STORAGE_LEAF_CONSOLE_ID_OPEN_PSID_3_UMD_1_OFFSET_REGION_CODES];
    u32 i;

    for (i = 0; i < g_numUMDRegionCodeInfoEntries; i++) {
        if (umdMediaTypeRegionId == REGION_CODE(pRegionCodeInfo, i) && arg0 == REGION_FLAGS(pRegionCodeInfo, i))
            return SCE_TRUE;
    }

    return SCE_FALSE;
}

// Subroutine sub_00000190 - Address 0x00000190
/* Obtains the console-ID certificate from ID-Storage. */
s32 _sceChkregLookupConsoleIdCertificate(void)
{
    /* Obtain a ConsoleId certificate. */
    if (sceIdStorageLookup(SCE_ID_STORAGE_LEAF_CONSOLE_ID_OPEN_PSID_1, SCE_ID_STORAGE_LEAF_CONSOLE_ID_OPEN_PSID_1_OFFSET_CONSOLE_ID_CERTIFICATE_1, &g_ConsoleIdCertificate, KIRK_CERT_LEN) < SCE_ERROR_OK
        && sceIdStorageLookup(SCE_ID_STORAGE_LEAF_ID_BACKUP_CONSOLE_ID_OPEN_PSID_1, SCE_ID_STORAGE_LEAF_CONSOLE_ID_OPEN_PSID_1_OFFSET_CONSOLE_ID_CERTIFICATE_1, &g_ConsoleIdCertificate, KIRK_CERT_LEN) < SCE_ERROR_OK) // 0x000001B0 & 0x000001F0
    {
        return SCE_ERROR_NOT_FOUND;
    }

    g_isConsoleIdCertificateObtained = SCE_TRUE; // 0x000001D4

    return SCE_ERROR_OK;
}

// Subroutine sub_0000020C - Address 0x0000020C
/* Verifies the obtained console-ID certificate from ID-Storage for correctness. */
s32 _sceChkregVerifyConsoleIdCertificate(void)
{
    s32 status;

    status = sceUtilsBufferCopyWithRange(NULL, 0, (u8 *)&g_ConsoleIdCertificate, KIRK_CERT_LEN, KIRK_CMD_CERT_VER); // 0x0x00000228

    if (status != SCE_ERROR_OK)
        status = SCE_ERROR_INVALID_FORMAT;

    return status;
}

// Subroutine module_start - Address 0x00000248
s32 _sceChkregInit(SceSize args, const void *argp)
{
    u32 i;

    (void)args;
    (void)argp;

    for (i = 0; i < sizeof g_idStorageUMDConfig; i++)
        g_pIdStorageUMDConfig[i] = 0;

    for (i = 0; i < sizeof g_ConsoleIdCertificate; i++)
        ((u8 *)&g_ConsoleIdCertificate)[i] = 0;

    g_numUMDRegionCodeInfoEntries = 0;
    g_isUMDRegionCodesObtained = SCE_FALSE;
    g_isConsoleIdCertificateObtained = SCE_FALSE;

    /* Create a module semaphore which acts as a mutex. */
    g_semaId = sceKernelCreateSema("SceChkreg", SCE_KERNEL_SA_THFIFO, 1, 1, NULL);

    /* If the semaphore could not be created successfully, unload the module. Otherwise keep it in memory. */
    return (g_semaId < 1) ? SCE_KERNEL_NO_RESIDENT : SCE_KERNEL_RESIDENT;
}

// Subroutine module_stop - Address 0x000002E0
s32 _sceChkregEnd(SceSize args, const void *argp)
{
    SceUInt timeout = 1 * 1000 * 1000;
    u32 i;

    (void)args;
    (void)argp;

    for (i = 0; i < sizeof g_idStorageUMDConfig; i++)
        g_pIdStorageUMDConfig[i] = 0;

    for (i = 0; i < sizeof g_ConsoleIdCertificate; i++)
        ((u8 *)&g_ConsoleIdCertificate)[i] = 0;

    g_numUMDRegionCodeInfoEntries = 0;
    g_isUMDRegionCodesObtained = SCE_FALSE;
    g_isConsoleIdCertificateObtained = SCE_FALSE;

    /* Only stop the module when it is not currently used by other modules. */
    if (sceKernelWaitSema(g_semaId, 1, &timeout) == SCE_ERROR_OK) {
        sceKernelDeleteSema(g_semaId);
        return SCE_KERNEL_STOP_SUCCESS;
    }

    /* Module still in use, don't stop it yet. */
    return SCE_KERNEL_STOP_FAIL;
}

// Subroutine sceChkreg_driver_54495B19 - Address 0x00000390
s32 sceChkregCheckRegion(u32 umdMediaType, u32 regionId)
{
    s32 status = SCE_ERROR_SEMAPHORE;

    /* Allow only one access at a time. */
    if (sceKernelWaitSema(g_semaId, 1, NULL) != SCE_ERROR_OK)
        goto out;

    if (g_isUMDRegionCodesObtained || (status = _sceChkregLookupUMDRegionCodeInfo()) == SCE_ERROR_OK)
        status = _sceChkregCheckRegion(0x80000000, umdMediaType | regionId);

    /* Release acquired semaphore resource. */
    if (sceKernelSignalSema(g_semaId, 1) != SCE_ERROR_OK)
        status = SCE_ERROR_SEMAPHORE;

out:
    return status;
}

// Subroutine sceChkreg_driver_59F8491D - Address 0x00000438
s32 sceChkregGetPsCode(ScePsCode *pPsCode)
{
    const u8 *pConsoleId;
    s32 status = SCE_ERROR_SEMAPHORE;

    /* Allow only one access at a time. */
    if (sceKernelWaitSema(g_semaId, 1, NULL) != SCE_ERROR_OK)
        goto out;

    /* Obtain the PS code if successfully verified. */
    if (g_isConsoleIdCertificateObtained || (status = _sceChkregLookupConsoleIdCertificate()) == SCE_ERROR_OK) {
        status = _sceChkregVerifyConsoleIdCertificate();
        if (status != SCE_ERROR_OK)
            goto end;

        pConsoleId = (u8 *)&g_ConsoleIdCertificate.consoleId;

        /* The certificate is big-endian. The original copies single bytes, so pPsCode needs no alignment. */
        ((u8 *)pPsCode)[0] = pConsoleId[3]; // companyCode
        ((u8 *)pPsCode)[1] = pConsoleId[2];
        ((u8 *)pPsCode)[2] = pConsoleId[5]; // productCode
        ((u8 *)pPsCode)[3] = pConsoleId[4];
        ((u8 *)pPsCode)[4] = pConsoleId[7]; // productSubCode
        ((u8 *)pPsCode)[5] = pConsoleId[6];
        ((u8 *)pPsCode)[6] = pConsoleId[8] >> 2; // factoryCode
        ((u8 *)pPsCode)[7] = 0;
    }

end:
    /* Release acquired semaphore resource. */
    if (sceKernelSignalSema(g_semaId, 1) != SCE_ERROR_OK)
        status = SCE_ERROR_SEMAPHORE;

out:
    return status;
}

// Subroutine sceChkregGetGmshrHash - Address 0x0000051C
s32 sceChkregGetGmshrHash(const u8 *arg0, u8 *pHash)
{
    s32 status = SCE_ERROR_SEMAPHORE;
    u8 *pHashData;
    u32 i;
    u32 j;

    /* Allow only one access at a time. */
    if (sceKernelWaitSema(g_semaId, 1, NULL) != SCE_ERROR_OK)
        goto out;

    /* The hashed data: 0x14 bytes of Chkreg specific data followed by two 0x10 byte parts of the input data. */
    pHashData = g_pWorkBuffer->hashData;
    g_unk1540.hashSize = CHKREG_HASH_DATA_PAYLOAD_SIZE;

    for (i = 0; i < sizeof g_unk9BC; i++)
        pHashData[i] = g_unk9BC[i];

    pHashData += sizeof g_unk9BC;
    for (i = 0; i < 0x10; i++)
        pHashData[i] = arg0[0xD4 + i];

    pHashData += 0x10;
    for (i = 0; i < 0x10; i++)
        pHashData[i] = arg0[0x140 + i];

    /* Compute SHA1 hash. */
    status = sceUtilsBufferCopyWithRange((u8 *)g_pWorkBuffer, sizeof(SceChkregHashData), (u8 *)g_pWorkBuffer,
        sizeof(SceChkregHashData), KIRK_CMD_HASH_GEN_SHA1);
    if (status != SCE_ERROR_OK) {
        if (status < SCE_ERROR_OK)
            status = SCE_ERROR_BUSY;
        else
            status = (status == KIRK_NOT_INITIALIZED) ? SCE_ERROR_NOT_INITIALIZED : SCE_ERROR_NOT_SUPPORTED;
    } else {
        /* Copy first 16 byte of computed hash to target buffer. */
        for (i = 0; i < 0x10; i++)
            pHash[i] = ((u8 *)g_pWorkBuffer)[i];
        status = SCE_ERROR_OK;
    }

    /* Clear work buffer. */
    for (j = 0; j < sizeof(SceChkregHashData); j++)
        ((u8 *)g_pWorkBuffer)[j] = 0;

    /* Release acquired semaphore resource. */
    if (sceKernelSignalSema(g_semaId, 1) != SCE_ERROR_OK)
        status = SCE_ERROR_SEMAPHORE;

out:
    return status;
}

// Subroutine sceChkreg_driver_6894A027 - Address 0x000006B8
s32 sceChkregGetPsFlags(u8 *pPsFlags, s32 index)
{
    s32 status = SCE_ERROR_INVALID_INDEX;

    if (index != SCE_CHKREG_PS_FLAGS_INDEX_DEFAULT)
        goto out;

    status = SCE_ERROR_SEMAPHORE;

    /* Allow only one access at a time. */
    if (sceKernelWaitSema(g_semaId, 1, NULL) != SCE_ERROR_OK)
        goto out;

    /* Obtain the PS flags if successfully verified. */
    if (g_isConsoleIdCertificateObtained || (status = _sceChkregLookupConsoleIdCertificate()) == SCE_ERROR_OK) {
        status = _sceChkregVerifyConsoleIdCertificate();
        if (status == SCE_ERROR_OK) {
            /*
             * FactoryCode check:
             *
             * The PsFlags (which can include the QA flag, for example) are only returned when the factory code has been
             * set to "Diag". As such, the 8th byte in the SceConsoleId data needs to be:
             *
             *     1000 11XX (values 0x8C - 0x8F, with the lower two bit being SceConsoleId.psFlagsMajor)
             */
            const u8 *pConsoleId = (u8 *)&g_ConsoleIdCertificate.consoleId;

            if (pConsoleId[8] >> 2 == SCE_PSP_FACTORY_CODE_DIAG) {
                // uOFW note: Null check missing for pPsFlags
                *pPsFlags = (pConsoleId[8] << 6) | (pConsoleId[9] >> 2); // psFlagsMajor, psFlagsMinor
            } else
                status = SCE_ERROR_INVALID_VALUE;
        }
    }

    /* Release acquired semaphore resource. */
    if (sceKernelSignalSema(g_semaId, 1) != SCE_ERROR_OK)
        status = SCE_ERROR_SEMAPHORE;

out:
    return status;
}

// Subroutine sceChkreg_driver_7939C851 - Address 0x0000079C
s32 sceChkregGetPspModel(void)
{
    s32 status;
    ScePsCode psCode;

    status = sceChkregGetPsCode(&psCode); // 0x000007A4
    if (status != SCE_ERROR_OK)
        goto out;

    switch (psCode.productSubCode)
    {
        case SCE_PSP_PRODUCT_SUB_CODE_TA_079_TA_081:
        case SCE_PSP_PRODUCT_SUB_CODE_TA_082_TA_086:
            status = SCE_CHKREG_PSP_MODEL_1000_SERIES;
            break;
        case SCE_PSP_PRODUCT_SUB_CODE_TA_085_TA_088:
            status = SCE_CHKREG_PSP_MODEL_2000_SERIES;
            break;
        case SCE_PSP_PRODUCT_SUB_CODE_TA_090_TA_092:
        case SCE_PSP_PRODUCT_SUB_CODE_TA_093:
        case SCE_PSP_PRODUCT_SUB_CODE_TA_095:
            status = SCE_CHKREG_PSP_MODEL_3000_SERIES;
            break;
        case SCE_PSP_PRODUCT_SUB_CODE_TA_091:
        case SCE_PSP_PRODUCT_SUB_CODE_TA_094:
        case SCE_PSP_PRODUCT_SUB_CODE_TA_096_TA_097:
            // uOFW note: Before the release of the PSP E-1000, '4' was returned for the PSP N-1000 series.
            // In 6.60, however, both the PSP N-1000 and PSP E-1000 series are grouped together as value '5'.
            // Why is that?
            status = SCE_CHKREG_PSP_MODEL_N1000_E1000_SERIES;
            break;
        default:
            status = SCE_CHKREG_PSP_MODEL_UNKNOWN_SERIES;
            break;
    }

out:
    return status;
}
