//! Open Equine Genetics: a small reader for the genes/, breeds/, names/ and horses/ JSON files.
//!
//! ```no_run
//! use open_equine_genetics::Database;
//! let db = Database::load("path/to/open-equine-genetics").unwrap();
//! let e = db.gene("extension").unwrap().outcome("E", "e", None).unwrap();
//! println!("{}", e.phenotype.unwrap().name); // "Wild type"
//! ```
//!
//! It reads gene formats 2 and 3 side by side. The API is the same in every language in
//! apis/; apis/README.md describes it.

use serde::Deserialize;
use serde_json::Value;
use std::collections::BTreeMap;
use std::error::Error;
use std::fmt;
use std::fs;
use std::path::Path;

/// Two allele ids. Order within a pair carries no meaning for an outcome; where it
/// matters (linked loci, seed values) a pair is (copy from the dam, copy from the sire).
/// None is the missing copy on a sex-linked locus.
pub type Pair = (Option<String>, Option<String>);

/// Locus id -> pair.
pub type Genotype = BTreeMap<String, Pair>;

/// Locus id -> seed value id -> [value on the dam's copy, value on the sire's copy];
/// None where a copy carries none.
pub type Seeds = BTreeMap<String, BTreeMap<String, [Option<Seed>; 2]>>;

pub const GENERAL_POPULATION: &str = "general population";
const SQRT3: f64 = 1.7320508075688772;

/// A pair from two allele ids; pass `None::<&str>` for the missing copy.
pub fn pair<'s>(a: impl Into<Option<&'s str>>, b: impl Into<Option<&'s str>>) -> Pair {
    (a.into().map(str::to_string), b.into().map(str::to_string))
}

/// True if two allele pairs are the same pair, in either order.
pub fn same_pair(x: &Pair, y: &Pair) -> bool {
    let (x0, x1) = (x.0.as_deref().unwrap_or(""), x.1.as_deref().unwrap_or(""));
    let (y0, y1) = (y.0.as_deref().unwrap_or(""), y.1.as_deref().unwrap_or(""));
    (x0 == y0 && x1 == y1) || (x0 == y1 && x1 == y0)
}

fn holds_allele(p: &Pair, id: &str) -> bool {
    p.0.as_deref() == Some(id) || p.1.as_deref() == Some(id)
}

fn has_missing(p: &Pair) -> bool {
    p.0.is_none() || p.1.is_none()
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Sex {
    Mare,
    Stallion,
}

impl Sex {
    pub fn as_str(self) -> &'static str {
        match self {
            Sex::Mare => "mare",
            Sex::Stallion => "stallion",
        }
    }
}

impl fmt::Display for Sex {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        f.write_str(self.as_str())
    }
}

/// Whether an outcome can be seen on the horse.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum State {
    Absent,
    PresentNotShowing,
    Showing,
}

impl State {
    pub fn as_str(self) -> &'static str {
        match self {
            State::Absent => "absent",
            State::PresentNotShowing => "present_not_showing",
            State::Showing => "showing",
        }
    }
}

impl fmt::Display for State {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        f.write_str(self.as_str())
    }
}

#[derive(Debug, Clone, Deserialize)]
pub struct Allele {
    pub id: String,
    pub name: String,
    pub wild_type: bool,
    /// "verified", "unverified", "abstracted", "invalid"; None on a placeholder
    pub quality: Option<String>,
    /// set only on the old stand-in "Y" of an x-linked locus
    pub placeholder: Option<String>,
    #[serde(default)]
    pub aliases: Vec<String>,
    /// this id is one copy carrying these variants
    #[serde(default)]
    pub composed_of: Vec<String>,
    /// kept as an id, never written into new data
    #[serde(default)]
    pub deprecated: bool,
}

/// One thing a phenotype does to pigment (format 3).
#[derive(Debug, Clone, Deserialize)]
pub struct ActsOn {
    /// "eumelanin", "pheomelanin" or "both"
    pub pigment: String,
    /// "removes", "restricts", "dilutes", "depigments", "marks", ...
    pub action: String,
    /// "whole", "body", "points" or "hair_only"; None means whole
    #[serde(rename = "where")]
    pub region: Option<String>,
    pub degree: Option<String>,
    pub extent: Option<String>,
    pub onset: Option<String>,
}

/// What a mask covers: "coat_colour", or a list of locus ids.
#[derive(Debug, Clone, Deserialize)]
#[serde(untagged)]
pub enum MaskWhat {
    One(String),
    Loci(Vec<String>),
}

/// What a phenotype hides on the rest of the horse (format 3).
#[derive(Debug, Clone, Deserialize)]
pub struct Mask {
    pub what: MaskWhat,
    /// "birth" or "progressive"
    pub onset: String,
    /// false: what it covers can still be seen in part
    #[serde(default = "yes")]
    pub complete: bool,
}

#[derive(Debug, Clone, Deserialize)]
pub struct Phenotype {
    pub id: String,
    pub name: String,
    pub description: String,
    pub changes_coat: bool,
    #[serde(default = "yes")]
    pub documented: bool,
    #[serde(default)]
    pub acts_on: Vec<ActsOn>,
    pub masks: Option<Mask>,
}

fn yes() -> bool {
    true
}

#[derive(Debug, Clone, Deserialize)]
pub struct Condition {
    pub id: String,
    pub name: String,
    pub description: String,
    /// "informational", "impairing", "lethal_in_early_life", "lethal_at_birth", "lethal_at_conception"
    pub severity: String,
}

#[derive(Debug, Clone, Deserialize)]
pub struct GenotypeShare {
    pub alleles: Pair,
    pub percent: f64,
}

#[derive(Debug, Clone, Deserialize)]
pub struct AlleleShare {
    pub allele: String,
    /// 0 to 1
    pub frequency: f64,
}

/// A frequency table (in a gene file) or a gene pool (in a breed file).
///
/// genotypes and alleles are both always filled: the one the file does not store is
/// worked out from the other. stored says which the file holds.
#[derive(Debug, Clone, Deserialize)]
pub struct GenotypeTable {
    #[serde(default)]
    pub locus: String,
    /// who a gene file's table describes; None on a breed pool
    #[serde(default)]
    pub population: Option<String>,
    /// "published" or "estimated"
    pub evidence: String,
    #[serde(default)]
    pub genotypes: Vec<GenotypeShare>,
    #[serde(default)]
    pub alleles: Vec<AlleleShare>,
    /// "genotypes", "alleles" or "both"
    #[serde(skip)]
    pub stored: String,
    #[serde(default)]
    pub derived: Option<String>,
}

impl GenotypeTable {
    /// Fills the side the file does not store.
    fn finish(&mut self, allele_order: &[String], inheritance: &str) {
        let (pairs, alleles) = (!self.genotypes.is_empty(), !self.alleles.is_empty());
        self.stored = if pairs && alleles { "both" } else if alleles { "alleles" } else { "genotypes" }.to_string();
        if !pairs {
            // Random mating: a pair of one allele is its frequency squared, a pair of two is twice the product.
            for (i, a) in self.alleles.iter().enumerate() {
                for (j, b) in self.alleles.iter().enumerate().skip(i) {
                    let percent = if i == j {
                        a.frequency * a.frequency * 100.0
                    } else {
                        2.0 * a.frequency * b.frequency * 100.0
                    };
                    if inheritance != "y_linked" {
                        self.genotypes.push(GenotypeShare {
                            alleles: (Some(a.allele.clone()), Some(b.allele.clone())),
                            percent,
                        });
                    }
                }
            }
            if inheritance == "x_linked" || inheritance == "y_linked" {
                for a in &self.alleles {
                    self.genotypes.push(GenotypeShare { alleles: (Some(a.allele.clone()), None), percent: a.frequency * 100.0 });
                }
            }
        } else if !alleles {
            // Counted: each copy of an allele in a pair counts the pair's percent once.
            let mut total = 0.0;
            for g in &self.genotypes {
                for a in [&g.alleles.0, &g.alleles.1] {
                    if a.is_some() {
                        total += g.percent;
                    }
                }
            }
            for allele in allele_order {
                let (mut count, mut seen) = (0.0, false);
                for g in &self.genotypes {
                    for a in [&g.alleles.0, &g.alleles.1] {
                        if a.as_deref() == Some(allele.as_str()) {
                            count += g.percent;
                            seen = true;
                        }
                    }
                }
                if seen && total > 0.0 {
                    self.alleles.push(AlleleShare { allele: allele.clone(), frequency: count / total });
                }
            }
        }
    }
}

#[derive(Debug, Clone, Deserialize)]
pub struct Citation {
    pub source: String,
    pub label: String,
    pub url: String,
    pub verified: bool,
    pub id: Option<String>,
}

/// The chance that a horse with a pair lives: one number, or a range.
#[derive(Debug, Clone, Deserialize)]
#[serde(untagged)]
pub enum Survival {
    Chance(f64),
    Range([f64; 2]),
}

impl Survival {
    /// The chance; a range counts as its middle.
    pub fn chance(&self) -> f64 {
        match self {
            Survival::Chance(c) => *c,
            Survival::Range(r) => (r[0] + r[1]) / 2.0,
        }
    }
}

/// One row of a gene file's "genotypes" or "nonviable_genotypes".
#[derive(Debug, Clone, Deserialize)]
pub struct GenotypeRow {
    pub alleles: Pair,
    pub phenotype: Option<String>,
    #[serde(default)]
    pub conditions: Vec<String>,
    pub survival: Option<Survival>,
}

#[derive(Debug, Clone, Deserialize)]
pub struct Interactions {
    pub depends_on: Vec<String>,
    pub table: Vec<InteractionRow>,
}

#[derive(Debug, Clone, Deserialize)]
pub struct InteractionRow {
    pub alleles: Pair,
    /// the pairs at the other loci, in the file's key order
    #[serde(deserialize_with = "ordered_pairs")]
    pub with: Vec<(String, Pair)>,
    pub phenotype: String,
}

fn ordered_pairs<'de, D: serde::Deserializer<'de>>(d: D) -> Result<Vec<(String, Pair)>, D::Error> {
    let map = serde_json::Map::<String, Value>::deserialize(d)?;
    map.into_iter()
        .map(|(k, v)| Ok((k, serde_json::from_value(v).map_err(serde::de::Error::custom)?)))
        .collect()
}

/// Where a locus lies (format 3).
#[derive(Debug, Clone, Deserialize)]
pub struct Position {
    pub assembly: String,
    pub chromosome: String,
    pub start: u64,
    pub end: Option<u64>,
    pub note: Option<String>,
}

#[derive(Debug, Clone, Deserialize)]
pub struct Separation {
    /// how often the two loci are split when a copy is passed on, in per cent
    pub percent: f64,
    pub evidence: String,
    pub basis: Option<String>,
}

/// A locus this one is inherited together with (format 3).
#[derive(Debug, Clone, Deserialize)]
pub struct Linkage {
    pub with: String,
    pub separation: Separation,
    pub note: Option<String>,
}

/// Set on a locus that is no longer in use.
#[derive(Debug, Clone, Deserialize)]
pub struct Retired {
    pub since: Option<String>,
    #[serde(default)]
    pub replaced_by: Vec<String>,
    pub note: Option<String>,
}

#[derive(Debug, Clone, Default, Deserialize)]
pub struct SeedStart {
    /// "uniform" or "normal"
    #[serde(default)]
    pub shape: String,
    #[serde(default)]
    pub mean: f64,
    #[serde(default)]
    pub sd: f64,
}

#[derive(Debug, Clone, Default, Deserialize)]
pub struct SeedInherit {
    /// scalar and integer: the spread of the change at each passing-on, as a share of the range
    #[serde(default)]
    pub drift_sd: f64,
    /// category, side and pattern: the chance of a new start at each passing-on
    #[serde(default)]
    pub redraw_chance: f64,
}

/// A seed value of a locus (format 3): a number of the model's own, carried by one copy
/// of an allele in one horse. Nothing measured corresponds to it.
#[derive(Debug, Clone, Deserialize)]
pub struct SeedValue {
    pub id: String,
    #[serde(default)]
    pub name: String,
    #[serde(default)]
    pub description: String,
    /// "scalar", "integer", "category", "side" or "pattern"
    pub kind: String,
    /// the alleles whose copies carry it
    #[serde(default)]
    pub on: Vec<String>,
    /// scalar and integer: the smallest and the largest value
    pub range: Option<(f64, f64)>,
    /// category: the words to choose from
    #[serde(default)]
    pub values: Vec<String>,
    pub unit: Option<String>,
    #[serde(default)]
    pub start: SeedStart,
    #[serde(default)]
    pub inherit: SeedInherit,
    /// "sum", "mean", "max", "min" or "first"
    #[serde(default)]
    pub combine: String,
}

/// The value of one seed value on one copy, or of a horse's two copies combined.
#[derive(Debug, Clone, PartialEq)]
pub enum Seed {
    /// a scalar
    Scalar(f64),
    /// an integer or a pattern
    Integer(i64),
    /// a category or a side
    Word(String),
}

impl Seed {
    /// The value as a number; 0 for a word.
    pub fn as_f64(&self) -> f64 {
        match self {
            Seed::Scalar(x) => *x,
            Seed::Integer(n) => *n as f64,
            Seed::Word(_) => 0.0,
        }
    }
}

impl fmt::Display for Seed {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        match self {
            Seed::Scalar(x) => write!(f, "{x}"),
            Seed::Integer(n) => write!(f, "{n}"),
            Seed::Word(w) => f.write_str(w),
        }
    }
}

/// What one allele pair at one locus does to a horse.
#[derive(Debug, Clone)]
pub struct Outcome<'a> {
    /// as the gene file writes the pair
    pub alleles: Pair,
    /// None only for a nonviable pair with no phenotype given
    pub phenotype: Option<&'a Phenotype>,
    pub conditions: Vec<&'a Condition>,
    /// false: no living horse has this pair
    pub viable: bool,
    /// Filled by Database::outcomes, which sees the whole horse.
    pub state: State,
    /// "<locus>.<phenotype>" of what hides it
    pub hidden_by: Vec<String>,
    /// the outcome that is there; differs from phenotype only when another locus hides it
    pub carried: Option<&'a Phenotype>,
}

#[derive(Debug, Clone)]
pub struct Offspring<'a> {
    pub alleles: Pair,
    /// 0 to 1
    pub probability: f64,
    /// None only if the pair is not in the gene file
    pub outcome: Option<Outcome<'a>>,
}

/// One hit of Database::find.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Match {
    /// "locus" or "allele"
    pub kind: String,
    pub locus: String,
    pub allele: Option<String>,
}

/// Which pigment is where on a horse, before any dilution or white.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PigmentState {
    /// "absent", "points" or "whole"
    pub eumelanin: String,
    /// "whole", "body" or "absent" (not seen)
    pub pheomelanin: String,
}

#[derive(Debug, Clone, Deserialize)]
pub struct Gene {
    pub id: String,
    pub name: String,
    pub symbol: Option<String>,
    pub chromosome: Option<String>,
    /// "published" or "abstracted" (an abstracted locus is not a real gene)
    pub evidence: String,
    pub summary: String,
    /// "autosomal", "x_linked", "y_linked", "sex_determining"
    pub inheritance: String,
    /// changes the hair coat
    pub affects_coat: bool,
    /// changes how the eye looks; false where not given
    #[serde(default)]
    pub affects_eye: bool,
    pub alleles: Vec<Allele>,
    pub phenotypes: Vec<Phenotype>,
    #[serde(default)]
    pub conditions: Vec<Condition>,
    pub genotypes: Vec<GenotypeRow>,
    #[serde(default)]
    pub nonviable_genotypes: Vec<GenotypeRow>,
    pub interactions: Option<Interactions>,
    pub frequencies: Vec<GenotypeTable>,
    #[serde(default)]
    pub citations: Vec<Citation>,
    /// 2 or 3
    pub format: i64,
    #[serde(default)]
    pub aliases: Vec<String>,
    pub position: Option<Position>,
    #[serde(default)]
    pub linkage: Vec<Linkage>,
    pub dosage: Option<String>,
    #[serde(default)]
    pub effects: Vec<Value>,
    /// sorted by id
    #[serde(default)]
    pub seed_values: Vec<SeedValue>,
    pub retired: Option<Retired>,
    #[serde(default)]
    pub replaces: Vec<String>,
    /// the whole file, for fields this reader does not model
    #[serde(skip)]
    pub raw: Value,
}

impl Gene {
    pub fn allele(&self, id: &str) -> Option<&Allele> {
        self.alleles.iter().find(|a| a.id == id)
    }

    pub fn phenotype(&self, id: &str) -> Option<&Phenotype> {
        self.phenotypes.iter().find(|p| p.id == id)
    }

    pub fn condition(&self, id: &str) -> Option<&Condition> {
        self.conditions.iter().find(|c| c.id == id)
    }

    pub fn wild_type(&self) -> &Allele {
        self.alleles.iter().find(|a| a.wild_type).expect("a locus has a wild-type allele")
    }

    pub fn placeholder(&self) -> Option<&Allele> {
        self.alleles.iter().find(|a| a.placeholder.as_deref().is_some_and(|p| !p.is_empty()))
    }

    pub fn sex_linked(&self) -> bool {
        self.inheritance == "x_linked" || self.inheritance == "y_linked"
    }

    /// The pair as format 3 writes it: the old placeholder id is read as the missing copy.
    pub fn pair<'s>(&self, a: impl Into<Option<&'s str>>, b: impl Into<Option<&'s str>>) -> Pair {
        let (a, b) = (a.into(), b.into());
        match self.placeholder() {
            Some(p) if self.format >= 3 => {
                let read = |x: Option<&str>| x.filter(|x| *x != p.id).map(str::to_string);
                (read(a), read(b))
            }
            _ => (a.map(str::to_string), b.map(str::to_string)),
        }
    }

    fn read(&self, p: &Pair) -> Pair {
        self.pair(p.0.as_deref(), p.1.as_deref())
    }

    /// The outcome of the pair a/b, or None if it is not a pair of this locus.
    ///
    /// context maps other locus ids to their pairs. Where this locus depends on others
    /// (its "interactions") and context gives all of them, the interaction table decides
    /// the phenotype; otherwise the result is the outcome with the other loci at wild type.
    pub fn outcome<'s>(
        &self,
        a: impl Into<Option<&'s str>>,
        b: impl Into<Option<&'s str>>,
        context: Option<&Genotype>,
    ) -> Option<Outcome<'_>> {
        self.outcome_of(&pair(a, b), context)
    }

    /// The same, for a pair that is already a Pair.
    pub fn outcome_of(&self, pair: &Pair, context: Option<&Genotype>) -> Option<Outcome<'_>> {
        let pair = self.read(pair);
        if let Some(row) = self.genotypes.iter().find(|r| same_pair(&r.alleles, &pair)) {
            return Some(self.row_outcome(row, true, context));
        }
        self.nonviable_genotypes
            .iter()
            .find(|r| same_pair(&r.alleles, &pair))
            .map(|row| self.row_outcome(row, false, context))
    }

    fn row_outcome(&self, row: &GenotypeRow, viable: bool, context: Option<&Genotype>) -> Outcome<'_> {
        let mut phenotype_id = row.phenotype.as_deref();
        if let (true, Some(interactions), Some(context)) = (viable, &self.interactions, context) {
            if !context.is_empty() && interactions.depends_on.iter().all(|l| context.contains_key(l)) {
                let hit = interactions.table.iter().find(|entry| {
                    same_pair(&entry.alleles, &row.alleles)
                        && entry.with.iter().all(|(locus, p)| context.get(locus).is_some_and(|c| same_pair(p, c)))
                });
                if let Some(entry) = hit {
                    phenotype_id = Some(&entry.phenotype);
                }
            }
        }
        Outcome {
            alleles: row.alleles.clone(),
            phenotype: phenotype_id.filter(|id| !id.is_empty()).and_then(|id| self.phenotype(id)),
            conditions: row.conditions.iter().filter_map(|c| self.condition(c)).collect(),
            viable,
            state: State::Absent,
            hidden_by: Vec::new(),
            carried: None,
        }
    }

    /// Every pair a foal of this dam and sire can get at this locus, with its chance.
    ///
    /// Each parent passes one of its two alleles, each with chance 1/2. On an x-linked
    /// locus the sire's missing copy stands for passing his Y chromosome: those foals
    /// are colts. Nonviable pairs are included, marked by outcome.viable.
    pub fn cross(&self, dam: &Pair, sire: &Pair) -> Vec<Offspring<'_>> {
        let (dam, sire) = (self.read(dam), self.read(sire));
        let mut result: Vec<Offspring> = Vec::new();
        for x in [&dam.0, &dam.1] {
            for y in [&sire.0, &sire.1] {
                let pair = (x.clone(), y.clone());
                if let Some(existing) = result.iter_mut().find(|o| same_pair(&o.alleles, &pair)) {
                    existing.probability += 0.25;
                    continue;
                }
                let outcome = self.outcome_of(&pair, None);
                let alleles = outcome.as_ref().map_or(pair, |o| o.alleles.clone());
                result.push(Offspring { alleles, probability: 0.25, outcome });
            }
        }
        result
    }

    /// One of the locus's frequency tables; None asks for the "general population" one.
    pub fn frequency_table(&self, population: Option<&str>) -> Option<&GenotypeTable> {
        let population = population.unwrap_or(GENERAL_POPULATION);
        self.frequencies.iter().find(|t| t.population.as_deref() == Some(population))
    }

    /// The pairs of a population with their percents: stored, or worked out from the
    /// allele frequencies by random mating.
    pub fn genotype_table(&self, population: Option<&str>) -> Option<&[GenotypeShare]> {
        self.frequency_table(population).map(|t| t.genotypes.as_slice())
    }

    /// The allele frequencies of a population: stored, or counted from the pairs.
    pub fn allele_frequencies(&self, population: Option<&str>) -> Option<&[AlleleShare]> {
        self.frequency_table(population).map(|t| t.alleles.as_slice())
    }

    pub fn seed_value(&self, id: &str) -> Option<&SeedValue> {
        self.seed_values.iter().find(|s| s.id == id)
    }

    /// How often this locus and another are split when a copy is passed on, in per cent. 50 is unlinked.
    pub fn separation(&self, other: &str) -> f64 {
        self.linkage.iter().find(|l| l.with == other).map_or(50.0, |l| l.separation.percent)
    }
}

#[derive(Debug, Clone, Deserialize)]
pub struct Strain {
    pub name: String,
    pub share: f64,
    pub pools: Vec<GenotypeTable>,
}

#[derive(Debug, Clone, Deserialize)]
pub struct Breed {
    pub id: String,
    pub name: String,
    pub country: String,
    pub description: Option<String>,
    /// estimated 1-10 scores, not measurements; evidence is always "abstracted"
    pub scores: Value,
    pub pools: Vec<GenotypeTable>,
    #[serde(default)]
    pub strains: Vec<Strain>,
    #[serde(default)]
    pub citations: Vec<Citation>,
    pub format: i64,
    /// whether the owner has checked this breed file (false in format 1)
    #[serde(default)]
    pub reviewed: bool,
    /// ISO 3166-1 alpha-2; several for a shared origin; empty where the file gives none
    #[serde(skip)]
    pub country_code: Vec<String>,
    #[serde(skip)]
    pub raw: Value,
}

impl Breed {
    pub fn strain(&self, name: &str) -> Option<&Strain> {
        self.strains.iter().find(|s| s.name == name)
    }

    /// The breed's gene pool at a locus: the strain's if it has one there, else the breed's.
    pub fn pool(&self, locus: &str, strain: Option<&str>) -> Option<&GenotypeTable> {
        let s = strain.filter(|s| !s.is_empty()).and_then(|s| self.strain(s));
        s.and_then(|s| s.pools.iter().find(|p| p.locus == locus))
            .or_else(|| self.pools.iter().find(|p| p.locus == locus))
    }
}

/// A parent of a famous horse: its name, and the id of its record in horses/ where it has one.
#[derive(Debug, Clone, Deserialize)]
pub struct Parent {
    pub name: String,
    pub horse: Option<String>,
}

/// The work a fictional horse comes from.
#[derive(Debug, Clone, Deserialize)]
pub struct Work {
    pub title: String,
    pub creator: Option<String>,
    pub year: Option<i64>,
    /// "book", "film", "tv", "game" or "other"
    pub medium: String,
}

/// One record of horses/: a named horse's genotype, how each copy is known, and who it is.
#[derive(Debug, Clone, Deserialize)]
pub struct FamousHorse {
    pub id: String,
    pub name: String,
    /// "tested", "appearance" or "fictional"
    pub layer: String,
    /// whether the owner has checked this record
    pub reviewed: bool,
    /// "high", "medium" or "low": a judgement, not a measurement
    pub confidence: String,
    /// a gelding is a stallion, with gelding true
    #[serde(skip, default = "mare")]
    pub sex: Sex,
    #[serde(default)]
    pub gelding: bool,
    /// locus id -> pair, sorted by locus id; every locus not listed is the wild type
    pub genotype: Genotype,
    /// locus id -> how each copy is known
    pub basis: BTreeMap<String, [String; 2]>,
    #[serde(default)]
    pub citations: Vec<Citation>,
    pub format: i64,
    #[serde(default)]
    pub aliases: Vec<String>,
    pub breed: Option<String>,
    pub work: Option<Work>,
    pub sire: Option<Parent>,
    pub dam: Option<Parent>,
    #[serde(default)]
    pub tested_by: Vec<String>,
    #[serde(skip)]
    pub raw: Value,
}

fn mare() -> Sex {
    Sex::Mare
}

#[derive(Debug, Clone)]
pub struct Horse {
    pub sex: Sex,
    pub breed: Option<String>,
    pub strain: Option<String>,
    /// locus id -> (copy from the dam, copy from the sire), every locus in use
    pub genotype: Genotype,
    pub seeds: Seeds,
}

#[derive(Debug, Clone)]
pub struct Foal {
    pub horse: Horse,
    /// loci at which the foal's pair cannot live
    pub nonviable: Vec<String>,
    /// with survival asked for: the locus whose pair the foal did not survive
    pub lost_at: Option<String>,
}

/// The index drawn from a list of weights, by the sampling rule in apis/README.md.
fn pick(weights: &[f64], rng: &mut impl FnMut() -> f64) -> Option<usize> {
    let total: f64 = weights.iter().fold(0.0, |sum, w| sum + w);
    if total <= 0.0 {
        return None;
    }
    let target = rng() * total;
    let mut running = 0.0;
    for (i, w) in weights.iter().enumerate() {
        running += w;
        if target < running {
            return Some(i);
        }
    }
    Some(weights.len() - 1)
}

/// Draw one pair from a table. rng returns a number in [0, 1).
pub fn sample<'a>(table: &'a GenotypeTable, rng: &mut impl FnMut() -> f64) -> Option<&'a Pair> {
    let weights: Vec<f64> = table.genotypes.iter().map(|g| g.percent).collect();
    pick(&weights, rng).map(|i| &table.genotypes[i].alleles)
}

/// A number with mean 0 and spread 1, from four draws: the same in every port.
fn normal(rng: &mut impl FnMut() -> f64) -> f64 {
    let mut total = rng();
    total += rng();
    total += rng();
    total += rng();
    (total - 2.0) * SQRT3
}

fn cut_off(x: f64, lo: f64, hi: f64) -> f64 {
    let x = if lo > x { lo } else { x };
    if hi < x {
        hi
    } else {
        x
    }
}

/// A new copy's value for one seed value, by its "start".
pub fn start_seed_value(seed: &SeedValue, rng: &mut impl FnMut() -> f64) -> Seed {
    match seed.kind.as_str() {
        "category" => {
            let n = seed.values.len();
            let i = ((rng() * n as f64) as usize).min(n.saturating_sub(1));
            Seed::Word(seed.values.get(i).cloned().unwrap_or_default())
        }
        "side" => Seed::Word(if rng() < 0.5 { "left" } else { "right" }.to_string()),
        "pattern" => Seed::Integer((rng() * 2147483648.0) as i64),
        kind => {
            let (lo, hi) = seed.range.unwrap_or((0.0, 1.0));
            if seed.start.shape == "normal" {
                let x = cut_off(seed.start.mean + seed.start.sd * normal(rng), lo, hi);
                if kind == "integer" {
                    Seed::Integer((x + 0.5).floor() as i64)
                } else {
                    Seed::Scalar(x)
                }
            } else if kind == "integer" {
                Seed::Integer(lo as i64 + ((rng() * (hi - lo + 1.0)) as i64).min((hi - lo) as i64))
            } else {
                Seed::Scalar(lo + rng() * (hi - lo))
            }
        }
    }
}

/// The value a foal's copy gets from a parent's copy that had this value. None: a new start.
pub fn inherit_seed_value(seed: &SeedValue, value: Option<&Seed>, rng: &mut impl FnMut() -> f64) -> Seed {
    let Some(value) = value else {
        return start_seed_value(seed, rng);
    };
    if seed.kind == "scalar" || seed.kind == "integer" {
        let drift = seed.inherit.drift_sd;
        if drift == 0.0 {
            return value.clone();
        }
        let (lo, hi) = seed.range.unwrap_or((0.0, 1.0));
        let x = cut_off(value.as_f64() + drift * (hi - lo) * normal(rng), lo, hi);
        return if seed.kind == "integer" { Seed::Integer((x + 0.5).floor() as i64) } else { Seed::Scalar(x) };
    }
    if rng() < seed.inherit.redraw_chance {
        return start_seed_value(seed, rng);
    }
    value.clone()
}

/// The seed values of one copy passed to a foal, from the parent copy's values (seed value id -> value).
pub fn inherit_seed_values(
    gene: &Gene,
    allele: Option<&str>,
    parent_values: &BTreeMap<String, Seed>,
    rng: &mut impl FnMut() -> f64,
) -> BTreeMap<String, Seed> {
    let mut out = BTreeMap::new();
    for s in &gene.seed_values {
        if allele.is_some_and(|a| s.on.iter().any(|o| o == a)) {
            out.insert(s.id.clone(), inherit_seed_value(s, parent_values.get(&s.id), rng));
        }
    }
    out
}

fn combine(rule: &str, a: &Seed, b: &Seed) -> Seed {
    let larger = |a: &Seed, b: &Seed| match (a, b) {
        (Seed::Word(x), Seed::Word(y)) => y > x,
        _ => b.as_f64() > a.as_f64(),
    };
    match rule {
        "sum" => match (a, b) {
            (Seed::Integer(x), Seed::Integer(y)) => Seed::Integer(x + y),
            (Seed::Word(x), Seed::Word(y)) => Seed::Word(format!("{x}{y}")),
            _ => Seed::Scalar(a.as_f64() + b.as_f64()),
        },
        "mean" => Seed::Scalar((a.as_f64() + b.as_f64()) / 2.0),
        "max" => if larger(a, b) { b } else { a }.clone(),
        "min" => if larger(b, a) { b } else { a }.clone(),
        _ => a.clone(),
    }
}

/// One value per seed value for the horse, from its two copies' values, by each one's "combine".
pub fn combine_seed_values(
    gene: &Gene,
    dam_copy: &BTreeMap<String, Seed>,
    sire_copy: &BTreeMap<String, Seed>,
) -> BTreeMap<String, Seed> {
    let mut out = BTreeMap::new();
    for s in &gene.seed_values {
        let value = match (dam_copy.get(&s.id), sire_copy.get(&s.id)) {
            (None, None) => continue,
            (Some(a), None) => a.clone(),
            (None, Some(b)) => b.clone(),
            (Some(a), Some(b)) => combine(&s.combine, a, b),
        };
        out.insert(s.id.clone(), value);
    }
    out
}

/// The two copies' values of one locus, each as seed value id -> value.
pub fn seed_copies(by_seed: &BTreeMap<String, [Option<Seed>; 2]>) -> (BTreeMap<String, Seed>, BTreeMap<String, Seed>) {
    let copy = |c: usize| by_seed.iter().filter_map(|(k, v)| Some((k.clone(), v[c].clone()?))).collect();
    (copy(0), copy(1))
}

/// A tiny seedable random number generator (SplitMix64), so no other crate is needed.
///
/// ```
/// let mut rng = open_equine_genetics::SplitMix64::new(42);
/// let u = rng.next_f64(); // in [0, 1)
/// ```
#[derive(Debug, Clone)]
pub struct SplitMix64 {
    state: u64,
}

impl SplitMix64 {
    pub fn new(seed: u64) -> Self {
        SplitMix64 { state: seed }
    }

    pub fn next_u64(&mut self) -> u64 {
        self.state = self.state.wrapping_add(0x9E37_79B9_7F4A_7C15);
        let mut z = self.state;
        z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
        z ^ (z >> 31)
    }

    pub fn next_f64(&mut self) -> f64 {
        (self.next_u64() >> 11) as f64 / (1u64 << 53) as f64
    }
}

/// An error from Database::load: which file, and what went wrong.
#[derive(Debug)]
pub struct LoadError {
    pub path: String,
    pub source: Box<dyn Error + Send + Sync>,
}

impl fmt::Display for LoadError {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        write!(f, "{}: {}", self.path, self.source)
    }
}

impl Error for LoadError {
    fn source(&self) -> Option<&(dyn Error + 'static)> {
        Some(self.source.as_ref())
    }
}

/// Body, legs and long hair, as bits: where a pigment or an effect is.
fn regions(place: &str) -> u8 {
    match place {
        "whole" => 7,
        "body" => 1,
        "points" => 6,
        "hair_only" => 4,
        _ => 0,
    }
}

/// One locus of a horse, worked out with the rest of the horse: its outcome, and whether
/// it shows before the masks are applied.
struct Row<'a> {
    outcome: Outcome<'a>,
    shows: bool,
}

pub struct Database {
    /// id -> Gene, sorted by id: the loci in use
    pub genes: BTreeMap<String, Gene>,
    /// the retired loci, kept so stored data can be read
    pub retired: BTreeMap<String, Gene>,
    /// both together
    pub all_genes: BTreeMap<String, Gene>,
    /// id -> Breed, sorted by id
    pub breeds: BTreeMap<String, Breed>,
    /// language -> the names file
    pub names: BTreeMap<String, Value>,
    /// id -> FamousHorse, sorted by id: the records of horses/
    pub famous_horses: BTreeMap<String, FamousHorse>,
}

impl Database {
    /// Read every file in <root>/genes, <root>/breeds, <root>/names and <root>/horses. root is the repository folder.
    pub fn load(root: impl AsRef<Path>) -> Result<Database, LoadError> {
        let root = root.as_ref();
        let mut all_genes = BTreeMap::new();
        for (path, raw) in read_dir(&root.join("genes"))? {
            check_format(&path, &raw, &[2, 3])?;
            let mut gene: Gene = serde_json::from_value(raw.clone()).map_err(|e| err(&path, e))?;
            let order: Vec<String> = gene.alleles.iter().map(|a| a.id.clone()).collect();
            for t in &mut gene.frequencies {
                t.locus = gene.id.clone();
                t.finish(&order, &gene.inheritance);
            }
            gene.seed_values.sort_by(|a, b| a.id.cmp(&b.id));
            gene.raw = raw;
            all_genes.insert(gene.id.clone(), gene);
        }
        let mut breeds = BTreeMap::new();
        for (path, raw) in read_dir(&root.join("breeds"))? {
            check_format(&path, &raw, &[1, 2])?;
            let mut breed: Breed = serde_json::from_value(raw.clone()).map_err(|e| err(&path, e))?;
            for t in breed.pools.iter_mut().chain(breed.strains.iter_mut().flat_map(|s| s.pools.iter_mut())) {
                t.population = None;
                t.finish(&[], "autosomal");
            }
            breed.country_code = match raw.get("country_code") {
                Some(Value::String(code)) => vec![code.clone()],
                Some(Value::Array(codes)) => codes.iter().filter_map(|c| c.as_str().map(str::to_string)).collect(),
                _ => Vec::new(),
            };
            breed.raw = raw;
            breeds.insert(breed.id.clone(), breed);
        }
        let mut names = BTreeMap::new();
        for (path, raw) in read_dir(&root.join("names"))? {
            let language = raw.get("language").and_then(Value::as_str).ok_or_else(|| err(&path, "no \"language\""))?;
            names.insert(language.to_string(), raw);
        }
        let mut famous_horses = BTreeMap::new();
        for (path, raw) in read_dir(&root.join("horses"))? {
            check_format(&path, &raw, &[1])?;
            let mut horse: FamousHorse = serde_json::from_value(raw.clone()).map_err(|e| err(&path, e))?;
            horse.sex = match raw.get("sex").and_then(Value::as_str) {
                Some("mare") => Sex::Mare,
                Some("stallion") => Sex::Stallion,
                _ => return Err(err(&path, "\"sex\" is neither mare nor stallion")),
            };
            horse.raw = raw;
            famous_horses.insert(horse.id.clone(), horse);
        }
        let in_use = |used: bool| -> BTreeMap<String, Gene> {
            all_genes.iter().filter(|(_, g)| g.retired.is_none() == used).map(|(k, g)| (k.clone(), g.clone())).collect()
        };
        let (genes, retired) = (in_use(true), in_use(false));
        Ok(Database { genes, retired, all_genes, breeds, names, famous_horses })
    }

    /// A locus by id, retired or not.
    pub fn gene(&self, id: &str) -> Option<&Gene> {
        self.all_genes.get(id)
    }

    pub fn breed(&self, id: &str) -> Option<&Breed> {
        self.breeds.get(id)
    }

    /// A record of horses/ by id. db.horse(&h.genotype, Some(h.sex), rng) makes it a horse.
    pub fn famous_horse(&self, id: &str) -> Option<&FamousHorse> {
        self.famous_horses.get(id)
    }

    /// The locus that decides the sex, if the data has one.
    pub fn sex_locus(&self) -> Option<&Gene> {
        self.genes.values().find(|g| g.inheritance == "sex_determining")
    }

    /// Loci and alleles by id or alias. Locus aliases ignore case; allele names do not ("E" is not "e").
    pub fn find(&self, name: &str) -> Vec<Match> {
        let lower = name.to_lowercase();
        let mut out: Vec<Match> = self
            .all_genes
            .values()
            .filter(|g| g.id == name || g.aliases.iter().any(|a| a.to_lowercase() == lower))
            .map(|g| Match { kind: "locus".to_string(), locus: g.id.clone(), allele: None })
            .collect();
        for g in self.all_genes.values() {
            for a in &g.alleles {
                if a.id == name || a.aliases.iter().any(|x| x == name) {
                    out.push(Match { kind: "allele".to_string(), locus: g.id.clone(), allele: Some(a.id.clone()) });
                }
            }
        }
        out
    }

    // ---- one horse ----

    /// Mare or stallion, from the sex locus's pair.
    pub fn sex_of(&self, genotype: &Genotype) -> Sex {
        let male = self
            .sex_locus()
            .and_then(|sex| sex.outcome_of(genotype.get(&sex.id)?, None))
            .and_then(|o| o.phenotype)
            .is_some_and(|p| p.id == "male");
        if male {
            Sex::Stallion
        } else {
            Sex::Mare
        }
    }

    /// The sex locus's pair of a mare or of a stallion.
    fn sex_pair(sex_gene: &Gene, sex: Sex) -> Pair {
        let wild = sex_gene.wild_type().id.clone();
        if sex == Sex::Stallion {
            let other = sex_gene.alleles.iter().find(|a| !a.wild_type).map(|a| a.id.clone());
            (Some(wild), other)
        } else {
            (Some(wild.clone()), Some(wild))
        }
    }

    /// A pair at every locus in use, in id order: the given one, else the wild type.
    /// sex, if given, sets the sex locus. Loci this database does not have are dropped.
    pub fn complete(&self, genotype: &Genotype, sex: Option<Sex>) -> Genotype {
        let sex_gene = self.sex_locus();
        let mut male = sex == Some(Sex::Stallion);
        let mut sex_pair = None;
        if let Some(sex_gene) = sex_gene {
            let pair = match (sex, genotype.get(&sex_gene.id)) {
                (Some(sex), _) => Self::sex_pair(sex_gene, sex),
                (None, Some(given)) => given.clone(),
                (None, None) => Self::sex_pair(sex_gene, Sex::Mare),
            };
            let mut only_sex = Genotype::new();
            only_sex.insert(sex_gene.id.clone(), pair.clone());
            male = self.sex_of(&only_sex) == Sex::Stallion;
            sex_pair = Some(pair);
        }
        let mut result = Genotype::new();
        for (locus, gene) in &self.genes {
            let pair = match (&sex_pair, genotype.get(locus)) {
                (Some(p), _) if sex_gene.is_some_and(|s| s.id == *locus) => p.clone(),
                (_, Some(given)) => gene.read(given),
                _ => wild_pair(gene, male),
            };
            result.insert(locus.clone(), pair);
        }
        result
    }

    /// Per locus of the genotype: its outcome with state, carried and hidden_by, and whether
    /// it shows before the masks; then the pigment state.
    fn evaluate(&self, genotype: &Genotype, newborn: bool) -> (BTreeMap<String, Row<'_>>, PigmentState) {
        let loci: Vec<(&String, &Gene)> =
            genotype.keys().filter_map(|l| self.all_genes.get(l).map(|g| (l, g))).collect();
        let mut outcomes: Vec<Option<Outcome>> =
            loci.iter().map(|(l, gene)| gene.outcome_of(&genotype[*l], Some(genotype))).collect();
        let phen: BTreeMap<&str, &Phenotype> = loci
            .iter()
            .zip(&outcomes)
            .filter_map(|((l, _), o)| Some((l.as_str(), o.as_ref()?.phenotype?)))
            .collect();
        // The pigment state: "removes" first, then "restricts"; red is seen only where black is not.
        let mut eumelanin = "whole".to_string();
        let mut red_removed = false;
        for act in phen.values().flat_map(|p| &p.acts_on) {
            if act.action == "removes" {
                if act.pigment == "eumelanin" || act.pigment == "both" {
                    eumelanin = "absent".to_string();
                }
                if act.pigment == "pheomelanin" || act.pigment == "both" {
                    red_removed = true;
                }
            }
        }
        for act in phen.values().flat_map(|p| &p.acts_on) {
            if act.action == "restricts" && (act.pigment == "eumelanin" || act.pigment == "both") && eumelanin != "absent" {
                eumelanin = act.region.clone().unwrap_or_else(|| "whole".to_string());
            }
        }
        let pheomelanin = if red_removed {
            "absent"
        } else {
            match eumelanin.as_str() {
                "absent" => "whole",
                "whole" => "absent",
                _ => "body",
            }
        }
        .to_string();
        let place = |pigment: &str| if pigment == "eumelanin" { eumelanin.as_str() } else { pheomelanin.as_str() };
        let pigments = |act: &ActsOn| -> Vec<&'static str> {
            match act.pigment.as_str() {
                "both" => vec!["eumelanin", "pheomelanin"],
                "eumelanin" => vec!["eumelanin"],
                _ => vec!["pheomelanin"],
            }
        };
        let maskers: Vec<(&str, &Phenotype, &Mask)> =
            phen.iter().filter_map(|(l, p)| Some((*l, *p, p.masks.as_ref()?))).collect();
        let mut rows = BTreeMap::new();
        for ((l, gene), outcome) in loci.iter().zip(outcomes.iter_mut()) {
            let Some(mut o) = outcome.take() else { continue };
            let p = o.phenotype;
            o.carried = p;
            let mut shows = false;
            match p {
                None => o.state = State::Absent,
                Some(p) if !p.changes_coat => {
                    o.state = State::Absent;
                    let plain = gene.outcome_of(&genotype[*l], None).and_then(|plain| plain.phenotype);
                    if let (Some(interactions), Some(plain)) = (&gene.interactions, plain) {
                        if plain.id != p.id && plain.changes_coat {
                            // The row's outcome is there, hidden by the loci the table depends on.
                            o.carried = Some(plain);
                            o.state = State::PresentNotShowing;
                            o.hidden_by = interactions
                                .depends_on
                                .iter()
                                .filter_map(|d| phen.get(d.as_str()).map(|x| format!("{}.{}", d, x.id)))
                                .collect();
                        }
                    }
                }
                Some(p) => {
                    shows = true;
                    if !p.acts_on.is_empty() {
                        shows = false;
                        for act in &p.acts_on {
                            let on = pigments(act);
                            if act.action == "removes" {
                                shows = true; // it is what took the pigment away
                            } else if act.action == "restricts" {
                                shows = shows || (on.contains(&"eumelanin") && eumelanin != "absent");
                            } else if on
                                .iter()
                                .any(|x| regions(act.region.as_deref().unwrap_or("whole")) & regions(place(x)) != 0)
                            {
                                shows = true;
                            }
                        }
                        if !shows {
                            // What took the pigment away: every outcome that removes or restricts a pigment this one acts on.
                            let mine: Vec<&str> = p.acts_on.iter().flat_map(&pigments).collect();
                            for (other, other_phen) in &phen {
                                if *other != l.as_str()
                                    && other_phen.acts_on.iter().any(|a| {
                                        (a.action == "removes" || a.action == "restricts")
                                            && (a.pigment == "both" || mine.contains(&a.pigment.as_str()))
                                    })
                                {
                                    o.hidden_by.push(format!("{}.{}", other, other_phen.id));
                                }
                            }
                        }
                    }
                    o.state = if shows { State::Showing } else { State::PresentNotShowing };
                }
            }
            if o.state != State::Absent {
                for (m_locus, m_phen, mask) in &maskers {
                    if *m_locus == l.as_str() || (newborn && mask.onset == "progressive") {
                        continue;
                    }
                    let covers = match &mask.what {
                        MaskWhat::One(what) if what == "coat_colour" => gene.affects_coat,
                        MaskWhat::One(what) => what.contains(l.as_str()),
                        MaskWhat::Loci(loci) => loci.iter().any(|x| x == *l),
                    };
                    if !covers {
                        continue;
                    }
                    let own_from_birth = p.and_then(|p| p.masks.as_ref()).is_some_and(|m| m.onset == "birth");
                    if mask.onset == "progressive" && own_from_birth {
                        continue;
                    }
                    o.hidden_by.push(format!("{}.{}", m_locus, m_phen.id));
                    if mask.complete {
                        o.state = State::PresentNotShowing;
                    }
                }
            }
            rows.insert((*l).clone(), Row { outcome: o, shows });
        }
        (rows, PigmentState { eumelanin, pheomelanin })
    }

    /// Which pigment is where on this horse, before any dilution or white.
    pub fn pigment_state(&self, genotype: &Genotype) -> PigmentState {
        self.evaluate(genotype, false).1
    }

    /// The outcome at every locus in a genotype, with interactions between loci applied, and
    /// for each whether it shows: state, hidden_by and carried. newborn leaves the masks that
    /// come with age out.
    pub fn outcomes(&self, genotype: &Genotype, newborn: bool) -> BTreeMap<String, Option<Outcome<'_>>> {
        let (mut rows, _) = self.evaluate(genotype, newborn);
        genotype
            .keys()
            .filter(|locus| self.all_genes.contains_key(*locus))
            .map(|locus| (locus.clone(), rows.remove(locus).map(|row| row.outcome)))
            .collect()
    }

    /// The whole-horse colour name, by the rules of names/ for that language. None if there is no such file.
    pub fn colour_name(&self, genotype: &Genotype, language: &str) -> Option<String> {
        let names = self.names.get(language)?;
        let (rows, pigment) = self.evaluate(genotype, false);
        let text_of = |v: Option<&Value>| v.and_then(Value::as_str).unwrap_or("").to_string();
        let showing = |reference: &str| {
            let (locus, phenotype) = reference.split_once('.').unwrap_or((reference, ""));
            rows.get(locus).is_some_and(|row| row.shows && row.outcome.phenotype.is_some_and(|p| p.id == phenotype))
        };
        let present = |reference: &str| {
            let (locus, phenotype) = reference.split_once('.').unwrap_or((reference, ""));
            rows.get(locus).is_some_and(|row| {
                row.outcome.phenotype.is_some_and(|p| p.id == phenotype)
                    || row.outcome.carried.is_some_and(|p| p.id == phenotype)
            })
        };
        let holds = |item: &Value, term: Option<&str>, named: &[String]| -> bool {
            let text = |key: &str| item.get(key).map(|v| v.as_str().unwrap_or(""));
            if let Some(reference) = text("showing") {
                showing(reference)
            } else if let Some(reference) = text("present") {
                present(reference)
            } else if let Some(reference) = text("unnamed") {
                showing(reference) && !named.iter().any(|n| n == reference)
            } else if let Some(which) = text("pigment") {
                let place = match which {
                    "eumelanin" => pigment.eumelanin.as_str(),
                    "pheomelanin" => pigment.pheomelanin.as_str(),
                    _ => return false,
                };
                item.get("is").and_then(Value::as_str) == Some(place)
            } else if let Some(name) = text("name") {
                term == Some(name)
            } else {
                false
            }
        };
        let when = |rule: &Value| -> Vec<Value> { rule.get("when").and_then(Value::as_array).cloned().unwrap_or_default() };
        let all_hold = |rule: &Value, term: Option<&str>, named: &[String]| when(rule).iter().all(|item| holds(item, term, named));
        // The outcomes a matched rule names: its "showing" and "present" references.
        let references = |rule: &Value| -> Vec<String> {
            when(rule)
                .iter()
                .filter_map(|item| {
                    let first = item.get("showing").and_then(Value::as_str).filter(|s| !s.is_empty());
                    first.or_else(|| item.get("present").and_then(Value::as_str)).map(str::to_string)
                })
                .collect()
        };
        let rules = |key: &str| -> Vec<Value> { names.get(key).and_then(Value::as_array).cloned().unwrap_or_default() };

        let mut term: Option<String> = None;
        let mut named: Vec<String> = Vec::new();
        for rule in rules("base") {
            if all_hold(&rule, term.as_deref(), &named) {
                term = Some(text_of(rule.get("to")));
                named.extend(references(&rule));
                break;
            }
        }
        term.as_ref()?;
        for rule in rules("rewrites") {
            if all_hold(&rule, term.as_deref(), &named) {
                term = Some(text_of(rule.get("to")));
                named.extend(references(&rule));
            }
        }
        let mut added: Vec<String> = Vec::new();
        for rule in rules("additions") {
            let add = text_of(rule.get("add"));
            if !added.contains(&add) && all_hold(&rule, term.as_deref(), &named) {
                added.push(add);
            }
        }
        let words: Vec<String> = term
            .iter()
            .chain(&added)
            .map(|t| text_of(names.get("terms").and_then(|terms| terms.get(t.as_str()))))
            .collect();
        let text = words.join(" ");
        for rule in rules("overrides") {
            if all_hold(&rule, term.as_deref(), &named) {
                return Some(text_of(rule.get("text")).replace("{name}", &text));
            }
        }
        Some(text)
    }

    // ---- drawing horses ----

    /// Where a horse's pair at a locus is drawn from: the breed (or strain) pool,
    /// else the gene's general-population table, else None.
    pub fn genotype_table(&self, locus: &str, breed: Option<&str>, strain: Option<&str>) -> Option<&GenotypeTable> {
        breed
            .and_then(|b| self.breeds.get(b))
            .and_then(|b| b.pool(locus, strain))
            .or_else(|| self.all_genes.get(locus).and_then(|g| g.frequency_table(None)))
    }

    /// A "start" value for every seed value a horse's copies carry: loci in id order, seed
    /// values in id order, the dam's copy before the sire's.
    pub fn start_seed_values(&self, genotype: &Genotype, rng: &mut impl FnMut() -> f64) -> Seeds {
        let mut seeds = Seeds::new();
        for (locus, pair) in genotype {
            let Some(gene) = self.genes.get(locus) else { continue };
            for s in &gene.seed_values {
                let mut start = |a: &Option<String>| {
                    a.as_ref().filter(|a| s.on.contains(a)).map(|_| start_seed_value(s, rng))
                };
                let values = [start(&pair.0), start(&pair.1)];
                if values[0].is_some() || values[1].is_some() {
                    seeds.entry(locus.clone()).or_default().insert(s.id.clone(), values);
                }
            }
        }
        seeds
    }

    /// One value per seed value for the horse: locus id -> seed value id -> value.
    pub fn seed_values(&self, horse: &Horse) -> BTreeMap<String, BTreeMap<String, Seed>> {
        let mut out = BTreeMap::new();
        for (locus, by_seed) in &horse.seeds {
            if let Some(gene) = self.genes.get(locus) {
                let (dam_copy, sire_copy) = seed_copies(by_seed);
                out.insert(locus.clone(), combine_seed_values(gene, &dam_copy, &sire_copy));
            }
        }
        out
    }

    /// A horse from a stated genotype: every other locus at wild type, and a start value for
    /// each seed value it carries. Pairs are taken as (copy from the dam, copy from the sire).
    pub fn horse(&self, genotype: &Genotype, sex: Option<Sex>, rng: &mut impl FnMut() -> f64) -> Horse {
        let full = self.complete(genotype, sex);
        let sex = if self.sex_locus().is_some() { self.sex_of(&full) } else { sex.unwrap_or(Sex::Mare) };
        let seeds = self.start_seed_values(&full, rng);
        Horse { sex, breed: None, strain: None, genotype: full, seeds }
    }

    /// A random horse: a pair at every locus in use, and its seed values. With no breed, the
    /// general population. With no sex, the sex locus is drawn like any other.
    ///
    /// If the breed has strains and none is named, one is drawn by share. A locus with no table
    /// gets the wild-type pair. No invalid or deprecated allele and no retired locus is drawn.
    pub fn random_horse(
        &self,
        breed: Option<&str>,
        sex: Option<Sex>,
        strain: Option<&str>,
        rng: &mut impl FnMut() -> f64,
    ) -> Horse {
        let mut strain = strain.map(str::to_string);
        if let Some(b) = breed.and_then(|b| self.breeds.get(b)) {
            if !b.strains.is_empty() && strain.is_none() {
                let shares: Vec<f64> = b.strains.iter().map(|s| s.share).collect();
                strain = pick(&shares, rng).map(|i| b.strains[i].name.clone());
            }
        }
        let mut genotype = Genotype::new();
        let sex_gene = self.sex_locus();
        let sex = match (sex_gene, sex) {
            (Some(sex_gene), None) => {
                let table = self.genotype_table(&sex_gene.id, breed, strain.as_deref());
                genotype.insert(sex_gene.id.clone(), draw(sex_gene, Sex::Mare, table, rng));
                self.sex_of(&genotype)
            }
            (Some(sex_gene), Some(sex)) => {
                genotype.insert(sex_gene.id.clone(), Self::sex_pair(sex_gene, sex));
                sex
            }
            (None, sex) => sex.unwrap_or(Sex::Mare),
        };
        for (locus, gene) in &self.genes {
            if sex_gene.is_some_and(|s| s.id == *locus) {
                continue;
            }
            let table = self.genotype_table(locus, breed, strain.as_deref());
            genotype.insert(locus.clone(), draw(gene, sex, table, rng));
        }
        let seeds = self.start_seed_values(&genotype, rng);
        Horse { sex, breed: breed.map(str::to_string), strain, genotype, seeds }
    }

    /// One foal of two whole horses.
    ///
    /// Its sex comes from the sex locus. Each parent passes one copy at every locus. Linked
    /// loci are passed together when phased is true (the parents' pairs are then read as
    /// (copy from the dam, copy from the sire)), and split as often as their separation
    /// says. A pair that cannot live is reported in nonviable, not redrawn. With survival,
    /// a pair with a stated chance of living is tested, and lost_at names the first lost.
    pub fn cross(&self, dam: &Horse, sire: &Horse, rng: &mut impl FnMut() -> f64, phased: bool, survival: bool) -> Foal {
        let copy = |p: &Pair, side: usize| if side == 0 { p.0.clone() } else { p.1.clone() };
        let mut genotype = Genotype::new();
        let mut passed: BTreeMap<String, [usize; 2]> = BTreeMap::new();
        let mut male = false;
        if let Some(sex_gene) = self.sex_locus() {
            let d = dam.genotype.get(&sex_gene.id).cloned().unwrap_or_else(|| wild_pair(sex_gene, false));
            let s = sire.genotype.get(&sex_gene.id).cloned().unwrap_or_else(|| Self::sex_pair(sex_gene, Sex::Stallion));
            let i = if rng() < 0.5 { 0 } else { 1 };
            let j = if rng() < 0.5 { 0 } else { 1 };
            genotype.insert(sex_gene.id.clone(), (copy(&d, i), copy(&s, j)));
            passed.insert(sex_gene.id.clone(), [i, j]);
            male = self.sex_of(&genotype) == Sex::Stallion;
        }
        for locus in self.genes.keys() {
            if genotype.contains_key(locus) {
                continue;
            }
            let mut group: Vec<&String> = vec![locus];
            if phased {
                // Everything linked to this locus, directly or through another, in id order.
                let mut grow = true;
                while grow {
                    grow = false;
                    for (other, gene) in &self.genes {
                        if !group.contains(&other)
                            && !genotype.contains_key(other)
                            && gene.linkage.iter().any(|l| group.iter().any(|m| **m == l.with))
                        {
                            group.push(other);
                            grow = true;
                        }
                    }
                }
                group.sort();
            }
            // The side each parent passes at each member: first all of the dam's, then the sire's.
            let mut sides: Vec<Vec<usize>> = Vec::new();
            for _parent in 0..2 {
                let mut side = 0;
                let mut chosen = Vec::new();
                for (k, member) in group.iter().enumerate() {
                    let u = rng();
                    if k == 0 {
                        side = if u < 0.5 { 0 } else { 1 };
                    } else if u * 100.0 < self.genes[*member].separation(group[k - 1]) {
                        side = 1 - side;
                    }
                    chosen.push(side);
                }
                sides.push(chosen);
            }
            for (k, member) in group.iter().enumerate() {
                let gene = &self.genes[*member];
                let d = gene.read(&dam.genotype.get(*member).cloned().unwrap_or_else(|| wild_pair(gene, false)));
                let s = gene.read(&sire.genotype.get(*member).cloned().unwrap_or_else(|| wild_pair(gene, true)));
                let (i, mut j) = (sides[0][k], sides[1][k]);
                let pair = if gene.format >= 3 && gene.sex_linked() {
                    // The sire has one copy: it goes to his daughters (x-linked) or his sons (y-linked).
                    j = if s.0.is_some() { 0 } else { 1 };
                    let x_linked = gene.inheritance == "x_linked";
                    let gives = if x_linked { !male } else { male };
                    let from_sire = if gives { copy(&s, j) } else { None };
                    let from_dam = if x_linked { copy(&d, i) } else { None };
                    (from_dam, from_sire)
                } else {
                    (copy(&d, i), copy(&s, j))
                };
                genotype.insert((*member).clone(), pair);
                passed.insert((*member).clone(), [i, j]);
            }
        }
        let mut nonviable = Vec::new();
        for (locus, pair) in &genotype {
            if self.genes[locus].outcome_of(pair, None).is_some_and(|o| !o.viable) {
                nonviable.push(locus.clone());
            }
        }
        let mut lost_at = None;
        if survival {
            for (locus, pair) in &genotype {
                let row = self.genes[locus].genotypes.iter().find(|r| same_pair(&r.alleles, pair));
                let Some(chance) = row.and_then(|r| r.survival.as_ref()) else { continue };
                if rng() >= chance.chance() {
                    lost_at = Some(locus.clone());
                    break;
                }
            }
        }
        let mut seeds = Seeds::new();
        for (locus, pair) in &genotype {
            for s in &self.genes[locus].seed_values {
                let mut values = [None, None];
                for (c, parent) in [dam, sire].into_iter().enumerate() {
                    let allele = if c == 0 { &pair.0 } else { &pair.1 };
                    if !allele.as_ref().is_some_and(|a| s.on.contains(a)) {
                        continue;
                    }
                    let theirs = parent.seeds.get(locus).and_then(|by_seed| by_seed.get(&s.id));
                    let value = theirs.and_then(|t| t[passed[locus][c]].as_ref());
                    values[c] = Some(inherit_seed_value(s, value, rng));
                }
                if values[0].is_some() || values[1].is_some() {
                    seeds.entry(locus.clone()).or_default().insert(s.id.clone(), values);
                }
            }
        }
        let sex = if male { Sex::Stallion } else { Sex::Mare };
        Foal { horse: Horse { sex, breed: None, strain: None, genotype, seeds }, nonviable, lost_at }
    }
}

/// The pair of a horse that carries nothing but the wild type at a locus.
fn wild_pair(gene: &Gene, male: bool) -> Pair {
    let wild = Some(gene.wild_type().id.clone());
    if gene.format >= 3 {
        return match gene.inheritance.as_str() {
            "x_linked" if male => (wild, None),
            "y_linked" if male => (None, wild),
            "y_linked" => (None, None),
            _ => (wild.clone(), wild),
        };
    }
    match gene.placeholder() {
        Some(ph) if male => (wild, Some(ph.id.clone())),
        _ => (wild.clone(), wild),
    }
}

fn draw(gene: &Gene, sex: Sex, table: Option<&GenotypeTable>, rng: &mut impl FnMut() -> f64) -> Pair {
    let male = sex == Sex::Stallion;
    if let Some(table) = table {
        let unusable = |a: &Option<String>| {
            a.as_deref().and_then(|a| gene.allele(a)).is_some_and(|a| a.quality.as_deref() == Some("invalid") || a.deprecated)
        };
        let placeholder = gene.placeholder();
        // On a sex-linked locus a mare draws from the rows without the missing copy, a stallion from those with it.
        let rows: Vec<&GenotypeShare> = table
            .genotypes
            .iter()
            .filter(|g| !unusable(&g.alleles.0) && !unusable(&g.alleles.1))
            .filter(|g| {
                if gene.format >= 3 {
                    !gene.sex_linked() || has_missing(&g.alleles) == male
                } else {
                    placeholder.map_or(true, |ph| holds_allele(&g.alleles, &ph.id) == male)
                }
            })
            .collect();
        let weights: Vec<f64> = rows.iter().map(|g| g.percent).collect();
        if let Some(i) = pick(&weights, rng) {
            return rows[i].alleles.clone();
        }
    }
    wild_pair(gene, male)
}

fn err(path: &Path, e: impl Into<Box<dyn Error + Send + Sync>>) -> LoadError {
    LoadError { path: path.display().to_string(), source: e.into() }
}

fn check_format(path: &Path, raw: &Value, known: &[i64]) -> Result<(), LoadError> {
    let format = raw.get("format");
    if format.and_then(Value::as_i64).is_some_and(|f| known.contains(&f)) {
        return Ok(());
    }
    let known: Vec<String> = known.iter().map(|k| k.to_string()).collect();
    let found = format.map_or("none".to_string(), |f| f.to_string());
    Err(err(path, format!("format {} is not one this reader knows ({})", found, known.join(" and "))))
}

fn read_dir(dir: &Path) -> Result<Vec<(std::path::PathBuf, Value)>, LoadError> {
    if !dir.is_dir() {
        return Ok(Vec::new());
    }
    let mut names: Vec<String> = fs::read_dir(dir)
        .map_err(|e| err(dir, e))?
        .filter_map(|entry| entry.ok()?.file_name().into_string().ok())
        .filter(|name| name.ends_with(".json"))
        .collect();
    names.sort();
    names
        .into_iter()
        .map(|name| {
            let path = dir.join(name);
            let text = fs::read_to_string(&path).map_err(|e| err(&path, e))?;
            let value = serde_json::from_str(&text).map_err(|e| err(&path, e))?;
            Ok((path, value))
        })
        .collect()
}
