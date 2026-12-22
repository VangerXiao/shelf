#include "shelf_artist.h"
#include "shelf.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define ARTIST_EXCEPTIONS_MAX 64
#define ARTIST_EXCEPTIONS_LEN 192
#define ARTIST_EXCEPTIONS_DEFAULT "AC/DC"

static bool g_loaded;
static bool g_split_artists = true;
static bool g_split_album_artists;
static unsigned g_separators = SHELF_ARTIST_SEP_DEFAULT;
static char g_exceptions[ARTIST_EXCEPTIONS_MAX][ARTIST_EXCEPTIONS_LEN];
static int g_exception_count;

static void normalize_separators(void)
{
    g_separators &= (SHELF_ARTIST_SEP_SEMICOLON | SHELF_ARTIST_SEP_SLASH |
                     SHELF_ARTIST_SEP_AMPERSAND | SHELF_ARTIST_SEP_COMMA |
                     SHELF_ARTIST_SEP_FEAT | SHELF_ARTIST_SEP_VS |
                     SHELF_ARTIST_SEP_X | SHELF_ARTIST_SEP_PLUS |
                     SHELF_ARTIST_SEP_WITH | SHELF_ARTIST_SEP_AND);
}

static void add_exception(const char * line)
{
    if (g_exception_count >= ARTIST_EXCEPTIONS_MAX) return;
    while (*line == ' ' || *line == '\t') line++;
    size_t n = strlen(line);
    while (n > 0 && (line[n - 1] == ' ' || line[n - 1] == '\t' ||
                     line[n - 1] == '\r' || line[n - 1] == '\n'))
        n--;
    if (n == 0 || line[0] == '#') return;
    if (n >= ARTIST_EXCEPTIONS_LEN) n = ARTIST_EXCEPTIONS_LEN - 1;
    memcpy(g_exceptions[g_exception_count], line, n);
    g_exceptions[g_exception_count][n] = '\0';
    g_exception_count++;
}

static void load_exceptions(void)
{
    g_exception_count = 0;
    char path[640];
    shelf_path(path, sizeof(path), "/artist_exceptions.txt");
    FILE * f = fopen(path, "r");
    if (f) {
        char line[512];
        while (fgets(line, sizeof(line), f))
            add_exception(line);
        fclose(f);
    }
    if (g_exception_count == 0)
        add_exception(ARTIST_EXCEPTIONS_DEFAULT);
}

void shelf_artist_config_load(void)
{
    if (g_loaded) return;
    g_loaded = true;
    g_split_artists = true;
    g_split_album_artists = false;
    g_separators = SHELF_ARTIST_SEP_DEFAULT;
    char path[640];
    shelf_path(path, sizeof(path), "/artist.cfg");
    FILE * f = fopen(path, "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            char * nl = strpbrk(line, "\r\n");
            if (nl) *nl = '\0';
            if (line[0] == '#' || !line[0]) continue;
            char * eq = strchr(line, '=');
            if (!eq) continue;
            *eq = '\0';
            const char * key = line;
            const char * val = eq + 1;
            if (strcmp(key, "split_artists") == 0)
                g_split_artists = atoi(val) != 0;
            else if (strcmp(key, "split_album_artists") == 0)
                g_split_album_artists = atoi(val) != 0;
            else if (strcmp(key, "separators") == 0)
                g_separators = (unsigned) strtoul(val, NULL, 10);
        }
        fclose(f);
    }
    normalize_separators();
    load_exceptions();
}

static void save_config(void)
{
    char path[640], tmp[650];
    shelf_path(path, sizeof(path), "/artist.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) {
        shelf_log("artist: cannot write %s: %s", path, strerror(errno));
        return;
    }
    fprintf(f, "# shelf artist\n");
    fprintf(f, "split_artists=%d\n", g_split_artists ? 1 : 0);
    fprintf(f, "split_album_artists=%d\n", g_split_album_artists ? 1 : 0);
    fprintf(f, "separators=%u\n", g_separators);
    if (fflush(f) != 0) { fclose(f); unlink(tmp); return; }
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (rename(tmp, path) != 0) unlink(tmp);
}

bool shelf_artist_split_artists(void)
{
    shelf_artist_config_load();
    return g_split_artists;
}

void shelf_artist_set_split_artists(bool on)
{
    shelf_artist_config_load();
    g_split_artists = on;
    save_config();
}

bool shelf_artist_split_album_artists(void)
{
    shelf_artist_config_load();
    return g_split_album_artists;
}

void shelf_artist_set_split_album_artists(bool on)
{
    shelf_artist_config_load();
    g_split_album_artists = on;
    save_config();
}

unsigned shelf_artist_separators(void)
{
    shelf_artist_config_load();
    return g_separators;
}

void shelf_artist_set_separators(unsigned separators)
{
    shelf_artist_config_load();
    g_separators = separators;
    normalize_separators();
    save_config();
}

/* ------------------------------------------------------------ tokenizer */

typedef struct {
    char text[SHELF_ARTIST_NAME_MAX];
    int len;
    bool in_brackets;
} artist_part_t;

static int word_at(const char * text, const char * p, unsigned separators, bool in_brackets)
{
    static const struct {
        unsigned bit;
        const char * word;
        bool stop;
        bool exact;
        bool outside;
    } words[] = {
        {SHELF_ARTIST_SEP_FEAT, "featuring", true, false, false},
        {SHELF_ARTIST_SEP_FEAT, "feat", true, false, false},
        {SHELF_ARTIST_SEP_FEAT, "ft", true, false, false},
        {SHELF_ARTIST_SEP_VS, "versus", true, false, false},
        {SHELF_ARTIST_SEP_VS, "vs", true, false, false},
        {SHELF_ARTIST_SEP_X, "x", false, true, true},
        {SHELF_ARTIST_SEP_WITH, "with", false, false, true},
        {SHELF_ARTIST_SEP_AND, "and", false, false, true},
    };
    if (p == text || (p[-1] != ' ' && p[-1] != '(' && p[-1] != '['))
        return 0;
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        if (!(separators & words[i].bit) || (words[i].outside && in_brackets))
            continue;
        size_t n = strlen(words[i].word);
        if ((words[i].exact ? strncmp(p, words[i].word, n) : strncasecmp(p, words[i].word, n)) != 0)
            continue;
        if (words[i].stop && p[n] == '.') return (int) n + 1;
        if (p[n] == ' ') return (int) n;
    }
    return 0;
}

static int symbol_at(const char * p, unsigned separators)
{
    static const struct {
        unsigned bit;
        const char * symbol;
    } syms[] = {
        {SHELF_ARTIST_SEP_SEMICOLON, ";"},
        {SHELF_ARTIST_SEP_SEMICOLON, "\xef\xbc\x9b"}, /* ; */
        {SHELF_ARTIST_SEP_SLASH, "/"},
        {SHELF_ARTIST_SEP_SLASH, "\xef\xbc\x8f"},     /* / */
        {SHELF_ARTIST_SEP_AMPERSAND, "&"},
        {SHELF_ARTIST_SEP_AMPERSAND, "\xef\xbc\x86"}, /* & */
        {SHELF_ARTIST_SEP_COMMA, ","},
        {SHELF_ARTIST_SEP_COMMA, "\xef\xbc\x8c"},     /* , */
        {SHELF_ARTIST_SEP_COMMA, "\xe3\x80\x81"},     /* ideographic comma */
        {SHELF_ARTIST_SEP_PLUS, "+"},
        {SHELF_ARTIST_SEP_PLUS, "\xef\xbc\x8b"},      /* + */
        {SHELF_ARTIST_SEP_X, "\xc3\x97"},             /* multiplication sign */
    };
    for (size_t i = 0; i < sizeof(syms) / sizeof(syms[0]); i++) {
        size_t n = strlen(syms[i].symbol);
        if ((separators & syms[i].bit) && strncmp(p, syms[i].symbol, n) == 0)
            return (int) n;
    }
    return 0;
}

static void trim_part(artist_part_t * part)
{
    char * s = part->text;
    int start = 0, end = part->len;
    for (;;) {
        while (start < end && (s[start] == ' ' || s[start] == '\t')) start++;
        while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t')) end--;
        if (end > start && (s[end - 1] == '(' || s[end - 1] == '[' ||
                            s[end - 1] == '-')) {
            end--;
            continue;
        }
        if (part->in_brackets && end > start &&
            (s[end - 1] == ')' || s[end - 1] == ']')) {
            end--;
            part->in_brackets = false;
            continue;
        }
        break;
    }
    memmove(s, s + start, (size_t) (end - start));
    s[end - start] = '\0';
    part->len = end - start;
}

int shelf_artist_split_names(const char * text, unsigned separators,
                             char out[][SHELF_ARTIST_NAME_MAX], int max)
{
    if (!text || !text[0] || !separators || !out || max <= 0) return 0;
    shelf_artist_config_load();
    artist_part_t * parts = (artist_part_t *) calloc(SHELF_ARTIST_PARTS_MAX, sizeof(*parts));
    if (!parts) return 0;
    int count = 1;
    int depth = 0;
    bool word_in_brackets = false;
    const char * p = text;
    while (*p) {
        artist_part_t * cur = &parts[count - 1];
        size_t keep = 0;
        for (int i = 0; i < g_exception_count && !keep; i++) {
            size_t n = strlen(g_exceptions[i]);
            if (n > 0 && strncasecmp(p, g_exceptions[i], n) == 0)
                keep = n;
        }
        int cut = 0;
        if (!keep) {
            int sym = symbol_at(p, separators);
            if (sym > 0)
                cut = (depth == 0 || word_in_brackets) ? sym : 0;
            else {
                cut = word_at(text, p, separators, depth > 0);
                word_in_brackets |= cut > 0 && depth > 0;
            }
        }
        if (cut > 0) {
            p += cut;
            if (count < SHELF_ARTIST_PARTS_MAX) {
                count++;
                parts[count - 1].in_brackets = depth > 0;
            }
            continue;
        }
        size_t n = keep ? keep : 1;
        if (!keep) {
            if (*p == '(' || *p == '[') depth++;
            else if ((*p == ')' || *p == ']') && depth > 0) {
                depth--;
                word_in_brackets = word_in_brackets && depth > 0;
            }
        }
        if (cur->len + (int) n < SHELF_ARTIST_NAME_MAX) {
            memcpy(cur->text + cur->len, p, n);
            cur->len += (int) n;
        }
        p += n;
    }

    int written = 0;
    for (int i = 0; i < count && written < max; i++) {
        parts[i].text[parts[i].len] = '\0';
        trim_part(&parts[i]);
        if (!parts[i].text[0]) continue;
        bool repeat = false;
        for (int j = 0; j < written && !repeat; j++)
            repeat = strcasecmp(out[j], parts[i].text) == 0;
        if (!repeat)
            snprintf(out[written++], SHELF_ARTIST_NAME_MAX, "%s", parts[i].text);
    }
    free(parts);
    return written > 1 ? written : 0;
}
