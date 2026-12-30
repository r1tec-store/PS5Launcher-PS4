// The PS4's notifications (trophies, downloads, installs...) from an in-memory copy of its database, never written,
// shown in PS5Launcher: a list page, an unread count under the clock and a banner when a new one arrives
#pragma once
#include "details.h"
#define NOTICE_DB "/system_data/priv/mms/notification.db"
#define NOTICE_SEEN DATA_DIR "/notices_seen" // the newest id opened in PS5Launcher: newer ones count as new
#define NOTICE_HIDDEN DATA_DIR "/notices_deleted" // deleted in PS5Launcher, one id per line; the PS4's own list keeps them
#include <set>

struct Notice {
    long id = 0, when = 0; std::string kind, text, titleId, titleName;
    bool own = false, unseen = false, dot = false; // PS5Launcher's own message (id < 0): not opened yet / new on the open page
};

// "[[{"subject_id":32}],[{"subject":"PS5Launcher-2.31.pkg"}]]": the "subject" texts, without the PS4's own glyphs
static std::string noticeText(const char *s) {
    std::string out, part;
    for (const char *p = s ? strstr(s, "\"subject\":\"") : 0; p; p = strstr(p, "\"subject\":\"")) {
        p += 11, part.clear();
        for (; *p && *p != '"'; p++) {
            if (*p != '\\') { part += *p; continue; }
            if (!*++p) break;
            if (*p == 'n' || *p == 't') part += ' ';
            else if (*p == 'u' && strlen(p) >= 5) { // \uXXXX to UTF-8; the private-use glyphs are left out
                unsigned c = strtoul(std::string(p + 1, 4).c_str(), 0, 16);
                p += 4;
                if (c >= 0xe000 && c <= 0xf8ff) continue;
                if (c < 0x80) part += (char)c;
                else if (c < 0x800) part += (char)(0xc0 | c >> 6), part += (char)(0x80 | (c & 63));
                else part += (char)(0xe0 | c >> 12), part += (char)(0x80 | (c >> 6 & 63)), part += (char)(0x80 | (c & 63));
            } else part += *p;
        }
        for (size_t i = 0; i < part.size();) { // glyphs stored as raw UTF-8 too: U+E000..U+F8FF
            unsigned char a = part[i], b = i + 1 < part.size() ? part[i + 1] : 0;
            if (a == 0xee || (a == 0xef && b >= 0x80 && b <= 0xa3)) part.erase(i, 3);
            else i++;
        }
        size_t a = part.find_first_not_of(' '), b = part.find_last_not_of(' ');
        if (a == std::string::npos) continue;
        if (!out.empty()) out += " - ";
        out += part.substr(a, b - a + 1);
    }
    return out;
}
static const char *noticeKind(const std::string &target) {
    return target == "TROPHY" ? tr("Trophy", "Трофей") : target == "DOWNLOAD" ? tr("Download", "Загрузка")
         : target == "HINT" ? tr("Tip", "Совет") : target == "FRIEND" ? tr("Friend", "Друг") : tr("Notification", "Уведомление");
}
// the newest first, at most 30, for this user or for everyone, without the ones deleted in PS5Launcher
static std::vector<Notice> readNotices(int user, const std::set<long> &hidden) {
    std::vector<Notice> out;
    sqlite3 *db = openDbCopy(NOTICE_DB);
    if (!db) return out;
    sqlite3_stmt *st = 0;
    const char *sql = "SELECT id, setting_target, subject, title_id, title_name, sent_date FROM notification "
                      "WHERE delete_flag = 0 AND (user_id = -1 OR user_id = ?) ORDER BY id DESC";
    if (sqlite3_prepare_v2(db, sql, -1, &st, 0) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, (unsigned)user);
        while (out.size() < 30 && sqlite3_step(st) == SQLITE_ROW) {
            if (hidden.count(sqlite3_column_int64(st, 0))) continue;
            auto col = [&](int i) { const unsigned char *t = sqlite3_column_text(st, i); return std::string(t ? (const char *)t : ""); };
            Notice n;
            n.id = sqlite3_column_int64(st, 0), n.kind = noticeKind(col(1)), n.text = noticeText(col(2).c_str());
            n.titleId = col(3), n.titleName = col(4), n.when = sqlite3_column_int64(st, 5);
            if (n.text.empty()) n.text = n.titleName;
            if (!n.text.empty()) out.push_back(n);
        }
    }
    sqlite3_finalize(st);
    sqlite3_close(db);
    return out;
}
static long noticesSeen() {
    long id = 0;
    FILE *f = fopen(NOTICE_SEEN, "r");
    if (f && fscanf(f, "%ld", &id) != 1) id = 0;
    if (f) fclose(f);
    return id;
}
static void setNoticesSeen(long id) {
    mkdir(DATA_DIR, 0777);
    FILE *f = fopen(NOTICE_SEEN, "w");
    if (f) fprintf(f, "%ld\n", id), fclose(f);
}
static std::set<long> deletedNotices() {
    std::set<long> out;
    long id;
    FILE *f = fopen(NOTICE_HIDDEN, "r");
    while (f && fscanf(f, "%ld", &id) == 1) out.insert(id);
    if (f) fclose(f);
    return out;
}
static bool saveDeletedNotices(const std::set<long> &ids) { // write aside, then replace
    mkdir(DATA_DIR, 0777);
    FILE *f = fopen(NOTICE_HIDDEN ".tmp", "w");
    if (!f) return false;
    bool ok = true;
    for (long id : ids) ok = fprintf(f, "%ld\n", id) > 0 && ok;
    ok = fclose(f) == 0 && ok;
    return ok && rename(NOTICE_HIDDEN ".tmp", NOTICE_HIDDEN) == 0;
}
static int unreadNotices(const std::vector<Notice> &list, long seen) {
    int n = 0;
    for (auto &x : list) n += x.own ? x.unseen : x.id > seen;
    return n;
}
static std::string ago(long when) { // "5 min ago", "3 h ago", or the date
    long s = (long)::time(0) - when;
    char b[32];
    if (when <= 0 || s < 0) return "";
    if (s < 60) return tr("now", "сейчас");
    if (s < 3600) snprintf(b, sizeof(b), tr("%ld min ago", "%ld мин назад"), s / 60);
    else if (s < 86400) snprintf(b, sizeof(b), tr("%ld h ago", "%ld ч назад"), s / 3600);
    else {
        time_t t = when;
        strftime(b, sizeof(b), "%d.%m.%Y", localtime(&t));
    }
    return b;
}
static const uint32_t *noticeIcon(const Notice &n, const std::vector<ui::Game> &all) {
    for (auto &g : all)
        if (!n.titleId.empty() && g.id == n.titleId) return g.icon;
    return 0;
}
static void drawNotices(uint32_t *fb, FT_Face f, const uint32_t *base, const std::vector<Notice> &list, long seen,
                        const std::vector<ui::Game> &all, int row, int top, const std::set<long> &picked) {
    using namespace ui;
    memcpy(fb, base, W * H * 4);
    text(fb, f, 48, 96, 110, tr("Notifications", "Уведомления"), 0xffffff, 255);
    rrect(fb, 96, 160, 1728, 790, 28, 0x000000, 130);
    if (list.empty()) text(fb, f, 34, 140, 260, tr("No notifications", "Уведомлений нет"), 0xffffff, 220);
    for (int i = top; i < (int)list.size() && i < top + 6; i++) {
        const Notice &n = list[i];
        int y = 180 + (i - top) * 126;
        if (i == row) rrect(fb, 112, y + 6, 1696, 114, 20, 0xffffff, 60);
        bool on = picked.count(n.id);
        rrect(fb, 136, y + 43, 40, 40, 10, 0xffffff, on ? 255 : 70); // check box
        if (on)
            for (int k = 0; k < 24; k++) // check mark
                rrect(fb, 144 + k, y + 43 + (k < 8 ? 18 + k : 26 - (k - 8)), 5, 5, 2, 0x10131c, 255);
        rrect(fb, 200, y + 18, 88, 88, 18, 0x46557a, 255, noticeIcon(n, all));
        if (n.own ? n.dot : n.id > seen) rrect(fb, 304, y + 34, 14, 14, 7, 0x8fb4ff, 255); // new since last time
        text(fb, f, 24, 328, y + 48, n.kind + (n.titleName.empty() || n.titleName == n.text ? "" : "  " + clip(n.titleName, 40)), 0x8fb4ff, 230);
        text(fb, f, 32, 316, y + 92, clip(n.text, 66), 0xffffff, 255);
        std::string when = ago(n.when);
        text(fb, f, 24, 1790 - width(f, 24, when), y + 48, when, 0xffffff, 150);
    }
    int x = icon(fb, f, 2, 96, 996);
    x = text(fb, f, 28, x, 1028, tr("Select", "Отметить"), 0xffffff, 220) + 48;
    x = icon(fb, f, 3, x, 996);
    x = text(fb, f, 28, x, 1028, picked.empty() ? tr("Delete", "Удалить") : std::string(tr("Delete", "Удалить")) + " (" + std::to_string(picked.size()) + ")", 0xffffff, 220) + 48;
    x = icon(fb, f, 4, x, 996);
    x = text(fb, f, 28, x, 1028, tr("Delete all", "Удалить все"), 0xffffff, 220) + 48;
    x = icon(fb, f, 5, x, 996);
    x = text(fb, f, 28, x, 1028, tr("More", "Ещё"), 0xffffff, 220) + 48;
    x = icon(fb, f, 6, x, 996);
    text(fb, f, 28, x, 1028, tr("Back", "Назад"), 0xffffff, 220);
}
// a new notification arrived while PS5Launcher is in front: a card at the top for a few seconds
static void drawNoticeBanner(uint32_t *fb, FT_Face f, const Notice &n, const std::vector<ui::Game> &all) {
    using namespace ui;
    std::string line = clip(n.text, 60);
    int w = std::max(width(f, 30, line), width(f, 24, n.kind)) + 180, x = (W - w) / 2;
    rrect(fb, x, 40, w, 120, 30, 0x10162a, 245);
    rrect(fb, x + 20, 56, 88, 88, 18, 0x46557a, 255, noticeIcon(n, all));
    text(fb, f, 24, x + 132, 88, n.kind, 0x8fb4ff, 230);
    text(fb, f, 30, x + 132, 130, line, 0xffffff, 255);
}
