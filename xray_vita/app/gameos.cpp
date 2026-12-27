// The game needs GameOS (github.com/shoui520/PSP2-GameOS), where it has more memory and a faster processor: see README.md. Started in the ordinary
// system it says so before anything is loaded: with GameOS there it offers the restart, without it only the way out. With "g_gameos_auto 1" in the
// settings it restarts without asking. The notices are the system's dialogs, which GameOS itself does not have: never call this there.
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/appmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/message_dialog.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

extern "C" {
struct gameos_request { uint32_t size, mode; char system[128], files[128]; };
int gameosLoaderBoot(const gameos_request*);  // 0: the restart is under way
int gameosLoaderCheckProfile(uint32_t profile);  // 1: installed
int gameosLoaderGetStatus(uint32_t* version);
int gameosLoaderWriteBootCfg(const char* program);
}
#define SAY(...) sceClibPrintf(__VA_ARGS__), sceClibPrintf("\n")  // the engine's log is not there yet

template <class F> static bool there(F* call) {  // the system writes "movw r12, number" over a call that exists
    const uint32_t first = *(const uint32_t*)(uintptr_t(call) & ~uintptr_t(1));
    return (first & 0x0ff0f000) == 0x0300c000;
}

bool xr_gameos_ready() {
    if (!there(gameosLoaderBoot) || !there(gameosLoaderCheckProfile) || !there(gameosLoaderGetStatus) || !there(gameosLoaderWriteBootCfg)) return false;
    uint32_t version = 0;
    const int status = gameosLoaderGetStatus(&version), profile = gameosLoaderCheckProfile(0);
    SAY("* GameOS is on this console: loader %d, version %08x, profile %d", status, unsigned(version), profile);
    return status >= 0 && profile == 1;
}

// The system's own dialog. two: "Yes" and "No", otherwise "OK". Returns 1 for the first button, 2 for anything else.
// Its form with labels of one's own always draws three buttons
static int ask(const char* text, bool two) {
    static bool drawing;
    if (!drawing) {  // the process ends after the last notice, so this never meets the game's own start of the GPU
        drawing = true;
        vglInitExtended(0, 960, 544, 4 << 20, SCE_GXM_MULTISAMPLE_NONE);
        vglWaitVblankStart(GL_TRUE);  // otherwise the picture tears
        glClearColor(0, 0, 0, 1);
    }
    SceMsgDialogUserMessageParam message;
    memset(&message, 0, sizeof message);
    message.buttonType = two ? SCE_MSG_DIALOG_BUTTON_TYPE_YESNO : SCE_MSG_DIALOG_BUTTON_TYPE_OK;
    message.msg = (const SceChar8*)text;
    SceMsgDialogParam p;
    sceMsgDialogParamInit(&p);
    p.mode = SCE_MSG_DIALOG_MODE_USER_MSG;
    p.userMsgParam = &message;
    const int began = sceMsgDialogInit(&p);
    if (began < 0) return SAY("! GameOS: no dialog, %08x", began), 2;
    while (sceMsgDialogGetStatus() == SCE_COMMON_DIALOG_STATUS_RUNNING) {
        glClear(GL_COLOR_BUFFER_BIT);
        vglSwapBuffers(GL_TRUE);
    }
    SceMsgDialogResult result;
    memset(&result, 0, sizeof result);
    sceMsgDialogGetResult(&result);
    sceMsgDialogTerm();
    SAY("* GameOS: result %d, button %d", int(result.result), int(result.buttonId));
    return result.result == 0 && result.buttonId == 1 ? 1 : 2;  // circle and the PS button close
}

static const char notice_found[] =
    "This game runs in GameOS. The console reboots for it, and again when you quit. "
    "GameOS has no Wi-Fi, USB or Bluetooth.\n\n"
    "Reboot now? \"No\" closes the game.";
static const char notice_missing[] =
    "This game needs GameOS, which is not installed on this console or not active.\n\n"
    "Install PSP2-GameOS (github.com/shoui520/PSP2-GameOS), then start the game again.";
static const char notice_failed[] = "GameOS did not start. Check its installation, then try again.";

static int restart(bool films) {  // comes back only if it failed
    char title[16] = "", program[64];
    sceAppMgrAppParamGetString(0, 12, title, sizeof title);  // the title's id
    if (strlen(title) != 9) return -1;
    snprintf(program, sizeof program, "ux0:app/%s/eboot.bin", title);
    static gameos_request r = {sizeof r, 1, "ur0:gameos/nsbl.bin", "ur0:gameos/boot_bundle.bin"};  // the default profile: 482 MiB, 1 of it contiguous
    // The video decoder needs more of that. "Venezia" is GameOS's profile for it: 457 MiB and 26 contiguous ones, which the GPU can use as well
    films = films && gameosLoaderCheckProfile(1) == 1;
    if (films) strcpy(r.files, "ur0:gameos/boot_bundle_venezia.bin");
    SAY("* GameOS: %s profile", films ? "Venezia" : "default");
    int done = gameosLoaderWriteBootCfg(program);
    sceIoSync("ux0:", 0);
    if (done >= 0) done = gameosLoaderBoot(&r);
    if (done >= 0) {  // the console restarts any moment
        SAY("* GameOS: restarting");
            sceKernelDelayThread(20 * 1000 * 1000);
    }
    SAY("! GameOS did not start: %08x", done);
    return done;
}

static void close_game() {
    SAY("* GameOS: the game is closed");
    sceKernelExitProcess(0);
}

// answer: 0 asks, 1 restarts without asking (the setting, or a test), 2 goes on without GameOS, 3 as if it were not installed, 4 only shows the question (tests),
// 5 like 1, but in the default profile. films: there are movies to be played
void xr_gameos_need(int answer, bool films) {
    if (answer == 5) answer = 1, films = false;
    if (answer == 2) return;
    if (answer == 4) ask(notice_found, true), close_game();
    if (answer == 3 || !xr_gameos_ready()) {
        ask(notice_missing, false);
        close_game();
    }
    if (!answer) answer = ask(notice_found, true);
    if (answer != 1) close_game();
    restart(films);
    ask(notice_failed, false);
    close_game();
}
