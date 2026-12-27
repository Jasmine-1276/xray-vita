// Copies the folders host0:/xray and host0:/xray_game to ux0:data/, skipping files that are there already
// with the same size. Run it over USB with the DECI4p tools; not needed if you copy the
// files with VitaShell.
#include <psp2/io/devctl.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include <string.h>

static char buffer[512 * 1024];
static int copied, skipped, failed;
static long long bytes;

static void copy_file(const char *from, const char *to, SceOff size) {
    SceIoStat stat;
    if (strcmp(strrchr(from, '/'), "/tour.txt") && strcmp(strrchr(from, '/'), "/fsgame.ltx") &&
        sceIoGetstat(to, &stat) >= 0 && stat.st_size == size) {
        ++skipped;
        return;
    }
    SceUID in = sceIoOpen(from, SCE_O_RDONLY, 0), out = sceIoOpen(to, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    SceOff done = 0;
    int n = -1;
    if (in >= 0 && out >= 0)
        for (;;) {
            // A reply is 40 bytes longer than the data in it. The link hangs if it ends on a full 512-byte
            // USB packet (usbipd loses the empty packet that should follow), so such a read is split.
            SceOff want = size - done < (SceOff)sizeof buffer ? size - done : (SceOff)sizeof buffer;
            if (want > 1 && (want + 40) % 512 == 0) --want;
            if (want <= 0 || (n = sceIoRead(in, buffer, want)) <= 0) break;
            if (sceIoWrite(out, buffer, n) != n) break;
            done += n;
            if (done / (64 << 20) != (done - n) / (64 << 20)) sceClibPrintf("[push] %s: %d of %d MB\n", to, (int)(done >> 20), (int)(size >> 20));
        }
    if (in >= 0) sceIoClose(in);
    if (out >= 0) sceIoClose(out);
    if (done != size) {
        ++failed;
        sceClibPrintf("[push] FAILED %s: 0x%08x 0x%08x, %d of %d bytes\n", to, in, out, (int)done, (int)size);
        return;
    }
    ++copied;
    bytes += size;
    if (copied % 25 == 0) sceClibPrintf("[push] %d files, %d KB\n", copied, (int)(bytes / 1024));
}

static void copy_tree(const char *from, const char *to) {
    SceUID dir = sceIoDopen(from);
    if (dir < 0) {
        ++failed;
        sceClibPrintf("[push] cannot open %s: 0x%08x\n", from, dir);
        return;
    }
    sceIoMkdir(to, 0777);
    SceIoDirent entry;
    memset(&entry, 0, sizeof entry);
    while (sceIoDread(dir, &entry) > 0) {
        char a[512], b[512];
        if (!strcmp(entry.d_name, ".") || !strcmp(entry.d_name, "..")) continue;
        snprintf(a, sizeof a, "%s/%s", from, entry.d_name);
        snprintf(b, sizeof b, "%s/%s", to, entry.d_name);
        if (SCE_S_ISDIR(entry.d_stat.st_mode)) copy_tree(a, b);
        else copy_file(a, b, entry.d_stat.st_size);
        memset(&entry, 0, sizeof entry);
    }
    sceIoDclose(dir);
}

int main(void) {
    const unsigned start = sceKernelGetProcessTimeLow();
    sceIoMkdir("ux0:data", 0777);
    SceIoDevInfo card;
    if (sceIoDevctl("ux0:", 0x3001, 0, 0, &card, sizeof card) >= 0) sceClibPrintf("[push] %d MB free on ux0:\n", (int)(card.free_size >> 20));
    const char *folders[][2] = {{"host0:/xray", "ux0:data/xray"}, {"host0:/xray_game", "ux0:data/xray_game"}};
    for (int i = 0; i < 2; ++i) {
        SceIoStat stat;
        if (sceIoGetstat(folders[i][0], &stat) >= 0) copy_tree(folders[i][0], folders[i][1]);
    }
    sceClibPrintf("[push] finished: %d copied (%d KB), %d already there, %d failed, %u s\n", copied, (int)(bytes / 1024), skipped,
                  failed, (sceKernelGetProcessTimeLow() - start) / 1000000);
    sceKernelExitProcess(failed != 0);
    return 0;
}
