# Open Equine Genetics for Rust

A small reader for the `genes/`, `breeds/`, `names/` and `horses/` JSON files. One library crate,
`open-equine-genetics`. It needs two crates from crates.io: `serde` with its `derive`
feature, and `serde_json` with its `preserve_order` feature (which brings in `indexmap`),
plus what those two depend on; Cargo fetches them all. The calls are the same as in
every port; [../README.md](../README.md) describes them and the sampling rule.

## Depend on it

Point a path dependency at this folder, or copy the folder into your project:

```toml
[dependencies]
open-equine-genetics = { path = "path/to/open-equine-genetics/apis/rust" }
```

## Run the example

From this folder: `cargo run --example example -- ../..` (the argument is the repository
root). `cargo run --example conformance -- ../..` prints the conformance report.

## The main calls

```rust
use open_equine_genetics::{pair, sample, Database, Sex, SplitMix64};

let db = Database::load("path/to/open-equine-genetics")?;
let extension = db.gene("extension").unwrap();
let o = extension.outcome("E", "e", None).unwrap();       // phenotype, conditions, viable
let foals = extension.cross(&pair("E", "e"), &pair("e", "e"));

let mut rng = SplitMix64::new(42);                         // or any FnMut() -> f64 in [0, 1)
let table = db.genotype_table("extension", Some("arabian"), None).unwrap();
let drawn = sample(table, &mut || rng.next_f64());
let mare = db.random_horse(Some("arabian"), Some(Sex::Mare), None, &mut || rng.next_f64());
let sire = db.random_horse(Some("arabian"), Some(Sex::Stallion), None, &mut || rng.next_f64());
let outcomes = db.outcomes(&mare.genotype, false);        // locus -> Option<Outcome>, with state and hidden_by
let colour = db.colour_name(&mare.genotype, "en");        // Option<String>
let foal = db.cross(&mare, &sire, &mut || rng.next_f64(), true, false);
let values = db.seed_values(&foal.horse);                 // locus -> seed value id -> value
```

A pair is `(Option<String>, Option<String>)`; `None` is the missing copy on a sex-linked
locus (`pair("Brn", None::<&str>)`). Anything else that may be missing comes back as an
`Option` too. Genes and breeds are kept in `BTreeMap`s, so they iterate in id order:
`db.genes` holds the loci in use, `db.retired` the retired ones, `db.all_genes` both.
There is no default random source: every call that draws takes yours.
