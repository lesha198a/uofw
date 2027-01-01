/* Copyright (C) 2011, 2012, 2013, 2014, 2015 The uOFW team
   See the file COPYING for copying permission.
*/

/**
 * rtc.c
 *    Reverse engineered rtc module of the SCE PSP system.
 * Author: Omega2058 / Joel16
 * Version: 6.60
 *
 * The syscon has a clock which counts half seconds. The time at which it was 0 (the base tick) is kept in the scratchpad
 * of the syscon, once for the clock the user can set and once for the secure clock. sceRtcSynchronize() reads them and
 * stores the differences between these clocks and the system time; from then on, the current tick is the system time plus
 * that difference. A tick is a microsecond, counted from 0001-01-01 00:00:00 UTC.
 */

#include <common_imp.h>
#include <interruptman.h>
#include <modulemgr_init.h>
#include <rtc.h>
#include <syscon.h>
#include <sysmem_kdebug.h>
#include <sysmem_kernel.h>
#include <sysmem_suspend_kernel.h>
#include <sysmem_sysclib.h>
#include <sysmem_sysevent.h>
#include <threadman_kernel.h>

SCE_MODULE_INFO("sceRTC_Service", SCE_MODULE_KERNEL | SCE_MODULE_ATTR_CANT_STOP | SCE_MODULE_ATTR_EXCLUSIVE_LOAD
    | SCE_MODULE_ATTR_EXCLUSIVE_START, 1, 11);
SCE_SDK_VERSION(SDK_VERSION);

#define RTC_TICKS_PER_SECOND        1000000
#define RTC_TICKS_PER_MINUTE        60000000
#define RTC_TICKS_PER_HOUR          3600000000ULL
#define RTC_TICKS_PER_DAY           86400000000ULL
#define RTC_TICKS_PER_WEEK          604800000000ULL

/* The syscon clock and alarm count in units of 0.5 s. */
#define RTC_TICKS_PER_CLOCK         500000

#define RTC_TICK_1601_01_01         0x00B36168B6A58000ULL /* start of the Win32 file time */
#define RTC_TICK_1970_01_01         0x00DCBFFEFF2BC000ULL /* start of time_t */
#define RTC_TICK_2038_01_19         0x00E4611EFF2BC000ULL /* first tick which does not fit in a 32-bit time_t */
#define RTC_TICK_DEFAULT            0x00DDDEF8B3A14000ULL /* returned as long as a clock is not set */
#define RTC_TICK_SECURE_MIN         0x00E140B0ED53A000ULL /* the secure clock is never before this */

/* Addresses in the scratchpad of the syscon. */
#define RTC_SCRATCHPAD_CLOCK_ADJUST 0x08
#define RTC_SCRATCHPAD_BASE         0x10
#define RTC_SCRATCHPAD_SECURE_BASE  0x18

/* The base ticks are saved as 40 bits, without the lower 19 bits. */
#define RTC_SCRATCHPAD_TICK_SHIFT   19
#define RTC_SCRATCHPAD_TICK_MASK    0xFFFFFFFFFFULL

#define RTC_ALARM_NONE              0xFFFFFFFF

#define RTC_DOS_TIME_MAX            0xFF9FBF7D /* 2107-12-31 23:59:58 */

/* Values of SceRtc.alarmState. */
#define RTC_ALARM_STATE_IDLE        0
#define RTC_ALARM_STATE_BUSY        1 /* The alarm or the clock is being changed: do not notify the callback. */
#define RTC_ALARM_STATE_PENDING     2 /* The alarm changed in the meantime: notify the callback at the end. */

/* A callback a user can register: created by the user. */
#define RTC_UID_ATTR_USER           0x2

typedef struct {
    s32 unk0; /* 0: arg0 of sceRtcSetConf() */
    s32 unk4; /* 4: arg1 of sceRtcSetConf() */
    s32 unk8; /* 8: arg3 of sceRtcSetConf(). Local time is UTC + unk8 + unk12 minutes. */
    s32 unk12; /* 12: arg2 of sceRtcSetConf() */
    s32 tickValid; /* 16 */
    s32 secureTickValid; /* 20 */
    s32 networkTickValid; /* 24 */
    vs32 alarmState; /* 28 */
    u64 clockTicks; /* 32: the syscon clock at the last synchronization, in ticks */
    u64 syncSystemTime; /* 40: the system time at the last synchronization */
    u64 baseTick; /* 48: the tick at which the syscon clock was 0 */
    u64 secureBaseTick; /* 56 */
    u64 tickOffset; /* 64: current tick - system time */
    u64 secureTickOffset; /* 72 */
    u64 networkTickOffset; /* 80 */
    u64 alarmTick; /* 88: 0 = no alarm */
    u64 suspendAlarmTick; /* 96: the alarm at the time of the suspend */
    u32 clockAdjust; /* 104: sum of the syscon clock values lost by setting the clock */
    SceUID cbId; /* 108 */
} SceRtc; /* size: 112 */

typedef struct {
    s32 tv_sec;
    s32 tv_usec;
} SceRtcTimeval;

typedef struct {
    s32 tz_minuteswest;
    s32 tz_dsttime;
} SceRtcTimezone;

typedef struct {
    u8 offset; /* in g_timeZoneNames */
    u8 len;
    s16 minutes; /* difference to UTC */
} SceRtcTimeZoneName;

s32 sceKernelRegisterRtcFunc(u32 (*clock)(void), u32 (*time)(u32 *), s32 (*gettimeofday)(SceRtcTimeval *, SceRtcTimezone *),
                             s32 (*getTick)(u64 *));

static s32 rtcSysEventHandler(s32 eventId, char *eventName, void *param, s32 *result);
static void rtcAlarmCallback(s32 enable, void *argp);
static const char *rtcParseTimeZone(const char *str, s32 *minutes);
static const char *rtcParseDayName(const char *str, s32 *day);
static const char *rtcParseMonthName(const char *str, s32 *month);
static s32 rtcParseDigits2(const char *str);
static s32 rtcParseDigits4(const char *str);
static const char *rtcParseNumber(const char *str, s32 *num);
static char *rtcFormatDigits2(char *str, s32 num);
static char *rtcFormatDigits4(char *str, s32 num);
static s32 rtcGetTimeOfDay(SceRtcTimeval *tv, SceRtcTimezone *tz);
static s32 rtcRegisterFunctions(void);
static u32 rtcClock(void);
static u32 rtcTime(u32 *time);

/* 0x000043B4: the second row is for leap years */
static const s8 g_daysInMonth[2][12] = {
    { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 },
    { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 }
};

/* 0x000043CC */
static const char g_timeZoneNames[] =
    "GMTESTEDTCSTCDTMSTMDTPSTPDTNZDTNZSTIDLENZTAESSTACSSTCADTSADTAESTEASTGSTLIGTACSTSASTCASTAWSSTJSTKSTWD"
    "TMTAWSTCCTWADTWSTJTWASTITBTEETDSTEETCETDSTFWTISTMESTMETDSTSSTBSTCETDNTFSTMETMEWTMEZNORSETSWTWETDSTWE"
    "TWATNDTADTNFTNSTASTYDTHDTYSTAHSTCATNTIDLW";

/* 0x000044C0 */
static const SceRtcTimeZoneName g_timeZones[70] = {
    {   0, 3,    0 }, /* GMT */
    {   3, 3, -300 }, /* EST */
    {   6, 3, -240 }, /* EDT */
    {   9, 3, -360 }, /* CST */
    {  12, 3, -300 }, /* CDT */
    {  15, 3, -420 }, /* MST */
    {  18, 3, -360 }, /* MDT */
    {  21, 3, -480 }, /* PST */
    {  24, 3, -420 }, /* PDT */
    {  27, 4,  780 }, /* NZDT */
    {  31, 4,  720 }, /* NZST */
    {  35, 4,  720 }, /* IDLE */
    {  39, 3,  720 }, /* NZT */
    {  42, 5,  660 }, /* AESST */
    {  47, 5,  630 }, /* ACSST */
    {  52, 4,  630 }, /* CADT */
    {  56, 4,  630 }, /* SADT */
    {  60, 4,  600 }, /* AEST */
    {  64, 4,  600 }, /* EAST */
    {  68, 3,  600 }, /* GST */
    {  71, 4,  600 }, /* LIGT */
    {  75, 4,  570 }, /* ACST */
    {  79, 4,  570 }, /* SAST */
    {  83, 4,  570 }, /* CAST */
    {  87, 5,  540 }, /* AWSST */
    {  92, 3,  540 }, /* JST */
    {  95, 3,  540 }, /* KST */
    {  98, 3,  540 }, /* WDT */
    { 101, 2,  510 }, /* MT */
    { 103, 4,  480 }, /* AWST */
    { 107, 3,  480 }, /* CCT */
    { 110, 4,  480 }, /* WADT */
    { 114, 3,  480 }, /* WST */
    { 117, 2,  450 }, /* JT */
    { 119, 4,  420 }, /* WAST */
    { 123, 2,  210 }, /* IT */
    { 125, 2,  180 }, /* BT */
    { 127, 6,  180 }, /* EETDST */
    { 133, 3,  120 }, /* EET */
    { 136, 6,  120 }, /* CETDST */
    { 142, 3,  120 }, /* FWT */
    { 145, 3,  120 }, /* IST */
    { 148, 4,  120 }, /* MEST */
    { 152, 6,  120 }, /* METDST */
    { 158, 3,  120 }, /* SST */
    { 161, 3,   60 }, /* BST */
    { 164, 3,   60 }, /* CET */
    { 167, 3,   60 }, /* DNT */
    { 170, 3,   60 }, /* FST */
    { 173, 3,   60 }, /* MET */
    { 176, 4,   60 }, /* MEWT */
    { 180, 3,   60 }, /* MEZ */
    { 183, 3,   60 }, /* NOR */
    { 186, 3,   60 }, /* SET */
    { 189, 3,   60 }, /* SWT */
    { 192, 6,   60 }, /* WETDST */
    { 198, 3,    0 }, /* WET */
    { 201, 3,  -60 }, /* WAT */
    { 204, 3,  -90 }, /* NDT */
    { 207, 3, -180 }, /* ADT */
    { 210, 3, -150 }, /* NFT */
    { 213, 3, -150 }, /* NST */
    { 216, 3, -240 }, /* AST */
    { 219, 3, -480 }, /* YDT */
    { 222, 3, -540 }, /* HDT */
    { 225, 3, -540 }, /* YST */
    { 228, 4, -600 }, /* AHST */
    { 232, 3, -600 }, /* CAT */
    { 235, 2, -660 }, /* NT */
    { 237, 4, -720 }, /* IDLW */
};

/* 0x000045D8 */
static const char g_dayNames[] = "SundayMondayTuesdayWednesdayThursdayFridaySaturday";

/* 0x0000460C */
static const u8 g_dayNameLens[7] = { 6, 6, 7, 9, 8, 6, 8 };

/* 0x00004614 */
static const char g_monthNames[] = "JanuaryFebruaryMarchAprilMayJuneJulyAugustSeptemberOctoberNovemberDecember";

/* 0x00004660 */
static const u8 g_monthNameLens[12] = { 7, 8, 5, 5, 3, 4, 4, 6, 9, 7, 8, 8 };

/* 0x0000466C */
static const char g_shortDayNames[] = "SunMonTueWedThuFriSat";

/* 0x00004684 */
static const char g_shortMonthNames[] = "JanFebMarAprMayJunJulAugSepOctNovDec";

/* 0x000046B0 */
static SceSysEventHandler g_sysEventHandler = {
    .size = sizeof(SceSysEventHandler),
    .name = "SceRtc",
    .typeMask = SCE_SUSPEND_EVENTS | SCE_RESUME_EVENTS,
    .handler = rtcSysEventHandler,
    .gp = 0,
    .busy = 0,
    .next = NULL,
    .reserved = {0, 0, 0, 0, 0, 0, 0, 0, 0}
};

static SceRtc g_rtc; /* 0x000046F0 */

/* Tell the registered callback about the alarm, unless nothing happened while the alarm was being changed. */
static inline void rtcNotifyPendingAlarm(void)
{
    if (g_rtc.alarmState != RTC_ALARM_STATE_BUSY)
        sceKernelNotifyCallback(g_rtc.cbId, sceRtcIsAlarmed());
    g_rtc.alarmState = RTC_ALARM_STATE_IDLE;
}

/* Subroutine rtcSysEventHandler - Address 0x00000000 */
static s32 rtcSysEventHandler(s32 eventId, char *eventName, void *param, s32 *result)
{
    SceSysEventSuspendPayload *suspend = param;
    SceSysEventResumePayload *resume = param;
    SceSysEventSuspendPayloadResumeData *resumeData;

    (void)eventName;
    (void)result;

    switch (eventId) {
    case SCE_SYSTEM_SUSPEND_EVENT_PHASE2_0:
        g_rtc.alarmState = RTC_ALARM_STATE_BUSY;
        break;

    case SCE_SYSTEM_SUSPEND_EVENT_FREEZE:
        resumeData = suspend->pResumeData;
        sceRtcGetCurrentTick((u64 *)&resumeData->unk16);
        sceRtcGetAlarmTick((u64 *)&resumeData->unk24);
        /* A game's alarm does not wake up the PSP from standby. */
        if (suspend->isStandbyOrRebootRequested && sceKernelApplicationType() == SCE_INIT_APPLICATION_GAME) {
            sceRtcGetAlarmTick(&g_rtc.suspendAlarmTick);
            sceRtcSetAlarmTick(NULL);
        }
        break;

    case SCE_SYSTEM_RESUME_EVENT_PHASE1_0:
        sceRtcSynchronize();
        if (resume->pResumeInfo->wakeUpFactor == 0x80000000) {
            g_rtc.networkTickValid = 0;
            sceRtcSetAlarmTick(&g_rtc.suspendAlarmTick);
        }
        rtcNotifyPendingAlarm();
        break;
    }
    return 0;
}

/* Subroutine rtcAlarmCallback - Address 0x00000114 */
static void rtcAlarmCallback(s32 enable, void *argp)
{
    (void)argp;

    if (g_rtc.cbId < 0)
        return;
    if (g_rtc.alarmState == RTC_ALARM_STATE_IDLE)
        sceKernelNotifyCallback(g_rtc.cbId, enable);
    else if (g_rtc.alarmState == RTC_ALARM_STATE_BUSY)
        g_rtc.alarmState = RTC_ALARM_STATE_PENDING;
}

/* Subroutine sceRtcSynchronize - Address 0x0000016C */
s32 sceRtcSynchronize(void)
{
    pspTime date;
    u64 saved;
    u64 baseTick;
    u32 clock;
    u64 tickOffset;
    u64 secureTickOffset;
    u64 secureBaseTick;
    u64 networkTickOffset;
    u32 alarm;
    u64 alarmTick;
    u64 clockTicks;
    s64 systemTime;
    s32 cpTime;
    s32 ret;
    s32 intr;

    sceSysconReadScratchPad(RTC_SCRATCHPAD_CLOCK_ADJUST, &g_rtc.clockAdjust, sizeof(g_rtc.clockAdjust));
    ret = sceSysconReadScratchPad(RTC_SCRATCHPAD_BASE, &saved, sizeof(saved));
    if (ret < 0)
        return ret;

    saved &= RTC_SCRATCHPAD_TICK_MASK;
    if (saved == 0) {
        /* The clock was never set. */
        cpTime = sceKernelDipswCpTime();
        sceRtcReset();
        if (cpTime == 0)
            return 0;
        sceRtcSetTime_t(&date, cpTime);
        sceRtcGetTick(&date, &baseTick);
        sceRtcSetCurrentTick(&baseTick);
    } else {
        baseTick = saved << RTC_SCRATCHPAD_TICK_SHIFT;
    }

    ret = sceSysconReadClock((s32 *)&clock);
    if (ret < 0)
        return ret;
    clockTicks = (u64)clock * RTC_TICKS_PER_CLOCK;
    systemTime = sceKernelGetSystemTimeWide();
    sceRtcTickAddMicroseconds(&tickOffset, &baseTick, clockTicks);
    sceRtcTickAddMicroseconds(&tickOffset, &tickOffset, -systemTime);

    ret = sceSysconReadScratchPad(RTC_SCRATCHPAD_SECURE_BASE, &saved, sizeof(saved));
    if (ret < 0)
        return ret;
    saved &= RTC_SCRATCHPAD_TICK_MASK;
    if (saved != 0) {
        secureBaseTick = saved << RTC_SCRATCHPAD_TICK_SHIFT;
        g_rtc.secureTickValid = 1;
        sceRtcTickAddMicroseconds(&secureTickOffset, &secureBaseTick, clockTicks);
        sceRtcTickAddMicroseconds(&secureTickOffset, &secureTickOffset, -systemTime);
        if (secureTickOffset < RTC_TICK_SECURE_MIN)
            saved = 0;
    }
    if (saved == 0) {
        g_rtc.secureTickValid = 0;
        secureBaseTick = 0;
        secureTickOffset = 0;
    }

    networkTickOffset = g_rtc.networkTickOffset;
    if (g_rtc.networkTickValid)
        networkTickOffset += tickOffset - g_rtc.tickOffset;

    ret = sceSysconReadAlarm((s32 *)&alarm);
    if (ret < 0)
        return ret;
    if (alarm == RTC_ALARM_NONE) {
        alarmTick = 0;
    } else {
        sceRtcTickAddSeconds(&alarmTick, &baseTick, alarm >> 1);
        if (alarm & 1)
            sceRtcTickAddMicroseconds(&alarmTick, &alarmTick, RTC_TICKS_PER_CLOCK);
    }

    intr = sceKernelCpuSuspendIntr();
    g_rtc.alarmTick = alarmTick;
    g_rtc.clockTicks = clockTicks;
    g_rtc.syncSystemTime = systemTime;
    g_rtc.baseTick = baseTick;
    g_rtc.secureBaseTick = secureBaseTick;
    g_rtc.tickOffset = tickOffset;
    g_rtc.secureTickOffset = secureTickOffset;
    g_rtc.networkTickOffset = networkTickOffset;
    g_rtc.tickValid = 1;
    sceKernelCpuResumeIntr(intr);
    return 0;
}

/* Put a base tick into the format of the scratchpad. The upper three bytes stay as they are. */
static inline void rtcPackTick(u8 *buf, u64 tick)
{
    buf[0] = tick >> 19;
    buf[1] = tick >> 27;
    buf[2] = tick >> 35;
    buf[3] = tick >> 43;
    buf[4] = tick >> 51;
}

/* Subroutine sceRtcSetCurrentTick - Address 0x0000054C */
s32 sceRtcSetCurrentTick(const u64 *tick)
{
    u8 buf[8];
    u8 secureBuf[8];
    s32 clock;
    s32 oldK1;
    s32 intr;
    s32 ret;
    u64 systemTime;
    u64 oldSystemTime;

    if (tick == NULL)
        return SCE_ERROR_INVALID_POINTER;

    oldK1 = pspShiftK1();
    if (!pspK1PtrOk(tick)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    sceKernelPowerLock(0);
    g_rtc.alarmState = RTC_ALARM_STATE_BUSY;

    intr = sceKernelCpuSuspendIntr();
    systemTime = sceKernelGetSystemTimeWide();
    oldSystemTime = g_rtc.syncSystemTime;
    g_rtc.syncSystemTime = systemTime;
    g_rtc.tickOffset = *tick - systemTime;
    /* The syscon clock starts again at 0 */
    if (g_rtc.secureTickValid)
        g_rtc.secureBaseTick += g_rtc.clockTicks + (systemTime - oldSystemTime);
    g_rtc.clockTicks = 0;
    g_rtc.baseTick = *tick;
    g_rtc.tickValid = 1;
    sceKernelCpuResumeIntr(intr);

    sceSysconReadClock(&clock);
    sceSysconWriteAlarm(RTC_ALARM_NONE);
    ret = sceSysconWriteClock(0);
    if (ret < 0)
        goto error;
    g_rtc.clockAdjust += clock;
    sceSysconWriteScratchPad(RTC_SCRATCHPAD_CLOCK_ADJUST, &g_rtc.clockAdjust, sizeof(g_rtc.clockAdjust));

    ret = sceSysconReadScratchPad(RTC_SCRATCHPAD_BASE, buf, sizeof(buf));
    if (ret < 0)
        goto error;
    rtcPackTick(buf, *tick);
    ret = sceSysconWriteScratchPad(RTC_SCRATCHPAD_BASE, buf, sizeof(buf));
    if (ret < 0)
        goto error;

    if (g_rtc.secureTickValid) {
        ret = sceSysconReadScratchPad(RTC_SCRATCHPAD_SECURE_BASE, secureBuf, sizeof(secureBuf));
        if (ret < 0)
            goto error;
        rtcPackTick(secureBuf, g_rtc.secureBaseTick);
        ret = sceSysconWriteScratchPad(RTC_SCRATCHPAD_SECURE_BASE, secureBuf, sizeof(secureBuf));
        if (ret < 0)
            goto error;
    }

    ret = sceRtcSetAlarmTick(&g_rtc.alarmTick);
    if (ret < 0)
        goto error;

    intr = sceKernelCpuSuspendIntr();
    rtcNotifyPendingAlarm();
    sceKernelCpuResumeIntr(intr);
    sceKernelPowerUnlock(0);
    pspSetK1(oldK1);
    return 0;

error:
    g_rtc.alarmState = RTC_ALARM_STATE_IDLE;
    sceKernelPowerUnlock(0);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceRtcSetCurrentSecureTick - Address 0x00000858 */
s32 sceRtcSetCurrentSecureTick(const u64 *tick)
{
    u8 buf[8];
    s32 oldK1;
    s32 intr;
    s32 ret;
    u64 systemTime;
    u64 clockTicks;

    if (tick == NULL)
        return SCE_ERROR_INVALID_POINTER;

    oldK1 = pspShiftK1();
    if (!pspK1PtrOk(tick)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (*tick < RTC_TICK_SECURE_MIN) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_VALUE;
    }

    sceKernelPowerLock(0);
    systemTime = sceKernelGetSystemTimeWide();
    clockTicks = (systemTime - g_rtc.syncSystemTime) + g_rtc.clockTicks;

    intr = sceKernelCpuSuspendIntr();
    g_rtc.secureBaseTick = *tick - clockTicks;
    g_rtc.secureTickValid = 1;
    g_rtc.secureTickOffset = *tick - systemTime;
    sceKernelCpuResumeIntr(intr);

    ret = sceSysconReadScratchPad(RTC_SCRATCHPAD_SECURE_BASE, buf, sizeof(buf));
    if (ret < 0) {
        sceKernelPowerUnlock(0);
        pspSetK1(oldK1);
        return ret;
    }
    rtcPackTick(buf, g_rtc.secureBaseTick);
    ret = sceSysconWriteScratchPad(RTC_SCRATCHPAD_SECURE_BASE, buf, sizeof(buf));
    if (ret < 0) {
        sceKernelPowerUnlock(0);
        pspSetK1(oldK1);
        return ret;
    }
    sceKernelPowerUnlock(0);
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtc_508BA64B - Address 0x00000A54 */
s32 sceRtc_508BA64B(const u64 *tick)
{
    s32 oldK1 = pspShiftK1();
    s32 intr;

    if (!pspK1PtrOk(tick)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    intr = sceKernelCpuSuspendIntr();
    if (tick == NULL || *tick == 0) {
        g_rtc.networkTickValid = 0;
    } else {
        g_rtc.networkTickOffset = *tick - sceKernelGetSystemTimeWide();
        g_rtc.networkTickValid = 1;
    }
    sceKernelCpuResumeIntr(intr);
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtcSetAlarmTick - Address 0x00000B28 */
s32 sceRtcSetAlarmTick(const u64 *tick)
{
    s32 oldK1 = pspShiftK1();
    u32 alarm = RTC_ALARM_NONE;
    u64 now;
    s32 intr;
    s32 ret;

    if (!pspK1PtrOk(tick)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    if (tick != NULL && *tick != 0 && g_rtc.baseTick != 0) {
        sceRtcGetCurrentTick(&now);
        if (*tick < now) {
            if (pspK1IsUserMode()) {
                pspSetK1(oldK1);
                return SCE_ERROR_INVALID_VALUE;
            }
            alarm = 0;
        } else {
            /* A user can set an alarm only for the next 24 hours. */
            if (pspK1IsUserMode() && *tick - now >= RTC_TICKS_PER_DAY) {
                pspSetK1(oldK1);
                return SCE_ERROR_INVALID_VALUE;
            }
            now = (*tick - g_rtc.baseTick) / RTC_TICKS_PER_CLOCK;
            alarm = (now < 0xFFFFFF00) ? (u32)now : RTC_ALARM_NONE;
        }
    }

    g_rtc.alarmState = RTC_ALARM_STATE_BUSY;
    ret = sceSysconWriteAlarm(alarm);
    if (ret < 0) {
        g_rtc.alarmState = RTC_ALARM_STATE_IDLE;
        pspSetK1(oldK1);
        return ret;
    }

    intr = sceKernelCpuSuspendIntr();
    /* tick can point to g_rtc.alarmTick (see sceRtcSetCurrentTick()) */
    g_rtc.alarmTick = (tick != NULL) ? *tick : 0;
    rtcNotifyPendingAlarm();
    sceKernelCpuResumeIntr(intr);
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtcGetAlarmTick - Address 0x00000D5C */
s32 sceRtcGetAlarmTick(u64 *tick)
{
    s32 k1 = pspGetK1() << 11;

    if (tick == NULL)
        return SCE_ERROR_INVALID_POINTER;
    if ((k1 & (s32)tick) < 0)
        return SCE_ERROR_PRIV_REQUIRED;
    *tick = g_rtc.alarmTick;
    return 0;
}

/* Subroutine sceRtcIsAlarmed - Address 0x00000DA0 */
s32 sceRtcIsAlarmed(void)
{
    s32 oldK1 = pspShiftK1();
    s32 ret = 0;
    u64 now;

    if (g_rtc.alarmTick != 0) {
        ret = sceSysconIsAlarmed();
        if (ret == 1) {
            sceRtcGetCurrentTick(&now);
            if (now < g_rtc.alarmTick)
                ret = 0;
        }
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceRtcRegisterCallback - Address 0x00000E54 */
s32 sceRtcRegisterCallback(SceUID cbId)
{
    s32 oldK1 = pspShiftK1();
    SceSysmemUidCB *uid;
    s32 intr;
    s32 ret;

    if (sceKernelGetThreadmanIdType(cbId) != SCE_KERNEL_TMID_Callback) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_ID;
    }
    if (sceKernelGetUIDcontrolBlock(cbId, &uid) != 0) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (pspK1IsUserMode() && !(uid->attr & RTC_UID_ATTR_USER)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    intr = sceKernelCpuSuspendIntr();
    ret = SCE_ERROR_ALREADY;
    if (g_rtc.cbId < 0) {
        g_rtc.cbId = cbId;
        ret = 0;
        sceKernelNotifyCallback(cbId, sceRtcIsAlarmed());
    }
    sceKernelCpuResumeIntr(intr);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceRtcGetCurrentTick - Address 0x00000F40 */
s32 sceRtcGetCurrentTick(u64 *tick)
{
    s32 ret;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(tick)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (g_rtc.tickValid != 0) {
        *tick = g_rtc.tickOffset + sceKernelGetSystemTimeWide();
        ret = 0;
    } else {
        *tick = RTC_TICK_DEFAULT;
        ret = SCE_ERROR_NOT_INITIALIZED;
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceRtcGetCurrentSecureTick - Address 0x00000FFC */
s32 sceRtcGetCurrentSecureTick(u64 *tick)
{
    s32 ret;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(tick)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (g_rtc.secureTickValid != 0) {
        *tick = g_rtc.secureTickOffset + sceKernelGetSystemTimeWide();
        ret = 0;
    } else {
        *tick = RTC_TICK_DEFAULT;
        ret = SCE_ERROR_NOT_INITIALIZED;
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceRtcGetCurrentNetworkTick - Address 0x000010B8 */
s32 sceRtcGetCurrentNetworkTick(u64 *tick)
{
    s32 ret;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(tick)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (g_rtc.networkTickValid != 0) {
        *tick = g_rtc.networkTickOffset + sceKernelGetSystemTimeWide();
        ret = 0;
    } else {
        *tick = 0;
        ret = SCE_ERROR_NOT_INITIALIZED;
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceRtcGetLastReincarnatedTime - Address 0x0000116C */
s32 sceRtcGetLastReincarnatedTime(u64 *tick)
{
    s32 ret;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(tick)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (g_rtc.tickValid != 0) {
        *tick = g_rtc.tickOffset + g_rtc.syncSystemTime - g_rtc.clockTicks
            - (u64)g_rtc.clockAdjust * RTC_TICKS_PER_CLOCK;
        ret = 0;
    } else {
        *tick = RTC_TICK_DEFAULT;
        ret = SCE_ERROR_NOT_INITIALIZED;
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceRtcGetLastAdjustedTime - Address 0x00001250 */
s32 sceRtcGetLastAdjustedTime(u64 *tick)
{
    s32 ret;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(tick)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    if (g_rtc.tickValid != 0) {
        *tick = g_rtc.tickOffset + g_rtc.syncSystemTime - g_rtc.clockTicks;
        ret = 0;
    } else {
        *tick = RTC_TICK_DEFAULT;
        ret = SCE_ERROR_NOT_INITIALIZED;
    }
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine module_start - Address 0x00001308 */
s32 module_start(SceSize argSize, const void *argBlock)
{
    (void)argSize;
    (void)argBlock;

    memset(&g_rtc, 0, sizeof(g_rtc));
    g_rtc.cbId = -1;
    g_rtc.unk0 = 0;
    g_rtc.unk4 = 0;
    g_rtc.unk12 = 0;
    g_rtc.unk8 = 0;
    sceRtcSynchronize();
    rtcRegisterFunctions();
    sceSysconSetAlarmCallback(rtcAlarmCallback, NULL);
    sceKernelRegisterSysEventHandler(&g_sysEventHandler);
    if (sceKernelApplicationType() == SCE_INIT_APPLICATION_GAME)
        sceRtcSetAlarmTick(NULL);
    return 0;
}

/* Subroutine module_reboot_before - Address 0x000013AC */
s32 module_reboot_before(SceSize argSize, const void *argBlock)
{
    (void)argSize;
    (void)argBlock;

    sceRtcSetAlarmTick(NULL);
    sceSysconSetAlarmCallback(NULL, NULL);
    sceKernelUnregisterSysEventHandler(&g_sysEventHandler);
    return 0;
}

/* Subroutine sceRtcInit - Address 0x000013E4 */
s32 sceRtcInit(void)
{
    memset(&g_rtc, 0, sizeof(g_rtc));
    g_rtc.cbId = -1;
    g_rtc.unk0 = 0;
    g_rtc.unk4 = 0;
    g_rtc.unk12 = 0;
    g_rtc.unk8 = 0;
    sceRtcSynchronize();
    rtcRegisterFunctions();
    sceSysconSetAlarmCallback(rtcAlarmCallback, NULL);
    sceKernelRegisterSysEventHandler(&g_sysEventHandler);
    return 0;
}

/* Subroutine sceRtcEnd - Address 0x00001464 */
s32 sceRtcEnd(void)
{
    sceSysconSetAlarmCallback(NULL, NULL);
    sceKernelUnregisterSysEventHandler(&g_sysEventHandler);
    return 0;
}

/* Subroutine sceRtcSuspend - Address 0x00001494 */
s32 sceRtcSuspend(void)
{
    return 0;
}

/* Subroutine sceRtcResume - Address 0x0000149C */
s32 sceRtcResume(void)
{
    sceRtcSynchronize();
    return 0;
}

/* Subroutine sceRtcReset - Address 0x000014BC */
s32 sceRtcReset(void)
{
    g_rtc.tickValid = 0;
    g_rtc.secureTickValid = 0;
    g_rtc.networkTickValid = 0;
    return 0;
}

/* Subroutine sceRtcSetConf - Address 0x000014D8 */
s32 sceRtcSetConf(s32 arg0, s32 arg1, s32 arg2, s32 arg3)
{
    s32 intr = sceKernelCpuSuspendIntr();

    g_rtc.unk0 = arg0;
    g_rtc.unk4 = arg1;
    g_rtc.unk12 = arg2;
    g_rtc.unk8 = arg3;
    sceKernelCpuResumeIntr(intr);
    return 0;
}

/* Subroutine sceRtcUnregisterCallback - Address 0x00001544 */
s32 sceRtcUnregisterCallback(SceUID cbId)
{
    s32 ret;

    if (g_rtc.cbId == cbId) {
        g_rtc.cbId = -1;
        ret = 0;
        goto end;
    }
    ret = SCE_ERROR_NOT_FOUND;
end:
    return ret;
}

/* Subroutine sceRtcGetCurrentClock - Address 0x00001574 */
s32 sceRtcGetCurrentClock(pspTime *time, s32 tz)
{
    u64 tick;
    s32 ret;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(time)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = sceRtcGetCurrentTick(&tick);
    sceRtcTickAddMinutes(&tick, &tick, tz);
    sceRtcSetTick(time, &tick);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceRtcGetCurrentClockLocalTime - Address 0x00001604 */
s32 sceRtcGetCurrentClockLocalTime(pspTime *time)
{
    s32 ret;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(time)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = sceRtcGetCurrentClock(time, g_rtc.unk12 + g_rtc.unk8);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceRtcGetAccumulativeTime - Address 0x00001660 */
u64 sceRtcGetAccumulativeTime(void)
{
    u64 base = (u64)g_rtc.clockAdjust * RTC_TICKS_PER_CLOCK + g_rtc.clockTicks;

    return base + (sceKernelGetSystemTimeWide() - g_rtc.syncSystemTime);
}

/* Subroutine sceRtcConvertUtcToLocalTime - Address 0x000016F8 */
s32 sceRtcConvertUtcToLocalTime(const u64 *tickUTC, u64 *tickLocal)
{
    return sceRtcTickAddMinutes(tickLocal, tickUTC, g_rtc.unk12 + g_rtc.unk8);
}

/* Subroutine sceRtcConvertLocalTimeToUTC - Address 0x00001734 */
s32 sceRtcConvertLocalTimeToUTC(const u64 *tickLocal, u64 *tickUTC)
{
    return sceRtcTickAddMinutes(tickUTC, tickLocal, -(g_rtc.unk12 + g_rtc.unk8));
}

/* Subroutine sceRtcIsLeapYear - Address 0x00001774 */
s32 sceRtcIsLeapYear(s32 year)
{
    if (year <= 0)
        return SCE_ERROR_INVALID_ARGUMENT;
    if (year % 400 == 0)
        return 1;
    if (year % 100 == 0)
        return 0;
    return (year & 3) == 0;
}

/* Subroutine sceRtcGetDaysInMonth - Address 0x000017DC */
s32 sceRtcGetDaysInMonth(s32 year, s32 month)
{
    s32 days;

    if (year <= 0 || month <= 0 || month > 12)
        return SCE_ERROR_INVALID_ARGUMENT;
    if (sceRtcIsLeapYear(year) != 0)
        days = g_daysInMonth[1][month - 1];
    else
        days = g_daysInMonth[0][month - 1];
    return days;
}

/* Subroutine sceRtcCheckValid - Address 0x0000184C */
s32 sceRtcCheckValid(const pspTime *date)
{
    s32 days;

    if (date->year == 0)
        return PSP_TIME_INVALID_YEAR;
    if (date->year >= 10000)
        return PSP_TIME_INVALID_YEAR;
    if (date->month == 0)
        return PSP_TIME_INVALID_MONTH;
    if (date->month >= 13)
        return PSP_TIME_INVALID_MONTH;
    if (sceRtcIsLeapYear(date->year) != 0)
        days = g_daysInMonth[1][date->month - 1];
    else
        days = g_daysInMonth[0][date->month - 1];
    if (date->day == 0)
        return PSP_TIME_INVALID_DAY;
    if (days < date->day)
        return PSP_TIME_INVALID_DAY;
    if (date->hour >= 24)
        return PSP_TIME_INVALID_HOUR;
    if (date->minutes >= 60)
        return PSP_TIME_INVALID_MINUTES;
    if (date->seconds >= 60)
        return PSP_TIME_INVALID_SECONDS;
    if (date->microseconds >= 1000000)
        return PSP_TIME_INVALID_MICROSECONDS;
    return 0;
}

/* Subroutine sceRtcGetDosTime - Address 0x00001938 */
s32 sceRtcGetDosTime(const pspTime *date, u32 *dosTime)
{
    s32 oldK1 = pspShiftK1();
    u32 year;
    u32 dosDate;
    u32 dosClock;

    if (!pspK1PtrOk(date) || !pspK1PtrOk(dosTime)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    year = date->year;
    if (year < 1980) {
        if (dosTime != NULL)
            *dosTime = 0;
        pspSetK1(oldK1);
        return -1;
    }
    if (year >= 2108) {
        if (dosTime != NULL)
            *dosTime = RTC_DOS_TIME_MAX;
        pspSetK1(oldK1);
        return -1;
    }
    dosDate = ((year - 1980) << 9) | ((date->month & 0xF) << 5) | (date->day & 0x1F);
    dosClock = ((date->hour & 0x1F) << 11) | ((date->minutes & 0x3F) << 5) | ((date->seconds >> 1) & 0x1F);
    if (dosTime != NULL)
        *dosTime = (dosDate << 16) | dosClock;
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtcGetWin32FileTime - Address 0x00001A14 */
s32 sceRtcGetWin32FileTime(const pspTime *date, u64 *win32Time)
{
    u64 tick;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(date) || !pspK1PtrOk(win32Time)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    sceRtcGetTick(date, &tick);
    if (tick < RTC_TICK_1601_01_01) {
        if (win32Time != NULL)
            *win32Time = 0;
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_VALUE;
    }
    if (win32Time != NULL)
        *win32Time = (tick - RTC_TICK_1601_01_01) * 10;
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtcGetTime64_t - Address 0x00001B34 */
s32 sceRtcGetTime64_t(const pspTime *date, u64 *time)
{
    u64 tick;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(date) || !pspK1PtrOk(time)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    sceRtcGetTick(date, &tick);
    if (tick < RTC_TICK_1970_01_01) {
        if (time != NULL)
            *time = 0;
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_VALUE;
    }
    if (time != NULL)
        *time = (tick - RTC_TICK_1970_01_01) / RTC_TICKS_PER_SECOND;
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtcGetTime_t - Address 0x00001C3C */
s32 sceRtcGetTime_t(const pspTime *date, u32 *time)
{
    u64 tick;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(date) || !pspK1PtrOk(time)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    sceRtcGetTick(date, &tick);
    if (tick < RTC_TICK_1970_01_01) {
        if (time != NULL)
            *time = 0;
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_VALUE;
    }
    if (tick >= RTC_TICK_2038_01_19) {
        if (time != NULL)
            *time = 0x7FFFFFFF;
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_VALUE;
    }
    if (time != NULL)
        *time = (tick - RTC_TICK_1970_01_01) / RTC_TICKS_PER_SECOND;
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtcSetTick - Address 0x00001D74 */
s32 sceRtcSetTick(pspTime *date, const u64 *tick)
{
    s32 oldK1 = pspShiftK1();
    u64 rest;
    s32 days;
    s32 seconds;
    s32 year;
    s32 month;
    s32 leap;

    if (!pspK1PtrOk(date) || !pspK1PtrOk(tick)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    rest = *tick;
    days = rest / RTC_TICKS_PER_DAY;
    rest -= (s64)days * RTC_TICKS_PER_DAY;
    seconds = rest / RTC_TICKS_PER_SECOND;
    date->microseconds = rest - (s64)seconds * RTC_TICKS_PER_SECOND;
    date->seconds = seconds % 60;
    seconds /= 60;
    date->minutes = seconds % 60;
    seconds /= 60;
    date->hour = seconds % 24;

    year = 1;
    if (days >= 146097) { /* 400 years */
        year += days / 146097 * 400;
        days %= 146097;
    }
    if (days >= 36524) { /* 100 years */
        year += days / 36524 * 100;
        days %= 36524;
        if (days == 0) {
            /* December 31 of the last year of the 400 */
            days = 365;
            year--;
        }
    }
    if (days >= 1461) { /* 4 years */
        year += days / 1461 * 4;
        days %= 1461;
    }
    for (;;) {
        if (sceRtcIsLeapYear(year)) {
            if (days < 366)
                break;
            days -= 366;
        } else {
            if (days < 365)
                break;
            days -= 365;
        }
        year++;
    }
    date->year = year;

    leap = sceRtcIsLeapYear(year);
    month = 0;
    while (days >= g_daysInMonth[leap][month]) {
        days -= g_daysInMonth[leap][month];
        month++;
    }
    date->month = month + 1;
    date->day = days + 1;
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtcGetTick - Address 0x000020B0 */
s32 sceRtcGetTick(const pspTime *date, u64 *tick)
{
    s32 oldK1 = pspShiftK1();
    s32 year;
    s32 month;
    s32 leap;
    s32 i;
    u64 sum;

    if (!pspK1PtrOk(date) || !pspK1PtrOk(tick)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    year = date->year;
    if (year < 1 || year > 9999) {
        pspSetK1(oldK1);
        return SCE_ERROR_INVALID_VALUE;
    }

    sum = (s64)(year * 365 + (year + 3) / 4 - (year + 99) / 100 + (year + 399) / 400 - 366);
    leap = sceRtcIsLeapYear(year);
    month = date->month;
    if (month == 0)
        month = 1;
    else if (month > 12)
        month = 12;
    for (i = 0; i < month - 1; i++)
        sum += g_daysInMonth[leap][i];
    sum += date->day - 1;
    sum = sum * 24 + date->hour;
    sum = sum * 60 + date->minutes;
    sum = sum * 60 + date->seconds;
    sum = sum * RTC_TICKS_PER_SECOND + date->microseconds;
    if (tick != NULL)
        *tick = sum;
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtcTickAddMonths - Address 0x00002354 */
s32 sceRtcTickAddMonths(u64 *destTick, const u64 *srcTick, s32 numMonths)
{
    pspTime date;
    s32 months;
    s32 days;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(destTick) || !pspK1PtrOk(srcTick)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    sceRtcSetTick(&date, srcTick);
    months = date.year * 12 + date.month + numMonths - 1;
    date.year = months / 12;
    date.month = months % 12 + 1;
    days = sceRtcGetDaysInMonth(date.year, date.month);
    if (days < date.day)
        date.day = days;
    sceRtcGetTick(&date, destTick);
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtcTickAddYears - Address 0x00002450 */
s32 sceRtcTickAddYears(u64 *destTick, const u64 *srcTick, s32 numYears)
{
    pspTime date;
    s32 days;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(destTick) || !pspK1PtrOk(srcTick)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    sceRtcSetTick(&date, srcTick);
    date.year += numYears;
    days = sceRtcGetDaysInMonth(date.year, date.month);
    if (days < date.day)
        date.day = days;
    sceRtcGetTick(&date, destTick);
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtcGetTickResolution - Address 0x00002500 */
u32 sceRtcGetTickResolution(void)
{
    return RTC_TICKS_PER_SECOND;
}

/* Subroutine sceRtcGetDayOfWeek - Address 0x0000250C */
s32 sceRtcGetDayOfWeek(s32 year, s32 month, s32 day)
{
    /* Zeller's congruence: January and February belong to the previous year. */
    s32 y = year - 1;
    s32 m = month + 12;

    if ((u32)(month - 1) >= 2) {
        y = year;
        m = month;
    }
    return (y + y / 4 - y / 100 + y / 400 + (m * 13 + 8) / 5 + day) % 7;
}

/* Subroutine sceRtcSetDosTime - Address 0x000025D4 */
s32 sceRtcSetDosTime(pspTime *date, u32 dosTime)
{
    s32 oldK1 = pspShiftK1();
    u16 dosDate = dosTime >> 16;
    u16 dosClock = dosTime;

    if (!pspK1PtrOk(date)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    date->year = (dosDate >> 9) + 1980;
    date->seconds = (dosClock << 1) & 0x3E;
    date->minutes = (dosClock >> 5) & 0x3F;
    date->hour = dosClock >> 11;
    date->day = dosDate & 0x1F;
    date->month = (dosDate >> 5) & 0xF;
    date->microseconds = 0;
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtcSetWin32FileTime - Address 0x00002638 */
s32 sceRtcSetWin32FileTime(pspTime *date, u64 win32Time)
{
    u64 tick;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(date)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    tick = win32Time / 10 + RTC_TICK_1601_01_01;
    sceRtcSetTick(date, &tick);
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtcSetTime64_t - Address 0x000026DC */
s32 sceRtcSetTime64_t(pspTime *date, u64 time)
{
    u64 tick;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(date)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    tick = time * RTC_TICKS_PER_SECOND + RTC_TICK_1970_01_01;
    sceRtcSetTick(date, &tick);
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtcSetTime_t - Address 0x00002778 */
s32 sceRtcSetTime_t(pspTime *date, u32 time)
{
    return sceRtcSetTime64_t(date, time);
}

/* Subroutine sceRtcTickAddTicks - Address 0x00002798 */
s32 sceRtcTickAddTicks(u64 *destTick, const u64 *srcTick, s64 numTicks)
{
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(destTick) || !pspK1PtrOk(srcTick)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    *destTick = *srcTick + numTicks;
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtcTickAddMicroseconds - Address 0x000027F4 */
s32 sceRtcTickAddMicroseconds(u64 *destTick, const u64 *srcTick, s64 numMicroseconds)
{
    return sceRtcTickAddTicks(destTick, srcTick, numMicroseconds);
}

/* Subroutine sceRtcTickAddSeconds - Address 0x00002810 */
s32 sceRtcTickAddSeconds(u64 *destTick, const u64 *srcTick, s64 numSecs)
{
    return sceRtcTickAddTicks(destTick, srcTick, numSecs * RTC_TICKS_PER_SECOND);
}

/* Subroutine sceRtcTickAddMinutes - Address 0x00002848 */
s32 sceRtcTickAddMinutes(u64 *destTick, const u64 *srcTick, s64 numMins)
{
    return sceRtcTickAddTicks(destTick, srcTick, numMins * RTC_TICKS_PER_MINUTE);
}

/* Subroutine sceRtcTickAddHours - Address 0x00002880 */
s32 sceRtcTickAddHours(u64 *destTick, const u64 *srcTick, s32 numHours)
{
    return sceRtcTickAddTicks(destTick, srcTick, numHours * RTC_TICKS_PER_HOUR);
}

/* Subroutine sceRtcTickAddDays - Address 0x000028C0 */
s32 sceRtcTickAddDays(u64 *destTick, const u64 *srcTick, s32 numDays)
{
    return sceRtcTickAddTicks(destTick, srcTick, numDays * RTC_TICKS_PER_DAY);
}

/* Subroutine sceRtcTickAddWeeks - Address 0x00002914 */
s32 sceRtcTickAddWeeks(u64 *destTick, const u64 *srcTick, s32 numWeeks)
{
    return sceRtcTickAddTicks(destTick, srcTick, numWeeks * RTC_TICKS_PER_WEEK);
}

/* Subroutine sceRtcCompareTick - Address 0x00002968 */
s32 sceRtcCompareTick(const u64 *tick1, const u64 *tick2)
{
    if (*tick1 < *tick2)
        return -1;
    if (*tick1 > *tick2)
        return 1;
    return 0;
}

/*
 * Subroutine sceRtcParseDateTime - Address 0x000029D4
 *
 * The formats are "Sun, 06 Nov 1994 08:49:37 GMT", "Sunday, 06-Nov-94 08:49:37 GMT", "Sun Nov  6 08:49:37 1994" and,
 * for a string which starts with four digits, the one of sceRtcParseRFC3339().
 */
s32 sceRtcParseDateTime(u64 *destTick, const char *dateString)
{
    pspTime date;
    s32 weekDay;
    s32 val;
    s32 tz;
    s32 ret;
    const char *str = dateString;
    const char *next;
    char c;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(destTick) || !pspK1PtrOk(dateString)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    while (*str == ' ' || *str == '\t')
        str++;
    val = rtcParseDigits4(str);
    if (val != -1) {
        ret = sceRtcParseRFC3339(destTick, str);
        pspSetK1(oldK1);
        return ret;
    }

    str = rtcParseDayName(str, &weekDay);
    if (str == NULL)
        goto error;
    if (*str == ',')
        str++;
    while (*str == ' ' || *str == '\t')
        str++;

    next = rtcParseMonthName(str, &val);
    if (next != NULL) {
        /* asctime() */
        str = next;
        date.month = val;
        if (*str != ' ')
            goto error;
        if (str[1] == ' ') {
            val = str[2] - '0';
            str += 3;
            if (val > 9)
                goto error;
        } else {
            str = rtcParseNumber(str + 1, &val);
            if (str == NULL)
                goto error;
        }
        date.day = val;
        if (*str != ' ')
            goto error;
        str = rtcParseNumber(str + 1, &val);
        if (str == NULL)
            goto error;
        date.hour = val;
        if (*str != ':')
            goto error;
        str = rtcParseNumber(str + 1, &val);
        if (str == NULL)
            goto error;
        date.minutes = val;
        if (*str != ':')
            goto error;
        str = rtcParseNumber(str + 1, &val);
        if (str == NULL)
            goto error;
        date.seconds = val;
        if (*str != ' ')
            goto error;
        val = rtcParseDigits4(str + 1);
        if (val < 0)
            goto error;
        date.year = val;
        tz = 0;
    } else {
        str = rtcParseNumber(str, &val);
        if (str == NULL)
            goto error;
        date.day = val;
        if (*str != ' ' && *str != '-')
            goto error;
        str = rtcParseMonthName(str + 1, &val);
        if (str == NULL)
            goto error;
        date.month = val;
        if (*str != ' ' && *str != '-')
            goto error;
        str++;
        val = rtcParseDigits4(str);
        if (val < 0) {
            val = rtcParseDigits2(str);
            if (val < 0)
                goto error;
            if (val < 50)
                val += 2000;
            else
                val += 1900;
            str += 2;
        } else {
            str += 4;
        }
        date.year = val;
        if (*str != ' ')
            goto error;
        str = rtcParseNumber(str + 1, &val);
        if (str == NULL || val >= 26)
            goto error;
        date.hour = val;
        if (*str != ':')
            goto error;
        str = rtcParseNumber(str + 1, &val);
        if (str == NULL)
            goto error;
        date.minutes = val;
        c = *str++;
        if (c == ' ') {
            val = 0;
        } else {
            if (c != ':')
                goto error;
            str = rtcParseNumber(str, &val);
            if (str == NULL)
                goto error;
        }
        date.seconds = val;

        tz = 0;
        if (*str++ == ' ') {
            c = *str;
            if (c == '+' || c == '-') {
                /* The minutes are wrong if they are not 0: the original takes the remainder of 60, not of 100. */
                val = rtcParseDigits4(str + 1);
                tz = val / 100 * 60 + val % 60;
                if (c == '-')
                    tz = -tz;
            } else if (c == 'U' || str[1] == 'T') {
                tz = 0;
            } else if (rtcParseTimeZone(str, &val) != NULL) {
                tz = val;
            } else {
                /* The military time zones */
                s32 letter = *str & ~0x20;

                if ((u8)(letter - 'A') < 9 || (u8)(letter - 'K') < 3)
                    tz = (letter - 'A') * 60;
                else if ((u8)(letter - 'N') < 12)
                    tz = ('N' - letter) * 60;
                else if (letter == 'Z')
                    tz = 0;
                else
                    goto error;
            }
        }
    }

    date.microseconds = 0;
    sceRtcGetTick(&date, destTick);
    sceRtcTickAddMinutes(destTick, destTick, -tz);
    pspSetK1(oldK1);
    return 0;

error:
    pspSetK1(oldK1);
    return -1;
}

/* Subroutine sceRtcParseRFC3339 - Address 0x00002F24 */
s32 sceRtcParseRFC3339(u64 *destTick, const char *dateString)
{
    pspTime date;
    s32 hours;
    s32 minutes;
    s32 tz;
    u32 scale;
    u32 digit;
    char c;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(destTick) || !pspK1PtrOk(dateString)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    date.year = rtcParseDigits4(dateString);
    if (dateString[4] != '-')
        goto error;
    date.month = rtcParseDigits2(dateString + 5);
    if (dateString[7] != '-')
        goto error;
    date.day = rtcParseDigits2(dateString + 8);
    if (dateString[10] != 'T' && dateString[10] != 't')
        goto error;
    date.hour = rtcParseDigits2(dateString + 11);
    if (dateString[13] != ':')
        goto error;
    date.minutes = rtcParseDigits2(dateString + 14);
    if (dateString[16] != ':')
        goto error;
    date.seconds = rtcParseDigits2(dateString + 17);
    dateString += 19;

    date.microseconds = 0;
    if (*dateString == '.') {
        dateString++;
        scale = 100000;
        while ((u8)(digit = *dateString - '0') < 10) {
            date.microseconds += digit * scale;
            scale /= 10;
            dateString++;
        }
    }

    c = *dateString++;
    if (c == 'Z' || c == 'z') {
        tz = 0;
    } else if (c == '+' || c == '-') {
        hours = rtcParseDigits2(dateString);
        minutes = rtcParseDigits2(dateString + 3);
        if (hours < 0 || dateString[2] != ':' || minutes < 0)
            goto error;
        tz = hours * 60 + minutes;
        if (c == '-')
            tz = -tz;
    } else {
        goto error;
    }

    sceRtcGetTick(&date, destTick);
    sceRtcTickAddMinutes(destTick, destTick, -tz);
    pspSetK1(oldK1);
    return 0;

error:
    pspSetK1(oldK1);
    return -1;
}

/* Compare the first len characters without regard to case. */
static inline s32 rtcNameEquals(const char *name, const char *str, s32 len)
{
    const u8 *c1 = (const u8 *)name;
    const u8 *c2 = (const u8 *)str;

    while (len > 0) {
        if ((*c1++ & 0xDF) != (*c2++ & 0xDF))
            return 0;
        len--;
    }
    return 1;
}

/* Subroutine rtcParseTimeZone - Address 0x00003190 */
static const char *rtcParseTimeZone(const char *str, s32 *minutes)
{
    s32 i;

    for (i = 0; i < 70; i++) {
        s32 len = g_timeZones[i].len;

        if (rtcNameEquals(&g_timeZoneNames[g_timeZones[i].offset], str, len)) {
            *minutes = g_timeZones[i].minutes;
            return str + len;
        }
    }
    return NULL;
}

/* Subroutine rtcParseDayName - Address 0x00003214 */
static const char *rtcParseDayName(const char *str, s32 *day)
{
    const char *name = g_dayNames;
    s32 i;

    for (i = 0; i < 7; i++) {
        s32 len = g_dayNameLens[i];

        if (rtcNameEquals(name, str, len)) {
            *day = i;
            return str + len;
        }
        if (rtcNameEquals(name, str, 3)) {
            *day = i;
            return str + 3;
        }
        name += len;
    }
    return NULL;
}

/* Subroutine rtcParseMonthName - Address 0x000032CC */
static const char *rtcParseMonthName(const char *str, s32 *month)
{
    const char *name = g_monthNames;
    s32 i;

    for (i = 0; i < 12; i++) {
        s32 len = g_monthNameLens[i];

        if (rtcNameEquals(name, str, len)) {
            *month = i + 1;
            return str + len;
        }
        if (rtcNameEquals(name, str, 3)) {
            *month = i + 1;
            return str + 3;
        }
        name += len;
    }
    return NULL;
}

/* Subroutine rtcParseDigits2 - Address 0x00003390 */
static s32 rtcParseDigits2(const char *str)
{
    s8 c0 = str[0];
    s8 c1 = str[1];

    if (c0 < '0' || c0 > '9' || c1 < '0' || c1 > '9')
        return -1;
    return (c0 - '0') * 10 + (c1 - '0');
}

/* Subroutine rtcParseDigits4 - Address 0x000033D8 */
static s32 rtcParseDigits4(const char *str)
{
    s8 c0 = str[0];
    s8 c1 = str[1];
    s8 c2 = str[2];
    s8 c3 = str[3];

    if (c0 < '0' || c0 > '9' || c1 < '0' || c1 > '9' || c2 < '0' || c2 > '9' || c3 < '0' || c3 > '9')
        return -1;
    return (c0 - '0') * 1000 + (c1 - '0') * 100 + (c2 - '0') * 10 + (c3 - '0');
}

/* Subroutine rtcParseNumber - Address 0x00003478: one or two digits */
static const char *rtcParseNumber(const char *str, s32 *num)
{
    const char *next = NULL;
    s32 c0 = str[0];
    s32 c1 = str[1];
    s32 val = -1;

    if ((u8)(c0 - '0') < 10) {
        if ((u32)(c1 - '0') >= 10) {
            *num = c0 - '0';
            return str + 1;
        }
        val = (c0 - '0') * 10 + (c1 - '0');
        next = str + 2;
    }
    *num = val;
    return next;
}

/* Subroutine sceRtcFormatRFC2822 - Address 0x000034D4 */
s32 sceRtcFormatRFC2822(char *pszDateTime, const u64 *pUtc, s32 iTimeZoneMinutes)
{
    pspTime date;
    u64 tick;
    const char *name;
    char *str = pszDateTime;
    s32 hours;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(pszDateTime) || !pspK1PtrOk(pUtc)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    if (pUtc == NULL)
        sceRtcGetCurrentTick(&tick);
    else
        tick = *pUtc;
    sceRtcTickAddMinutes(&tick, &tick, iTimeZoneMinutes);
    sceRtcSetTick(&date, &tick);

    name = &g_shortDayNames[sceRtcGetDayOfWeek(date.year, date.month, date.day) * 3];
    *str++ = name[0];
    *str++ = name[1];
    *str++ = name[2];
    *str++ = ',';
    *str++ = ' ';
    if (date.day < 10) {
        *str++ = '0';
        *str++ = date.day + '0';
    } else {
        *str++ = date.day / 10 + '0';
        *str++ = date.day % 10 + '0';
    }
    *str++ = ' ';
    *str++ = g_shortMonthNames[(date.month - 1) * 3 + 0];
    *str++ = g_shortMonthNames[(date.month - 1) * 3 + 1];
    *str++ = g_shortMonthNames[(date.month - 1) * 3 + 2];
    *str++ = ' ';
    str = rtcFormatDigits4(str, date.year);
    *str++ = ' ';
    str = rtcFormatDigits2(str, date.hour);
    *str++ = ':';
    str = rtcFormatDigits2(str, date.minutes);
    *str++ = ':';
    str = rtcFormatDigits2(str, date.seconds);
    *str++ = ' ';
    if (iTimeZoneMinutes < 0) {
        iTimeZoneMinutes = -iTimeZoneMinutes;
        *str++ = '-';
    } else {
        *str++ = '+';
    }
    hours = iTimeZoneMinutes / 60;
    str = rtcFormatDigits2(str, hours);
    str = rtcFormatDigits2(str, iTimeZoneMinutes - hours * 60);
    *str = '\0';
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine sceRtcFormatRFC3339 - Address 0x00003770 */
s32 sceRtcFormatRFC3339(char *pszDateTime, const u64 *pUtc, s32 iTimeZoneMinutes)
{
    pspTime date;
    u64 tick;
    char *str = pszDateTime;
    s32 hours;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(pszDateTime) || !pspK1PtrOk(pUtc)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }

    if (pUtc == NULL)
        sceRtcGetCurrentTick(&tick);
    else
        tick = *pUtc;
    sceRtcTickAddMinutes(&tick, &tick, iTimeZoneMinutes);
    sceRtcSetTick(&date, &tick);

    str = rtcFormatDigits4(str, date.year);
    *str++ = '-';
    str = rtcFormatDigits2(str, date.month);
    *str++ = '-';
    str = rtcFormatDigits2(str, date.day);
    *str++ = 'T';
    str = rtcFormatDigits2(str, date.hour);
    *str++ = ':';
    str = rtcFormatDigits2(str, date.minutes);
    *str++ = ':';
    str = rtcFormatDigits2(str, date.seconds);
    *str++ = '.';
    str = rtcFormatDigits2(str, date.microseconds / 10000);
    if (iTimeZoneMinutes == 0) {
        *str++ = 'Z';
    } else {
        if (iTimeZoneMinutes < 0) {
            iTimeZoneMinutes = -iTimeZoneMinutes;
            *str++ = '-';
        } else {
            *str++ = '+';
        }
        hours = iTimeZoneMinutes / 60;
        str = rtcFormatDigits2(str, hours);
        *str++ = ':';
        str = rtcFormatDigits2(str, iTimeZoneMinutes - hours * 60);
    }
    *str = '\0';
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine rtcFormatDigits2 - Address 0x00003948 */
static char *rtcFormatDigits2(char *str, s32 num)
{
    str[0] = (num / 10) % 10 + '0';
    str[1] = num % 10 + '0';
    return str + 2;
}

/* Subroutine rtcFormatDigits4 - Address 0x000039B0 */
static char *rtcFormatDigits4(char *str, s32 num)
{
    str[3] = num % 10 + '0';
    num /= 10;
    str[2] = num % 10 + '0';
    num /= 10;
    str[1] = num % 10 + '0';
    num /= 10;
    str[0] = num % 10 + '0';
    return str + 4;
}

/* Subroutine sceRtcFormatRFC2822LocalTime - Address 0x00003A70 */
s32 sceRtcFormatRFC2822LocalTime(char *pszDateTime, const u64 *pUtc)
{
    s32 ret;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(pszDateTime) || !pspK1PtrOk(pUtc)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = sceRtcFormatRFC2822(pszDateTime, pUtc, g_rtc.unk12 + g_rtc.unk8);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceRtcFormatRFC3339LocalTime - Address 0x00003AD8 */
s32 sceRtcFormatRFC3339LocalTime(char *pszDateTime, const u64 *pUtc)
{
    s32 ret;
    s32 oldK1 = pspShiftK1();

    if (!pspK1PtrOk(pszDateTime) || !pspK1PtrOk(pUtc)) {
        pspSetK1(oldK1);
        return SCE_ERROR_PRIV_REQUIRED;
    }
    ret = sceRtcFormatRFC3339(pszDateTime, pUtc, g_rtc.unk12 + g_rtc.unk8);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine rtcGetTimeOfDay - Address 0x00003B40 */
static s32 rtcGetTimeOfDay(SceRtcTimeval *tv, SceRtcTimezone *tz)
{
    pspTime date;
    u64 tick;

    sceRtcGetCurrentTick(&tick);
    sceRtcSetTick(&date, &tick);
    if (tv != NULL) {
        /* Only the time of the day, without the date */
        tv->tv_sec = date.hour * 3600 + date.minutes * 60 + date.seconds;
        tv->tv_usec = date.microseconds;
    }
    if (tz != NULL) {
        tz->tz_minuteswest = 0;
        tz->tz_dsttime = 0;
    }
    return 0;
}

/* Subroutine rtcRegisterFunctions - Address 0x00003BCC */
static s32 rtcRegisterFunctions(void)
{
    return sceKernelRegisterRtcFunc(rtcClock, rtcTime, rtcGetTimeOfDay, sceRtcGetCurrentSecureTick);
}

/* Subroutine rtcClock - Address 0x00003C04 */
static u32 rtcClock(void)
{
    u64 tick;

    sceRtcGetCurrentTick(&tick);
    return tick;
}

/* Subroutine rtcTime - Address 0x00003C24 */
static u32 rtcTime(u32 *time)
{
    pspTime date;
    u64 tick;
    u32 ret;

    sceRtcGetCurrentTick(&tick);
    sceRtcSetTick(&date, &tick);
    sceRtcGetTime_t(&date, &ret);
    if (time != NULL)
        *time = ret;
    return ret;
}
