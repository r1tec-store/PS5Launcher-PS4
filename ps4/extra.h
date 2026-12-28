// Recent order, PS4 settings, power, background wallpaper loading
#pragma once
#include <pthread.h>
#include <errno.h>
#include <signal.h>
#include <atomic>
#include <map>
#include "games.h"
#define RECENT DATA_DIR "/recent.txt"
#define ORDER_FILE DATA_DIR "/order.txt"     // custom order: one title id per line
#define ORDER_MODE DATA_DIR "/sort.txt" // "recent", "name" or "custom"
#define LIMIT12 DATA_DIR "/limit12" // there: at most 12 tiles on the home row

enum Order { BY_RECENT, BY_NAME, BY_CUSTOM };
static Order orderMode() {
    char word[16] = {0};
    FILE *f = fopen(ORDER_MODE, "r");
    if (f) {
        if (!fgets(word, sizeof(word), f)) word[0] = 0;
        fclose(f);
    }
    return !strncmp(word, "name", 4) ? BY_NAME : !strncmp(word, "custom", 6) ? BY_CUSTOM : BY_RECENT;
}
static bool setOrderMode(Order m) {
    FILE *f = fopen(ORDER_MODE, "w");
    if (!f) return false;
    bool ok = fputs(m == BY_NAME ? "name\n" : m == BY_CUSTOM ? "custom\n" : "recent\n", f) >= 0;
    return fclose(f) == 0 && ok;
}
static const char *orderLabel(Order m) {
    return m == BY_NAME ? tr("Order: A-Z", "Порядок: А-Я")
         : m == BY_CUSTOM ? tr("Order: Custom", "Порядок: свой")
                          : tr("Order: Recent", "Порядок: недавние");
}
static bool saveOrder(const std::vector<ui::Game> &games) { // write aside, then replace
    FILE *f = fopen(ORDER_FILE ".tmp", "w");
    if (!f) return false;
    bool ok = true;
    for (auto &g : games) ok = fprintf(f, "%s\n", g.id.c_str()) > 0 && ok;
    ok = fclose(f) == 0 && ok;
    return ok && rename(ORDER_FILE ".tmp", ORDER_FILE) == 0;
}
// newest of installed, last opened (the PS4's own record, read at start) and launched since: seconds since 1970
static std::map<std::string, long> freshness(const std::map<std::string, long> &system) {
    std::map<std::string, long> out = system;
    char line[64];
    FILE *f = fopen(RECENT, "r"); // "id<TAB>time" per launch; older lines have no time and the PS4's record covers them
    while (f && fgets(line, sizeof(line), f)) {
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = 0;
        long t = atol(tab + 1);
        long &best = out[line];
        if (t > best) best = t;
    }
    if (f) fclose(f);
    return out;
}
// recent: newly installed or opened first; custom: as saved, titles installed since then at the end; ties A-Z
static void sortTitles(std::vector<ui::Game> &games, const std::map<std::string, long> &fresh) { // fresh: freshness()
    std::stable_sort(games.begin(), games.end(), byName);
    Order mode = orderMode();
    if (mode == BY_NAME) return;
    if (mode == BY_RECENT) {
        auto at = [&](const ui::Game &g) { auto i = fresh.find(g.id); return i == fresh.end() ? 0L : i->second; };
        std::stable_sort(games.begin(), games.end(), [&](const ui::Game &a, const ui::Game &b) { return at(a) > at(b); });
        return;
    }
    std::map<std::string, int> rank;
    char line[64];
    int n = 0;
    FILE *f = fopen(ORDER_FILE, "r");
    while (f && fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!rank.count(line)) rank[line] = ++n;
    }
    if (f) fclose(f);
    std::stable_sort(games.begin(), games.end(), [&](const ui::Game &a, const ui::Game &b) {
        auto x = rank.find(a.id), y = rank.find(b.id);
        return (x == rank.end() ? 1 << 30 : x->second) < (y == rank.end() ? 1 << 30 : y->second);
    });
}
static void remember(const std::string &id) {
    FILE *f = fopen(RECENT, "a");
    if (f) fprintf(f, "%s\t%ld\n", id.c_str(), (long)::time(0)), fclose(f);
}
static void openSettings(int user, const char *uri = "pssettings:play?mode=settings") {
    const char *lib = "/system/common/lib/libSceShellUIUtil.sprx";
    int (*init)() = (int (*)())sym(lib, "sceShellUIUtilInitialize");
    int (*run)(const char *, void *) = (int (*)(const char *, void *))sym(lib, "sceShellUIUtilLaunchByUri");
    struct { uint32_t size, user; } p = {sizeof(p), (uint32_t)user};
    if (!init || !run) return notify(tr("Settings are not available", "Настройки недоступны"));
    init();
    int r = run(uri, &p);
    if (r < 0) notify(tr("Settings error", "Ошибка настроек"), r);
}
// the system's own power calls (libSceSystemStateMgr); a signal to SceSysCore (pid 1) only if one is missing:
// signals 1 (rest) and 30 (restart) made the console misbehave on a real PS4
enum { POWER_REST = 1, POWER_RESTART = 30, POWER_OFF = 31 };
static void power(int signal) {
    const char *lib = "/system/common/lib/libSceSystemStateMgr.sprx";
    const char *name = signal == POWER_REST ? "sceSystemStateMgrEnterStandby"
                     : signal == POWER_RESTART ? "sceSystemStateMgrReboot" : "sceSystemStateMgrTurnOff";
    if (signal == POWER_RESTART) { // sceSystemStateMgrReboot turned the console off on a real PS4
        sync();
        long r;
        unsigned char failed;
        asm volatile("syscall; setc %1" : "=a"(r), "=q"(failed) : "a"(55L), "D"(0L) // reboot(RB_AUTOBOOT): needs the jailbreak
                     : "rcx", "rdx", "rsi", "r8", "r9", "r10", "r11", "memory");
        return notify(tr("Restart error", "Ошибка перезагрузки"), (unsigned)r);
    }
    int (*call)() = (int (*)())sym(lib, name);
    int r = call ? call() : -1;
    if (call && r >= 0) return;
    if (!call || signal == POWER_OFF) { // no such function on this firmware
        if (kill(1, signal)) notify(tr("Power error", "Ошибка питания"), errno);
        return;
    }
    notify(tr("Power error", "Ошибка питания"), r);
}
extern "C" int sceLncUtilGetAppId(const char *id);
extern "C" int sceLncUtilKillApp(int app);
extern "C" int sceLncUtilGetAppTitleId(int app, char *title);
// title ids of the game (big app) and media app (mini app) the system has open
static std::map<std::string, int> systemApps() {
    std::map<std::string, int> out;
    for (int app : {sceSystemServiceGetAppIdOfBigApp(), sceSystemServiceGetAppIdOfMiniApp()}) {
        char title[32] = {0};
        if (app > 0 && sceLncUtilGetAppTitleId(app, title) == 0 && strcmp(title, APP_ID)) out[title] = app;
    }
    return out;
}
static std::set<std::string> findRunning(const std::vector<ui::Game> &a, const std::vector<ui::Game> &b) {
    std::set<std::string> out;
    for (auto &s : systemApps()) out.insert(s.first);
    for (auto *list : {&a, &b})
        for (auto &g : *list)
            if (sceLncUtilGetAppId(g.id.c_str()) > 0) out.insert(g.id);
    return out;
}
static void closeApp(const std::string &id) {
    int app = sceLncUtilGetAppId(id.c_str());
    std::map<std::string, int> open = systemApps();
    if (open.count(id)) app = open[id];
    if (app <= 0) return notify(tr("Close: this app is not running", "Приложение не запущено"), app);
    int r = sceSystemServiceKillApp(app, -1, 0, 0); // same call as the original Itemzflow
    if (r != 0) r = sceLncUtilKillApp(app);
    notify(r < 0 ? tr("Close error", "Ошибка закрытия") : tr("App closed", "Приложение закрыто"), r < 0 ? r : 0);
}
// closes a title without a pop-up and waits (5 s at most) until the system has let it go
static bool stopApp(const std::string &id) {
    std::map<std::string, int> open = systemApps();
    int app = open.count(id) ? open[id] : sceLncUtilGetAppId(id.c_str());
    if (app <= 0) return true;
    if (sceSystemServiceKillApp(app, -1, 0, 0) != 0 && sceLncUtilKillApp(app) < 0) return false;
    for (int i = 0; i < 50; i++) {
        if (sceLncUtilGetAppId(id.c_str()) <= 0 && !systemApps().count(id)) return true;
        sceKernelUsleep(100000);
    }
    return false;
}
struct Wallpaper { // decodes in a thread so scrolling never stalls
    std::atomic<int> state{0}; // 0 idle, 1 working, 2 ready
    std::string id, meta;
    uint32_t out[ui::W * ui::H];   // the still picture, the middle of "wide"
    uint32_t wide[ui::WW * ui::H]; // for the drift on the home screen
    bool moving = false;           // false: the title has no picture of its own, so nothing drifts
    static void *work(void *arg) {
        Wallpaper *w = (Wallpaper *)arg;
        uint32_t *img = image(w->meta + "/pic1.png", ui::WW, ui::H);
        if (!img) img = image(w->meta + "/pic0.png", ui::WW, ui::H);
        w->moving = img != 0;
        if (img) ui::composeWide(w->wide, img), ui::drift(w->out, w->wide, ui::PAN / 2.f);
        else ui::compose(w->out, 0);
        free(img);
        w->state = 2;
        return 0;
    }
    void request(const ui::Game &g) {
        id = g.id, meta = g.meta, state = 1;
        pthread_t t;
        if (pthread_create(&t, 0, work, this)) state = 0;
        else pthread_detach(t);
    }
};
