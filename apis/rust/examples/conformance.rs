//! Prints the conformance report described in apis/README.md. Every port prints the same.
//!
//!     cargo run --example conformance -- ../..

use open_equine_genetics::{combine_seed_values, seed_copies, Database, Genotype, Horse, Outcome, Pair, Seed, Sex};
use serde_json::Value;
use std::collections::BTreeMap;
use std::io::Write;
use std::path::Path;

fn pair(p: &Pair) -> String {
    format!("{}/{}", p.0.as_deref().unwrap_or("-"), p.1.as_deref().unwrap_or("-"))
}

fn phen(outcome: Option<&Outcome>) -> String {
    outcome.and_then(|o| o.phenotype).map_or("-".to_string(), |p| p.id.clone())
}

fn join<S: AsRef<str>>(items: impl IntoIterator<Item = S>, sep: &str) -> String {
    let items: Vec<String> = items.into_iter().map(|s| s.as_ref().to_string()).collect();
    if items.is_empty() {
        "-".to_string()
    } else {
        items.join(sep)
    }
}

fn value(v: Option<&Seed>) -> String {
    match v {
        None => "-".to_string(),
        Some(Seed::Scalar(x)) => format!("{x:.6}"),
        Some(other) => other.to_string(),
    }
}

/// The random source of the report: the same numbers in every port.
fn lcg(seed: u64) -> impl FnMut() -> f64 {
    let mut state = seed;
    move || {
        state = state.wrapping_mul(1103515245).wrapping_add(12345) % 2147483648;
        state as f64 / 2147483648.0
    }
}

fn core(db: &Database, out: &mut Vec<String>) {
    out.push("== core".to_string());
    for gene in db.all_genes.values() {
        out.push(format!("gene {} {} {} alleles={}", gene.id, gene.inheritance, gene.evidence, gene.alleles.len()));
        for row in gene.genotypes.iter().chain(&gene.nonviable_genotypes) {
            let o = gene
                .outcome(row.alleles.1.as_deref(), row.alleles.0.as_deref(), None)
                .expect("a listed pair has an outcome");
            let conditions: Vec<&str> = o.conditions.iter().map(|c| c.id.as_str()).collect();
            out.push(format!(
                "  outcome {} -> {} [{}] viable={}",
                pair(&o.alleles),
                phen(Some(&o)),
                conditions.join(","),
                o.viable
            ));
        }
        for entry in gene.interactions.iter().flat_map(|i| &i.table) {
            let context: Genotype = entry.with.iter().cloned().collect();
            let o = gene.outcome_of(&entry.alleles, Some(&context));
            let with: Vec<String> = entry.with.iter().map(|(l, p)| format!("{}={}", l, pair(p))).collect();
            let alleles = o.as_ref().map_or(&entry.alleles, |o| &o.alleles);
            out.push(format!("  with {} : {} -> {}", with.join(","), pair(alleles), phen(o.as_ref())));
        }
        // The dam is the first mare's pair, the sire the last stallion's, heterozygous where possible.
        let placeholder = gene.placeholder().map(|a| a.id.as_str());
        let missing = |p: &Pair| {
            if gene.format >= 3 {
                p.0.is_none() || p.1.is_none()
            } else {
                placeholder.is_some_and(|ph| p.0.as_deref() == Some(ph) || p.1.as_deref() == Some(ph))
            }
        };
        let linked = gene.sex_linked();
        let mares: Vec<&Pair> = gene.genotypes.iter().map(|r| &r.alleles).filter(|p| !linked || !missing(p)).collect();
        let sires: Vec<&Pair> = gene.genotypes.iter().map(|r| &r.alleles).filter(|p| !linked || missing(p)).collect();
        let hetero = |v: &[&Pair]| -> Vec<Pair> {
            let h: Vec<Pair> = v.iter().filter(|p| p.0 != p.1).map(|p| (*p).clone()).collect();
            if h.is_empty() { v.iter().map(|p| (*p).clone()).collect() } else { h }
        };
        let dam = hetero(&mares).first().cloned().expect("a dam pair");
        let sire = hetero(&sires).last().cloned().expect("a sire pair");
        out.push(format!("  cross {} x {}", pair(&dam), pair(&sire)));
        for child in gene.cross(&dam, &sire) {
            out.push(format!("    {} {:.6} {}", pair(&child.alleles), child.probability, phen(child.outcome.as_ref())));
        }
    }
    for (i, breed) in db.breeds.values().enumerate() {
        out.push(format!(
            "breed {} strains={} format={} reviewed={} country_code={}",
            breed.id,
            breed.strains.len(),
            breed.format,
            breed.reviewed,
            if breed.country_code.is_empty() { "-".to_string() } else { breed.country_code.join("|") }
        ));
        let sexes: &[Sex] = if i < 3 { &[Sex::Mare, Sex::Stallion] } else { &[Sex::Mare] };
        for &sex in sexes {
            let horse = db.random_horse(Some(&breed.id), Some(sex), None, &mut || 0.5);
            out.push(format!("  horse {} strain={}", horse.sex, horse.strain.as_deref().unwrap_or("-")));
            let outcomes = db.outcomes(&horse.genotype, false);
            for (locus, p) in &horse.genotype {
                out.push(format!("    {} {} {}", locus, pair(p), phen(outcomes[locus].as_ref())));
            }
        }
    }
}

fn fields(db: &Database, out: &mut Vec<String>) {
    out.push("== fields".to_string());
    for g in db.all_genes.values() {
        let position = g.position.as_ref().map_or("-".to_string(), |p| {
            format!("{}:{}:{}-{}", p.assembly, p.chromosome, p.start, p.end.unwrap_or(p.start))
        });
        let linkage = join(
            g.linkage.iter().map(|l| format!("{}:{:.4}:{}", l.with, l.separation.percent, l.separation.evidence)),
            ",",
        );
        out.push(format!(
            "locus {} format={} retired={} dosage={} aliases={} position={} replaces={} linkage={} seeds={} effects={}",
            g.id,
            g.format,
            g.retired.is_some(),
            g.dosage.as_deref().filter(|d| !d.is_empty()).unwrap_or("-"),
            join(&g.aliases, "|"),
            position,
            join(&g.replaces, ","),
            linkage,
            join(g.seed_values.iter().map(|s| format!("{}:{}", s.id, s.kind)), ","),
            g.effects.len()
        ));
        for a in &g.alleles {
            if !a.aliases.is_empty() || !a.composed_of.is_empty() || a.deprecated {
                out.push(format!(
                    "  allele {} aliases={} composed_of={} deprecated={}",
                    a.id,
                    join(&a.aliases, "|"),
                    join(&a.composed_of, "+"),
                    a.deprecated
                ));
            }
        }
    }
}

fn frequencies(db: &Database, out: &mut Vec<String>) {
    out.push("== frequencies".to_string());
    for g in db.all_genes.values() {
        for t in &g.frequencies {
            let population = t.population.as_deref();
            out.push(format!(
                "table {} | {} | stored={} derived={}",
                g.id,
                population.unwrap_or("None"),
                t.stored,
                t.derived.as_deref().filter(|d| !d.is_empty()).unwrap_or("-")
            ));
            for a in g.allele_frequencies(population).unwrap_or(&[]) {
                out.push(format!("  allele {} {:.6}", a.allele, a.frequency));
            }
            for row in g.genotype_table(population).unwrap_or(&[]) {
                out.push(format!("  genotype {} {:.6}", pair(&row.alleles), row.percent));
            }
        }
    }
}

fn seed_lines(db: &Database, horse: &Horse, out: &mut Vec<String>) {
    for (locus, by_seed) in &horse.seeds {
        let (dam_copy, sire_copy) = seed_copies(by_seed);
        let combined = combine_seed_values(&db.genes[locus], &dam_copy, &sire_copy);
        for (seed_id, v) in by_seed {
            out.push(format!(
                "  seed {} {} {} {} combined={}",
                locus,
                seed_id,
                value(v[0].as_ref()),
                value(v[1].as_ref()),
                value(combined.get(seed_id))
            ));
        }
    }
}

fn list<'a>(t: &'a Value, key: &str) -> &'a [Value] {
    t.get(key).and_then(Value::as_array).map_or(&[], |v| v.as_slice())
}

fn text<'a>(v: &'a Value, key: &str) -> Option<&'a str> {
    v.get(key).and_then(Value::as_str)
}

fn sex(v: &Value) -> Option<Sex> {
    match text(v, "sex") {
        Some("mare") => Some(Sex::Mare),
        Some("stallion") => Some(Sex::Stallion),
        _ => None,
    }
}

fn tests(db: &Database, t: &Value, out: &mut Vec<String>) {
    out.push("== find".to_string());
    for name in list(t, "find").iter().filter_map(Value::as_str) {
        let found = db.find(name).into_iter().map(|m| match m.allele {
            Some(allele) => format!("{}/{}:{}", m.locus, allele, m.kind),
            None => format!("{}:{}", m.locus, m.kind),
        });
        out.push(format!("find {} -> {}", name, join(found, ",")));
    }
    out.push("== horses".to_string());
    let mut by_id: BTreeMap<String, Genotype> = BTreeMap::new();
    for h in list(t, "horses") {
        let id = text(h, "id").expect("a test horse has an id");
        let stated: Genotype = serde_json::from_value(h["genotype"].clone()).expect("a test horse's genotype");
        let genotype = db.complete(&stated, None);
        by_id.insert(id.to_string(), stated);
        let pigment = db.pigment_state(&genotype);
        out.push(format!("horse {} sex={}", id, db.sex_of(&genotype)));
        out.push(format!("  pigment eumelanin={} pheomelanin={}", pigment.eumelanin, pigment.pheomelanin));
        let grown = db.outcomes(&genotype, false);
        let newborn = db.outcomes(&genotype, true);
        for (locus, o) in &grown {
            let Some(o) = o.as_ref().filter(|o| o.state.as_str() != "absent") else { continue };
            out.push(format!(
                "  {} {} {} {} carried={} hidden_by={}",
                locus,
                pair(&genotype[locus]),
                phen(Some(o)),
                o.state,
                o.carried.map_or("-", |p| p.id.as_str()),
                join(&o.hidden_by, ",")
            ));
        }
        for (locus, o) in &newborn {
            let Some(o) = o else { continue };
            if grown[locus].as_ref().is_some_and(|g| g.state != o.state) {
                out.push(format!("  newborn {} {} hidden_by={}", locus, o.state, join(&o.hidden_by, ",")));
            }
        }
        out.push(format!("  name {}", db.colour_name(&genotype, "en").unwrap_or_else(|| "-".to_string())));
    }
    out.push("== random".to_string());
    for r in list(t, "random") {
        let mut rng = lcg(r["seed"].as_u64().expect("a seed"));
        let horse = db.random_horse(text(r, "breed"), sex(r), text(r, "strain"), &mut rng);
        out.push(format!(
            "random {} sex={} strain={}",
            text(r, "id").unwrap_or("-"),
            horse.sex,
            horse.strain.as_deref().filter(|s| !s.is_empty()).unwrap_or("-")
        ));
        for (locus, p) in &horse.genotype {
            out.push(format!("  {} {}", locus, pair(p)));
        }
        seed_lines(db, &horse, out);
    }
    out.push("== cross".to_string());
    for c in list(t, "crosses") {
        let mut rng = lcg(c["seed"].as_u64().expect("a seed"));
        let stated = |key: &str| &by_id[text(c, key).expect("a parent's id")];
        let dam = db.horse(stated("dam"), Some(Sex::Mare), &mut rng);
        let sire = db.horse(stated("sire"), Some(Sex::Stallion), &mut rng);
        let phased = c.get("phased").and_then(Value::as_bool).unwrap_or(true);
        let foal = db.cross(&dam, &sire, &mut rng, phased, false);
        out.push(format!(
            "cross {} sex={} nonviable={}",
            text(c, "id").unwrap_or("-"),
            foal.horse.sex,
            join(&foal.nonviable, ",")
        ));
        let show: Vec<&str> = list(c, "show").iter().filter_map(Value::as_str).collect();
        for (horse, label) in [(&dam, "dam"), (&sire, "sire"), (&foal.horse, "foal")] {
            for locus in &show {
                if let Some(p) = horse.genotype.get(*locus) {
                    out.push(format!("  {} {} {}", label, locus, pair(p)));
                }
            }
        }
        seed_lines(db, &foal.horse, out);
    }
}

fn famous(db: &Database, out: &mut Vec<String>) {
    out.push("== famous".to_string());
    for h in db.famous_horses.values() {
        out.push(format!(
            "famous {} format={} layer={} confidence={} reviewed={} sex={} gelding={} breed={} work={} dam={} sire={} tested_by={} citations={}",
            h.id, h.format, h.layer, h.confidence, h.reviewed, h.sex.as_str(), h.gelding,
            h.breed.as_deref().unwrap_or("-"),
            h.work.as_ref().map_or("-", |w| w.medium.as_str()),
            h.dam.as_ref().and_then(|p| p.horse.as_deref()).unwrap_or("-"),
            h.sire.as_ref().and_then(|p| p.horse.as_deref()).unwrap_or("-"),
            join(&h.tested_by, ","),
            h.citations.len()
        ));
        for (locus, p) in &h.genotype {
            let b = &h.basis[locus];
            out.push(format!("  {} {} {}/{}", locus, pair(p), b[0], b[1]));
        }
        let name = db.colour_name(&db.complete(&h.genotype, Some(h.sex)), "en");
        out.push(format!("  name {}", name.as_deref().unwrap_or("-")));
    }
}

fn main() {
    let root = std::env::args().nth(1).unwrap_or_else(|| "../..".to_string());
    let db = Database::load(&root).unwrap_or_else(|e| panic!("{e}"));
    let mut out: Vec<String> = Vec::new();
    core(&db, &mut out);
    fields(&db, &mut out);
    frequencies(&db, &mut out);
    let path = Path::new(&root).join("apis").join("test-horses.json");
    if path.is_file() {
        let file = std::fs::read_to_string(&path).unwrap_or_else(|e| panic!("{}: {e}", path.display()));
        let t: Value = serde_json::from_str(&file).unwrap_or_else(|e| panic!("{}: {e}", path.display()));
        tests(&db, &t, &mut out);
    }
    if !db.famous_horses.is_empty() {
        famous(&db, &mut out);
    }
    let mut text = out.join("\n");
    text.push('\n');
    std::io::stdout().lock().write_all(text.as_bytes()).expect("write to stdout");
}
