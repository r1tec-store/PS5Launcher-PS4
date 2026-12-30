// Arabic for a renderer that draws one letter after another, left to right: letters get their
// joined forms (Unicode presentation forms, which the font has) and the line is put in visual order.
// Text without Arabic letters is returned as it is.
#pragma once
#include <stdint.h>
#include <algorithm>
#include <string>
#include <vector>

namespace arabic {

// isolated presentation form of 0x0621..0x064A, 0: no forms (or not a letter); joins: 'D' both sides, 'R' to the right only
struct Letter { uint16_t iso; char joins; };
static const Letter LETTERS[0x64A - 0x621 + 1] = {
    {0xFE80, 'U'}, {0xFE81, 'R'}, {0xFE83, 'R'}, {0xFE85, 'R'}, {0xFE87, 'R'}, {0xFE89, 'D'}, {0xFE8D, 'R'}, {0xFE8F, 'D'}, // 0621-0628
    {0xFE93, 'R'}, {0xFE95, 'D'}, {0xFE99, 'D'}, {0xFE9D, 'D'}, {0xFEA1, 'D'}, {0xFEA5, 'D'}, {0xFEA9, 'R'}, {0xFEAB, 'R'}, // 0629-0630
    {0xFEAD, 'R'}, {0xFEAF, 'R'}, {0xFEB1, 'D'}, {0xFEB5, 'D'}, {0xFEB9, 'D'}, {0xFEBD, 'D'}, {0xFEC1, 'D'}, {0xFEC5, 'D'}, // 0631-0638
    {0xFEC9, 'D'}, {0xFECD, 'D'}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 'C'},                                     // 0639-0640 (tatweel)
    {0xFED1, 'D'}, {0xFED5, 'D'}, {0xFED9, 'D'}, {0xFEDD, 'D'}, {0xFEE1, 'D'}, {0xFEE5, 'D'}, {0xFEE9, 'D'}, {0xFEED, 'R'}, // 0641-0648
    {0xFEEF, 'R'}, {0xFEF1, 'D'},                                                                                          // 0649-064A
};
static const Letter *letter(uint32_t c) { return c >= 0x621 && c <= 0x64A && LETTERS[c - 0x621].joins ? &LETTERS[c - 0x621] : nullptr; }
static bool mark(uint32_t c) { return c >= 0x64B && c <= 0x65F; } // short vowels: do not break the joining
static bool rtl(uint32_t c) { return (c >= 0x600 && c <= 0x6FF) || (c >= 0xFB50 && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFF); }
static bool ltr(uint32_t c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= 0xC0 && c < 0x600); }
static uint32_t mirror(uint32_t c) { return c == '(' ? ')' : c == ')' ? '(' : c == '[' ? ']' : c == ']' ? '[' : c == '<' ? '>' : c == '>' ? '<' : c; }

static std::vector<uint32_t> decode(const std::string &s) {
    std::vector<uint32_t> out;
    for (size_t p = 0; p < s.size();) {
        unsigned char b = s[p++];
        int extra = b >= 0xf0 ? 3 : b >= 0xe0 ? 2 : b >= 0xc0 ? 1 : 0;
        uint32_t c = extra ? b & (0x3f >> extra) : b;
        while (extra-- && p < s.size()) c = c << 6 | (s[p++] & 0x3f);
        out.push_back(c);
    }
    return out;
}
static std::string encode(const std::vector<uint32_t> &cs) {
    std::string out;
    for (uint32_t c : cs) {
        if (c < 0x80) out += (char)c;
        else if (c < 0x800) out += (char)(0xC0 | c >> 6), out += (char)(0x80 | (c & 0x3F));
        else out += (char)(0xE0 | c >> 12), out += (char)(0x80 | (c >> 6 & 0x3F)), out += (char)(0x80 | (c & 0x3F));
    }
    return out;
}
// the joined form of each letter, lam + alef as one sign
static std::vector<uint32_t> shape(const std::vector<uint32_t> &in) {
    auto joinsNext = [](const Letter *l) { return l && (l->joins == 'D' || l->joins == 'C'); }; // can join the letter after it
    auto neighbour = [&](size_t i, int step) -> const Letter * { // the letter before or after, short vowels skipped
        for (long j = (long)i + step; j >= 0 && j < (long)in.size(); j += step)
            if (!mark(in[j])) return letter(in[j]);
        return nullptr;
    };
    std::vector<uint32_t> out;
    for (size_t i = 0; i < in.size(); i++) {
        const Letter *l = letter(in[i]);
        if (!l || l->joins == 'C' || l->joins == 'U') { out.push_back(in[i]); continue; }
        bool before = joinsNext(neighbour(i, -1));
        if (in[i] == 0x644 && i + 1 < in.size()) { // lam + alef
            uint32_t a = in[i + 1];
            uint32_t lig = a == 0x622 ? 0xFEF5 : a == 0x623 ? 0xFEF7 : a == 0x625 ? 0xFEF9 : a == 0x627 ? 0xFEFB : 0;
            if (lig) { out.push_back(lig + (before ? 1 : 0)), i++; continue; }
        }
        const Letter *n = neighbour(i, 1);
        bool after = l->joins == 'D' && n && n->joins != 'U' && n->joins != 0;
        int form = before && after ? 3 : before ? 1 : after ? 2 : 0; // isolated, final, initial, medial
        // the font has no isolated forms: the plain letter is drawn isolated
        out.push_back(form == 0 ? in[i] : (uint32_t)l->iso + form);
    }
    return out;
}
// right to left, keeping runs of Latin letters and numbers (with the spaces and signs between them) left to right
static std::string visual(const std::string &s) {
    bool any = false;
    for (unsigned char b : s) any = any || (b >= 0xD8 && b <= 0xDB) || b == 0xEF; // UTF-8 lead bytes of Arabic
    if (!any) return s;
    std::vector<uint32_t> cs = decode(s);
    bool has = false;
    for (uint32_t c : cs) has = has || rtl(c);
    if (!has) return s;
    cs = shape(cs);
    std::vector<uint32_t> out(cs.rbegin(), cs.rend());
    for (size_t i = 0; i < out.size();) { // undo the reversal inside each left-to-right run
        if (!ltr(out[i])) { out[i] = mirror(out[i]), i++; continue; }
        size_t j = i, end = i;
        while (j < out.size() && !rtl(out[j])) { // a run ends at its last strong letter: neutral signs around it stay right to left
            if (ltr(out[j])) end = j;
            j++;
        }
        std::reverse(out.begin() + i, out.begin() + end + 1);
        i = end + 1;
    }
    return encode(out);
}

} // namespace arabic
