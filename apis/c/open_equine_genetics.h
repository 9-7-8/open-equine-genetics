/*
 * Open Equine Genetics: a small reader for the genes/, breeds/, names/ and horses/ JSON files.
 *
 * C99, standard library only. Copy this file and open_equine_genetics.c into your project.
 *
 *     char err[256];
 *     oeg_database *db = oeg_load("path/to/open-equine-genetics", err, sizeof err);
 *     oeg_pair_outcome o;
 *     if (oeg_outcome(oeg_gene_find(db, "extension"), "E", "e", NULL, &o))
 *         puts(o.phenotype->name);                              (prints "Wild type")
 *     oeg_free(db);
 *
 * It reads gene formats 2 and 3 side by side. The API is the same in every language in
 * apis/; apis/README.md describes it.
 *
 * Every string and array reached from the database belongs to it and lives until
 * oeg_free. What a call builds for you (a horse, a genotype, a list of outcomes, a colour
 * name) is yours, and each has its own free function.
 */
#ifndef OPEN_EQUINE_GENETICS_H
#define OPEN_EQUINE_GENETICS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OEG_GENERAL_POPULATION "general population"

/* A parsed JSON value: a whole file, or a part of one. Read it with the oeg_json_ calls
   at the end of this header. */
typedef struct oeg_json oeg_json;

/* Two allele ids. Order within a pair carries no meaning for what the pair does; where it
   matters (linked loci, seed values) a is the copy from the dam and b the copy from the
   sire. NULL is the missing copy on a sex-linked locus. */
typedef struct {
    const char *a;
    const char *b;
} oeg_pair;

/* A pair at one locus. An oeg_genotype is an array of these: a horse, or the context of
   an outcome. */
typedef struct {
    const char *locus;
    oeg_pair pair;
} oeg_locus_pair;

typedef struct {
    const oeg_locus_pair *pairs;
    size_t count;
} oeg_genotype;

typedef struct {
    const char *id;
    const char *name;
    int wild_type;
    const char *quality;        /* "verified", "unverified", "abstracted", "invalid"; NULL on a placeholder */
    const char *placeholder;    /* set only on the old stand-in "Y" of an x-linked locus */
    const char *const *aliases;
    size_t alias_count;
    const char *const *composed_of;     /* this id is one copy carrying these variants */
    size_t composed_of_count;
    int deprecated;             /* kept as an id, never written into new data */
} oeg_allele;

/* One entry of a phenotype's "acts_on": what the outcome does to pigment. */
typedef struct {
    const char *action;         /* "removes", "restricts", "dilutes", "depigments", "marks" */
    const char *pigment;        /* "eumelanin", "pheomelanin" or "both" */
    const char *where;          /* NULL where the file gives none, which means "whole" */
} oeg_act;

/* A phenotype's "masks": what the outcome hides. */
typedef struct {
    int coat_colour;            /* 1: every other locus that affects the coat; 0: the loci listed */
    const char *const *loci;
    size_t locus_count;
    const char *onset;          /* "birth" or "progressive" */
    int complete;               /* 0: some of what is underneath can still be seen */
} oeg_mask;

typedef struct {
    const char *id;
    const char *name;
    const char *description;
    int changes_coat;
    int documented;
    const oeg_act *acts_on;     /* format 3 */
    size_t act_count;
    const oeg_mask *masks;      /* format 3; NULL if it masks nothing */
} oeg_phenotype;

typedef struct {
    const char *id;
    const char *name;
    const char *description;
    const char *severity;       /* "informational", "impairing", "lethal_in_early_life", "lethal_at_birth", "lethal_at_conception" */
} oeg_condition;

typedef struct {
    oeg_pair alleles;
    double percent;
} oeg_share;

typedef struct {
    const char *allele;
    double frequency;           /* 0 to 1 */
} oeg_allele_share;

/* A frequency table (in a gene file) or a gene pool (in a breed file). In a gene file's
   table genotypes and alleles are both always filled: the one the file does not store is
   worked out from the other. A breed pool's allele frequencies are not worked out. */
typedef struct {
    const char *locus;
    const char *population;     /* who a gene file's table describes; NULL on a breed pool */
    const char *evidence;       /* "published" or "estimated" */
    const oeg_share *genotypes; /* the pairs with their percents */
    size_t genotype_count;
    const oeg_allele_share *alleles;
    size_t allele_count;
    const char *stored;         /* which the file holds: "genotypes", "alleles" or "both" */
    const char *derived;        /* NULL where not given */
} oeg_table;

typedef struct {
    const char *source;
    const char *label;
    const char *url;
    int verified;
    const char *id;             /* NULL on a format 2 file */
} oeg_citation;

/* One row of a gene file's "genotypes" or "nonviable_genotypes". */
typedef struct {
    oeg_pair alleles;
    const oeg_phenotype *phenotype;             /* NULL if the row gives none */
    const oeg_condition *const *conditions;
    size_t condition_count;
    int has_survival;                           /* 1 if the row states a chance of living */
    double survival;                            /* that chance; a range counts as its middle */
} oeg_genotype_row;

/* One row of a gene file's "interactions.table". */
typedef struct {
    oeg_pair alleles;
    const oeg_locus_pair *with;                 /* the pairs at the other loci, in file order */
    size_t with_count;
    const oeg_phenotype *phenotype;
} oeg_interaction_row;

typedef struct {
    const char *assembly;
    const char *chromosome;
    long long start;
    long long end;              /* start again where the file gives no end */
} oeg_position;

typedef struct {
    const char *with;           /* the other locus */
    double percent;             /* how often the two are split when a copy is passed on */
    const char *evidence;
} oeg_linkage;

/* A value a copy carries for a seed value, or a horse's combined one. */
typedef enum { OEG_NONE, OEG_NUMBER, OEG_WHOLE, OEG_WORD } oeg_value_type;

typedef struct {
    oeg_value_type type;        /* OEG_NONE: the copy carries no value */
    double number;              /* OEG_NUMBER */
    long long whole;            /* OEG_WHOLE */
    const char *word;           /* OEG_WORD */
} oeg_value;

/* A seed value: a number of ours carried by one copy of an allele in one horse. It is a
   model; nothing measured corresponds to it. */
typedef struct {
    const char *id;
    const char *name;
    const char *description;
    const char *kind;           /* "scalar", "integer", "category", "side" or "pattern" */
    const char *const *on;      /* the alleles whose copies carry it */
    size_t on_count;
    const char *const *values;  /* a category's words */
    size_t value_count;
    int has_range;              /* 1 for a scalar or integer */
    double low, high;           /* its range; a value is cut off at it */
    const char *start_shape;    /* "uniform" or "normal"; NULL where not given */
    double start_mean, start_sd;
    double drift_sd;            /* 0 where not given */
    double redraw_chance;       /* 0 where not given */
    const char *combine;        /* "sum", "mean", "max", "min" or "first" */
} oeg_seed;

typedef struct {
    const char *id;
    const char *name;
    const char *symbol;         /* NULL for every abstraction */
    const char *chromosome;     /* NULL where not given */
    const char *evidence;       /* "published" or "abstracted" (an abstracted locus is not a real gene) */
    const char *summary;
    const char *inheritance;    /* "autosomal", "x_linked", "y_linked", "sex_determining" */
    int affects_coat;           /* changes the hair coat */
    int affects_eye;            /* changes how the eye looks; 0 where not given */
    const oeg_allele *alleles;
    size_t allele_count;
    const oeg_phenotype *phenotypes;
    size_t phenotype_count;
    const oeg_condition *conditions;
    size_t condition_count;
    const oeg_table *frequencies;
    size_t frequency_count;
    const oeg_citation *citations;
    size_t citation_count;
    const oeg_genotype_row *genotypes;
    size_t genotype_count;
    const oeg_genotype_row *nonviable_genotypes;
    size_t nonviable_count;
    int has_interactions;                       /* 1 if the outcome depends on other loci */
    const char *const *depends_on;              /* those loci */
    size_t depends_on_count;
    const oeg_interaction_row *interactions;
    size_t interaction_count;
    /* The format 3 fields: 0, NULL or empty on a format 2 file. */
    int format;
    const char *const *aliases;
    size_t alias_count;
    const oeg_position *position;               /* NULL where not given */
    const oeg_linkage *linkage;
    size_t linkage_count;
    const char *dosage;                         /* NULL where not given */
    size_t effect_count;                        /* the measured effects themselves are in raw */
    const oeg_seed *seed_values;                /* sorted by id */
    size_t seed_count;
    int retired;                                /* 1: kept only so stored data can be read */
    const char *const *replaces;
    size_t replaces_count;
    const oeg_json *raw;                        /* the whole file, for fields this reader does not model */
} oeg_gene;

/* A breed score: low == high unless the file gives a range. */
typedef struct {
    double low;
    double high;
} oeg_score;

/* Estimated 1-10 scores, not measurements; evidence is always "abstracted". */
typedef struct {
    const char *evidence;
    oeg_score speed, jump, health, pull;
} oeg_scores;

typedef struct {
    const char *name;
    double share;
    const oeg_table *pools;
    size_t pool_count;
} oeg_strain;

typedef struct {
    const char *id;
    const char *name;
    const char *country;
    int format;                 /* 1 or 2 */
    int reviewed;               /* 1 if the owner has checked this breed file; 0 in format 1 */
    const char *const *country_codes;   /* ISO 3166-1 alpha-2; several for a shared origin */
    size_t country_code_count;  /* 0 where the file gives none */
    const char *description;    /* NULL where not given */
    oeg_scores scores;
    const oeg_table *pools;
    size_t pool_count;
    const oeg_strain *strains;
    size_t strain_count;
    const oeg_citation *citations;
    size_t citation_count;
    const oeg_json *raw;
} oeg_breed;

/* A parent of a famous horse: its name, and the id of its record in horses/ (NULL where
   it has none). */
typedef struct {
    const char *name;
    const char *horse;
} oeg_parent;

/* The work a fictional horse comes from. */
typedef struct {
    const char *title;
    const char *creator;        /* NULL where not given */
    int year;                   /* 0 where not given */
    const char *medium;         /* "book", "film", "tv", "game" or "other" */
} oeg_work;

typedef enum { OEG_MARE, OEG_STALLION, OEG_ANY_SEX } oeg_sex;

/* One record of horses/: a named horse's genotype, how each copy is known, and who it is.
   Every locus not in genotype is the wild type. */
typedef struct {
    const char *id;
    const char *name;
    int format;                 /* 1 */
    const char *layer;          /* "tested", "appearance" or "fictional" */
    int reviewed;               /* 1 if the owner has checked this record */
    const char *confidence;     /* "high", "medium" or "low": a judgement, not a measurement */
    oeg_sex sex;                /* OEG_MARE or OEG_STALLION; a gelding is a stallion */
    int gelding;
    oeg_genotype genotype;      /* sorted by locus id */
    const char *const *basis;   /* how each copy is known: basis[2*i] and basis[2*i+1] for genotype.pairs[i] */
    const char *const *aliases;
    size_t alias_count;
    const char *breed;          /* NULL where not given */
    const oeg_work *work;       /* NULL except on the fictional layer */
    const oeg_parent *sire;     /* NULL where not given */
    const oeg_parent *dam;
    const char *const *tested_by;   /* citation ids that report the test */
    size_t tested_by_count;
    const oeg_citation *citations;
    size_t citation_count;
    const oeg_json *raw;
} oeg_famous_horse;

typedef struct oeg_database {
    const oeg_gene *const *genes;       /* the loci in use, sorted by id */
    size_t gene_count;
    const oeg_gene *const *retired;     /* the retired loci, sorted by id */
    size_t retired_count;
    const oeg_gene *all_genes;          /* both together, sorted by id */
    size_t all_gene_count;
    const oeg_breed *breeds;            /* sorted by id */
    size_t breed_count;
    const oeg_json *const *names;       /* the names files, in file name order */
    size_t names_count;
    const oeg_famous_horse *famous_horses;  /* the records of horses/, sorted by id */
    size_t famous_horse_count;
    void *internal;
} oeg_database;

typedef enum { OEG_ABSENT, OEG_PRESENT_NOT_SHOWING, OEG_SHOWING } oeg_state;

/* What hides an outcome: another locus and its outcome there. */
typedef struct {
    const char *locus;
    const oeg_phenotype *phenotype;
} oeg_hider;

/* What one allele pair at one locus does to a horse. */
typedef struct {
    oeg_pair alleles;                           /* as the gene file writes the pair */
    const oeg_phenotype *phenotype;             /* NULL only for a nonviable pair with no phenotype given */
    const oeg_condition *const *conditions;
    size_t condition_count;
    int viable;                                 /* 0: no living horse has this pair */
    /* Filled by oeg_outcomes, which sees the whole horse: */
    int found;                                  /* 0: the locus or the pair is not in the database */
    oeg_state state;
    const oeg_hider *hidden_by;                 /* what hides it */
    size_t hidden_count;
    const oeg_phenotype *carried;               /* the outcome that is there; differs from phenotype only when another locus hides it */
} oeg_pair_outcome;

typedef struct {
    oeg_pair alleles;
    double probability;                         /* 0 to 1 */
    int found;                                  /* 0 only if the pair is not in the gene file */
    oeg_pair_outcome outcome;
} oeg_offspring;

typedef struct {
    int is_allele;              /* 0: the locus itself; 1: an allele of it */
    const char *locus;
    const char *allele;         /* NULL for a locus */
} oeg_match;

/* Which pigment is where, before any dilution or white. */
typedef struct {
    const char *eumelanin;      /* "absent", "points" or "whole" */
    const char *pheomelanin;    /* "whole", "body" or "absent" */
} oeg_pigment;

/* OEG_ANY_SEX, where a call takes a sex, means none is stated (oeg_sex is declared above). */

/* One seed value of a horse: what each of its two copies carries. */
typedef struct {
    const char *locus;
    const oeg_seed *seed;
    oeg_value copy[2];          /* the dam's copy, the sire's copy; OEG_NONE where a copy carries none */
} oeg_horse_seed;

typedef struct {
    oeg_sex sex;
    const char *breed;          /* as given, or NULL for the general population */
    const char *strain;         /* NULL if none */
    oeg_genotype genotype;      /* one pair per locus in use, in id order */
    const oeg_horse_seed *seeds;    /* in locus and seed id order */
    size_t seed_count;
} oeg_horse;                    /* free with oeg_horse_free */

typedef struct {
    oeg_horse horse;
    const char *const *nonviable;   /* loci at which the foal's pair cannot live */
    size_t nonviable_count;
    const char *lost_at;        /* with survival asked for: the locus whose pair the foal did not survive */
} oeg_foal;                     /* free with oeg_foal_free */

/* Returns a number in [0, 1). Wherever a call takes an rng, NULL uses oeg_default_rng
   with a fixed internal seed. */
typedef double (*oeg_rng)(void *state);

/* ---- The database ---- */

/* Read every file in <root>/genes, <root>/breeds, <root>/names and <root>/horses. root is the repository
   folder. On failure returns NULL and writes a message to err. */
oeg_database *oeg_load(const char *root, char *err, size_t errlen);
void oeg_free(oeg_database *db);

/* A locus by id, retired or not; a breed by id. NULL if there is none. */
const oeg_gene *oeg_gene_find(const oeg_database *db, const char *id);
const oeg_breed *oeg_breed_find(const oeg_database *db, const char *id);

/* A record of horses/ by id, or NULL. oeg_horse_make(db, &h->genotype, h->sex, ...) makes
   it a horse. */
const oeg_famous_horse *oeg_famous_horse_find(const oeg_database *db, const char *id);

/* The locus that says mare or stallion, or NULL if the data has none. */
const oeg_gene *oeg_sex_locus(const oeg_database *db);

/* Loci and alleles by id or alias: loci first, in id order, then alleles in locus id order
   and allele order. A locus alias matches ignoring ASCII case; an id and an allele alias
   match exactly. Writes at most max matches to out and returns how many there are. */
size_t oeg_find(const oeg_database *db, const char *name, oeg_match *out, size_t max);

/* ---- One locus ---- */

const oeg_allele *oeg_gene_allele(const oeg_gene *gene, const char *id);
const oeg_phenotype *oeg_gene_phenotype(const oeg_gene *gene, const char *id);
const oeg_condition *oeg_gene_condition(const oeg_gene *gene, const char *id);
const oeg_seed *oeg_gene_seed(const oeg_gene *gene, const char *id);
const oeg_allele *oeg_gene_wild_type(const oeg_gene *gene);
const oeg_allele *oeg_gene_placeholder(const oeg_gene *gene);   /* NULL if none */
int oeg_gene_sex_linked(const oeg_gene *gene);                  /* x-linked or y-linked */
const oeg_strain *oeg_breed_strain(const oeg_breed *breed, const char *name);

/* The pair as format 3 writes it: on a format 3 locus the old placeholder id is read as
   the missing copy. Every call that takes a pair does this first. */
oeg_pair oeg_gene_pair(const oeg_gene *gene, const char *a, const char *b);

/* 1 if the two pairs are the same pair, whatever their order. */
int oeg_same_pair(oeg_pair x, oeg_pair y);

/* The outcome of the pair a/b. Returns 0 if it is not a pair of this locus.
   context (may be NULL) gives the pairs at other loci. Where this locus depends on others
   and context gives all of them, the interaction table decides the phenotype; otherwise
   the result is the outcome with the other loci at wild type. */
int oeg_outcome(const oeg_gene *gene, const char *a, const char *b,
                const oeg_genotype *context, oeg_pair_outcome *out);

/* Every pair a foal of this dam and sire can get at this locus, with its chance. At most 4;
   returns how many were written to out (no more than max). On an x-linked locus the sire's
   missing copy stands for passing his Y chromosome: those foals are colts. Nonviable pairs
   are included. */
size_t oeg_cross(const oeg_gene *gene, oeg_pair dam, oeg_pair sire, oeg_offspring *out, size_t max);

/* One of the locus's frequency tables. population NULL means OEG_GENERAL_POPULATION.
   NULL if the gene has no such table. Its genotypes are the pairs with their percents, its
   alleles the allele frequencies. */
const oeg_table *oeg_frequency_table(const oeg_gene *gene, const char *population);

/* How often this locus and another are split when a copy is passed on, in per cent.
   50 where the file states no linkage. */
double oeg_separation(const oeg_gene *gene, const char *other);

/* The breed's gene pool at a locus: the strain's if it has one there, else the breed's. */
const oeg_table *oeg_breed_pool(const oeg_breed *breed, const char *locus, const char *strain);

/* ---- One horse ---- */

/* A pair at every locus in use, in id order: the given one, else the wild type. sex, unless
   OEG_ANY_SEX, sets the sex locus; otherwise the genotype's own sex pair, else a mare. Loci
   the database does not have are dropped. An allele id the locus does not have is kept as
   the caller's own string. Returns 0 if out of memory. Free with oeg_genotype_free. */
int oeg_complete(const oeg_database *db, const oeg_genotype *genotype, oeg_sex sex, oeg_genotype *out);
void oeg_genotype_free(oeg_genotype *genotype);

/* Mare or stallion, from the sex locus's pair. */
oeg_sex oeg_sex_of(const oeg_database *db, const oeg_genotype *genotype);

/* Which pigment is where on this horse. Returns 0 if out of memory. */
int oeg_pigment_state(const oeg_database *db, const oeg_genotype *genotype, oeg_pigment *out);

/* The outcome at every locus of a genotype, the loci that depend on each other worked out
   together, each with its state, hidden_by and carried. With newborn the masks that come
   with age are left out. Returns genotype->count entries, entry i for genotype->pairs[i],
   with found 0 where the locus or pair is unknown; NULL if out of memory.
   Free with oeg_outcomes_free. */
oeg_pair_outcome *oeg_outcomes(const oeg_database *db, const oeg_genotype *genotype, int newborn);
void oeg_outcomes_free(oeg_pair_outcome *outcomes);

/* The whole-horse colour name by the rules of names/ for that language (NULL means "en").
   NULL if there is no file for the language or no rule gives a name.
   Free with oeg_string_free. */
char *oeg_colour_name(const oeg_database *db, const oeg_genotype *genotype, const char *language);
void oeg_string_free(char *text);

/* A horse from a stated genotype: oeg_complete, then a start value for every seed value
   its copies carry. Returns 0 if out of memory. Free with oeg_horse_free. */
int oeg_horse_make(const oeg_database *db, const oeg_genotype *genotype, oeg_sex sex,
                   oeg_rng rng, void *rng_state, oeg_horse *horse);
void oeg_horse_free(oeg_horse *horse);

/* One value per seed value of the horse, from its two copies' values: out[i] is for
   horse->seeds[i] and needs room for horse->seed_count values. */
void oeg_seed_values(const oeg_horse *horse, oeg_value *out);

/* ---- Drawing horses ---- */

/* Where a horse's pair at a locus is drawn from: the breed (or strain) pool, else the
   gene's general-population table, else NULL. breed and strain may be NULL. */
const oeg_table *oeg_genotype_table(const oeg_database *db, const char *locus,
                                    const char *breed, const char *strain);

/* One pair drawn from a table, or NULL if its percents total 0. */
const oeg_pair *oeg_sample(const oeg_table *table, oeg_rng rng, void *rng_state);

/* A random horse: a pair at every locus in use, and its seed values. breed NULL means the
   general population. With OEG_ANY_SEX the sex locus is drawn like any other. If the breed
   has strains and strain is NULL, one is drawn by share. A locus with no table gets the
   wild-type pair. No invalid or deprecated allele and no retired locus is drawn. A breed
   or strain name the database does not have is kept as the caller's own string.
   Returns 0 if out of memory. Free with oeg_horse_free. */
int oeg_random_horse(const oeg_database *db, const char *breed, oeg_sex sex, const char *strain,
                     oeg_rng rng, void *rng_state, oeg_horse *horse);

/* One foal of two whole horses: its sex from the sex locus, sex-linked loci following it,
   linked loci passed together when phased is set, its seed values handed on. A pair that
   cannot live is listed in nonviable, not redrawn. With survival, a pair with a stated
   chance of living is tested and lost_at names the first one lost.
   Returns 0 if out of memory. Free with oeg_foal_free. */
int oeg_cross_horses(const oeg_database *db, const oeg_horse *dam, const oeg_horse *sire,
                     oeg_rng rng, void *rng_state, int phased, int survival, oeg_foal *foal);
void oeg_foal_free(oeg_foal *foal);

/* A new copy's value for one seed value. */
oeg_value oeg_start_seed_value(const oeg_seed *seed, oeg_rng rng, void *rng_state);

/* The value a foal's copy gets from a parent's copy that had this value. value NULL or
   OEG_NONE: a new start. */
oeg_value oeg_inherit_seed_value(const oeg_seed *seed, const oeg_value *value, oeg_rng rng, void *rng_state);

/* The seed values of one copy passed to a foal. parent_values and out each hold
   gene->seed_count values, in the order of gene->seed_values; out is OEG_NONE where the
   allele does not carry that seed value. */
void oeg_inherit_seed_values(const oeg_gene *gene, const char *allele, const oeg_value *parent_values,
                             oeg_rng rng, void *rng_state, oeg_value *out);

/* One value from the two copies' values, by the seed value's "combine". */
oeg_value oeg_combine_seed_value(const oeg_seed *seed, const oeg_value *dam_copy, const oeg_value *sire_copy);

/* The same for every seed value of a locus: the three arrays hold gene->seed_count values. */
void oeg_combine_seed_values(const oeg_gene *gene, const oeg_value *dam_copy, const oeg_value *sire_copy,
                             oeg_value *out);

/* A small seedable generator (splitmix64). state points to a uint64_t seed. */
double oeg_default_rng(void *state);

const char *oeg_state_name(oeg_state state);    /* "absent", "present_not_showing", "showing" */
const char *oeg_sex_name(oeg_sex sex);          /* "mare", "stallion" */

/* ---- JSON, for the fields this reader does not model and for files of your own ---- */

typedef enum { OEG_JSON_NULL, OEG_JSON_FALSE, OEG_JSON_TRUE, OEG_JSON_NUMBER, OEG_JSON_STRING,
               OEG_JSON_ARRAY, OEG_JSON_OBJECT } oeg_json_type;

/* Read one JSON file. On failure returns NULL and writes a message to err.
   Free with oeg_json_free (only what this call returned, never a part of it). */
oeg_json *oeg_json_read(const char *path, char *err, size_t errlen);
void oeg_json_free(oeg_json *document);

/* Every call below takes NULL and a value of another type calmly: it gives OEG_JSON_NULL,
   0 or NULL. */
oeg_json_type oeg_json_kind(const oeg_json *value);
size_t oeg_json_count(const oeg_json *value);                       /* items of an array or object */
const oeg_json *oeg_json_at(const oeg_json *value, size_t index);   /* an array's item, or an object's value, in file order */
const char *oeg_json_key(const oeg_json *object, size_t index);     /* an object's key, in file order */
const oeg_json *oeg_json_get(const oeg_json *object, const char *key);
const char *oeg_json_string(const oeg_json *value);                 /* NULL unless a string */
double oeg_json_number(const oeg_json *value);                      /* 0 unless a number */
int oeg_json_is_whole(const oeg_json *value);                       /* a number written without a fraction or exponent */
int oeg_json_true(const oeg_json *value);                           /* 1 only for true */

#ifdef __cplusplus
}
#endif

#endif
