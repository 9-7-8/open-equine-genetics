# Open Equine Genetics

Real horse genetics as plain JSON, for any game, app or study that wants it: 66 loci
(coat colour, white patterns, size, health), 121 natural breeds and 270 famous horses
with their genes worked out. One file per gene, one file per breed, one file per horse. Any language with a JSON parser can read it, and there are ready-made
readers for five.

## Start here

**1. Get the data.** Clone or download this repository. Everything you need is in
`genes/` and `breeds/`.

**2. Pick a reader**, or read the JSON yourself. Each reader in [apis/](apis/) is a single
file (or one small crate) to copy into your project, and they all have the same calls:

| Language | Reader | Needs |
| --- | --- | --- |
| Python | [apis/python/](apis/python/) | nothing beyond Python 3.8 |
| Java | [apis/java/](apis/java/) | nothing beyond Java 17 |
| Rust | [apis/rust/](apis/rust/) | `serde` (with `derive`) and `serde_json` (with `preserve_order`) |
| C++ | [apis/cpp/](apis/cpp/) | nothing beyond C++17 (one header) |
| C | [apis/c/](apis/c/) | nothing beyond C99 |

**3. Ask it things.** In Python:

```python
from open_equine_genetics import Database, MARE

db = Database.load("path/to/open-equine-genetics")

db.gene("extension").outcome("e", "e").phenotype.name        # "Chestnut"

for foal in db.gene("extension").cross(("E", "e"), ("E", "e")):
    print(foal.alleles, foal.probability)                    # E/E 0.25, E/e 0.5, e/e 0.25

horse = db.random_horse("arabian", MARE)                     # a pair at every locus
for locus, o in db.outcomes(horse.genotype).items():
    if o.phenotype.changes_coat:
        print(locus, o.phenotype.name)                       # agouti Bay, grey Fast grey, ...
```

The other languages do the same with their own spelling; [apis/README.md](apis/README.md)
lists every call. A random horse is the same in two readers, or on two runs, only if you
pass your own random source: each reader's default one is different.

## How far to trust it

**Nothing here has been audited yet.** It is being checked locus by locus against UC
Davis Veterinary Genetics Laboratory, OMIA and the primary papers. Every entry says how far to trust it, in one of three words:

| Word | Meaning |
| --- | --- |
| `published` | A cited source says so. On a locus: the locus is real and identified. |
| `estimated` | A number of ours for something real. **Many frequencies, and every breed pool, are estimates**, not measurements. |
| `abstracted` | A stand-in of ours for something real that is polygenic or not understood (height, sooty, flaxen). Its alleles are invented. It is not a real gene. |

Each allele also carries a `quality`: `verified`, `unverified`, `abstracted`, or
`invalid` (kept on purpose so a discredited allele is not added back; never make horses
with it). Each citation says whether a maintainer has `verified` it. Today almost nothing
is verified.

What is known to be wrong or unproven is listed in
[knowledge/known-issues.txt](knowledge/known-issues.txt).

## Versions

A version is a git tag. `v0.1.0` is the baseline: the data as it stood before the file
format's first review; every file since is gene format 3 or breed format 2, which
`v0.1.0` does not hold. Until `v1.0.0` the format may still change; pin a tag or a commit,
and move to a newer one deliberately. The first number changes when an id or the meaning
of a field changes, the second when loci, alleles, breeds or fields are added, the third
for corrections.

## Abstracted genes

Some traits clearly run in families, so they are inherited, but nobody knows how: no gene
has been found, or the few genes found explain only part of it. The dished face of the
Arabian, the curly coat and the inward-curving ears of the Marwari are examples. A game
that breeds horses still has to pass these traits from parents to foals, and it cannot
wait until the science is settled.

An abstracted locus does that job. It is a made-up gene, inherited the way a real one
would be, so a trait can be bred, kept or lost across generations. Its alleles are
invented, and how strongly they act is chosen to look right, not measured. It says what
real trait it stands for and makes no claim about the mechanism behind it.

So an abstracted locus:

- is marked `"evidence": "abstracted"`, and every one of its alleles has
  `"quality": "abstracted"`, or `"invalid"` for a colour no horse has (red or
  chaos eyes, kept so stored data still lines up);
- has a `null` symbol and no chromosome, because there is no real locus to point to;
  some cite what research there is on the trait (flaxen, sooty, shade and others);
- often stands for many genes at once (height, speed, sooty) or for a cause nobody has
  found yet (flaxen, rabicano, manchado).

The data has 26 today, among them height, speed, jumping, draft power, flaxen, sooty,
pangaré, markings, rabicano and eye colour. None of them is a real gene. Don't present
one as a gene, and don't use one for anything about a real horse.

## What is in a gene file

[genes/extension.json](genes/extension.json) is the simplest one. In short:

```jsonc
{
  "id": "extension", "symbol": "MC1R", "chromosome": "3",
  "evidence": "published", "inheritance": "autosomal",
  "alleles":    [ { "id": "E", "wild_type": true, "quality": "unverified" }, { "id": "e", ... } ],
  "phenotypes": [ { "id": "chestnut", "name": "Chestnut", "changes_coat": true, ... } ],
  "genotypes":  [ { "alleles": ["e", "e"], "phenotype": "chestnut" }, ... ],   // every possible pair, once
  "nonviable_genotypes": [ ... ],      // pairs no living horse has
  "conditions": [ ... ],               // health conditions, each with a severity
  "interactions": { ... },             // where the outcome depends on other loci
  "frequencies": [ { "population": "general population", "evidence": "estimated", "genotypes": [ ... ] } ],
  "citations":  [ { "source": "ucdavis-vgl", "url": "...", "verified": false } ]
}
```

A breed file ([breeds/arabian.json](breeds/arabian.json)) holds the breed's gene pools in
the same shape as a frequency table, and optional strains whose pools replace the
breed's at some loci. Every field is described in [knowledge/format.txt](knowledge/format.txt).

A famous horse ([horses/seabiscuit.json](horses/seabiscuit.json)) lists only the loci that
differ from the wild type, each with a `basis` saying how each copy is known (`tested`,
`family`, `shown`, `breed` or `assumed`), and a `confidence` of `high`, `medium` or `low`
for the record as a whole. Most of these horses lived before colour tests, so read the
basis before trusting a copy: an `assumed` one is a guess you may change.

Allele ids and their order are permanent: new alleles are appended, never renamed,
reordered or removed, so a horse you save today still reads tomorrow.

## What is where

| Path | What it is |
| --- | --- |
| `genes/` | 66 loci in use, one JSON file each: 43 published, 23 abstracted. Eight retired loci keep their files so that old data can be read. |
| `names/` | Whole-horse colour names ("buckskin", "grey (born bay)") as rules over what shows on a horse. |
| `breeds/` | 121 natural breeds, one JSON file each: gene pools and estimated 1-10 scores. |
| `horses/` | 270 famous horses (Seabiscuit, Black Beauty, Spirit, American Pharoah, ...), one JSON file each: a genotype ready to use, how each gene copy is known, and a confidence. In three layers: `tested` (a published DNA test of that horse; 3), `appearance` (a real horse whose colour is recorded; 252) and `fictional` (books, films and games; 15). None has been reviewed by the maintainer yet. |
| `apis/` | Readers in Python, Java, Rust, C++ and C, with examples. |
| `knowledge/format.txt` | The file format, field by field, and the rules a change must keep. |
| `knowledge/known-issues.txt` | What is known to be wrong, unproven or still being researched. |
| `knowledge/science/` | A science note per gene. A secondary source. |
| `knowledge/` | Everything else a maintainer needs; start at `knowledge/START-HERE.txt`. |
| `schema/` | The shape of a gene, breed, names and horse file as JSON Schema (draft 2020-12), for validating in any language. |
| `tools/` | The checks, each `node tools/<name>` (Node 22+, no packages): `validate.mjs` (the rules of the format), `check-schema.mjs` (every file against its schema), `check-ids.mjs` (no id removed, renamed or reordered since a tagged version). They run on every push and pull request. |

## Licence

GPL 3 or later (`GPL-3.0-or-later`). See [LICENSE](LICENSE). To send a correction or an
addition, read [CONTRIBUTING.md](CONTRIBUTING.md).
