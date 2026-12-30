// Waits for the PS button and brings the app to the front. Exits when FLAG is removed.
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <orbis/Pad.h>
#include <orbis/SystemService.h>
#include "system.h"
#include "pads.h"
#include "playtime.h"

extern "C" int sceLncUtilSuspendApp(int app, int flag);
extern "C" int sceLncUtilGetAppId(const char *id);
extern "C" int sceLncUtilGetAppTitleId(int app, char *title);
#define SUSPEND_NEEDED 0x80940011 // a game is in front: the system wants it suspended before another big app opens

// what each launch answered, for FTP: /data/ps5launcher/ps.log
static void note(const char *what, int result) {
    mkdir(DATA_DIR, 0777);
    FILE *f = fopen(DATA_DIR "/ps.log", "a");
    if (!f) return;
    if (ftell(f) > 20000) f = freopen(DATA_DIR "/ps.log", "w", f);
    if (f) fprintf(f, "%lld %s 0x%08x\n", (long long)time(0), what, result), fclose(f);
}
int main() {
    initLanguage(LANGUAGE_FILE);
    if (jailbreak()) {
        sceSystemServiceRegisterDaemon();
        sceUserServiceInitialize(0);
        scePadInit();
        ((int (*)(int))scePadSetProcessPrivilege)(1); // lets the daemon see the PS button
        Pads pads; // PS on any signed-in controller opens the app
        int user = 0, idle = 0;
        auto reopen = [&] { // handles go stale after rest mode or a new login
            pads.reset();
            sceUserServiceGetForegroundUser(&user);
            pads.refresh(user);
        };
        reopen();
        bool ready = false;
        for (int h : pads.handle) ready = ready || h >= 0;
        notify(ready ? tr("Main menu pin is active", "Фиксация главного меню включена")
                     : tr("Daemon: pad error", "Служба: ошибка геймпада"));
        bool was = false, again = false;
        time_t pressed = 0;
        time_t last = time(0), beat = 0;
        PlayClock clock;
        while (access(FLAG, F_OK) == 0) {
            clock.tick();
            if (time(0) - last > 3) { // the clock jumped: the console was asleep
                sceKernelUsleep(2000000);
                reopen();
                was = again = false;
            }
            last = time(0);
            pads.refresh(user);
            OrbisPadData d = pads.read();
            if (d.connected) {
                idle = 0;
                if (last - beat >= 2) {
                    FILE *f = fopen(BEAT, "w");
                    if (f) fprintf(f, "%lld\n", (long long)last), fclose(f);
                    beat = last;
                }
            } else if (++idle >= 400) { // about two seconds without any controller
                idle = 0;
                reopen();
            }
            bool now = d.buttons & 0x10000; // PS button
            // one press is one launch: repeated calls restart the PS4 switch screen and the picture blinks
            if (now && !was && last - pressed >= 2) {
                pressed = last;
                // a game in front: suspend it ourselves first. Launching over it makes the PS4 ask
                // "the game will be suspended, continue?"; suspending first opens PS5Launcher without asking
                // A port (Blur, PES: no CUSA id) takes longer to be suspended than a PS4 game: launching
                // before it is done is what makes the PS4 ask. So: wait, and never launch while it says "suspend first".
                int game = sceSystemServiceGetAppIdOfBigApp(), self = sceLncUtilGetAppId(APP_ID);
                if (game > 0 && game != self) {
                    char title[16] = {0};
                    sceLncUtilGetAppTitleId(game, title);
                    note((std::string("in front ") + title).c_str(), game);
                    int s = sceLncUtilSuspendApp(game, 0);
                    note("suspend first", s);
                    if (s == 0 && strncmp(title, "CUSA", 4)) { // a port: wait until the system no longer has it in front
                        int waited = 0, big = game;
                        while (waited < 2000 && (big = sceSystemServiceGetAppIdOfBigApp()) == game) sceKernelUsleep(100000), waited += 100;
                        note("port in front after ms", waited), note("big app now", big);
                    }
                }
                int r = launch(APP_ID);
                note("press", r);
                for (int tries = 0; (unsigned)r == SUSPEND_NEEDED && tries < 3; tries++) { // still not suspended: again, slower
                    int game = sceSystemServiceGetAppIdOfBigApp();
                    int s = game > 0 ? sceLncUtilSuspendApp(game, 0) : -1;
                    note("suspend", s);
                    if (s != 0) break;
                    sceKernelUsleep(700000);
                    note("after suspend", r = launch(APP_ID));
                }
                if (r < 0 && (unsigned)r != SUSPEND_NEEDED) { // refused: we were probably in front, so retry once after the home screen appears
                    again = true;
                    FILE *f = fopen(GO_HOME, "w"); // tells the app to go back to the first title
                    if (f) fclose(f);
                }
            }
            if (again && !now) {
                sceKernelUsleep(700000);
                note("retry", launch(APP_ID));
                again = false;
            }
            was = now;
            sceKernelUsleep(5000);
        }
    } else notify(tr("Daemon: no access", "Служба: нет доступа"));
    sceSystemServiceLoadExec("exit", 0);
    return 0;
}
