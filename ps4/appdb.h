// The PS4's own app list (an in-memory copy, never written): when titles were installed and last opened,
// and the folders made on the PS4 home screen
#pragma once
#include "details.h"
#include "folders.h"
#define APP_DB "/system_data/priv/mms/app.db"

struct Ps4Folder { std::string name; std::vector<std::string> ids; };
struct AppDb {
    bool ok = false;
    std::map<std::string, long> fresh; // newest of install and last opened, seconds since 1970 (UTC)
    std::vector<Ps4Folder> folders;
};
// "2026-12-02 09:34:39.322" in seconds since 1970; 0 for the 1970 dates the PS4 writes before its clock is set
static long isoTime(const unsigned char *s) {
    int y, mo, d, h = 0, mi = 0, se = 0;
    if (!s || sscanf((const char *)s, "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &se) < 3 || y < 2000) return 0;
    y -= mo <= 2; // days from the civil date (Howard Hinnant)
    long era = y / 400, yoe = y - era * 400, doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return days * 86400 + h * 3600 + mi * 60 + se;
}
static AppDb readAppDb(int user) {
    AppDb out;
    sqlite3 *db = openDbCopy(APP_DB);
    if (!db) return out;
    char sql[256];
    sqlite3_stmt *st = 0;
    snprintf(sql, sizeof(sql), "SELECT titleId, titleName, folderType, parentFolderId, installDate, lastAccessTime "
                               "FROM tbl_appbrowse_%010u ORDER BY positionInFolder", (unsigned)user);
    if (sqlite3_prepare_v2(db, sql, -1, &st, 0) == SQLITE_OK) {
        out.ok = true;
        std::map<std::string, int> folder; // PS4 folder id -> index in out.folders
        std::vector<std::pair<std::string, std::string>> inside; // title, folder id
        while (sqlite3_step(st) == SQLITE_ROW) {
            auto col = [&](int i) { const unsigned char *t = sqlite3_column_text(st, i); return std::string(t ? (const char *)t : ""); };
            std::string id = col(0), parent = col(3);
            if (sqlite3_column_int(st, 2) == 1) { // a folder: its id is in titleId
                folder[id] = out.folders.size();
                out.folders.push_back({col(1), {}});
                continue;
            }
            out.fresh[id] = std::max(isoTime(sqlite3_column_text(st, 4)), isoTime(sqlite3_column_text(st, 5)));
            if (!parent.empty()) inside.push_back({id, parent});
        }
        for (auto &p : inside) {
            auto f = folder.find(p.second);
            if (f != folder.end()) out.folders[f->second].ids.push_back(p.first);
        }
    }
    sqlite3_finalize(st);
    sqlite3_close(db);
    return out;
}
// the PS4's folders into PS5Launcher's, the PS4's own left as they are: a folder of the same name is filled up,
// a title in another PS5Launcher folder moves to the one it has on the PS4; returns how many folders had installed titles
static int importFolders(std::vector<Folder> &folders, const AppDb &db, const std::set<std::string> &installed) {
    int done = 0;
    for (auto &p : db.folders) {
        std::string name = p.name; // stored one per line, tab separated
        for (auto &c : name)
            if (c == '\t' || c == '\n' || c == '\r') c = ' ';
        std::vector<std::string> ids;
        for (auto &id : p.ids)
            if (installed.count(id)) ids.push_back(id);
        if (ids.empty() || name.empty()) continue;
        int to = -1;
        for (int i = 0; i < (int)folders.size(); i++)
            if (folders[i].name == name) to = i;
        if (to < 0) to = folders.size(), folders.push_back({name, {}});
        for (auto &id : ids) {
            for (int i = 0; i < (int)folders.size(); i++)
                if (i != to) folders[i].ids.erase(id);
            folders[to].ids.insert(id);
        }
        done++;
    }
    return done;
}
