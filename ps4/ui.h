// PS5-style home screen. Draws into a 1920x1080 XRGB buffer (same code on PS4 and PC).
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <string>
#include <set>
#include <vector>
#include <map>
#include <ft2build.h>
#include FT_FREETYPE_H
#include "i18n.h"
#include "arabic.h"

namespace ui {
const int W = 1920, H = 1080;
struct Game { std::string id, name, meta; uint32_t *icon; };

static uint32_t mix(uint32_t a, uint32_t b, int t) { // t: 0..255
    uint32_t rb = (((a & 0xff00ff) * (255 - t) + (b & 0xff00ff) * t) >> 8) & 0xff00ff;
    uint32_t g = (((a & 0x00ff00) * (255 - t) + (b & 0x00ff00) * t) >> 8) & 0x00ff00;
    return rb | g;
}
static void put(uint32_t *fb, int x, int y, uint32_t c, int a) {
    if (a <= 0 || x < 0 || y < 0 || x >= W || y >= H) return;
    fb[y * W + x] = a >= 255 ? c : mix(fb[y * W + x], c, a);
}
// rounded rectangle; img (220x220) is stretched over it when given
static void rrect(uint32_t *fb, int x, int y, int w, int h, int r, uint32_t c, int a, const uint32_t *img = 0) {
    if (a <= 0 || w <= 0 || h <= 0) return;
    int i0 = x < 0 ? -x : 0, i1 = x + w > W ? W - x : w, j0 = y < 0 ? -y : 0, j1 = y + h > H ? H - y : h;
    if (i0 >= i1 || j0 >= j1) return;
    static int column[W]; // image column for every pixel column, so no division per pixel
    if (img)
        for (int i = i0; i < i1; i++) column[i] = i * 220 / w;
    for (int j = j0; j < j1; j++) {
        uint32_t *line = fb + (y + j) * W + x;
        const uint32_t *src = img ? img + j * 220 / h * 220 : 0;
        int dy = j < r ? r - j : (j >= h - r ? j - (h - r - 1) : 0);
        auto corner = [&](int i) { // smooth rounded corners
            int dx = i < r ? r - i : (i >= w - r ? i - (w - r - 1) : 0);
            float cov = dx && dy ? 0.5f + r - sqrtf((float)(dx * dx + dy * dy)) : 1.f;
            int k = cov < 1 ? (int)(a * cov) : a;
            if (cov > 0 && src) put(fb, x + i, y + j, src[column[i]] & 0xffffff, k * (255 - (int)(src[column[i]] >> 24)) / 255);
            else if (cov > 0) put(fb, x + i, y + j, c, k);
        };
        int left = dy ? r : 0, right = dy ? w - r : w; // the straight part of this line
        if (left < i0) left = i0;
        if (right > i1) right = i1;
        if (left > right) left = right = i1;
        for (int i = i0; i < left; i++) corner(i);
        if (a >= 255) {
            if (src)
                for (int i = left; i < right; i++) { // see-through parts of the picture stay see-through
                    uint32_t p = src[column[i]], t = p >> 24;
                    line[i] = !t ? p : t == 255 ? line[i] : mix(line[i], p & 0xffffff, 255 - t);
                }
            else
                for (int i = left; i < right; i++) line[i] = c;
        } else {
            for (int i = left; i < right; i++)
                if (src) line[i] = mix(line[i], src[column[i]] & 0xffffff, a * (255 - (int)(src[column[i]] >> 24)) / 255);
                else line[i] = mix(line[i], c, a);
        }
        for (int i = right; i < i1; i++) corner(i);
    }
}
// puts the background back inside a rounded rectangle
static void unfill(uint32_t *fb, const uint32_t *base, int x, int y, int w, int h, int r) {
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            int dx = i < r ? r - i : (i >= w - r ? i - (w - r - 1) : 0), dy = j < r ? r - j : (j >= h - r ? j - (h - r - 1) : 0);
            int X = x + i, Y = y + j;
            if (X >= 0 && Y >= 0 && X < W && Y < H && dx * dx + dy * dy <= r * r) fb[Y * W + X] = base[Y * W + X];
        }
}
// letters are rendered by FreeType once and kept
struct Glyph { int left, top, w, h, advance; std::vector<uint8_t> a; };
static const Glyph &glyph(FT_Face f, int size, uint32_t ch) {
    static std::map<uint64_t, Glyph> cache;
    static int current = 0;
    uint64_t key = (uint64_t)size << 32 | ch;
    auto found = cache.find(key);
    if (found != cache.end()) return found->second;
    if (current != size) FT_Set_Pixel_Sizes(f, 0, current = size);
    Glyph g = {0, 0, 0, 0, 0, {}};
    if (!FT_Load_Char(f, ch, FT_LOAD_RENDER)) {
        FT_GlyphSlot s = f->glyph;
        g.left = s->bitmap_left, g.top = s->bitmap_top, g.w = s->bitmap.width, g.h = s->bitmap.rows, g.advance = s->advance.x >> 6;
        g.a.resize((size_t)g.w * g.h);
        for (int j = 0; j < g.h; j++)
            for (int i = 0; i < g.w; i++) g.a[j * g.w + i] = s->bitmap.buffer[j * s->bitmap.pitch + i];
    }
    return cache[key] = g;
}
static uint32_t next(const std::string &s, size_t &p) { // one UTF-8 letter
    unsigned char b = s[p++];
    int extra = b >= 0xf0 ? 3 : b >= 0xe0 ? 2 : b >= 0xc0 ? 1 : 0;
    uint32_t ch = extra ? b & (0x3f >> extra) : b;
    while (extra-- && p < s.size()) ch = ch << 6 | (s[p++] & 0x3f);
    return ch;
}
static int text(uint32_t *fb, FT_Face f, int size, int x, int y, const std::string &logical, uint32_t c, int a) {
    const std::string s = arabic::visual(logical); // joined letters, right to left; other text unchanged
    for (size_t p = 0; p < s.size();) {
        const Glyph &g = glyph(f, size, next(s, p));
        if (a > 0)
            for (int j = 0; j < g.h; j++)
                for (int i = 0; i < g.w; i++)
                    if (g.a[j * g.w + i]) put(fb, x + g.left + i, y - g.top + j, c, g.a[j * g.w + i] * a / 255);
        x += g.advance;
    }
    return x;
}
static int width(FT_Face f, int size, const std::string &logical) {
    const std::string s = arabic::visual(logical);
    int x = 0;
    for (size_t p = 0; p < s.size();) x += glyph(f, size, next(s, p)).advance;
    return x;
}
static void centered(uint32_t *fb, FT_Face f, int size, int cx, int y, const std::string &s, uint32_t c, int a) {
    text(fb, f, size, cx - width(f, size, s) / 2, y, s, c, a);
}
// at most n characters; never cuts a UTF-8 letter in half
static std::string clip(const std::string &s, size_t n) {
    size_t count = 0;
    for (size_t p = 0; p < s.size(); p++)
        if ((s[p] & 0xc0) != 0x80 && count++ == n) return s.substr(0, p) + "...";
    return s;
}
// PS5-like button glyphs, drawn from shapes so they stay sharp
static float seg(float px, float py, float ax, float ay, float bx, float by) {
    float dx = bx - ax, dy = by - ay, t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return hypotf(px - ax - t * dx, py - ay - t * dy);
}
static float box(float px, float py, float hw, float hh, float r) {
    float qx = fabsf(px) - hw + r, qy = fabsf(py) - hh + r;
    return hypotf(fmaxf(qx, 0), fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0) - r;
}
static int cover(float d) { return d < -0.5f ? 255 : d > 0.5f ? 0 : (int)((0.5f - d) * 255); }
// 0 L1, 1 R1, 2 cross, 3 square, 4 triangle, 5 options, 6 circle; returns x after the glyph
static int icon(uint32_t *fb, FT_Face f, int b, int x, int y) {
    const int w = b < 2 ? 64 : 44;
    for (int j = 0; j < 44; j++)
        for (int i = 0; i < w; i++) {
            float px = i + 0.5f - w / 2.f, py = j + 0.5f - 22, s = 100;
            float d = b < 2 ? box(px, py, 32, 19, 12) : b == 5 ? box(px, py, 22, 14, 14) : hypotf(px, py) - 21.5f;
            put(fb, x + i, y + j, 0xf4f5f8, cover(d));
            if (b == 2) s = fminf(seg(px, py, -8, -8, 8, 8), seg(px, py, 8, -8, -8, 8)) - 1.6f;
            if (b == 3) s = fabsf(box(px, py, 9, 9, 1)) - 1.6f;
            if (b == 4) s = fminf(seg(px, py, 0, -11, 10.5f, 7), fminf(seg(px, py, 10.5f, 7, -10.5f, 7), seg(px, py, -10.5f, 7, 0, -11))) - 1.6f;
            if (b == 5) s = fminf(seg(px, py, -8, -6, 8, -6), fminf(seg(px, py, -8, 0, 8, 0), seg(px, py, -8, 6, 8, 6))) - 1.3f;
            if (b == 6) s = fabsf(hypotf(px, py) - 10) - 1.6f;
            put(fb, x + i, y + j, 0x141824, cover(s));
        }
    if (b < 2) text(fb, f, 28, x + 17, y + 32, b ? "R1" : "L1", 0x141824, 255);
    return x + w + 12;
}
// round top-bar buttons: 0 HEN (star), 1 settings (gear), 2 power; 4x4 supersampled
static bool shape(int kind, float x, float y) {
    float r = hypotf(x, y);
    if (kind == 0) { // five-pointed star
        float t = fabsf(remainderf(atan2f(x, -y), 1.256637f));
        return (7.6f * 0.809f - 18) * r * sinf(t) - 7.6f * 0.5878f * (r * cosf(t) - 18) > 0;
    }
    if (kind == 1) return r > 6 && r < (cosf(8 * atan2f(y, x)) > 0 ? 17.5f : 13.5f);
    if (kind == 3) // bell: dome, flared body, rim, clapper and the knob on top
        return (y < -6 && hypotf(x, y + 6) < 9) || (y >= -6 && y < 8 && fabsf(x) < 9 + (y + 6) * 0.35f) ||
               (y >= 8 && y < 11 && fabsf(x) < 15.5f) || hypotf(x, y - 14) < 3.5f || hypotf(x, y + 16) < 2.5f;
    return (r > 11.5f && r < 15.5f && !(fabsf(x) < 6 && y < 0)) || (fabsf(x) < 2.3f && y > -18 && y < -1);
}
static void roundButton(uint32_t *fb, int kind, int x, int y, bool on, const uint32_t *logo = 0) {
    static uint8_t mask[4][64 * 64];
    static bool ready[4];
    if (!ready[kind]) {
        ready[kind] = true;
        for (int j = 12; j < 52; j++)
            for (int i = 12; i < 52; i++) {
                int hits = 0;
                for (int s = 0; s < 16; s++)
                    hits += shape(kind, i + 0.5f - 32 + (s % 4) / 4.f - 0.375f, j + 0.5f - 32 + (s / 4) / 4.f - 0.375f);
                mask[kind][j * 64 + i] = hits * 255 / 16;
            }
    }
    if (!on && !logo) // soft shadow keeps white icons visible on a light wallpaper
        for (int j = 0; j < 62; j++)
            for (int i = 0; i < 62; i++) put(fb, x + i + 2, y + j + 2, 0, mask[kind][j * 64 + i] / 2);
    for (int j = 0; j < 64; j++)
        for (int i = 0; i < 64; i++) {
            float px = i + 0.5f - 32, py = j + 0.5f - 32;
            if (on) put(fb, x + i, y + j, 0xffffff, cover(hypotf(px, py) - 31.5f));
            if (!logo) put(fb, x + i, y + j, on ? 0x10131c : 0xffffff, mask[kind][j * 64 + i]);
            else if (i >= 10 && i < 54 && j >= 10 && j < 54) {
                uint32_t p = logo[(j - 10) * 44 + i - 10];
                put(fb, x + i, y + j, p & 0xffffff, p >> 24);
            }
        }
}
static void panel(uint32_t *fb, FT_Face f, const std::vector<std::string> &rows, int sel, int left, int top) {
    int w = 520;
    for (auto &row : rows)
        if (width(f, 32, row) + 110 > w) w = width(f, 32, row) + 110;
    if (left + w > W - 60) left = W - 60 - w;
    rrect(fb, left, top, w, 80 + 70 * (int)rows.size(), 32, 0x10162a, 245);
    for (int i = 0; i < (int)rows.size(); i++) {
        if (i == sel) rrect(fb, left + 24, top + 32 + i * 70, w - 48, 62, 20, 0xffffff, 60);
        text(fb, f, 32, left + 48, top + 75 + i * 70, rows[i], 0xffffff, 255);
    }
}
// PS5-style Control Center: a bar along the bottom of the screen, items side by side
static void centerBar(uint32_t *fb, FT_Face f, const std::vector<std::string> &rows, int sel, const std::string &clock) {
    rrect(fb, 0, H - 260, W, 260, 0, 0x0b0f1c, 235);
    text(fb, f, 30, 96, H - 200, tr("Control Center", "Центр управления"), 0xffffff, 200);
    text(fb, f, 30, W - 96 - width(f, 30, clock), H - 200, clock, 0xffffff, 200);
    int first = 0; // too many for one line: slide along so the selected one is always on screen
    for (;;) {
        int end = 96;
        for (int i = first; i <= sel && i < (int)rows.size(); i++) end += width(f, 28, rows[i]) + 64 + 20;
        if (end - 20 <= W - 60 || first >= sel) break;
        first++;
    }
    int x = 96;
    for (int i = first; i < (int)rows.size(); i++) {
        int w = width(f, 28, rows[i]) + 64;
        if (x + w > W - 60) break;
        rrect(fb, x, H - 160, w, 84, 42, 0xffffff, i == sel ? 255 : 40);
        text(fb, f, 28, x + 32, H - 107, rows[i], i == sel ? 0x10131c : 0xffffff, 255);
        x += w + 20;
    }
}
static const uint32_t *theme = 0; // picture for titles without a wallpaper of their own
// darkened wallpaper, prepared once per selection
static void compose(uint32_t *out, const uint32_t *wall) {
    if (!wall) wall = theme;
    for (int y = 0; y < H; y++) {
        int shade = 70 + y * 150 / H;
        for (int x = 0; x < W; x++) out[y * W + x] = mix(wall ? wall[y * W + x] : 0x243a75, 0x05070d, shade);
    }
}
// the home background drifts sideways: the game's picture is prepared PAN pixels wider than the screen
const int PAN = 96, WW = W + PAN;
static void composeWide(uint32_t *out, const uint32_t *wall) { // same darkening as compose()
    for (int y = 0; y < H; y++) {
        int shade = 70 + y * 150 / H;
        for (int x = 0; x < WW; x++) out[y * WW + x] = mix(wall[y * WW + x], 0x05070d, shade);
    }
}
// one frame of the drift: the screen-wide window at a fractional offset, smooth between pixels
static void drift(uint32_t *out, const uint32_t *wide, float off) {
    int o = (int)off, t = (int)((off - o) * 256);
    if (o < 0) o = 0, t = 0;
    if (o >= PAN) o = PAN - 1, t = 255;
    for (int y = 0; y < H; y++) {
        const uint32_t *row = wide + y * WW + o;
        uint32_t *dst = out + y * W;
        if (!t) memcpy(dst, row, W * 4);
        else
            for (int x = 0; x < W; x++) dst[x] = mix(row[x], row[x + 1], t);
    }
}
static void crossfade(uint32_t *out, const uint32_t *from, int t) { // out = from faded into out, t 0..255
    for (int i = 0; i < W * H; i++) out[i] = mix(from[i], out[i], t);
}
static const uint32_t *logo = 0; // of the active HEN; without one the star is drawn
static std::string clockTime, clockDate; // top right corner
// what the trophy card under Play shows; filled by cardText() in details.h
static struct TrophyCard {
    std::string name, when; // the trophy earned last
    int grade = 0, got[5] = {0};
    void (*cup)(uint32_t *fb, int grade, int x, int y, int size, int alpha) = 0; // grade 0: the plain cup
} trophyCard;
static int unread = 0; // new PS4 notifications: the number on the bell
// HEN, Settings, Notifications, Power: focus 4, 5, 7, 6 (the bell came last)
static const int TOP_FOCUS[4] = {4, 5, 7, 6};
static void roundButtons(uint32_t *fb, FT_Face f, int focus, const char *hen) {
    const char *name[4] = {hen, tr("Settings", "Настройки"), tr("Notifications", "Уведомления"), tr("Power", "Питание")};
    const int kind[4] = {0, 1, 3, 2};
    int clock = width(f, 42, clockTime), date = width(f, 24, clockDate);
    int right = 1856 - (clock > date ? clock : date) - 24; // the buttons stand next to the clock
    for (int i = 0; i < 4; i++) {
        int x = right - 64 - (3 - i) * 72;
        bool on = focus == TOP_FOCUS[i];
        roundButton(fb, kind[i], x, 48, on, i ? 0 : logo);
        if (on) centered(fb, f, 24, x + 32, 142, name[i], 0xffffff, 230);
        if (kind[i] == 3 && unread > 0) { // red badge with the count
            std::string n = unread > 9 ? "9+" : std::to_string(unread);
            int w = std::max(28, width(f, 20, n) + 14);
            rrect(fb, x + 64 - w + 6, 40, w, 28, 14, 0xe8453c, 255);
            centered(fb, f, 20, x + 64 - w / 2 + 6, 61, n, 0xffffff, 255);
        }
    }
    text(fb, f, 42, 1856 - width(f, 42, clockTime), 84, clockTime, 0xffffff, 255);
    text(fb, f, 24, 1856 - width(f, 24, clockDate), 116, clockDate, 0xffffff, 170);
}
// folder != "" means a folder is open; counts[i] >= 0 means tile i is a folder with that many items
static void draw(uint32_t *fb, FT_Face f, const std::vector<Game> &games, const std::vector<int> &counts, const std::string &folder,
                 int sel, float pos, const uint32_t *base, const std::string &status, int focus, int tab,
                 const std::set<std::string> &running, const char *hen, int fade,
                 const std::string &card1, const std::string &card2, int percent, float dash = 0,
                 const std::string &played = "") {
    memcpy(fb, base, W * H * 4);
    roundButtons(fb, f, focus, hen);
    if (folder.empty()) {
        centered(fb, f, 18, 56, 84, "L1", 0xffffff, 70); // the tabs change with L1 / R1 only
        centered(fb, f, 18, 432, 84, "R1", 0xffffff, 70);
        centered(fb, f, 40, 157, 90, tr("Games", "Игры"), 0xffffff, tab ? 110 : 255);
        centered(fb, f, 40, 331, 90, tr("Media", "Медиа"), 0xffffff, tab ? 255 : 110);
        rrect(fb, tab ? 275 : 101, 106, 112, 4, 2, 0xffffff, 255);
    } else {
        int x = text(fb, f, 40, 96, 90, clip(folder, 32), 0xffffff, 255);
        x = icon(fb, f, 6, x + 40, 54);
        text(fb, f, 26, x, 85, tr("Back", "Назад"), 0xffffff, 180);
    }
    for (int i = 0; i < (int)games.size(); i++) {
        float rel = i - pos, d = rel < 0 ? -rel : rel, k = d < 1 ? 1 - d : 0;
        int s = 128 + (int)(92 * k), px = 248 + (int)(rel * 152) + (rel > 0 ? (int)(92 * (rel < 1 ? rel : 1)) : 0);
        if (px < -s || px > W) continue;
        if (k > 0.5f) { // white ring; inside it the wallpaper comes back, so only the icon itself is drawn
            rrect(fb, px - 6, 154, s + 12, s + 12, 34, 0xffffff, (int)(255 * k));
            unfill(fb, base, px, 160, s, s, 28);
        }
        rrect(fb, px, 160, s, s, 28, 0x46557a, 255, games[i].icon);
        if (running.count(games[i].id)) { // green dot: this app is open
            rrect(fb, px + s - 30, 154, 36, 36, 18, 0xffffff, 255);
            rrect(fb, px + s - 25, 159, 26, 26, 13, 0x2ecc71, 255);
        }
    }
    text(fb, f, 30, 96, 470, status, 0xffffff, 230);
    if (games.empty()) {
        if (dash > 0) return; // the widgets or favourites are there
        text(fb, f, 48, 96, 690, folder.empty() ? tr("Nothing here", "Здесь пусто") : tr("The folder is empty", "Папка пуста"), 0xffffff, 255);
        int x = icon(fb, f, 5, 96, 750);
        text(fb, f, 30, x, 782, folder.empty() ? tr("Create a folder", "Создать папку") : tr("Choose games and apps", "Выбрать игры и приложения"), 0xffffff, 200);
        return;
    }
    int shown = dash < 0.5f ? (int)(fade * (1 - dash * 2)) : 0; // gives way to the widgets
    if (!shown) return; // hidden while scrolling: nothing to draw
    auto a = [shown](int v) { return v * shown / 255; }; // the whole lower block fades in
    bool dir = counts[sel] != -1, open = running.count(games[sel].id), play = focus == 0 || focus == 8; // dir: a folder or the library (-2)
    int end = text(fb, f, 72, 96, 752, clip(games[sel].name, 44), 0xffffff, a(255)); // just above Play
    if (counts[sel] >= 0) text(fb, f, 30, end + 36, 752, std::string(tr("Folder. Items: ", "Папка. Элементов: ")) + std::to_string(counts[sel]), 0xffffff, a(150));
    else if (dir) text(fb, f, 30, end + 36, 752, tr("All installed titles", "Все установленные"), 0xffffff, a(150));
    else if (open) text(fb, f, 30, end + 36, 752, tr("Running now", "Запущено"), 0x2ecc71, a(255)); // the title id is on the card
    rrect(fb, 96, 800, 280, 80, 40, 0xffffff, a(play ? 255 : 60));
    const char *label = dir ? tr("Open", "Открыть") : open ? tr("Resume", "Вернуться") : tab ? tr("Open", "Открыть") : tr("Play", "Играть");
    centered(fb, f, 36, 236, 853, label, play ? 0x10131c : 0xffffff, a(255));
    rrect(fb, 396, 800, 80, 80, 40, 0xffffff, a(focus == 1 ? 255 : 60));
    text(fb, f, 36, 421, 849, "...", focus == 1 ? 0x10131c : 0xffffff, a(255));
    if (dir) return;
    if (!played.empty()) { // PS5-style pills: progress and play time, right edge fixed
        const int top = 848, high = 54;
        int w = 66 + width(f, 26, played), x = 1747 - w;
        rrect(fb, x, top, w, high, 14, 0x0b0d12, a(215));
        rrect(fb, x + 18, top + 16, 22, 22, 11, 0xffffff, a(255)); // clock face and hands
        rrect(fb, x + 28, top + 20, 3, 9, 1, 0x0b0d12, a(255));
        rrect(fb, x + 28, top + 26, 8, 3, 1, 0x0b0d12, a(255));
        text(fb, f, 26, x + 50, top + 36, played, 0xffffff, a(255));
        if (percent >= 0) {
            std::string done = std::to_string(percent) + "%";
            w = 68 + width(f, 26, done), x -= w + 32;
            rrect(fb, x, top, w, high, 14, 0x0b0d12, a(215));
            rrect(fb, x + 18, top + 32, 7, 6, 1, 0xffffff, a(255)); // three steps and a marker
            rrect(fb, x + 26, top + 27, 7, 11, 1, 0xffffff, a(255));
            rrect(fb, x + 34, top + 21, 7, 17, 1, 0xffffff, a(255));
            rrect(fb, x + 21, top + 17, 8, 8, 4, 0xffffff, a(255));
            text(fb, f, 26, x + 52, top + 36, done, 0xffffff, a(255));
        }
    }
    { // information card
        bool on = focus == 9;
        uint32_t ink = on ? 0x10131c : 0xffffff;
        rrect(fb, 96, 915, 420, 140, 24, on ? 0xffffff : 0x000000, a(on ? 255 : 130));
        text(fb, f, 30, 124, 962, tr("Information", "Сведения"), ink, a(255));
        const std::string &line = card1.empty() ? games[sel].id : card1; // title id, version, size
        int size = 24;
        while (size > 18 && width(f, size, line) > 368) size--; // a long line gets smaller, not cut
        text(fb, f, size, 124, 1012, line, ink, a(190));
    }
    bool on = focus == 10;
    uint32_t ink = on ? 0x10131c : 0xffffff;
    const TrophyCard &t = trophyCard;
    rrect(fb, 540, 915, 1000, 140, 24, on ? 0xffffff : 0x000000, a(on ? 255 : 130));
    if (card2.empty() || percent < 0 || !t.cup) { // still loading, or the game has no trophies
        text(fb, f, 30, 568, 962, tr("Trophies", "Трофеи"), ink, a(255));
        text(fb, f, 24, 568, 1012, card2.empty() ? std::string(tr("Loading...", "Загрузка...")) : card2, ink, a(190));
        return;
    }
    t.cup(fb, t.grade, 556, 931, 108, a(t.grade ? 255 : 110)); // large cup of the latest trophy
    int x = text(fb, f, 30, 684, 956, tr("Trophies", "Трофеи"), ink, a(255));
    text(fb, f, 24, x + 24, 955, card2 + "   " + std::to_string(percent) + "%", ink, a(180));
    text(fb, f, 28, 684, 998, t.name.empty() ? std::string(tr("Nothing earned yet", "Пока ничего не получено")) : clip(t.name, 30), ink, a(255));
    text(fb, f, 22, 684, 1028, t.when, ink, a(170));
    for (int k = 1; k < 5; k++) { // earned of each kind
        int cx = 1218 + (k - 1) * 78;
        t.cup(fb, k, cx - 28, 931, 56, a(255));
        centered(fb, f, 26, cx, 1018, std::to_string(t.got[k]), ink, a(255));
    }
    rrect(fb, 684, 1040, 828, 7, 3, 0x808898, a(130));
    if (percent) rrect(fb, 684, 1040, percent < 2 ? 10 : 828 * percent / 100, 7, 3, 0x2ecc71, a(255));
}
}
