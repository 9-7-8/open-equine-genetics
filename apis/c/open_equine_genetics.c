/* Open Equine Genetics: see open_equine_genetics.h. C99, standard library only. */

#if defined(_WIN32) && !defined(_CRT_SECURE_NO_WARNINGS)
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "open_equine_genetics.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#endif

/* Every port must give the same sixth decimal, so a product and a sum are never fused
   into one rounded step. */
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#endif

/* ---- Arena: everything a database holds is freed at once ---- */

typedef struct block {
    struct block *next;
    size_t used, size;
} block;

typedef union { long double ld; void *p; long long ll; double d; } max_align;
#define ALIGN sizeof(max_align)
#define HEADER (((sizeof(block) + ALIGN - 1) / ALIGN) * ALIGN)
#define BLOCK_SIZE 65536

typedef struct {
    block *head;
} arena;

static void *arena_alloc(arena *a, size_t n)
{
    block *b = a->head;
    char *p;
    n = ((n + ALIGN - 1) / ALIGN) * ALIGN;
    if (n == 0)
        n = ALIGN;
    if (b == NULL || b->size - b->used < n) {
        size_t size = n > BLOCK_SIZE ? n : BLOCK_SIZE;
        b = (block *)malloc(HEADER + size);
        if (b == NULL)
            return NULL;
        b->used = 0;
        b->size = size;
        if (n > BLOCK_SIZE && a->head != NULL) {
            /* a large one goes behind the current block, which still has room */
            b->next = a->head->next;
            a->head->next = b;
        } else {
            b->next = a->head;
            a->head = b;
        }
    }
    p = (char *)b + HEADER + b->used;
    b->used += n;
    memset(p, 0, n);
    return p;
}

static void arena_free(arena *a)
{
    while (a->head != NULL) {
        block *next = a->head->next;
        free(a->head);
        a->head = next;
    }
}

/* ---- JSON ---- */

#define J_NULL OEG_JSON_NULL
#define J_FALSE OEG_JSON_FALSE
#define J_TRUE OEG_JSON_TRUE
#define J_NUM OEG_JSON_NUMBER
#define J_STR OEG_JSON_STRING
#define J_ARR OEG_JSON_ARRAY
#define J_OBJ OEG_JSON_OBJECT
typedef oeg_json_type jtype;

struct oeg_json {
    jtype type;
    double num;
    const char *str;
    size_t count;               /* items of an array or object */
    struct oeg_json *items;
    const char **keys;          /* an object's keys, in file order */
    int is_int;                 /* a number written without a fraction or exponent */
};
typedef struct oeg_json jval;

typedef struct {
    const char *p;
    arena *a;
    const char *error;
    int depth;
} jparser;

static void skip_ws(jparser *j)
{
    while (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')
        j->p++;
}

static int fail(jparser *j, const char *msg)
{
    if (j->error == NULL)
        j->error = msg;
    return 0;
}

static int hex4(const char *p, unsigned *out)
{
    unsigned v = 0;
    int i;
    for (i = 0; i < 4; i++) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return 0;
    }
    *out = v;
    return 1;
}

static char *put_utf8(char *o, unsigned c)
{
    if (c < 0x80) {
        *o++ = (char)c;
    } else if (c < 0x800) {
        *o++ = (char)(0xC0 | (c >> 6));
        *o++ = (char)(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        *o++ = (char)(0xE0 | (c >> 12));
        *o++ = (char)(0x80 | ((c >> 6) & 0x3F));
        *o++ = (char)(0x80 | (c & 0x3F));
    } else {
        *o++ = (char)(0xF0 | (c >> 18));
        *o++ = (char)(0x80 | ((c >> 12) & 0x3F));
        *o++ = (char)(0x80 | ((c >> 6) & 0x3F));
        *o++ = (char)(0x80 | (c & 0x3F));
    }
    return o;
}

/* Reads a string at j->p (on the opening quote). Decoded text is never longer than the
   escaped text, so one allocation of that length is enough. */
static int parse_string(jparser *j, const char **out)
{
    const char *s = ++j->p, *e = s;
    char *o, *buf;
    while (*e != '"') {
        if (*e == '\0')
            return fail(j, "unterminated string");
        if ((unsigned char)*e < 0x20)
            return fail(j, "control character in string");
        if (*e == '\\' && e[1] != '\0')
            e++;
        e++;
    }
    buf = o = (char *)arena_alloc(j->a, (size_t)(e - s) + 1);
    if (buf == NULL)
        return fail(j, "out of memory");
    while (j->p < e) {
        char c = *j->p++;
        unsigned u, lo;
        if (c != '\\') {
            *o++ = c;
            continue;
        }
        c = *j->p++;
        switch (c) {
        case '"': *o++ = '"'; break;
        case '\\': *o++ = '\\'; break;
        case '/': *o++ = '/'; break;
        case 'b': *o++ = '\b'; break;
        case 'f': *o++ = '\f'; break;
        case 'n': *o++ = '\n'; break;
        case 'r': *o++ = '\r'; break;
        case 't': *o++ = '\t'; break;
        case 'u':
            if (e - j->p < 4 || !hex4(j->p, &u))
                return fail(j, "bad \\u escape");
            j->p += 4;
            if (u >= 0xD800 && u < 0xDC00 && e - j->p >= 6 && j->p[0] == '\\' && j->p[1] == 'u'
                && hex4(j->p + 2, &lo) && lo >= 0xDC00 && lo < 0xE000) {
                u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
                j->p += 6;
            }
            o = put_utf8(o, u);
            break;
        default:
            return fail(j, "bad escape");
        }
    }
    *o = '\0';
    j->p = e + 1;
    *out = buf;
    return 1;
}

static int parse_value(jparser *j, jval *v);

/* Parses an array or object. Items are gathered in a growing buffer, then copied into the
   arena once their count is known. */
static int parse_container(jparser *j, jval *v, int object)
{
    char close = object ? '}' : ']';
    jval *items = NULL;
    const char **keys = NULL;
    size_t n = 0, cap = 0;
    int ok = 0;
    if (++j->depth > 256)
        return fail(j, "nested too deeply");
    j->p++;
    skip_ws(j);
    if (*j->p == close) {
        j->p++;
        ok = 1;
    }
    while (!ok) {
        if (n == cap) {
            size_t ncap = cap ? cap * 2 : 8;
            jval *ni = (jval *)realloc(items, ncap * sizeof *ni);
            if (ni == NULL) { fail(j, "out of memory"); break; }
            items = ni;
            if (object) {
                const char **nk = (const char **)realloc((void *)keys, ncap * sizeof *nk);
                if (nk == NULL) { fail(j, "out of memory"); break; }
                keys = nk;
            }
            cap = ncap;
        }
        skip_ws(j);
        if (object) {
            if (*j->p != '"') { fail(j, "expected a key"); break; }
            if (!parse_string(j, &keys[n])) break;
            skip_ws(j);
            if (*j->p != ':') { fail(j, "expected ':'"); break; }
            j->p++;
        }
        if (!parse_value(j, &items[n])) break;
        n++;
        skip_ws(j);
        if (*j->p == ',') {
            j->p++;
        } else if (*j->p == close) {
            j->p++;
            ok = 1;
        } else {
            fail(j, object ? "expected ',' or '}'" : "expected ',' or ']'");
            break;
        }
    }
    if (ok && n > 0) {
        v->items = (jval *)arena_alloc(j->a, n * sizeof *v->items);
        if (object)
            v->keys = (const char **)arena_alloc(j->a, n * sizeof *v->keys);
        if (v->items == NULL || (object && v->keys == NULL)) {
            ok = fail(j, "out of memory");
        } else {
            memcpy(v->items, items, n * sizeof *items);
            if (object)
                memcpy((void *)v->keys, (const void *)keys, n * sizeof *keys);
        }
    }
    free(items);
    free((void *)keys);
    v->type = object ? J_OBJ : J_ARR;
    v->count = n;
    j->depth--;
    return ok;
}

static int parse_number(jparser *j, jval *v)
{
    const char *p = j->p;
    char *end;
    int whole = 1;
    if (*p == '-') p++;
    if (*p < '0' || *p > '9')
        return fail(j, "unexpected character");
    while (*p >= '0' && *p <= '9') p++;
    if (*p == '.') {
        whole = 0;
        p++;
        if (*p < '0' || *p > '9') return fail(j, "bad number");
        while (*p >= '0' && *p <= '9') p++;
    }
    if (*p == 'e' || *p == 'E') {
        whole = 0;
        p++;
        if (*p == '+' || *p == '-') p++;
        if (*p < '0' || *p > '9') return fail(j, "bad number");
        while (*p >= '0' && *p <= '9') p++;
    }
    v->type = J_NUM;
    v->is_int = whole;
    v->num = strtod(j->p, &end);
    if (end != p)
        return fail(j, "bad number");
    j->p = p;
    return 1;
}

static int parse_word(jparser *j, const char *word, jtype type, jval *v)
{
    size_t n = strlen(word);
    if (strncmp(j->p, word, n) != 0)
        return fail(j, "unexpected character");
    j->p += n;
    v->type = type;
    return 1;
}

static int parse_value(jparser *j, jval *v)
{
    memset(v, 0, sizeof *v);
    skip_ws(j);
    switch (*j->p) {
    case '{': return parse_container(j, v, 1);
    case '[': return parse_container(j, v, 0);
    case '"': v->type = J_STR; return parse_string(j, &v->str);
    case 't': return parse_word(j, "true", J_TRUE, v);
    case 'f': return parse_word(j, "false", J_FALSE, v);
    case 'n': return parse_word(j, "null", J_NULL, v);
    default: return parse_number(j, v);
    }
}

static const jval *jget(const jval *obj, const char *key)
{
    size_t i;
    if (obj == NULL || obj->type != J_OBJ)
        return NULL;
    for (i = 0; i < obj->count; i++)
        if (strcmp(obj->keys[i], key) == 0)
            return &obj->items[i];
    return NULL;
}

/* ---- Loading ---- */

typedef struct {
    arena a;
    const char *sub;            /* the folder being read, for messages */
    const char *file;           /* the file being read, for messages */
    char *err;
    size_t errlen;
    int failed;
} loader;

static void report(loader *L, const char *fmt, ...)
{
    va_list ap;
    if (L->failed)
        return;
    L->failed = 1;
    if (L->err == NULL || L->errlen == 0)
        return;
    va_start(ap, fmt);
    vsnprintf(L->err, L->errlen, fmt, ap);
    va_end(ap);
}

static void *lalloc(loader *L, size_t n)
{
    void *p = arena_alloc(&L->a, n);
    if (p == NULL)
        report(L, "out of memory");
    return p;
}

/* Required fields report an error when missing; optional ones give NULL or the default. */
static const char *req_str(loader *L, const jval *obj, const char *key)
{
    const jval *v = jget(obj, key);
    if (v == NULL || v->type != J_STR) {
        report(L, "%s: \"%s\" is missing or not a string", L->file, key);
        return "";
    }
    return v->str;
}

static const char *opt_str(const jval *obj, const char *key)
{
    const jval *v = jget(obj, key);
    return v != NULL && v->type == J_STR ? v->str : NULL;
}

static int opt_bool(const jval *obj, const char *key, int dflt)
{
    const jval *v = jget(obj, key);
    if (v == NULL || (v->type != J_TRUE && v->type != J_FALSE))
        return dflt;
    return v->type == J_TRUE;
}

static int req_bool(loader *L, const jval *obj, const char *key)
{
    const jval *v = jget(obj, key);
    if (v == NULL || (v->type != J_TRUE && v->type != J_FALSE))
        report(L, "%s: \"%s\" is missing or not true or false", L->file, key);
    return v != NULL && v->type == J_TRUE;
}

static double req_num(loader *L, const jval *obj, const char *key)
{
    const jval *v = jget(obj, key);
    if (v == NULL || v->type != J_NUM) {
        report(L, "%s: \"%s\" is missing or not a number", L->file, key);
        return 0;
    }
    return v->num;
}

static double opt_num(const jval *obj, const char *key, double dflt)
{
    const jval *v = jget(obj, key);
    return v != NULL && v->type == J_NUM ? v->num : dflt;
}

/* An array field; a missing optional one is empty. */
static const jval *arr(loader *L, const jval *obj, const char *key, int required)
{
    static const jval empty = { J_ARR, 0, NULL, 0, NULL, NULL, 0 };
    const jval *v = jget(obj, key);
    if (v != NULL && v->type == J_ARR)
        return v;
    if (required || (v != NULL && v->type != J_NULL))
        report(L, "%s: \"%s\" is missing or not a list", L->file, key);
    return &empty;
}

/* An optional list of strings. */
static const char *const *str_list(loader *L, const jval *obj, const char *key, size_t *count)
{
    const jval *list = arr(L, obj, key, 0);
    const char **out = (const char **)lalloc(L, list->count * sizeof *out);
    size_t i, n = 0;
    *count = 0;
    if (out == NULL)
        return NULL;
    for (i = 0; i < list->count; i++)
        if (list->items[i].type == J_STR)
            out[n++] = list->items[i].str;
    *count = n;
    return (const char *const *)out;
}

/* A pair is a list of two ids; null is the missing copy on a sex-linked locus. */
static oeg_pair read_pair(loader *L, const jval *v)
{
    oeg_pair p;
    p.a = p.b = NULL;
    if (v == NULL || v->type != J_ARR || v->count != 2
        || (v->items[0].type != J_STR && v->items[0].type != J_NULL)
        || (v->items[1].type != J_STR && v->items[1].type != J_NULL)) {
        report(L, "%s: an allele pair is not a list of two ids", L->file);
        return p;
    }
    p.a = v->items[0].type == J_STR ? v->items[0].str : NULL;
    p.b = v->items[1].type == J_STR ? v->items[1].str : NULL;
    return p;
}

/* A table stores its pairs, its allele frequencies or both; the side the file does not
   store is worked out. order lists the locus's alleles (none for a breed pool, whose
   allele frequencies are not worked out). */
static void read_table(loader *L, const jval *d, const char *locus, const char *population,
                       const oeg_allele *order, size_t order_count, const char *inheritance, oeg_table *t)
{
    const jval *rows = arr(L, d, "genotypes", 0);
    const jval *freqs = arr(L, d, "alleles", 0);
    int x_linked = strcmp(inheritance, "x_linked") == 0, y_linked = strcmp(inheritance, "y_linked") == 0;
    size_t ng = rows->count, na = freqs->count, i, k, n;
    size_t room_g = ng ? ng : (y_linked ? 0 : na * (na + 1) / 2) + (x_linked || y_linked ? na : 0);
    size_t room_a = na ? na : order_count;
    oeg_share *s = (oeg_share *)lalloc(L, room_g * sizeof *s);
    oeg_allele_share *a = (oeg_allele_share *)lalloc(L, room_a * sizeof *a);
    t->locus = locus;
    t->population = population;
    t->evidence = req_str(L, d, "evidence");
    t->derived = opt_str(d, "derived");
    t->stored = ng && na ? "both" : na ? "alleles" : "genotypes";
    if (s == NULL || a == NULL)
        return;
    for (i = 0; i < ng; i++) {
        s[i].alleles = read_pair(L, jget(&rows->items[i], "alleles"));
        s[i].percent = req_num(L, &rows->items[i], "percent");
    }
    for (i = 0; i < na; i++) {
        a[i].allele = req_str(L, &freqs->items[i], "allele");
        a[i].frequency = req_num(L, &freqs->items[i], "frequency");
    }
    if (ng == 0) {
        /* Random mating: a pair of one allele is its frequency squared, a pair of two is
           twice the product. Multiplied left to right, as every port does. */
        n = 0;
        for (i = 0; i < na; i++) {
            for (k = i; k < na; k++) {
                double percent;
                if (i == k) {
                    percent = a[i].frequency * a[i].frequency;
                    percent = percent * 100.0;
                } else {
                    percent = 2.0 * a[i].frequency;
                    percent = percent * a[k].frequency;
                    percent = percent * 100.0;
                }
                if (!y_linked) {
                    s[n].alleles.a = a[i].allele;
                    s[n].alleles.b = a[k].allele;
                    s[n].percent = percent;
                    n++;
                }
            }
        }
        if (x_linked || y_linked) {
            for (i = 0; i < na; i++) {
                s[n].alleles.a = a[i].allele;
                s[n].alleles.b = NULL;
                s[n].percent = a[i].frequency * 100.0;
                n++;
            }
        }
        ng = n;
    } else if (na == 0) {
        /* Counted: each copy of an allele in a pair counts the pair's percent once. */
        double total = 0.0;
        for (i = 0; i < ng; i++) {
            if (s[i].alleles.a != NULL) total += s[i].percent;
            if (s[i].alleles.b != NULL) total += s[i].percent;
        }
        for (k = 0; k < order_count; k++) {
            double count = 0.0;
            int seen = 0;
            for (i = 0; i < ng; i++) {
                if (s[i].alleles.a != NULL && strcmp(s[i].alleles.a, order[k].id) == 0) { count += s[i].percent; seen = 1; }
                if (s[i].alleles.b != NULL && strcmp(s[i].alleles.b, order[k].id) == 0) { count += s[i].percent; seen = 1; }
            }
            if (seen && total > 0) {
                a[na].allele = order[k].id;
                a[na].frequency = count / total;
                na++;
            }
        }
    }
    t->genotypes = s;
    t->genotype_count = ng;
    t->alleles = a;
    t->allele_count = na;
}

static const oeg_table *read_pools(loader *L, const jval *list, size_t *count)
{
    oeg_table *t = (oeg_table *)lalloc(L, list->count * sizeof *t);
    size_t i;
    *count = 0;
    if (t == NULL)
        return NULL;
    for (i = 0; i < list->count; i++)
        read_table(L, &list->items[i], req_str(L, &list->items[i], "locus"), NULL, NULL, 0, "autosomal", &t[i]);
    *count = list->count;
    return t;
}

static const oeg_citation *read_citations(loader *L, const jval *d, size_t *count)
{
    const jval *list = arr(L, d, "citations", 0);
    oeg_citation *c = (oeg_citation *)lalloc(L, list->count * sizeof *c);
    size_t i;
    *count = 0;
    if (c == NULL)
        return NULL;
    for (i = 0; i < list->count; i++) {
        const jval *x = &list->items[i];
        c[i].source = req_str(L, x, "source");
        c[i].label = req_str(L, x, "label");
        c[i].url = req_str(L, x, "url");
        c[i].verified = req_bool(L, x, "verified");
        c[i].id = opt_str(x, "id");
    }
    *count = list->count;
    return c;
}

static const oeg_phenotype *find_phenotype(const oeg_gene *g, const char *id)
{
    size_t i;
    if (id == NULL)
        return NULL;
    for (i = 0; i < g->phenotype_count; i++)
        if (strcmp(g->phenotypes[i].id, id) == 0)
            return &g->phenotypes[i];
    return NULL;
}

static const oeg_condition *find_condition(const oeg_gene *g, const char *id)
{
    size_t i;
    if (id == NULL)
        return NULL;
    for (i = 0; i < g->condition_count; i++)
        if (strcmp(g->conditions[i].id, id) == 0)
            return &g->conditions[i];
    return NULL;
}

static const oeg_genotype_row *read_rows(loader *L, const oeg_gene *g, const jval *list, size_t *count)
{
    oeg_genotype_row *r = (oeg_genotype_row *)lalloc(L, list->count * sizeof *r);
    size_t i, k;
    *count = 0;
    if (r == NULL)
        return NULL;
    for (i = 0; i < list->count; i++) {
        const jval *x = &list->items[i];
        const jval *conds = arr(L, x, "conditions", 0);
        const jval *survival = jget(x, "survival");
        const oeg_condition **c = (const oeg_condition **)lalloc(L, conds->count * sizeof *c);
        r[i].alleles = read_pair(L, jget(x, "alleles"));
        r[i].phenotype = find_phenotype(g, opt_str(x, "phenotype"));
        if (c == NULL)
            return NULL;
        for (k = 0; k < conds->count; k++) {
            if (conds->items[k].type != J_STR || (c[k] = find_condition(g, conds->items[k].str)) == NULL)
                report(L, "%s: a genotype names an undeclared condition", L->file);
        }
        r[i].conditions = c;
        r[i].condition_count = conds->count;
        if (survival != NULL && survival->type == J_NUM) {
            r[i].has_survival = 1;
            r[i].survival = survival->num;
        } else if (survival != NULL && survival->type == J_ARR && survival->count == 2
                   && survival->items[0].type == J_NUM && survival->items[1].type == J_NUM) {
            r[i].has_survival = 1;
            r[i].survival = (survival->items[0].num + survival->items[1].num) / 2.0;
        }
    }
    *count = list->count;
    return r;
}

static void read_interactions(loader *L, oeg_gene *g, const jval *d)
{
    const jval *list, *dep;
    const char **depends;
    oeg_interaction_row *r;
    size_t i, k;
    if (d == NULL || d->type != J_OBJ || d->count == 0)
        return;
    dep = arr(L, d, "depends_on", 1);
    list = arr(L, d, "table", 1);
    depends = (const char **)lalloc(L, dep->count * sizeof *depends);
    r = (oeg_interaction_row *)lalloc(L, list->count * sizeof *r);
    if (depends == NULL || r == NULL)
        return;
    for (i = 0; i < dep->count; i++)
        depends[i] = dep->items[i].type == J_STR ? dep->items[i].str : "";
    for (i = 0; i < list->count; i++) {
        const jval *x = &list->items[i];
        const jval *with = jget(x, "with");
        oeg_locus_pair *w;
        r[i].alleles = read_pair(L, jget(x, "alleles"));
        r[i].phenotype = find_phenotype(g, opt_str(x, "phenotype"));
        if (with == NULL || with->type != J_OBJ) {
            report(L, "%s: an interaction has no \"with\"", L->file);
            continue;
        }
        w = (oeg_locus_pair *)lalloc(L, with->count * sizeof *w);
        if (w == NULL)
            return;
        for (k = 0; k < with->count; k++) {
            w[k].locus = with->keys[k];
            w[k].pair = read_pair(L, &with->items[k]);
        }
        r[i].with = w;
        r[i].with_count = with->count;
    }
    g->has_interactions = 1;
    g->depends_on = (const char *const *)depends;
    g->depends_on_count = dep->count;
    g->interactions = r;
    g->interaction_count = list->count;
}

static void read_phenotype(loader *L, const jval *x, oeg_phenotype *p)
{
    const jval *acts = arr(L, x, "acts_on", 0);
    const jval *masks = jget(x, "masks");
    oeg_act *a = (oeg_act *)lalloc(L, acts->count * sizeof *a);
    size_t i;
    p->id = req_str(L, x, "id");
    p->name = req_str(L, x, "name");
    p->description = req_str(L, x, "description");
    p->changes_coat = req_bool(L, x, "changes_coat");
    p->documented = opt_bool(x, "documented", 1);
    if (a == NULL)
        return;
    for (i = 0; i < acts->count; i++) {
        a[i].action = req_str(L, &acts->items[i], "action");
        a[i].pigment = req_str(L, &acts->items[i], "pigment");
        a[i].where = opt_str(&acts->items[i], "where");
    }
    p->acts_on = a;
    p->act_count = acts->count;
    if (masks != NULL && masks->type == J_OBJ && masks->count > 0) {
        oeg_mask *m = (oeg_mask *)lalloc(L, sizeof *m);
        const jval *what = jget(masks, "what");
        if (m == NULL)
            return;
        if (what != NULL && what->type == J_STR && strcmp(what->str, "coat_colour") == 0) {
            m->coat_colour = 1;
        } else if (what != NULL && what->type == J_STR) {
            const char **one = (const char **)lalloc(L, sizeof *one);
            if (one == NULL)
                return;
            one[0] = what->str;
            m->loci = (const char *const *)one;
            m->locus_count = 1;
        } else {
            m->loci = str_list(L, masks, "what", &m->locus_count);
        }
        m->onset = req_str(L, masks, "onset");
        m->complete = opt_bool(masks, "complete", 1);
        p->masks = m;
    }
}

static void read_seed(loader *L, const jval *x, oeg_seed *s)
{
    const jval *range = jget(x, "range");
    const jval *start = jget(x, "start");
    const jval *inherit = jget(x, "inherit");
    s->id = req_str(L, x, "id");
    s->name = opt_str(x, "name");
    s->description = opt_str(x, "description");
    s->kind = req_str(L, x, "kind");
    s->on = str_list(L, x, "on", &s->on_count);
    s->values = str_list(L, x, "values", &s->value_count);
    if (range != NULL && range->type == J_ARR && range->count == 2
        && range->items[0].type == J_NUM && range->items[1].type == J_NUM) {
        s->has_range = 1;
        s->low = range->items[0].num;
        s->high = range->items[1].num;
    }
    s->start_shape = opt_str(start, "shape");
    s->start_mean = opt_num(start, "mean", 0);
    s->start_sd = opt_num(start, "sd", 0);
    s->drift_sd = opt_num(inherit, "drift_sd", 0);
    s->redraw_chance = opt_num(inherit, "redraw_chance", 0);
    s->combine = opt_str(x, "combine");
}

static void read_gene(loader *L, const jval *d, oeg_gene *g)
{
    const jval *list, *v;
    oeg_allele *al;
    oeg_phenotype *ph;
    oeg_condition *co;
    oeg_table *fr;
    oeg_linkage *li;
    oeg_seed *se;
    size_t i, k;

    v = jget(d, "format");
    if (v == NULL || v->type != J_NUM || (v->num != 2 && v->num != 3)) {
        if (v != NULL && v->type == J_NUM)
            report(L, "%s/%s: format %g is not one this reader knows (2 and 3)", L->sub, L->file, v->num);
        else
            report(L, "%s/%s: no format this reader knows (2 and 3)", L->sub, L->file);
        return;
    }
    g->format = (int)v->num;
    g->raw = d;
    g->id = req_str(L, d, "id");
    g->name = req_str(L, d, "name");
    g->symbol = opt_str(d, "symbol");
    g->chromosome = opt_str(d, "chromosome");
    g->evidence = req_str(L, d, "evidence");
    g->summary = req_str(L, d, "summary");
    g->inheritance = req_str(L, d, "inheritance");
    g->affects_coat = req_bool(L, d, "affects_coat");
    g->affects_eye = opt_bool(d, "affects_eye", 0);

    list = arr(L, d, "alleles", 1);
    if ((al = (oeg_allele *)lalloc(L, list->count * sizeof *al)) == NULL)
        return;
    for (i = 0; i < list->count; i++) {
        const jval *x = &list->items[i];
        al[i].id = req_str(L, x, "id");
        al[i].name = req_str(L, x, "name");
        al[i].wild_type = req_bool(L, x, "wild_type");
        al[i].quality = opt_str(x, "quality");
        al[i].placeholder = opt_str(x, "placeholder");
        al[i].aliases = str_list(L, x, "aliases", &al[i].alias_count);
        al[i].composed_of = str_list(L, x, "composed_of", &al[i].composed_of_count);
        al[i].deprecated = opt_bool(x, "deprecated", 0);
    }
    g->alleles = al;
    g->allele_count = list->count;

    list = arr(L, d, "phenotypes", 1);
    if ((ph = (oeg_phenotype *)lalloc(L, list->count * sizeof *ph)) == NULL)
        return;
    for (i = 0; i < list->count; i++)
        read_phenotype(L, &list->items[i], &ph[i]);
    g->phenotypes = ph;
    g->phenotype_count = list->count;

    list = arr(L, d, "conditions", 0);
    if ((co = (oeg_condition *)lalloc(L, list->count * sizeof *co)) == NULL)
        return;
    for (i = 0; i < list->count; i++) {
        const jval *x = &list->items[i];
        co[i].id = req_str(L, x, "id");
        co[i].name = req_str(L, x, "name");
        co[i].description = req_str(L, x, "description");
        co[i].severity = req_str(L, x, "severity");
    }
    g->conditions = co;
    g->condition_count = list->count;

    list = arr(L, d, "frequencies", 1);
    if ((fr = (oeg_table *)lalloc(L, list->count * sizeof *fr)) == NULL)
        return;
    for (i = 0; i < list->count; i++)
        read_table(L, &list->items[i], g->id, req_str(L, &list->items[i], "population"),
                   g->alleles, g->allele_count, g->inheritance, &fr[i]);
    g->frequencies = fr;
    g->frequency_count = list->count;

    g->citations = read_citations(L, d, &g->citation_count);
    g->genotypes = read_rows(L, g, arr(L, d, "genotypes", 1), &g->genotype_count);
    g->nonviable_genotypes = read_rows(L, g, arr(L, d, "nonviable_genotypes", 0), &g->nonviable_count);
    read_interactions(L, g, jget(d, "interactions"));

    g->aliases = str_list(L, d, "aliases", &g->alias_count);
    g->replaces = str_list(L, d, "replaces", &g->replaces_count);
    g->dosage = opt_str(d, "dosage");
    g->effect_count = arr(L, d, "effects", 0)->count;
    v = jget(d, "retired");
    g->retired = v != NULL && v->type != J_NULL;

    v = jget(d, "position");
    if (v != NULL && v->type == J_OBJ) {
        oeg_position *p = (oeg_position *)lalloc(L, sizeof *p);
        if (p == NULL)
            return;
        p->assembly = req_str(L, v, "assembly");
        p->chromosome = req_str(L, v, "chromosome");
        p->start = (long long)req_num(L, v, "start");
        p->end = (long long)opt_num(v, "end", (double)p->start);
        g->position = p;
    }

    list = arr(L, d, "linkage", 0);
    if ((li = (oeg_linkage *)lalloc(L, list->count * sizeof *li)) == NULL)
        return;
    for (i = 0; i < list->count; i++) {
        const jval *x = &list->items[i];
        const jval *sep = jget(x, "separation");
        li[i].with = req_str(L, x, "with");
        li[i].percent = req_num(L, sep, "percent");
        li[i].evidence = req_str(L, sep, "evidence");
    }
    g->linkage = li;
    g->linkage_count = list->count;

    list = arr(L, d, "seed_values", 0);
    if ((se = (oeg_seed *)lalloc(L, list->count * sizeof *se)) == NULL)
        return;
    for (i = 0; i < list->count; i++) {
        /* kept sorted by id; a later one of the same id stays behind the earlier */
        oeg_seed s;
        memset(&s, 0, sizeof s);
        read_seed(L, &list->items[i], &s);
        for (k = i; k > 0 && strcmp(se[k - 1].id, s.id) > 0; k--)
            se[k] = se[k - 1];
        se[k] = s;
    }
    g->seed_values = se;
    g->seed_count = list->count;
}

static oeg_score read_score(loader *L, const jval *scores, const char *key)
{
    oeg_score s;
    const jval *v = jget(scores, key);
    s.low = s.high = 0;
    if (v != NULL && v->type == J_NUM) {
        s.low = s.high = v->num;
    } else if (v != NULL && v->type == J_ARR && v->count == 2
               && v->items[0].type == J_NUM && v->items[1].type == J_NUM) {
        s.low = v->items[0].num;
        s.high = v->items[1].num;
    } else {
        report(L, "%s: score \"%s\" is missing or not a number or [low, high]", L->file, key);
    }
    return s;
}

static void read_breed(loader *L, const jval *d, oeg_breed *b)
{
    const jval *scores = jget(d, "scores");
    const jval *list, *v;
    oeg_strain *st;
    size_t i;

    v = jget(d, "format");
    if (v == NULL || v->type != J_NUM || (v->num != 1 && v->num != 2)) {
        if (v != NULL && v->type == J_NUM)
            report(L, "%s/%s: format %g is not one this reader knows (1 and 2)", L->sub, L->file, v->num);
        else
            report(L, "%s/%s: no format this reader knows (1 and 2)", L->sub, L->file);
        return;
    }
    b->raw = d;
    b->id = req_str(L, d, "id");
    b->name = req_str(L, d, "name");
    b->country = req_str(L, d, "country");
    b->format = (int)v->num;
    b->reviewed = opt_bool(d, "reviewed", 0);
    v = jget(d, "country_code");
    if (v != NULL && v->type == J_STR) {
        const char **one = (const char **)lalloc(L, sizeof *one);
        if (one != NULL) {
            one[0] = v->str;
            b->country_codes = (const char *const *)one;
            b->country_code_count = 1;
        }
    } else if (v != NULL) {
        b->country_codes = str_list(L, d, "country_code", &b->country_code_count);
    }
    b->description = opt_str(d, "description");
    if (scores == NULL || scores->type != J_OBJ) {
        report(L, "%s: \"scores\" is missing", L->file);
    } else {
        b->scores.evidence = req_str(L, scores, "evidence");
        b->scores.speed = read_score(L, scores, "speed");
        b->scores.jump = read_score(L, scores, "jump");
        b->scores.health = read_score(L, scores, "health");
        b->scores.pull = read_score(L, scores, "pull");
    }
    b->pools = read_pools(L, arr(L, d, "pools", 1), &b->pool_count);

    list = arr(L, d, "strains", 0);
    if ((st = (oeg_strain *)lalloc(L, list->count * sizeof *st)) == NULL)
        return;
    for (i = 0; i < list->count; i++) {
        const jval *x = &list->items[i];
        st[i].name = req_str(L, x, "name");
        st[i].share = req_num(L, x, "share");
        st[i].pools = read_pools(L, arr(L, x, "pools", 1), &st[i].pool_count);
    }
    b->strains = st;
    b->strain_count = list->count;
    b->citations = read_citations(L, d, &b->citation_count);
}

static void read_famous_horse(loader *L, const jval *d, oeg_famous_horse *h)
{
    const jval *v, *genotype, *basis;
    oeg_locus_pair *pairs;
    const char **words;
    size_t i, j, n;

    v = jget(d, "format");
    if (v == NULL || v->type != J_NUM || v->num != 1) {
        if (v != NULL && v->type == J_NUM)
            report(L, "%s/%s: format %g is not one this reader knows (1)", L->sub, L->file, v->num);
        else
            report(L, "%s/%s: no format this reader knows (1)", L->sub, L->file);
        return;
    }
    h->raw = d;
    h->format = 1;
    h->id = req_str(L, d, "id");
    h->name = req_str(L, d, "name");
    h->layer = req_str(L, d, "layer");
    h->reviewed = req_bool(L, d, "reviewed");
    h->confidence = req_str(L, d, "confidence");
    v = jget(d, "sex");
    if (v != NULL && v->type == J_STR && strcmp(v->str, "mare") == 0)
        h->sex = OEG_MARE;
    else if (v != NULL && v->type == J_STR && strcmp(v->str, "stallion") == 0)
        h->sex = OEG_STALLION;
    else
        report(L, "%s: \"sex\" is neither mare nor stallion", L->file);
    h->gelding = opt_bool(d, "gelding", 0);
    genotype = jget(d, "genotype");
    basis = jget(d, "basis");
    if (genotype == NULL || genotype->type != J_OBJ || basis == NULL || basis->type != J_OBJ) {
        report(L, "%s: \"genotype\" or \"basis\" is missing", L->file);
        return;
    }
    n = genotype->count;
    pairs = (oeg_locus_pair *)lalloc(L, n * sizeof *pairs);
    words = (const char **)lalloc(L, 2 * n * sizeof *words);
    if (pairs == NULL || words == NULL)
        return;
    for (i = 0; i < n; i++) {
        /* insertion by locus id, so the genotype is sorted */
        const char *locus = genotype->keys[i];
        oeg_pair p = read_pair(L, &genotype->items[i]);
        const jval *w = jget(basis, locus);
        const char *w0 = "", *w1 = "";
        if (w == NULL || w->type != J_ARR || w->count != 2 || w->items[0].type != J_STR || w->items[1].type != J_STR)
            report(L, "%s: basis \"%s\" is not two words", L->file, locus);
        else {
            w0 = w->items[0].str;
            w1 = w->items[1].str;
        }
        for (j = i; j > 0 && strcmp(pairs[j - 1].locus, locus) > 0; j--) {
            pairs[j] = pairs[j - 1];
            words[2 * j] = words[2 * j - 2];
            words[2 * j + 1] = words[2 * j - 1];
        }
        pairs[j].locus = locus;
        pairs[j].pair = p;
        words[2 * j] = w0;
        words[2 * j + 1] = w1;
    }
    h->genotype.pairs = pairs;
    h->genotype.count = n;
    h->basis = (const char *const *)words;
    h->aliases = str_list(L, d, "aliases", &h->alias_count);
    h->breed = opt_str(d, "breed");
    v = jget(d, "work");
    if (v != NULL && v->type == J_OBJ) {
        oeg_work *w = (oeg_work *)lalloc(L, sizeof *w);
        if (w == NULL)
            return;
        w->title = req_str(L, v, "title");
        w->creator = opt_str(v, "creator");
        w->year = (int)opt_num(v, "year", 0);
        w->medium = req_str(L, v, "medium");
        h->work = w;
    }
    for (i = 0; i < 2; i++) {
        v = jget(d, i == 0 ? "sire" : "dam");
        if (v != NULL && v->type == J_OBJ) {
            oeg_parent *p = (oeg_parent *)lalloc(L, sizeof *p);
            if (p == NULL)
                return;
            p->name = req_str(L, v, "name");
            p->horse = opt_str(v, "horse");
            if (i == 0)
                h->sire = p;
            else
                h->dam = p;
        }
    }
    h->tested_by = str_list(L, d, "tested_by", &h->tested_by_count);
    h->citations = read_citations(L, d, &h->citation_count);
}

static void read_names(loader *L, const jval *d, const jval **out)
{
    req_str(L, d, "language");
    *out = d;
}

/* ---- Files ---- */

typedef struct {
    char **names;
    size_t count, cap;
} name_list;

static void names_free(name_list *n)
{
    size_t i;
    for (i = 0; i < n->count; i++)
        free(n->names[i]);
    free(n->names);
    n->names = NULL;
    n->count = n->cap = 0;
}

static int names_add(name_list *n, const char *name)
{
    size_t len = strlen(name);
    char *copy;
    if (len < 5 || strcmp(name + len - 5, ".json") != 0)
        return 1;
    if (n->count == n->cap) {
        size_t ncap = n->cap ? n->cap * 2 : 64;
        char **nn = (char **)realloc(n->names, ncap * sizeof *nn);
        if (nn == NULL)
            return 0;
        n->names = nn;
        n->cap = ncap;
    }
    if ((copy = (char *)malloc(len + 1)) == NULL)
        return 0;
    memcpy(copy, name, len + 1);
    n->names[n->count++] = copy;
    return 1;
}

/* The names of the .json files in a folder. The only platform code in this file. */
static int list_json(const char *dir, name_list *out)
{
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    HANDLE h;
    size_t len = strlen(dir);
    char *pattern = (char *)malloc(len + 3);
    int ok = 1;
    if (pattern == NULL)
        return 0;
    memcpy(pattern, dir, len);
    memcpy(pattern + len, "/*", 3);
    h = FindFirstFileA(pattern, &fd);
    free(pattern);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !names_add(out, fd.cFileName))
            ok = 0;
    } while (ok && FindNextFileA(h, &fd));
    FindClose(h);
    return ok;
#else
    DIR *d = opendir(dir);
    struct dirent *e;
    int ok = 1;
    if (d == NULL)
        return 0;
    while (ok && (e = readdir(d)) != NULL)
        ok = names_add(out, e->d_name);
    closedir(d);
    return ok;
#endif
}

static int cmp_names(const void *x, const void *y)
{
    return strcmp(*(char *const *)x, *(char *const *)y);
}

static char *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    char *buf = NULL;
    size_t n = 0, cap = 0;
    if (f == NULL)
        return NULL;
    for (;;) {
        size_t got;
        if (cap - n < 4096) {
            char *nb = (char *)realloc(buf, cap ? cap * 2 : 16384);
            if (nb == NULL) {
                free(buf);
                fclose(f);
                return NULL;
            }
            buf = nb;
            cap = cap ? cap * 2 : 16384;
        }
        got = fread(buf + n, 1, cap - n - 1, f);
        n += got;
        if (got == 0)
            break;
    }
    if (ferror(f)) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    buf[n] = '\0';
    *len = n;
    return buf;
}

static char *join(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    char *p = (char *)malloc(la + lb + 2);
    if (p == NULL)
        return NULL;
    memcpy(p, a, la);
    p[la] = '/';
    memcpy(p + la + 1, b, lb + 1);
    return p;
}

/* Parses every .json file in root/sub, in name order, and hands each to read. An optional
   folder that is not there holds no files. */
static void *read_dir(loader *L, const char *root, const char *sub, int optional, size_t item_size, size_t *count,
                      void (*read)(loader *, const jval *, void *))
{
    char *dir = join(root, sub);
    name_list names = { NULL, 0, 0 };
    char *items = NULL;
    size_t i;
    *count = 0;
    if (dir == NULL) {
        report(L, "out of memory");
        return NULL;
    }
    L->sub = sub;
    if (!list_json(dir, &names)) {
        if (!optional) {
            report(L, "cannot list %s", dir);
            goto done;
        }
        names_free(&names);
    }
    if (names.count > 0)
        qsort(names.names, names.count, sizeof *names.names, cmp_names);
    if ((items = (char *)lalloc(L, names.count * item_size)) == NULL)
        goto done;
    for (i = 0; i < names.count && !L->failed; i++) {
        char *path = join(dir, names.names[i]);
        size_t len = 0;
        char *text = path ? read_file(path, &len) : NULL;
        jparser j;
        jval v, *kept;
        L->file = names.names[i];
        if (text == NULL) {
            report(L, "cannot read %s/%s", sub, names.names[i]);
            free(path);
            break;
        }
        j.p = text;
        j.a = &L->a;
        j.error = NULL;
        j.depth = 0;
        if (parse_value(&j, &v)) {
            skip_ws(&j);
            if (*j.p != '\0' || (size_t)(j.p - text) != len)
                fail(&j, "text after the value");
        }
        if (j.error != NULL)
            report(L, "%s/%s: %s at byte %lu", sub, names.names[i], j.error, (unsigned long)(j.p - text));
        else if (v.type != J_OBJ)
            report(L, "%s/%s: not a JSON object", sub, names.names[i]);
        else if ((kept = (jval *)lalloc(L, sizeof *kept)) != NULL) {
            *kept = v;      /* the parsed file stays with the database */
            read(L, kept, items + i * item_size);
        }
        free(text);
        free(path);
    }
    *count = names.count;
done:
    names_free(&names);
    free(dir);
    return items;
}

static void read_gene_cb(loader *L, const jval *d, void *out) { read_gene(L, d, (oeg_gene *)out); }
static void read_breed_cb(loader *L, const jval *d, void *out) { read_breed(L, d, (oeg_breed *)out); }
static void read_names_cb(loader *L, const jval *d, void *out) { read_names(L, d, (const jval **)out); }
static void read_famous_horse_cb(loader *L, const jval *d, void *out) { read_famous_horse(L, d, (oeg_famous_horse *)out); }

static int cmp_genes(const void *x, const void *y)
{
    return strcmp(((const oeg_gene *)x)->id, ((const oeg_gene *)y)->id);
}

static int cmp_breeds(const void *x, const void *y)
{
    return strcmp(((const oeg_breed *)x)->id, ((const oeg_breed *)y)->id);
}

static int cmp_famous_horses(const void *x, const void *y)
{
    return strcmp(((const oeg_famous_horse *)x)->id, ((const oeg_famous_horse *)y)->id);
}

oeg_database *oeg_load(const char *root, char *err, size_t errlen)
{
    loader L;
    oeg_database *db;
    oeg_gene *genes = NULL;
    oeg_breed *breeds = NULL;
    const jval **names = NULL;
    oeg_famous_horse *famous = NULL;
    memset(&L, 0, sizeof L);
    L.err = err;
    L.errlen = errlen;
    if (err != NULL && errlen > 0)
        err[0] = '\0';
    db = (oeg_database *)lalloc(&L, sizeof *db);
    if (db != NULL) {
        genes = (oeg_gene *)read_dir(&L, root, "genes", 0, sizeof(oeg_gene), &db->all_gene_count, read_gene_cb);
        if (!L.failed)
            breeds = (oeg_breed *)read_dir(&L, root, "breeds", 0, sizeof(oeg_breed), &db->breed_count, read_breed_cb);
        if (!L.failed)
            names = (const jval **)read_dir(&L, root, "names", 1, sizeof(const jval *), &db->names_count, read_names_cb);
        if (!L.failed)
            famous = (oeg_famous_horse *)read_dir(&L, root, "horses", 1, sizeof(oeg_famous_horse), &db->famous_horse_count,
                                                  read_famous_horse_cb);
        if (!L.failed) {
            /* The loci in use and the retired ones are kept apart; both stay in all_genes. */
            const oeg_gene **in_use = (const oeg_gene **)lalloc(&L, db->all_gene_count * sizeof *in_use);
            const oeg_gene **retired = (const oeg_gene **)lalloc(&L, db->all_gene_count * sizeof *retired);
            size_t i;
            qsort(genes, db->all_gene_count, sizeof *genes, cmp_genes);
            qsort(breeds, db->breed_count, sizeof *breeds, cmp_breeds);
            if (db->famous_horse_count > 0)
                qsort(famous, db->famous_horse_count, sizeof *famous, cmp_famous_horses);
            if (in_use != NULL && retired != NULL) {
                for (i = 0; i < db->all_gene_count; i++) {
                    if (genes[i].retired)
                        retired[db->retired_count++] = &genes[i];
                    else
                        in_use[db->gene_count++] = &genes[i];
                }
            }
            db->all_genes = genes;
            db->genes = (const oeg_gene *const *)in_use;
            db->retired = (const oeg_gene *const *)retired;
            db->breeds = breeds;
            db->names = (const oeg_json *const *)names;
            db->famous_horses = famous;
        }
    }
    if (L.failed) {
        arena_free(&L.a);
        return NULL;
    }
    /* the arena's first block holds db itself, so it keeps a copy of its own head */
    db->internal = lalloc(&L, sizeof(arena));
    if (db->internal == NULL) {
        arena_free(&L.a);
        return NULL;
    }
    *(arena *)db->internal = L.a;
    return db;
}

void oeg_free(oeg_database *db)
{
    if (db != NULL) {
        arena a = *(arena *)db->internal;
        arena_free(&a);
    }
}

/* ---- Queries ---- */

const oeg_famous_horse *oeg_famous_horse_find(const oeg_database *db, const char *id)
{
    size_t lo = 0, hi;
    if (db == NULL || id == NULL)
        return NULL;
    hi = db->famous_horse_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int c = strcmp(db->famous_horses[mid].id, id);
        if (c == 0)
            return &db->famous_horses[mid];
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}

static int same(const char *a, const char *b)
{
    return a != NULL && b != NULL && strcmp(a, b) == 0;
}

static int in_list(const char *const *list, size_t count, const char *id)
{
    size_t i;
    if (id == NULL)
        return 0;
    for (i = 0; i < count; i++)
        if (strcmp(list[i], id) == 0)
            return 1;
    return 0;
}

const oeg_gene *oeg_gene_find(const oeg_database *db, const char *id)
{
    size_t lo = 0, hi;
    if (db == NULL || id == NULL)
        return NULL;
    hi = db->all_gene_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int c = strcmp(db->all_genes[mid].id, id);
        if (c == 0)
            return &db->all_genes[mid];
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}

const oeg_breed *oeg_breed_find(const oeg_database *db, const char *id)
{
    size_t lo = 0, hi;
    if (db == NULL || id == NULL)
        return NULL;
    hi = db->breed_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int c = strcmp(db->breeds[mid].id, id);
        if (c == 0)
            return &db->breeds[mid];
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}

const oeg_gene *oeg_sex_locus(const oeg_database *db)
{
    size_t i;
    for (i = 0; i < db->gene_count; i++)
        if (strcmp(db->genes[i]->inheritance, "sex_determining") == 0)
            return db->genes[i];
    return NULL;
}

static int same_ignoring_case(const char *a, const char *b)
{
    for (;; a++, b++) {
        unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z') x = (unsigned char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (unsigned char)(y - 'A' + 'a');
        if (x != y)
            return 0;
        if (x == '\0')
            return 1;
    }
}

size_t oeg_find(const oeg_database *db, const char *name, oeg_match *out, size_t max)
{
    size_t n = 0, i, k;
    if (db == NULL || name == NULL)
        return 0;
    for (i = 0; i < db->all_gene_count; i++) {
        const oeg_gene *g = &db->all_genes[i];
        int hit = strcmp(g->id, name) == 0;
        for (k = 0; !hit && k < g->alias_count; k++)
            hit = same_ignoring_case(g->aliases[k], name);
        if (hit) {
            if (out != NULL && n < max) {
                out[n].is_allele = 0;
                out[n].locus = g->id;
                out[n].allele = NULL;
            }
            n++;
        }
    }
    for (i = 0; i < db->all_gene_count; i++) {
        const oeg_gene *g = &db->all_genes[i];
        for (k = 0; k < g->allele_count; k++) {
            const oeg_allele *a = &g->alleles[k];
            if (strcmp(a->id, name) == 0 || in_list(a->aliases, a->alias_count, name)) {
                if (out != NULL && n < max) {
                    out[n].is_allele = 1;
                    out[n].locus = g->id;
                    out[n].allele = a->id;
                }
                n++;
            }
        }
    }
    return n;
}

const oeg_allele *oeg_gene_allele(const oeg_gene *gene, const char *id)
{
    size_t i;
    if (id == NULL)
        return NULL;
    for (i = 0; i < gene->allele_count; i++)
        if (strcmp(gene->alleles[i].id, id) == 0)
            return &gene->alleles[i];
    return NULL;
}

const oeg_phenotype *oeg_gene_phenotype(const oeg_gene *gene, const char *id)
{
    return find_phenotype(gene, id);
}

const oeg_condition *oeg_gene_condition(const oeg_gene *gene, const char *id)
{
    return find_condition(gene, id);
}

const oeg_seed *oeg_gene_seed(const oeg_gene *gene, const char *id)
{
    size_t i;
    if (id == NULL)
        return NULL;
    for (i = 0; i < gene->seed_count; i++)
        if (strcmp(gene->seed_values[i].id, id) == 0)
            return &gene->seed_values[i];
    return NULL;
}

const oeg_allele *oeg_gene_wild_type(const oeg_gene *gene)
{
    size_t i;
    for (i = 0; i < gene->allele_count; i++)
        if (gene->alleles[i].wild_type)
            return &gene->alleles[i];
    return NULL;
}

const oeg_allele *oeg_gene_placeholder(const oeg_gene *gene)
{
    size_t i;
    for (i = 0; i < gene->allele_count; i++)
        if (gene->alleles[i].placeholder != NULL && gene->alleles[i].placeholder[0] != '\0')
            return &gene->alleles[i];
    return NULL;
}

int oeg_gene_sex_linked(const oeg_gene *gene)
{
    return strcmp(gene->inheritance, "x_linked") == 0 || strcmp(gene->inheritance, "y_linked") == 0;
}

const oeg_strain *oeg_breed_strain(const oeg_breed *breed, const char *name)
{
    size_t i;
    if (name == NULL)
        return NULL;
    for (i = 0; i < breed->strain_count; i++)
        if (strcmp(breed->strains[i].name, name) == 0)
            return &breed->strains[i];
    return NULL;
}

oeg_pair oeg_gene_pair(const oeg_gene *gene, const char *a, const char *b)
{
    const oeg_allele *p = gene->format >= 3 ? oeg_gene_placeholder(gene) : NULL;
    oeg_pair out;
    out.a = p != NULL && same(a, p->id) ? NULL : a;
    out.b = p != NULL && same(b, p->id) ? NULL : b;
    return out;
}

/* Pairs are compared ignoring order, the missing copy counting as the empty string. */
int oeg_same_pair(oeg_pair x, oeg_pair y)
{
    const char *xa = x.a != NULL ? x.a : "", *xb = x.b != NULL ? x.b : "";
    const char *ya = y.a != NULL ? y.a : "", *yb = y.b != NULL ? y.b : "";
    return (strcmp(xa, ya) == 0 && strcmp(xb, yb) == 0)
        || (strcmp(xa, yb) == 0 && strcmp(xb, ya) == 0);
}

static const oeg_pair *genotype_pair(const oeg_genotype *genotype, const char *locus)
{
    size_t i;
    if (genotype == NULL)
        return NULL;
    for (i = 0; i < genotype->count; i++)
        if (strcmp(genotype->pairs[i].locus, locus) == 0)
            return &genotype->pairs[i].pair;
    return NULL;
}

static void make_outcome(const oeg_gene *g, const oeg_genotype_row *row, int viable,
                         const oeg_genotype *context, oeg_pair_outcome *out)
{
    const oeg_phenotype *phenotype = row->phenotype;
    size_t i, k;
    if (viable && g->has_interactions && context != NULL && context->count > 0) {
        int all = 1;
        for (i = 0; i < g->depends_on_count && all; i++)
            all = genotype_pair(context, g->depends_on[i]) != NULL;
        for (i = 0; all && i < g->interaction_count; i++) {
            const oeg_interaction_row *e = &g->interactions[i];
            int match = oeg_same_pair(e->alleles, row->alleles);
            for (k = 0; match && k < e->with_count; k++) {
                const oeg_pair *p = genotype_pair(context, e->with[k].locus);
                match = p != NULL && oeg_same_pair(e->with[k].pair, *p);
            }
            if (match) {
                phenotype = e->phenotype;
                break;
            }
        }
    }
    memset(out, 0, sizeof *out);
    out->alleles = row->alleles;
    out->phenotype = phenotype;
    out->conditions = row->conditions;
    out->condition_count = row->condition_count;
    out->viable = viable;
    out->found = 1;
    out->state = OEG_ABSENT;
}

int oeg_outcome(const oeg_gene *gene, const char *a, const char *b,
                const oeg_genotype *context, oeg_pair_outcome *out)
{
    oeg_pair p = oeg_gene_pair(gene, a, b);
    size_t i;
    for (i = 0; i < gene->genotype_count; i++)
        if (oeg_same_pair(gene->genotypes[i].alleles, p)) {
            make_outcome(gene, &gene->genotypes[i], 1, context, out);
            return 1;
        }
    for (i = 0; i < gene->nonviable_count; i++)
        if (oeg_same_pair(gene->nonviable_genotypes[i].alleles, p)) {
            make_outcome(gene, &gene->nonviable_genotypes[i], 0, context, out);
            return 1;
        }
    memset(out, 0, sizeof *out);
    return 0;
}

size_t oeg_cross(const oeg_gene *gene, oeg_pair dam, oeg_pair sire, oeg_offspring *out, size_t max)
{
    oeg_offspring result[4];
    const char *ds[2], *ss[2];
    size_t n = 0, i, x, y;
    dam = oeg_gene_pair(gene, dam.a, dam.b);
    sire = oeg_gene_pair(gene, sire.a, sire.b);
    ds[0] = dam.a; ds[1] = dam.b;
    ss[0] = sire.a; ss[1] = sire.b;
    for (x = 0; x < 2; x++) {
        for (y = 0; y < 2; y++) {
            oeg_pair p;
            int seen = 0;
            p.a = ds[x];
            p.b = ss[y];
            for (i = 0; i < n && !seen; i++)
                if (oeg_same_pair(result[i].alleles, p)) {
                    result[i].probability += 0.25;
                    seen = 1;
                }
            if (seen)
                continue;
            result[n].found = oeg_outcome(gene, p.a, p.b, NULL, &result[n].outcome);
            result[n].alleles = result[n].found ? result[n].outcome.alleles : p;
            result[n].probability = 0.25;
            n++;
        }
    }
    if (n > max)
        n = max;
    for (i = 0; i < n; i++)
        out[i] = result[i];
    return n;
}

const oeg_table *oeg_frequency_table(const oeg_gene *gene, const char *population)
{
    size_t i;
    if (population == NULL)
        population = OEG_GENERAL_POPULATION;
    for (i = 0; i < gene->frequency_count; i++)
        if (gene->frequencies[i].population != NULL && strcmp(gene->frequencies[i].population, population) == 0)
            return &gene->frequencies[i];
    return NULL;
}

double oeg_separation(const oeg_gene *gene, const char *other)
{
    size_t i;
    for (i = 0; i < gene->linkage_count; i++)
        if (same(gene->linkage[i].with, other))
            return gene->linkage[i].percent;
    return 50.0;
}

const oeg_table *oeg_breed_pool(const oeg_breed *breed, const char *locus, const char *strain)
{
    const oeg_strain *s = strain != NULL ? oeg_breed_strain(breed, strain) : NULL;
    size_t i;
    if (s != NULL)
        for (i = 0; i < s->pool_count; i++)
            if (strcmp(s->pools[i].locus, locus) == 0)
                return &s->pools[i];
    for (i = 0; i < breed->pool_count; i++)
        if (strcmp(breed->pools[i].locus, locus) == 0)
            return &breed->pools[i];
    return NULL;
}

const oeg_table *oeg_genotype_table(const oeg_database *db, const char *locus,
                                    const char *breed, const char *strain)
{
    const oeg_breed *b = breed != NULL ? oeg_breed_find(db, breed) : NULL;
    const oeg_table *table = b != NULL ? oeg_breed_pool(b, locus, strain) : NULL;
    const oeg_gene *g;
    if (table == NULL && (g = oeg_gene_find(db, locus)) != NULL)
        table = oeg_frequency_table(g, NULL);
    return table;
}

const char *oeg_state_name(oeg_state state)
{
    return state == OEG_SHOWING ? "showing" : state == OEG_PRESENT_NOT_SHOWING ? "present_not_showing" : "absent";
}

const char *oeg_sex_name(oeg_sex sex)
{
    return sex == OEG_STALLION ? "stallion" : "mare";
}

/* ---- One horse ---- */

static uint64_t fallback_state = 0x9E3779B97F4A7C15u;

static oeg_pair pair_of(const char *a, const char *b)
{
    oeg_pair p;
    p.a = a;
    p.b = b;
    return p;
}

/* The pair of a horse nothing is known about: two wild-type copies, or what its sex
   leaves of them on a sex-linked locus. */
static oeg_pair wild_pair(const oeg_gene *g, int male)
{
    const oeg_allele *w = oeg_gene_wild_type(g);
    const char *wild = w != NULL ? w->id : g->allele_count > 0 ? g->alleles[0].id : "";
    const oeg_allele *placeholder;
    if (g->format >= 3) {
        if (strcmp(g->inheritance, "x_linked") == 0)
            return male ? pair_of(wild, NULL) : pair_of(wild, wild);
        if (strcmp(g->inheritance, "y_linked") == 0)
            return male ? pair_of(NULL, wild) : pair_of(NULL, NULL);
        return pair_of(wild, wild);
    }
    placeholder = oeg_gene_placeholder(g);
    return pair_of(wild, placeholder != NULL && male ? placeholder->id : wild);
}

/* The sex locus's pair of a stallion: its wild type and its other allele. */
static oeg_pair stallion_pair(const oeg_gene *sex_gene)
{
    const oeg_allele *w = oeg_gene_wild_type(sex_gene);
    const char *wild = w != NULL ? w->id : "", *other = wild;
    size_t i;
    for (i = 0; i < sex_gene->allele_count; i++)
        if (!sex_gene->alleles[i].wild_type) {
            other = sex_gene->alleles[i].id;
            break;
        }
    return pair_of(wild, other);
}

static int pair_is_male(const oeg_gene *sex_gene, oeg_pair p)
{
    oeg_pair_outcome o;
    return oeg_outcome(sex_gene, p.a, p.b, NULL, &o) && o.phenotype != NULL && strcmp(o.phenotype->id, "male") == 0;
}

oeg_sex oeg_sex_of(const oeg_database *db, const oeg_genotype *genotype)
{
    const oeg_gene *sex_gene = oeg_sex_locus(db);
    const oeg_pair *p = sex_gene != NULL ? genotype_pair(genotype, sex_gene->id) : NULL;
    return p != NULL && pair_is_male(sex_gene, *p) ? OEG_STALLION : OEG_MARE;
}

/* The database's own string for an allele id, so that a result does not hang on the
   caller's strings. */
static const char *own_id(const oeg_gene *g, const char *id)
{
    const oeg_allele *a = oeg_gene_allele(g, id);
    return a != NULL ? a->id : id;
}

int oeg_complete(const oeg_database *db, const oeg_genotype *genotype, oeg_sex sex, oeg_genotype *out)
{
    const oeg_gene *sex_gene = oeg_sex_locus(db);
    oeg_locus_pair *pairs = (oeg_locus_pair *)malloc((db->gene_count + 1) * sizeof *pairs);
    oeg_pair sex_pair = pair_of(NULL, NULL);
    int male = sex == OEG_STALLION;
    size_t i;
    out->pairs = NULL;
    out->count = 0;
    if (pairs == NULL)
        return 0;
    if (sex_gene != NULL) {
        const oeg_pair *given = genotype_pair(genotype, sex_gene->id);
        if (sex == OEG_STALLION)
            sex_pair = stallion_pair(sex_gene);
        else if (sex == OEG_MARE || given == NULL)
            sex_pair = wild_pair(sex_gene, 0);
        else
            sex_pair = pair_of(own_id(sex_gene, given->a), own_id(sex_gene, given->b));
        male = pair_is_male(sex_gene, sex_pair);
    }
    for (i = 0; i < db->gene_count; i++) {
        const oeg_gene *g = db->genes[i];
        const oeg_pair *given = genotype_pair(genotype, g->id);
        pairs[i].locus = g->id;
        if (g == sex_gene) {
            pairs[i].pair = sex_pair;
        } else if (given != NULL) {
            oeg_pair p = oeg_gene_pair(g, given->a, given->b);
            pairs[i].pair = pair_of(own_id(g, p.a), own_id(g, p.b));
        } else {
            pairs[i].pair = wild_pair(g, male);
        }
    }
    out->pairs = pairs;
    out->count = db->gene_count;
    return 1;
}

void oeg_genotype_free(oeg_genotype *genotype)
{
    if (genotype != NULL) {
        free((void *)genotype->pairs);
        genotype->pairs = NULL;
        genotype->count = 0;
    }
}

/* ---- What shows ---- */

typedef struct {
    oeg_hider *items;
    size_t count, cap;
} hider_list;

static int hider_add(hider_list *h, const char *locus, const oeg_phenotype *phenotype)
{
    if (h->count == h->cap) {
        size_t ncap = h->cap ? h->cap * 2 : 32;
        oeg_hider *ni = (oeg_hider *)realloc(h->items, ncap * sizeof *ni);
        if (ni == NULL)
            return 0;
        h->items = ni;
        h->cap = ncap;
    }
    h->items[h->count].locus = locus;
    h->items[h->count].phenotype = phenotype;
    h->count++;
    return 1;
}

/* The parts of the horse a "where" covers: 1 body, 2 legs, 4 long hair. */
static int regions(const char *where)
{
    if (where == NULL || strcmp(where, "whole") == 0) return 7;
    if (strcmp(where, "body") == 0) return 1;
    if (strcmp(where, "points") == 0) return 6;
    if (strcmp(where, "hair_only") == 0) return 4;
    return 0;
}

static int on_eumelanin(const oeg_act *a)
{
    return strcmp(a->pigment, "eumelanin") == 0 || strcmp(a->pigment, "both") == 0;
}

static int on_pheomelanin(const oeg_act *a)
{
    return strcmp(a->pigment, "pheomelanin") == 0 || strcmp(a->pigment, "both") == 0;
}

/* The working behind oeg_outcomes, oeg_pigment_state and oeg_colour_name. Returns one
   entry per pair of the genotype (free with free), or NULL if out of memory. shows, if
   asked for, gets one flag per entry (free with free): the outcome shows before any mask
   is applied. */
static oeg_pair_outcome *evaluate(const oeg_database *db, const oeg_genotype *genotype, int newborn,
                                  int **shows_out, oeg_pigment *pigment_out)
{
    size_t n = genotype != NULL ? genotype->count : 0, m = 0, i, k, k2, x;
    size_t *order = (size_t *)malloc((n + 1) * sizeof *order);          /* the known loci, in id order */
    const oeg_gene **genes = (const oeg_gene **)calloc(n + 1, sizeof *genes);
    oeg_pair_outcome *rows = (oeg_pair_outcome *)calloc(n + 1, sizeof *rows);
    const oeg_phenotype **phen = (const oeg_phenotype **)calloc(n + 1, sizeof *phen);
    int *shows = (int *)calloc(n + 1, sizeof *shows);
    size_t *first = (size_t *)calloc(n + 1, sizeof *first);
    hider_list hidden = { NULL, 0, 0 };
    oeg_pair_outcome *result = NULL;
    const char *eumelanin = "whole", *pheomelanin;
    int red_removed = 0, ok = 1;
    size_t extra;

    if (order == NULL || genes == NULL || rows == NULL || phen == NULL || shows == NULL || first == NULL)
        goto done;

    for (i = 0; i < n; i++) {
        const oeg_gene *g = oeg_gene_find(db, genotype->pairs[i].locus);
        int again = 0;
        for (k = 0; g != NULL && k < i && !again; k++)
            again = genes[k] == g;
        if (g == NULL || again)
            continue;
        genes[i] = g;
        for (k = m; k > 0 && strcmp(genes[order[k - 1]]->id, g->id) > 0; k--)
            order[k] = order[k - 1];
        order[k] = i;
        m++;
    }
    for (k = 0; k < m; k++) {
        i = order[k];
        if (oeg_outcome(genes[i], genotype->pairs[i].pair.a, genotype->pairs[i].pair.b, genotype, &rows[i]))
            phen[i] = rows[i].phenotype;
    }

    /* The pigment state: "removes" first, then "restricts"; red is seen only where black is not. */
    for (k = 0; k < m; k++) {
        const oeg_phenotype *p = phen[order[k]];
        for (x = 0; p != NULL && x < p->act_count; x++) {
            if (strcmp(p->acts_on[x].action, "removes") == 0) {
                if (on_eumelanin(&p->acts_on[x])) eumelanin = "absent";
                if (on_pheomelanin(&p->acts_on[x])) red_removed = 1;
            }
        }
    }
    for (k = 0; k < m; k++) {
        const oeg_phenotype *p = phen[order[k]];
        for (x = 0; p != NULL && x < p->act_count; x++) {
            if (strcmp(p->acts_on[x].action, "restricts") == 0 && on_eumelanin(&p->acts_on[x])
                && strcmp(eumelanin, "absent") != 0)
                eumelanin = p->acts_on[x].where != NULL ? p->acts_on[x].where : "whole";
        }
    }
    pheomelanin = red_removed ? "absent"
                : strcmp(eumelanin, "absent") == 0 ? "whole"
                : strcmp(eumelanin, "whole") == 0 ? "absent" : "body";
    if (pigment_out != NULL) {
        pigment_out->eumelanin = eumelanin;
        pigment_out->pheomelanin = pheomelanin;
    }

    for (k = 0; k < m && ok; k++) {
        const oeg_gene *gene;
        const oeg_phenotype *p;
        oeg_pair_outcome *o;
        int sh = 0;
        i = order[k];
        o = &rows[i];
        first[i] = hidden.count;
        if (!o->found)
            continue;
        gene = genes[i];
        p = o->phenotype;
        o->carried = p;
        if (p == NULL) {
            o->state = OEG_ABSENT;
        } else if (!p->changes_coat) {
            oeg_pair_outcome plain;
            int has_plain = oeg_outcome(gene, genotype->pairs[i].pair.a, genotype->pairs[i].pair.b, NULL, &plain);
            if (gene->has_interactions && has_plain && plain.phenotype != NULL
                && strcmp(plain.phenotype->id, p->id) != 0 && plain.phenotype->changes_coat) {
                /* The row's outcome is there, hidden by the loci the table depends on. */
                o->carried = plain.phenotype;
                o->state = OEG_PRESENT_NOT_SHOWING;
                for (x = 0; x < gene->depends_on_count && ok; x++)
                    for (k2 = 0; k2 < m && ok; k2++)
                        if (strcmp(genes[order[k2]]->id, gene->depends_on[x]) == 0 && phen[order[k2]] != NULL)
                            ok = hider_add(&hidden, genes[order[k2]]->id, phen[order[k2]]);
            } else {
                o->state = OEG_ABSENT;
            }
        } else {
            sh = 1;
            if (p->act_count > 0) {
                int mine_eu = 0, mine_ph = 0;
                sh = 0;
                for (x = 0; x < p->act_count; x++) {
                    const oeg_act *act = &p->acts_on[x];
                    int eu = on_eumelanin(act), ph = on_pheomelanin(act);
                    mine_eu = mine_eu || eu;
                    mine_ph = mine_ph || ph;
                    if (strcmp(act->action, "removes") == 0) {
                        sh = 1;     /* it is what took the pigment away */
                    } else if (strcmp(act->action, "restricts") == 0) {
                        if (eu && strcmp(eumelanin, "absent") != 0)
                            sh = 1;
                    } else if ((eu && (regions(act->where) & regions(eumelanin)))
                               || (ph && (regions(act->where) & regions(pheomelanin)))) {
                        sh = 1;
                    }
                }
                if (!sh) {
                    /* What took the pigment away: every outcome that removes or restricts
                       a pigment this one acts on. */
                    for (k2 = 0; k2 < m && ok; k2++) {
                        const oeg_phenotype *q = phen[order[k2]];
                        int takes = 0;
                        if (q == NULL || order[k2] == i)
                            continue;
                        for (x = 0; x < q->act_count && !takes; x++) {
                            const oeg_act *a = &q->acts_on[x];
                            takes = (strcmp(a->action, "removes") == 0 || strcmp(a->action, "restricts") == 0)
                                 && (strcmp(a->pigment, "both") == 0
                                     || (mine_eu && strcmp(a->pigment, "eumelanin") == 0)
                                     || (mine_ph && strcmp(a->pigment, "pheomelanin") == 0));
                        }
                        if (takes)
                            ok = hider_add(&hidden, genes[order[k2]]->id, q);
                    }
                }
            }
            o->state = sh ? OEG_SHOWING : OEG_PRESENT_NOT_SHOWING;
        }
        if (o->state != OEG_ABSENT) {
            for (k2 = 0; k2 < m && ok; k2++) {
                const oeg_phenotype *q = phen[order[k2]];
                const oeg_mask *mask = q != NULL ? q->masks : NULL;
                int progressive;
                if (mask == NULL || order[k2] == i)
                    continue;
                progressive = strcmp(mask->onset, "progressive") == 0;
                if (newborn && progressive)
                    continue;
                if (!(mask->coat_colour ? gene->affects_coat : in_list(mask->loci, mask->locus_count, gene->id)))
                    continue;
                if (progressive && p != NULL && p->masks != NULL && strcmp(p->masks->onset, "birth") == 0)
                    continue;
                ok = hider_add(&hidden, genes[order[k2]]->id, q);
                if (mask->complete)
                    o->state = OEG_PRESENT_NOT_SHOWING;
            }
        }
        shows[i] = sh;
        o->hidden_count = hidden.count - first[i];
    }
    if (!ok)
        goto done;

    /* One block: the entries, then what hides them. */
    extra = (hidden.count * sizeof(oeg_hider) + sizeof *result - 1) / sizeof *result;
    result = (oeg_pair_outcome *)malloc((n + extra + 1) * sizeof *result);
    if (result != NULL) {
        oeg_hider *tail = (oeg_hider *)(void *)(result + n);
        if (n > 0)
            memcpy(result, rows, n * sizeof *result);
        if (hidden.count > 0)
            memcpy(tail, hidden.items, hidden.count * sizeof *tail);
        for (i = 0; i < n; i++)
            result[i].hidden_by = result[i].hidden_count > 0 ? tail + first[i] : NULL;
        if (shows_out != NULL) {
            *shows_out = shows;
            shows = NULL;
        }
    }
done:
    free(order);
    free((void *)genes);
    free(rows);
    free((void *)phen);
    free(shows);
    free(first);
    free(hidden.items);
    return result;
}

int oeg_pigment_state(const oeg_database *db, const oeg_genotype *genotype, oeg_pigment *out)
{
    oeg_pair_outcome *rows = evaluate(db, genotype, 0, NULL, out);
    free(rows);
    return rows != NULL;
}

oeg_pair_outcome *oeg_outcomes(const oeg_database *db, const oeg_genotype *genotype, int newborn)
{
    return evaluate(db, genotype, newborn, NULL, NULL);
}

void oeg_outcomes_free(oeg_pair_outcome *outcomes)
{
    free(outcomes);
}

/* ---- The colour name ---- */

typedef struct {
    const oeg_genotype *genotype;
    const oeg_pair_outcome *rows;
    const int *shows;
    oeg_pigment pigment;
    const char *term;           /* the name so far */
    const char **named;         /* the outcomes a matched rule has named */
    size_t named_count;
} namer;

/* The entry a "<locus>.<phenotype>" reference speaks of, or NULL; phenotype gets the part
   after the first dot. */
static const oeg_pair_outcome *ref_row(const namer *nm, const char *ref, const char **phenotype, int *shows)
{
    const char *dot = strchr(ref, '.');
    size_t len = dot != NULL ? (size_t)(dot - ref) : strlen(ref), i;
    *phenotype = dot != NULL ? dot + 1 : "";
    for (i = 0; i < nm->genotype->count; i++) {
        const char *locus = nm->genotype->pairs[i].locus;
        if (nm->rows[i].found && strlen(locus) == len && strncmp(locus, ref, len) == 0) {
            *shows = nm->shows[i];
            return &nm->rows[i];
        }
    }
    return NULL;
}

static int ref_showing(const namer *nm, const char *ref)
{
    const char *phenotype;
    int shows = 0;
    const oeg_pair_outcome *row = ref_row(nm, ref, &phenotype, &shows);
    return row != NULL && shows && row->phenotype != NULL && strcmp(row->phenotype->id, phenotype) == 0;
}

static int ref_present(const namer *nm, const char *ref)
{
    const char *phenotype;
    int shows = 0;
    const oeg_pair_outcome *row = ref_row(nm, ref, &phenotype, &shows);
    return row != NULL && ((row->phenotype != NULL && strcmp(row->phenotype->id, phenotype) == 0)
                           || (row->carried != NULL && strcmp(row->carried->id, phenotype) == 0));
}

static int item_holds(const namer *nm, const jval *item)
{
    const jval *v;
    size_t i;
    if ((v = jget(item, "showing")) != NULL)
        return v->type == J_STR && ref_showing(nm, v->str);
    if ((v = jget(item, "present")) != NULL)
        return v->type == J_STR && ref_present(nm, v->str);
    if ((v = jget(item, "unnamed")) != NULL) {
        if (v->type != J_STR || !ref_showing(nm, v->str))
            return 0;
        for (i = 0; i < nm->named_count; i++)
            if (strcmp(nm->named[i], v->str) == 0)
                return 0;
        return 1;
    }
    if ((v = jget(item, "pigment")) != NULL) {
        const char *is = opt_str(item, "is");
        const char *state = v->type != J_STR ? NULL
                          : strcmp(v->str, "eumelanin") == 0 ? nm->pigment.eumelanin
                          : strcmp(v->str, "pheomelanin") == 0 ? nm->pigment.pheomelanin : NULL;
        return same(state, is);
    }
    if ((v = jget(item, "name")) != NULL)
        return v->type == J_STR && same(nm->term, v->str);
    return 0;
}

static const jval *rule_list(const jval *obj, const char *key)
{
    static const jval empty = { J_ARR, 0, NULL, 0, NULL, NULL, 0 };
    const jval *v = jget(obj, key);
    return v != NULL && v->type == J_ARR ? v : &empty;
}

static int rule_holds(const namer *nm, const jval *rule)
{
    const jval *when = rule_list(rule, "when");
    size_t i;
    for (i = 0; i < when->count; i++)
        if (!item_holds(nm, &when->items[i]))
            return 0;
    return 1;
}

/* A matched rule names every outcome its "showing" and "present" items speak of. */
static void name_refs(namer *nm, const jval *rule)
{
    const jval *when = rule_list(rule, "when");
    size_t i;
    for (i = 0; i < when->count; i++) {
        const char *showing = opt_str(&when->items[i], "showing");
        const char *present = opt_str(&when->items[i], "present");
        const char *ref = showing != NULL && showing[0] != '\0' ? showing : present;
        if (ref != NULL)
            nm->named[nm->named_count++] = ref;
    }
}

typedef struct {
    char *text;
    size_t len, cap;
    int failed;
} text_buf;

static void text_add(text_buf *t, const char *s, size_t n)
{
    if (t->failed)
        return;
    if (t->len + n + 1 > t->cap) {
        size_t ncap = (t->len + n + 1) * 2;
        char *nt = (char *)realloc(t->text, ncap);
        if (nt == NULL) {
            t->failed = 1;
            return;
        }
        t->text = nt;
        t->cap = ncap;
    }
    memcpy(t->text + t->len, s, n);
    t->len += n;
    t->text[t->len] = '\0';
}

static void text_add_term(text_buf *t, const jval *terms, const char *term)
{
    const char *text = opt_str(terms, term);
    if (text == NULL)
        text = term;
    text_add(t, text, strlen(text));
}

char *oeg_colour_name(const oeg_database *db, const oeg_genotype *genotype, const char *language)
{
    const jval *names = NULL, *base, *rewrites, *additions, *overrides, *terms;
    const char **added = NULL;
    oeg_pair_outcome *rows = NULL;
    int *shows = NULL;
    oeg_genotype none = { NULL, 0 };
    text_buf text = { NULL, 0, 0, 0 }, out = { NULL, 0, 0, 0 };
    namer nm;
    size_t i, k, room = 0, added_count = 0;
    char *result = NULL;

    if (language == NULL)
        language = "en";
    if (genotype == NULL)
        genotype = &none;
    for (i = 0; i < db->names_count; i++)       /* a later file of the same language wins */
        if (same(opt_str(db->names[i], "language"), language))
            names = db->names[i];
    if (names == NULL)
        return NULL;
    base = rule_list(names, "base");
    rewrites = rule_list(names, "rewrites");
    additions = rule_list(names, "additions");
    overrides = rule_list(names, "overrides");
    terms = jget(names, "terms");

    memset(&nm, 0, sizeof nm);
    rows = evaluate(db, genotype, 0, &shows, &nm.pigment);
    if (rows == NULL)
        return NULL;
    for (i = 0; i < base->count; i++)
        room += rule_list(&base->items[i], "when")->count;
    for (i = 0; i < rewrites->count; i++)
        room += rule_list(&rewrites->items[i], "when")->count;
    nm.genotype = genotype;
    nm.rows = rows;
    nm.shows = shows;
    nm.named = (const char **)malloc((room + 1) * sizeof *nm.named);
    added = (const char **)malloc((additions->count + 1) * sizeof *added);
    if (nm.named == NULL || added == NULL)
        goto done;

    /* The first base rule that holds gives the term; every rewrite that holds replaces it. */
    for (i = 0; i < base->count; i++) {
        if (rule_holds(&nm, &base->items[i])) {
            nm.term = opt_str(&base->items[i], "to");
            name_refs(&nm, &base->items[i]);
            break;
        }
    }
    if (nm.term == NULL)
        goto done;
    for (i = 0; i < rewrites->count; i++) {
        if (rule_holds(&nm, &rewrites->items[i])) {
            const char *to = opt_str(&rewrites->items[i], "to");
            if (to != NULL)
                nm.term = to;
            name_refs(&nm, &rewrites->items[i]);
        }
    }
    /* Every addition that holds adds its term, once. */
    for (i = 0; i < additions->count; i++) {
        const char *add = opt_str(&additions->items[i], "add");
        int have = add == NULL;
        for (k = 0; !have && k < added_count; k++)
            have = strcmp(added[k], add) == 0;
        if (!have && rule_holds(&nm, &additions->items[i]))
            added[added_count++] = add;
    }
    text_add_term(&text, terms, nm.term);
    for (i = 0; i < added_count; i++) {
        text_add(&text, " ", 1);
        text_add_term(&text, terms, added[i]);
    }
    if (text.failed)
        goto done;
    /* The first override that holds wraps the name in its own text. */
    for (i = 0; i < overrides->count; i++) {
        if (rule_holds(&nm, &overrides->items[i])) {
            const char *pattern = opt_str(&overrides->items[i], "text");
            const char *at;
            if (pattern == NULL)
                pattern = "";
            while ((at = strstr(pattern, "{name}")) != NULL) {
                text_add(&out, pattern, (size_t)(at - pattern));
                text_add(&out, text.text, text.len);
                pattern = at + 6;
            }
            text_add(&out, pattern, strlen(pattern));
            if (!out.failed) {
                result = out.text;
                out.text = NULL;
            }
            goto done;
        }
    }
    result = text.text;
    text.text = NULL;
done:
    free(text.text);
    free(out.text);
    free((void *)nm.named);
    free((void *)added);
    free(shows);
    free(rows);
    return result;
}

void oeg_string_free(char *text)
{
    free(text);
}

/* ---- Seed values ---- */

#define SQRT3 1.7320508075688772

/* A number with mean 0 and spread 1, from four draws: the same in every port. */
static double normal_step(oeg_rng rng, void *st)
{
    double total = rng(st);
    total += rng(st);
    total += rng(st);
    total += rng(st);
    return (total - 2.0) * SQRT3;
}

static oeg_value no_value(void)
{
    oeg_value v;
    memset(&v, 0, sizeof v);
    return v;
}

static oeg_value number(double x)
{
    oeg_value v = no_value();
    v.type = OEG_NUMBER;
    v.number = x;
    return v;
}

static oeg_value whole(long long x)
{
    oeg_value v = no_value();
    v.type = OEG_WHOLE;
    v.whole = x;
    v.number = (double)x;
    return v;
}

static oeg_value word(const char *s)
{
    oeg_value v = no_value();
    v.type = OEG_WORD;
    v.word = s;
    return v;
}

/* Cut off at the range. */
static oeg_value clip(double x, const oeg_seed *seed)
{
    if (seed->has_range && seed->low > x)
        x = seed->low;
    if (seed->has_range && seed->high < x)
        x = seed->high;
    return number(x);
}

static int is_kind(const oeg_seed *seed, const char *kind)
{
    return strcmp(seed->kind, kind) == 0;
}

oeg_value oeg_start_seed_value(const oeg_seed *seed, oeg_rng rng, void *st)
{
    double lo = seed->low, hi = seed->high;
    if (rng == NULL) {
        rng = oeg_default_rng;
        st = &fallback_state;
    }
    if (is_kind(seed, "category")) {
        size_t k;
        if (seed->value_count == 0)
            return no_value();
        k = (size_t)(rng(st) * (double)seed->value_count);
        return word(seed->values[k < seed->value_count - 1 ? k : seed->value_count - 1]);
    }
    if (is_kind(seed, "side"))
        return word(rng(st) < 0.5 ? "left" : "right");
    if (is_kind(seed, "pattern"))
        return whole((long long)(rng(st) * 2147483648.0));
    if (seed->start_shape != NULL && strcmp(seed->start_shape, "normal") == 0) {
        double x = seed->start_sd * normal_step(rng, st);
        oeg_value v;
        x = seed->start_mean + x;
        v = clip(x, seed);
        return is_kind(seed, "integer") ? whole((long long)floor(v.number + 0.5)) : v;
    }
    if (is_kind(seed, "integer")) {
        long long span = (long long)(hi - lo), k = (long long)(rng(st) * (hi - lo + 1));
        return whole((long long)lo + (k < span ? k : span));
    }
    {
        double x = rng(st) * (hi - lo);
        return number(lo + x);
    }
}

oeg_value oeg_inherit_seed_value(const oeg_seed *seed, const oeg_value *value, oeg_rng rng, void *st)
{
    if (rng == NULL) {
        rng = oeg_default_rng;
        st = &fallback_state;
    }
    if (value == NULL || value->type == OEG_NONE)
        return oeg_start_seed_value(seed, rng, st);
    if (is_kind(seed, "scalar") || is_kind(seed, "integer")) {
        double x;
        oeg_value v;
        if (seed->drift_sd == 0)
            return *value;
        x = seed->drift_sd * (seed->high - seed->low);
        x = x * normal_step(rng, st);
        x = value->number + x;
        v = clip(x, seed);
        return is_kind(seed, "integer") ? whole((long long)floor(v.number + 0.5)) : v;
    }
    if (rng(st) < seed->redraw_chance)
        return oeg_start_seed_value(seed, rng, st);
    return *value;
}

void oeg_inherit_seed_values(const oeg_gene *gene, const char *allele, const oeg_value *parent_values,
                             oeg_rng rng, void *st, oeg_value *out)
{
    size_t i;
    for (i = 0; i < gene->seed_count; i++) {
        const oeg_seed *s = &gene->seed_values[i];
        out[i] = in_list(s->on, s->on_count, allele)
               ? oeg_inherit_seed_value(s, parent_values != NULL ? &parent_values[i] : NULL, rng, st)
               : no_value();
    }
}

static int greater(const oeg_value *x, const oeg_value *y)
{
    if (x->type == OEG_WORD || y->type == OEG_WORD)
        return x->type == OEG_WORD && y->type == OEG_WORD && strcmp(x->word, y->word) > 0;
    return x->number > y->number;
}

oeg_value oeg_combine_seed_value(const oeg_seed *seed, const oeg_value *a, const oeg_value *b)
{
    int has_a = a != NULL && a->type != OEG_NONE, has_b = b != NULL && b->type != OEG_NONE;
    const char *how = seed->combine != NULL ? seed->combine : "first";
    int numbers;
    if (!has_a && !has_b)
        return no_value();
    if (!has_a || !has_b)
        return has_a ? *a : *b;
    numbers = a->type != OEG_WORD && b->type != OEG_WORD;
    if (strcmp(how, "sum") == 0 && numbers) {
        if (a->type == OEG_WHOLE && b->type == OEG_WHOLE)
            return whole(a->whole + b->whole);
        return number(a->number + b->number);
    }
    if (strcmp(how, "mean") == 0 && numbers)
        return number((a->number + b->number) / 2.0);
    if (strcmp(how, "max") == 0)
        return greater(b, a) ? *b : *a;
    if (strcmp(how, "min") == 0)
        return greater(a, b) ? *b : *a;
    return *a;
}

void oeg_combine_seed_values(const oeg_gene *gene, const oeg_value *dam_copy, const oeg_value *sire_copy,
                             oeg_value *out)
{
    size_t i;
    for (i = 0; i < gene->seed_count; i++)
        out[i] = oeg_combine_seed_value(&gene->seed_values[i], dam_copy != NULL ? &dam_copy[i] : NULL,
                                        sire_copy != NULL ? &sire_copy[i] : NULL);
}

void oeg_seed_values(const oeg_horse *horse, oeg_value *out)
{
    size_t i;
    for (i = 0; i < horse->seed_count; i++)
        out[i] = oeg_combine_seed_value(horse->seeds[i].seed, &horse->seeds[i].copy[0], &horse->seeds[i].copy[1]);
}

typedef struct {
    oeg_horse_seed *items;
    size_t count, cap;
} seed_list;

/* Keeps one seed value of a horse, unless neither copy carries a value. */
static int seed_add(seed_list *s, const char *locus, const oeg_seed *seed, oeg_value dam, oeg_value sire)
{
    if (dam.type == OEG_NONE && sire.type == OEG_NONE)
        return 1;
    if (s->count == s->cap) {
        size_t ncap = s->cap ? s->cap * 2 : 16;
        oeg_horse_seed *ni = (oeg_horse_seed *)realloc(s->items, ncap * sizeof *ni);
        if (ni == NULL)
            return 0;
        s->items = ni;
        s->cap = ncap;
    }
    s->items[s->count].locus = locus;
    s->items[s->count].seed = seed;
    s->items[s->count].copy[0] = dam;
    s->items[s->count].copy[1] = sire;
    s->count++;
    return 1;
}

/* A start value for every seed value a horse's copies carry: loci in id order, seed
   values in id order, the dam's copy before the sire's. */
static int start_seed_values(const oeg_database *db, const oeg_genotype *genotype, oeg_rng rng, void *st,
                             seed_list *out)
{
    size_t i, k;
    for (i = 0; i < db->gene_count; i++) {
        const oeg_gene *g = db->genes[i];
        const oeg_pair *p = g->seed_count > 0 ? genotype_pair(genotype, g->id) : NULL;
        for (k = 0; p != NULL && k < g->seed_count; k++) {
            const oeg_seed *s = &g->seed_values[k];
            oeg_value dam = in_list(s->on, s->on_count, p->a) ? oeg_start_seed_value(s, rng, st) : no_value();
            oeg_value sire = in_list(s->on, s->on_count, p->b) ? oeg_start_seed_value(s, rng, st) : no_value();
            if (!seed_add(out, g->id, s, dam, sire))
                return 0;
        }
    }
    return 1;
}

/* ---- Drawing horses ---- */

/* Which rows of a table a horse of one sex can draw at a locus. */
typedef struct {
    const oeg_gene *gene;
    int male;
} row_filter;

static int row_usable(const row_filter *f, const oeg_pair *p)
{
    const oeg_allele *a, *placeholder;
    if (f == NULL)
        return 1;
    /* no invalid or deprecated allele is drawn */
    a = oeg_gene_allele(f->gene, p->a);
    if (a != NULL && (same(a->quality, "invalid") || a->deprecated))
        return 0;
    a = oeg_gene_allele(f->gene, p->b);
    if (a != NULL && (same(a->quality, "invalid") || a->deprecated))
        return 0;
    /* on a sex-linked locus a stallion has the rows with the missing copy, a mare the others */
    placeholder = oeg_gene_placeholder(f->gene);
    if (f->gene->format >= 3 && oeg_gene_sex_linked(f->gene))
        return (p->a == NULL || p->b == NULL) == (f->male != 0);
    if (f->gene->format < 3 && placeholder != NULL)
        return (same(p->a, placeholder->id) || same(p->b, placeholder->id)) == (f->male != 0);
    return 1;
}

/* The sampling rule of apis/README.md, over the rows a filter keeps (NULL keeps all). */
static const oeg_pair *sample_rows(const oeg_table *t, const row_filter *f, oeg_rng rng, void *st)
{
    double total = 0.0, target, running = 0.0;
    const oeg_pair *last = NULL;
    size_t i;
    for (i = 0; i < t->genotype_count; i++)
        if (row_usable(f, &t->genotypes[i].alleles))
            total += t->genotypes[i].percent;
    if (total <= 0)
        return NULL;
    target = rng(st) * total;
    for (i = 0; i < t->genotype_count; i++) {
        const oeg_pair *p = &t->genotypes[i].alleles;
        if (row_usable(f, p)) {
            running += t->genotypes[i].percent;
            last = p;
            if (target < running)
                return p;
        }
    }
    return last;
}

const oeg_pair *oeg_sample(const oeg_table *table, oeg_rng rng, void *st)
{
    if (rng == NULL) {
        rng = oeg_default_rng;
        st = &fallback_state;
    }
    return sample_rows(table, NULL, rng, st);
}

static oeg_pair draw(const oeg_gene *g, int male, const oeg_table *table, oeg_rng rng, void *st)
{
    row_filter f;
    const oeg_pair *p;
    f.gene = g;
    f.male = male;
    p = table != NULL ? sample_rows(table, &f, rng, st) : NULL;
    return p != NULL ? *p : wild_pair(g, male);
}

static void horse_seeds(oeg_horse *horse, seed_list *seeds)
{
    horse->seeds = seeds->items;
    horse->seed_count = seeds->count;
}

int oeg_horse_make(const oeg_database *db, const oeg_genotype *genotype, oeg_sex sex,
                   oeg_rng rng, void *st, oeg_horse *horse)
{
    seed_list seeds = { NULL, 0, 0 };
    memset(horse, 0, sizeof *horse);
    if (rng == NULL) {
        rng = oeg_default_rng;
        st = &fallback_state;
    }
    if (!oeg_complete(db, genotype, sex, &horse->genotype))
        return 0;
    if (!start_seed_values(db, &horse->genotype, rng, st, &seeds)) {
        free(seeds.items);
        oeg_genotype_free(&horse->genotype);
        return 0;
    }
    horse->sex = oeg_sex_locus(db) != NULL ? oeg_sex_of(db, &horse->genotype)
               : sex == OEG_STALLION ? OEG_STALLION : OEG_MARE;
    horse_seeds(horse, &seeds);
    return 1;
}

int oeg_random_horse(const oeg_database *db, const char *breed, oeg_sex sex, const char *strain,
                     oeg_rng rng, void *st, oeg_horse *horse)
{
    const oeg_breed *b = breed != NULL ? oeg_breed_find(db, breed) : NULL;
    const oeg_gene *sex_gene = oeg_sex_locus(db);
    seed_list seeds = { NULL, 0, 0 };
    oeg_locus_pair *pairs;
    size_t i;
    memset(horse, 0, sizeof *horse);
    if (rng == NULL) {
        rng = oeg_default_rng;
        st = &fallback_state;
    }
    if (b != NULL && b->strain_count > 0 && strain == NULL) {
        /* drawn by share, as oeg_sample draws a pair */
        double total = 0.0, target, running = 0.0;
        for (i = 0; i < b->strain_count; i++)
            total += b->strains[i].share;
        if (total > 0) {
            target = rng(st) * total;
            strain = b->strains[b->strain_count - 1].name;
            for (i = 0; i < b->strain_count; i++) {
                running += b->strains[i].share;
                if (target < running) {
                    strain = b->strains[i].name;
                    break;
                }
            }
        }
    } else if (b != NULL && strain != NULL) {
        const oeg_strain *s = oeg_breed_strain(b, strain);
        if (s != NULL)
            strain = s->name;
    }
    pairs = (oeg_locus_pair *)malloc((db->gene_count + 1) * sizeof *pairs);
    if (pairs == NULL)
        return 0;
    /* The sex locus first: drawn like any other when no sex is stated. */
    if (sex_gene != NULL) {
        oeg_pair p;
        if (sex == OEG_ANY_SEX) {
            p = draw(sex_gene, 0, oeg_genotype_table(db, sex_gene->id, breed, strain), rng, st);
            sex = pair_is_male(sex_gene, p) ? OEG_STALLION : OEG_MARE;
        } else {
            p = sex == OEG_STALLION ? stallion_pair(sex_gene) : wild_pair(sex_gene, 0);
            p.b = sex == OEG_STALLION ? p.b : p.a;
        }
        for (i = 0; i < db->gene_count; i++)
            if (db->genes[i] == sex_gene)
                pairs[i].pair = p;
    } else if (sex == OEG_ANY_SEX) {
        sex = OEG_MARE;
    }
    for (i = 0; i < db->gene_count; i++) {
        const oeg_gene *g = db->genes[i];
        pairs[i].locus = g->id;
        if (g != sex_gene)
            pairs[i].pair = draw(g, sex == OEG_STALLION, oeg_genotype_table(db, g->id, breed, strain), rng, st);
    }
    horse->sex = sex;
    horse->breed = b != NULL ? b->id : breed;
    horse->strain = strain;
    horse->genotype.pairs = pairs;
    horse->genotype.count = db->gene_count;
    if (!start_seed_values(db, &horse->genotype, rng, st, &seeds)) {
        free(seeds.items);
        oeg_horse_free(horse);
        return 0;
    }
    horse_seeds(horse, &seeds);
    return 1;
}

void oeg_horse_free(oeg_horse *horse)
{
    if (horse != NULL) {
        free((void *)horse->genotype.pairs);
        free((void *)horse->seeds);
        horse->genotype.pairs = NULL;
        horse->genotype.count = 0;
        horse->seeds = NULL;
        horse->seed_count = 0;
    }
}

static const char *copy_of(oeg_pair p, int side)
{
    return side ? p.b : p.a;
}

static const oeg_horse_seed *horse_seed(const oeg_horse *horse, const char *locus, const oeg_seed *seed)
{
    size_t i;
    for (i = 0; i < horse->seed_count; i++)
        if (strcmp(horse->seeds[i].locus, locus) == 0 && strcmp(horse->seeds[i].seed->id, seed->id) == 0)
            return &horse->seeds[i];
    return NULL;
}

int oeg_cross_horses(const oeg_database *db, const oeg_horse *dam, const oeg_horse *sire,
                     oeg_rng rng, void *st, int phased, int survival, oeg_foal *foal)
{
    size_t m = db->gene_count, i, k, c, size;
    const oeg_gene *sex_gene = oeg_sex_locus(db);
    oeg_locus_pair *pairs = (oeg_locus_pair *)malloc((m + 1) * sizeof *pairs);
    int *passed = (int *)calloc(2 * m + 2, sizeof *passed);         /* which copy each parent passed */
    int *sides = (int *)calloc(2 * m + 2, sizeof *sides);
    unsigned char *done = (unsigned char *)calloc(m + 1, 1);
    unsigned char *member = (unsigned char *)calloc(m + 1, 1);
    size_t *group = (size_t *)malloc((m + 1) * sizeof *group);
    const char **nonviable = (const char **)malloc((m + 1) * sizeof *nonviable);
    seed_list seeds = { NULL, 0, 0 };
    int male = 0, ok = 0;

    memset(foal, 0, sizeof *foal);
    if (rng == NULL) {
        rng = oeg_default_rng;
        st = &fallback_state;
    }
    if (pairs == NULL || passed == NULL || sides == NULL || done == NULL || member == NULL
        || group == NULL || nonviable == NULL)
        goto done;
    for (i = 0; i < m; i++)
        pairs[i].locus = db->genes[i]->id;

    /* The sex locus: a copy from each parent; an X and a Y is a colt. */
    if (sex_gene != NULL) {
        const oeg_pair *given;
        oeg_pair d, s;
        int a, b;
        given = genotype_pair(&dam->genotype, sex_gene->id);
        d = given != NULL ? *given : wild_pair(sex_gene, 0);
        given = genotype_pair(&sire->genotype, sex_gene->id);
        s = given != NULL ? *given : stallion_pair(sex_gene);
        a = rng(st) < 0.5 ? 0 : 1;
        b = rng(st) < 0.5 ? 0 : 1;
        for (i = 0; i < m; i++) {
            if (db->genes[i] == sex_gene) {
                pairs[i].pair = pair_of(copy_of(d, a), copy_of(s, b));
                passed[2 * i] = a;
                passed[2 * i + 1] = b;
                done[i] = 1;
                male = pair_is_male(sex_gene, pairs[i].pair);
            }
        }
    }

    for (i = 0; i < m; i++) {
        if (done[i])
            continue;
        /* Everything linked to this locus, directly or through another, in id order. */
        memset(member, 0, m + 1);
        member[i] = 1;
        if (phased) {
            int grow = 1;
            while (grow) {
                grow = 0;
                for (k = 0; k < m; k++) {
                    const oeg_gene *other = db->genes[k];
                    size_t x, y;
                    int linked = 0;
                    if (member[k] || done[k])
                        continue;
                    for (x = 0; x < other->linkage_count && !linked; x++)
                        for (y = 0; y < m && !linked; y++)
                            linked = member[y] && strcmp(other->linkage[x].with, db->genes[y]->id) == 0;
                    if (linked) {
                        member[k] = 1;
                        grow = 1;
                    }
                }
            }
        }
        size = 0;
        for (k = 0; k < m; k++)
            if (member[k])
                group[size++] = k;
        /* First the dam's numbers, one per member, then the sire's. The first picks the
           copy; each later member stays on the side of the one before it unless the two
           are split. */
        for (c = 0; c < 2; c++) {
            int side = 0;
            for (k = 0; k < size; k++) {
                double u = rng(st);
                if (k == 0)
                    side = u < 0.5 ? 0 : 1;
                else if (u * 100.0 < oeg_separation(db->genes[group[k]], db->genes[group[k - 1]]->id))
                    side = 1 - side;
                sides[c * m + k] = side;
            }
        }
        for (k = 0; k < size; k++) {
            size_t at = group[k];
            const oeg_gene *g = db->genes[at];
            const oeg_pair *given;
            oeg_pair d, s;
            int a = sides[k], b = sides[m + k];
            given = genotype_pair(&dam->genotype, g->id);
            d = given != NULL ? *given : wild_pair(g, 0);
            given = genotype_pair(&sire->genotype, g->id);
            s = given != NULL ? *given : wild_pair(g, 1);
            d = oeg_gene_pair(g, d.a, d.b);
            s = oeg_gene_pair(g, s.a, s.b);
            if (g->format >= 3 && oeg_gene_sex_linked(g)) {
                /* The sire has one copy: it goes to his daughters (x-linked) or his sons (y-linked). */
                int x_linked = strcmp(g->inheritance, "x_linked") == 0;
                int gives = x_linked ? !male : male;
                b = s.a != NULL ? 0 : 1;
                pairs[at].pair = pair_of(x_linked ? copy_of(d, a) : NULL, gives ? copy_of(s, b) : NULL);
            } else {
                pairs[at].pair = pair_of(copy_of(d, a), copy_of(s, b));
            }
            passed[2 * at] = a;
            passed[2 * at + 1] = b;
            done[at] = 1;
        }
    }

    for (i = 0; i < m; i++) {
        oeg_pair_outcome o;
        if (oeg_outcome(db->genes[i], pairs[i].pair.a, pairs[i].pair.b, NULL, &o) && !o.viable)
            nonviable[foal->nonviable_count++] = db->genes[i]->id;
    }
    if (survival) {
        for (i = 0; i < m && foal->lost_at == NULL; i++) {
            const oeg_gene *g = db->genes[i];
            for (k = 0; k < g->genotype_count; k++) {
                if (oeg_same_pair(g->genotypes[k].alleles, pairs[i].pair)) {
                    if (g->genotypes[k].has_survival && rng(st) >= g->genotypes[k].survival)
                        foal->lost_at = g->id;
                    break;
                }
            }
        }
    }
    /* The seed values: each copy takes the value of the parent's copy that was passed. */
    for (i = 0; i < m; i++) {
        const oeg_gene *g = db->genes[i];
        for (k = 0; k < g->seed_count; k++) {
            const oeg_seed *s = &g->seed_values[k];
            oeg_value values[2];
            for (c = 0; c < 2; c++) {
                const char *allele = copy_of(pairs[i].pair, (int)c);
                const oeg_horse_seed *theirs;
                values[c] = no_value();
                if (!in_list(s->on, s->on_count, allele))
                    continue;
                theirs = horse_seed(c == 0 ? dam : sire, g->id, s);
                values[c] = oeg_inherit_seed_value(s, theirs != NULL ? &theirs->copy[passed[2 * i + c]] : NULL, rng, st);
            }
            if (!seed_add(&seeds, g->id, s, values[0], values[1]))
                goto done;
        }
    }
    foal->horse.sex = male ? OEG_STALLION : OEG_MARE;
    foal->horse.genotype.pairs = pairs;
    foal->horse.genotype.count = m;
    horse_seeds(&foal->horse, &seeds);
    foal->nonviable = (const char *const *)nonviable;
    pairs = NULL;
    nonviable = NULL;
    seeds.items = NULL;
    ok = 1;
done:
    if (!ok)
        memset(foal, 0, sizeof *foal);
    free(pairs);
    free(passed);
    free(sides);
    free(done);
    free(member);
    free(group);
    free((void *)nonviable);
    free(seeds.items);
    return ok;
}

void oeg_foal_free(oeg_foal *foal)
{
    if (foal != NULL) {
        oeg_horse_free(&foal->horse);
        free((void *)foal->nonviable);
        foal->nonviable = NULL;
        foal->nonviable_count = 0;
        foal->lost_at = NULL;
    }
}

double oeg_default_rng(void *state)
{
    uint64_t *s = (uint64_t *)state;
    uint64_t z = (*s += 0x9E3779B97F4A7C15u);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9u;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBu;
    z ^= z >> 31;
    return (double)(z >> 11) / 9007199254740992.0;
}

/* ---- JSON ---- */

typedef struct {
    arena a;
    jval root;
} json_doc;

oeg_json *oeg_json_read(const char *path, char *err, size_t errlen)
{
    json_doc *doc = (json_doc *)calloc(1, sizeof *doc);
    size_t len = 0;
    char *text = doc != NULL ? read_file(path, &len) : NULL;
    jparser j;
    const char *problem = NULL;
    if (err != NULL && errlen > 0)
        err[0] = '\0';
    if (doc == NULL) {
        problem = "out of memory";
    } else if (text == NULL) {
        problem = "cannot read the file";
    } else {
        j.p = text;
        j.a = &doc->a;
        j.error = NULL;
        j.depth = 0;
        if (parse_value(&j, &doc->root)) {
            skip_ws(&j);
            if (*j.p != '\0' || (size_t)(j.p - text) != len)
                fail(&j, "text after the value");
        }
        problem = j.error;
    }
    free(text);
    if (problem != NULL) {
        if (err != NULL && errlen > 0)
            snprintf(err, errlen, "%s: %s", path, problem);
        if (doc != NULL) {
            arena_free(&doc->a);
            free(doc);
        }
        return NULL;
    }
    return &doc->root;
}

void oeg_json_free(oeg_json *document)
{
    if (document != NULL) {
        json_doc *doc = (json_doc *)(void *)((char *)document - offsetof(json_doc, root));
        arena_free(&doc->a);
        free(doc);
    }
}

oeg_json_type oeg_json_kind(const oeg_json *value)
{
    return value != NULL ? value->type : OEG_JSON_NULL;
}

size_t oeg_json_count(const oeg_json *value)
{
    return value != NULL && (value->type == J_ARR || value->type == J_OBJ) ? value->count : 0;
}

const oeg_json *oeg_json_at(const oeg_json *value, size_t index)
{
    return index < oeg_json_count(value) ? &value->items[index] : NULL;
}

const char *oeg_json_key(const oeg_json *object, size_t index)
{
    return object != NULL && object->type == J_OBJ && index < object->count ? object->keys[index] : NULL;
}

const oeg_json *oeg_json_get(const oeg_json *object, const char *key)
{
    return key != NULL ? jget(object, key) : NULL;
}

const char *oeg_json_string(const oeg_json *value)
{
    return value != NULL && value->type == J_STR ? value->str : NULL;
}

double oeg_json_number(const oeg_json *value)
{
    return value != NULL && value->type == J_NUM ? value->num : 0;
}

int oeg_json_is_whole(const oeg_json *value)
{
    return value != NULL && value->type == J_NUM && value->is_int;
}

int oeg_json_true(const oeg_json *value)
{
    return value != NULL && value->type == J_TRUE;
}
