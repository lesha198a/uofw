/* Copyright (C) 2011, 2012, 2013 The uOFW team
   See the file COPYING for copying permission.
*/

/*
 * uofw/src/loadcore/loadelf.c
 * 
 * Loadelf represents most of the basic API of the File Loader.  It is
 * responsible for performing checks on loadable ELF files and loading 
 * them.  Loading them also implies taking care of any relocation of the 
 * files if needed.
 * 
 * The File Loader defines two possible object file types for modules:
 *    a) a static ELF
 *    b) a relocatable object file - named PRX (Playstation Relocatable Executable)
 * 
 * PRX comes with a few unique attributes compared to normal ELF's:
 *    a) Customized Program Headers
 *    b) Non-standard MIPS relocation sections
 *    c) a unique ELF type
 * 
 * 
 * Module segment order:
 * 
 * A single module needs to have at least three segments and max 
 * SCE_KERNEL_MAX_MODULE_SEGMENT segments.  These segments are typically 
 * located in consecutive order:
 *    Segment       Description
 * 
 *    TEXT          Includes instruction code and data structures used for
 *                  linking between modules.
 *    DATA          Contains initialized data values.
 *    BSS           Contains uninitialized data values.
 * 
 * Note: These segments can consist of several sections, i.e. the TEXT segment
 *       can contain a .text section (instruction code) and .sceStub.text.xxx
 *       sections (these sections contain the function stubs of the imported
 *       libraries a module is using - the "xxx" stand for the name of imported
 *       library).
 */

#include <sysmem_kdebug.h>
#include <sysmem_utils_kernel.h>
#include "loadelf.h"
#include "module.h"

/* Relocation types of compressed relocation segments (PT_PRX_RELOC2), their numbers are not those of the ELF types. */
#define PRX_RELOC2_NONE             (0)
#define PRX_RELOC2_LO16             (1)
#define PRX_RELOC2_32               (2)
#define PRX_RELOC2_26               (3)
#define PRX_RELOC2_HI16             (4)
#define PRX_RELOC2_LO16_2           (5)
#define PRX_RELOC2_J                (6)
#define PRX_RELOC2_JAL              (7)

/* Create the upper half of an address whose lower half is added as a signed number. */
#define HI16(addr)                  ((((addr) >> 15) + 1) >> 1 & 0xFFFF)

/* Relocate the word address in the jump instruction "instr" located at "pc". */
#define RELOCATE_JUMP(instr, pc, data) \
    (((((((instr) & 0x03FFFFFF) << 2) | ((pc) & 0xF0000000)) + (data)) >> 2) & 0x03FFFFFF)

/* Modules with kernel privileges use one of these two decryption modes. */
#define IS_KERNEL_DECRYPT_MODE(mode) \
    ((mode) == DECRYPT_MODE_BOGUS_MODULE || (mode) == DECRYPT_MODE_KERNEL_MODULE)

#define ELF_MEMORY_BLOCK_NAME       "SceLoadElfBlock"

/* KL4E compressed file's magic number. */
#define KL4E_COMPRESSION_SIGNATURE  "KL4E"

static s32 sceKernelApplyPspRelSegment2(u32 *segmentAddr, u32 nSegments, u8 *relocData, u32 relocSize);
static s32 sceKernelApplyPspRelSection(u32 *segmentAddr, u32 nSegments, Elf32_Rel *relocInfo, u32 fileSize);
static s32 PspUncompress(u8 *modBuf, SceLoadCoreExecFileInfo *execInfo, u32 *arg2);
static void readElfSegmentInfo(PspHeader *header, SceLoadCoreExecFileInfo *execInfo);
static s32 CheckElfSection(Elf32_Ehdr *elfHeader, SceLoadCoreExecFileInfo *execInfo);
static s32 CheckElfSectionPRX(Elf32_Ehdr *elfHeader, SceLoadCoreExecFileInfo *execInfo);
static s32 CheckElfImage(Elf32_Ehdr *elfHeader1 __attribute((unused)), Elf32_Ehdr *elfHeader2, Elf32_Phdr *progHeader);
static s32 CheckTick(u8 *modBuf);

//LoadCoreForKernel_D3353EC4 - Address 0x00003FAC
s32 sceKernelCheckExecFile(u8 *buf, SceLoadCoreExecFileInfo *execInfo) 
{
    SceHeader *sceHeader = NULL;
    PspHeader *pspHeader = NULL;   
    Elf32_Ehdr *elfHeader = NULL;
    Elf32_Phdr *elfProgHeader = NULL;
    u32 lowAddr;
    u32 maxAddr;
    u32 maxOffset;
    s32 i;
    u32 size, newSize;
    s32 nSegments;
    s32 status;
    u8 isUncompressed;
    
    if (execInfo == NULL)
        return SCE_ERROR_KERNEL_ERROR;

    size = 0;
    isUncompressed = SCE_FALSE;
    maxAddr = maxOffset = 0;
    
    sceHeader = (SceHeader *)buf;
    if (((sceHeader->magic[0] << 24) | (sceHeader->magic[1] << 16) | (sceHeader->magic[2] << 8) | sceHeader->magic[3]) == SCE_MAGIC) { //0x00003FE0
        if (sceHeader->hdrVersion == SCE_HEADER_BETA_VERSION)
            return SCE_ERROR_KERNEL_CANNOT_USE_BETA_VER_MODULE;
        
        size = sceHeader->size;
        if ((s32)sceHeader->size < SCE_HEADER_SIZE) //0x000043B4
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
         
        if ((s32)((sceHeader->size + (u32)buf) ^ (u32)buf) < 0) //0x000043C4
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE; 
    }
    /* skip SCE header if necessary */
    buf += size;
    
    if ((s32)size < 0) //0x00003FE8
        return size;
    
    if (!(execInfo->modeAttribute & SCE_EXEC_FILE_NO_COMPRESSION)) { //0x00003FF8        
        execInfo->isDecrypted = SCE_FALSE; //0x00004008
        if ((u32)buf & (SCE_HEADER_SIZE - 1)) { //0x00004004
            execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF;
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        }
        
        pspHeader = (PspHeader *)buf;
        if (((pspHeader->magic[0] << 24) | (pspHeader->magic[1] << 16) | (pspHeader->magic[2] << 8) | pspHeader->magic[3]) == PSP_MAGIC) { //0x00004018
            execInfo->modInfoAttribute = pspHeader->modAttribute; //0x00004298
            if (pspHeader->decryptMode == 0) //0x000042A0
                execInfo->modInfoAttribute = pspHeader->modAttribute & ~SCE_MODULE_PRIVILEGE_LEVELS; //0x000042B0              

            execInfo->decSize = pspHeader->elfSize; //0x000042BC
            execInfo->execAttribute = pspHeader->compAttribute;
            execInfo->execSize = pspHeader->pspSize; //0x000042C8
            execInfo->isKernelMod = SCE_FALSE;
            execInfo->entryAddr = pspHeader->bootEntry; //0x000042D4
            if (IS_KERNEL_ADDR(pspHeader->modInfoOffset) && pspHeader->decryptMode) //0x000042DC & 0x00004378
                execInfo->isKernelMod = SCE_TRUE; //0x00004384

            execInfo->moduleInfoOffset = pspHeader->modInfoOffset & 0x1FFFFFFF; //0x000042E8
            execInfo->overlapSize = 0; //0x000042F4
            execInfo->bssSize = pspHeader->bssSize;
            if (execInfo->execAttribute & SCE_EXEC_FILE_GZIP_OVERLAP) //0x000042FC
                execInfo->overlapSize = pspHeader->overlapSize;

            if (!(execInfo->modeAttribute & SCE_EXEC_FILE_NO_HEADER_COMPRESSION)) { //0x00004310
                if (((execInfo->execAttribute & SCE_EXEC_FILE_COMPRESSED) == 0) || execInfo->topAddr != NULL) { //0x0000431C & 0x00004328
                    status = PspUncompress((u8 *)pspHeader, execInfo, &newSize); //0x00004360
                    if (status != SCE_ERROR_OK)
                        return status; //0x00004368

                    isUncompressed = SCE_TRUE;
                }
            }
            /* The header is overwritten when the file is decrypted in place. */
            if (!isUncompressed) {
                execInfo->elfType = SCE_EXEC_FILE_TYPE_PRX; //0x0000433C
                if (execInfo->execAttribute & SCE_EXEC_FILE_ELF) //0x00004338
                    execInfo->elfType = SCE_EXEC_FILE_TYPE_ELF; //0x00004344

                readElfSegmentInfo(pspHeader, execInfo); //0x00004354
            }
        }
        else {
            //0x00004020
            execInfo->execSize = 0;
        }
        if (execInfo->execSize != 0 && !execInfo->isDecrypted && !execInfo->isDecompressed) { //0x00004028 & 0x00004034 & 0x00004040
            execInfo->execSize += size; //0x000040B8
            return SCE_ERROR_OK;
        }
        //0x0000404C
        if (execInfo->execAttribute & SCE_EXEC_FILE_COMPRESSED) { //0x00004050
            execInfo->isCompressed = SCE_TRUE; //0x00004060
            buf = execInfo->topAddr;
            execInfo->fileBase = execInfo->topAddr; //0x00004064
        }       
    }
    execInfo->topAddr = (void *)SCE_KERNEL_VALUE_UNITIALIZED; //0x0000406C
    execInfo->modCodeSize = 0; //0x00004078
    execInfo->maxSegAlign = 0; //0x0000407C
    
    elfHeader = (Elf32_Ehdr *)buf;
    if (elfHeader->e_ident[EI_CLASS] == ELFCLASS32 && elfHeader->e_ident[EI_DATA] == ELFDATA2LSB) { //0x00004084               
        if (elfHeader->e_machine == EM_MIPS_ALLEGREX) { //0x000040F0
            if ((s32)elfHeader->e_phoff <= 0 || (s32)((((u32)buf + elfHeader->e_phoff) ^ (u32)buf)) < 0 || 
             (u32)buf + elfHeader->e_phoff == 0) { //0x000040FC & 0x0000410C
                execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF;
                return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE; 
            }
            if (elfHeader->e_type == ET_EXEC) //0x00004124
                execInfo->elfType = SCE_EXEC_FILE_TYPE_ELF;
            else if (elfHeader->e_type == ET_SCE_PRX) //0x00004130
                execInfo->elfType = SCE_EXEC_FILE_TYPE_PRX;

            /* Don't load ELF's which don't have at least one program header. */
            if (elfHeader->e_phnum <= 0) { //0x0000413C
                execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF;
                return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE; 
            }
            nSegments = elfHeader->e_phnum;

            //0x00004140 - 0x00004164
            /* 
             * Search for the first loadable segment.  If there is no loadable
             * segment, don't load the ELF. 
             */
            elfProgHeader = (Elf32_Phdr *)(buf + elfHeader->e_phoff);           
            for (; elfProgHeader->p_type != PT_LOAD; elfProgHeader++) {
                 if (--nSegments <= 0) { //0x00004158
                     execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF;
                     return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
                 }
            }
            if (nSegments <= 0) { //0x0000416C
                execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF;
                return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
            }
            if (elfProgHeader->p_vaddr == elfProgHeader->p_paddr) { //0x0000417C
                execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004270
                execInfo->moduleInfoOffset = 0;
            }
            else {
                execInfo->moduleInfoOffset = elfProgHeader->p_paddr & 0x1FFFFFFF; //0x00004184
            }
            execInfo->topAddr = (void *)elfProgHeader->p_vaddr; //0x0000418C

            lowAddr = elfProgHeader->p_vaddr;
            //0x000041F4 - 0x0000425C
            for (i = 0; i < nSegments && elfProgHeader->p_type == PT_LOAD; i++, elfProgHeader++) { //0x000041A0
                 if (elfProgHeader->p_vaddr < lowAddr) { //0x000041FC
                     execInfo->topAddr = (void *)elfProgHeader->p_vaddr; //0x00004204
                     lowAddr = elfProgHeader->p_vaddr;
                 }
                 if (maxAddr < elfProgHeader->p_vaddr + elfProgHeader->p_memsz) //0x00004234
                     maxAddr = elfProgHeader->p_vaddr + elfProgHeader->p_memsz;
                 if (maxOffset < elfProgHeader->p_offset + elfProgHeader->p_filesz) //0x0000423C
                     maxOffset = elfProgHeader->p_offset + elfProgHeader->p_filesz;
                 if (execInfo->maxSegAlign < elfProgHeader->p_align) //0x00004238
                     execInfo->maxSegAlign = elfProgHeader->p_align; //0x00004240
            }
            execInfo->modCodeSize = maxAddr - lowAddr; //0x000041B0
            if (execInfo->elfType == SCE_EXEC_FILE_TYPE_ELF) { //0x000041B8
                execInfo->modCodeSize = maxAddr - (lowAddr & 0xFFFFFF00); //0x000041D8
                
                if (execInfo->execSize == 0) //0x000041D4
                    execInfo->execSize = maxOffset; //0x000041E8
            }
            if (((execInfo->modeAttribute & SCE_EXEC_FILE_NO_HEADER_COMPRESSION) == 0) || execInfo->execSize != 0)
                execInfo->execSize += size; //0x000040B8

            return SCE_ERROR_OK;
        }
    }   
    if (!(execInfo->modeAttribute & SCE_EXEC_FILE_NO_HEADER_COMPRESSION)) { //0x00004094
         execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x000040E4
         return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
    }
    if (execInfo->execSize != 0) //0x000040AC
        execInfo->execSize += size;

    return SCE_ERROR_OK; 
}

//LoadCoreForKernel_41D10899
/* Subroutine sceKernelProbeExecutableObject - Address 0x000043D8 */
s32 sceKernelProbeExecutableObject(u8 *buf, SceLoadCoreExecFileInfo *execInfo)
{
    SceHeader *sceHeader = NULL;
    Elf32_Ehdr *elfHeader = NULL;
    Elf32_Phdr *elfProgHeader = NULL;
    SceModuleInfo *modInfo = NULL;
    s32 size;
    u32 tmpModAttr;
    s32 status;
    u8 isPrx;
    
    size = 0;
    execInfo->textSize = 0; //0x000043F0
    execInfo->dataSize = 0;
    execInfo->bssSize = 0;
    
    sceHeader = (SceHeader *)buf;
    if (((sceHeader->magic[0] << 24) | (sceHeader->magic[1] << 16) | (sceHeader->magic[2] << 8) | sceHeader->magic[3]) == SCE_MAGIC) { //0x00004408
        if (sceHeader->hdrVersion == SCE_HEADER_BETA_VERSION) { //0x000048D8
            execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
            return SCE_ERROR_KERNEL_CANNOT_USE_BETA_VER_MODULE;
        }            
        if ((s32)sceHeader->size < SCE_HEADER_SIZE) { //0x000048E8
            execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        } 
        size = sceHeader->size; //0x000048FC
        
        if ((s32)((sceHeader->size + (u32)buf) ^ (u32)buf) < 0) { //0x000043C4
            execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;   
        }
    }   
    if (size < 0) { //0x00004410
        execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
        return size;      
    }
    /* skip SCE header if necessary */
    buf += size;
    
    if (!execInfo->isDecrypted && !execInfo->isDecompressed) { //0x0000441C
        status = sceKernelCheckExecFile(buf, execInfo); //0x000048B4
        if (status < SCE_ERROR_OK) { //0x000048C4
            execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
            return status;
        }
    }
    execInfo->textSize = 0; //0x00004434
    execInfo->dataSize = 0;
    execInfo->bssSize = 0;
    
    elfHeader = (Elf32_Ehdr *)buf;
    elfProgHeader = (Elf32_Phdr *)(elfHeader->e_phoff + buf); //0x00004444
    if ((s32)elfHeader->e_phoff <= 0 || ((s32)elfProgHeader ^ (s32)buf) < 0 || elfProgHeader == NULL) { //0x0000443C & 0x0000444C
        execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
        return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
    }    
    status = CheckElfImage(elfHeader, elfHeader, elfProgHeader); //0x0000445C
    if (status < SCE_ERROR_OK) { //0x00004464
        execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
        return status;
    }
    
    execInfo->entryAddr = elfHeader->e_entry; //0x00004480    
    //0x00004498
    switch (execInfo->elfType) {
    case SCE_EXEC_FILE_TYPE_PRX:
        isPrx = SCE_TRUE; //jumps to 0x000044A0
        break;
    case SCE_EXEC_FILE_TYPE_ELF:
        isPrx = SCE_FALSE; //jumps to 0x000046AC
        break;
    default: 
        execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
        return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
    }
    
    /* PRX */
    if (isPrx) { //0x00004498
        /* No moduleInfoOffset. */
        if (execInfo->moduleInfoOffset == 0) { //0x000044A4
            execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        }
        status = CheckElfSectionPRX(elfHeader, execInfo); //0x000044B0
        if (status < SCE_ERROR_OK) { //0x000044B8
            execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        }
        modInfo = (SceModuleInfo *)(buf + execInfo->moduleInfoOffset); //0x000044C8
        execInfo->moduleInfo = modInfo; //0x000044CC
        execInfo->exportsInfo = modInfo->entTop; //0x000044E0
        execInfo->exportsSize = modInfo->entEnd - modInfo->entTop;
        execInfo->importsSize = modInfo->stubEnd - modInfo->stubTop; //0x000044F0
        execInfo->importsInfo = modInfo->stubTop; //0x000044F8
        
        if (!execInfo->isDecrypted) { //0x000044F4
            if (modInfo->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS) { //0x0000469C
                execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
                return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
            }
        }
        else {
            tmpModAttr = modInfo->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS; //0x00004500
            if (tmpModAttr && tmpModAttr != (execInfo->modInfoAttribute & SCE_MODULE_PRIVILEGE_LEVELS)) { //0x00004504 & 0x00004514
                execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
                return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
            }
        }
        
        execInfo->modInfoAttribute |= (modInfo->modAttribute & ~SCE_MODULE_PRIVILEGE_LEVELS); //0x00004554
        if (execInfo->isDecrypted) //0x00004550
            return SCE_ERROR_OK;  
           
        if ((execInfo->modInfoAttribute & SCE_MODULE_PRIVILEGE_LEVELS) != SCE_MODULE_USER) { //0x00004558 - 0x00004590
            execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        }
        
        /* These API types can load decrypted files if execInfo->unk12 & 0x10 is set, some only in tool mode. */
        switch (execInfo->apiType) { //0x00004598 - 0x00004690
        case 0x10: case 0x110: case 0x112: case 0x114:
            if (execInfo->unk12 & 0x10) //0x000045FC
                return SCE_ERROR_OK;
            break;
        case 0x70: case 0x122:
            if (sceKernelIsToolMode() && (execInfo->unk12 & 0x10))
                return SCE_ERROR_OK;
            break;
        }
        
        execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
        return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;                    
    }
    
    /* ELF */
    status = CheckElfSection(elfHeader, execInfo); //0x000046B0
    if (status < SCE_ERROR_OK) { //0x000046B8
        execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
        return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE; 
    }
    /* Copy ModuleInfo. */
    modInfo = (SceModuleInfo *)(buf + execInfo->moduleInfoOffset); //0x000046C8
    execInfo->moduleInfo = modInfo; //0x000046CC
    execInfo->exportsInfo = modInfo->entTop; //0x000046E0
    execInfo->exportsSize = modInfo->entEnd - modInfo->entTop; //0x000046EC
    execInfo->importsSize = modInfo->stubEnd - modInfo->stubTop; //0x000046F0
    execInfo->importsInfo = modInfo->stubTop; //0x000046F8
    
    tmpModAttr = modInfo->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS;
    if (!execInfo->isDecrypted) { //0x000046F4
        if (tmpModAttr) { //0x000048A4
            execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE; 
        }        
    }
    else { 
        /* Module privilege level mismatch! Don't load ELF. */
        if (tmpModAttr && tmpModAttr != (execInfo->modInfoAttribute & SCE_MODULE_PRIVILEGE_LEVELS)) { //0x00004704 & 0x00004714
            execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        }
    }
    
    execInfo->modInfoAttribute |= (modInfo->modAttribute & ~SCE_MODULE_PRIVILEGE_LEVELS); //0x00004730
    /* Don't load ELF into Kernel memory. */
    if (IS_KERNEL_ADDR(execInfo->topAddr)) { //0x0000472C
        execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
        return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
    }
    /* Don't load privileged ELF. */
    if (execInfo->modInfoAttribute & SCE_MODULE_PRIVILEGE_LEVELS) { //0x00004738
        execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
        return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
    }
    
    /* Most API types only accept files which were encrypted. */
    switch (execInfo->apiType) { //0x00004740 - 0x00004898
    case 0x111: case 0x113: case 0x115: case 0x120:
    case 0x123: case 0x124: case 0x125: case 0x126:
    case 0x151: case 0x152: case 0x160: case 0x161: case 0x170: case 0x171:
        if (execInfo->isDecrypted) //0x000047F0
            return SCE_ERROR_OK;
        break;
    case 0x110: case 0x112: case 0x114:
        if ((execInfo->unk12 & 0x10) || execInfo->isDecrypted) //0x000047E8 & 0x000047F0
            return SCE_ERROR_OK;
        break;
    case 0x70: case 0x122:
        if (sceKernelIsToolMode() && ((execInfo->unk12 & 0x10) || execInfo->isDecrypted)) //0x0000479C & 0x000047AC
            return SCE_ERROR_OK;
        break;
    }

    execInfo->elfType = SCE_EXEC_FILE_TYPE_INVALID_ELF; //0x00004528
    return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;   
}

//Subroutine LoadCoreForKernel_1C394885 - Address 0x00004908
s32 sceKernelLoadExecutableObject(u8 *buf, SceLoadCoreExecFileInfo *execInfo) 
{
    SceHeader *sceHeader;
    Elf32_Ehdr *elfHeader;
    Elf32_Phdr *elfProgHeader;
    Elf32_Phdr *segmentHeader;
    Elf32_Phdr *relocHeader;
    Elf32_Shdr *elfSectionHdr;
    Elf32_Shdr *relocSection;
    void *relocData;
    u32 relocType;
    s32 backUpSegments;
    s32 size;
    s32 status;
    s32 nSegments;
    s32 segments;
    s32 i;
    u32 addr;
    
    size = 0;
    sceHeader = (SceHeader *)buf;
    if (((sceHeader->magic[0] << 24) | (sceHeader->magic[1] << 16) | (sceHeader->magic[2] << 8) | sceHeader->magic[3]) == SCE_MAGIC) { //0x00004948
        if (sceHeader->hdrVersion == SCE_HEADER_BETA_VERSION) //0x00004E3C
            return SCE_ERROR_KERNEL_CANNOT_USE_BETA_VER_MODULE;
            
        size = sceHeader->size; //0x00004E60
        if (size < SCE_HEADER_SIZE || (s32)((size + (u32)buf) ^ (u32)buf) < 0) //0x00004E4C & 0x00004E5C
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
    }   
    if (size < 0) //0x00004950
        return size;      

    /* skip SCE header if necessary */
    buf += size; //0x0000495C
    
    if (execInfo->elfType != SCE_EXEC_FILE_TYPE_PRX && execInfo->elfType != SCE_EXEC_FILE_TYPE_ELF) //0x00004974
        return SCE_ERROR_KERNEL_ERROR;

    elfHeader = (Elf32_Ehdr *)buf;
    if ((s32)elfHeader->e_phoff <= 0)  //0x00004980
        return SCE_ERROR_KERNEL_ERROR;
    
    elfProgHeader = (Elf32_Phdr *)(buf + elfHeader->e_phoff); //0x00004984
    if (((s32)elfProgHeader ^ (s32)buf) < 0 || elfProgHeader == NULL) //0x0000498C & 0x00004994
        return SCE_ERROR_KERNEL_ERROR;  
    
    //0x000049A4 - 0x000049D0
    /* 
     * Verify if there are loadable segments. An ELF needs at least one
     * loadable segment in order to be loaded.
     */
    nSegments = elfHeader->e_phnum;
    segmentHeader = elfProgHeader;
    while (nSegments > 0 && segmentHeader->p_type != PT_LOAD) { //0x000049A0 & 0x000049C0
        segmentHeader++;
        nSegments--;
    }
    if (nSegments <= 0) //0x000049D4
        return SCE_ERROR_KERNEL_ERROR;
    
    //0x000049F4 - 0x00004A68
    segments = 0;
    do {
        if (segments >= SCE_KERNEL_MAX_MODULE_SEGMENT) //0x00004A08
            return SCE_ERROR_KERNEL_ERROR;       
        
        addr = (u32)buf + segmentHeader->p_offset;
        if ((s32)(segmentHeader->p_vaddr | segmentHeader->p_offset | segmentHeader->p_filesz 
          | segmentHeader->p_memsz | (addr ^ (u32)buf)) < 0) { //0x00004A38
            Kprintf("Cannot load kernel mode ELF\n"); //0x00004E10
            return SCE_ERROR_KERNEL_ERROR;
        }
        g_segmentStart[segments] = (void *)addr; //0x00004A24 & 0x00004A44
        g_segmentSize[segments] = segmentHeader->p_filesz; //0x00004A18 & 0x00004A4C
        execInfo->segmentAlign[segments] = segmentHeader->p_align; //0x00004A40 & 0x00004A50
        execInfo->segmentAddr[segments] = segmentHeader->p_vaddr; //0x00004A14 & 0x00004A54
        execInfo->segmentSize[segments] = segmentHeader->p_memsz; //0x00004A1C & 0x00004A5C
        segments++;
        segmentHeader++;
    } while (segments < nSegments && segmentHeader->p_type == PT_LOAD); //0x00004A58 & 0x00004A64

    execInfo->numSegments = segments; //0x00004A78
    //0x00004A6C - 0x00004A9C
    /* 
     * Fill every segment spot with no corresponding segment in the 
     * executable file with default values (0).
     */
    for (i = segments; i < SCE_KERNEL_MAX_MODULE_SEGMENT; i++) {
        execInfo->segmentAddr[i] = 0; //0x00004A8C
        execInfo->segmentSize[i] = 0; //0x00004A90
        execInfo->segmentAlign[i] = 0; //0x00004A94
    }
    
    if (execInfo->elfType == SCE_EXEC_FILE_TYPE_ELF) { //0x00004AB0
        backUpSegments = 0; //0x00004DD4
        if (!execInfo->isCompressed) { //0x00004DC4
            /* Ensure 256-Byte alignment of the ELF block. */         
            addr = execInfo->segmentAddr[segments - 1] + execInfo->segmentSize[segments - 1]; //0x00004DC8
            size = UPALIGN256(addr) - (execInfo->segmentAddr[0] & 0xFFFFFF00); //0x00004DD8 & 0x00004DE0 & 0x00004DEC
            execInfo->memBlockId = sceKernelAllocPartitionMemory(execInfo->partitionId, ELF_MEMORY_BLOCK_NAME, 
                                                                 SCE_KERNEL_SMEM_Addr, size, 
                                                                 execInfo->segmentAddr[0] & 0xFFFFFF00); //0x00004DF4
            if (execInfo->memBlockId < 0) //0x00004E04
                return execInfo->memBlockId;
        } 
    } else {
        backUpSegments = segments - 1; //0x00004BF4
        relocHeader = NULL;
        relocData = NULL;
        relocType = (u32)-1; //0x00004AC8

        if (nSegments != segments) { //0x00004AC4
            /* The relocation data follows the loadable segments. */
            relocHeader = &elfProgHeader[segments]; //0x00004AD0
            relocType = relocHeader->p_type; //0x00004AD4
            if (relocType == PT_PRX_RELOC || relocType == PT_PRX_RELOC2) { //0x00004AE8  
                relocData = buf + relocHeader->p_offset; //0x00004AF8
                if ((s32)(relocHeader->p_offset | ((u32)relocData ^ (u32)buf)) < 0) //0x00004B04
                    return SCE_ERROR_KERNEL_ERROR;
            }
        }
        //0x00004B10 - 0x00004B48
        for (i = 0; i < segments; i++) {
             execInfo->segmentAddr[i] += (u32)execInfo->topAddr; //0x00004B30          
             if ((s32)(execInfo->segmentAddr[i] ^ (u32)execInfo->topAddr) < 0) //0x00004B3C
                 return SCE_ERROR_KERNEL_ERROR;
        }
        if ((s32)execInfo->entryAddr != SCE_KERNEL_VALUE_UNITIALIZED) //0x00004B54
            execInfo->entryAddr += (u32)execInfo->topAddr; //0x00004B5C
        
        if (execInfo->exportsInfo != (void *)SCE_KERNEL_VALUE_UNITIALIZED) //0x00004B64
            execInfo->exportsInfo += (u32)execInfo->topAddr; //0x00004B6C
        
        if (execInfo->importsInfo != (void *)SCE_KERNEL_VALUE_UNITIALIZED) //0x00004B74
            execInfo->importsInfo += (u32)execInfo->topAddr; //0x00004B7C
        
        if (relocType == PT_PRX_RELOC) { //0x00004B88
            status = sceKernelApplyPspRelSection(execInfo->segmentAddr, segments, relocData, 
                                                 relocHeader->p_filesz / sizeof(Elf32_Rel)); //0x00004D94
            if (status < SCE_ERROR_OK) //0x00004D78                           
                return status;
        } else if (relocType == PT_PRX_RELOC2) { //0x00004B94
            status = sceKernelApplyPspRelSegment2(execInfo->segmentAddr, segments, relocData, 
                                                  relocHeader->p_filesz); //0x00004D70
            if (status < SCE_ERROR_OK) //0x00004D78                             
                return status;
        } else {
            /* Without a relocation segment the relocation sections of the allocated sections are used. */
            if ((s32)elfHeader->e_shoff <= 0) //0x00004BA4
                return SCE_ERROR_KERNEL_ERROR;

            elfSectionHdr = (Elf32_Shdr *)(buf + elfHeader->e_shoff); //0x00004BC0
            for (i = 1; i < elfHeader->e_shnum; i++) { //0x00004BB0 - 0x00004BE8
                 relocSection = &elfSectionHdr[i];
                 if (relocSection->sh_type != PT_PRX_RELOC //0x00004BD4
                   || !(elfSectionHdr[relocSection->sh_info].sh_flags & SHF_ALLOC)) //0x00004D04
                     continue;

                 if ((s32)relocSection->sh_offset <= 0 || relocSection->sh_entsize == 0) //0x00004D20
                     return SCE_ERROR_KERNEL_ERROR; //0x00004D60

                 status = sceKernelApplyPspRelSection(execInfo->segmentAddr, segments, 
                                                      (Elf32_Rel *)(buf + relocSection->sh_offset), 
                                                      relocSection->sh_size / relocSection->sh_entsize); //0x00004D38
                 if (status < SCE_ERROR_OK) //0x00004D40                     
                     return status;
            }
        }
    }
    //0x00004C0C - 0x00004C74
    for (i = 0; i < segments; i++) {
         sceKernelMemmove((void *)execInfo->segmentAddr[i], g_segmentStart[i], g_segmentSize[i]); //0x00004C3C
         /* Clear the .bss section, for a PRX only that of the last segment. */
         if (i >= backUpSegments && g_segmentSize[i] < execInfo->segmentSize[i]) //0x00004C4C & 0x00004C64
             sceKernelMemset((void *)execInfo->segmentAddr[i] + g_segmentSize[i], 0, 
                             execInfo->segmentSize[i] - g_segmentSize[i]); //0x00004CD4
    }
    execInfo->moduleInfo = (SceModuleInfo *)(execInfo->segmentAddr[0] - ((u32)g_segmentStart[0] - (u32)buf) + 
                             execInfo->moduleInfoOffset); //0x00004C94
    return SCE_ERROR_OK;
}

//Subroutine sub_00004E70 - Address 0x00004E70
static s32 sceKernelApplyPspRelSegment2(u32 *segmentAddr, u32 nSegments, u8 *relocData, u32 relocSize) 
{
    /*
     * The data starts with the sizes of the parts of a command and two tables: the first one describes the 
     * commands, the second one contains the relocation types.  The commands follow, they are 16-bit words 
     * optionally followed by an offset and an addend:
     *    bits 0..part1s                  - index into the first table
     *    the next nBits bits             - segment index
     *    the next part2s bits            - index into the second table
     *    the remaining bits              - signed difference to the last offset
     */
    u8 *block1;
    u8 *block2;
    u8 *pos;
    u8 *end;
    u32 type_table_size_1;
    u32 type_table_size_2;
    u32 part1s;
    u32 part2s;
    u32 nBits;
    u32 cmd;
    u32 part1;
    u32 index;
    u32 type;
    u32 lastType;
    u32 offsetBase;
    u32 addrBase;
    u32 offset;
    u32 addend;
    u32 data;
    u32 pc;
    u32 value;
    UnalignedWord *addr;

    if (*(u16 *)relocData != 0) //0x00004EC8
        return SCE_ERROR_KERNEL_ERROR;

    offset = 0; //0x00004EAC
    addend = 0; //0x00004EB4
    offsetBase = nSegments; //0x00004E88
    nBits = (nSegments < 3) ? 1 : 2; //0x00004E90 & 0x00004E9C  
    end = relocData + relocSize; //0x00004EA8

    part1s = relocData[2]; //0x00004ED8
    part2s = relocData[3]; //0x00004EE4
    block1 = &relocData[4]; //0x00004ED4
    type_table_size_1 = block1[0]; //0x00004ED0
    block2 = block1 + type_table_size_1; //0x00004EDC
    type_table_size_2 = block2[0]; //0x00004EE0
    lastType = type_table_size_2; //0x00004EF4

    //0x00004EF8 - 0x00005078
    for (pos = block2 + type_table_size_2; pos < end; ) { //0x00004EE8
        cmd = *(u16 *)pos; //0x00004EF8
        pos += 2; //0x00004F14

        index = cmd & ((1 << part1s) - 1); //0x00004F08
        if (index >= type_table_size_1) //0x00004F18
            return SCE_ERROR_KERNEL_ERROR;

        part1 = block1[index]; //0x00004F24
        if (!(part1 & 0x1)) { //0x00004F2C
            /* Set the segment containing the next references and the offset inside of it. */
            offsetBase = (cmd >> part1s) & ((1 << nBits) - 1); //0x0000523C
            if (offsetBase >= nSegments) //0x00005248
                return SCE_ERROR_KERNEL_ERROR;

            if ((part1 & 0x6) == 0) { //0x00005258
                offset = cmd >> (nBits + part1s); //0x0000525C
            } else if ((part1 & 0x6) == 4) { //0x00005264
                offset = ((UnalignedWord *)pos)->value; //0x00005270
                pos += 4; //0x0000526C
            } else
                return SCE_ERROR_KERNEL_ERROR;

            continue;
        }

        index = (cmd >> (nBits + part1s)) & ((1 << part2s) - 1); //0x00004F48
        if (index >= type_table_size_2) //0x00004F54
            return SCE_ERROR_KERNEL_ERROR;

        addrBase = (cmd >> part1s) & ((1 << nBits) - 1); //0x00004F70
        if (offsetBase >= nSegments || addrBase >= nSegments) //0x00004F74 & 0x00004F84
            return SCE_ERROR_KERNEL_ERROR;

        type = block2[index]; //0x00004F9C

        switch (part1 & 0x6) {
        case 0: //0x00004FB0 - 0x00004FC0
            offset += (s16)cmd >> (part2s + nBits + part1s);
            break;
        case 2: //0x0000520C - 0x00005230
            offset += (((s32)(cmd << 16) >> (part2s + nBits + part1s)) & 0xFFFF0000) | *(u16 *)pos;
            pos += 2;
            break;
        case 4: //0x000051F8 - 0x00005200
            offset = ((UnalignedWord *)pos)->value;
            pos += 4;
            break;
        default:
            return SCE_ERROR_KERNEL_ERROR;
        }

        if (offset >= g_segmentSize[offsetBase]) //0x00004FE0
            return SCE_ERROR_KERNEL_ERROR;

        switch (part1 & 0x38) {
        case 0x0: //0x00005008
            addend = 0;
            break;
        case 0x8: //0x000051E0
            /* Use the lower half of the last HI16 relocation again. */
            if (lastType != PRX_RELOC2_HI16)
                addend = 0;
            break;
        case 0x10: //0x000051C0
            addend = *(u16 *)pos;
            pos += 2;
            break;
        default:
            return SCE_ERROR_KERNEL_ERROR;
        }

        addr = g_segmentStart[offsetBase] + offset; //0x00005030
        data = segmentAddr[addrBase]; //0x0000502C
        pc = segmentAddr[offsetBase] + offset;
        value = addr->value;

        switch (type) { //0x00005050
        case PRX_RELOC2_NONE: //0x0000506C
            break;
        case PRX_RELOC2_LO16: case PRX_RELOC2_LO16_2: //0x00005128
            addr->value = (value & 0xFFFF0000) | ((data + (s16)value) & 0xFFFF);
            break;
        case PRX_RELOC2_32: //0x00005058
            addr->value = value + data;
            break;
        case PRX_RELOC2_26: //0x000050B0
            addr->value = (value & 0xFC000000) | RELOCATE_JUMP(value, pc, data);
            break;
        case PRX_RELOC2_HI16: //0x000050EC
            addr->value = (value & 0xFFFF0000) | HI16((value << 16) + (s16)addend + data);
            break;
        case PRX_RELOC2_J: //0x00005144
            addr->value = 0x08000000 | RELOCATE_JUMP(value, pc, data);
            break;
        case PRX_RELOC2_JAL: //0x00005178
            addr->value = 0x0C000000 | RELOCATE_JUMP(value, pc, data);
            break;
        default: //0x00005034
            return SCE_ERROR_KERNEL_ERROR;
        }
        lastType = type; //0x0000506C
    }
    return SCE_ERROR_OK;   
}

//Subroutine sub_00005280 - Address 0x00005280
static s32 sceKernelApplyPspRelSection(u32 *segmentAddr, u32 nSegments, Elf32_Rel *relocInfo, u32 fileSize)
{
    s32 i, j, count;
    u32 type;
    u32 ofsSegIndex, ofsSegIndex2, addrSegIndex;
    u32 data;
    u32 value;
    UnalignedWord *addr;
    Elf32_Rel *rel;
    
    //0x000052BC - 0x00005384
    for (i = 0; i < (s32)fileSize; i += count) {
         rel = &relocInfo[i];
         type = ELF32_R_TYPE(rel->r_info); //0x000052E4
         ofsSegIndex = ELF32_R_OFS_BASE(rel->r_info); //0x000052CC
         addrSegIndex = ELF32_R_ADDR_BASE(rel->r_info); //0x000052C8
         count = 1; //0x000052C4
                 
         if (addrSegIndex >= nSegments || ofsSegIndex >= nSegments) //0x000052E8
             return SCE_ERROR_KERNEL_ERROR; 
         
         if (rel->r_offset >= g_segmentSize[ofsSegIndex])  //0x00005308
             return SCE_ERROR_KERNEL_ERROR;       
         
         data = segmentAddr[addrSegIndex]; //0x00005330
         addr = g_segmentStart[ofsSegIndex] + rel->r_offset; //0x00005328
         
         switch (type) { //0x00005348
         case R_MIPS_NONE: //0x00005374
             break;
         case R_MIPS_16: case R_MIPS_LO16: //0x00005350 & 0x0000559C
             value = addr->value;
             addr->value = (value & 0xFFFF0000) | ((data + (s16)value) & 0xFFFF);
             break;
         case R_MIPS_32: //0x000053B8
             addr->value += data; //0x000053C4
             break;
         case R_MIPS_26: //0x000053C8
             value = addr->value;
             addr->value = (value & 0xFC000000) 
                 | RELOCATE_JUMP(value, segmentAddr[ofsSegIndex] + rel->r_offset, data); //0x000053F0 - 0x000053FC
             break;  
         case R_MIPS_HI16: //0x00005400
             value = addr->value << 16; //0x00005414

             /* Count the HI16 relocations sharing the LO16 relocation which follows them. */
             //0x00005538 - 0x00005580
             while (i + count < (s32)fileSize && ELF32_R_TYPE(rel[count].r_info) == R_MIPS_HI16) {
                 if (rel[count].r_offset >= g_segmentSize[ofsSegIndex] 
                   || ELF32_R_OFS_BASE(rel[count].r_info) >= nSegments) //0x00005558
                     return SCE_ERROR_KERNEL_ERROR;

                 count++;
             }
             /* All offsets are compared with the size of the segment of the first reference. */
             ofsSegIndex2 = ELF32_R_OFS_BASE(rel[count].r_info); //0x00005438
             if (rel[count].r_offset >= g_segmentSize[ofsSegIndex] || ofsSegIndex2 >= nSegments) //0x0000545C
                 return SCE_ERROR_KERNEL_ERROR;
             
             addr = g_segmentStart[ofsSegIndex2] + rel[count].r_offset; //0x00005478
             value = HI16(value + (s16)addr->value + data); //0x00005488 - 0x0000549C
             
             //0x000054AC - 0x0000550C
             for (j = 0; j < count; j++) {
                  ofsSegIndex2 = ELF32_R_OFS_BASE(rel[j].r_info); //0x000054B0
                  if (rel[j].r_offset >= g_segmentSize[ofsSegIndex] || ofsSegIndex2 >= nSegments) //0x000054D0
                      return SCE_ERROR_KERNEL_ERROR; 
                  
                  addr = g_segmentStart[ofsSegIndex2] + rel[j].r_offset; //0x000054E4
                  addr->value = (addr->value & 0xFFFF0000) | value; //0x000054F8
             }
             break;    
         case R_MIPS_LITERAL: //0x000055F0
             Kprintf("********************\n"); //0x000055F4
             Kprintf("PSP cannot load this image\n"); //0x00005600
             Kprintf("unacceptable relocation type: 0x%x\n", type); //0x00005610
             break;
         default: //0x000055BC
             Kprintf("********************\n"); //0x000055C4
             Kprintf("PSP cannot load this image\n"); //0x000055D0
             Kprintf("unacceptable relocation type: 0x%x\n", type); //0x000055E0
             return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
         }
    }
    return SCE_ERROR_OK;
}

//sub_000056B8
/* Subroutine PspUncompress - Address 0x000056B8 */
static s32 PspUncompress(u8 *modBuf, SceLoadCoreExecFileInfo *execInfo, 
                         u32 *newSize) 
{   
    PspHeader *header = (PspHeader *)modBuf;
    u8 allowElf;
    u8 isPermitted;
    u8 decryptMode;
    u16 modAttr;
    s32 status;
    SceSize decSize;
    u32 subType;
    u8 *tag;
    u32 i;
    
    /* We have to save this because the ~PSP header will be overwritten by 
       the plain ELF data when the module is successfully decrypted. */
    decryptMode = header->decryptMode;
    modAttr = header->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS;

    /* Most API types cannot load ELF files. */
    allowElf = SCE_FALSE;

    /* Permit decryption modes dependent on the module/API type. */
    isPermitted = SCE_FALSE;
    switch (execInfo->apiType) {
    case 0x0: case 0x2: case 0x20: case 0x21: case 0x51: case 0x52:
        isPermitted = (modAttr == SCE_MODULE_VSH && decryptMode == DECRYPT_MODE_VSH_MODULE) //0x00005D2C
            || (modAttr == SCE_MODULE_KERNEL && IS_KERNEL_DECRYPT_MODE(decryptMode)) //0x00005D08
            || (modAttr == SCE_MODULE_USER && decryptMode == DECRYPT_MODE_USER_MODULE); //0x0000578C
        break;
    case 0x3:
        isPermitted = modAttr == SCE_MODULE_USER && decryptMode == DECRYPT_MODE_USER_MODULE; //0x00005DA8 & 0x0000578C
        break;
    case 0x10:
        isPermitted = (modAttr == SCE_MODULE_KERNEL && IS_KERNEL_DECRYPT_MODE(decryptMode)) //0x00005D6C
            || (modAttr == SCE_MODULE_USER 
             && (decryptMode == DECRYPT_MODE_NO_EXEC || decryptMode == DECRYPT_MODE_USER_MODULE)); //0x00005D9C
        break;
    case 0x11: case 0x30: case 0x42:
        isPermitted = (modAttr == SCE_MODULE_KERNEL && IS_KERNEL_DECRYPT_MODE(decryptMode)) //0x00005D6C
            || (modAttr == SCE_MODULE_USER && decryptMode == DECRYPT_MODE_USER_MODULE); //0x00005D60 & 0x00005790
        break;
    case 0x13:
        isPermitted = modAttr == SCE_MODULE_USER && (decryptMode == DECRYPT_MODE_MS_GAME_PATCH //0x00005E30
            || (decryptMode == DECRYPT_MODE_MS_GAME_PATCH_DEVTOOL && sceKernelIsToolMode())); //0x00005E38 & 0x00005E50
        break;
    case 0x14:
        isPermitted = modAttr == SCE_MODULE_USER && decryptMode == DECRYPT_MODE_USER_NPDRM; //0x00005DEC
        break;
    case 0x43:
        isPermitted = modAttr == SCE_MODULE_APP && decryptMode == DECRYPT_MODE_UNKNOWN_22; //0x00005E1C & 0x00005E28
        break;
    case 0x50:
        isPermitted = modAttr == SCE_MODULE_KERNEL && IS_KERNEL_DECRYPT_MODE(decryptMode); //0x00005D6C & 0x00005D1C
        break;
    case 0x70:
        if (!sceKernelIsToolMode()) //0x00005F98
            break;
        if (modAttr == SCE_MODULE_USER) { //0x00005FB4
            isPermitted = decryptMode == DECRYPT_MODE_NO_EXEC || decryptMode == DECRYPT_MODE_USER_MODULE;
            allowElf = SCE_TRUE;
        } else {
            isPermitted = (modAttr == SCE_MODULE_VSH && decryptMode == DECRYPT_MODE_VSH_MODULE) //0x00005D30
                || (modAttr == SCE_MODULE_KERNEL && IS_KERNEL_DECRYPT_MODE(decryptMode)); //0x00005D08 & 0x00005D1C
        }
        break;
    case 0x110: case 0x112: case 0x114:
        isPermitted = modAttr == SCE_MODULE_USER && decryptMode == DECRYPT_MODE_NO_EXEC; //0x00005F7C & 0x00005F88
        allowElf = SCE_TRUE;
        break;
    case 0x111: case 0x113: case 0x115: case 0x120: case 0x123: case 0x125: case 0x170: case 0x171:
        isPermitted = modAttr == SCE_MODULE_USER && decryptMode == DECRYPT_MODE_UMD_GAME_EXEC; //0x00005F48 & 0x00005F64
        allowElf = SCE_TRUE;
        break;
    case 0x116: case 0x118:
        isPermitted = modAttr == SCE_MODULE_USER && decryptMode == DECRYPT_MODE_USER_NPDRM; //0x00006044 & 0x00005F64
        allowElf = SCE_TRUE;
        break;
    case 0x121: case 0x200: case 0x210: case 0x220: case 0x300:
        isPermitted = modAttr == SCE_MODULE_VSH && decryptMode == DECRYPT_MODE_VSH_MODULE; //0x00006308 & 0x00005790
        break;
    case 0x122:
        isPermitted = sceKernelIsToolMode() && modAttr == SCE_MODULE_USER //0x000060C0 & 0x000060D8
            && (decryptMode == DECRYPT_MODE_NO_EXEC || decryptMode == DECRYPT_MODE_UMD_GAME_EXEC); //0x00005F64
        allowElf = SCE_TRUE;
        break;
    case 0x124: case 0x126: case 0x160: case 0x161:
        isPermitted = modAttr == SCE_MODULE_USER && decryptMode == DECRYPT_MODE_MS_GAME_PBOOT; //0x0000613C & 0x00005F64
        allowElf = SCE_TRUE;
        break;
    case 0x130: case 0x132:
        isPermitted = modAttr == SCE_MODULE_USB_WLAN && decryptMode == DECRYPT_MODE_GAMESHARING_EXEC; //0x00006120
        break;
    case 0x131: case 0x133:
        isPermitted = sceKernelIsToolMode() && modAttr == SCE_MODULE_USB_WLAN //0x0000617C & 0x00006190
            && (decryptMode == DECRYPT_MODE_GAMESHARING_EXEC 
             || decryptMode == DECRYPT_MODE_GAMESHARING_EXEC_DEVTOOL); //0x00005D18
        break;
    case 0x140: case 0x151:
        isPermitted = modAttr == SCE_MODULE_VSH && decryptMode == DECRYPT_MODE_MS_UPDATER; //0x00006244
        break;
    case 0x141: case 0x152:
        if (modAttr != SCE_MODULE_MS || decryptMode != DECRYPT_MODE_DEMO_EXEC)
            break;

        status = CheckTick(modBuf); //0x00006200
        if (status < SCE_ERROR_OK) //0x00006208
            return status; 
        isPermitted = SCE_TRUE;
        break;
    case 0x143: case 0x154:
        if (modAttr != SCE_MODULE_APP || decryptMode != DECRYPT_MODE_APP_MODULE) //0x00006224 & 0x000061F8
            break;

        status = CheckTick(modBuf); //0x00006200
        if (status < SCE_ERROR_OK) //0x00006208
            return status; 
        isPermitted = SCE_TRUE;
        break;
    case 0x144: case 0x155:
        isPermitted = modAttr == SCE_MODULE_MS && decryptMode == DECRYPT_MODE_POPS_EXEC; //0x000061C0
        break;
    case 0x145: case 0x156:
        isPermitted = modAttr == SCE_MODULE_MS && decryptMode == DECRYPT_MODE_UNKNOWN_21; //0x000062A8 & 0x000062B0
        break;
    }
    if (!isPermitted)
        return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

    if (!allowElf && (header->compAttribute & SCE_EXEC_FILE_ELF)) //0x0000579C
        return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

    /* Decrypt the executable file. */
    switch (header->decryptMode) { //0x000057D0
    case DECRYPT_MODE_NO_EXEC: 
        execInfo->isDecrypted = SCE_FALSE; //0x000057D8
        break;
    case DECRYPT_MODE_BOGUS_MODULE: case DECRYPT_MODE_KERNEL_MODULE:
        if ((header->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS) != SCE_MODULE_KERNEL) //0x000058C8
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        
        if (execInfo->isSignChecked) { //0x000058D4
            if (g_prepareGetLengthFunc == NULL) { //0x000058E0
                if (memlmd_6192F715(modBuf, execInfo->execSize) != SCE_ERROR_OK) //0x00005994
                    return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
            } else if (g_prepareGetLengthFunc(modBuf, execInfo->execSize) != 0) //0x000058F0
                return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
            
            if (CheckLatestSubType(modBuf) == 0) //0x00005900
                return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        }
        if (CheckLatestSubType(modBuf) != 0) { //0x00005908
            if (g_setMaskFunc == NULL) { //0x0000591C
                if (memlmd_F26A33C3(0, HWPTR(0xBFC00200)) != SCE_ERROR_OK) //0x0000598C
                    return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
            } else if (g_setMaskFunc(0, HWPTR(0xBFC00200)) != 0) //0x00005938
                    return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        }
        if (g_getLengthFunc == NULL) { //0x00005944
            if (memlmd_EF73E85B(modBuf, execInfo->execSize, newSize) != SCE_ERROR_OK) //0x00005958
                return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;           
        } else if (g_getLengthFunc(modBuf, execInfo->execSize, newSize) != 0) //0x00005958
                return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        
        execInfo->isDecrypted = SCE_TRUE;
        break; //0x000057DC
    case DECRYPT_MODE_VSH_MODULE:
        if ((header->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS) != SCE_MODULE_VSH) //0x000059B0
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        if (execInfo->isSignChecked) { //0x000059BC
            if (memlmd_6192F715(modBuf, execInfo->execSize) != SCE_ERROR_OK) //0x000059CC
                return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
                       
            tag = (u8 *)&header->tag;
            subType = tag[0] << 24 | tag[1] << 16 | tag[2] << 8 | tag[3];
            if (g_compareSubType != NULL) { //0x0005A00
                if (g_compareSubType(subType) == 0) //0x00005A10
                    return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
            } else if (memlmd_2AE425D2(subType) == 0) //0x00005A30 & 0x00005A10
                    return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        }
        if (sceUtilsGetLoadModuleCLength(modBuf, execInfo->execSize, newSize) != SCE_ERROR_OK) //0x00005958
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        execInfo->isDecrypted = SCE_TRUE;
        break; //0x000057DC
    case DECRYPT_MODE_USER_MODULE:
        if ((header->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS) != SCE_MODULE_USER) //0x00005A48
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        if (execInfo->isSignChecked) { //0x00005A54
            if (memlmd_6192F715(modBuf, execInfo->execSize) != SCE_ERROR_OK) //0x00005A64
                return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
                   
            tag = (u8 *)&header->tag;
            subType = tag[0] << 24 | tag[1] << 16 | tag[2] << 8 | tag[3];
            if (g_compareSubType != NULL) { //0x00005A98
                if (g_compareSubType(subType) == 0) //0x00005AA8
                    return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
            } else if (memlmd_2AE425D2(subType) == 0) //0x00005AA8
                    return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        }
        if (sceUtilsGetLoadModuleDLength(modBuf, execInfo->execSize, newSize) != SCE_ERROR_OK) //0x00005958
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        
        execInfo->isDecrypted = SCE_TRUE;
        break; //0x57DC    
    case DECRYPT_MODE_UMD_GAME_EXEC:
        if ((header->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS) != SCE_MODULE_USER) //0x00005AE0
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;        
                
        if (sceUtilsGetLoadModuleILength(modBuf, execInfo->execSize, newSize) != SCE_ERROR_OK) //0x00005958
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        execInfo->isDecrypted = SCE_TRUE;
        break; //0x000057DC
    case DECRYPT_MODE_GAMESHARING_EXEC:
        if ((header->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS) != SCE_MODULE_USB_WLAN) //0x00005B0C
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        
        if (sceUtilsGetLoadModuleJLength(modBuf, execInfo->execSize, newSize) != SCE_ERROR_OK) //0x00005958
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        execInfo->isDecrypted = SCE_TRUE;
        break; //0x000057DC
    case DECRYPT_MODE_GAMESHARING_EXEC_DEVTOOL:
        if (!sceKernelIsToolMode()) //0x00005B34
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
                
        if ((header->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS) != SCE_MODULE_USB_WLAN) //0x00005B48
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
                
        if (sceUtilsGetLoadModuleKLength(modBuf, execInfo->execSize, newSize) != SCE_ERROR_OK) //0x00005958
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        
        execInfo->isDecrypted = SCE_TRUE;
        break; //0x000057DC
    case DECRYPT_MODE_MS_UPDATER:
        if ((header->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS) != SCE_MODULE_VSH) //0x00005B74
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        if (sceUtilsGetLoadModuleLLength(modBuf, execInfo->execSize, newSize) != SCE_ERROR_OK) //0x00005958
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        
        execInfo->isDecrypted = SCE_TRUE;
        break; //0x000057DC           
    case DECRYPT_MODE_DEMO_EXEC:
        if ((header->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS) != SCE_MODULE_MS) //0x00005BA0
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        if (sceUtilsGetLoadModuleMLength(modBuf, execInfo->execSize, newSize) != SCE_ERROR_OK) //0x00005958
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        execInfo->isDecrypted = SCE_TRUE;
        break; //0x000057DC
    case DECRYPT_MODE_APP_MODULE:
        if ((header->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS) != SCE_MODULE_APP) //0x00005BCC
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        if (sceUtilsGetLoadModuleNLength(modBuf, execInfo->execSize, newSize) != SCE_ERROR_OK) //0x00005958
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        execInfo->isDecrypted = SCE_TRUE;
        break; //0x000057DC
    case DECRYPT_MODE_MS_GAME_PATCH:
        if (sceUtilsGetLoadModuleRLength(modBuf, execInfo->execSize, newSize, execInfo->secureInstallId) != SCE_ERROR_OK) //0x00005958
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        execInfo->isDecrypted = SCE_TRUE;
        break; //0x000057DC
    case DECRYPT_MODE_MS_GAME_PATCH_DEVTOOL:
        if (sceUtilsGetLoadModuleSLength(modBuf, execInfo->execSize, newSize, execInfo->secureInstallId) != SCE_ERROR_OK) //0x00005958
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        
        execInfo->isDecrypted = SCE_TRUE;
        break; //0x000057DC
    case DECRYPT_MODE_POPS_EXEC:
        if ((header->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS) != SCE_MODULE_MS) //0x00005C30
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
                
        if (sceUtilsGetLoadModuleTLength(modBuf, execInfo->execSize, newSize, execInfo->secureInstallId) != SCE_ERROR_OK) //0x00005958
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        execInfo->isDecrypted = SCE_TRUE;
        break; //0x000057DC
    case DECRYPT_MODE_UNKNOWN_21:             
        if ((header->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS) != SCE_MODULE_MS) //0x00005C60
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
                
        if (sceUtilsGetLoadModuleULength(modBuf, execInfo->execSize, newSize, execInfo->secureInstallId) != SCE_ERROR_OK) //0x00005958
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        execInfo->isDecrypted = SCE_TRUE;
        break; //0x000057DC
    case DECRYPT_MODE_UNKNOWN_22:
        if ((header->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS) != SCE_MODULE_APP) //0x00005C90
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
                
        if (sceUtilsGetLoadModuleVLength(modBuf, execInfo->execSize, newSize) != SCE_ERROR_OK) //0x00005958
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        execInfo->isDecrypted = SCE_TRUE;
        break; //0x000057DC
    case DECRYPT_MODE_USER_NPDRM:
        if ((header->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS) != SCE_MODULE_USER) //0x00005CB8
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        if (sceUtilsGetLoadModuleWLength(modBuf, execInfo->execSize, newSize, execInfo->secureInstallId) != SCE_ERROR_OK) //0x00005958
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        execInfo->isDecrypted = SCE_TRUE;
        break; //0x000057DC
    case DECRYPT_MODE_MS_GAME_PBOOT:
        if ((header->modAttribute & SCE_MODULE_PRIVILEGE_LEVELS) != SCE_MODULE_USER) //0x00005CE4
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
                
        if (sceUtilsGetLoadModuleYLength(modBuf, execInfo->execSize, newSize, execInfo->secureInstallId) != SCE_ERROR_OK) //0x00005958
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        execInfo->isDecrypted = SCE_TRUE;
        break; //0x000057DC
    default:
        return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;            
    }

    if ((execInfo->execAttribute & SCE_EXEC_FILE_COMPRESSED) == 0) { //0x000057E4
        if (decryptMode != DECRYPT_MODE_NO_EXEC) //0x000058AC
            return SCE_ERROR_OK; //0x5884
        else
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE; //0x000058B4
    }
    if (execInfo->topAddr == NULL) { //0x000057F0
        return SCE_ERROR_OK; 
    }
    if (execInfo->topAddr == (void *)SCE_KERNEL_VALUE_UNITIALIZED) {//0x00005800
        return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
    }
    
    if (decryptMode == DECRYPT_MODE_NO_EXEC) { // 0x00005810
        modBuf += 0x80;
    }
    /* Check decompression method of the executable. */
    if ((execInfo->execAttribute & 0xF00) == 0) { //0x0000580C
        /* GZIP compressed. */
        decSize = sceKernelGzipDecompress(execInfo->topAddr, execInfo->decSize, modBuf, NULL); //0x00005894
    } 
    else {
        /* KL4E compressed. */
        if ((execInfo->execAttribute & 0xF00) != SCE_EXEC_FILE_KL4E_COMPRESSED) //0x00005820
            return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
        
        /* Verify the signature of the header, must be "KL4E". */
        const char *ident = KL4E_COMPRESSION_SIGNATURE; //0x0000581C
        for (i = 0; i < 4; i++) //0x0000582C - 0x00005850
            if (modBuf[i] != ident[i])
                return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;

        decSize = sceKernelLzrc4Decode(execInfo->topAddr, execInfo->decSize, modBuf + 4, NULL); //0x00005860
    }

    if ((int)decSize < SCE_ERROR_OK) { //0x00005868
        return decSize; //0x00005884
    } else if (decSize != execInfo->decSize) { //0x0005874
        return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE; //0x587c
    }

    execInfo->isDecompressed = SCE_TRUE; //0x00005890
    return 0; //0x00005884
}

//sub_00006324
/*
 * Get the lowest start address of the file's segments (it will be used 
 * to set the entry address for the executable).  Also compute the largest
 * segment size and the maximal segment align info.
 */
/* Subroutine readElfSegmentInfo - Address 0x00006324 */
static void readElfSegmentInfo(PspHeader *header, SceLoadCoreExecFileInfo *execInfo)
{
    s32 i;
    u32 maxSegEnd = 0;
    
    execInfo->topAddr = (void *)header->segAddress[0]; //0x00006334
    execInfo->modCodeSize = 0; //0x00006328
    execInfo->maxSegAlign = 0; //0x00006338
    
    for (i = 0; i < header->nSegments; i++) { //0x00006358 - 0x000063A8
         if (header->segAddress[i] < (u32)execInfo->topAddr) //0x00006358
             execInfo->topAddr = (void *)header->segAddress[i];

         if (maxSegEnd < header->segAddress[i] + header->segSize[i]) //0x00006380
             maxSegEnd = header->segAddress[i] + header->segSize[i];

         if (execInfo->maxSegAlign < (u32)header->segAlign[i]) //0x00006384
             execInfo->maxSegAlign = header->segAlign[i];
    }
    execInfo->modCodeSize = maxSegEnd - (u32)execInfo->topAddr;
}

//sub_000063C0
/*
 * Verify loadable program segments and update the object file's 
 * section data.  A plain ELF file on the PSP does not contain any 
 * special sections (other than PRX), so a loadable segment contains 
 * either a .text section or a .data section.
 * 
 * Returns 0 on success.
 */
/* Subroutine CheckElfSection - Address 0x000063C0 */
static s32 CheckElfSection(Elf32_Ehdr *elfHeader, SceLoadCoreExecFileInfo *execInfo)
{
    Elf32_Phdr *progHeader;
    u32 i;
    
    //0x000063C4 - 0x000063D8
    if ((s32)elfHeader->e_phoff <= 0 || (s32)(((u32)elfHeader + elfHeader->e_phoff) ^ (u32)elfHeader) < 0 || 
      (u32)elfHeader + elfHeader->e_phoff == 0)
        return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
    
    progHeader = (Elf32_Phdr *)((u8 *)elfHeader + elfHeader->e_phoff);
    for (i = 0; i < elfHeader->e_phnum; i++) {
         if (progHeader[i].p_type != PT_LOAD) //0x000063F4
             continue;
            
         /* 
          * If the segment is executable, it contains the .text section.  Otherwise,
          * it contains the .data section. 
          */
         if (progHeader[i].p_flags & PF_X) //0x00006414              
             execInfo->textSize += progHeader[i].p_filesz; //0x00006418-0x00006428
         else
             execInfo->dataSize += progHeader[i].p_filesz; //0x0000644C - 0x00006458      
         
         /* Add the "extra" segment bytes to the .bss section. */
         if (progHeader[i].p_filesz < progHeader[i].p_memsz)
             execInfo->bssSize += progHeader[i].p_memsz - progHeader[i].p_filesz;
    } 
    return SCE_ERROR_OK;
}


//Subroutine sub_00006468 - Address 0x00006468
/*
 * Check the sections of a PRX module and add their sizes to the 
 * module segments which are TEXT, DATA and BSS.  Each of these 
 * three segments can be made up with multiple sections.
 * 
 * Returns 0 on success.
 */
static s32 CheckElfSectionPRX(Elf32_Ehdr *elfHeader, SceLoadCoreExecFileInfo *execInfo) 
{
    Elf32_Shdr *sectionHeader = NULL;
    Elf32_Shdr *sectionHeader2 = NULL;
    u32 i;
    u32 offset;   
    u32 sectHeaderEntries;
    
    if ((s32)elfHeader->e_shoff <= 0) //0x00006494
        return CheckElfSection(elfHeader, execInfo); //0x000066D4
    
    if (elfHeader->e_shnum == 0 || elfHeader->e_shstrndx >= elfHeader->e_shnum)
        return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
    
    sectionHeader = (Elf32_Shdr *)((u8 *)elfHeader + elfHeader->e_shoff); //0x00006498
    sectionHeader2 = sectionHeader + elfHeader->e_shstrndx;
    
    if ((s32)sectionHeader2->sh_offset <= 0) //0x000064D8
        return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
    
    offset = (sceKernelDipsw(10) != 0) ? 0x08000000 : 0x02000000; //0x000064EC
        
    sectHeaderEntries = elfHeader->e_shnum; //0x00006508
    //0x0000650C - 0x00006570
    for (i = 0; i < sectHeaderEntries; sectionHeader++, i++) {       
         if (sectionHeader2->sh_size < sectionHeader->sh_name) { //0x00006518
             Kprintf("%4d/%4d: max 0x%08x < sh_name 0x%08x\n", i, sectHeaderEntries, sectionHeader2->sh_size, sectionHeader->sh_name); //0x000066C4
             return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
         }   
         if (sectionHeader->sh_offset >= offset || sectionHeader->sh_size >= offset || 
          (sectionHeader->sh_offset + sectionHeader->sh_size) >= offset) { //0x00006534 & 0x00006540
             Kprintf("Invalid shdr\n"); //0x00006600
             Kprintf("ehdr->e_shoff     0x%08x\n", elfHeader->e_shoff); //0x00006610
             Kprintf("%4d/%4d: sh_name      0x%08x\n", i, sectHeaderEntries, sectionHeader->sh_name); //0x00006628
             Kprintf("%4d: sh_type      0x%08x\n", i, sectionHeader->sh_type); //0x0000663C
             Kprintf("%4d: sh_flags     0x%08x\n", i, sectionHeader->sh_flags); //0x00006654
             Kprintf("%4d: sh_offset    0x%08x\n", i, sectionHeader->sh_offset); //0x00006664
             Kprintf("%4d: sh_size      0x%08x\n", i, sectionHeader->sh_size); //0x00006678
             Kprintf("%4d: sh_addralign 0x%08x\n", i, sectionHeader->sh_addralign); //0x0000668C
             Kprintf("%4d: sh_entsize   0x%08x\n", i, sectionHeader->sh_entsize); //0x0000668C
        
             return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
         }
         
         /*
          * Add section sizes to the three module segments: 
          *    TEXT segment: Any section containing program data, occupying memory
          *                  and, optional, containing executable code.
          *    DATA segment: Any section containing program data, occupying memory
          *                  and containing writable data. 
          *    BSS segment:  Any section occupying no space in the file, occupying 
          *                  memory and containing writable data. 
          */
         if (sectionHeader->sh_type == SHT_PROGBITS) { //0x0000654C
             if ((sectionHeader->sh_flags == (SHF_EXECINSTR | SHF_ALLOC)) || (sectionHeader->sh_flags == SHF_ALLOC)) //0x000065C4 & 0x000065CC
                 execInfo->textSize += sectionHeader->sh_size; //0x000065F8
             else if (sectionHeader->sh_flags == (SHF_WRITE | SHF_ALLOC)) //0x000065D4
                 execInfo->dataSize += sectionHeader->sh_size; //0x000065E8
         } 
         else if ((sectionHeader->sh_type == SHT_NOBITS) && (sectionHeader->sh_flags == (SHF_WRITE | SHF_ALLOC))) { //0x0000655C
             execInfo->bssSize += sectionHeader->sh_size; //0x000065BC
         }
    }
    return SCE_ERROR_OK;  
}

//sub_000066E4
/*
 * Count the loadable segments of an object file.  A segment can 
 * contain several sections (such as .text, .data, .rodata, .bss).  
 * The object file cannot have more than SCE_KERNEL_MAX_MODULE_SEGMENT 
 * loadable segments.
 */
/* Subroutine CheckElfImage - Address 0x000066E4 */
static s32 CheckElfImage(Elf32_Ehdr *elfHeader1 __attribute((unused)), Elf32_Ehdr *elfHeader2, Elf32_Phdr *progHeader) 
{ 
    u32 i;
    u32 offset;
    u32 segCount;
    
    offset = (sceKernelDipsw(10) == 0) ? 0x02000000 : 0x08000000; //0x000066FC 
    segCount = 0;           
    
    //0x00006718
    for (i = 0; i < elfHeader2->e_phnum; i++, progHeader++) {
         if (progHeader->p_type == PT_LOAD) { //0x00006738              
             if (offset < progHeader->p_offset || offset < progHeader->p_filesz || 
               offset < (progHeader->p_offset + progHeader->p_filesz)) //0x00006780
                 return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
             
             segCount++;    
        }
    }
    if (segCount >= SCE_KERNEL_MAX_MODULE_SEGMENT)
        return SCE_ERROR_KERNEL_UNSUPPORTED_PRX_TYPE;
    
    return SCE_ERROR_OK;
}

//Subroutine sub_000067B8 - Address 0x000067B8
static s32 CheckTick(u8 *modBuf)
{
    s32 status;
    u64 currentTick;
    u64 expireTick;
    
    status = sceUtilsGetModuleExpireTick(modBuf, 0x160, &expireTick); //0x000067C4
    //getModuleParam error
    if (status < SCE_ERROR_OK) //0x000067E0
        return (status == (s32)SCE_ERROR_NOT_SUPPORTED) ? SCE_ERROR_OK : status; //0x000067D4
    
    status = sceKernelRtcGetTick(&currentTick); //0x000067E8
    if (status < SCE_ERROR_OK)
        return status;
    
    if (expireTick < currentTick) //0x00006808 - 0x00006810
        return 0x8001003E;

    return SCE_ERROR_OK;
}
