/* Copyright (C) 2026 The uOFW team
   See the file COPYING for copying permission.
*/

#include <hpremote_kernel.h>

#define HPRM_CALLBACK_COUNT      32
#define HPRM_CALLBACK_USER_COUNT 16
#define HPRM_UART_BUF_SIZE       128

/* Syscon response 0x83 to sceSysconCtrlHRPower(); the meaning is unknown, the command is retried. */
#define SCE_SYSCON_ERROR_UNK83 0x80250083

/* The UART4 registers. */
#define HPRM_UART_DR   0xBE500000
#define HPRM_UART_RSR  0xBE500004
#define HPRM_UART_FR   0xBE500018
#define HPRM_UART_IBRD 0xBE500024
#define HPRM_UART_FBRD 0xBE500028
#define HPRM_UART_LCRH 0xBE50002C
#define HPRM_UART_CR   0xBE500030
#define HPRM_UART_IFLS 0xBE500034
#define HPRM_UART_IMSC 0xBE500038
#define HPRM_UART_MIS  0xBE500040
#define HPRM_UART_ICR  0xBE500044
/* index of a register in the UART, for code that keeps its base address in a pointer */
#define HPRM_UART_REG(reg) ((HPRM_UART_##reg - HPRM_UART_DR) / 4)

#define HPRM_UART_FR_RXFE 0x10
#define HPRM_UART_FR_TXFF 0x20

/* Event flag bits. */
#define HPRM_EV_HP_CONNECT    0x00000001
#define HPRM_EV_HP_DISCONNECT 0x00000002
#define HPRM_EV_HR_POWER_ON   0x00000004
#define HPRM_EV_RESUME        0x00000008
#define HPRM_EV_RX_DATA       0x00000010
#define HPRM_EV_TIMER         0x00000020
#define HPRM_EV_HR_POWER_OFF  0x00000040
#define HPRM_EV_UNK100        0x00000100
#define HPRM_EV_STOP          0x40000000
#define HPRM_EV_EXIT          0x80000000

struct SceHprm {
    vs32 txCount; // 0x000
    vs32 txReadPos; // 0x004
    vs32 txWritePos; // 0x008
    vs32 rxCount; // 0x00C
    vs32 rxReadPos; // 0x010
    vs32 rxWritePos; // 0x014
    u8 txBuf[HPRM_UART_BUF_SIZE]; // 0x018
    u8 rxBuf[HPRM_UART_BUF_SIZE]; // 0x098
    SceUID evId; // 0x118
    SceUID thId; // 0x11C
    s32 state; // 0x120: state of the main thread
    s32 suspended; // 0x124
    SceUID callbacks[HPRM_CALLBACK_COUNT]; // 0x128
    u8 cmdSeq; // 0x1A8
    u8 unk1A9; // 0x1A9
    u8 hpConnect; // 0x1AA: debounced plug state
    u8 hrPower; // 0x1AB
    u8 hpConnectRaw; // 0x1AC
    s32 hpHistory; // 0x1B0: shift register of the raw plug state
    s32 unk1B4; // 0x1B4: retry counter
    s32 unk1B8; // 0x1B8: retry counter
    s32 unk1BC; // 0x1BC: always 49
    s32 baryonVersion; // 0x1C0
    u32 unk1C4; // 0x1C4
    s32 timer; // 0x1C8: in VBlanks
    s32 unk1CC; // 0x1CC: countdown
    s32 unk1D0; // 0x1D0: from the 0x80 packet
    s32 unk1D4; // 0x1D4: from the 0x80 packet
    s32 unk1D8; // 0x1D8: from the 0x80 packet
    s32 unk1DC; // 0x1DC: from the 0x82 packet
    s32 unk1E0; // 0x1E0: from the 0x82 packet
    s32 unk1E4; // 0x1E4: from the 0x82 packet
    u32 currentKey; // 0x1E8
    SceHprmLatch latch; // 0x1EC
    s32 latchCount; // 0x1FC
    u32 powerTickKeys; // 0x200
    u8 notify; // 0x204
    s8 headphoneExist; // 0x205: -1 = not known yet
    s8 remoteExist; // 0x206
    s8 microphoneExist; // 0x207
    SceHprmHookFunc hook; // 0x208
    s32 hookGp; // 0x20C
    void *hookArg; // 0x210
};
