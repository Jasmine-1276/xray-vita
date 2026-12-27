// open_test.c : opens the archives a few at a time and waits, to see from outside what open files cost the kernel (retail_vita.sh word memory)
#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
int _newlib_heap_size_user = 1 << 20;
static char buffer[65536];
int main() {
    static const char names[] = "0123456789abcdefghijk";
    int files[24], n = 0;
    sceClibPrintf("[open] started\n");
    sceKernelDelayThread(4000000);
    for (int i = 0; names[i]; ++i) {
        char path[64];
        sceClibSnprintf(path, sizeof path, "ux0:data/xray_game/gamedata.db%c", names[i]);
        files[n] = sceIoOpen(path, SCE_O_RDONLY, 0);
        const int got = files[n] < 0 ? 0 : sceIoRead(files[n], buffer, sizeof buffer);
        sceClibPrintf("[open] %s: 0x%08x, read %d\n", path, files[n], got);
        if (files[n] >= 0) ++n;
        if (i % 5 == 4) sceKernelDelayThread(4000000);
    }
    sceKernelDelayThread(3000000);
    while (n) sceIoClose(files[--n]);
    sceClibPrintf("[open] closed\n");
    sceKernelDelayThread(4000000);
    sceClibPrintf("[open] ends\n");
    sceKernelExitProcess(0);
    return 0;
}
