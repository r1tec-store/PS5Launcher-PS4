// Installed titles, their art, and PS-button daemon install
#pragma once
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <string>
#include <vector>
#include <map>
#include <algorithm>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG // screenshots
#include "stb_image.h"
#include "system.h"
#include "ui.h"

static std::string sfoGet(const std::string &path, const char *key) {
    std::vector<char> buffer(65536, 0); // local: also called from the loading thread
    char *b = buffer.data();
    std::string real = path; // the system keeps param.sfo under /system_data
    if (!real.compare(0, 14, "/user/appmeta/")) real.replace(0, 14, "/system_data/priv/appmeta/");
    FILE *f = fopen(real.c_str(), "rb");
    if (!f) f = fopen(path.c_str(), "rb");
    if (!f) return "";
    size_t n = fread(b, 1, buffer.size() - 1, f);
    fclose(f);
    b[n] = 0;
    auto u32 = [&](size_t o) { uint32_t v = 0; if (o + 4 <= n) memcpy(&v, b + o, 4); return v; };
    uint32_t keys = u32(8), data = u32(12), count = u32(16);
    for (uint32_t i = 0; i < count && i < 64; i++) {
        size_t e = 20 + i * 16, k = keys + (u32(e) & 0xffff), v = data + u32(e + 12);
        if (k < n && v < n && !strcmp(b + k, key)) return b + v;
    }
    return "";
}
// nearest-neighbour load into a w*h XRGB buffer, NULL if missing;
// with alpha the top byte keeps the picture's transparency (0 opaque, 255 clear), which ui::rrect respects
static uint32_t *image(const std::string &path, int w, int h, bool alpha = false) {
    int iw, ih, c, n = alpha ? 4 : 3;
    unsigned char *p = stbi_load(path.c_str(), &iw, &ih, &c, n);
    if (!p) return 0;
    uint32_t *out = (uint32_t *)malloc((size_t)w * h * 4);
    for (int y = 0; out && y < h; y++)
        for (int x = 0; x < w; x++) {
            unsigned char *s = p + ((size_t)(y * ih / h) * iw + x * iw / w) * n;
            out[y * w + x] = (alpha ? (uint32_t)(255 - s[3]) << 24 : 0) | s[0] << 16 | s[1] << 8 | s[2];
        }
    stbi_image_free(p);
    return out;
}
// apps: system app categories (gde, gda...) and homebrew ids; patched games say "gp"
static bool isApp(const ui::Game &g) {
    std::string cat = sfoGet(g.meta + "/param.sfo", "CATEGORY");
    if (cat.size() == 3 && !cat.compare(0, 2, "gd")) return true;
    for (const char *p : {"CUSA", "SLUS", "SLES", "SCUS", "SCES", "SLPS", "SLPM", "SCPS", "NPUB", "NPEB"})
        if (!g.id.compare(0, 4, p)) return false;
    return true;
}
// the user's own choice of tab, which wins over isApp(): one "ID=game" or "ID=media" per line, later lines win
#define SECTIONS DATA_DIR "/sections.txt"
static std::map<std::string, bool> loadSections() { // true: Media tab
    std::map<std::string, bool> out;
    FILE *f = fopen(SECTIONS, "r");
    char line[64];
    while (f && fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (strlen(line) > 10 && line[9] == '=') out[std::string(line, 9)] = !strcmp(line + 10, "media");
    }
    if (f) fclose(f);
    return out;
}
static bool saveSection(const std::string &id, bool media) {
    FILE *f = fopen(SECTIONS, "a");
    if (!f) return false;
    bool ok = fprintf(f, "%s=%s\n", id.c_str(), media ? "media" : "game") > 0;
    return fclose(f) == 0 && ok;
}
static bool byName(const ui::Game &a, const ui::Game &b) { // A-Z, ignoring case
    int c = strcasecmp(a.name.c_str(), b.name.c_str());
    return c ? c < 0 : a.id < b.id;
}
// icon0.png decoded once and kept as raw pixels: reading 190 KB is much faster than decoding a PNG at every start.
// The cache file starts with the PNG's size, so a changed icon is decoded again.
#define ICON_CACHE DATA_DIR "/icons/"
static uint32_t *cachedIcon(const std::string &id, const std::string &png) {
    const size_t pixels = 220 * 220;
    int in = open(png.c_str(), O_RDONLY);
    if (in < 0) return 0;
    off_t pngSize = lseek(in, 0, SEEK_END); // lseek: the SDK's struct stat does not match the PS4 kernel
    close(in);
    std::string file = ICON_CACHE + id + ".raw";
    uint32_t *out = (uint32_t *)malloc(pixels * 4);
    FILE *f = out ? fopen(file.c_str(), "rb") : 0;
    long long saved = -1;
    bool ok = f && fread(&saved, 8, 1, f) == 1 && saved == (long long)pngSize && fread(out, 4, pixels, f) == pixels;
    if (f) fclose(f);
    if (ok) return out;
    free(out);
    out = image(png, 220, 220, true);
    if (!out) return 0;
    mkdir(DATA_DIR, 0777), mkdir(ICON_CACHE, 0777);
    std::string part = file + ".new"; // never leaves a half-written file
    f = fopen(part.c_str(), "wb");
    saved = pngSize;
    if (f) {
        bool good = fwrite(&saved, 8, 1, f) == 1 && fwrite(out, 4, pixels, f) == pixels;
        if (fclose(f) == 0 && good) rename(part.c_str(), file.c_str());
        else unlink(part.c_str());
    }
    return out;
}
static void scan(std::vector<ui::Game> &list, const char *apps, const std::string &meta) {
    DIR *d = opendir(apps);
    if (!d) return;
    while (dirent *e = readdir(d)) {
        std::string id = e->d_name, dir = meta + id;
        if (id.size() != 9 || id == APP_ID) continue;
        char key[16];
        snprintf(key, sizeof(key), "TITLE_%02d", g_language); // title in the system language, if the game has one
        std::string name = g_language >= 0 ? sfoGet(dir + "/param.sfo", key) : "";
        if (name.empty()) name = sfoGet(dir + "/param.sfo", "TITLE");
        if (name.empty()) name = id;
        list.push_back({id, name, dir, cachedIcon(id, dir + "/icon0.png")});
    }
    closedir(d);
}
// PS4 apps that come with the console (in /system_ex/app, not /user/app): shown with the others, on Media
static const char *const SYSTEM_TITLES[] = {"NPXS20111", "NPXS20104", "NPXS20102"}; // Library, Capture Gallery, Internet Browser
static bool systemTitle(const std::string &id) { return !id.compare(0, 4, "NPXS"); } // never deleted
static std::vector<ui::Game> loadGames() {
    std::vector<ui::Game> list;
    scan(list, "/user/app", "/user/appmeta/");
    scan(list, "/mnt/ext0/user/app", "/user/appmeta/external/");
    for (const char *id : SYSTEM_TITLES) {
        std::string dir = std::string("/system_ex/app/") + id + "/sce_sys";
        if (access((dir + "/param.sfo").c_str(), F_OK) != 0) continue; // not on this firmware
        char key[16];
        snprintf(key, sizeof(key), "TITLE_%02d", g_language);
        std::string name = g_language >= 0 ? sfoGet(dir + "/param.sfo", key) : "";
        if (name.empty()) name = sfoGet(dir + "/param.sfo", "TITLE");
        list.push_back({id, name.empty() ? id : name, dir, cachedIcon(id, dir + "/icon0.png")});
    }
    std::sort(list.begin(), list.end(), byName);
    return list;
}
static bool copy(const std::string &from, const std::string &to) {
    int in = open(from.c_str(), O_RDONLY), out = in < 0 ? -1 : open(to.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0777);
    static char b[65536];
    ssize_t n = -1;
    if (out >= 0)
        while ((n = read(in, b, sizeof(b))) > 0)
            if (write(out, b, n) != n) { n = -1; break; }
    if (in >= 0) close(in);
    if (out >= 0) close(out);
    if (n != 0) notify((tr("Copy failed: ", "Ошибка копирования: ") + from).c_str());
    return n == 0;
}
static bool remountSystem() { // nmount with MNT_UPDATE, read-write
    const char *kv[] = {"fstype", "exfatfs", "fspath", "/system", "from", "/dev/da0x4.crypt", "large", "yes",
                        "timezone", "static", "async", "", "ignoreacl", "", "dirmask", "511", "mask", "511"};
    iovec v[18];
    for (int i = 0; i < 18; i++) v[i] = {(void *)kv[i], strlen(kv[i]) + 1};
    long r;
    unsigned char failed;
    long flags = 0x10000; // MNT_UPDATE, third argument goes in rdx
    asm volatile("syscall; setc %1" : "=a"(r), "=q"(failed), "+d"(flags) : "a"(378L), "D"(v), "S"(18L)
                 : "rcx", "r8", "r9", "r10", "r11", "memory");
    if (failed) notify(tr("Remount /system failed, errno", "Не удалось перемонтировать /system, errno"), (unsigned)r);
    return !failed;
}
static bool installDaemon() {
    const std::string app = "/mnt/sandbox/pfsmnt/" APP_ID "-app0/", dst = "/system/vsh/app/" DAEMON_ID "/";
    if (!remountSystem()) return false;
    for (const char *s : {"", "sce_sys", "sce_module", "Media"}) mkdir((dst + s).c_str(), 0777);
    return copy(app + "daemon/daemon.self", dst + "eboot.bin") && copy(app + "Media/jb.prx", dst + "Media/jb.prx") &&
           copy(app + "sce_module/libc.prx", dst + "sce_module/libc.prx") &&
           copy(app + "sce_module/libSceFios2.prx", dst + "sce_module/libSceFios2.prx") &&
           copy("/system/vsh/app/NPXS21007/sce_sys/param.sfo", dst + "sce_sys/param.sfo");
}
static const char *setRedirect(bool on) {
    if (!on) {
        int off = open(PIN_OFF, O_WRONLY | O_CREAT, 0777); // remember the choice
        if (off >= 0) close(off);
        unlink(FLAG);
        return tr("Main menu is not pinned", "Главное меню не зафиксировано");
    }
    unlink(PIN_OFF);
    if (!installDaemon()) return tr("Could not pin the main menu", "Не удалось зафиксировать главное меню");
    int f = open(FLAG, O_WRONLY | O_CREAT, 0777);
    if (f < 0) return tr("Could not write settings", "Не удалось записать настройки");
    close(f);
    int r = launch(DAEMON_ID);
    if (r < 0 && (unsigned)r != 0x8094000c) { // 0x8094000c: already running
        notify(tr("Daemon start error", "Ошибка запуска службы"), r);
        return tr("The main menu pin did not start", "Фиксация главного меню не запустилась");
    }
    return tr("Main menu pinned: the PS button opens PS5Launcher", "Главное меню зафиксировано: кнопка PS открывает PS5Launcher");
}
static bool sameFile(const std::string &a, const std::string &b) {
    FILE *x = fopen(a.c_str(), "rb"), *y = fopen(b.c_str(), "rb");
    bool same = x && y;
    char p[4096], q[4096];
    while (same) {
        size_t n = fread(p, 1, sizeof(p), x), m = fread(q, 1, sizeof(q), y);
        same = n == m && !memcmp(p, q, n);
        if (!n) break;
    }
    if (x) fclose(x);
    if (y) fclose(y);
    return same;
}
static bool daemonAlive() {
    FILE *f = fopen(BEAT, "r");
    long long t = 0;
    if (f) {
        if (fscanf(f, "%lld", &t) != 1) t = 0;
        fclose(f);
    }
    return t && llabs((long long)time(0) - t) < 10;
}
extern "C" int sceLncUtilGetAppId(const char *id);
// always pinned; starts a missing daemon at once, restarts a stuck or outdated one
static void ensurePin() {
    unlink(PIN_OFF); // the main menu is always pinned now; an older "off" choice no longer counts
    bool current = sameFile("/mnt/sandbox/pfsmnt/" APP_ID "-app0/daemon/daemon.self", "/system/vsh/app/" DAEMON_ID "/eboot.bin");
    if (current && access(FLAG, F_OK) == 0 && daemonAlive()) return;
    if (current && sceLncUtilGetAppId(DAEMON_ID) <= 0) { // after a boot: nothing to wait for
        int f = open(FLAG, O_WRONLY | O_CREAT, 0777);
        if (f >= 0) close(f);
        int r = launch(DAEMON_ID);
        if (r < 0 && (unsigned)r != 0x8094000c) notify(tr("Daemon start error", "Ошибка запуска службы"), r);
        return;
    }
    unlink(FLAG); // a daemon that is still running leaves when the flag is gone
    unlink(BEAT);
    sceKernelUsleep(1200000);
    if (!current) { // first start or a new version: install it
        const char *result = setRedirect(true);
        if (access(FLAG, F_OK) != 0) notify(result);
        return;
    }
    int f = open(FLAG, O_WRONLY | O_CREAT, 0777);
    if (f >= 0) close(f);
    int r = launch(DAEMON_ID);
    if (r < 0 && (unsigned)r != 0x8094000c) notify(tr("Daemon start error", "Ошибка запуска службы"), r);
}
