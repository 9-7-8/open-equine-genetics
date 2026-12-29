/* Prints the conformance report described in apis/README.md. Every port prints the same.

       conformance ../..
*/

#if defined(_WIN32) && !defined(_CRT_SECURE_NO_WARNINGS)
#define _CRT_SECURE_NO_WARNINGS
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "open_equine_genetics.h"

static const char *al(const char *allele)
{
    return allele != NULL ? allele : "-";
}

static void print_pair(oeg_pair p)
{
    printf("%s/%s", al(p.a), al(p.b));
}

static const char *phen(const oeg_pair_outcome *o)
{
    return o != NULL && o->phenotype != NULL ? o->phenotype->id : "-";
}

/* The items joined by sep, or "-" if there are none. */
static void print_list(const char *const *items, size_t count, const char *sep)
{
    size_t i;
    for (i = 0; i < count; i++)
        printf("%s%s", i ? sep : "", items[i]);
    if (count == 0)
        printf("-");
}

static void print_value(const oeg_value *v)
{
    if (v->type == OEG_NUMBER)
        printf("%.6f", v->number);
    else if (v->type == OEG_WHOLE)
        printf("%lld", v->whole);
    else if (v->type == OEG_WORD)
        printf("%s", v->word);
    else
        printf("-");
}

static double half(void *state)
{
    (void)state;
    return 0.5;
}

/* The random source of the report: the same numbers in every port. */
static double lcg(void *state)
{
    uint64_t *s = (uint64_t *)state;
    *s = (*s * 1103515245u + 12345u) % 2147483648u;
    return (double)*s / 2147483648.0;
}

/* ---- core ---- */

static int missing_copy(const oeg_gene *g, const oeg_pair *p)
{
    const oeg_allele *ph;
    if (g->format >= 3)
        return p->a == NULL || p->b == NULL;
    ph = oeg_gene_placeholder(g);
    return ph != NULL && ((p->a != NULL && strcmp(p->a, ph->id) == 0) || (p->b != NULL && strcmp(p->b, ph->id) == 0));
}

static int differ(const char *a, const char *b)
{
    if (a == NULL || b == NULL)
        return a != b;
    return strcmp(a, b) != 0;
}

/* The cross: the dam is the first mare's pair, the sire the last stallion's, heterozygous
   where possible. */
static void print_cross(const oeg_gene *g)
{
    const oeg_pair *dam = NULL, *dam_any = NULL, *sire = NULL, *sire_any = NULL;
    int linked = oeg_gene_sex_linked(g);
    oeg_offspring kids[4];
    size_t i, n;
    for (i = 0; i < g->genotype_count; i++) {
        const oeg_pair *p = &g->genotypes[i].alleles;
        int het = differ(p->a, p->b);
        int missing = missing_copy(g, p);
        if (!linked || !missing) {
            if (dam_any == NULL) dam_any = p;
            if (het && dam == NULL) dam = p;
        }
        if (!linked || missing) {
            sire_any = p;
            if (het) sire = p;
        }
    }
    if (dam == NULL) dam = dam_any;
    if (sire == NULL) sire = sire_any;
    if (dam == NULL || sire == NULL)
        return;
    printf("  cross ");
    print_pair(*dam);
    printf(" x ");
    print_pair(*sire);
    printf("\n");
    n = oeg_cross(g, *dam, *sire, kids, 4);
    for (i = 0; i < n; i++) {
        printf("    ");
        print_pair(kids[i].alleles);
        printf(" %.6f %s\n", kids[i].probability, kids[i].found ? phen(&kids[i].outcome) : "-");
    }
}

static void print_gene(const oeg_gene *g)
{
    size_t i, k;
    printf("gene %s %s %s alleles=%lu\n", g->id, g->inheritance, g->evidence, (unsigned long)g->allele_count);
    for (i = 0; i < g->genotype_count + g->nonviable_count; i++) {
        const oeg_genotype_row *row = i < g->genotype_count ? &g->genotypes[i]
                                                            : &g->nonviable_genotypes[i - g->genotype_count];
        oeg_pair_outcome o;
        oeg_outcome(g, row->alleles.b, row->alleles.a, NULL, &o);
        printf("  outcome ");
        print_pair(o.alleles);
        printf(" -> %s [", phen(&o));
        for (k = 0; k < o.condition_count; k++)
            printf("%s%s", k ? "," : "", o.conditions[k]->id);
        printf("] viable=%s\n", o.viable ? "true" : "false");
    }
    for (i = 0; i < g->interaction_count; i++) {
        const oeg_interaction_row *e = &g->interactions[i];
        oeg_genotype context;
        oeg_pair_outcome o;
        context.pairs = e->with;
        context.count = e->with_count;
        oeg_outcome(g, e->alleles.a, e->alleles.b, &context, &o);
        printf("  with ");
        for (k = 0; k < e->with_count; k++) {
            printf("%s%s=", k ? "," : "", e->with[k].locus);
            print_pair(e->with[k].pair);
        }
        printf(" : ");
        print_pair(o.alleles);
        printf(" -> %s\n", phen(&o));
    }
    print_cross(g);
}

static int print_breed_horse(const oeg_database *db, const oeg_breed *b, oeg_sex sex)
{
    oeg_horse horse;
    oeg_pair_outcome *outcomes;
    size_t i;
    if (!oeg_random_horse(db, b->id, sex, NULL, half, NULL, &horse))
        return 0;
    outcomes = oeg_outcomes(db, &horse.genotype, 0);
    if (outcomes == NULL) {
        oeg_horse_free(&horse);
        return 0;
    }
    printf("  horse %s strain=%s\n", oeg_sex_name(horse.sex), horse.strain ? horse.strain : "-");
    for (i = 0; i < horse.genotype.count; i++) {
        const oeg_locus_pair *lp = &horse.genotype.pairs[i];
        printf("    %s ", lp->locus);
        print_pair(lp->pair);
        printf(" %s\n", outcomes[i].found ? phen(&outcomes[i]) : "-");
    }
    oeg_outcomes_free(outcomes);
    oeg_horse_free(&horse);
    return 1;
}

static int core(const oeg_database *db)
{
    size_t i;
    int ok = 1;
    printf("== core\n");
    for (i = 0; i < db->all_gene_count; i++)
        print_gene(&db->all_genes[i]);
    for (i = 0; i < db->breed_count && ok; i++) {
        const oeg_breed *b = &db->breeds[i];
        printf("breed %s strains=%lu format=%d reviewed=%s country_code=", b->id, (unsigned long)b->strain_count,
               b->format, b->reviewed ? "true" : "false");
        print_list(b->country_codes, b->country_code_count, "|");
        printf("\n");
        ok = print_breed_horse(db, b, OEG_MARE);
        if (ok && i < 3)
            ok = print_breed_horse(db, b, OEG_STALLION);
    }
    return ok;
}

/* ---- fields ---- */

static void fields(const oeg_database *db)
{
    size_t i, k;
    printf("== fields\n");
    for (i = 0; i < db->all_gene_count; i++) {
        const oeg_gene *g = &db->all_genes[i];
        printf("locus %s format=%d retired=%s dosage=%s aliases=", g->id, g->format,
               g->retired ? "true" : "false", g->dosage != NULL && g->dosage[0] != '\0' ? g->dosage : "-");
        print_list(g->aliases, g->alias_count, "|");
        if (g->position != NULL)
            printf(" position=%s:%s:%lld-%lld", g->position->assembly, g->position->chromosome,
                   g->position->start, g->position->end);
        else
            printf(" position=-");
        printf(" replaces=");
        print_list(g->replaces, g->replaces_count, ",");
        printf(" linkage=");
        for (k = 0; k < g->linkage_count; k++)
            printf("%s%s:%.4f:%s", k ? "," : "", g->linkage[k].with, g->linkage[k].percent, g->linkage[k].evidence);
        if (g->linkage_count == 0)
            printf("-");
        printf(" seeds=");
        for (k = 0; k < g->seed_count; k++)
            printf("%s%s:%s", k ? "," : "", g->seed_values[k].id, g->seed_values[k].kind);
        if (g->seed_count == 0)
            printf("-");
        printf(" effects=%lu\n", (unsigned long)g->effect_count);
        for (k = 0; k < g->allele_count; k++) {
            const oeg_allele *a = &g->alleles[k];
            if (a->alias_count == 0 && a->composed_of_count == 0 && !a->deprecated)
                continue;
            printf("  allele %s aliases=", a->id);
            print_list(a->aliases, a->alias_count, "|");
            printf(" composed_of=");
            print_list(a->composed_of, a->composed_of_count, "+");
            printf(" deprecated=%s\n", a->deprecated ? "true" : "false");
        }
    }
}

/* ---- frequencies ---- */

static void frequencies(const oeg_database *db)
{
    size_t i, k, x;
    printf("== frequencies\n");
    for (i = 0; i < db->all_gene_count; i++) {
        const oeg_gene *g = &db->all_genes[i];
        for (k = 0; k < g->frequency_count; k++) {
            const oeg_table *t = &g->frequencies[k];
            const oeg_table *named = oeg_frequency_table(g, t->population);
            printf("table %s | %s | stored=%s derived=%s\n", g->id, t->population, t->stored,
                   t->derived != NULL && t->derived[0] != '\0' ? t->derived : "-");
            for (x = 0; named != NULL && x < named->allele_count; x++)
                printf("  allele %s %.6f\n", named->alleles[x].allele, named->alleles[x].frequency);
            for (x = 0; named != NULL && x < named->genotype_count; x++) {
                printf("  genotype ");
                print_pair(named->genotypes[x].alleles);
                printf(" %.6f\n", named->genotypes[x].percent);
            }
        }
    }
}

/* ---- the tests of apis/test-horses.json ---- */

/* A test's "genotype": locus -> [copy, copy]. The strings stay the test file's.
   Returns 0 if out of memory. Free pairs with free. */
static int test_genotype(const oeg_json *test, oeg_genotype *out)
{
    const oeg_json *g = oeg_json_get(test, "genotype");
    size_t n = oeg_json_count(g), i;
    oeg_locus_pair *pairs = (oeg_locus_pair *)malloc((n + 1) * sizeof *pairs);
    out->pairs = pairs;
    out->count = 0;
    if (pairs == NULL)
        return 0;
    if (oeg_json_kind(g) != OEG_JSON_OBJECT)
        return 1;
    for (i = 0; i < n; i++) {
        const oeg_json *p = oeg_json_at(g, i);
        pairs[i].locus = oeg_json_key(g, i);
        pairs[i].pair.a = oeg_json_string(oeg_json_at(p, 0));
        pairs[i].pair.b = oeg_json_string(oeg_json_at(p, 1));
    }
    out->count = n;
    return 1;
}

static void print_hidden(const oeg_pair_outcome *o)
{
    size_t i;
    for (i = 0; i < o->hidden_count; i++)
        printf("%s%s.%s", i ? "," : "", o->hidden_by[i].locus, o->hidden_by[i].phenotype->id);
    if (o->hidden_count == 0)
        printf("-");
}

static void seed_lines(const oeg_horse *horse)
{
    size_t i;
    for (i = 0; i < horse->seed_count; i++) {
        const oeg_horse_seed *s = &horse->seeds[i];
        oeg_value combined = oeg_combine_seed_value(s->seed, &s->copy[0], &s->copy[1]);
        printf("  seed %s %s ", s->locus, s->seed->id);
        print_value(&s->copy[0]);
        printf(" ");
        print_value(&s->copy[1]);
        printf(" combined=");
        print_value(&combined);
        printf("\n");
    }
}

static int test_find(const oeg_database *db, const oeg_json *t)
{
    const oeg_json *list = oeg_json_get(t, "find");
    size_t i, k;
    printf("== find\n");
    for (i = 0; i < oeg_json_count(list); i++) {
        const char *name = oeg_json_string(oeg_json_at(list, i));
        size_t n = oeg_find(db, name, NULL, 0);
        oeg_match *found = (oeg_match *)malloc((n + 1) * sizeof *found);
        if (found == NULL)
            return 0;
        oeg_find(db, name, found, n);
        printf("find %s -> ", name != NULL ? name : "");
        for (k = 0; k < n; k++) {
            if (found[k].is_allele)
                printf("%s%s/%s:allele", k ? "," : "", found[k].locus, found[k].allele);
            else
                printf("%s%s:locus", k ? "," : "", found[k].locus);
        }
        if (n == 0)
            printf("-");
        printf("\n");
        free(found);
    }
    return 1;
}

static int test_horse(const oeg_database *db, const oeg_json *h)
{
    oeg_genotype stated = { NULL, 0 }, genotype = { NULL, 0 };
    oeg_pair_outcome *grown = NULL, *newborn = NULL;
    oeg_pigment pigment;
    const char *id = oeg_json_string(oeg_json_get(h, "id"));
    char *name;
    size_t i;
    int ok = 0;
    if (!test_genotype(h, &stated) || !oeg_complete(db, &stated, OEG_ANY_SEX, &genotype)
        || !oeg_pigment_state(db, &genotype, &pigment))
        goto done;
    grown = oeg_outcomes(db, &genotype, 0);
    newborn = oeg_outcomes(db, &genotype, 1);
    if (grown == NULL || newborn == NULL)
        goto done;
    printf("horse %s sex=%s\n", id != NULL ? id : "", oeg_sex_name(oeg_sex_of(db, &genotype)));
    printf("  pigment eumelanin=%s pheomelanin=%s\n", pigment.eumelanin, pigment.pheomelanin);
    for (i = 0; i < genotype.count; i++) {
        const oeg_pair_outcome *o = &grown[i];
        if (!o->found || o->state == OEG_ABSENT)
            continue;
        printf("  %s ", genotype.pairs[i].locus);
        print_pair(genotype.pairs[i].pair);
        printf(" %s %s carried=%s hidden_by=", phen(o), oeg_state_name(o->state), o->carried != NULL ? o->carried->id : "-");
        print_hidden(o);
        printf("\n");
    }
    for (i = 0; i < genotype.count; i++) {
        const oeg_pair_outcome *o = &newborn[i];
        if (!o->found || o->state == grown[i].state)
            continue;
        printf("  newborn %s %s hidden_by=", genotype.pairs[i].locus, oeg_state_name(o->state));
        print_hidden(o);
        printf("\n");
    }
    name = oeg_colour_name(db, &genotype, "en");
    printf("  name %s\n", name != NULL ? name : "-");
    oeg_string_free(name);
    ok = 1;
done:
    oeg_outcomes_free(grown);
    oeg_outcomes_free(newborn);
    oeg_genotype_free(&genotype);
    free((void *)stated.pairs);
    return ok;
}

static oeg_sex test_sex(const oeg_json *test)
{
    const char *sex = oeg_json_string(oeg_json_get(test, "sex"));
    if (sex == NULL)
        return OEG_ANY_SEX;
    return strcmp(sex, "stallion") == 0 ? OEG_STALLION : OEG_MARE;
}

static int test_random(const oeg_database *db, const oeg_json *r)
{
    uint64_t state = (uint64_t)(long long)oeg_json_number(oeg_json_get(r, "seed"));
    const char *id = oeg_json_string(oeg_json_get(r, "id"));
    oeg_horse horse;
    size_t i;
    if (!oeg_random_horse(db, oeg_json_string(oeg_json_get(r, "breed")), test_sex(r),
                          oeg_json_string(oeg_json_get(r, "strain")), lcg, &state, &horse))
        return 0;
    printf("random %s sex=%s strain=%s\n", id != NULL ? id : "", oeg_sex_name(horse.sex),
           horse.strain != NULL && horse.strain[0] != '\0' ? horse.strain : "-");
    for (i = 0; i < horse.genotype.count; i++) {
        printf("  %s ", horse.genotype.pairs[i].locus);
        print_pair(horse.genotype.pairs[i].pair);
        printf("\n");
    }
    seed_lines(&horse);
    oeg_horse_free(&horse);
    return 1;
}

/* The test horse of that id: the last one, if several share it. */
static const oeg_json *horse_by_id(const oeg_json *t, const char *id)
{
    const oeg_json *list = oeg_json_get(t, "horses"), *found = NULL;
    size_t i;
    for (i = 0; id != NULL && i < oeg_json_count(list); i++) {
        const char *have = oeg_json_string(oeg_json_get(oeg_json_at(list, i), "id"));
        if (have != NULL && strcmp(have, id) == 0)
            found = oeg_json_at(list, i);
    }
    return found;
}

static void show_pairs(const char *label, const oeg_json *show, const oeg_horse *horse)
{
    size_t i, k;
    for (i = 0; i < oeg_json_count(show); i++) {
        const char *locus = oeg_json_string(oeg_json_at(show, i));
        for (k = 0; locus != NULL && k < horse->genotype.count; k++) {
            if (strcmp(horse->genotype.pairs[k].locus, locus) == 0) {
                printf("  %s %s ", label, locus);
                print_pair(horse->genotype.pairs[k].pair);
                printf("\n");
                break;
            }
        }
    }
}

static int test_cross(const oeg_database *db, const oeg_json *t, const oeg_json *c)
{
    uint64_t state = (uint64_t)(long long)oeg_json_number(oeg_json_get(c, "seed"));
    const char *id = oeg_json_string(oeg_json_get(c, "id"));
    const oeg_json *show = oeg_json_get(c, "show"), *phased = oeg_json_get(c, "phased");
    oeg_genotype dam_stated = { NULL, 0 }, sire_stated = { NULL, 0 };
    oeg_horse dam, sire;
    oeg_foal foal;
    int have_dam = 0, have_sire = 0, have_foal = 0, ok = 0;
    int is_phased = phased == NULL || oeg_json_true(phased) || oeg_json_number(phased) != 0;
    if (!test_genotype(horse_by_id(t, oeg_json_string(oeg_json_get(c, "dam"))), &dam_stated)
        || !test_genotype(horse_by_id(t, oeg_json_string(oeg_json_get(c, "sire"))), &sire_stated))
        goto done;
    /* One random source makes the dam, then the sire, then the foal. */
    if (!(have_dam = oeg_horse_make(db, &dam_stated, OEG_MARE, lcg, &state, &dam))
        || !(have_sire = oeg_horse_make(db, &sire_stated, OEG_STALLION, lcg, &state, &sire))
        || !(have_foal = oeg_cross_horses(db, &dam, &sire, lcg, &state, is_phased, 0, &foal)))
        goto done;
    printf("cross %s sex=%s nonviable=", id != NULL ? id : "", oeg_sex_name(foal.horse.sex));
    print_list(foal.nonviable, foal.nonviable_count, ",");
    printf("\n");
    show_pairs("dam", show, &dam);
    show_pairs("sire", show, &sire);
    show_pairs("foal", show, &foal.horse);
    seed_lines(&foal.horse);
    ok = 1;
done:
    if (have_foal) oeg_foal_free(&foal);
    if (have_sire) oeg_horse_free(&sire);
    if (have_dam) oeg_horse_free(&dam);
    free((void *)dam_stated.pairs);
    free((void *)sire_stated.pairs);
    return ok;
}

static int tests(const oeg_database *db, const oeg_json *t)
{
    const oeg_json *list;
    size_t i;
    if (!test_find(db, t))
        return 0;
    printf("== horses\n");
    list = oeg_json_get(t, "horses");
    for (i = 0; i < oeg_json_count(list); i++)
        if (!test_horse(db, oeg_json_at(list, i)))
            return 0;
    printf("== random\n");
    list = oeg_json_get(t, "random");
    for (i = 0; i < oeg_json_count(list); i++)
        if (!test_random(db, oeg_json_at(list, i)))
            return 0;
    printf("== cross\n");
    list = oeg_json_get(t, "crosses");
    for (i = 0; i < oeg_json_count(list); i++)
        if (!test_cross(db, t, oeg_json_at(list, i)))
            return 0;
    return 1;
}

/* The famous section: every record of horses/, in id order. 0 if out of memory. */
static int famous(const oeg_database *db)
{
    size_t i, k;
    printf("== famous\n");
    for (i = 0; i < db->famous_horse_count; i++) {
        const oeg_famous_horse *h = &db->famous_horses[i];
        oeg_genotype genotype = { NULL, 0 };
        char *name;
        printf("famous %s format=%d layer=%s confidence=%s reviewed=%s sex=%s gelding=%s breed=%s work=%s dam=%s sire=%s tested_by=",
               h->id, h->format, h->layer, h->confidence, h->reviewed ? "true" : "false", oeg_sex_name(h->sex),
               h->gelding ? "true" : "false", h->breed != NULL ? h->breed : "-", h->work != NULL ? h->work->medium : "-",
               h->dam != NULL && h->dam->horse != NULL ? h->dam->horse : "-",
               h->sire != NULL && h->sire->horse != NULL ? h->sire->horse : "-");
        print_list(h->tested_by, h->tested_by_count, ",");
        printf(" citations=%lu\n", (unsigned long)h->citation_count);
        for (k = 0; k < h->genotype.count; k++) {
            printf("  %s ", h->genotype.pairs[k].locus);
            print_pair(h->genotype.pairs[k].pair);
            printf(" %s/%s\n", h->basis[2 * k], h->basis[2 * k + 1]);
        }
        if (!oeg_complete(db, &h->genotype, h->sex, &genotype))
            return 0;
        name = oeg_colour_name(db, &genotype, "en");
        printf("  name %s\n", name != NULL ? name : "-");
        oeg_string_free(name);
        oeg_genotype_free(&genotype);
    }
    return 1;
}

int main(int argc, char **argv)
{
    const char *root = argc > 1 ? argv[1] : "../..";
    static const char tail[] = "/apis/test-horses.json";
    char err[512];
    oeg_database *db = oeg_load(root, err, sizeof err);
    char *path;
    FILE *f;
    int ok;
    if (db == NULL) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    ok = core(db);
    if (ok) {
        fields(db);
        frequencies(db);
    }
    /* The last four sections are printed only if the test file is there. */
    path = (char *)malloc(strlen(root) + sizeof tail);
    if (path == NULL)
        ok = 0;
    if (ok) {
        strcpy(path, root);
        strcat(path, tail);
        if ((f = fopen(path, "rb")) != NULL) {
            oeg_json *t;
            fclose(f);
            t = oeg_json_read(path, err, sizeof err);
            if (t == NULL) {
                fprintf(stderr, "%s\n", err);
                free(path);
                oeg_free(db);
                return 1;
            }
            ok = tests(db, t);
            oeg_json_free(t);
        }
        if (ok && db->famous_horse_count > 0)
            ok = famous(db);
    }
    free(path);
    oeg_free(db);
    if (!ok) {
        fprintf(stderr, "out of memory\n");
        return 1;
    }
    return 0;
}
