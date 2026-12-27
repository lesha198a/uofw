/* Copyright (C) 2011, 2012 The uOFW team
   See the file COPYING for copying permission.
*/

#include <stdarg.h>

#include <common_imp.h>

#include "sysmem_kdebug.h"
#include "sysmem_kernel.h"
#include "sysmem_sysclib.h"
#include "iofilemgr_kernel.h"
#include "threadman_kernel.h"

#define STDIN  0
#define STDOUT 1
#define STDERR 2

SceSSize _sceTtyProxyDevRead(SceIoIob *iob, void *buf, SceSize size);
SceSSize _sceTtyProxyDevWrite(SceIoIob *iob, const void *buf, SceSize size);
int _sceTtyProxyDevInit(SceIoDeviceEntry *dev);
int _sceTtyProxyDevExit(SceIoDeviceEntry *dev);
int _sceTtyProxyDevOpen(SceIoIob *iob, char *file, int flags, SceMode mode);
int _sceTtyProxyDevClose(SceIoIob *iob);
SceOff _sceTtyProxyDevLseek(SceIoIob *iob, SceOff ofs, int whence);
int _sceTtyProxyDevIoctl(SceIoIob *iob, int cmd, void *indata, SceSize inlen, void *outdata, SceSize outlen);

SceIoDeviceFunction g_TtyOps = // 6948
{
    _sceTtyProxyDevInit, // 0BE4
    _sceTtyProxyDevExit, // 0BEC
    _sceTtyProxyDevOpen, // 0BF4
    _sceTtyProxyDevClose, // 0C0C
    _sceTtyProxyDevRead, // 0980
    _sceTtyProxyDevWrite, // 0A74
    _sceTtyProxyDevLseek, // 0C24
    _sceTtyProxyDevIoctl, // 0C34
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL
};

SceIoDeviceTable g_TtyDevTbl = { "ttyproxy", 0x00000003, 0x00000001, "TTY2MsgPipe PROXY", &g_TtyOps }; // 69A0

SceUID g_stdin = -1; // 6AD0
SceUID g_stdout = -1; // 6AD4
SceUID g_stderr = -1; // 6AD8

int g_debugRead; // 6AF0

struct SceIoPipeList {
    SceUID id[3];
    SceSize size[3];
};
struct SceIoPipeList g_pipeList; // 6AF4

int g_linePos; // 6C34

int sceTtyProxyInit();
int stdoutReset(int flags, SceMode mode);
int _sceKernelRegisterStdPipe(int fd, SceUID id);

/* Subroutine StdioReInit - Address 0x00000000 */
int StdioReInit()
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    SceUID *fds[3];
    fds[0] = &g_stdin;
    fds[1] = &g_stdout;
    fds[2] = &g_stderr;
    // 0044
    int i;
    for (i = 0; i < 3; i++)
        *fds[i] = sceIoOpen("dummy_drv_iofile:", 3, 0x1FF);
    g_debugRead = 1;
    sceTtyProxyInit();
    return 0;
}

/* Subroutine StdioInit - Address 0x00000094 */
int StdioInit()
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    return StdioReInit();
}

/* Subroutine sceKernelStdin - Address 0x000000B0 */
int sceKernelStdin()
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    return g_stdin;
}

/* Subroutine sceKernelStdout - Address 0x000000BC */
int sceKernelStdout()
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    return g_stdout;
}

/* Subroutine sceKernelStderr - Address 0x000000C8 */
int sceKernelStderr()
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    return g_stderr;
}

/* Subroutine sceKernelStdoutReopen - Address 0x000000D4 */
int sceKernelStdoutReopen(const char *file, int flags, SceMode mode)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    if (g_stdout < 0)
        return 0x80020384;
    return sceIoReopen(file, flags, mode, g_stdout);
}

/* Subroutine sceKernelStderrReopen - Address 0x00000108 */
int sceKernelStderrReopen(const char *file, int flags, SceMode mode)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    if (g_stderr < 0)
        return 0x80020384;
    return sceIoReopen(file, flags, mode, g_stderr);
}

/* Subroutine sceKernelStdoutReset - Address 0x0000013C */
int sceKernelStdoutReset()
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    int ret = stdoutReset(3, 0x1FF);
    if (ret < 0)
        return ret;
    g_stdout = ret;
    return 0;
}

/* Subroutine sceKernelStderrReset - Address 0x0000016C */
int sceKernelStderrReset()
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    int ret = stdoutReset(3, 0x1FF);
    if (ret < 0)
        return ret;
    g_stderr = ret;
    return 0;
}

/* Subroutine stdoutReset - Address 0x0000019C */
int stdoutReset(int flags, SceMode mode)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    char openDummy = 0;
    if (sceKernelDipsw(58) == 1 && !sceKernelDipsw(59))
        openDummy = 1;
    else
        openDummy = 0;
    // 01CC
    if (openDummy)
    {  
        // 0214
        int ret = sceIoOpen("tty0:", flags, mode);
        if (ret >= 0)
            return ret;
    }
    // 01E8
    return sceIoOpen("dummy_drv_iofile:", flags, mode);
}

/* Subroutine printf_char - Address 0x00000244 */
void printf_char(void *ctx, int ch)
{   
    dbg_printf("Calling %s\n", __FUNCTION__);
    if (ch < 0x200) dbg_printf("print %c\n", ch);
    if (ch == 0x200) {
        *(short*)(ctx + 2) = 0;
        return;
    }
    if (ch == 0x201)
    {   
        // 031C
        short cnt = *(short*)(ctx + 2);
        if (cnt <= 0)
            return;

        if (sceKernelDipsw(59) == 1)
            sceKernelDebugWrite(*(short*)(ctx + 0), ctx + 4, *(short*)(ctx + 2));
        else
        {   
            int fd = *(short*)(ctx + 0);
            if (fd == STDOUT)
                fd = g_stdout;
            // 0348
            if (fd == STDERR)
                fd = g_stderr;
            // 0354
            sceIoWrite(fd, ctx + 4, *(short*)(ctx + 2));
        }
        return;
    }
    if (ch == '\n') {
        // 030C
        printf_char(ctx, '\r');
    }
    // 027C
    (*(short*)(ctx + 2))++;
    *(char*)(ctx + 3 + *(short*)(ctx + 2)) = ch;
    if (*(short*)(ctx + 2) == 128)
    {   
        int fd = *(short*)(ctx + 0);
        // 02AC
        if (sceKernelDipsw(59) == 1)
        {   
            // 02F8
            sceKernelDebugWrite(fd, ctx + 4, *(short*)(ctx + 2));
        }
        else
        {   
            if (fd == STDOUT)
                fd = g_stdout;
            // 02C8
            if (fd == STDERR)
                fd = g_stderr;
            // 02D4
            sceIoWrite(fd, ctx + 4, *(short*)(ctx + 2));
        }
        *(short*)(ctx + 2) = 0;
    }
}

/* Subroutine fdprintf - Address 0x0000038C */
int fdprintf(int fd, const char *fmt, ...)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    va_list ap;
    char sp[168];
    va_start(ap, fmt);
    *(short*)((int)sp + 0) = fd;
    *(short*)((int)sp + 2) = 0;
    int n = prnt(printf_char, sp, fmt, ap);
    va_end(ap);
    return n;
}

/* Subroutine printf - Address 0x000003DC */
int printf(const char *fmt, ...)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    va_list ap;
    char sp[164];
    va_start(ap, fmt);
    *(short*)((int)sp + 0) = STDOUT;
    *(short*)((int)sp + 2) = 0;
    int n = prnt(printf_char, sp, fmt, ap);
    va_end(ap);
    return n;
}

/* Subroutine fdputc - Address 0x00000434 */
int fdputc(int c, int fd)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    char str[1] = {c};
    if (str[0] == '\t')
    {
        // print tabulations, aligning the characters (a tabulation has a size of 8 spaces)
        // 0574
        if (sceKernelDipsw(59) == 1) {
            // 05E4
            sceKernelDebugWrite(fd, "        ", 8 - (g_linePos & 7));
        }
        else
        {
            if (fd == STDOUT)
                fd = g_stdout;
            // 0590
            if (fd == STDERR)
                fd = g_stderr;
            // 059C
            sceIoWrite(fd, "        ", 8 - (g_linePos & 7));
        }
        // 05C4
        g_linePos = (g_linePos & 0xFFFFFFF8) + 8;
    }
    else if (str[0] == '\n')
    {
        // 0504
        if (sceKernelDipsw(59) == 1)
            sceKernelDebugWrite(fd, "\r\n", 2);
        else
        {
            if (fd == STDOUT)
                fd = g_stdout;
            // 0520
            if (fd == STDERR)
                fd = g_stderr;
            // 052C
            sceIoWrite(fd, "\r\n", 2);
        }
        // 0544
        g_linePos = 0;
    }
    else
    {
        if ((look_ctype_table(c) & 0x97) != 0)
            g_linePos++;
        // 048C
        if (sceKernelDipsw(59) == 1) {
            // 04F0
            sceKernelDebugWrite(fd, str, 1);
        }
        else
        {
            if (fd == STDOUT)
                fd = g_stdout;
            // 04A8
            if (fd == STDERR)
                fd = g_stderr;
            // 04B4
            sceIoWrite(fd, str, 1);
        }
    }
    return c;
}

/* Subroutine fdgetc - Address 0x0000060C */
int fdgetc(int fd)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    u8 buf[1];
    int ret;
    if (g_debugRead == 0) {
        // 0660
        ret = sceKernelDebugRead(fd, buf, 1);
    }
    else {
        // 0638
        ret = sceIoRead((fd != STDIN ? fd : g_stdin), buf, 1);
    }
    // 0644
    return (ret == 1 ? buf[0] : -1);
}

/* Subroutine fdgets - Address 0x00000670 */
char *fdgets(char *s, int fd)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    char *end = s + 125;
    char *curS = s;
    for (;;)
    {
        char c = (char)fdgetc(fd);
        switch (c)
        {
        case '\026': // sync
            // 0808
            c = (char)fdgetc(fd);
            if (curS < end)
            {
                *(curS++) = c;
                if (sceKernelDebugEcho() != 0)
                    fdputc(c, (fd != STDIN ? fd : STDOUT));
            }
            else if (sceKernelDebugEcho() != 0)
                fdputc('\a', (fd != STDIN ? fd : STDOUT));
            break;
        case '\177': // DEL
        case '\b':
            // 0790
            // 0794
            if (s >= curS)
                break;
            curS--;
            if (sceKernelDebugEcho() != 0)
            {
                int realFd = (fd != STDIN ? fd : STDOUT);
                fdputc('\b', realFd);
                fdputc(' ' , realFd);
                fdputc('\b', realFd);
            }
            break;
        case -1:
            // 0740
            if (s == curS) {
                *curS = '\0';
                return NULL;
            }
            /* FALLTHRU */
        case '\n':
            /* FALLTHRU */
        case '\r':
            // 0748
            if (sceKernelDebugEcho() != 0)
                fdputc('\n', (fd != STDIN ? fd : STDOUT));
            *curS = '\0';
            return s;
        case '\t':
            c = ' ';
            /* FALLTHRU */
        default:
            // 06DC
            if ((look_ctype_table(c) & 0x97) != 0 && curS < end)
            {
                *(curS++) = c;
                if (sceKernelDebugEcho() != 0)
                    fdputc(c, (fd != STDIN ? fd : STDOUT));
            }
            else if (sceKernelDebugEcho() != 0)
                fdputc('\a', (fd != STDIN ? fd : STDOUT));
            break;
        }
    }
}

/* Subroutine putchar - Address 0x00000824 */
int putchar(int c)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    return fdputc(c, STDOUT);
}

/* Subroutine fdputs - Address 0x00000840 */
int fdputs(const char *s, int fd)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    char c;
    if (s == NULL) // 089C
        s = "<NULL>";
    // 085C, 0880
    while ((c = *(s++)) != '\0')
        fdputc(c, fd);
    return 0;
}

/* Subroutine puts - Address 0x000008A8 */
int puts(const char *s)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    char c;
    if (s == NULL) // 089C
        s = "<NULL>";
    // 085C, 0880
    while ((c = *(s++)) != '\0')
        fdputc(c, STDOUT);
    return 0;
}

/* Subroutine getchar - Address 0x00000904 */
int getchar(void)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    return fdgetc(STDIN);
}

/* Subroutine gets - Address 0x00000920 */
char *gets(char *s)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    return fdgets(s, STDIN);
}

/* Subroutine sceKernelStdioRead - Address 0x0000093C */
int sceKernelStdioRead()
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    return SCE_ERROR_KERNEL_ERROR;
}

/* Subroutine sceKernelStdioLseek - Address 0x00000948 */
int sceKernelStdioLseek()
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    return SCE_ERROR_KERNEL_ERROR;
}

/* Subroutine sceKernelStdioSendChar - Address 0x00000954 */
void sceKernelStdioSendChar()
{
    dbg_printf("Calling %s\n", __FUNCTION__);
}

/* Subroutine sceKernelStdioWrite - Address 0x0000095C */
int sceKernelStdioWrite()
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    return SCE_ERROR_KERNEL_ERROR;
}

/* Subroutine sceKernelStdioClose - Address 0x00000968 */
int sceKernelStdioClose()
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    return SCE_ERROR_KERNEL_ERROR;
}

/* Subroutine sceKernelStdioOpen - Address 0x00000974 */
int sceKernelStdioOpen()
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    return SCE_ERROR_KERNEL_ERROR;
}

/* Subroutine _sceTtyProxyDevRead - Address 0x00000980 */
SceSSize _sceTtyProxyDevRead(SceIoIob *iob, void *buf, SceSize size)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    SceSize cnt;
    int oldK1 = pspShiftK1();
    int count = 0;
    int k1 = 0;
    if (sceIoGetIobUserLevel(iob) != 8)
        k1 = 24;
    // 09D0
    pspSetK1(k1);
    SceSize size2 = g_pipeList.size[iob->i_unit];
    SceUID id = g_pipeList.id[iob->i_unit];
    SceSize min;
    // 09F8
    do
    {
        min = size2;
        if (size2 >= size)
            min = size;
        int ret = sceKernelReceiveMsgPipe(id, buf, min, 1, &cnt, 0);
        if (ret < 0) {
            pspSetK1(oldK1);
            return ret;
        }
        size -= cnt;
        buf += cnt;
        count += cnt;
    } while (cnt >= min && size != 0);
    pspSetK1(oldK1);
    return count;
}

/* Subroutine _sceTtyProxyDevWrite - Address 0x00000A74 */
SceSSize _sceTtyProxyDevWrite(SceIoIob *iob, const void *buf, SceSize size)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    int oldK1 = pspShiftK1();
    int count = 0;
    int curCnt;
    int k1 = 0;
    if (sceIoGetIobUserLevel(iob) != 8)
        k1 = 24;
    // 0AC4
    pspSetK1(k1);
    SceSize size2 = g_pipeList.size[iob->i_unit];
    SceUID id = g_pipeList.id[iob->i_unit];
    // 0AE8
    do
    {
        int minSize = size2;
        if (size2 >= size)
            minSize = size;
        int ret = sceKernelSendMsgPipe(id, (void*)buf, minSize, 0, &curCnt, 0);
        if (ret < 0) {
            pspSetK1(oldK1);
            return ret;
        }
        size -= curCnt;
        count += curCnt;
        buf += curCnt;
    } while (size != 0);
    pspSetK1(oldK1);
    return count;
}

/* Subroutine sceTtyProxyInit - Address 0x00000B58 */
int sceTtyProxyInit()
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    sceIoAddDrv(&g_TtyDevTbl);
    return 0;
}

/* Subroutine sceKernelRegisterStdoutPipe - Address 0x00000B7C */
int sceKernelRegisterStdoutPipe(SceUID id)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    int oldK1 = pspShiftK1();
    int ret = _sceKernelRegisterStdPipe(STDOUT, id);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine sceKernelRegisterStderrPipe - Address 0x00000BB0 */
int sceKernelRegisterStderrPipe(SceUID id)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    int oldK1 = pspShiftK1();
    int ret = _sceKernelRegisterStdPipe(STDERR, id);
    pspSetK1(oldK1);
    return ret;
}

/* Subroutine _sceTtyProxyDevInit - Address 0x00000BE4 */
int _sceTtyProxyDevInit(SceIoDeviceEntry *dev __attribute__((unused)))
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    return 0;
}

/* Subroutine _sceTtyProxyDevExit - Address 0x00000BEC */
int _sceTtyProxyDevExit(SceIoDeviceEntry *dev __attribute__((unused)))
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    return 0;
}

/* Subroutine _sceTtyProxyDevOpen - Address 0x00000BF4 */
int _sceTtyProxyDevOpen(SceIoIob *iob, char *file __attribute__((unused)), int flags __attribute__((unused)), SceMode mode __attribute__((unused)))
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    if (iob->i_unit < 3)
        return 0;
    return 0x80010006;
}

/* Subroutine _sceTtyProxyDevClose - Address 0x00000C0C */
int _sceTtyProxyDevClose(SceIoIob *iob)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    if (iob->i_unit < 3)
        return 0;
    return 0x80010006;
}

/* Subroutine _sceTtyProxyDevLseek - Address 0x00000C24 */
SceOff _sceTtyProxyDevLseek(SceIoIob *iob __attribute__((unused)), SceOff ofs __attribute__((unused)),
                             int whence __attribute__((unused)))
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    return SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR;
}

/* Subroutine _sceTtyProxyDevIoctl - Address 0x00000C34 */
int _sceTtyProxyDevIoctl(SceIoIob *iob, int cmd, void *indata __attribute__((unused)), SceSize inlen __attribute__((unused)), void *outdata __attribute__((unused)), SceSize outlen __attribute__((unused)))
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    if (cmd != 0x00134002)
        return SCE_ERROR_KERNEL_INVALID_ARGUMENT;
    int oldK1 = pspShiftK1();
    int k1 = 24;
    if (sceIoGetIobUserLevel(iob) == 8)
        k1 = 0;
    pspSetK1(k1);
    sceKernelCancelMsgPipe(g_pipeList.id[iob->i_unit], 0, 0);
    pspSetK1(oldK1);
    return 0;
}

/* Subroutine _sceKernelRegisterStdPipe - Address 0x00000CBC */
int _sceKernelRegisterStdPipe(int fd, SceUID id)
{
    dbg_printf("Calling %s\n", __FUNCTION__);
    if (id < 0)
    {  
        // 0DD8
        g_pipeList.id[fd] = -1;
        g_pipeList.size[fd] = 0;
        if (fd == STDOUT) {
            // 0E1C
            return sceKernelStdoutReset();
        }
        else if (fd == STDERR)
            return sceKernelStderrReset();
        return 0;
    }
    if (sceKernelGetThreadmanIdType(id) != SCE_KERNEL_TMID_Mpipe)
        return SCE_ERROR_KERNEL_ILLEGAL_ARGUMENT;
    SceSysmemUidCB *blk;
    if (sceKernelGetUIDcontrolBlock(id, &blk) != 0)
        return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION;
    if (pspK1IsUserMode() && (blk->attr & 2) == 0)
        return SCE_ERROR_KERNEL_ILLEGAL_PERMISSION;
    SceKernelMppInfo mpp;
    mpp.size = 56;
    int ret = sceKernelReferMsgPipeStatus(id, &mpp);
    if (ret < 0)
        return ret;
    if (fd == STDOUT) {
        // 0DB8
        ret = sceKernelStdoutReopen("ttyproxy1:", 2, 0x1FF);
    }
    else if (fd == STDERR) {
        // 0DA0
        ret = sceKernelStderrReopen("ttyproxy2:", 2, 0x1FF);
    }
    // 0D58
    if (ret < 0)
        return ret;
    g_pipeList.size[fd] = mpp.bufSize;
    g_pipeList.id[fd] = id;
    return 0;
}

