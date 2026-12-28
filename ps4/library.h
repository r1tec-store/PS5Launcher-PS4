// PS5-style Library: a tile at the end of the home row and a full-screen grid of every installed title,
// in three sections (All, Games, Apps), each with its own sort order
#pragma once
#include "folders.h"
#include "details.h"

#define LIBRARY_ID "L:" // the tile's id; counts[] marks it with LIBRARY_TILE
#define LIB_SORT DATA_DIR "/libsort.txt" // one sort per section: "0 1 0"
const int LIBRARY_TILE = -2, LIB_COLS = 6, LIB_ROWS = 3;
enum LibSort { LIB_RECENT, LIB_AZ, LIB_ZA, LIB_SIZE, LIB_SORTS };

// 220x220 tile: a 3x3 grid of squares on the folder colour
static uint32_t *libraryIcon() {
    uint32_t *out = (uint32_t *)malloc(220 * 220 * 4);
    if (!out) return 0;
    for (int i = 0; i < 220 * 220; i++) out[i] = 0x1c2c55;
    for (int k = 0; k < 9; k++) {
        int x0 = 44 + (k % 3) * 46, y0 = 44 + (k / 3) * 46;
        for (int y = 0; y < 38; y++)
            for (int x = 0; x < 38; x++) out[(y0 + y) * 220 + x0 + x] = 0xd5e3ff;
    }
    return out;
}
static const char *sectionName(int s) {
    return s == 1 ? tr("Games", "Игры") : s == 2 ? tr("Apps", "Приложения") : tr("All", "Все");
}
static const char *sortName(int k) {
    return k == LIB_AZ ? tr("Name A-Z", "Название А-Я") : k == LIB_ZA ? tr("Name Z-A", "Название Я-А")
         : k == LIB_SIZE ? tr("Size", "Размер") : tr("Recent", "Недавние");
}

struct Library {
    int section = 0, sorts[3] = {0, 0, 0};
    int row = 0, top = 0, focus = 0;     // focus: 0 the grid, 1 the sections, 2 the sort button
    std::map<std::string, uint64_t> bytes; // measured once, for the size order
    std::vector<const ui::Game *> list;

    void loadSorts() {
        FILE *f = fopen(LIB_SORT, "r");
        if (f && fscanf(f, "%d %d %d", &sorts[0], &sorts[1], &sorts[2]) != 3) sorts[0] = sorts[1] = sorts[2] = 0;
        if (f) fclose(f);
        for (int &k : sorts)
            if (k < 0 || k >= LIB_SORTS) k = 0;
    }
    bool saveSorts() {
        FILE *f = fopen(LIB_SORT, "w");
        if (!f) return false;
        bool ok = fprintf(f, "%d %d %d\n", sorts[0], sorts[1], sorts[2]) > 0;
        return fclose(f) == 0 && ok;
    }
    // the titles of the section in its order; "fresh" as freshness() gives it
    void refresh(const std::vector<ui::Game> &all, const std::set<std::string> &apps, const std::map<std::string, long> &fresh) {
        list.clear();
        for (auto &g : all)
            if (section == 0 || (apps.count(g.id) != 0) == (section == 2)) list.push_back(&g);
        int k = sorts[section];
        if (k == LIB_SIZE)
            for (auto *g : list)
                if (!bytes.count(g->id)) bytes[g->id] = titleBytes(*g);
        auto name = [](const ui::Game *a, const ui::Game *b) { return strcasecmp(a->name.c_str(), b->name.c_str()) < 0; };
        std::stable_sort(list.begin(), list.end(), name);
        if (k == LIB_ZA) std::reverse(list.begin(), list.end());
        auto at = [&](const ui::Game *g) { auto i = fresh.find(g->id); return i == fresh.end() ? 0L : i->second; };
        if (k == LIB_RECENT) std::stable_sort(list.begin(), list.end(), [&](const ui::Game *a, const ui::Game *b) { return at(a) > at(b); });
        if (k == LIB_SIZE) std::stable_sort(list.begin(), list.end(), [&](const ui::Game *a, const ui::Game *b) { return bytes[a->id] > bytes[b->id]; });
        if (row >= (int)list.size()) row = list.empty() ? 0 : list.size() - 1;
        if (row / LIB_COLS < top) top = row / LIB_COLS;
        if (row / LIB_COLS >= top + LIB_ROWS) top = row / LIB_COLS - LIB_ROWS + 1;
    }
    // what the pad did: 0 nothing, 1 redraw, 2 the list changed (refresh it), 3 open list[row]
    int input(unsigned down, std::string &status) {
        int n = list.size(), was = row, wasFocus = focus, wasSection = section;
        bool square = down & ORBIS_PAD_BUTTON_SQUARE, cross = down & ORBIS_PAD_BUTTON_CROSS;
        if (focus == 1) { // the sections
            if ((down & ORBIS_PAD_BUTTON_UP) && section > 0) section--;
            if ((down & ORBIS_PAD_BUTTON_DOWN) && section < 2) section++;
            if (down & (ORBIS_PAD_BUTTON_RIGHT | ORBIS_PAD_BUTTON_CROSS)) focus = 0;
        } else if (focus == 2) { // the sort button
            if (down & ORBIS_PAD_BUTTON_DOWN) focus = 0;
            if (down & ORBIS_PAD_BUTTON_LEFT) focus = 1;
            square = square || cross;
        } else {
            if (down & ORBIS_PAD_BUTTON_LEFT) {
                if (row % LIB_COLS) row--;
                else focus = 1;
            }
            if ((down & ORBIS_PAD_BUTTON_RIGHT) && row + 1 < n && (row + 1) % LIB_COLS) row++;
            if (down & ORBIS_PAD_BUTTON_UP) {
                if (row >= LIB_COLS) row -= LIB_COLS;
                else focus = 2;
            }
            if ((down & ORBIS_PAD_BUTTON_DOWN) && row / LIB_COLS < (n - 1) / LIB_COLS)
                row = row + LIB_COLS < n ? row + LIB_COLS : n - 1; // the last row may be short
            if (cross && n) return 3;
        }
        if (square) { // next order for this section, remembered
            sorts[section] = (sorts[section] + 1) % LIB_SORTS, row = top = 0;
            if (!saveSorts()) status = tr("Could not save the setting", "Не удалось сохранить настройку");
            return 2;
        }
        if (section != wasSection) { row = top = 0; return 2; }
        if (row / LIB_COLS < top) top = row / LIB_COLS;
        if (row / LIB_COLS >= top + LIB_ROWS) top = row / LIB_COLS - LIB_ROWS + 1;
        return was != row || wasFocus != focus;
    }
};

static void drawGameLibrary(uint32_t *fb, FT_Face f, const uint32_t *base, const Library &lib, const std::vector<ui::Game> &all,
                        const std::set<std::string> &apps, const std::set<std::string> &running) {
    using namespace ui;
    memcpy(fb, base, W * H * 4);
    text(fb, f, 48, 96, 110, tr("Library", "Библиотека"), 0xffffff, 255);
    for (int s = 0; s < 3; s++) { // the sections on the left, with how many titles each has
        int n = 0, y = 190 + s * 84;
        for (auto &g : all) n += s == 0 || (apps.count(g.id) != 0) == (s == 2);
        bool on = s == lib.section;
        if (on) rrect(fb, 80, y, 280, 66, 20, 0xffffff, lib.focus == 1 ? 90 : 40);
        text(fb, f, 30, 104, y + 44, sectionName(s), 0xffffff, on ? 255 : 170);
        std::string count = std::to_string(n);
        text(fb, f, 26, 336 - width(f, 26, count), y + 43, count, 0xffffff, on ? 220 : 130);
    }
    // the sort button at the top right: Square, or Up from the first row and X
    std::string sort = std::string(tr("Sort: ", "Сортировка: ")) + sortName(lib.sorts[lib.section]);
    int w = width(f, 28, sort) + 100, x0 = W - 96 - w;
    rrect(fb, x0, 62, w, 64, 32, 0xffffff, lib.focus == 2 ? 255 : 40);
    icon(fb, f, 3, x0 + 14, 72);
    text(fb, f, 28, x0 + 72, 104, sort, lib.focus == 2 ? 0x10131c : 0xffffff, 255);

    auto &list = lib.list;
    if (list.empty()) text(fb, f, 34, 420, 260, tr("Nothing installed", "Нет установленных игр и приложений"), 0xffffff, 220);
    for (int i = lib.top * LIB_COLS; i < (int)list.size() && i < (lib.top + LIB_ROWS) * LIB_COLS; i++) {
        int c = i % LIB_COLS, r = i / LIB_COLS - lib.top, x = 420 + c * 250, y = 170 + r * 280;
        bool here = i == lib.row && lib.focus == 0;
        if (here) rrect(fb, x - 8, y - 8, 216, 216, 34, 0xffffff, 255), unfill(fb, base, x, y, 200, 200, 28);
        rrect(fb, x, y, 200, 200, 28, 0x46557a, 255, list[i]->icon);
        if (running.count(list[i]->id)) rrect(fb, x + 172, y - 6, 30, 30, 15, 0x2ecc71, 255);
        text(fb, f, 24, x, y + 240, clip(list[i]->name, 16), 0xffffff, here ? 255 : 170);
    }
    int x = icon(fb, f, 2, 96, 996);
    x = text(fb, f, 28, x, 1028, tr("Open", "Открыть"), 0xffffff, 220) + 48;
    x = icon(fb, f, 3, x, 996);
    x = text(fb, f, 28, x, 1028, tr("Sort", "Сортировка"), 0xffffff, 220) + 48;
    x = icon(fb, f, 6, x, 996);
    text(fb, f, 28, x, 1028, tr("Back", "Назад"), 0xffffff, 220);
}
