#include <errno.h>
#include <sstream>
#include <orbis/Sysmodule.h>
#include <orbis/SystemService.h>
#include <orbis/Pad.h>
#include "graphics.h"
#include "menu.h"
#include "extra.h"
#include "details.h"
#include "dash.h"
#include "sfx.h"
#include "theme.h"
#include "folders.h"
#include "library.h"
#include "appdb.h"
#include "notices.h"
#include "patches.h"
#include "hen.h"
#include "clock.h"
#include "update.h"
#include "favorites.h"
#include "pads.h"
#include "autorun.h"
#include "playtime.h"

std::stringstream debugLogStream; // used by the SDK graphics code

static void die(const char *msg) {
    sceKernelDebugOutText(0, msg);
    for (;;) sceKernelUsleep(1000000);
}

// what the app has done since it started, for FTP: /data/ps5launcher/app.log
static void step(const char *what) {
    static uint64_t from = sceKernelGetProcessTime();
    mkdir(DATA_DIR, 0777);
    FILE *f = fopen(DATA_DIR "/app.log", "a");
    if (!f) return;
    if (ftell(f) > 20000) f = freopen(DATA_DIR "/app.log", "w", f);
    if (!f) return;
    fprintf(f, "%lld +%llus %s\n", (long long)::time(0), (unsigned long long)((sceKernelGetProcessTime() - from) / 1000000), what);
    fflush(f), fsync(fileno(f)), fclose(f);
}

// menu actions
enum Act { CANCEL, CLOSE_APP, INFO, RENAME, DELETE, DELETE_YES, NEW_FOLDER, PICK, RENAME_FOLDER, DELETE_FOLDER, DELETE_FOLDER_YES,
           TAKE_OUT, FAVORITE, UNFAVORITE, PATCHES, REDIRECT, PS4_SETTINGS, REST, OFF, RESTART, OFF_YES, RESTART_YES, SOUND, THEMES, AUTOSTART, SWITCH_TAB, REORDER, ORDER, ADD_TO_FOLDER, INTO_FOLDER, INTO_NEW_FOLDER, RESUME, LIMIT, IMPORT_FOLDERS, NOTICES, DEL_NOTICE, DEL_PICKED, DEL_ALL, DEL_ALL_YES, LANGUAGE };
typedef std::vector<std::pair<std::string, Act>> Menu;

static bool isFolder(const std::string &id) { return !id.compare(0, 2, "F:"); }
static std::string cleanName(std::string s) { // names are stored one per line, tab separated
    for (auto &c : s)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

int main() {
    initLanguage(LANGUAGE_FILE);
    if (sceSysmoduleLoadModule(ORBIS_SYSMODULE_FREETYPE_OL) < 0) die("freetype\n");
    Scene2D *scene = new Scene2D(1920, 1080, 4);
    if (!scene->Init(0x4000000, 2)) die("video\n");
    FT_Face face;
    if (!scene->InitFont(&face, "/app0/assets/fonts/default.ttf", 32)) die("font\n");
    sceUserServiceInitialize(0);
    int user = 0;
    sceUserServiceGetInitialUser(&user);
    scePadInit();
    static Pads pads; // every signed-in user's controller
    pads.refresh(user);
    pads.active = user;

    sceSysmoduleLoadModule(ORBIS_SYSMODULE_IME_DIALOG);
    std::vector<ui::Game> all, games; // everything installed / the tiles on screen
    std::set<std::string> apps;       // ids in "all" that are apps, not games
    std::vector<Folder> folders;     // read after the jailbreak: /user is closed until then
    Favorites favorites;     // shown on the arc (focus 12)
    std::vector<int> counts;          // per tile: -1, or the number of items in a folder
    int tab = 0, opened = -1;         // index of the open folder
    sceCommonDialogInitialize();
    art::load("/app0/assets/trophies/"); // before the jailbreak changes what /app0 means
    sfx::start("/app0/assets/sounds/");
    bool root = jailbreak();
    if (root) sfx::loadSetting();
    if (root) step("start: access ok");
    std::set<std::string> running, found; // open apps; "found" is the check in progress
    std::map<std::string, int> open;
    size_t checking = 0;
    bool scanning = false;
    uint64_t checked = 0;
    if (root) lncReady();
    static Library lib;  // the Library page (page 6)
    std::map<std::string, long> fresh; // per title: newest of installed and last opened (see freshness)
    std::vector<Notice> notices;        // the PS4's notifications, newest first (page 7)
    long noticeSeen = 0, noticeDots = 0, newestNotice = -1; // opened up to / marked new on the page / newest so far
    uint64_t noticeAt = 0, bannerUntil = 0;
    Notice banner;
    std::set<long> noticeHidden, noticePicked; // deleted in PS5Launcher / ticked on the page
    int noticeRow = 0;
    if (root) {
        all = loadGames();
        folders = loadFolders();
        favorites = loadFavorites();
        applyNames(all);
        fresh = freshness(readAppDb(user).fresh);
        sortTitles(all, fresh);
        lib.loadSorts();
        noticeSeen = noticesSeen();
        noticeHidden = deletedNotices();
        std::map<std::string, bool> sections = loadSections(); // the user moved these to the other tab
        for (auto &g : all) {
            auto own = sections.find(g.id);
            if (own != sections.end() ? own->second : isApp(g)) apps.insert(g.id);
        }
    }
    const char *hen = activeHen();
    ui::logo = henLogo(hen);
    bool redirect = root && access(FLAG, F_OK) == 0;
    std::string status = !root ? tr("Jailbreak failed: enable GoldHEN and restart the app",
                                    "Нет доступа: включите GoldHEN и перезапустите приложение")
                               : "";
    int page = 0; // 0 home, 1 information, 2 trophies, 3 all games, 4 one game from that list
    int libRow = 0, libTop = 0;
    Details libDetails;
    ui::Game libGame = {"", "", "", 0};
    bool menuAtDots = false, connected = false;
    int padCount = 0;
    static TotalsLoader totalsLoader;
    Totals totals;
    bool totalsReady = false;
    float dash = 0; // widgets: 0 hidden, 1 in place; focus 11
    int back = 9;   // where "up" returns from the widgets
    float favUp = 0, favPos = 0, favSpeed = 0; // arc: 0 hidden, 1 in place; what is in the middle
    int favSel = 0, favBack = 0;               // favSel only grows or shrinks: the row is a wheel
    std::map<std::string, Details> cache;
    static DetailsLoader loader;
    static UpdateCheck update;
    std::string updateInfo; // line in the settings menu
    uint64_t updateAt = 0;  // when to ask GitHub next
    bool patching = false; // GoldHEN patch menu
    std::vector<Patch> patches;
    int patchRow = 0;
    ui::Game patchGame = {"", "", "", 0};
    std::string patchVersion, patchError;
    std::string shownId;
    int fade = 0;
    int scroll = 0;
    Details details;
    int focus = 0, item = -1; // item >= 0: menu is open
    Menu rows;
    bool powerMenu = false;
    std::string target;       // id of the tile the menu was opened for
    bool picking = false;     // folder contents screen
    std::set<std::string> chosen;
    int pickFolder = -1, pickRow = 0, pickTop = 0;
    bool moving = false;      // reordering: left/right carry the selected tile
    bool center = false;      // the popup menu is the Control Center: a bar along the bottom, left/right
    if (root) step("games loaded; PS button next");
    if (root) ensurePin(); // on by default; the daemon does not survive a reboot
    if (root) step("PS button done");
    redirect = root && access(FLAG, F_OK) == 0;
    bool autostart = root && access(AUTOSTART_OFF, F_OK) != 0; // open PS5Launcher when the HEN has loaded
    bool limit12 = root && access(LIMIT12, F_OK) == 0;         // at most 12 tiles on the home row
    auto setUpAutostart = [&] {
        bool fresh = false;
        if (!installAutostart(fresh))
            status = tr("Autostart could not be set up", "Не удалось настроить автозапуск");
        else if (fresh)
            notify(tr("Autostart added. Keep AutoRun switched on in the HEN settings",
                      "Автозапуск добавлен. Включите AutoRun в настройках HEN"));
    };
    if (root) { // the payload needs these before it can open anything
        char place[240], line[280];
        bool saved = saveLncPlace(place, sizeof(place));
        snprintf(line, sizeof(line), "LncUtil %s: %s", saved ? "saved" : "NOT saved", place);
        step(line);
        if (!saved) unlink(LNC_FILE);
    }
    if (root) setUpAutostart(); // also brings the pin back after a reboot
    if (root) step("autostart set up; screen next");
    uint64_t started = sceKernelGetProcessTime();
    int alive = 0; // marks written so far
    time_t clockSeen = ::time(0), pinAt = 0; // to notice rest mode
    unlink(GO_HOME);                         // left over from before
    static uint32_t fb[ui::W * ui::H];
    static uint32_t base[ui::W * ui::H];
    static Wallpaper wall;
    // home background: the new picture fades in (blend 0..1), then drifts slowly sideways
    static uint32_t wideShown[ui::WW * ui::H], fadeFrom[ui::W * ui::H], view[ui::W * ui::H];
    static uint32_t libBg[ui::W * ui::H]; // the Library's plain background
    const uint32_t *shownBg = base; // what the last home frame was drawn on
    bool drifting = false, firstShown = false;
    float blend = 1;
    uint64_t driftStart = 0;
    int driftAt = -1; // pixel offset of the last drawn drift frame
    // whole pixels only: a plain copy per line, and a new frame only when the picture has moved a pixel
    auto driftOffset = [&](uint64_t now) { // there and back in 40 s, starting from the middle like the still picture
        float s = (now - driftStart) / 1000000.f;
        return (int)(ui::PAN / 2.f * (1 + sinf(s * 6.2831853f / 40)) + 0.5f);
    };
    std::string loaded; // id of the wallpaper on screen
    static Gallery gallery;
    if (root) useTheme(THEME_FILE);
    ui::compose(base, 0);
    int sel = 0, frame = 0, dirty = 2;
    float pos = 0, speed = 0;
    std::vector<uint32_t *> folderIcons;
    // rebuild the row of tiles, keeping "keep" selected when it is still there
    auto rebuild = [&](const std::string &keep) {
        for (auto *p : folderIcons) free(p);
        folderIcons.clear(), games.clear(), counts.clear();
        drifting = false, blend = 1, shownBg = base; // the picture is about to change
        std::set<std::string> installed;
        for (auto &g : all) installed.insert(g.id);
        std::vector<int> inside(folders.size(), 0); // installed titles per folder
        for (int i = 0; i < (int)folders.size(); i++)
            for (auto &id : folders[i].ids) inside[i] += installed.count(id);
        std::vector<bool> placed(folders.size(), false);
        // a folder is on one row: Games when it holds a game, Media when it holds only apps; empty: both, so it can be filled
        std::vector<int> side(folders.size(), -1);
        for (int i = 0; i < (int)folders.size(); i++)
            for (auto &id : folders[i].ids)
                if (installed.count(id)) side[i] = apps.count(id) && side[i] != 0 ? 1 : 0;
        auto addFolder = [&](int i) {
            placed[i] = true;
            if (side[i] >= 0 && side[i] != tab) return; // it is on the other row
            folderIcons.push_back(folderIcon(folders[i], all));
            games.push_back({"F:" + std::to_string(i), folders[i].name, "", folderIcons.back()});
            counts.push_back(inside[i]), placed[i] = true;
        };
        // Recent: a folder stands where its most recent title would; A-Z and Custom: folders first; empty folders last
        bool mixed = orderMode() == BY_RECENT;
        if (opened < 0 && !mixed)
            for (int i = 0; i < (int)folders.size(); i++)
                if (inside[i]) addFolder(i);
        for (auto &g : all) {
            if (opened >= 0) {
                if (folders[opened].ids.count(g.id)) games.push_back(g), counts.push_back(-1);
                continue;
            }
            int d = folderOf(folders, g.id);
            if (d >= 0 && !placed[d]) addFolder(d);
            else if (d < 0 && (apps.count(g.id) != 0) == (tab == 1)) games.push_back(g), counts.push_back(-1);
        }
        if (opened < 0)
            for (int i = 0; i < (int)folders.size(); i++)
                if (!placed[i]) addFolder(i);
        if (opened < 0 && limit12) { // up to 12 tiles: folders always stay, the other titles are in the Library
            int room = 12;
            for (int c : counts) room -= c >= 0;
            std::vector<ui::Game> keepGames;
            std::vector<int> keepCounts;
            for (int i = 0; i < (int)games.size(); i++)
                if (counts[i] >= 0 || room-- > 0) keepGames.push_back(games[i]), keepCounts.push_back(counts[i]);
            games.swap(keepGames), counts.swap(keepCounts);
        }
        if (opened < 0) { // PS5-style: the whole library at the end of the row
            folderIcons.push_back(libraryIcon());
            games.push_back({LIBRARY_ID, tab ? tr("Media Library", "Медиатека") : tr("Game Library", "Библиотека игр"), "", folderIcons.back()});
            counts.push_back(LIBRARY_TILE);
        }
        sel = 0;
        for (int i = 0; i < (int)games.size(); i++)
            if (games[i].id == keep) sel = i;
        pos = sel, speed = 0, loaded = "", shownId = "", fade = 0, dirty = 2;
        if (games.empty()) ui::compose(base, 0);
        if (games.empty() && focus != 12 && (focus == 1 || focus >= 8)) focus = 0;
        if (!games.empty() && counts[sel] != -1 && (focus == 9 || focus == 10)) focus = 0; // only titles have cards
    };
    // PS5Launcher's own messages (folders imported, deleted, errors...) go to the notifications, not under the logo
    std::vector<Notice> ownNotices, systemNotices; // newest first
    long ownId = 0;
    auto mergeNotices = [&] { // the list on the page: the PS4's and PS5Launcher's, newest first
        notices = systemNotices;
        notices.insert(notices.end(), ownNotices.begin(), ownNotices.end());
        std::stable_sort(notices.begin(), notices.end(), [](const Notice &a, const Notice &b) { return a.when > b.when; });
        dirty = 2;
    };
    auto inform = [&](const std::string &text) {
        Notice n;
        n.id = --ownId, n.when = ::time(0), n.kind = "PS5Launcher", n.text = text, n.own = n.unseen = true;
        ownNotices.insert(ownNotices.begin(), n);
        if (ownNotices.size() > 30) ownNotices.pop_back();
        mergeNotices();
    };
    auto openNotices = [&] { // new ones keep their dot on the page, then count as seen
        noticeDots = noticeSeen, page = 7, scroll = noticeRow = 0, noticeAt = 0; // and look again at once
        noticePicked.clear();
        if (!systemNotices.empty() && systemNotices[0].id > noticeSeen) setNoticesSeen(noticeSeen = systemNotices[0].id);
        for (auto &n : ownNotices) n.dot = n.unseen, n.unseen = false;
        mergeNotices();
    };
    auto deleteNotices = [&](const std::set<long> &ids) { // from PS5Launcher's list only
        std::set<long> system;
        for (long id : ids) if (id >= 0) system.insert(id);
        noticeHidden.insert(system.begin(), system.end());
        if (!system.empty() && !saveDeletedNotices(noticeHidden)) inform(tr("Could not save the change", "Не удалось сохранить изменения"));
        auto drop = [&](std::vector<Notice> &list) {
            std::vector<Notice> keep;
            for (auto &n : list)
                if (!ids.count(n.id)) keep.push_back(n);
            list.swap(keep);
        };
        drop(systemNotices), drop(ownNotices), mergeNotices(), noticePicked.clear();
        if (noticeRow >= (int)notices.size()) noticeRow = notices.empty() ? 0 : notices.size() - 1;
        if (scroll > noticeRow) scroll = noticeRow;
        dirty = 2;
    };
    auto present = [&] { scene->SubmitFlip(frame); scene->FrameWait(frame); scene->FrameBufferSwap(); frame++; };
    auto save = [&] { if (!saveFolders(folders)) status = tr("Could not save folders", "Не удалось сохранить папки"); };
    auto saveFav = [&] { if (!saveFavorites(favorites)) status = tr("Could not save favourites", "Не удалось сохранить избранное"); };
    // what stands in the middle of the arc, or NULL
    auto favorite = [&]() -> const ui::Game * {
        int middle;
        auto row = favoriteRow(favorites, all, middle);
        return row.empty() ? 0 : row[favoriteAt(favSel, row.size())];
    };
    auto favoriteMiddle = [&] { // the first one added goes to the middle
        int middle;
        favoriteRow(favorites, all, middle);
        favSel = middle, favPos = middle, favSpeed = 0;
    };
    // starts or resumes a title; only one game can be open at a time, so another open game is closed first
    auto start = [&](const std::string &id) {
        std::string other_game; // the one that would not close
        char line[64];
        if (!apps.count(id))
            for (auto &g : all)
                if (g.id != id && !apps.count(g.id) && running.count(g.id)) {
                    bool closed = stopApp(g.id);
                    snprintf(line, sizeof(line), "close %s %s", g.id.c_str(), closed ? "ok" : "FAILED");
                    step(line);
                    if (closed) running.erase(g.id);
                    else other_game = g.name;
                }
        int r = other_game.empty() ? launch(id.c_str()) : 0;
        snprintf(line, sizeof(line), "launch %s 0x%08x", id.c_str(), (unsigned)r);
        step(line);
        if (!other_game.empty())
            status = tr("Could not close ", "Не удалось закрыть ") + other_game +
                     tr(" (Options > Close app)", " (Options > Закрыть приложение)");
        else if (r < 0 && (unsigned)r != 0x8094000c)
            notify(tr("Launch error", "Ошибка запуска"), r),
                status = tr("Could not start: see the pop-up code", "Не удалось запустить: код во всплывающем окне");
        else { // move it to the front of the home row
            const std::string keep = games.empty() ? "" : games[sel].id;
            remember(id), fresh[id] = ::time(0);
            sortTitles(all, fresh);
            rebuild(id), checked = 0, status = "";
            if (!games.empty() && games[sel].id != id) rebuild(keep); // it is on another tab or in a folder
            return true;
        }
        return false;
    };
    auto startPicker = [&](int folder) {
        picking = true, pickFolder = folder, chosen = folders[folder].ids, pickRow = pickTop = 0, dirty = 2;
    };
    rebuild("");
    unsigned prev = 0;
    sceSystemServiceHideSplashScreen();
    // spring animation, independent of the frame rate
    uint64_t last = sceKernelGetProcessTime(), moved = last;
    for (;;) {
        uint64_t time = sceKernelGetProcessTime();
        float dt = (time - last) / 1000000.f;
        if (root && alive < 3 && time - started > (alive == 0 ? 1000000u : alive == 1 ? 10000000u : 30000000u))
            step(alive == 0 ? "screen is running" : alive == 1 ? "running 10 s" : "running 30 s"), alive++;
        last = time;
        if (dt > 0.05f) dt = 0.05f;
        if (readClock(ui::clockTime, ui::clockDate)) dirty = 2;
        time_t seconds = ::time(0);
        if (seconds - clockSeen > 5) pinAt = seconds + 8, pads.reset(); // just woke up: give the daemon time to recover
        clockSeen = seconds;
        if (pinAt && seconds >= pinAt) {
            pinAt = 0;
            if (root) ensurePin(), redirect = access(FLAG, F_OK) == 0, clockSeen = ::time(0), dirty = 2;
        }
        if (root && access(GO_HOME, F_OK) == 0) { // PS pressed here: back to the first title
            unlink(GO_HOME);
            page = 0, item = -1, picking = patching = moving = false, status = "";
            if (opened >= 0) opened = -1, rebuild("");
            center = false, focus = 0, sel = 0, dirty = 2; // the first tile, folder or title
        }
        if (root) playFront(); // the daemon does not count play time meanwhile
        pads.refresh(user); // a second controller can sign in at any moment
        {
            OrbisPadData d = pads.read();
            if (pads.count != padCount) padCount = pads.count, dirty = 2;
            // left stick works like the d-pad (dominant direction only)
            int sx = d.leftStick.x - 128, sy = d.leftStick.y - 128;
            if (d.connected && abs(sx) > 70 && abs(sx) >= abs(sy))
                d.buttons |= sx < 0 ? ORBIS_PAD_BUTTON_LEFT : ORBIS_PAD_BUTTON_RIGHT;
            else if (d.connected && abs(sy) > 70)
                d.buttons |= sy < 0 ? ORBIS_PAD_BUTTON_UP : ORBIS_PAD_BUTTON_DOWN;
            if ((bool)d.connected != connected) connected = d.connected, dirty = 2;
            unsigned down = d.buttons & ~prev;
            prev = d.buttons;
            // holding left/right keeps scrolling until the end of the row
            static uint64_t repeat = 0;
            unsigned arrows = picking || patching || page ? ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN : ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT;
            if (page == 5 || page == 6 || page == 7 || center) arrows = ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN | ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT;
            unsigned held = d.buttons & arrows;
            if (down & held) repeat = sceKernelGetProcessTime() + 350000;
            else if (held && sceKernelGetProcessTime() >= repeat) down |= held, repeat = sceKernelGetProcessTime() + 100000;
            const unsigned pressed = down;
            auto where = [&] { return std::vector<int>{focus, sel, favSel, tab, scroll, pickRow, patchRow, libRow, gallery.row, lib.row, lib.focus, lib.section}; };
            const std::vector<int> wasAt = where();
            const int wasItem = item, wasFocus = focus, wasFolder = opened;
            const int wasScreen = picking || patching ? 1 : page == 4 ? 2 : page ? 1 : 0; // depth
            if (picking) { // choosing what goes into a folder
                int n = all.size();
                if ((down & ORBIS_PAD_BUTTON_UP) && pickRow > 0) pickRow--, dirty = 2;
                if ((down & ORBIS_PAD_BUTTON_DOWN) && pickRow + 1 < n) pickRow++, dirty = 2;
                if (pickRow < pickTop) pickTop = pickRow;
                if (pickRow >= pickTop + 8) pickTop = pickRow - 7;
                if ((down & ORBIS_PAD_BUTTON_CROSS) && n) {
                    if (!chosen.erase(all[pickRow].id)) chosen.insert(all[pickRow].id);
                    dirty = 2;
                }
                if (down & ORBIS_PAD_BUTTON_OPTIONS) {
                    for (int i = 0; i < (int)folders.size(); i++)
                        if (i != pickFolder)
                            for (auto &id : chosen) folders[i].ids.erase(id);
                    folders[pickFolder].ids = chosen;
                    save();
                    picking = false, focus = 0, rebuild("F:" + std::to_string(pickFolder));
                }
                if (down & ORBIS_PAD_BUTTON_CIRCLE) picking = false, dirty = 2;
                down = 0;
            }
            if (patching) {
                int n = patches.size();
                if ((down & ORBIS_PAD_BUTTON_UP) && patchRow > 0) patchRow--, dirty = 2;
                if ((down & ORBIS_PAD_BUTTON_DOWN) && patchRow + 1 < n) patchRow++, dirty = 2;
                if ((down & ORBIS_PAD_BUTTON_CROSS) && n) {
                    Patch &x = patches[patchRow];
                    if (writeOn(x.file, !x.on)) {
                        x.on = !x.on, patchError = "";
                        bool on = x.on;
                        for (auto &other : patches) // entries that share one file change together
                            if (other.file == x.file) other.on = on;
                    } else patchError = tr("Could not save the setting", "Не удалось сохранить настройку");
                    dirty = 2;
                }
                if (down & ORBIS_PAD_BUTTON_CIRCLE) patching = false, dirty = 2;
                down = 0;
            }
            if (page == 5) { // theme pictures
                int at = gallery.row;
                if (down & ORBIS_PAD_BUTTON_LEFT) gallery.move(-1);
                if (down & ORBIS_PAD_BUTTON_RIGHT) gallery.move(1);
                if (down & ORBIS_PAD_BUTTON_UP) gallery.move(-4);
                if (down & ORBIS_PAD_BUTTON_DOWN) gallery.move(4);
                if (at != gallery.row) dirty = 2;
                if (down & ORBIS_PAD_BUTTON_CROSS) {
                    while (wall.state == 1) sceKernelUsleep(5000); // it may be reading the old theme
                    if (setTheme(gallery.files[gallery.row])) {
                        page = 0, focus = 0, wall.state = 0, loaded = "";
                        ui::compose(base, 0);
                    } else notify(tr("This picture cannot be opened", "Не удалось открыть картинку"));
                    dirty = 2;
                }
                if (down & ORBIS_PAD_BUTTON_CIRCLE) page = 0, dirty = 2;
                down = 0;
            }
            if (page == 3) { // every game with trophies
                int n = totals.sets.size();
                if ((down & ORBIS_PAD_BUTTON_UP) && libRow > 0) libRow--, dirty = 2;
                if ((down & ORBIS_PAD_BUTTON_DOWN) && libRow + 1 < n) libRow++, dirty = 2;
                if (libRow >= n) libRow = n ? n - 1 : 0;
                if (libRow < libTop) libTop = libRow;
                if (libRow >= libTop + 7) libTop = libRow - 6;
                if ((down & ORBIS_PAD_BUTTON_CROSS) && n) {
                    const TrophySet &set = totals.sets[libRow];
                    libDetails.trophies = set.trophies;
                    libGame = {set.game.empty() ? set.np : set.game, set.name, "", 0};
                    for (auto &g : all)
                        if (g.id == set.game) libGame.icon = g.icon;
                    page = 4, scroll = 0, dirty = 2;
                }
                if (down & ORBIS_PAD_BUTTON_CIRCLE) page = 0, dirty = 2;
                down = 0;
            }
            if (page == 6) { // Game Library grid
                lib.refresh(all, apps, fresh); // "all" may have been sorted again meanwhile
                int r = lib.input(down, status);
                if (r) dirty = 2;
                if (r == 3) {
                    std::string id = lib.list[lib.row]->id;
                    page = 0;
                    start(id);
                }
                if (down & ORBIS_PAD_BUTTON_CIRCLE) page = 0, dirty = 2;
                down = 0;
            }
            if (page == 7 && item < 0) { // notifications: X ticks, Square deletes, Triangle deletes all, Options: the menu
                int n = notices.size(), was = noticeRow;
                if ((down & ORBIS_PAD_BUTTON_UP) && noticeRow > 0) noticeRow--;
                if ((down & ORBIS_PAD_BUTTON_DOWN) && noticeRow + 1 < n) noticeRow++;
                if (noticeRow >= n) noticeRow = n ? n - 1 : 0;
                if (noticeRow < scroll) scroll = noticeRow;
                if (noticeRow >= scroll + 6) scroll = noticeRow - 5;
                if (was != noticeRow) dirty = 2;
                if ((down & ORBIS_PAD_BUTTON_CROSS) && n) {
                    long id = notices[noticeRow].id;
                    if (!noticePicked.erase(id)) noticePicked.insert(id);
                    dirty = 2;
                }
                if ((down & ORBIS_PAD_BUTTON_SQUARE) && n) // the ticked ones, or else the highlighted one: at once
                    deleteNotices(noticePicked.empty() ? std::set<long>{notices[noticeRow].id} : noticePicked);
                if ((down & ORBIS_PAD_BUTTON_TRIANGLE) && n) { // all of them, after a question
                    rows = {{tr("No, cancel", "Нет, отмена"), CANCEL},
                            {std::string(tr("Yes, delete all ", "Да, удалить все ")) + std::to_string(n), DEL_ALL_YES}};
                    target = "", powerMenu = true, item = 0, dirty = 2;
                }
                if ((down & ORBIS_PAD_BUTTON_OPTIONS) && n) {
                    rows.clear(), target = "", powerMenu = true, item = 0, dirty = 2;
                    if (!noticePicked.empty())
                        rows.push_back({std::string(tr("Delete selected", "Удалить отмеченные")) + " (" + std::to_string(noticePicked.size()) + ")", DEL_PICKED});
                    rows.push_back({tr("Delete this notification", "Удалить это уведомление"), DEL_NOTICE});
                    rows.push_back({tr("Delete all", "Удалить все"), DEL_ALL});
                    rows.push_back({tr("Cancel", "Отмена"), CANCEL});
                }
                if (down & ORBIS_PAD_BUTTON_CIRCLE) page = 0, noticePicked.clear(), dirty = 2;
                down = 0;
            }
            if (page && page != 7) { // information or trophies of one game
                int count = page == 4 ? libDetails.trophies.size() : page == 2 ? details.trophies.size() : 0;
                if ((down & ORBIS_PAD_BUTTON_UP) && scroll > 0) scroll--, dirty = 2;
                if ((down & ORBIS_PAD_BUTTON_DOWN) && scroll + 6 < count) scroll++, dirty = 2;
                if (down & ORBIS_PAD_BUTTON_CIRCLE) page = page == 4 ? 3 : 0, dirty = 2;
                down = 0;
            }
            if (moving) { // reordering: the selected tile goes along, saved at every step
                int to = (down & ORBIS_PAD_BUTTON_LEFT) ? sel - 1 : (down & ORBIS_PAD_BUTTON_RIGHT) ? sel + 1 : -1;
                if (to >= 0 && to < (int)games.size() && counts[to] == -1 && counts[sel] == -1) { // folders and the library stay put
                    int a = -1, b = -1;
                    for (int i = 0; i < (int)all.size(); i++) {
                        if (all[i].id == games[sel].id) a = i;
                        if (all[i].id == games[to].id) b = i;
                    }
                    if (a >= 0 && b >= 0) std::swap(all[a], all[b]); // neighbours on screen: the rest keeps its place
                    std::swap(games[sel], games[to]);
                    sel = to, dirty = 2;
                    if (!saveOrder(all)) status = tr("Could not save the order", "Не удалось сохранить порядок");
                }
                if (down & (ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_CIRCLE | ORBIS_PAD_BUTTON_OPTIONS))
                    moving = false, status = "", dirty = 2;
                down = 0;
            }
            if (item < 0) center = false;
            if (item >= 0 && center) { // the Control Center bar goes sideways
                if (down & ORBIS_PAD_BUTTON_LEFT) down |= ORBIS_PAD_BUTTON_UP;
                if (down & ORBIS_PAD_BUTTON_RIGHT) down |= ORBIS_PAD_BUTTON_DOWN;
                if (down & ORBIS_PAD_BUTTON_TOUCH_PAD) down |= ORBIS_PAD_BUTTON_CIRCLE; // the same button closes it
            }
            if (item >= 0) { // menu
                int n = rows.size();
                if ((down & ORBIS_PAD_BUTTON_UP) && item > 0) item--, dirty = 2;
                if ((down & ORBIS_PAD_BUTTON_DOWN) && item + 1 < n) item++, dirty = 2;
                if (down & ORBIS_PAD_BUTTON_CIRCLE) item = -1, dirty = 2;
                if (down & ORBIS_PAD_BUTTON_CROSS) {
                    Act pick = rows[item].second;
                    const int pickedRow = item;
                    auto relabel = [&](Act a, const std::string &label) { // a setting changed: new text, keep it selected
                        for (int i = 0; i < (int)rows.size(); i++)
                            if (rows[i].second == a) rows[i].first = label, item = i;
                    };
                    sfx::play(sfx::PROMPT_ENTER); // at once: some actions open the keyboard
                    item = -1, dirty = 2;
                    int t = -1, dir = -1; // the tile and folder the menu belongs to
                    for (int i = 0; i < (int)games.size(); i++)
                        if (games[i].id == target) t = i;
                    if (isFolder(target)) dir = atoi(target.c_str() + 2);
                    if (pick == REST) power(POWER_REST);
                    else if (pick == OFF) {
                        rows = {{tr("No, cancel", "Нет, отмена"), CANCEL},
                                {tr("Yes, turn off the console", "Да, выключить консоль"), OFF_YES}};
                        item = 0;
                    } else if (pick == RESTART) {
                        rows = {{tr("No, cancel", "Нет, отмена"), CANCEL},
                                {tr("Yes, restart the console", "Да, перезагрузить консоль"), RESTART_YES}};
                        item = 0;
                    }
                    else if (pick == OFF_YES) power(POWER_OFF);
                    else if (pick == RESTART_YES) power(POWER_RESTART);
                    else if (pick == PS4_SETTINGS) openSettings(user);
                    else if (pick == RESUME) start(target);
                    else if (pick == NOTICES) openNotices();
                    else if (pick == DEL_PICKED) deleteNotices(noticePicked);
                    else if (pick == DEL_NOTICE && noticeRow < (int)notices.size()) deleteNotices({notices[noticeRow].id});
                    else if (pick == DEL_ALL) {
                        rows = {{tr("No, cancel", "Нет, отмена"), CANCEL},
                                {std::string(tr("Yes, delete all ", "Да, удалить все ")) + std::to_string(notices.size()), DEL_ALL_YES}};
                        item = 0;
                    } else if (pick == DEL_ALL_YES) {
                        std::set<long> ids;
                        for (auto &n : notices) ids.insert(n.id);
                        deleteNotices(ids);
                    }
                    else if (pick == THEMES) gallery.open(), page = 5;
                    else if (pick == LANGUAGE) { // the console's, then each language in turn
                        int next = g_choice + 1 >= LANG_COUNT ? -1 : g_choice + 1;
                        if (next < 0 ? unlink(LANGUAGE_FILE) != 0 && errno != ENOENT : !writeText(LANGUAGE_FILE, std::to_string(next) + "\n"))
                            status = tr("Could not save the setting", "Не удалось сохранить настройку");
                        setLanguageChoice(next);
                        relabel(LANGUAGE, languageLabel());
                    }
                    else if (pick == SOUND) {
                        sfx::setEnabled(!sfx::enabled);
                        relabel(SOUND, sfx::enabled ? tr("Sounds: On", "Звуки: вкл") : tr("Sounds: Off", "Звуки: выкл"));
                        sfx::play(sfx::PROMPT_ENTER);
                    }
                    else if (pick == AUTOSTART) {
                        autostart = !autostart;
                        if (autostart) unlink(AUTOSTART_OFF), setUpAutostart();
                        else writeText(AUTOSTART_OFF, "off\n");
                        autostart = access(AUTOSTART_OFF, F_OK) != 0;
                        relabel(AUTOSTART, autostart ? tr("Open after boot: On", "Открывать после загрузки: вкл")
                                                     : tr("Open after boot: Off", "Открывать после загрузки: выкл"));
                    }
                    else if (pick == REDIRECT) {
                        bool wanted = !redirect;
                        const char *result = setRedirect(wanted);
                        redirect = access(FLAG, F_OK) == 0;
                        if (redirect != wanted) notify(result);
                        relabel(REDIRECT, redirect ? tr("Pin main menu: On", "Зафиксировать главное меню: вкл")
                                                   : tr("Pin main menu: Off", "Зафиксировать главное меню: выкл"));
                    } else if (pick == NEW_FOLDER) {
                        std::string name = cleanName(keyboard(pads.active, tr("Folder name", "Название папки"), present));
                        prev = ~0u; // ignore buttons still held from the keyboard
                        if (!name.empty()) {
                            folders.push_back({name, {}});
                            save();
                            opened = -1, rebuild("F:" + std::to_string(folders.size() - 1));
                            startPicker(folders.size() - 1);
                        }
                    } else if (pick == ADD_TO_FOLDER) { // which folder: one row per folder, then a new one
                        rows.clear();
                        for (auto &fd : folders) rows.push_back({ui::clip(fd.name, 32), INTO_FOLDER});
                        rows.push_back({tr("+ Create folder", "+ Создать папку"), INTO_NEW_FOLDER});
                        rows.push_back({tr("Cancel", "Отмена"), CANCEL});
                        item = 0;
                    } else if ((pick == INTO_FOLDER && pickedRow < (int)folders.size()) || pick == INTO_NEW_FOLDER) {
                        int into = pickedRow;
                        if (pick == INTO_NEW_FOLDER) {
                            std::string name = cleanName(keyboard(pads.active, tr("Folder name", "Название папки"), present));
                            prev = ~0u;
                            if (name.empty()) into = -1;
                            else folders.push_back({name, {}}), into = folders.size() - 1;
                        }
                        if (into >= 0) { // an item sits in one folder at most
                            for (auto &fd : folders) fd.ids.erase(target);
                            folders[into].ids.insert(target);
                            save();
                            rebuild(opened >= 0 ? "" : "F:" + std::to_string(into));
                            status = tr("Added to folder ", "Добавлено в папку ") + folders[into].name;
                        }
                    } else if (pick == FAVORITE) {
                        int middle;
                        if ((int)favoriteRow(favorites, all, middle).size() >= FAV_MAX)
                            status = tr("Favourites are full (7 of 7): remove one first",
                                        "Избранное заполнено (7 из 7): сначала уберите что-нибудь");
                        else {
                            favorites.push_back(target), status = tr("Added to favourites", "Добавлено в избранное");
                            saveFav();
                        }
                    } else if (pick == UNFAVORITE) {
                        favorites.erase(std::remove(favorites.begin(), favorites.end(), target), favorites.end());
                        status = tr("Removed from favourites", "Убрано из избранного");
                        saveFav(), favoriteMiddle();
                    } else if (t >= 0 && pick == PATCHES) {
                        patchGame = games[t];
                        patchVersion = sfoGet(patchGame.meta + "/param.sfo", "APP_VER");
                        patches = loadPatches(patchGame.id, patchVersion);
                        patching = true, patchRow = 0, patchError = "";
                    } else if (pick == PICK) startPicker(opened >= 0 ? opened : dir);
                    else if (pick == RENAME_FOLDER && dir >= 0) {
                        std::string name = cleanName(keyboard(pads.active, tr("Folder name", "Название папки"), present));
                        prev = ~0u;
                        if (!name.empty()) folders[dir].name = name, save(), rebuild(target);
                    } else if (pick == DELETE_FOLDER && dir >= 0) {
                        rows = {{tr("No, keep it", "Нет, оставить"), CANCEL},
                                {tr("Yes, delete the folder", "Да, удалить папку"), DELETE_FOLDER_YES}};
                        item = 0;
                    } else if (pick == DELETE_FOLDER_YES && dir >= 0) {
                        folders.erase(folders.begin() + dir);
                        save();
                        rebuild("");
                        status = tr("Folder deleted, its contents are back on the home screen",
                                    "Папка удалена, её содержимое вернулось на главный экран");
                    } else if (pick == CLOSE_APP) closeApp(target), checked = 0, scanning = false;
                    else if (t >= 0 && pick == INFO) details = loadDetails(games[t], user), page = 1, scroll = 0;
                    else if (pick == TAKE_OUT && opened >= 0) folders[opened].ids.erase(target), save(), rebuild("");
                    else if (t >= 0 && pick == SWITCH_TAB) { // to the other tab, for good
                        bool media = !apps.count(target);
                        if (!saveSection(target, media)) status = tr("Could not save the setting", "Не удалось сохранить настройку");
                        else {
                            if (media) apps.insert(target);
                            else apps.erase(target);
                            rebuild(target);
                            status = media ? tr("Moved to Media", "Перенесено в Медиа") : tr("Moved to Games", "Перенесено в Игры");
                        }
                    } else if (t >= 0 && pick == REORDER) { // from now on the order is the user's own
                        if (!saveOrder(all) || !setOrderMode(BY_CUSTOM)) status = tr("Could not save the order", "Не удалось сохранить порядок");
                        else moving = true, sel = t, status = tr("Reorder: Left/Right to move, X to finish",
                                                                  "Порядок: Влево/Вправо — переместить, X — готово");
                    } else if (pick == ORDER) {
                        if (!setOrderMode((Order)((orderMode() + 1) % 3))) status = tr("Could not save the setting", "Не удалось сохранить настройку");
                        std::string keep = games.empty() ? "" : games[sel].id;
                        sortTitles(all, fresh);
                        rebuild(keep);
                        relabel(ORDER, orderLabel(orderMode()));
                    } else if (pick == LIMIT) {
                        bool ok = limit12 ? unlink(LIMIT12) == 0 : writeText(LIMIT12, "on\n");
                        if (!ok) status = tr("Could not save the setting", "Не удалось сохранить настройку");
                        limit12 = access(LIMIT12, F_OK) == 0;
                        rebuild(games.empty() ? "" : games[sel].id);
                        relabel(LIMIT, limit12 ? tr("Limit home screen to 12: On", "Не больше 12 на главном экране: вкл")
                                               : tr("Limit home screen to 12: Off", "Не больше 12 на главном экране: выкл"));
                    } else if (pick == IMPORT_FOLDERS) { // the PS4's folders are only read
                        AppDb db = readAppDb(user);
                        std::set<std::string> installed;
                        for (auto &g : all) installed.insert(g.id);
                        int n = db.ok ? importFolders(folders, db, installed) : 0;
                        status = "";
                        if (n) save();
                        opened = -1, rebuild("");
                        if (!db.ok) status = tr("Could not read the PS4 folders", "Не удалось прочитать папки PS4");
                        else if (!n) status = tr("No PS4 folders with installed titles", "Нет папок PS4 с установленными играми");
                        else if (status.empty()) status = std::string(tr("PS4 folders imported: ", "Импортировано папок PS4: ")) + std::to_string(n);
                    }
                    else if (t >= 0 && pick == RENAME) {
                        std::string name = cleanName(keyboard(pads.active, tr("New name", "Новое название"), present));
                        FILE *f = name.empty() ? 0 : fopen(NAMES, "a");
                        if (f) {
                            fprintf(f, "%s=%s\n", target.c_str(), name.c_str()), fclose(f);
                            for (auto &g : all)
                                if (g.id == target) g.name = name;
                            rebuild(target);
                        }
                        prev = ~0u;
                    } else if (t >= 0 && pick == DELETE && !systemTitle(games[t].id)) {
                        rows = {{tr("No, keep it", "Нет, оставить"), CANCEL},
                                {tr("Yes, delete ", "Да, удалить ") + ui::clip(games[t].name, 32), DELETE_YES}};
                        item = 0;
                    } else if (t >= 0 && pick == DELETE_YES) {
                        if (uninstall(target)) {
                            for (int i = 0; i < (int)all.size(); i++)
                                if (all[i].id == target) {
                                    free(all[i].icon);
                                    all.erase(all.begin() + i);
                                    break;
                                }
                            apps.erase(target);
                            for (auto &fd : folders) fd.ids.erase(target);
                            favorites.erase(std::remove(favorites.begin(), favorites.end(), target), favorites.end());
                            saveFav();
                            save();
                            rebuild("");
                            status = tr("Deleted", "Удалено");
                        } else status = tr("Delete failed", "Не удалось удалить");
                    }
                }
                down = 0;
            }
            bool left = down & ORBIS_PAD_BUTTON_LEFT, right = down & ORBIS_PAD_BUTTON_RIGHT;
            bool up = down & ORBIS_PAD_BUTTON_UP, dn = down & ORBIS_PAD_BUTTON_DOWN;
            bool cross = down & ORBIS_PAD_BUTTON_CROSS;
            int was = focus;
            if (focus == 12) { // favourites: Options and X act on the one in the middle
                const ui::Game *fav = favorite();
                if (down & (ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_CIRCLE | ORBIS_PAD_BUTTON_TRIANGLE))
                    focus = favBack, dirty = 2;
                else if (fav && left) favSel--, dirty = 2;
                else if (fav && right) favSel++, dirty = 2;
                else if (fav && cross) start(fav->id), dirty = 2;
                else if (fav && (down & ORBIS_PAD_BUTTON_OPTIONS)) {
                    target = fav->id, rows.clear(), item = 0, dirty = 2, powerMenu = false;
                    if (sceLncUtilGetAppId(target.c_str()) > 0 || systemApps().count(target))
                        rows.push_back({tr("Close app", "Закрыть приложение"), CLOSE_APP});
                    rows.push_back({tr("Remove from favourites", "Убрать из избранного"), UNFAVORITE});
                    rows.push_back({tr("Cancel", "Отмена"), CANCEL});
                }
                down = 0, cross = left = right = up = dn = false;
            } else if ((down & ORBIS_PAD_BUTTON_TRIANGLE) && focus != 11 && item < 0) {
                favBack = focus, focus = 12, status = "", dirty = 2;
                favoriteMiddle();
                down = 0, cross = left = right = up = dn = false;
            }
            if (focus == 11) { // widgets: only "up" or circle leave; Options is off
                if (down & ORBIS_PAD_BUTTON_CIRCLE) up = true;
                if ((down & ORBIS_PAD_BUTTON_CROSS) && totalsReady) page = 3, libRow = libTop = 0, dirty = 2;
                down = 0, cross = left = right = dn = false;
            }
            if ((down & ORBIS_PAD_BUTTON_TOUCH_PAD) && item < 0 && !moving) { // PS5-style Control Center
                rows.clear(), item = 0, dirty = 2, powerMenu = false, center = true, target = "";
                int unread = unreadNotices(notices, noticeSeen);
                rows.push_back({std::string(tr("Notifications", "Уведомления")) + (unread ? " (" + std::to_string(unread) + ")" : ""), NOTICES});
                for (auto &g : all) // the open game, if any
                    if (!apps.count(g.id) && running.count(g.id)) {
                        target = g.id;
                        rows.push_back({tr("Resume ", "Вернуться в ") + ui::clip(g.name, 24), RESUME});
                        rows.push_back({tr("Close game", "Закрыть игру"), CLOSE_APP});
                        break;
                    }
                rows.push_back({sfx::enabled ? tr("Sounds: On", "Звуки: вкл") : tr("Sounds: Off", "Звуки: выкл"), SOUND});
                rows.push_back({tr("System settings", "Системные настройки"), PS4_SETTINGS});
                rows.push_back({tr("Rest mode", "Режим покоя"), REST});
                rows.push_back({tr("Restart", "Перезагрузить"), RESTART});
                rows.push_back({tr("Turn off", "Выключить"), OFF});
                down = 0;
            }
            if (opened < 0 && focus != 12 && (down & (ORBIS_PAD_BUTTON_L1 | ORBIS_PAD_BUTTON_R1))) { // Games / Media: L1 / R1
                int want = (down & ORBIS_PAD_BUTTON_R1) ? 1 : 0;
                if (want != tab) {
                    tab = want;
                    ui::compose(base, 0);
                    rebuild("");
                    dirty = 2;
                }
                down &= ~(ORBIS_PAD_BUTTON_L1 | ORBIS_PAD_BUTTON_R1);
            }
            bool onFolder = !games.empty() && counts[sel] != -1; // a folder or the library: no cards
            if (opened >= 0 && (down & ORBIS_PAD_BUTTON_CIRCLE) && item < 0) { // leave the folder
                std::string id = "F:" + std::to_string(opened);
                opened = -1, focus = 0, status = "", rebuild(id);
                down = 0, left = right = up = dn = cross = false;
            }
            if (focus >= 2 && focus <= 7) { // top bar: HEN, Settings, Notifications, Power (Games / Media: L1 / R1 only)
                int at = 0;
                for (int i = 0; i < 4; i++)
                    if (ui::TOP_FOCUS[i] == focus) at = i;
                if (left && at > 0) at--;
                if (right && at < 3) at++;
                focus = ui::TOP_FOCUS[at];
                if (dn) focus = 0;
            } else if (focus == 0) { // row of tiles
                if (left && sel > 0) sel--, dirty = 2;
                if (right && sel + 1 < (int)games.size()) sel++, dirty = 2;
                if (up) focus = 4;
                else if (dn && !games.empty()) focus = 8;
            } else if (focus == 8 || focus == 1) { // Play and "..."
                if (left) focus = 8;
                if (right) focus = 1;
                if (up) focus = 0;
                if (dn) {
                    if (onFolder) back = focus, focus = 11; // folders have no cards
                    else focus = 9;
                }
            } else if (focus == 11) { // widgets
                if (up) focus = back;
            } else { // cards
                if (dn) back = focus, focus = 11;
                if (left) focus = 9;
                if (right) focus = 10;
                if (up) focus = 8;
            }
            if (focus != was) dirty = 2;
            if (focus == 11 && was != 11 && totalsLoader.state == 0) totalsLoader.request(user, all); // fresh numbers
            if (cross && focus == 4) { // a HEN may have been loaded since the start
                const char *now = activeHen();
                if (strcmp(now, hen)) hen = now, free((void *)ui::logo), ui::logo = henLogo(hen), dirty = 2;
            }
            if (cross && focus == 4 && !strcmp(hen, "nexHEN")) // page name from nexHEN's source
                openSettings(user, "pssettings:play?mode=settings&function=nexhen_toolbox");
            else if (cross && focus == 4 && !strcmp(hen, "GoldHEN")) // its settings entry; id found by trying on a real PS4
                openSettings(user, "pssettings:play?mode=settings&function=goldhen");
            else if (cross && focus == 4) openSettings(user);
            else if (cross && focus == 7) openNotices(), dirty = 2;
            else if (cross && focus == 5) // this app's own settings
                rows = {{tr("System settings", "Системные настройки"), PS4_SETTINGS},
                        {sfx::enabled ? tr("Sounds: On", "Звуки: вкл") : tr("Sounds: Off", "Звуки: выкл"), SOUND},
                        {orderLabel(orderMode()), ORDER},
                        {limit12 ? tr("Limit home screen to 12: On", "Не больше 12 на главном экране: вкл")
                                 : tr("Limit home screen to 12: Off", "Не больше 12 на главном экране: выкл"), LIMIT},
                        {languageLabel(), LANGUAGE},
                        {autostart ? tr("Open after boot: On", "Открывать после загрузки: вкл")
                          : tr("Open after boot: Off", "Открывать после загрузки: выкл"), AUTOSTART},
                        {tr("Theme", "Тема"), THEMES},
                        {tr("Import PS4 folders", "Импорт папок PS4"), IMPORT_FOLDERS},
                        {std::string(tr("PS5Launcher ", "PS5Launcher ")) + APP_VERSION + (updateInfo.empty() ? "" : ": " + updateInfo), CANCEL},
                        {tr("Close", "Закрыть"), CANCEL}},
                item = 0, powerMenu = true, dirty = 2;
            else if (cross && focus == 6)
                rows = {{tr("Rest mode", "Режим покоя"), REST}, {tr("Turn off", "Выключить"), OFF},
                        {tr("Restart", "Перезагрузить"), RESTART}, {tr("Cancel", "Отмена"), CANCEL}},
                item = 3, powerMenu = true, dirty = 2;
            else if (cross && (focus == 9 || focus == 10) && !games.empty() && counts[sel] == -1)
                details = loadDetails(games[sel], user), page = focus == 9 ? 1 : 2, scroll = 0, dirty = 2;
            else if ((down & ORBIS_PAD_BUTTON_OPTIONS) || (cross && focus == 1 && !games.empty())) {
                rows.clear(), item = 0, dirty = 2, powerMenu = false;
                menuAtDots = cross && focus == 1;
                target = games.empty() || counts[sel] == LIBRARY_TILE ? "" : games[sel].id;
                auto add = [&](const char *label, Act a) { rows.push_back({label, a}); };
                if (opened >= 0) add(tr("Choose games and apps", "Выбрать игры и приложения"), PICK);
                if (isFolder(target)) {
                    add(tr("Choose games and apps", "Выбрать игры и приложения"), PICK);
                    add(tr("Create folder", "Создать папку"), NEW_FOLDER);
                    add(tr("Rename folder", "Переименовать папку"), RENAME_FOLDER);
                    add(tr("Delete folder", "Удалить папку"), DELETE_FOLDER);
                } else if (!target.empty()) {
                    if (sceLncUtilGetAppId(target.c_str()) > 0 || systemApps().count(target))
                        add(tr("Close app", "Закрыть приложение"), CLOSE_APP); // only while it is open
                    if (!apps.count(target)) add("\xe2\x98\x85 GoldHEN Patch Menu \xe2\x98\x85", PATCHES); // games only
                    add(tr("Information", "Сведения"), INFO);
                    add(tr("Reorder", "Переставить"), REORDER);
                    add(tr("Rename", "Переименовать"), RENAME);
                    add(tr("Add to folder", "Добавить в папку"), ADD_TO_FOLDER);
                    if (std::find(favorites.begin(), favorites.end(), target) != favorites.end())
                        add(tr("Remove from favourites", "Убрать из избранного"), UNFAVORITE);
                    else add(tr("Add to favourites", "Добавить в избранное"), FAVORITE);
                    add(apps.count(target) ? tr("Move to Games", "Перенести в Игры") : tr("Move to Media", "Перенести в Медиа"), SWITCH_TAB);
                    if (opened >= 0) add(tr("Remove from folder", "Убрать из папки"), TAKE_OUT);
                    if (!systemTitle(target)) add(tr("Delete", "Удалить"), DELETE); // the console's own apps stay
                } else if (opened < 0) add(tr("Create folder", "Создать папку"), NEW_FOLDER);
                add(tr("Cancel", "Отмена"), CANCEL);
            } else if (cross && (focus == 0 || focus == 8) && !games.empty() && counts[sel] == LIBRARY_TILE) {
                page = 6, lib.section = tab == 1 ? 2 : 1, lib.row = lib.top = lib.focus = 0, dirty = 2;
                ui::compose(libBg, 0); // the theme's own picture, without a game's
            } else if (cross && (focus == 0 || focus == 8) && !games.empty() && counts[sel] >= 0) { // open a folder
                opened = atoi(games[sel].id.c_str() + 2), focus = 0, status = "";
                ui::compose(base, 0);
                rebuild("");
            } else if (cross && (focus == 0 || focus == 8) && !games.empty()) {
                start(std::string(games[sel].id));
                dirty = 2;
            }
            const int screen = picking || patching ? 1 : page == 4 ? 2 : page ? 1 : 0;
            const bool ok = pressed & ORBIS_PAD_BUTTON_CROSS;
            if (wasItem >= 0) { // a popup menu was open; choosing has already sounded
                if (pressed & ORBIS_PAD_BUTTON_CIRCLE) sfx::play(sfx::PROMPT_BACK);
                else if (item >= 0 && item != wasItem && !ok) sfx::play(sfx::NAV);
            } else if (item >= 0) sfx::play(sfx::PROMPT);
            else if (screen != wasScreen) sfx::play(screen > wasScreen || ok ? sfx::ENTER : sfx::BACK);
            else if (opened != wasFolder) sfx::play(opened >= 0 ? sfx::ENTER : sfx::BACK);
            else if ((focus == 11) != (wasFocus == 11)) sfx::play(focus == 11 ? sfx::WIDGETS_ON : sfx::WIDGETS_OFF);
            else if ((focus == 12) != (wasFocus == 12)) sfx::play(focus == 12 ? sfx::WIDGETS_ON : sfx::WIDGETS_OFF);
            else if (ok && focus == 12) sfx::play(sfx::ENTER);
            else if (ok && (picking || patching || focus == 4 || ((focus == 0 || focus == 8) && !games.empty()))) sfx::play(sfx::ENTER);
            else if (where() != wasAt) sfx::play(sfx::NAV);
        }
        if (pos != sel || speed != 0) {
            const float w = 18; // stiffness of a critically damped spring
            for (float left = dt > 0 ? dt : 0.016f; left > 0; left -= 0.004f) {
                float h = left < 0.004f ? left : 0.004f;
                speed += (w * w * (sel - pos) - 2 * w * speed) * h;
                pos += speed * h;
            }
            if (fabsf(sel - pos) < 0.006f && fabsf(speed) < 0.1f) pos = sel, speed = 0;
            dirty = 2, moved = time;
        }
        bool resting = pos == sel && (time - moved > 180000 || !firstShown); // heavy work waits until scrolling stops; not at start
        if (root && resting && time - noticeAt > 3000000u) { // the PS4's notifications, every 3 s
            noticeAt = time;
            auto now = readNotices(user, noticeHidden);
            long newest = now.empty() ? 0 : now[0].id;
            if (newestNotice >= 0 && newest > newestNotice) banner = now[0], bannerUntil = time + 5000000; // not the old ones at start
            if (newest != newestNotice || now.size() != systemNotices.size()) dirty = 2;
            systemNotices.swap(now), newestNotice = newest, mergeNotices();
        }
        if (bannerUntil && time > bannerUntil) bannerUntil = 0, dirty = 2;
        const ui::Game *want = page == 0 && !games.empty() ? &games[sel] : nullptr; // whose picture is the home background
        if (wall.state == 2) {
            if (want && wall.id == want->id) {
                memcpy(fadeFrom, shownBg, sizeof(fadeFrom)); // what is on screen now fades into the new picture
                memcpy(base, wall.out, sizeof(base));
                drifting = wall.moving;
                if (drifting) memcpy(wideShown, wall.wide, sizeof(wideShown));
                blend = loaded.empty() && shownBg == base && !firstShown ? 1 : 0; // the very first picture: at once, no fade
                firstShown = true, driftStart = time, loaded = wall.id, dirty = 2;
            }
            wall.state = 0;
        }
        if (wall.state == 0 && resting && want && loaded != want->id) wall.request(*want);
        if (root && resting && !scanning && time - checked > 1500000) { // which apps are open?
            open = systemApps(), found.clear(), checking = 0, scanning = true;
            for (auto &s : open) found.insert(s.first);
        }
        if (scanning && resting && checking < all.size()) { // one title per frame, so nothing stalls
            if (sceLncUtilGetAppId(all[checking].id.c_str()) > 0) found.insert(all[checking].id);
            checking++;
        }
        if (scanning && resting && checking >= all.size()) {
            scanning = false, checked = time;
            if (found != running) {
                std::string started;
                for (auto &id : found)
                    if (!running.count(id)) { // newly opened (also from the PS4 menu): move to the front
                        remember(id), fresh[id] = ::time(0);
                        started = id;
                    }
                if (!started.empty() && item < 0 && !picking && !patching && !moving) {
                    std::string keep = games.empty() ? "" : games[sel].id;
                    sortTitles(all, fresh);
                    rebuild(started);
                    if (games.empty() || games[sel].id != started) rebuild(keep);
                }
                running = found, dirty = 2;
                cache.clear(), shownId = ""; // trophies may have changed
            }
        }
        if (!games.empty()) { // hide the lower block while scrolling, then fade it in
            const std::string &id = games[sel].id;
            if (id != shownId || pos != sel) {
                if (fade) dirty = 2;
                fade = 0, shownId = id;
            } else if (fade < 255) {
                fade = fade + 24 > 255 ? 255 : fade + 24, dirty = 2;
            }
        }
        if (root && UPDATE_REPO[0] && update.state == 0 && time >= updateAt) {
            updateAt = time + 6ull * 3600 * 1000000;
            update.start();
        }
        if (update.state == 2) {
            if (update.latest.empty()) {
                char code[32];
                snprintf(code, sizeof(code), "0x%X / %X", (unsigned)update.error, (unsigned)update.verify);
                updateInfo = std::string(tr("update check failed ", "обновления не проверены ")) + code;
                step((std::string("update check failed ") + code).c_str()); // for FTP: app.log
            } else if (update.newer()) {
                updateInfo = tr("new version ", "доступна версия ") + update.latest;
                // shown once a day for each new version: in the notifications, and as a PS4 pop-up
                if (firstTimeToday(update.latest, ui::clockDate))
                    inform(std::string(tr("Update available: version ", "Доступно обновление: версия ")) + update.latest +
                           "  (github.com/" UPDATE_REPO "/releases)"),
                    notify((std::string(tr("A new version of PS5Launcher is available: ", "Доступна новая версия PS5Launcher: ")) + update.latest).c_str());
            } else updateInfo = tr("latest version", "последняя версия");
            update.state = 0, dirty = 2;
        }
        if (totalsLoader.state == 2) totals = totalsLoader.out, totalsReady = true, totalsLoader.state = 0, dirty = 2;
        if (dash != (focus == 11)) { // 0.3 s up or down
            dash += (focus == 11 ? dt : -dt) / 0.3f;
            dash = dash > 1 ? 1 : dash < 0 ? 0 : dash;
            dirty = 2;
        }
        if (favUp != (focus == 12)) { // 0.3 s up or down, like the widgets
            favUp += (focus == 12 ? dt : -dt) / 0.3f;
            favUp = favUp > 1 ? 1 : favUp < 0 ? 0 : favUp;
            dirty = 2;
        }
        if (favPos != favSel || favSpeed != 0) { // the wheel turns on the same spring as the tiles
            const float w = 18;
            for (float left = dt > 0 ? dt : 0.016f; left > 0; left -= 0.004f) {
                float h = left < 0.004f ? left : 0.004f;
                favSpeed += (w * w * (favSel - favPos) - 2 * w * favSpeed) * h;
                favPos += favSpeed * h;
            }
            if (fabsf(favSel - favPos) < 0.006f && fabsf(favSpeed) < 0.1f) favPos = favSel, favSpeed = 0;
            dirty = 2;
        }
        if (loader.state == 2) {
            cache[loader.game.id] = loader.out, loader.state = 0, dirty = 2;
        }
        if (loader.state == 0 && resting && !games.empty() && counts[sel] == -1 && !cache.count(games[sel].id))
            loader.request(games[sel], user);
        if (page == 5 && gallery.pump()) dirty = 2;
        // a result (imported, deleted, could not save...) goes to the notifications; what to do now stays on screen
        if (root && !moving && !status.empty()) inform(status), status.clear();
        const bool home = page == 0 && !picking && !patching;
        if (home && blend < 1) { // 0.35 s fade
            blend += dt / 0.35f;
            if (blend > 1) blend = 1;
            dirty = 2;
        }
        if (home && drifting && resting && driftOffset(time) != driftAt) dirty = dirty ? dirty : 1; // a few frames a second, none while scrolling
        if (!dirty) { sceKernelUsleep(16000); continue; }
        dirty--;
        std::string card1, card2;
        int percent = -1;
        ui::unread = unreadNotices(notices, noticeSeen); // the badge on the bell
        if (!games.empty() && cache.count(games[sel].id)) cardText(cache[games[sel].id], card1, card2, percent);
        auto background = [&]() -> const uint32_t * { // the picture as it is now: fading in, drifting, or still
            const uint32_t *bg = base;
            if (drifting || blend < 1) {
                if (drifting) driftAt = driftOffset(time), ui::drift(view, wideShown, (float)driftAt);
                else memcpy(view, base, sizeof(view));
                if (blend < 1) ui::crossfade(view, fadeFrom, (int)(blend * 255));
                bg = view;
            }
            return shownBg = bg;
        };
        if (picking)
            drawPicker(fb, face, base, folders[pickFolder].name, all, apps, folders, pickFolder, chosen, pickRow, pickTop);
        else if (patching) drawPatches(fb, face, base, patchGame, patchVersion, patches, patchRow, patchError);
        else if (page == 5) drawGallery(fb, face, base, gallery);
        else if (page == 6) lib.refresh(all, apps, fresh), drawGameLibrary(fb, face, libBg, lib, all, apps, running);
        else if (page == 3) drawLibrary(fb, face, base, totals, all, libRow, libTop);
        else if (page == 4) drawDetails(fb, face, base, libGame, libDetails, scroll, 2);
        else if (page == 7) drawNotices(fb, face, base, notices, noticeDots, all, noticeRow, scroll, noticePicked);
        else if (page) drawDetails(fb, face, base, games[sel], details, scroll, page);
        else {
            std::string played; // for the pill on the home screen; games only
            if (!games.empty() && counts[sel] == -1 && !apps.count(games[sel].id)) {
                static std::string playedId;
                static long long seconds = 0;
                static time_t playedAt = 0;
                if (playedId != games[sel].id || ::time(0) != playedAt) // the file is read once a second at most
                    playedId = games[sel].id, playedAt = ::time(0), seconds = playedSeconds(playedId);
                played = seconds >= 3600 ? std::to_string(seconds / 3600) + tr("h", " ч")
                                         : std::to_string(seconds / 60) + tr("m", " мин");
            }
            const uint32_t *bg = background();
            ui::draw(fb, face, games, counts, opened >= 0 ? folders[opened].name : "", sel, pos, bg, status, focus, tab,
                     running, hen, fade, card1, card2, percent, dash > favUp ? dash : favUp, played);
            if (dash > 0) {
                const bool title = !games.empty() && counts[sel] == -1;
                drawDash(fb, face, totals, totalsReady, padCount, dash);
                drawPlayTime(fb, face, title ? games[sel].name : "",
                             title ? playedSeconds(games[sel].id) : 0, redirect, dash);
            }
            if (favUp > 0) {
                int middle;
                drawFavorites(fb, face, favoriteRow(favorites, all, middle), favPos, running, favUp);
            }
        }
        if (bannerUntil) drawNoticeBanner(fb, face, banner, all);
        if (item >= 0) {
            std::vector<std::string> labels;
            for (auto &row : rows) labels.push_back(row.first);
            int below = (focus == 12 ? 750 : 880) - (80 + 70 * (int)rows.size()); // above the arc, beside "..." or the tile
            if (below < 20) below = 20;
            if (center) ui::centerBar(fb, face, labels, item, ui::clockTime);
            else ui::panel(fb, face, labels, item, powerMenu ? 1300 : focus == 12 ? 700 : 500, powerMenu ? 130 : menuAtDots || focus == 12 ? below : 160);
        }
        uint32_t *screen = (uint32_t *)scene->frameBuffers[scene->activeFrameBufferIdx];
        for (int i = 0; i < ui::W * ui::H; i++) screen[i] = fb[i] | 0x80000000;
        scene->SubmitFlip(frame);
        scene->FrameWait(frame);
        scene->FrameBufferSwap();
        frame++;
    }
}
