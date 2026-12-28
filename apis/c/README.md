# C reader

C99, standard library only: one header, one source file, a small JSON parser inside.
Copy `open_equine_genetics.h` and `open_equine_genetics.c` into your project and compile
the `.c` with the rest of your code. The calls are those of [../README.md](../README.md).

Build the example and the conformance report (run from this folder):

```sh
cc -std=c99 -O2 -o example open_equine_genetics.c example.c -lm
cc -std=c99 -O2 -o conformance open_equine_genetics.c conformance.c -lm
./example ../..
```

With MSVC, from a Developer Command Prompt:

```bat
cl /W4 /O2 open_equine_genetics.c example.c /Fe:example.exe
example.exe ..\..
```

```c
char err[256];
oeg_database *db = oeg_load("path/to/open-equine-genetics", err, sizeof err);
const oeg_gene *ext = oeg_gene_find(db, "extension");
oeg_pair_outcome o;
if (oeg_outcome(ext, "E", "e", NULL, &o)) puts(o.phenotype->name);   /* Wild type */

uint64_t seed = 42;
oeg_horse mare;
oeg_random_horse(db, "arabian", OEG_MARE, NULL, oeg_default_rng, &seed, &mare);
oeg_pair_outcome *outcomes = oeg_outcomes(db, &mare.genotype, 0);   /* one per pair of the genotype */
char *colour = oeg_colour_name(db, &mare.genotype, "en");           /* NULL without a names file */
oeg_string_free(colour);
oeg_outcomes_free(outcomes);
oeg_horse_free(&mare);
oeg_free(db);
```

Every string and array reached from the database belongs to it and lives until `oeg_free`.
What a call builds for you is yours and has its own free function: `oeg_horse_free`,
`oeg_foal_free`, `oeg_genotype_free`, `oeg_outcomes_free`, `oeg_string_free`. Structs are
plain: read `gene->alleles[i].id` and `gene->allele_count` directly. Numbers are read with
`strtod`, so leave the C locale's decimal point as `.`.

How the calls of [../README.md](../README.md) are written in C:

- `db->genes` (the loci in use) and `db->retired` are arrays of pointers; `db->all_genes`
  is the array of every locus. `oeg_gene_find` finds a locus retired or not.
- The missing copy of a pair is `NULL`. Where a call takes an optional sex, pass
  `OEG_ANY_SEX`; an optional breed, strain, context, population or `rng` is `NULL`.
- `gene.cross` is `oeg_cross`; `db.cross` (one foal of two horses) is `oeg_cross_horses`;
  `db.horse` is `oeg_horse_make`.
- A frequency table's pairs and allele frequencies are `table->genotypes` and
  `table->alleles` of `oeg_frequency_table(gene, population)`.
- A seed value's value is an `oeg_value`: a number, a whole number or a word, or
  `OEG_NONE` where a copy carries none. A horse's are in `horse->seeds`, in locus and seed
  id order; `oeg_seed_values` gives the combined ones.
- `gene->raw` and `breed->raw` are the whole file, read with the `oeg_json_` calls;
  `oeg_json_read` reads any other JSON file.
