#include "shelf_lyrics.h"
#include "shelf_embedded.h"
#include "shelf_i18n.h"
#include "shelf_ui_config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LYRICS_FILE_MAX     (256u * 1024u)
#define LYRICS_LINES_MAX    4000
#define LYRICS_MERGE_TOL_MS 80u

enum {
    SONG_PRIOR_NONE = 0,
    SONG_PRIOR_JP_ZH = 1,
    SONG_PRIOR_ZH_JP = 2,
};

static bool valid_utf8(const unsigned char * p, size_t len)
{
    size_t i = 0;
    while (i < len) {
        unsigned char c = p[i];
        size_t follow;
        if (c < 0x80) follow = 0;
        else if ((c & 0xE0) == 0xC0) follow = 1;
        else if ((c & 0xF0) == 0xE0) follow = 2;
        else if ((c & 0xF8) == 0xF0) follow = 3;
        else return false;
        if (i + follow >= len && follow) return false;
        for (size_t k = 1; k <= follow; k++)
            if ((p[i + k] & 0xC0) != 0x80) return false;
        i += follow + 1;
    }
    return true;
}

static size_t put_utf8(char * out, uint32_t cp)
{
    if (cp < 0x80) { out[0] = (char) cp; return 1; }
    if (cp < 0x800) {
        out[0] = (char) (0xC0 | (cp >> 6));
        out[1] = (char) (0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char) (0xE0 | (cp >> 12));
        out[1] = (char) (0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char) (0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char) (0xF0 | (cp >> 18));
    out[1] = (char) (0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char) (0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char) (0x80 | (cp & 0x3F));
    return 4;
}

static size_t decode_utf8(const char * s, uint32_t * out_cp)
{
    unsigned char c = (unsigned char) s[0];
    if (c < 0x80) { *out_cp = c; return 1; }
    if ((c & 0xE0) == 0xC0 && s[1]) {
        *out_cp = ((uint32_t) (c & 0x1F) << 6) | ((unsigned char) s[1] & 0x3F);
        return 2;
    }
    if ((c & 0xF0) == 0xE0 && s[1] && s[2]) {
        *out_cp = ((uint32_t) (c & 0x0F) << 12) |
                  (((unsigned char) s[1] & 0x3F) << 6) |
                  ((unsigned char) s[2] & 0x3F);
        return 3;
    }
    if ((c & 0xF8) == 0xF0 && s[1] && s[2] && s[3]) {
        *out_cp = ((uint32_t) (c & 0x07) << 18) |
                  (((unsigned char) s[1] & 0x3F) << 12) |
                  (((unsigned char) s[2] & 0x3F) << 6) |
                  ((unsigned char) s[3] & 0x3F);
        return 4;
    }
    *out_cp = c;
    return 1;
}

static char * to_utf8(const unsigned char * data, size_t len)
{
    if (len >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
        data += 3;
        len -= 3;
    }
    if (len >= 2 && ((data[0] == 0xFF && data[1] == 0xFE) ||
                     (data[0] == 0xFE && data[1] == 0xFF))) {
        bool big = data[0] == 0xFE;
        char * out = (char *) malloc(len * 2 + 1);
        if (!out) return NULL;
        size_t o = 0;
        for (size_t i = 2; i + 1 < len; i += 2) {
            uint32_t u = big ? ((uint32_t) data[i] << 8 | data[i + 1])
                             : ((uint32_t) data[i + 1] << 8 | data[i]);
            if (u == 0) break;
            if (u >= 0xD800 && u < 0xDC00 && i + 3 < len) {
                uint32_t lo = big ? ((uint32_t) data[i + 2] << 8 | data[i + 3])
                                  : ((uint32_t) data[i + 3] << 8 | data[i + 2]);
                if (lo >= 0xDC00 && lo < 0xE000) {
                    u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
                    i += 2;
                }
            }
            o += put_utf8(out + o, u);
        }
        out[o] = '\0';
        return out;
    }
    if (valid_utf8(data, len)) {
        char * out = (char *) malloc(len + 1);
        if (!out) return NULL;
        memcpy(out, data, len);
        out[len] = '\0';
        return out;
    }
    char * out = (char *) malloc(len * 2 + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len; i++)
        o += put_utf8(out + o, data[i]);
    out[o] = '\0';
    return out;
}

static char * read_text_file(const char * path)
{
    FILE * f = fopen(path, "rb");
    if (!f) return NULL;
    unsigned char * buf = (unsigned char *) malloc(LYRICS_FILE_MAX);
    size_t len = buf ? fread(buf, 1, LYRICS_FILE_MAX, f) : 0;
    fclose(f);
    char * text = len > 0 ? to_utf8(buf, len) : NULL;
    free(buf);
    return text;
}

static char * read_beside(const char * path, const char * name, size_t name_len,
                          const char * ext)
{
    if (!name || name_len == 0 || memchr(name, '/', name_len)) return NULL;
    const char * slash = strrchr(path, '/');
    size_t dir_len = slash ? (size_t) (slash - path) : 0;
    char candidate[1024];
    int n = snprintf(candidate, sizeof(candidate), "%.*s%s%.*s.%s",
                     (int) dir_len, path, slash ? "/" : "", (int) name_len,
                     name, ext);
    if (n <= 0 || (size_t) n >= sizeof(candidate)) return NULL;
    char * text = read_text_file(candidate);
    if (!text) {
        candidate[n - (int) strlen(ext)] = '\0';
        char upper[1024];
        if (snprintf(upper, sizeof(upper), "%s%s", candidate,
                     strlen(ext) == 3 ? (ext[0] == 'l' ? "LRC" : "TXT") : ext) < (int) sizeof(upper))
            text = read_text_file(upper);
    }
    return text;
}

static char * read_by_names(const char * path, const char * title, const char * ext,
                            char * source, size_t source_size)
{
    const char * slash = strrchr(path, '/');
    const char * base = slash ? slash + 1 : path;
    const char * dot = strrchr(base, '.');
    size_t base_len = dot && dot != base ? (size_t) (dot - base) : strlen(base);
    char * text = read_beside(path, base, base_len, ext);
    if (text) {
        if (source && source_size) {
            snprintf(source, source_size, "%.*s%s%.*s.%s",
                     (int) (slash ? (size_t) (slash - path) : 0), path,
                     slash ? "/" : "", (int) base_len, base, ext);
        }
        return text;
    }
    if (title && title[0]) {
        text = read_beside(path, title, strlen(title), ext);
        if (text) {
            if (source && source_size) {
                snprintf(source, source_size, "%.*s%s%s.%s",
                         (int) (slash ? (size_t) (slash - path) : 0), path,
                         slash ? "/" : "", title, ext);
            }
            return text;
        }
    }
    return NULL;
}

static bool parse_single_time(const char * t, size_t n, uint64_t * ms)
{
    size_t i = 0;
    while (i < n && (t[i] == ' ' || t[i] == '\t')) i++;
    while (n > i && (t[n - 1] == ' ' || t[n - 1] == '\t')) n--;
    if (i >= n || !isdigit((unsigned char) t[i])) return false;
    long minutes = 0;
    while (i < n && isdigit((unsigned char) t[i]))
        minutes = minutes * 10 + (t[i++] - '0');
    if (i >= n || t[i++] != ':' || i >= n || !isdigit((unsigned char) t[i]))
        return false;
    long seconds = 0;
    while (i < n && isdigit((unsigned char) t[i]))
        seconds = seconds * 10 + (t[i++] - '0');
    long fraction = 0;
    if (i < n && (t[i] == '.' || t[i] == ':')) {
        i++;
        long scale = 100;
        while (i < n && isdigit((unsigned char) t[i])) {
            fraction += (t[i++] - '0') * scale;
            scale /= 10;
        }
    }
    if (i != n) return false;
    *ms = (uint64_t) (minutes * 60000 + seconds * 1000 + fraction);
    return true;
}

static bool parse_time(const char * t, size_t n, uint64_t * ms)
{
    if (parse_single_time(t, n, ms)) return true;
    for (size_t i = 1; i + 1 < n; i++) {
        if (t[i] == '-' || t[i] == '~') {
            uint64_t s_ms = 0, e_ms = 0;
            if (parse_single_time(t, i, &s_ms) &&
                parse_single_time(t + i + 1, n - i - 1, &e_ms)) {
                *ms = s_ms;
                return true;
            }
        }
    }
    return false;
}

static bool line_has_time(const char * line)
{
    for (const char * p = line; *p; p++) {
        if (*p == '[') {
            const char * end = strchr(p, ']');
            uint64_t ms;
            if (end && parse_time(p + 1, (size_t) (end - p - 1), &ms))
                return true;
        }
    }
    return false;
}

static void strip_word_stamps(char * text)
{
    char * w = text;
    for (char * r = text; *r;) {
        if (*r == '<') {
            char * end = strchr(r, '>');
            uint64_t ms;
            if (end && parse_time(r + 1, (size_t) (end - r - 1), &ms)) {
                r = end + 1;
                continue;
            }
        }
        *w++ = *r++;
    }
    *w = '\0';
}

static char * trim(char * s)
{
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r'))
        s[--n] = '\0';
    return s;
}

static void collapse_spaces(char * s)
{
    char * w = s;
    bool prev_sp = false;
    for (char * r = s; *r; r++) {
        if (*r == ' ' || *r == '\t') {
            if (!prev_sp) *w++ = ' ';
            prev_sp = true;
        } else {
            *w++ = *r;
            prev_sp = false;
        }
    }
    *w = '\0';
}

/* ---------------- Hybrid JP / ZH / EN / KR Language Scoring ---------------- */

typedef struct {
    int latin;
    int latin_ext;
    int cyrillic;
    int cjk;
    int kana;
    int hangul;
    int jp_feat;
    int zh_feat;
    int total_chars;
} script_counts_t;

/* Compact Unicode feature tables for JP vs ZH (Simplified + Traditional) disambiguation. */
static bool is_jp_specific_cp(uint32_t cp)
{
    switch (cp) {
    /* Japanese-specific punctuation & iteration marks */
    case 0x3005: /* 々 */ case 0x300C: /* 「 */ case 0x300D: /* 」 */
    case 0x300E: /* 『 */ case 0x300F: /* 』 */ case 0x30FB: /* ・ */
    case 0x30FC: /* ー */ case 0x301C: /* 〜 */
    /* Japanese Shinjitai / high-frequency lyric kanji rare in Chinese translations */
    case 0x99C5: /* 駅 */ case 0x5E83: /* 広 */ case 0x685C: /* 桜 */
    case 0x6C17: /* 気 */ case 0x5909: /* 変 */ case 0x60AA: /* 悪 */
    case 0x6D99: /* 涙 */ case 0x604B: /* 恋 */ case 0x54B2: /* 咲 */
    case 0x5618: /* 嘘 */ case 0x50D5: /* 僕 */ case 0x4FFA: /* 俺 */
    case 0x7E4B: /* 繋 */ case 0x5C4A: /* 届 */ case 0x545F: /* 呟 */
    case 0x623B: /* 戻 */ case 0x9858: /* 願 */ case 0x982C: /* 頬 */
    case 0x56F3: /* 図 */ case 0x58F2: /* 売 */ case 0x8EE2: /* 転 */
    case 0x8EFD: /* 軽 */ case 0x6255: /* 払 */ case 0x629C: /* 抜 */
    case 0x8A33: /* 訳 */ case 0x9244: /* 鉄 */ case 0x6B8B: /* 残 */
    case 0x6D45: /* 浅 */ case 0x7D75: /* 絵 */ case 0x7D9A: /* 続 */
    case 0x8AAD: /* 読 */ case 0x89B3: /* 観 */ case 0x96D1: /* 雑 */
    case 0x96A0: /* 隠 */ case 0x8074: /* 聴 */ case 0x97FF: /* 響 */
        return true;
    default:
        return false;
    }
}

static bool is_zh_specific_cp(uint32_t cp)
{
    switch (cp) {
    /* High-frequency Simplified Chinese characters absent from Japanese Joyo kanji */
    case 0x8FD9: /* 这 */ case 0x4E2A: /* 个 */ case 0x4EEC: /* 们 */
    case 0x4E3A: /* 为 */ case 0x8FD8: /* 还 */ case 0x6CA1: /* 没 */
    case 0x4F1A: /* 会 */ case 0x8FC7: /* 过 */ case 0x8FDB: /* 进 */
    case 0x7231: /* 爱 */ case 0x8BA9: /* 让 */ case 0x8BF4: /* 说 */
    case 0x542C: /* 听 */ case 0x89C9: /* 觉 */ case 0x68A6: /* 梦 */
    case 0x6837: /* 样 */ case 0x7ECF: /* 经 */ case 0x73B0: /* 现 */
    case 0x5B9E: /* 实 */ case 0x6B22: /* 欢 */ case 0x4E50: /* 乐 */
    case 0x8F7B: /* 轻 */ case 0x8FDC: /* 远 */ case 0x8FB9: /* 边 */
    case 0x9519: /* 错 */ case 0x79BB: /* 离 */ case 0x6CEA: /* 泪 */
    case 0x8138: /* 脸 */ case 0x4F24: /* 伤 */ case 0x62E5: /* 拥 */
    case 0x6EE1: /* 满 */ case 0x7EC8: /* 终 */ case 0x7ED3: /* 结 */
    case 0x84DD: /* 蓝 */ case 0x98CE: /* 风 */ case 0x4E91: /* 云 */
    case 0x98DE: /* 飞 */ case 0x9E1F: /* 鸟 */ case 0x9633: /* 阳 */
    case 0x5C81: /* 岁 */ case 0x534E: /* 华 */ case 0x8BB0: /* 记 */
    case 0x5FC6: /* 忆 */ case 0x5173: /* 关 */ case 0x7CFB: /* 系 */
    case 0x5BF9: /* 对 */ case 0x4E0E: /* 与 */ case 0x5C3D: /* 尽 */
    case 0x53D8: /* 变 */ case 0x5FC3: /* 心 */ case 0x6765: /* 来 */
    case 0x9009: /* 选 */ case 0x62E9: /* 择 */ case 0x654C: /* 敌 */
    case 0x6218: /* 战 */ case 0x613F: /* 愿 */ case 0x5BFB: /* 寻 */
    case 0x7EE7: /* 继 */ case 0x7EED: /* 续 */ case 0x5E94: /* 应 */
    case 0x72EC: /* 独 */ case 0x4E3D: /* 丽 */ case 0x5C18: /* 尘 */
    case 0x94F6: /* 银 */ case 0x603B: /* 总 */ case 0x8C01: /* 谁 */
    case 0x7ED9: /* 给 */ case 0x89C1: /* 见 */ case 0x5F00: /* 开 */
    case 0x95E8: /* 门 */ case 0x58F0: /* 声 */ case 0x54CD: /* 响 */
    case 0x4ECE: /* 从 */ case 0x65E0: /* 无 */ case 0x5934: /* 头 */
    case 0x6E29: /* 温 */ case 0x9057: /* 遗 */ case 0x6362: /* 换 */
    case 0x5C06: /* 将 */ case 0x867D: /* 虽 */ case 0x4F46: /* 但 */
    /* High-frequency Chinese function words / pronouns (Simplified + Traditional) */
    case 0x7684: /* 的 */ case 0x4E86: /* 了 */ case 0x662F: /* 是 */
    case 0x5728: /* 在 */ case 0x6211: /* 我 */ case 0x4F60: /* 你 */
    case 0x4ED6: /* 他 */ case 0x5979: /* 她 */ case 0x5B83: /* 它 */
    case 0x5C31: /* 就 */ case 0x90FD: /* 都 */ case 0x4E5F: /* 也 */
    case 0x5F88: /* 很 */ case 0x628A: /* 把 */ case 0x7740: /* 着 */
    case 0x5417: /* 吗 */ case 0x5462: /* 呢 */ case 0x554A: /* 啊 */
    case 0x5427: /* 吧 */ case 0x8207: /* 與 */ case 0x55CE: /* 嗎 */
    case 0x5011: /* 們 */ case 0x500B: /* 個 */ case 0x9019: /* 這 */
    case 0x6C92: /* 沒 */ case 0x6703: /* 會 */ case 0x904E: /* 過 */
    case 0x8B93: /* 讓 */ case 0x8AAA: /* 說 */ case 0x807D: /* 聽 */
    case 0x89BA: /* 覺 */ case 0x5922: /* 夢 */ case 0x6A23: /* 樣 */
    case 0x70BA: /* 為 */ case 0x9084: /* 還 */ case 0x611B: /* 愛 */
    case 0x904D: /* 遍 */ case 0x8457: /* 著 */ case 0x53EA: /* 只 */
    case 0x80FD: /* 能 */ case 0x537B: /* 卻 */ case 0x5374: /* 却 */
        return true;
    default:
        return false;
    }
}

static bool has_jp_kanji_word(const char * s, const char * end)
{
    /* Only strictly Japanese-idiomatic / Shinjitai kanji compounds that do NOT
     * routinely appear inside normal Chinese translations. */
    static const char * const words[] = {
        "大丈夫", "一生懸命", "一番", "本当", "大好き", "電光石火",
        "笑顔", "綺麗", "素敵", "一緒", "約束", "奇跡", "絶対",
        "毎日", "永遠", "運命", "瞬間", "記憶", "太陽",
    };
    size_t len = (size_t) (end - s);
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        size_t wl = strlen(words[i]);
        if (wl > len) continue;
        for (size_t off = 0; off + wl <= len; off++) {
            if (memcmp(s + off, words[i], wl) == 0) return true;
        }
    }
    return false;
}

static void count_scripts(const char * s, const char * end, script_counts_t * out)
{
    memset(out, 0, sizeof(*out));
    const char * p = s;
    while (p < end && *p) {
        uint32_t cp = 0;
        size_t adv = decode_utf8(p, &cp);
        if (p + adv > end) break;
        if (cp != ' ' && cp != '\t') out->total_chars++;
        if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) {
            out->latin++;
        } else if (cp >= 0x00C0 && cp <= 0x024F) {
            out->latin++;
            out->latin_ext++;
        } else if ((cp >= 0x0400 && cp <= 0x04FF) || (cp >= 0x0500 && cp <= 0x052F)) {
            out->cyrillic++;
        } else if ((cp >= 0x3040 && cp <= 0x30FF) || (cp >= 0x31F0 && cp <= 0x31FF)) {
            out->kana++;
        } else if ((cp >= 0xAC00 && cp <= 0xD7AF) || (cp >= 0x1100 && cp <= 0x11FF)) {
            out->hangul++;
        } else if ((cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF)) {
            out->cjk++;
        }
        if (is_jp_specific_cp(cp)) out->jp_feat++;
        if (is_zh_specific_cp(cp)) out->zh_feat++;
        p += adv;
    }
}

static int score_jp_span(const char * s, const char * end, const script_counts_t * sc)
{
    int score = sc->kana * 12 + sc->jp_feat * 5;
    if (has_jp_kanji_word(s, end)) score += 10;
    return score;
}

static int score_zh_span(const script_counts_t * sc)
{
    if (sc->kana > 0 || sc->hangul > 0) return -100;
    if (sc->cjk <= 0) return -40;
    int score = sc->zh_feat * 7 + (sc->cjk >= 2 ? 4 : 0);
    if (sc->latin == 0) score += 3;
    return score;
}

static int length_balance_bonus(int jp_chars, int zh_chars)
{
    if (jp_chars <= 0 || zh_chars <= 0) return -10;
    /* Chinese translations are typically 0.4x .. 1.25x the character count of Japanese. */
    int ratio100 = zh_chars * 100 / jp_chars;
    if (ratio100 >= 45 && ratio100 <= 115) return 14;
    if (ratio100 >= 30 && ratio100 <= 145) return 7;
    return -6;
}

static bool scripts_should_split_non_jp(const script_counts_t * a, const script_counts_t * b,
                                        bool strong_sep)
{
    int a_asian = a->cjk + a->kana + a->hangul;
    int b_asian = b->cjk + b->kana + b->hangul;

    /* Latin <-> CJK/Kana/Hangul (strict: never mix English & Chinese on one line) */
    if (a->latin >= 3 && a_asian == 0 && a->cyrillic == 0 && b_asian >= 2 && b->latin == 0) return true;
    if (a_asian >= 2 && a->latin == 0 && b->latin >= 3 && b_asian == 0 && b->cyrillic == 0) return true;
    /* Latin <-> Cyrillic (e.g. English + Russian) */
    if (a->latin >= 3 && a->cyrillic == 0 && b->cyrillic >= 3 && b->latin == 0) return true;
    if (a->cyrillic >= 3 && a->latin == 0 && b->latin >= 3 && b->cyrillic == 0) return true;
    /* Cyrillic <-> CJK/Kana/Hangul */
    if (a->cyrillic >= 3 && a_asian == 0 && b_asian >= 2 && b->cyrillic == 0) return true;
    if (a_asian >= 2 && a->cyrillic == 0 && b->cyrillic >= 3 && b_asian == 0) return true;

    if (strong_sep) {
        if (a->latin >= 2 && a_asian == 0 && b_asian >= 1 && b->latin == 0) return true;
        if (a_asian >= 1 && a->latin == 0 && b->latin >= 2 && b_asian == 0) return true;
        if (a->hangul >= 2 && b->hangul == 0 && (b->cjk >= 2 || b->kana >= 2 || b->latin >= 3)) return true;
        if (b->hangul >= 2 && a->hangul == 0 && (a->cjk >= 2 || a->kana >= 2 || a->latin >= 3)) return true;
    } else {
        if (a->hangul >= 2 && b->hangul == 0 && b->cjk >= 2 && b->kana == 0 && b->latin == 0) return true;
        if (b->hangul >= 2 && a->hangul == 0 && a->cjk >= 2 && a->kana == 0 && a->latin == 0) return true;
    }
    return false;
}

typedef struct {
    char * start;
    char * end;
    bool strong_sep_before;
    char * sep_start_before;
    bool is_jp_tok;
} lyr_tok_t;

/* Tokenize by whitespace / strong separators and apply the Hybrid JP <-> ZH algorithm:
 * Song-Level Prior + Kana Envelope [first_jp..last_jp] + JP/ZH Feature Scoring + Length Balance. */
static bool find_jp_zh_split(char * text, int song_prior,
                             char ** out_sep_start, char ** out_sep_end)
{
    lyr_tok_t toks[48];
    int ntok = 0;
    char * p = text;
    char * end = text + strlen(text);
    bool next_strong = false;
    char * next_sep_start = NULL;

    while (p < end && ntok < 48) {
        /* Consume leading separators */
        char * sep_s = p;
        bool strong = false;
        int sp_cnt = 0;
        while (p < end) {
            if (*p == ' ') { sp_cnt++; p++; }
            else if (*p == '\t') { strong = true; p++; }
            else if ((unsigned char) p[0] == 0xE3 && (unsigned char) p[1] == 0x80 &&
                     (unsigned char) p[2] == 0x80) { strong = true; p += 3; }
            else if ((*p == '/' || *p == '|') && p > text && p[-1] == ' ' &&
                     p + 1 < end && p[1] == ' ') { strong = true; p++; }
            else break;
        }
        if (sp_cnt >= 2) strong = true;
        if (p >= end) break;
        next_strong = strong;
        next_sep_start = sep_s;

        char * ts = p;
        while (p < end) {
            if (*p == ' ' || *p == '\t') break;
            if ((unsigned char) p[0] == 0xE3 && (unsigned char) p[1] == 0x80 &&
                (unsigned char) p[2] == 0x80) break;
            p++;
        }
        script_counts_t tc;
        count_scripts(ts, p, &tc);
        toks[ntok].start = ts;
        toks[ntok].end = p;
        toks[ntok].strong_sep_before = next_strong;
        toks[ntok].sep_start_before = next_sep_start;
        toks[ntok].is_jp_tok = (tc.kana > 0 ||
                                (tc.zh_feat == 0 && (tc.jp_feat > 0 || has_jp_kanji_word(ts, p))));
        ntok++;
    }

    if (ntok < 2) return false;

    int first_jp = -1, last_jp = -1;
    bool any_strong = false;
    for (int i = 0; i < ntok; i++) {
        if (toks[i].is_jp_tok) {
            if (first_jp < 0) first_jp = i;
            last_jp = i;
        }
        if (i > 0 && toks[i].strong_sep_before) any_strong = true;
    }

    /* Without song-level bilingual prior, require either a strong separator or clear JP tokens. */
    if (song_prior == SONG_PRIOR_NONE && !any_strong && first_jp < 0)
        return false;

    int best_k = -1;
    int best_score = -9999;

    for (int k = 1; k < ntok; k++) {
        char * l_end = toks[k - 1].end;
        char * r_start = toks[k].start;
        script_counts_t lc, rc;
        count_scripts(text, l_end, &lc);
        count_scripts(r_start, end, &rc);

        int sep_bonus = toks[k].strong_sep_before ? 18 : 0;

        /* Direction 1: JP on left, ZH on right */
        if (song_prior != SONG_PRIOR_ZH_JP && rc.kana == 0 && rc.hangul == 0 && rc.cjk >= 2) {
            /* Kana envelope guardrail: never split inside [first_jp .. last_jp]! */
            if (last_jp < 0 || k > last_jp) {
                int jps = score_jp_span(text, l_end, &lc);
                int zhs = score_zh_span(&rc);
                int bal = length_balance_bonus(lc.total_chars, rc.total_chars);
                int tot = jps + zhs + sep_bonus + bal;
                /* Guard against false splitting a monolingual Japanese line with spaces:
                 * require song_prior OR strong sep OR strong ZH function-word evidence! */
                bool allowed = (song_prior == SONG_PRIOR_JP_ZH && (jps >= 8 || (lc.cjk >= 2 && rc.zh_feat >= 1))) ||
                               (toks[k].strong_sep_before && lc.kana >= 2 && rc.cjk >= 2 && rc.latin == 0) ||
                               (lc.kana >= 2 && rc.zh_feat >= 2 && rc.latin == 0 && bal >= 7);
                if (allowed && tot > best_score) {
                    best_score = tot;
                    best_k = k;
                }
            }
        }

        /* Direction 2: ZH on left, JP on right */
        if (song_prior != SONG_PRIOR_JP_ZH && lc.kana == 0 && lc.hangul == 0 && lc.cjk >= 2) {
            if (first_jp < 0 || k <= first_jp) {
                int jps = score_jp_span(r_start, end, &rc);
                int zhs = score_zh_span(&lc);
                int bal = length_balance_bonus(rc.total_chars, lc.total_chars);
                int tot = jps + zhs + sep_bonus + bal;
                bool allowed = (song_prior == SONG_PRIOR_ZH_JP && (jps >= 8 || (rc.cjk >= 2 && lc.zh_feat >= 1))) ||
                               (toks[k].strong_sep_before && rc.kana >= 2 && lc.cjk >= 2 && lc.latin == 0) ||
                               (rc.kana >= 2 && lc.zh_feat >= 2 && lc.latin == 0 && bal >= 7);
                if (allowed && tot > best_score) {
                    best_score = tot;
                    best_k = k;
                }
            }
        }
    }

    int threshold = (song_prior != SONG_PRIOR_NONE) ? 14 : 26;
    if (best_k > 0 && best_score >= threshold) {
        *out_sep_start = toks[best_k].sep_start_before;
        *out_sep_end = toks[best_k].start;
        return true;
    }
    return false;
}

static int split_inline_impl(char * text, char * out_parts[], int max_parts, int song_prior)
{
    if (!text || max_parts <= 0) return 0;
    text = trim(text);
    if (!text[0]) return 0;
    if (max_parts == 1) {
        collapse_spaces(text);
        out_parts[0] = text;
        return 1;
    }

    size_t len = strlen(text);
    const char * end = text + len;

    /* Pass 1: explicit separators for Latin/Hangul <-> Asian */
    for (char * p = text; p < end; ) {
        char * sep_start = NULL;
        char * sep_end = NULL;
        bool strong = false;

        if ((p[0] == ' ' && (p[1] == '/' || p[1] == '|') && p[2] == ' ') ||
            (p[0] == '/' && p > text && p[1] && p[-1] == ' ')) {
            sep_start = p;
            sep_end = p + 3;
            if (sep_end > end) sep_end = (char *) end;
            strong = true;
        } else if (p[0] == '\t') {
            sep_start = p;
            sep_end = p + 1;
            while (sep_end < end && (*sep_end == ' ' || *sep_end == '\t')) sep_end++;
            strong = true;
        } else if ((unsigned char) p[0] == 0xE3 && (unsigned char) p[1] == 0x80 &&
                   (unsigned char) p[2] == 0x80) {
            sep_start = p;
            sep_end = p + 3;
            while (sep_end < end && (*sep_end == ' ' || *sep_end == '\t')) sep_end++;
            strong = true;
        } else if (p[0] == ' ' && p[1] == ' ') {
            sep_start = p;
            sep_end = p + 2;
            while (sep_end < end && (*sep_end == ' ' || *sep_end == '\t')) sep_end++;
            strong = true;
        }

        if (strong && sep_start > text && sep_end < end) {
            script_counts_t left, right;
            count_scripts(text, sep_start, &left);
            count_scripts(sep_end, end, &right);
            if (scripts_should_split_non_jp(&left, &right, true)) {
                *sep_start = '\0';
                char * head = trim(text);
                collapse_spaces(head);
                out_parts[0] = head;
                int rest = split_inline_impl(sep_end, out_parts + 1, max_parts - 1, song_prior);
                return 1 + rest;
            }
            p = sep_end;
            continue;
        }
        p++;
    }

    /* Pass 2: single-space boundary for Latin/Hangul <-> Asian */
    for (char * p = text; p < end; p++) {
        if (*p != ' ') continue;
        char * sep_end = p + 1;
        while (sep_end < end && *sep_end == ' ') sep_end++;
        if (p == text || sep_end >= end) continue;
        script_counts_t left, right;
        count_scripts(text, p, &left);
        count_scripts(sep_end, end, &right);
        if (scripts_should_split_non_jp(&left, &right, false)) {
            *p = '\0';
            char * head = trim(text);
            collapse_spaces(head);
            out_parts[0] = head;
            int rest = split_inline_impl(sep_end, out_parts + 1, max_parts - 1, song_prior);
            return 1 + rest;
        }
    }

    /* Pass 3: Hybrid JP <-> ZH split (Song Prior + Kana Envelope + Orthography + Length Balance) */
    char * jp_sep_s = NULL;
    char * jp_sep_e = NULL;
    if (find_jp_zh_split(text, song_prior, &jp_sep_s, &jp_sep_e) &&
        jp_sep_s && jp_sep_e && jp_sep_s > text && jp_sep_e < end) {
        *jp_sep_s = '\0';
        char * head = trim(text);
        collapse_spaces(head);
        out_parts[0] = head;
        int rest = split_inline_impl(jp_sep_e, out_parts + 1, max_parts - 1, song_prior);
        return 1 + rest;
    }

    collapse_spaces(text);
    out_parts[0] = text;
    return 1;
}

int shelf_lyrics_split_inline(char * text, char * out_parts[], int max_parts)
{
    if (!text || max_parts <= 0) return 0;
    if (!shelf_ui_lyrics_split_trans() || !shelf_ui_lyrics_smart_split()) {
        text = trim(text);
        if (!text[0]) return 0;
        collapse_spaces(text);
        out_parts[0] = text;
        return 1;
    }
    return split_inline_impl(text, out_parts, max_parts, SONG_PRIOR_NONE);
}

/* Promote current system language to sub[0] while preserving relative order of others. */
void shelf_lyrics_apply_lang_order(char * sub[], int sub_count, bool sys_lang_first)
{
    if (!sys_lang_first || sub_count < 2) return;
    const char * lang = shelf_i18n_lang();
    bool want_ja = lang && strncmp(lang, "ja", 2) == 0;
    bool want_ko = lang && strncmp(lang, "ko", 2) == 0;
    bool want_ru = lang && strncmp(lang, "ru", 2) == 0;
    bool want_fr_de = lang && (strncmp(lang, "fr", 2) == 0 || strncmp(lang, "de", 2) == 0);
    bool want_en = lang && strncmp(lang, "en", 2) == 0;
    int best_idx = -1;
    int best_score = 0;
    for (int i = 0; i < sub_count; i++) {
        if (!sub[i] || !sub[i][0]) continue;
        script_counts_t sc;
        count_scripts(sub[i], sub[i] + strlen(sub[i]), &sc);
        int s = 0;
        if (want_ja) {
            if (sc.kana > 0) s = sc.kana * 3 + sc.cjk;
        } else if (want_ko) {
            if (sc.hangul > 0) s = sc.hangul * 3;
        } else if (want_ru) {
            if (sc.cyrillic >= 2) s = sc.cyrillic * 3;
        } else if (want_fr_de) {
            if (sc.kana == 0 && sc.hangul == 0 && sc.cyrillic == 0 && sc.latin > sc.cjk && sc.latin >= 3) {
                s = sc.latin + sc.latin_ext * 20;
            }
        } else if (want_en) {
            if (sc.kana == 0 && sc.hangul == 0 && sc.cyrillic == 0 && sc.latin > sc.cjk && sc.latin >= 3) {
                s = sc.latin - sc.latin_ext * 6;
                if (s < 1) s = 1;
            }
        } else {
            if (sc.kana == 0 && sc.hangul == 0 && sc.cyrillic == 0 && sc.cjk >= 2 && sc.latin <= sc.cjk)
                s = score_zh_span(&sc) + sc.cjk;
        }
        if (s > best_score) {
            best_score = s;
            best_idx = i;
        }
    }
    if (best_idx > 0) {
        char * chosen = sub[best_idx];
        for (int i = best_idx; i > 0; i--) sub[i] = sub[i - 1];
        sub[0] = chosen;
    }
}

typedef struct {
    uint64_t ms;
    char * text;
    int order;
} sortable_line_t;

static int by_time(const void * a, const void * b)
{
    const sortable_line_t * x = (const sortable_line_t *) a;
    const sortable_line_t * y = (const sortable_line_t *) b;
    if (x->ms != y->ms) return x->ms < y->ms ? -1 : 1;
    return x->order - y->order;
}

static void push_sortable(sortable_line_t ** lines, int * count, int * cap,
                          uint64_t ms, char * text)
{
    if (*count >= LYRICS_LINES_MAX) return;
    if (*count == *cap) {
        int grown = *cap ? *cap * 2 : 64;
        if (grown > LYRICS_LINES_MAX) grown = LYRICS_LINES_MAX;
        sortable_line_t * bigger = (sortable_line_t *)
            realloc(*lines, (size_t) grown * sizeof(*bigger));
        if (!bigger) return;
        *lines = bigger;
        *cap = grown;
    }
    (*lines)[*count].ms = ms;
    (*lines)[*count].text = text;
    (*lines)[*count].order = *count;
    (*count)++;
}

/* Song-Level Prior detector: scans all lines once to determine if this LRC contains
 * inline JP->ZH or ZH->JP bilingual translations, preventing false splits on pure JP songs. */
static int detect_song_jp_prior(const sortable_line_t * lines, int count)
{
    int kana_lines = 0;
    int jp_zh_votes = 0;
    int zh_jp_votes = 0;
    for (int i = 0; i < count; i++) {
        const char * s = lines[i].text;
        if (!s || !s[0]) continue;
        const char * end = s + strlen(s);
        script_counts_t full;
        count_scripts(s, end, &full);
        if (full.kana < 2) continue;
        kana_lines++;

        /* Check if there's a clear kana-side vs pure-CJK+ZH-feature side in this line */
        for (const char * p = s; p < end; p++) {
            if (*p != ' ' && *p != '\t' &&
                !((unsigned char) p[0] == 0xE3 && (unsigned char) p[1] == 0x80 &&
                  (unsigned char) p[2] == 0x80)) continue;
            const char * r = p;
            while (r < end && (*r == ' ' || *r == '\t')) r++;
            if ((unsigned char) r[0] == 0xE3 && (unsigned char) r[1] == 0x80 &&
                (unsigned char) r[2] == 0x80) r += 3;
            while (r < end && (*r == ' ' || *r == '\t')) r++;
            if (p == s || r >= end) continue;
            script_counts_t lc, rc;
            count_scripts(s, p, &lc);
            count_scripts(r, end, &rc);
            if (lc.kana >= 2 && rc.kana == 0 && rc.hangul == 0 && rc.cjk >= 2 && rc.latin == 0 &&
                (rc.zh_feat >= 1 || (r - p) >= 2)) {
                jp_zh_votes++;
                break;
            }
            if (rc.kana >= 2 && lc.kana == 0 && lc.hangul == 0 && lc.cjk >= 2 && lc.latin == 0 &&
                (lc.zh_feat >= 1 || (r - p) >= 2)) {
                zh_jp_votes++;
                break;
            }
        }
    }
    if (kana_lines < 2) return SONG_PRIOR_NONE;
    if (jp_zh_votes >= 2 && jp_zh_votes * 4 >= kana_lines && jp_zh_votes >= zh_jp_votes * 2)
        return SONG_PRIOR_JP_ZH;
    if (zh_jp_votes >= 2 && zh_jp_votes * 4 >= kana_lines && zh_jp_votes >= jp_zh_votes * 2)
        return SONG_PRIOR_ZH_JP;
    return SONG_PRIOR_NONE;
}

static shelf_lyrics_opts_t current_opts(void)
{
    shelf_lyrics_opts_t o;
    o.split_trans = shelf_ui_lyrics_split_trans();
    o.smart_split = shelf_ui_lyrics_smart_split();
    o.sys_lang_first = shelf_ui_lyrics_sys_lang_first();
    return o;
}

static bool parse_text(char * text, const shelf_lyrics_opts_t * opts, shelf_lyrics_t * out)
{
    shelf_lyrics_opts_t def = current_opts();
    if (!opts) opts = &def;

    bool synced = false;
    for (char * p = text; *p;) {
        char * nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        if (!synced && line_has_time(p)) synced = true;
        if (nl) {
            *nl = '\n';
            p = nl + 1;
        } else break;
    }

    sortable_line_t * lines = NULL;
    int count = 0, cap = 0;
    int64_t offset = 0;
    bool blank_pending = false;
    char * p = text;
    while (p && *p) {
        char * nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        char * next = nl ? nl + 1 : NULL;
        char * line = trim(p);

        if (synced) {
            char * cur = line;
            while (*cur) {
                while (*cur == ' ' || *cur == '\t') cur++;
                if (*cur != '[') break;

                uint64_t times[16];
                int time_count = 0;
                bool saw_header = false;
                while (*cur == '[') {
                    char * end = strchr(cur, ']');
                    if (!end) break;
                    uint64_t ms = 0;
                    if (parse_time(cur + 1, (size_t) (end - cur - 1), &ms)) {
                        if (time_count < 16) times[time_count++] = ms;
                        cur = end + 1;
                        while (*cur == ' ' || *cur == '\t') cur++;
                    } else if (strncmp(cur + 1, "offset:", 7) == 0) {
                        offset = strtol(cur + 8, NULL, 10);
                        saw_header = true;
                        cur = end + 1;
                    } else if (isalpha((unsigned char) cur[1]) &&
                               memchr(cur + 1, ':', (size_t) (end - cur - 1))) {
                        saw_header = true;
                        cur = end + 1;
                    } else {
                        break;
                    }
                }
                if (time_count == 0) {
                    if (saw_header) continue;
                    break;
                }

                char * seg_start = cur;
                char * next_tag = NULL;
                for (char * scan = cur; *scan; scan++) {
                    if (*scan == '[') {
                        char * end = strchr(scan, ']');
                        uint64_t dummy = 0;
                        if (end && parse_time(scan + 1, (size_t) (end - scan - 1), &dummy)) {
                            next_tag = scan;
                            break;
                        }
                    }
                }

                if (next_tag) {
                    char * seg_end = next_tag;
                    while (seg_end > seg_start && (seg_end[-1] == ' ' || seg_end[-1] == '\t'))
                        seg_end--;
                    if (seg_end < next_tag) {
                        *seg_end = '\0';
                    } else {
                        size_t slen = (size_t) (seg_end - seg_start);
                        memmove(seg_start - 1, seg_start, slen);
                        seg_start--;
                        seg_start[slen] = '\0';
                    }
                    cur = next_tag;
                } else {
                    cur = seg_start + strlen(seg_start);
                }

                char * seg = trim(seg_start);
                strip_word_stamps(seg);
                for (int i = 0; i < time_count; i++)
                    push_sortable(&lines, &count, &cap, times[i], seg);
            }
        } else {
            bool header = false;
            while (*line == '[') {
                char * end = strchr(line, ']');
                if (!end) break;
                if (isalpha((unsigned char) line[1]) &&
                    memchr(line + 1, ':', (size_t) (end - line - 1))) {
                    header = true;
                    line = end + 1;
                } else break;
            }
            line = trim(line);
            strip_word_stamps(line);
            if (!header || line[0]) {
                if (!line[0]) {
                    blank_pending = count > 0;
                } else {
                    if (blank_pending) {
                        push_sortable(&lines, &count, &cap, 0, "");
                        blank_pending = false;
                    }
                    push_sortable(&lines, &count, &cap, 0, line);
                }
            }
        }

        p = next;
        if (!p) break;
    }

    if (count == 0 || !lines) {
        free(lines);
        return false;
    }
    if (synced)
        qsort(lines, (size_t) count, sizeof(*lines), by_time);

    int song_prior = (opts->split_trans && opts->smart_split)
        ? detect_song_jp_prior(lines, count)
        : SONG_PRIOR_NONE;

    /* When split_trans == false ("大杂烩显示"), allocate a secondary joined arena if needed. */
    size_t joined_cap = 0;
    if (!opts->split_trans) {
        for (int i = 0; i < count; i++) joined_cap += strlen(lines[i].text) + 4;
    }
    char * joined_buf = (!opts->split_trans && joined_cap > 0)
        ? (char *) malloc(joined_cap + 16) : NULL;
    size_t joined_pos = 0;

    out->lines = (shelf_lyric_line_t *) calloc((size_t) count, sizeof(*out->lines));
    if (!out->lines) {
        free(joined_buf);
        free(lines);
        return false;
    }

    int out_n = 0;
    for (int i = 0; i < count; i++) {
        int64_t ms64 = (int64_t) lines[i].ms;
        if (synced) {
            ms64 -= offset;
            if (ms64 < 0) ms64 = 0;
        }
        uint64_t ms = (uint64_t) ms64;

        char * parts[SHELF_LYRIC_MAX_SUB];
        int nparts = 0;
        if (opts->split_trans && opts->smart_split) {
            nparts = split_inline_impl(lines[i].text, parts, SHELF_LYRIC_MAX_SUB, song_prior);
        } else {
            char * t = trim(lines[i].text);
            if (t[0]) {
                collapse_spaces(t);
                parts[0] = t;
                nparts = 1;
            }
        }

        if (synced && out_n > 0 &&
            ms >= out->lines[out_n - 1].time_ms &&
            (ms - out->lines[out_n - 1].time_ms) <= LYRICS_MERGE_TOL_MS) {
            shelf_lyric_line_t * prev = &out->lines[out_n - 1];
            if (nparts == 0) continue;
            if (prev->sub_count == 1 && prev->sub[0][0] == '\0')
                prev->sub_count = 0;
            for (int k = 0; k < nparts && prev->sub_count < SHELF_LYRIC_MAX_SUB; k++) {
                bool dup = false;
                for (int j = 0; j < prev->sub_count; j++) {
                    if (strcmp(prev->sub[j], parts[k]) == 0) { dup = true; break; }
                }
                if (!dup) prev->sub[prev->sub_count++] = parts[k];
            }
            if (prev->sub_count > 0) prev->text = prev->sub[0];
            continue;
        }

        shelf_lyric_line_t * dst = &out->lines[out_n++];
        dst->time_ms = ms;
        if (nparts > 0) {
            for (int k = 0; k < nparts; k++) dst->sub[k] = parts[k];
            dst->sub_count = nparts;
            dst->text = dst->sub[0];
        } else {
            dst->sub[0] = "";
            dst->sub_count = 1;
            dst->text = dst->sub[0];
        }
    }

    /* Post-process every merged lyric block:
     * - If split_trans == false: flatten all sub[0..sub_count-1] into 1 joined string ("大杂烩显示").
     * - If split_trans == true: apply system-language-first ordering when enabled. */
    if (!opts->split_trans && joined_buf) {
        for (int i = 0; i < out_n; i++) {
            shelf_lyric_line_t * ln = &out->lines[i];
            if (ln->sub_count <= 1) continue;
            char * dst_s = joined_buf + joined_pos;
            size_t rem = joined_cap + 16 - joined_pos;
            size_t wrote = 0;
            for (int k = 0; k < ln->sub_count; k++) {
                if (!ln->sub[k] || !ln->sub[k][0]) continue;
                int n = snprintf(dst_s + wrote, rem - wrote, "%s%s",
                                 wrote > 0 ? " " : "", ln->sub[k]);
                if (n > 0 && (size_t) n < rem - wrote) wrote += (size_t) n;
            }
            joined_pos += wrote + 1;
            ln->sub[0] = dst_s;
            ln->sub_count = 1;
            ln->text = dst_s;
        }
        /* Swap arena ownership to joined_buf if used, or keep original arena alongside */
        if (joined_pos > 0) {
            /* Copy single-sub pointers into joined_buf too so freeing old arena is safe! */
            size_t total_need = joined_pos;
            for (int i = 0; i < out_n; i++) {
                if (out->lines[i].text < joined_buf || out->lines[i].text >= joined_buf + joined_pos)
                    total_need += strlen(out->lines[i].text) + 1;
            }
            char * unified = (char *) malloc(total_need + 16);
            if (unified) {
                size_t upos = 0;
                for (int i = 0; i < out_n; i++) {
                    size_t l = strlen(out->lines[i].text) + 1;
                    memcpy(unified + upos, out->lines[i].text, l);
                    out->lines[i].sub[0] = unified + upos;
                    out->lines[i].text = unified + upos;
                    out->lines[i].sub_count = 1;
                    upos += l;
                }
                free(out->arena);
                out->arena = unified;
            }
        }
        free(joined_buf);
    } else {
        free(joined_buf);
        for (int i = 0; i < out_n; i++) {
            shelf_lyric_line_t * ln = &out->lines[i];
            if (ln->sub_count >= 2) {
                shelf_lyrics_apply_lang_order(ln->sub, ln->sub_count, opts->sys_lang_first);
                ln->text = ln->sub[0];
            }
        }
    }

    free(lines);
    out->count = out_n;
    out->synced = synced;
    return out_n > 0;
}

bool shelf_lyrics_parse_string_opts(const char * utf8_text,
                                    const shelf_lyrics_opts_t * opts,
                                    shelf_lyrics_t * out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!utf8_text || !utf8_text[0]) return false;
    size_t len = strlen(utf8_text);
    char * copy = (char *) malloc(len + 1);
    if (!copy) return false;
    memcpy(copy, utf8_text, len + 1);
    out->arena = copy;
    if (!parse_text(copy, opts, out)) {
        shelf_lyrics_free(out);
        return false;
    }
    return true;
}

bool shelf_lyrics_parse_string(const char * utf8_text, shelf_lyrics_t * out)
{
    return shelf_lyrics_parse_string_opts(utf8_text, NULL, out);
}

bool shelf_lyrics_load(const char * track_path, const char * title, shelf_lyrics_t * out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!track_path || !track_path[0]) return false;

    char * text = read_by_names(track_path, title, "lrc", out->source, sizeof(out->source));
    if (!text) {
        shelf_embedded_t emb;
        if (shelf_embedded_read(track_path, SHELF_EMBED_LYRICS, &emb) && emb.lyrics) {
            text = emb.lyrics;
            emb.lyrics = NULL;
            snprintf(out->source, sizeof(out->source), "embedded");
            shelf_embedded_free(&emb);
        } else {
            shelf_embedded_free(&emb);
        }
    }
    if (!text) {
        text = read_by_names(track_path, title, "txt", out->source, sizeof(out->source));
        if (!text) {
            out->source[0] = '\0';
            return false;
        }
    }
    if (!strcmp(out->source, "embedded")) {
        if ((unsigned char) text[0] == 0xEF && (unsigned char) text[1] == 0xBB &&
            (unsigned char) text[2] == 0xBF)
            memmove(text, text + 3, strlen(text + 3) + 1);
    }
    out->arena = text;
    if (!parse_text(text, NULL, out)) {
        shelf_lyrics_free(out);
        return false;
    }
    return true;
}

void shelf_lyrics_free(shelf_lyrics_t * lyrics)
{
    if (!lyrics) return;
    free(lyrics->lines);
    free(lyrics->arena);
    memset(lyrics, 0, sizeof(*lyrics));
}

int shelf_lyrics_line_at(const shelf_lyrics_t * lyrics, uint64_t pos_ms)
{
    if (!lyrics || !lyrics->synced || lyrics->count <= 0) return -1;
    int lo = 0, hi = lyrics->count - 1, ans = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (lyrics->lines[mid].time_ms <= pos_ms) {
            ans = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return ans;
}
