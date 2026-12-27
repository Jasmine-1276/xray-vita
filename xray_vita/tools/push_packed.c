// Unpacks host0:/packed/NAME.gz to ux0:data/xray_game/NAME, with the DECI4p tools (cable or vita_wifi). host0:/packed/list.txt: a line "NAME SIZE" for each file.
// A file that is there already with that size is skipped, so a broken run goes on where it stopped: a file gets its name only when it is complete.
// If the list begins with "wifi PORT TOKEN", the files come over a connection of their own, several times as fast as through vita_wifi:
// the computer (scripts/packed_send.py) connects to PORT and must begin with the TOKEN. It gets "NAME\n" and answers with the size (8 bytes) and the file.
// One thread reads from the computer while the other unpacks and writes.
#include <psp2/io/devctl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/power.h>
#include <psp2/sysmodule.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>

#ifndef LIST  // others for a test in the emulator
#define LIST "host0:/packed/list.txt"
#define FOLDER "ux0:data/xray_game/"
#endif
#define PIECE (256 * 1024)
#define PIECES 8
__attribute__((used)) static const char room[4096] = {1};  // vita-elf-create fails when the code ends just before the data
static unsigned char piece[PIECES][PIECE], out[1024 * 1024];
static int filled[PIECES];
static SceUID empty, full;
static char from[256], token[80];
static int port, listener = -1, link_ = -1;

static int take(void *to, int n) {  // exactly n bytes, or less when the connection broke
    int got = 0;
    while (got < n) {
        const int r = sceNetRecv(link_, (char *)to + got, n - got, 0);
        if (r <= 0) break;
        got += r;
    }
    return got;
}
static void hang_up(void) {
    if (link_ >= 0) sceNetSocketClose(link_);
    link_ = -1;
}
static int connected(void) {  // waits for the computer
    static char memory[1024 * 1024];
    int size = 512 * 1024, yes = 1, wait = 60 * 1000 * 1000;
    if (listener < 0) {
        SceNetInitParam init = {memory, sizeof memory, 0};
        SceNetSockaddrIn at = {0};
        sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
        sceNetInit(&init);  // fails when it was done before
        listener = sceNetSocket("push", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
        sceNetSetsockopt(listener, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &yes, sizeof yes);
        sceNetSetsockopt(listener, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVBUF, &size, sizeof size);
        sceNetSetsockopt(listener, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &wait, sizeof wait);
        at.sin_len = sizeof at;
        at.sin_family = SCE_NET_AF_INET;
        at.sin_port = sceNetHtons(port);
        const int b = sceNetBind(listener, (SceNetSockaddr *)&at, sizeof at), l = sceNetListen(listener, 1);
        sceClibPrintf("[push] waiting for the computer at port %d (%08x %08x %08x)\n", port, listener, b, l);
        if (listener < 0 || b < 0 || l < 0) return 0;
    }
    for (int i = 0; link_ < 0 && i < 20; ++i) {
        char said[sizeof token] = {0};
        SceNetSockaddrIn who;
        unsigned n = sizeof who;
        link_ = sceNetAccept(listener, (SceNetSockaddr *)&who, &n);
        if (link_ < 0) {
            sceKernelDelayThread(500 * 1000);
            continue;
        }
        sceNetSetsockopt(link_, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &wait, sizeof wait);
        const int length = strlen(token);
        if (take(said, length) != length || memcmp(said, token, length)) hang_up();
    }
    return link_ >= 0;
}
static int wifi_reader(SceSize n, void *p) {
    long long size = -1, done = 0;
    char line[260];
    const int length = snprintf(line, sizeof line, "%s\n", from);
    if (connected() && sceNetSend(link_, line, length, 0) == length && take(&size, 8) != 8) size = -1;
    for (int i = 0;; i = (i + 1) % PIECES) {
        sceKernelWaitSema(empty, 1, 0);
        const int want = size - done < PIECE ? (int)(size - done) : PIECE, got = size < 0 ? -1 : want > 0 ? take(piece[i], want) : 0;
        filled[i] = got == want ? got : -1;
        if (got > 0) done += got;
        sceKernelSignalSema(full, 1);
        if (got <= 0 || got != want) break;
    }
    if (size < 0 || done != size) hang_up();
    return sceKernelExitDeleteThread(0);
}

static int reader(SceSize n, void *p) {
    SceUID in = sceIoOpen(from, SCE_O_RDONLY, 0);
    SceOff size = in < 0 ? 0 : sceIoLseek(in, 0, SCE_SEEK_END), done = 0;
    if (in >= 0) sceIoLseek(in, 0, SCE_SEEK_SET);
    for (int i = 0;; i = (i + 1) % PIECES) {
        sceKernelWaitSema(empty, 1, 0);
        // See push_data.c: a reply must not end on a full 512-byte packet
        SceOff want = size - done < PIECE ? size - done : PIECE;
        if (want > 1 && (want + 40) % 512 == 0) --want;
        int got = in < 0 ? in : want > 0 ? sceIoRead(in, piece[i], want) : 0;
        filled[i] = got;
        if (got > 0) done += got;
        sceKernelSignalSema(full, 1);
        if (got <= 0) break;
    }
    if (in >= 0) sceIoClose(in);
    return sceKernelExitDeleteThread(0);
}

static int unpack(const char *name, long long size) {
    char to[256], part[270];
    SceIoStat stat;
    snprintf(from, sizeof from, port ? "%s" : "host0:/packed/%s.gz", name);
    snprintf(to, sizeof to, FOLDER "%s", name);
    snprintf(part, sizeof part, "%s.part", to);
    if (sceIoGetstat(to, &stat) >= 0 && stat.st_size == size) return 0;
    empty = sceKernelCreateSema("empty", 0, PIECES, PIECES, 0);
    full = sceKernelCreateSema("full", 0, 0, PIECES, 0);
    const SceUID thread = sceKernelCreateThread("reader", port ? wifi_reader : reader, 0x10000100, 0x4000, 0, 0, 0), file = sceIoOpen(part, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    z_stream z;
    memset(&z, 0, sizeof z);
    int state = inflateInit2(&z, 31), n = 0, bad = file < 0 ? file : 0;
    long long written = 0, said = 0;
    z.next_out = out;
    z.avail_out = sizeof out;
    sceKernelStartThread(thread, 0, 0);
    for (int i = 0;; i = (i + 1) % PIECES) {
        sceKernelWaitSema(full, 1, 0);
        n = filled[i];
        if (n <= 0) break;
        z.next_in = piece[i];
        z.avail_in = n;
        while (!bad && state == Z_OK && z.avail_in) {
            state = inflate(&z, Z_NO_FLUSH);
            if (!z.avail_out || state == Z_STREAM_END) {
                const int ready = sizeof out - z.avail_out;
                if (sceIoWrite(file, out, ready) != ready) bad = -1;
                written += ready;
                z.next_out = out;
                z.avail_out = sizeof out;
            }
        }
        if (written - said >= 32 << 20) said = written, sceClibPrintf("[push] %s: %d of %d MB\n", name, (int)(written >> 20), (int)(size >> 20)), sceKernelPowerTick(0);
        sceKernelSignalSema(empty, 1);
    }
    inflateEnd(&z);
    if (file >= 0 && sceIoClose(file) < 0) bad = -2;
    sceKernelWaitThreadEnd(thread, 0, 0);
    sceKernelDeleteSema(empty);
    sceKernelDeleteSema(full);
    // inflate has compared the sum at the end of the file
    if (!bad && state == Z_STREAM_END && written == size) {
        sceIoRemove(to);
        if (sceIoRename(part, to) >= 0) return 1;
    }
    sceClibPrintf("[push] FAILED %s: file %08x, zlib %d, read %08x, %d of %d bytes\n", name, bad, state, n, (int)written, (int)size);
    sceIoRemove(part);
    return -1;
}

int main(void) {
    static char list[8192];
    const SceInt64 start = sceKernelGetProcessTimeWide();
    SceIoDevInfo card;
    int copied = 0, there = 0, failed = 0;
    if (sceIoDevctl("ux0:", 0x3001, 0, 0, &card, sizeof card) >= 0) sceClibPrintf("[push] %d MB free on ux0:\n", (int)(card.free_size >> 20));
    const SceUID f = sceIoOpen(LIST, SCE_O_RDONLY, 0);
    if (f < 0 || sceIoRead(f, list, sizeof list - 1) <= 0) sceClibPrintf("[push] FAILED no list: %08x\n", f), failed = 1;
    if (f >= 0) sceIoClose(f);
    scePowerSetArmClockFrequency(444);
    if (sscanf(list, "wifi %d %79s", &port, token) != 2) port = 0;
    for (char *line = strtok(list, "\n"); line; line = strtok(0, "\n")) {
        char name[128];
        long long size;
        if (sscanf(line, "%127s %lld", name, &size) != 2 || !strcmp(name, "wifi")) continue;
        int r = unpack(name, size);
        for (int again = 0; r < 0 && port && again < 5; ++again) r = unpack(name, size);
        r < 0 ? ++failed : r ? ++copied : ++there;
        sceClibPrintf("[push] %s: %s, %d s\n", name, r < 0 ? "FAILED" : r ? "copied" : "already there", (int)((sceKernelGetProcessTimeWide() - start) / 1000000));
    }
    sceClibPrintf("[push] finished: %d copied, %d already there, %d failed, %d s\n", copied, there, failed, (int)((sceKernelGetProcessTimeWide() - start) / 1000000));
    sceKernelExitProcess(failed != 0);
    return 0;
}
