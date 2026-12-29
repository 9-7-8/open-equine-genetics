# Suggested APIs

Small readers for the data, one per language, each a single file (or one small crate)
you can copy into your project. They all offer the same calls, so a guide for one is a
guide for all. None is required: the data is plain JSON, and any JSON parser can read it.

| Language | Where | Needs | Run the example |
| --- | --- | --- | --- |
| Python | [python/](python/) | Python 3.8+, nothing else | `python example.py ../..` |
| Java | [java/](java/) | Java 17+, nothing else | `java Example.java ../..` (Java 22+; [java/README.md](java/README.md) has 17-21) |
| Rust | [rust/](rust/) | `serde` (with `derive`) and `serde_json` (with `preserve_order`) | `cargo run --example example -- ../..` |
| C++ | [cpp/](cpp/) | C++17, nothing else (one header) | see [cpp/README.md](cpp/README.md) |
| C | [c/](c/) | C99, nothing else (one `.h`, one `.c`) | see [c/README.md](c/README.md) |

Each reader takes the path of this repository's root folder (the one holding `genes/`,
`breeds/`, `names/` and `horses/`) and reads every file in those folders. It reads gene formats 2
and 3 and breed formats 1 and 2 (every file here is now gene format 3 or breed format 2;
the older ones are those of the tagged version v0.1.0) ([knowledge/format.txt](../knowledge/format.txt)) and refuses a file
whose format number it does not know. The Python reader is the reference: where this
page and it disagree, it is right and this page is wrong.

## The calls

Names follow each language's habit (`random_horse` in Python, Rust and C, `randomHorse`
in Java); what they do is the same.

### One locus

| Call | What it gives |
| --- | --- |
| `Database.load(root)` | Every gene, breed and names file. Genes and breeds are kept sorted by id. |
| `db.genes`, `db.retired`, `db.all_genes` | The loci in use; the retired loci; both together. Everything that draws or lists horses uses the loci in use only. |
| `db.gene(id)`, `db.breed(id)` | One locus (retired or not) or breed, or nothing if there is no such id. |
| `db.find(name)` | Every locus and allele with that id or alias: loci first, in id order, then alleles in locus id order and allele order. A locus alias matches ignoring ASCII case; an id and an allele alias match exactly (`E` is not `e`). |
| `gene.aliases`, `gene.position`, `gene.linkage`, `gene.dosage`, `gene.effects`, `gene.seed_values`, `gene.retired`, `gene.replaces`, `gene.format` | The format 3 fields, empty or nothing on a format 2 file. `seed_values` is kept sorted by id. |
| `allele.aliases`, `allele.composed_of`, `allele.deprecated` | The same for an allele. |
| `gene.pair(a, b)` | The pair as format 3 writes it: on a format 3 locus the old placeholder id (brindle's `Y`) becomes the missing copy. Every call that takes a pair does this first. |
| `gene.outcome(a, b)` | What the pair `a/b` does: its `phenotype`, its health `conditions`, and whether it is `viable` at all. Order within a pair does not matter. The missing copy of a male on a sex-linked locus is the language's null. Nothing if `a/b` is not a pair of this locus. |
| `gene.outcome(a, b, context)` | The same, where `context` gives the pairs at other loci. A locus whose outcome depends on others (leopard on `patn1` and `patn2`) uses them; without them, the result is the outcome with those loci at wild type. |
| `gene.cross(dam, sire)` | Every pair a foal can get at this locus, with its chance (0 to 1) and its outcome. Nonviable pairs are included and marked. On an x-linked locus a sire's missing copy stands for passing his Y chromosome: those foals are colts. |
| `gene.frequency_table(population)` | One of the locus's frequency tables, by default the `"general population"` one. A table always has both `genotypes` and `alleles`: the one the file does not store is worked out (below). `stored` says which the file holds. |
| `gene.genotype_table(population)`, `gene.allele_frequencies(population)` | The table's pairs with percents, and its allele frequencies. |
| `gene.separation(other)` | How often this locus and another are split apart when a copy is passed on, in per cent; 50 where the file states no linkage. |
| `breed.format`, `breed.reviewed`, `breed.country_code` | The breed file's format number; whether the owner has checked the file (false on a format 1 file); its ISO 3166-1 alpha-2 country codes as a list, empty where the file gives none (`countryCode` in Java, `country_codes` with a count in C). |
| `breed.pool(locus, strain)` | The breed's gene pool at a locus: the strain's, if the strain has its own there, else the breed's. |

### Famous horses

| Call | What it gives |
| --- | --- |
| `db.famous_horses`, `db.famous_horse(id)` | Every record of `horses/`, sorted by id; one by id, or nothing (`famousHorses`, `famousHorse` in Java; `oeg_famous_horse_find` in C). |
| `h.genotype`, `h.basis` | The record's pairs, sorted by locus id, and how each copy is known (`tested`, `family`, `shown`, `breed`, `assumed`). Every locus not listed is the wild type: `db.complete(h.genotype, h.sex)` fills it in, `db.horse(h.genotype, h.sex, rng)` makes a horse to breed from. |
| `h.layer`, `h.confidence`, `h.reviewed` | `tested`, `appearance` or `fictional`; `high`, `medium` or `low`; whether the owner has checked the record. |
| `h.sex`, `h.gelding`, `h.breed`, `h.work`, `h.sire`, `h.dam`, `h.tested_by`, `h.aliases`, `h.citations`, `h.format`, `h.raw` | The rest of the record. A gelding is a stallion with `gelding` true. `work` (title, creator, year, medium) only on the fictional layer; a parent is a name and, where the parent has a record here, its id. |

### One horse

A genotype is a map from locus id to a pair. Where it matters (linked loci, seed values)
a pair is read as (copy from the dam, copy from the sire).

| Call | What it gives |
| --- | --- |
| `db.complete(genotype, sex)` | A pair at every locus in use, in id order: the given one, else the wild type (on an x-linked locus a stallion gets the wild type and the missing copy). `sex`, if given, sets the sex locus; otherwise the genotype's own sex pair, else a mare. Loci the database does not have are dropped. |
| `db.sex_of(genotype)` | Mare or stallion, from the sex locus's pair. |
| `db.pigment_state(genotype)` | Which pigment is where before any dilution or white: `eumelanin` is `absent`, `points` or `whole`; `pheomelanin` is `whole`, `body` or `absent`. |
| `db.outcomes(genotype, newborn)` | The outcome at every locus of the genotype, the loci that depend on each other worked out together, each with its `state` (`absent`, `present_not_showing`, `showing`), `hidden_by` (the `locus.phenotype` of each outcome that hides it) and `carried` (the outcome that is there; it differs from `phenotype` only when an interactions table hides it). With `newborn`, the masks that come with age are left out. |
| `db.colour_name(genotype, language)` | The whole-horse colour name by the rules of `names/`, or nothing if there is no file for that language. |
| `db.horse(genotype, sex, rng)` | A horse from a stated genotype: `complete`, then a start value for every seed value its copies carry. |
| `db.seed_values(horse)` | One value per seed value for the horse, from its two copies' values. |

### Drawing horses

| Call | What it gives |
| --- | --- |
| `db.genotype_table(locus, breed, strain)` | Where a horse's pair at a locus is drawn from: the breed's pool, else the gene's general-population table, else nothing. |
| `sample(table, rng)` | One pair drawn from a table. |
| `db.random_horse(breed, sex, strain, rng)` | A random horse of a breed (or of the general population with no breed): a pair at every locus in use, and its seed values. With no `sex` the sex locus is drawn like any other. A breed with strains and no strain named draws one by share. A locus with no table gets the wild-type pair. No invalid or deprecated allele and no retired locus is drawn. |
| `db.cross(dam, sire, rng, phased, survival)` | One foal of two whole horses: its sex from the sex locus, sex-linked loci following it, linked loci passed together when `phased` (the default), its seed values handed on. `nonviable` lists the loci at which the foal's pair cannot live; such a foal is reported, not redrawn. With `survival`, a pair with a stated chance of living is tested and `lost_at` names the first one lost. |
| `start_seed_value(seed, rng)` | A new copy's value for one seed value. |
| `inherit_seed_value(seed, value, rng)`, `inherit_seed_values(gene, allele, parent_values, rng)` | The value, or all the values, a foal's copy gets from the parent's copy. |
| `combine_seed_values(gene, dam_copy, sire_copy)` | One value per seed value from the two copies' values. |

### Reading the answers

- An outcome's `phenotype.changes_coat` is false for every outcome that changes nothing on the coat,
  which includes every outcome of a health locus. It does not mean "healthy".
- A locus's `affects_eye` (false where the file leaves it out) is true for the eye loci.
  Their outcomes change how the eye looks, not the hair coat, so their `changes_coat`
  is false: find the eye outcomes by the locus flag.
- `condition.severity` is one of `informational`, `impairing`, `lethal_in_early_life`,
  `lethal_at_birth`, `lethal_at_conception`.
- A gene with `evidence` `"abstracted"` is a stand-in for something polygenic (height,
  sooty). It is not a real gene; say so if you show it to people.
- An allele with `quality` `"invalid"` is kept only so its id is never reused. Do not make
  horses with it.
- A seed value is a model: a number of ours carried by one copy of an allele in one
  horse. Nothing measured corresponds to it; say so if you show it to people.
- Every frequency and breed pool is an estimate unless marked published. The main
  [README](../README.md) says how far to trust each part.
- No reader evaluates `requires`, `penetrance` or `sex_limited` yet: no file sets them.
  `gene.effects` is handed over as the file has it (one file, hmga2, has one).

## What shows, exactly

`outcomes` looks at the loci of the genotype it is given, in id order. `P` is a locus's
phenotype on this horse (with `context` the whole genotype).

1. **Pigment state.** Eumelanin starts `whole`. Any `P` with an `acts_on` entry
   `removes` on `eumelanin` or `both` makes it `absent`. Then, unless it is absent, any
   entry `restricts` on `eumelanin` sets it to that entry's `where` (`points`).
   Pheomelanin is `whole` where eumelanin is `absent`, `body` where it is `points`,
   `absent` where it is `whole`; and `absent` if any entry `removes` it.
2. **State of each locus.**
   - `P` has `changes_coat` false: `absent`, unless the locus has an `interactions`
     table and the plain `genotypes` row gives a different phenotype with `changes_coat`
     true. Then `carried` is that row's phenotype, the state is `present_not_showing`,
     and `hidden_by` is `locus.phenotype` for each locus of `depends_on` in the genotype.
   - `P` has `changes_coat` true and no `acts_on`: it shows.
   - `P` has `acts_on`: it shows if any entry does. A `removes` entry always shows. A
     `restricts` entry shows if eumelanin is not `absent`. Any other entry shows if one of
     its pigments (`both` is the two) is somewhere in its `where` (default `whole`):
     `whole` is body, legs and long hair; `body` is body; `points` is legs and long hair;
     `hair_only` is long hair. If none shows the state is `present_not_showing` and
     `hidden_by` lists, in locus id order, every other locus's outcome that has a
     `removes` or `restricts` entry on a pigment this outcome acts on.
3. **Masks**, for every locus whose state is not `absent`, taking the loci that mask in
   id order: another locus's `P` with `masks` covers this locus if `what` is
   `"coat_colour"` and this locus has `affects_coat` true, or `what` lists this locus.
   A `progressive` mask is skipped for a `newborn`, and where this locus's own `P` masks
   from `birth`. A mask that covers is added to `hidden_by`; unless its `complete` is
   false, the state becomes `present_not_showing`.

`colour_name` uses the same working, with two differences that let a grey or white horse
keep the colour it was born: "showing" means step 2 said it shows, before step 3; and
"present" means the locus's `phenotype` or `carried` is that one. The first `base` rule
whose `when` all holds gives the term. Then every `rewrites` rule that holds, in order,
replaces the term. Each `showing` or `present` reference of a matched base rule or
rewrite is *named*; an `unnamed` item holds if its outcome shows and is not named. Then
every `additions` rule that holds adds its term, once. The text is the term's text and
the added terms' texts joined by single spaces. The first `overrides` rule that holds
returns its `text` with `{name}` replaced by that text. No base rule matching gives nothing.

## Tables, exactly

- A table with only `alleles`: for alleles `a1 … an` in the table's order, the pairs are
  `(ai, aj)` for `i ≤ j`, in the order `i` then `j`, with percent `f(ai) * f(ai) * 100`
  for a pair of one allele and `2 * f(ai) * f(aj) * 100` for a pair of two, multiplied
  left to right. On an x-linked locus the pairs `(ai, null)` follow, with percent
  `f(ai) * 100`; a mare draws from the pairs without null and a stallion from those with.
  A y-linked locus has the `(ai, null)` pairs only.
- A table with only `genotypes` (in a gene file): the total is every pair's percent
  added once for each of its copies that is not null, in file order. Each allele of the
  locus, in the locus's allele order, that occurs in the table gets the sum of the
  percents of its occurrences, divided by the total. A breed pool's allele frequencies
  are not worked out.

## Sampling, exactly

Two ports give the same horse only when they are given the same random numbers. Each
port's own default source is different (Python's `random`, Java's `java.util.Random`, a
`std::mt19937` in C++, a splitmix64 with a fixed seed in C; Rust has no default and always
takes yours), and most are seeded differently on every run. For a horse that can be
repeated, or that is the same in two languages, pass your own `rng` and feed it the same
sequence of numbers. `rng` gives a number `u` in `[0, 1)`.

- `sample` adds up the table's percents, left to right, into `total`, and returns the
  first row, in file order, at which the running sum of percents is greater than
  `u * total`. A table whose total is 0 gives nothing.
- A *normal step* `z` uses four numbers: `z = (u1 + u2 + u3 + u4 - 2) * 1.7320508075688772`,
  added left to right.
- `start_seed_value`: a `category` is `values[floor(u * n)]`; a `side` is `left` if
  `u < 0.5`, else `right`; a `pattern` is `floor(u * 2147483648)`. A `scalar` or `integer`
  with a `uniform` start is `min + u * (max - min)` (an integer: `min + floor(u * (max - min + 1))`);
  with a `normal` start it is `mean + sd * z`, cut off at the range (an integer is then
  `floor(x + 0.5)`).
- `inherit_seed_value`: a copy with no value gets a start. A `scalar` or `integer` whose
  `drift_sd` is 0 keeps its value and uses no number; otherwise it becomes
  `value + drift_sd * (max - min) * z`, cut off at the range (an integer: `floor(x + 0.5)`).
  A `category`, `side` or `pattern` uses one number `u`: if `u < redraw_chance` it gets a
  start (using more numbers), else it keeps its value.
- `combine_seed_values`: one copy with a value gives that value; two give `a + b`
  (`sum`), `(a + b) / 2` (`mean`; not a whole number even for an `integer`), the larger,
  the smaller, or `a` (`first`: the dam's).

**The order of the draws in `random_horse`:**

1. The strain, only if the breed has strains and none was named, using the strains'
   `share`s as `sample` does; shares that add to 0 leave no strain.
2. The sex locus, only if no `sex` was given: one pair from its table.
3. One pair per locus in use, in id order, the sex locus left out. A locus with no table,
   or with an empty one, uses no number and gets the wild-type pair. Rows naming an
   invalid or deprecated allele are left out first; on a sex-linked locus a mare draws
   from the rows without the missing copy and a stallion from the rows with it.
4. The seed values: loci in id order; within a locus the seed values in id order; for
   each, the first copy of the pair and then the second, where that copy's allele is in
   the seed value's `on`.

`db.horse` uses only step 4.

**The order of the draws in `db.cross`:**

1. The sex locus: one number for the dam's copy, one for the sire's (`u < 0.5` is the
   first copy of the pair, else the second). An X and a Y is a colt.
2. The loci in use, in id order, the sex locus left out. A locus that is linked to
   others is handled when the first of its group comes up, with the whole group in id
   order. The group starts as that locus and grows, until nothing more joins, by every
   locus not yet handled whose own `linkage` names a member (the checks make every
   linkage mutual, so this is everything linked directly or by way of another); with `phased` false
   every locus is alone. For a group: first the dam's numbers, one per member, then the
   sire's. The first member's number picks the copy (`u < 0.5` the first). Each later
   member takes the same side as the member before it, and changes side if
   `u * 100 < separation` with that member (50 where the two list no linkage).
   On a sex-linked locus the numbers are still drawn; the sire's one copy goes to his
   daughters (x-linked) or his sons (y-linked), and the other sex gets the missing copy.
   The foal's pair is (copy from the dam, copy from the sire).
3. With `survival` only: each locus in id order whose pair has a `survival` (a range
   counts as its middle) uses one number; `u >= survival` loses the foal and stops.
4. The seed values, in the order of step 4 above: the dam's copy and then the sire's.
   Each takes the value of the parent's copy that was passed (`inherit_seed_value`).

## Conformance

Every port has a program that prints the same report; if two ports print different
reports, one of them is wrong. `python check.py` (in this folder) builds and runs each
port it finds a compiler for and compares them with the Python one, section by section.
A section a port does not print is listed as missing; with `--complete` that is a
failure too. It also checks the Python reader's colour names against the names expected
in [test-horses.json](test-horses.json).

The report is in sections, each starting with a line `== <name>`; `\n` line ends, UTF-8.
A missing copy is printed `-`. Numbers marked `%.6f` and `%.4f` are fixed-point with that
many decimals, rounded half to even on the exact binary value (as C's `printf` does).
The random source of the report is `state = (state * 1103515245 + 12345) mod 2147483648`,
`u = state / 2147483648`, starting from the test's `seed`.

```
== core
gene <id> <inheritance> <evidence> alleles=<count>
  outcome <a>/<b> -> <phenotype id or -> [<condition ids, comma-separated>] viable=<true|false>
  with <locus>=<a>/<b>,<locus>=<a>/<b> : <a>/<b> -> <phenotype id>
  cross <a>/<b> x <a>/<b>
    <a>/<b> <probability %.6f> <phenotype id or ->
breed <id> strains=<count> format=<n> reviewed=<true|false> country_code=<code|code or ->
  horse <mare|stallion> strain=<name or ->
    <locus> <a>/<b> <phenotype id or ->
== fields
locus <id> format=<n> retired=<true|false> dosage=<word or -> aliases=<a|b or -> position=<assembly>:<chromosome>:<start>-<end, or start again> or - replaces=<ids or -> linkage=<with>:<percent %.4f>:<evidence>,... or - seeds=<id>:<kind>,... or - effects=<count>
  allele <id> aliases=<a|b or -> composed_of=<a+b or -> deprecated=<true|false>
== frequencies
table <locus> | <population> | stored=<genotypes|alleles|both> derived=<word or ->
  allele <id> <frequency %.6f>
  genotype <a>/<b> <percent %.6f>
== find
find <name> -> <locus>:locus,<locus>/<allele>:allele,... or -
== horses
horse <test id> sex=<mare|stallion>
  pigment eumelanin=<word> pheomelanin=<word>
  <locus> <a>/<b> <phenotype id> <state> carried=<phenotype id> hidden_by=<locus.phenotype,... or ->
  newborn <locus> <state> hidden_by=<... or ->
  name <colour name or ->
== random
random <test id> sex=<mare|stallion> strain=<name or ->
  <locus> <a>/<b>
  seed <locus> <seed value id> <dam copy's value or -> <sire copy's value or -> combined=<value>
== cross
cross <test id> sex=<mare|stallion> nonviable=<loci or ->
  dam <locus> <a>/<b>
  sire <locus> <a>/<b>
  foal <locus> <a>/<b>
  seed ...
== famous
famous <id> format=<n> layer=<word> confidence=<word> reviewed=<true|false> sex=<mare|stallion> gelding=<true|false> breed=<id or -> work=<medium or -> dam=<horse id or -> sire=<horse id or -> tested_by=<ids, comma-separated, or -> citations=<count>
  <locus> <a>/<b> <basis>/<basis>
  name <colour name or ->
```

- **core.** Every locus in id order, retired ones included. One `outcome` line for each
  row of `genotypes` and then of `nonviable_genotypes`, in file order, looked up with the
  two alleles swapped (to prove order does not matter) and printed as the file writes
  the pair. One `with` line per row of `interactions.table`, in file order, looked up
  with that row's `with` as the context; the `with` pairs are printed as the file writes
  them, in the file's key order. The cross: the dam is the first pair in `genotypes`
  that a mare can have, the sire the last pair a stallion can have (on a locus that is
  not sex-linked, any pair), each taken from the heterozygous pairs if there are any.
  Children in the order dam allele 1 with sire allele 1, 1 with 2, 2 with 1, 2 with 2, a
  pair already listed adding its chance to the first listing, printed as the file writes
  the pair. Then the breeds in id order: for the first three a mare and then a stallion,
  for the rest a mare; each is `random_horse` with that sex, no strain named and an
  `rng` that always gives 0.5, every locus in id order, with the phenotype from `outcomes`.
- **fields.** Every locus in id order, retired ones included. An `allele` line only for
  an allele that has aliases, `composed_of` or `deprecated`. Seed values in id order.
- **frequencies.** Every table of every locus, in id and file order: every allele
  frequency, then every pair, stored or worked out.
- The last four sections are printed only if `apis/test-horses.json` is there (under the
  root given), and follow its lists in order.
  - **find**: each name of `find`.
  - **horses**: each of `horses`, its `genotype` made whole with `complete`. One line
    for each locus whose state is not `absent`, in id order; a `newborn` line for each
    locus whose state differs for a newborn; a seed value is not printed here.
  - **random**: each of `random`: `random_horse(breed, sex, strain, rng)` with the
    report's random source started from `seed`; every locus, then the seed values in
    locus and seed id order. A value is `%.6f` for a scalar (and for the mean of two
    integers), a whole number for an integer or a pattern, the word for a category or side.
  - **cross**: each of `crosses`. One random source started from `seed` makes the dam
    (`db.horse` of the test horse named, as a mare), then the sire (as a stallion), then
    the foal (`db.cross`, `phased` as given, default true). The `dam`, `sire` and `foal`
    lines are the loci of `show`, in that order; then the foal's seed values.
- **famous**: printed only if `horses/` holds a record. Every record in id order: its
  loci in id order with the two basis words, then the colour name of
  `complete(genotype, sex)`.
