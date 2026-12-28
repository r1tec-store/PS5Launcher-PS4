// PS5-style page for one app: information and trophies (read-only)
#pragma once
#include <fcntl.h>
#include <strings.h>
#include <atomic>
#include <map>
#include <vector>
#include <sqlite3.h>
#include <pthread.h>
#include "art.h"
#include "clock.h"

struct Trophy { std::string name, text; int grade; bool unlocked; std::string when; };
struct Details {
    std::vector<std::pair<std::string, std::string>> info;
    std::vector<Trophy> trophies;
    int last = -1;       // index of the trophy earned last
    std::string lastRaw; // its UTC time
};
static uint64_t fileSize(const std::string &path) { // lseek: the SDK's struct stat does not match the PS4 kernel
    int f = open(path.c_str(), O_RDONLY);
    if (f < 0) return 0;
    off_t n = lseek(f, 0, SEEK_END);
    close(f);
    return n > 0 ? n : 0;
}
static std::string commId(const std::string &id) { // trophy set id from npbind.dat
    for (const char *dir : {"/system_data/priv/appmeta/", "/user/appmeta/", // games on extended storage too
                            "/system_data/priv/appmeta/external/", "/user/appmeta/external/"}) {
        FILE *f = fopen((dir + id + "/npbind.dat").c_str(), "rb");
        if (!f) continue;
        char b[4096];
        size_t n = fread(b, 1, sizeof(b), f);
        fclose(f);
        for (size_t i = 0; i + 12 <= n; i++)
            if (!memcmp(b + i, "NPWR", 4)) return std::string(b + i, 12);
    }
    return "";
}
static std::string column(sqlite3_stmt *s, int i) {
    const unsigned char *t = sqlite3_column_text(s, i);
    return t ? (const char *)t : "";
}
static pthread_mutex_t trophyLock = PTHREAD_MUTEX_INITIALIZER; // SQLite is built single-threaded
static bool readFile(const char *path, std::vector<unsigned char> &out) {
    out.clear();
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    unsigned char b[65536];
    size_t n;
    while ((n = fread(b, 1, sizeof(b), f)) > 0) out.insert(out.end(), b, b + n);
    bool ok = !ferror(f);
    fclose(f);
    return ok;
}
// The database is in WAL mode: trophies earned lately sit in "-wal" until the system copies them over.
// Puts every committed page from it into the image (SQLite's WAL format: header, then frame header + page).
static void applyWal(std::vector<unsigned char> &db, const char *path) {
    std::vector<unsigned char> w;
    if (!readFile(path, w) || w.size() < 32) return;
    auto be = [&](size_t o) { return (uint32_t)w[o] << 24 | w[o + 1] << 16 | w[o + 2] << 8 | w[o + 3]; };
    auto le = [&](size_t o) { return (uint32_t)w[o + 3] << 24 | w[o + 2] << 16 | w[o + 1] << 8 | w[o]; };
    uint32_t magic = be(0), page = be(8);
    if ((magic | 1) != 0x377f0683 || page < 512 || page > 65536 || (page & (page - 1))) return;
    bool big = magic & 1;
    uint32_t s0 = 0, s1 = 0;
    auto sum = [&](size_t o, size_t len) {
        for (size_t i = o; i < o + len; i += 8) {
            s0 += (big ? be(i) : le(i)) + s1;
            s1 += (big ? be(i + 4) : le(i + 4)) + s0;
        }
    };
    sum(0, 24);
    if (s0 != be(24) || s1 != be(28)) return; // not a valid log: the database file alone
    std::map<uint32_t, size_t> pending, committed; // page number -> where its data starts in w
    uint32_t pages = 0;                            // database size after the last commit
    for (size_t o = 32; o + 24 + page <= w.size(); o += 24 + page) {
        if (memcmp(&w[o + 8], &w[16], 8)) break; // salt of an older log: the rest is stale
        sum(o, 8), sum(o + 24, page);
        if (s0 != be(o + 16) || s1 != be(o + 20)) break; // torn or half-written frame
        pending[be(o)] = o + 24;
        if (be(o + 4)) { // a commit: everything up to here is real
            for (auto &p : pending) committed[p.first] = p.second;
            pending.clear(), pages = be(o + 4);
        }
    }
    if (!pages) return;
    db.resize((size_t)pages * page, 0);
    for (auto &p : committed)
        if (p.first && p.first <= pages) memcpy(&db[(size_t)(p.first - 1) * page], &w[p.second], page);
}
// in-memory copy of a system database, never writes to the file
static sqlite3 *openDbCopy(const char *path) {
    char wal[160];
    snprintf(wal, sizeof(wal), "%s-wal", path);
    std::vector<unsigned char> file;
    if (!readFile(path, file) || file.size() <= 20) return nullptr;
    applyWal(file, wal);
    unsigned char *data = (unsigned char *)sqlite3_malloc64(file.size());
    if (!data) return nullptr;
    memcpy(data, file.data(), file.size());
    data[18] = data[19] = 1; // read it as an ordinary database: the log is already in
    sqlite3 *db = 0;
    sqlite3_open(":memory:", &db);
    if (sqlite3_deserialize(db, "main", data, file.size(), file.size(), SQLITE_DESERIALIZE_FREEONCLOSE | SQLITE_DESERIALIZE_READONLY) != SQLITE_OK)
        return sqlite3_close(db), nullptr;
    return db;
}
// the system copies trophies in here only now and then: it can lag far behind (see trophySummary)
static sqlite3 *openTrophyDb(int user) {
    char path[128];
    snprintf(path, sizeof(path), "/user/home/%08x/trophy/db/trophy_local.db", user);
    return openDbCopy(path);
}
// what the system itself counts as earned, kept up to date on every unlock:
// {"format":1,"earnedTrophies":{"platinum":0,"gold":0,"silver":5,"bronze":53}}
static bool trophySummary(int user, int got[5]) {
    char path[128], b[512] = {0};
    snprintf(path, sizeof(path), "/user/home/%08x/trophy/data/sce_trop/trpsummary.dat", user);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    size_t n = fread(b, 1, sizeof(b) - 1, f);
    fclose(f);
    b[n] = 0;
    const char *key[5] = {"", "\"platinum\":", "\"gold\":", "\"silver\":", "\"bronze\":"};
    for (int i = 1; i < 5; i++) {
        const char *p = strstr(b, key[i]);
        if (!p) return false;
        got[i] = atoi(p + strlen(key[i]));
    }
    return true;
}
// the system's list of saves: how many this title has, their size and the last time one was written
static void saveInfo(int user, const std::string &id, std::string &saves, std::string &when) {
    char path[128];
    snprintf(path, sizeof(path), "/system_data/savedata/%08x/db/user/savedata.db", user);
    sqlite3 *db = openDbCopy(path);
    sqlite3_stmt *s = 0;
    int count = 0;
    long long kib = 0;
    std::string last;
    if (db && sqlite3_prepare_v2(db, "SELECT count(*), sum(size_kib), max(mtime) FROM savedata WHERE title_id = ?1 OR game_title_id = ?1",
                                 -1, &s, 0) == SQLITE_OK) {
        sqlite3_bind_text(s, 1, id.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(s) == SQLITE_ROW) count = sqlite3_column_int(s, 0), kib = sqlite3_column_int64(s, 1), last = column(s, 2);
    }
    sqlite3_finalize(s);
    sqlite3_close(db);
    if (!count) {
        saves = db ? tr("None", "Нет") : tr("unknown", "неизвестно");
        when = "-";
        return;
    }
    char b[64];
    snprintf(b, sizeof(b), kib >= 1048576 ? "%d  (%.1f GB)" : "%d  (%.0f MB)", count, kib >= 1048576 ? kib / 1048576.0 : kib / 1024.0);
    saves = b;
    when = localStamp(last);
    if (when.empty()) when = "-";
}
// same tables and columns as Apollo Save Tool reads; the callback gets every trophy of one set (or of all, set < 0)
template <class F> static void readTrophies(sqlite3 *db, int set, F add) {
    sqlite3_stmt *s = 0;
    char q[224];
    bool dated = false;
    for (const char *column : {"time_unlocked", "''"}) { // an older table without the date still lists
        snprintf(q, sizeof(q), "SELECT title_id, title, description, grade, unlocked, %s FROM tbl_trophy_flag "
                               "WHERE grade BETWEEN 1 AND 4 AND (%d < 0 OR title_id = %d)", column, set, set);
        if ((dated = sqlite3_prepare_v2(db, q, -1, &s, 0) == SQLITE_OK)) break;
    }
    while (dated && sqlite3_step(s) == SQLITE_ROW) {
        bool unlocked = sqlite3_column_int(s, 4) != 0;
        std::string raw = unlocked ? column(s, 5) : "";
        add(sqlite3_column_int(s, 0), Trophy{column(s, 1), column(s, 2), sqlite3_column_int(s, 3), unlocked, localStamp(raw)}, raw);
    }
    sqlite3_finalize(s);
}
static void loadTrophies(Details &d, const ui::Game &g, int user) {
    sqlite3 *db = openTrophyDb(user);
    sqlite3_stmt *s = 0;
    if (db) {
        std::string np = commId(g.id);
        int set = -1;
        if (sqlite3_prepare_v2(db, "SELECT id, trophy_title_id, title FROM tbl_trophy_title WHERE status = 0", -1, &s, 0) == SQLITE_OK)
            while (sqlite3_step(s) == SQLITE_ROW)
                if (np.empty() ? !strcasecmp(column(s, 2).c_str(), g.name.c_str()) : !column(s, 1).compare(0, 12, np))
                    set = sqlite3_column_int(s, 0);
        sqlite3_finalize(s);
        if (set >= 0) readTrophies(db, set, [&](int, const Trophy &t, const std::string &raw) {
            if (t.unlocked && (d.last < 0 || raw > d.lastRaw)) d.last = d.trophies.size(), d.lastRaw = raw;
            d.trophies.push_back(t);
        });
    }
    sqlite3_close(db);
}
static uint64_t titleBytes(const ui::Game &g) { // the game and its update, 0 for a disc
    std::string root = g.meta.find("external") != std::string::npos ? "/mnt/ext0/user/" : "/user/";
    return fileSize(root + "app/" + g.id + "/app.pkg") + fileSize(root + "patch/" + g.id + "/patch.pkg");
}
static Details loadDetails(const ui::Game &g, int user) {
    Details d;
    bool ext = g.meta.find("external") != std::string::npos;
    std::string sfo = g.meta + "/param.sfo";
    uint64_t bytes = titleBytes(g);
    char size[32];
    snprintf(size, sizeof(size), bytes >> 30 ? tr("%.1f GB", "%.1f ГБ") : tr("%.0f MB", "%.0f МБ"), bytes >> 30 ? bytes / 1073741824.0 : bytes / 1048576.0);
    d.info = {{tr("Title ID", "ID игры"), g.id}, {tr("Version", "Версия"), sfoGet(sfo, "APP_VER")},
              {tr("Size", "Размер"), bytes >> 20 ? size : tr("unknown (disc?)", "неизвестно (диск?)")},
              {tr("Storage", "Хранилище"), ext ? tr("External", "Внешнее") : tr("Internal", "Внутреннее")},
              {tr("Category", "Категория"), sfoGet(sfo, "CATEGORY")}, {"Content ID", sfoGet(sfo, "CONTENT_ID")}};
    pthread_mutex_lock(&trophyLock); // SQLite: one thread at a time
    std::string saves, when;
    saveInfo(user, g.id, saves, when);
    d.info.push_back({tr("Saved data", "Сохранения"), saves});
    d.info.push_back({tr("Last saved", "Последнее сохранение"), when});
    loadTrophies(d, g, user);
    pthread_mutex_unlock(&trophyLock);
    return d;
}
// mode 1: information only, mode 2: trophies only
static void drawDetails(uint32_t *fb, FT_Face f, const uint32_t *base, const ui::Game &g, const Details &d, int scroll, int mode) {
    using namespace ui;
    memcpy(fb, base, W * H * 4);
    rrect(fb, 96, 80, 220, 220, 32, 0x46557a, 255, g.icon);
    text(fb, f, 60, 352, 180, clip(g.name, 48), 0xffffff, 255);
    text(fb, f, 28, 354, 232, g.id, 0xffffff, 160);
    rrect(fb, 96, 340, 1728, 660, 28, 0x000000, 130);
    if (mode == 1) {
        for (int i = 0; i < (int)d.info.size(); i++) { // two columns
            int x = 144 + i / 3 * 580, y = 420 + i % 3 * 190; // three columns
            text(fb, f, 26, x, y, d.info[i].first, 0xffffff, 140);
            text(fb, f, i == 5 ? 28 : 40, x, y + 54, d.info[i].second, 0xffffff, 255);
        }
        return;
    }
    int total = d.trophies.size(), done = 0, got[5] = {0};
    for (auto &t : d.trophies)
        if (t.unlocked) done++, got[t.grade > 0 && t.grade < 5 ? t.grade : 0]++;
    if (!total) return (void)text(fb, f, 34, 140, 420, tr("No trophies found for this app", "Трофеи для этого приложения не найдены"), 0xffffff, 220);
    char head[96];
    snprintf(head, sizeof(head), "%s  %d / %d   %d%%", tr("Trophies", "Трофеи"), done, total, done * 100 / total);
    text(fb, f, 36, 140, 405, head, 0xffffff, 255);
    for (int i = 1; i < 5; i++) {
        art::draw(fb, i, 1394 + (i - 1) * 100, 368, 44, 255);
        text(fb, f, 28, 1440 + (i - 1) * 100, 402, std::to_string(got[i]), 0xffffff, 255);
    }
    rrect(fb, 140, 432, 1640, 8, 4, 0xffffff, 60);
    if (done) rrect(fb, 140, 432, 1640 * done / total < 8 ? 8 : 1640 * done / total, 8, 4, 0xffffff, 255);
    for (int i = 0; i < 6 && scroll + i < total; i++) {
        const Trophy &t = d.trophies[scroll + i];
        int y = 462 + i * 86, a = t.unlocked ? 255 : 120;
        art::draw(fb, t.grade, 136, y + 6, 68, t.unlocked ? 255 : 80);
        text(fb, f, 30, 224, y + 34, clip(t.name, 80), 0xffffff, a);
        text(fb, f, 22, 224, y + 66, clip(t.text, 100), 0xffffff, a * 3 / 4);
        if (!t.unlocked) continue;
        std::string got = tr("Earned", "Получен"), when = t.when.empty() ? tr("date unknown", "дата неизвестна") : t.when;
        text(fb, f, 24, 1780 - width(f, 24, got), y + 34, got, 0x2ecc71, 255);
        text(fb, f, 22, 1780 - width(f, 22, when), y + 66, when, 0xffffff, 180);
    }
}
static void cardText(const Details &d, std::string &info, std::string &trophies, int &percent) {
    info = d.info[0].second + "   " + tr("Version ", "Версия ") + d.info[1].second + "   " + d.info[2].second;
    int total = d.trophies.size(), done = 0;
    ui::TrophyCard &card = ui::trophyCard;
    card = ui::TrophyCard();
    card.cup = art::draw;
    for (auto &t : d.trophies)
        if (t.unlocked) done++, card.got[t.grade > 0 && t.grade < 5 ? t.grade : 0]++;
    if (d.last >= 0) {
        const Trophy &t = d.trophies[d.last];
        card.name = t.name, card.grade = t.grade;
        card.when = t.when.empty() ? tr("date unknown", "дата неизвестна") : std::string(tr("Earned ", "Получен ")) + t.when;
    }
    percent = total ? done * 100 / total : -1;
    trophies = total ? std::to_string(done) + " / " + std::to_string(total) + tr(" earned", " получено") : tr("No trophies", "Нет трофеев");
}
struct DetailsLoader { // reads details in a thread so the home screen never stalls
    std::atomic<int> state{0}; // 0 idle, 1 working, 2 ready
    ui::Game game;
    int user = 0;
    Details out;
    static void *work(void *arg) {
        DetailsLoader *l = (DetailsLoader *)arg;
        l->out = loadDetails(l->game, l->user);
        l->state = 2;
        return 0;
    }
    void request(const ui::Game &g, int u) {
        game = g, game.icon = 0, user = u, state = 1;
        pthread_t t;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 1 << 20); // SQLite needs more than the default
        if (pthread_create(&t, &attr, work, this)) state = 0;
        else pthread_detach(t);
        pthread_attr_destroy(&attr);
    }
};
