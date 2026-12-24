/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

/* Internal structures of sc_sascore.prx (sceSAScore). */

#include <common_imp.h>

/* Imports without a header. */
s32 sceMeCore_driver_635397BB(s32 cmd, ...);
s32 sceMeCore_driver_FA398D71(s32 cmd, ...);
void *sceMeCalloc(s32 num, s32 size);
void sceMeFree(void *ptr);

/* Commands of sceMeCore_driver_635397BB / FA398D71. */
#define SAS_ME_CMD_CORE             0x100
#define SAS_ME_CMD_CORE_WITH_MIX    0x101
#define P3DA_ME_CMD_INIT            0x108
#define P3DA_ME_CMD_CORE            0x109
#define P3DA_ME_CMD_EXIT            0x10A

#define SCE_P3DA_ERROR_ADDRESS      0x80470003

#define SAS_VOICE_COUNT         32

/* Media Engine memory: 32 voice work areas of SAS_ME_VOICE_SIZE bytes, followed by the effect work area. */
#define SAS_ME_MEM_SIZE         0xB634
#define SAS_ME_VOICE_SIZE       0x4C

/* SasVoice.state: voice type in the low nibble, pause bits above. */
#define SAS_VOICE_VAG           1
#define SAS_VOICE_NOISE         2
#define SAS_VOICE_TRIANGULAR    3
#define SAS_VOICE_STEEP         4
#define SAS_VOICE_PCM           5
#define SAS_VOICE_ATRAC3        6
#define SAS_VOICE_PAUSED        0x10
#define SAS_VOICE_PAUSE_REQ     0x20
#define SAS_VOICE_PAUSE_MASK    0x30

/* SasCore.fx.byte[1] */
#define SAS_FX_TYPE_SET         0x01    /* 0x100 in fx.word */
#define SAS_FX_PARAM_SET        0x02    /* 0x200 in fx.word */
#define SAS_FX_VOL_SET          0x08    /* 0x800 in fx.word */

/* Address check used on user buffers: the pointer must be in RAM (0x08/0x48/0x88/0xA8 segments). */
#define SAS_IS_RAM_ADDR(addr)   ((0x220202 >> ((u32)(addr) >> 27)) & 1)

typedef struct {
    u32 addr;           /* 0x00: VAG/PCM data, ATRAC3 context, noise pattern or wave parameter */
    union {
        u32 end;        /* 0x04: VAG end address, noise step */
        struct {
            u16 last;   /* 0x04: PCM sample count - 1 */
            u16 loopPos; /* 0x06: PCM loop position */
        } pcm;
    } u;
    u8 state;           /* 0x08 */
    u8 loop;            /* 0x09 */
    u16 pitch;          /* 0x0A */
    s16 vol[4];         /* 0x0C: left, right, effect left, effect right */
    u32 meAddr;         /* 0x14: this voice's work area in Media Engine memory */
    u32 attackRate;     /* 0x18 */
    u32 decayRate;      /* 0x1C */
    u32 sustainRate;    /* 0x20 */
    u32 releaseRate;    /* 0x24 */
    u32 sustainLevel;   /* 0x28 */
    u8 attackMode;      /* 0x2C */
    u8 decayMode;       /* 0x2D */
    u8 sustainMode;     /* 0x2E */
    u8 releaseMode;     /* 0x2F */
    u8 unk30;           /* 0x30 */
    u8 unk31;           /* 0x31 */
    u8 unk32;           /* 0x32 */
    s8 envState;        /* 0x33: -2..5 */
    u32 envHeight;      /* 0x34 */
} SasVoice; /* size 0x38 */

typedef struct {
    u32 meWork;                 /* 0x000: effect work area in Media Engine memory */
    union {
        u32 word;
        u8 byte[4];             /* effect type, SAS_FX_* flags, delay, feedback */
    } fx;                       /* 0x004 */
    u8 grain;                   /* 0x008: samples per call / 32 */
    u8 outputMode;              /* 0x009 */
    u8 fxSwitch;                /* 0x00A: bit 0 dry, bit 1 wet */
    s8 busy;                    /* 0x00B */
    u16 fxVolL;                 /* 0x00C */
    u16 fxVolR;                 /* 0x00E */
    u32 endFlag;                /* 0x010 */
    SasVoice voice[SAS_VOICE_COUNT];    /* 0x014 */
    SasVoice meVoice[SAS_VOICE_COUNT];  /* 0x714: copy handed to the Media Engine */
    u32 meEndFlag;              /* 0xE14 */
    u8 meFxSwitch;              /* 0xE18 */
    u8 unkE19;                  /* 0xE19 */
    u16 meFxVolL;               /* 0xE1A */
    u16 meFxVolR;               /* 0xE1C */
    u16 unkE1E;                 /* 0xE1E */
} SasCore; /* size 0xE20 */
