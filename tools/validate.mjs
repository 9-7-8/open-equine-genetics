#!/usr/bin/env node
// Checks every genes/*.json, breeds/*.json, names/*.json and horses/*.json against the rules in
// knowledge/format.txt. Gene formats 2 and 3 and breed formats 1 and 2 are both taken.
// Needs Node 22 or newer, no packages.
//
//   node tools/validate.mjs            the files of this repository
//   node tools/validate.mjs <folder>   a folder holding genes/ and breeds/ (and names/)
//
// Its companions: tools/check-schema.mjs (the shape of each file, from the JSON Schemas
// in schema/) and tools/check-ids.mjs (no id removed, renamed or reordered since a tag).
//
// Exit 0 and one summary line when clean; exit 1 and a list of problems when not.
// Warnings (lines starting "warning:") are printed above the summary and do not fail it.

import { readFileSync, readdirSync } from "node:fs";
import { join, dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = process.argv[2] ? resolve(process.argv[2]) : join(dirname(fileURLToPath(import.meta.url)), "..");
const problems = [];
// A warning is listed and does not fail the check: something a person should look at,
// which the files cannot settle by themselves.
const warnings = [];
const EVIDENCE = ["published", "abstracted"];
const FREQ_EVIDENCE = ["published", "estimated"];
const INHERITANCE = { 2: ["autosomal", "x_linked", "y_linked"], 3: ["autosomal", "x_linked", "y_linked", "sex_determining"] };
const SEVERITY = ["informational", "impairing", "lethal_in_early_life", "lethal_at_birth", "lethal_at_conception"];
// The horse has 31 pairs of autosomes.
const CHROMOSOMES = [...Array.from({ length: 31 }, (_, i) => String(i + 1)), "X", "Y"];
const QUALITY = ["verified", "unverified", "abstracted", "invalid"];
const SOURCES = ["ucdavis-vgl", "omia", "pubmed", "paper", "other"];
const ACTIONS = ["removes", "restricts", "dilutes", "darkens", "depigments", "marks"];
const PIGMENTS = ["eumelanin", "pheomelanin", "both"];
const DEGREES = ["slight", "partial", "strong"];
const WHERES = ["whole", "body", "points", "hair_only"];
const EXTENTS = ["patches", "interspersed", "whole", "spots"];
const ONSETS = ["birth", "progressive"];
const KINDS = ["scalar", "integer", "category", "side", "pattern"];
const COMBINE = ["sum", "mean", "max", "min", "first"];
// ISO 3166-1 alpha-2.
const COUNTRY_CODES = new Set(("AD AE AF AG AI AL AM AO AQ AR AS AT AU AW AX AZ BA BB BD BE BF BG BH BI BJ BL BM BN BO BQ BR BS BT BV BW BY BZ " +
  "CA CC CD CF CG CH CI CK CL CM CN CO CR CU CV CW CX CY CZ DE DJ DK DM DO DZ EC EE EG EH ER ES ET FI FJ FK FM FO FR GA GB GD GE GF GG GH GI GL GM GN GP GQ GR GS GT GU GW GY " +
  "HK HM HN HR HT HU ID IE IL IM IN IO IQ IR IS IT JE JM JO JP KE KG KH KI KM KN KP KR KW KY KZ LA LB LC LI LK LR LS LT LU LV LY MA MC MD ME MF MG MH MK ML MM MN MO MP MQ MR MS MT MU MV MW MX MY MZ " +
  "NA NC NE NF NG NI NL NO NP NR NU NZ OM PA PE PF PG PH PK PL PM PN PR PS PT PW PY QA RE RO RS RU RW SA SB SC SD SE SG SH SI SJ SK SL SM SN SO SR SS ST SV SX SY SZ " +
  "TC TD TF TG TH TJ TK TL TM TN TO TR TT TV TW TZ UA UG UM US UY UZ VA VC VE VG VI VN VU WF WS YE YT ZA ZM ZW").split(" "));
// A pair's key. null is the missing copy on a sex-linked locus.
const NONE = "(none)";
const key = (pair) => pair.map((a) => (a === null ? NONE : a)).sort().join("/");
const isPair = (pair) => Array.isArray(pair) && pair.length === 2;
const decimals = (n) => (String(n).includes("e") ? 12 : (String(n).split(".")[1] ?? "").length);

const readAll = (folder) => {
  let files = [];
  try {
    files = readdirSync(join(root, folder)).filter((f) => f.endsWith(".json")).sort();
  } catch {
    // A folder that is not there yet is not an error.
  }
  return files.map((file) => {
    const text = readFileSync(join(root, folder, file), "utf8");
    try {
      return { file, text, data: JSON.parse(text) };
    } catch (e) {
      problems.push(`${folder}/${file}: does not parse: ${e.message}`);
      return null;
    }
  }).filter(Boolean);
};

const geneFiles = readAll("genes");
const breedFiles = readAll("breeds");
const nameFiles = readAll("names");
const horseFiles = readAll("horses");
const genes = new Map(geneFiles.map(({ data }) => [data.id, data]));
const breedIds = new Set(breedFiles.map(({ data }) => data.id));
const anyFormat3 = [...genes.values()].some((g) => g.format === 3);

// One frequency table or breed pool in the format 3 shape (rule 13 and part of rule 7).
function checkTable3(t, g, where, bad, citeIds) {
  const ids = (g.alleles ?? []).map((a) => a.id);
  const unusable = new Set((g.alleles ?? []).filter((a) => a.quality === "invalid" || a.deprecated || a.placeholder).map((a) => a.id));
  const rows = new Set((g.genotypes ?? []).map((r) => key(r.alleles)));
  if (!FREQ_EVIDENCE.includes(t.evidence)) bad(`${where}: evidence "${t.evidence}"`);
  if (t.alleles === undefined && t.genotypes === undefined) bad(`${where}: has neither alleles nor genotypes`);
  if (t.evidence === "published" && !(t.cites ?? []).length) bad(`${where}: published without cites`);
  for (const c of t.cites ?? []) if (citeIds && !citeIds.has(c)) bad(`${where}: cites "${c}", which is not a citation of the file`);
  if (t.breed !== undefined && breedIds.size && !breedIds.has(t.breed)) bad(`${where}: breed "${t.breed}" is not in breeds/`);
  const freq = new Map();
  if (t.alleles !== undefined) {
    let sum = 0;
    for (const row of t.alleles) {
      if (!ids.includes(row.allele)) bad(`${where}: unknown allele "${row.allele}"`);
      if (unusable.has(row.allele)) bad(`${where}: gives a share to the invalid or deprecated allele "${row.allele}"`);
      if (freq.has(row.allele)) bad(`${where}: allele "${row.allele}" listed twice`);
      if (!(row.frequency >= 0 && row.frequency <= 1)) bad(`${where}: frequency of "${row.allele}" is ${row.frequency}`);
      freq.set(row.allele, row.frequency);
      sum += row.frequency;
    }
    if (Math.abs(sum - 1) > 1e-6) bad(`${where}: allele frequencies sum to ${sum.toFixed(6)}, not 1`);
  }
  if (t.genotypes !== undefined) {
    let sum = 0;
    const seen = new Set();
    let shown = 0;
    for (const row of t.genotypes) {
      if (!isPair(row.alleles)) { bad(`${where}: alleles is not a pair`); continue; }
      const k = key(row.alleles);
      if (!rows.has(k)) bad(`${where}: ${k} is not a genotype of the locus`);
      if (seen.has(k)) bad(`${where}: ${k} listed twice`);
      seen.add(k);
      for (const a of row.alleles) if (unusable.has(a)) bad(`${where}: ${k} gives a share to the invalid or deprecated allele "${a}"`);
      if (!(row.percent >= 0)) bad(`${where}: ${k} percent is ${row.percent}`);
      sum += row.percent;
      shown = Math.max(shown, decimals(row.percent));
    }
    if (Math.abs(sum - 100) > 0.01) bad(`${where}: genotypes sum to ${sum.toFixed(4)}, not 100`);
    if (t.alleles !== undefined) {
      if (t.derived === undefined) bad(`${where}: has alleles and genotypes but no "derived"`);
      const sexLinked = g.inheritance === "x_linked" || g.inheritance === "y_linked";
      if (t.derived === "genotypes_from_alleles" && !sexLinked) {
        // The genotypes must be what random mating gives, to the rounding the table shows.
        // Where the locus has pairs that cannot live, a table may leave those out and
        // scale the rest to 100; either reading is accepted, and one must fit every pair.
        const tolerance = 0.5 * 10 ** -shown + 1e-9;
        const given = new Map(t.genotypes.filter((r) => isPair(r.alleles)).map((r) => [key(r.alleles), r.percent]));
        const list = [...freq.keys()];
        const want = new Map();
        for (let i = 0; i < list.length; i++) {
          for (let j = i; j < list.length; j++) want.set(key([list[i], list[j]]), (i === j ? 1 : 2) * freq.get(list[i]) * freq.get(list[j]) * 100);
        }
        const misses = (expected) => [...expected].filter(([k, v]) => Math.abs(v - (given.get(k) ?? 0)) > tolerance);
        let wrong = misses(want);
        const dead = new Set((g.nonviable_genotypes ?? []).filter((r) => isPair(r.alleles)).map((r) => key(r.alleles)));
        if (wrong.length && [...want.keys()].some((k) => dead.has(k))) {
          const living = [...want].filter(([k]) => !dead.has(k));
          const total = living.reduce((sum, [, v]) => sum + v, 0);
          const scaled = new Map([...want].map(([k, v]) => [k, dead.has(k) ? 0 : (v / total) * 100]));
          if (total > 0 && misses(scaled).length === 0) wrong = [];
        }
        for (const [k, v] of wrong) bad(`${where}: ${k} is ${given.get(k) ?? 0}, but the allele frequencies give ${v.toFixed(shown + 2)}`);
      }
      if (t.derived === "alleles_from_genotypes" && !sexLinked) {
        // Counted from the pairs, to the rounding of the frequencies and of the percents:
        // a percent rounded to its last place can move an allele's count by that much over 100.
        const counted = new Map();
        for (const r of t.genotypes) if (isPair(r.alleles)) for (const a of r.alleles) counted.set(a, (counted.get(a) ?? 0) + r.percent / 200);
        const tol = 0.5 * 10 ** -Math.max(...[...freq.values()].map(decimals)) + (0.5 * 10 ** -shown) / 100 + 1e-9;
        for (const a of new Set([...counted.keys(), ...freq.keys()])) {
          if (Math.abs((counted.get(a) ?? 0) - (freq.get(a) ?? 0)) > tol) bad(`${where}: allele "${a}" is ${freq.get(a) ?? 0}, but the genotypes count ${(counted.get(a) ?? 0).toFixed(6)}`);
        }
      }
    }
  }
}

// A table's allele frequencies: as stored, or counted from its pairs.
function alleleShares(t) {
  if (t.alleles !== undefined) return new Map(t.alleles.map((r) => [r.allele, r.frequency]));
  const counted = new Map();
  let total = 0;
  for (const r of t.genotypes ?? []) {
    if (!isPair(r.alleles)) continue;
    for (const a of r.alleles) if (a !== null) { counted.set(a, (counted.get(a) ?? 0) + r.percent); total += r.percent; }
  }
  for (const [a, v] of counted) counted.set(a, total > 0 ? v / total : 0);
  return counted;
}

function checkCitations(list, bad, needIds) {
  const ids = new Set();
  for (const c of list ?? []) {
    if (!SOURCES.includes(c.source)) bad(`citation source "${c.source}"`);
    if (!/^https?:\/\//.test(c.url ?? "")) bad(`citation url "${c.url}"`);
    if (typeof c.verified !== "boolean") bad(`citation "${c.label}" does not say whether it was verified`);
    if (needIds) {
      if (!c.id) bad(`citation "${c.label}" has no id`);
      else if (ids.has(c.id)) bad(`citation id "${c.id}" is used twice`);
      ids.add(c.id);
    }
  }
  return ids;
}

for (const { file, data: g } of geneFiles) {
  const bad = (msg) => problems.push(`genes/${file}: ${msg}`);
  const f3 = g.format === 3;
  if (g.format !== 2 && g.format !== 3) { bad(`format is ${g.format}, expected 2 or 3`); continue; }
  if (`${g.id}.json` !== file) bad(`id "${g.id}" does not match the file name`);
  if (g.species !== "horse") bad(`species is "${g.species}"`);
  if (!EVIDENCE.includes(g.evidence)) bad(`evidence is "${g.evidence}"`);
  if (!INHERITANCE[g.format].includes(g.inheritance)) bad(`inheritance is "${g.inheritance}"`);
  if (g.evidence === "abstracted" && g.symbol !== null) bad("an abstracted locus has a gene symbol");
  for (const f of ["name", "summary"]) if (!g[f]) bad(`"${f}" is empty`);
  if (g.chromosome !== undefined) {
    if (!CHROMOSOMES.includes(g.chromosome)) bad(`chromosome is "${g.chromosome}"`);
    if (g.evidence === "abstracted") bad("an abstracted locus has a chromosome");
    const sexLinked = { X: "x_linked", Y: "y_linked" }[g.chromosome] ?? "autosomal";
    if (g.inheritance !== sexLinked) bad(`chromosome "${g.chromosome}" but inheritance "${g.inheritance}"`);
  }

  const ids = (g.alleles ?? []).map((a) => a.id);
  if (new Set(ids).size !== ids.length) bad("duplicate allele id");
  if ((g.alleles ?? []).filter((a) => a.wild_type).length !== 1) bad("not exactly one wild_type allele");
  if (g.affects_eye !== undefined && typeof g.affects_eye !== "boolean") bad("affects_eye is not true or false");
  for (const a of g.alleles ?? []) {
    if (a.placeholder) continue;
    if (!QUALITY.includes(a.quality)) bad(`allele "${a.id}": quality is "${a.quality}"`);
    // An abstracted locus may also keep an allele marked invalid: one no horse has.
    if (g.evidence === "abstracted" && !["abstracted", "invalid"].includes(a.quality)) bad(`allele "${a.id}" of an abstracted locus is not marked abstracted or invalid`);
    if (a.wild_type && a.quality === "invalid") bad(`the wild-type allele "${a.id}" is marked invalid`);
    if (a.wild_type && a.deprecated) bad(`the wild-type allele "${a.id}" is deprecated`);
  }
  const placeholder = (g.alleles ?? []).find((a) => a.placeholder)?.id;
  const invalid = new Set((g.alleles ?? []).filter((a) => a.quality === "invalid").map((a) => a.id));
  const sexLinked = g.inheritance === "x_linked" || g.inheritance === "y_linked";
  if (!f3 && sexLinked !== (placeholder !== undefined)) bad("placeholder allele and inheritance disagree");
  if (f3 && placeholder !== undefined && !sexLinked) bad("a placeholder allele on a locus that is not sex-linked");
  if (f3 && placeholder !== undefined && !(g.alleles ?? []).find((a) => a.id === placeholder).deprecated) bad(`the placeholder "${placeholder}" is not marked deprecated`);

  // Every pair that can exist, exactly once, across genotypes and nonviable_genotypes.
  const expected = new Set();
  if (!f3) {
    for (let i = 0; i < ids.length; i++) {
      for (let j = i; j < ids.length; j++) {
        // Format 2, sex-linked: two real alleles (the sex with two copies) or one real + placeholder.
        if (placeholder !== undefined && ids[i] === placeholder && ids[j] === placeholder) continue;
        expected.add(key([ids[i], ids[j]]));
      }
    }
  } else {
    // Format 3: the placeholder is in no pair; the missing copy is null.
    const real = ids.filter((a) => a !== placeholder);
    if (g.inheritance !== "y_linked") for (let i = 0; i < real.length; i++) for (let j = i; j < real.length; j++) expected.add(key([real[i], real[j]]));
    if (sexLinked) for (const a of real) expected.add(key([a, null]));
  }
  const seen = new Set();
  const phenotypes = new Set((g.phenotypes ?? []).map((p) => p.id));
  const conditions = new Set((g.conditions ?? []).map((c) => c.id));
  const usedPhenotypes = new Set();
  const usedConditions = new Set();
  const checkPair = (pair, where) => {
    if (!isPair(pair)) return bad(`${where}: alleles is not a pair`);
    for (const a of pair) {
      if (a === null) {
        if (!f3 || !sexLinked) bad(`${where}: null is only for the missing copy on a sex-linked locus in format 3`);
      } else if (!ids.includes(a)) bad(`${where}: unknown allele "${a}"`);
      else if (f3 && a === placeholder) bad(`${where}: uses the placeholder "${a}"; write null`);
    }
  };
  for (const row of g.genotypes ?? []) {
    checkPair(row.alleles, "genotypes");
    if (!isPair(row.alleles)) continue;
    const k = key(row.alleles);
    if (seen.has(k)) bad(`genotype ${k} listed twice`);
    seen.add(k);
    if (!phenotypes.has(row.phenotype)) bad(`genotype ${k}: unknown phenotype "${row.phenotype}"`);
    usedPhenotypes.add(row.phenotype);
    for (const c of row.conditions ?? []) {
      if (!conditions.has(c)) bad(`genotype ${k}: unknown condition "${c}"`);
      usedConditions.add(c);
    }
    // Rule 11.
    for (const f of ["penetrance", "survival"]) {
      if (row[f] === undefined) continue;
      const values = [].concat(row[f]);
      if (values.some((v) => !(v >= 0 && v <= 1)) || (values.length === 2 && values[0] > values[1])) bad(`genotype ${k}: ${f} is ${JSON.stringify(row[f])}`);
      if (!FREQ_EVIDENCE.includes(row[`${f}_evidence`])) bad(`genotype ${k}: ${f} without ${f}_evidence`);
      if (row[`${f}_evidence`] === "published" && !(row[`${f}_cites`] ?? []).length) bad(`genotype ${k}: published ${f} without ${f}_cites`);
    }
  }
  for (const row of g.nonviable_genotypes ?? []) {
    checkPair(row.alleles, "nonviable_genotypes");
    if (!isPair(row.alleles)) continue;
    const k = key(row.alleles);
    if (seen.has(k)) bad(`pair ${k} is both a genotype and nonviable`);
    seen.add(k);
    if (row.phenotype !== undefined) {
      if (!phenotypes.has(row.phenotype)) bad(`nonviable ${k}: unknown phenotype "${row.phenotype}"`);
      usedPhenotypes.add(row.phenotype);
    }
  }
  for (const k of expected) if (!seen.has(k)) bad(`pair ${k} is missing`);
  for (const k of seen) if (!expected.has(k)) bad(`pair ${k} cannot exist at this locus`);

  const decidedByTable = new Set();
  for (const row of g.interactions?.table ?? []) {
    checkPair(row.alleles, "interactions");
    if (!phenotypes.has(row.phenotype)) bad(`interactions: unknown phenotype "${row.phenotype}"`);
    usedPhenotypes.add(row.phenotype);
    decidedByTable.add(row.phenotype);
  }
  for (const p of g.phenotypes ?? []) if (p.otherwise !== undefined) usedPhenotypes.add(p.otherwise);
  for (const p of phenotypes) if (!usedPhenotypes.has(p)) bad(`phenotype "${p}" is never used`);
  for (const c of conditions) if (!usedConditions.has(c)) bad(`condition "${c}" is never used`);
  for (const c of g.conditions ?? []) if (!SEVERITY.includes(c.severity)) bad(`condition "${c.id}": severity "${c.severity}"`);

  // An empty list is allowed: it says no figure is known, which beats an invented one.
  if (!Array.isArray(g.frequencies)) bad("no frequencies list");
  const citeIds = checkCitations(g.citations, bad, f3);
  if (!f3) {
    for (const t of g.frequencies ?? []) {
      if (!FREQ_EVIDENCE.includes(t.evidence)) bad(`frequencies "${t.population}": evidence "${t.evidence}"`);
      let sum = 0;
      for (const row of t.genotypes ?? []) {
        checkPair(row.alleles, `frequencies "${t.population}"`);
        if (!isPair(row.alleles)) continue;
        if (!seen.has(key(row.alleles))) bad(`frequencies "${t.population}": ${key(row.alleles)} is not a genotype`);
        // An invalid allele is one no horse should be made with, so no table gives it a share.
        for (const a of row.alleles) if (invalid.has(a)) bad(`frequencies "${t.population}": ${key(row.alleles)} gives a share to the invalid allele "${a}"`);
        if (typeof row.percent !== "number") bad(`frequencies "${t.population}": ${key(row.alleles)} percent is ${JSON.stringify(row.percent)}`);
        sum += row.percent;
      }
      if (Math.abs(sum - 100) > 0.01) bad(`frequencies "${t.population}" sum to ${Number(sum).toFixed(4)}, not 100`);
    }
    continue;
  }

  // ---- Format 3 only from here ----
  const populations = new Set();
  for (const t of g.frequencies ?? []) {
    if (populations.has(t.population)) bad(`frequencies "${t.population}" listed twice`);
    populations.add(t.population);
    checkTable3(t, g, `frequencies "${t.population}"`, bad, citeIds);
  }
  // Rule 2, within the locus: allele ids and aliases. Allele names are compared exactly ("E" is not "e").
  const alleleNames = new Set(ids);
  for (const a of g.alleles ?? []) {
    for (const alias of a.aliases ?? []) {
      if (ids.includes(alias) && alias !== a.id) bad(`allele "${a.id}": alias "${alias}" is another allele's id`);
      else if (alias === a.id) bad(`allele "${a.id}": alias "${alias}" is its own id`);
      else if (alleleNames.has(alias)) bad(`allele "${a.id}": alias "${alias}" is used twice in the locus`);
      alleleNames.add(alias);
    }
    // Rule 6.
    for (const part of a.composed_of ?? []) if (!ids.includes(part)) bad(`allele "${a.id}": composed_of names "${part}", which is not an allele of this locus`);
  }
  // Rule 4.
  if (g.position !== undefined) {
    if (g.position.chromosome !== g.chromosome) bad(`position is on chromosome "${g.position.chromosome}" but chromosome is "${g.chromosome}"`);
    if (g.position.end !== undefined && g.position.start > g.position.end) bad("position start is above its end");
  }
  // Rule 3.
  if (g.retired !== undefined) {
    if ((g.frequencies ?? []).length) bad("a retired locus still has frequency tables");
    for (const r of g.retired.replaced_by ?? []) {
      if (!genes.has(r)) bad(`retired: replaced_by names unknown locus "${r}"`);
      else if (!(genes.get(r).replaces ?? []).includes(g.id)) bad(`retired: "${r}" does not list this locus in "replaces"`);
    }
  }
  for (const r of g.replaces ?? []) {
    if (!genes.has(r)) bad(`replaces names unknown locus "${r}"`);
    else if (!(genes.get(r).retired?.replaced_by ?? []).includes(g.id)) bad(`replaces "${r}", which is not retired in favour of this locus`);
  }
  // Rule 9 and the words of acts_on; rule 10 for masks and requires.
  for (const p of g.phenotypes ?? []) {
    if (p.changes_coat && p.documented !== false && p.acts_on === undefined && !decidedByTable.has(p.id)) bad(`phenotype "${p.id}" changes the coat but has no acts_on and no interactions table decides it`);
    if (!p.changes_coat && p.acts_on !== undefined) bad(`phenotype "${p.id}" has acts_on but changes_coat is false`);
    for (const a of p.acts_on ?? []) {
      if (!PIGMENTS.includes(a.pigment)) bad(`phenotype "${p.id}": acts_on pigment "${a.pigment}"`);
      if (!ACTIONS.includes(a.action)) bad(`phenotype "${p.id}": acts_on action "${a.action}"`);
      if (a.degree !== undefined && !DEGREES.includes(a.degree)) bad(`phenotype "${p.id}": acts_on degree "${a.degree}"`);
      if (a.where !== undefined && !WHERES.includes(a.where)) bad(`phenotype "${p.id}": acts_on where "${a.where}"`);
      if (a.extent !== undefined && !EXTENTS.includes(a.extent)) bad(`phenotype "${p.id}": acts_on extent "${a.extent}"`);
      if (a.onset !== undefined && !ONSETS.includes(a.onset)) bad(`phenotype "${p.id}": acts_on onset "${a.onset}"`);
      // The pigment state has three cases only; the one restriction known is agouti's.
      if (a.action === "restricts" && (a.pigment !== "eumelanin" || a.where !== "points")) bad(`phenotype "${p.id}": "restricts" is known only for eumelanin, where "points"`);
      if (a.action === "depigments" && a.extent === undefined) bad(`phenotype "${p.id}": "depigments" needs an "extent"`);
    }
    if (p.masks !== undefined) {
      if (!ONSETS.includes(p.masks.onset)) bad(`phenotype "${p.id}": masks onset "${p.masks.onset}"`);
      if (p.masks.what !== "coat_colour") for (const l of [].concat(p.masks.what ?? [])) if (!genes.has(l)) bad(`phenotype "${p.id}": masks unknown locus "${l}"`);
    }
    if (p.otherwise !== undefined && !phenotypes.has(p.otherwise)) bad(`phenotype "${p.id}": otherwise names unknown phenotype "${p.otherwise}"`);
  }
  for (const item of [...(g.phenotypes ?? []), ...(g.conditions ?? [])]) {
    const r = item.requires;
    if (r?.locus === undefined) continue;
    if (!genes.has(r.locus)) { bad(`"${item.id}": requires unknown locus "${r.locus}"`); continue; }
    const theirs = new Set((genes.get(r.locus).phenotypes ?? []).map((p) => p.id));
    for (const p of r.phenotypes ?? []) if (!theirs.has(p)) bad(`"${item.id}": requires "${r.locus}.${p}", which does not exist`);
  }
  // Rule 12: every cites id, wherever it sits, is a citation of this file.
  const walk = (v, path) => {
    if (Array.isArray(v)) return v.forEach((x, i) => walk(x, `${path}[${i}]`));
    if (v === null || typeof v !== "object") return;
    for (const [k, x] of Object.entries(v)) {
      if (k === "cites" || k.endsWith("_cites")) { for (const c of [].concat(x)) if (!citeIds.has(c)) bad(`${path}.${k}: "${c}" is not a citation of the file`); } else walk(x, `${path}.${k}`);
    }
  };
  walk({ ...g, citations: undefined, frequencies: undefined }, "");
  // Rule 14.
  const seedIds = new Set();
  for (const s of g.seed_values ?? []) {
    const w = `seed value "${s.id}"`;
    if (seedIds.has(s.id)) bad(`${w} listed twice`);
    seedIds.add(s.id);
    if (s.evidence !== "abstracted") bad(`${w}: evidence is "${s.evidence}", a seed value is always abstracted`);
    if (!KINDS.includes(s.kind)) bad(`${w}: kind "${s.kind}"`);
    if (!COMBINE.includes(s.combine)) bad(`${w}: combine "${s.combine}"`);
    if (!(s.on ?? []).length) bad(`${w}: no "on"`);
    for (const a of s.on ?? []) {
      const allele = (g.alleles ?? []).find((x) => x.id === a);
      if (!allele) bad(`${w}: on names "${a}", which is not an allele of this locus`);
      else if (allele.deprecated || allele.placeholder) bad(`${w}: on names the deprecated allele "${a}"`);
    }
    const numeric = s.kind === "scalar" || s.kind === "integer";
    if (numeric) {
      if (!Array.isArray(s.range) || !(s.range[0] < s.range[1])) bad(`${w}: needs a range [min, max]`);
      else if (s.start?.shape === "normal" && !(s.start.mean >= s.range[0] && s.start.mean <= s.range[1])) bad(`${w}: start mean ${s.start.mean} is outside the range`);
      if (s.inherit?.drift_sd === undefined) bad(`${w}: a ${s.kind} needs inherit.drift_sd`);
    } else {
      if (s.kind === "category" && !(s.values ?? []).length) bad(`${w}: a category needs values`);
      if (s.inherit?.redraw_chance === undefined) bad(`${w}: a ${s.kind} needs inherit.redraw_chance`);
      if (s.combine !== "first") bad(`${w}: a ${s.kind} combines by "first"`);
      if (s.start?.shape !== "uniform") bad(`${w}: a ${s.kind} starts uniform`);
    }
    if (s.observed !== undefined && !(s.observed.cites ?? []).length) bad(`${w}: observed without cites`);
  }
  // Rule 15.
  for (const e of g.effects ?? []) {
    if (e.evidence !== "published") bad(`effect "${e.trait}": evidence is "${e.evidence}"; an effect is published or not written`);
    if (!(e.cites ?? []).length) bad(`effect "${e.trait}": no cites`);
    if (!ids.includes(e.of)) bad(`effect "${e.trait}": "${e.of}" is not an allele of this locus`);
  }
}

// ---- Rules that span gene files ----
const at = (id) => (msg) => problems.push(`genes/${id}.json: ${msg}`);
// Interactions name real loci and real pairs.
for (const g of genes.values()) {
  for (const d of g.interactions?.depends_on ?? []) if (!genes.has(d)) at(g.id)(`depends on unknown locus "${d}"`);
}
if (anyFormat3) {
  // Rule 8.
  const sexLoci = [...genes.values()].filter((g) => g.inheritance === "sex_determining").map((g) => g.id);
  if (sexLoci.length !== 1) problems.push(`genes/: ${sexLoci.length} loci have inheritance "sex_determining" (${sexLoci.join(", ") || "none"}), expected exactly one`);
  // Rule 2, across loci: ids and aliases, ignoring case.
  const names = new Map();
  for (const g of genes.values()) names.set(g.id.toLowerCase(), g.id);
  for (const g of genes.values()) {
    for (const alias of g.aliases ?? []) {
      const k = alias.toLowerCase();
      if (names.has(k)) at(g.id)(names.get(k) === g.id ? `alias "${alias}" is listed twice or is the locus's own id` : `alias "${alias}" is already the id or an alias of "${names.get(k)}"`);
      else names.set(k, g.id);
    }
  }
  // Rule 5.
  for (const g of genes.values()) {
    const seenWith = new Set();
    for (const l of g.linkage ?? []) {
      const bad = at(g.id);
      if (seenWith.has(l.with)) bad(`linkage with "${l.with}" listed twice`);
      seenWith.add(l.with);
      const other = genes.get(l.with);
      if (l.with === g.id || !other) { bad(`linkage with unknown locus "${l.with}"`); continue; }
      const s = l.separation ?? {};
      if (!(s.percent >= 0 && s.percent <= 50)) bad(`linkage with "${l.with}": percent is ${s.percent}`);
      if (!FREQ_EVIDENCE.includes(s.evidence)) bad(`linkage with "${l.with}": evidence "${s.evidence}"`);
      if (s.evidence === "published" && !(s.cites ?? []).length) bad(`linkage with "${l.with}": published without cites`);
      if (s.evidence === "estimated" && !["physical distance", "none"].includes(s.basis)) bad(`linkage with "${l.with}": estimated without a basis`);
      if (g.chromosome === undefined || g.chromosome !== other.chromosome) bad(`linkage with "${l.with}": the two loci are not on the same chromosome`);
      const back = (other.linkage ?? []).find((x) => x.with === g.id);
      if (!back) bad(`linkage with "${l.with}": "${l.with}" does not list this locus`);
      else if (back.separation?.percent !== s.percent || back.separation?.evidence !== s.evidence) bad(`linkage with "${l.with}": the two files give different figures`);
    }
  }
  // Rule 10: no loop in what depends on what.
  const deps = new Map([...genes.values()].map((g) => [g.id, new Set([
    ...(g.interactions?.depends_on ?? []),
    ...[...(g.phenotypes ?? []), ...(g.conditions ?? [])].map((x) => x.requires?.locus).filter(Boolean),
  ])]));
  const state = new Map();
  const visit = (id, trail) => {
    if (state.get(id) === "done" || !deps.has(id)) return;
    if (state.get(id) === "open") { problems.push(`genes/${id}.json: the loci depend on each other in a loop (${[...trail.slice(trail.indexOf(id)), id].join(" -> ")})`); return; }
    state.set(id, "open");
    for (const d of deps.get(id)) visit(d, [...trail, id]);
    state.set(id, "done");
  };
  for (const id of deps.keys()) visit(id, []);
}

// ---- Breeds (knowledge/format.txt, BREEDS). Every pool names a real locus and pairs it can have. ----
const pairsOf = new Map([...genes.values()].map((g) => [g.id, new Set((g.genotypes ?? []).map((r) => key(r.alleles)))]));
const invalidOf = new Map([...genes.values()].map((g) => [g.id, new Set((g.alleles ?? []).filter((a) => a.quality === "invalid" || a.deprecated || a.placeholder).map((a) => a.id))]));
const isScore = (v) => (typeof v === "number" && v >= 1 && v <= 10) || (Array.isArray(v) && v.length === 2 && v.every((x) => typeof x === "number" && x >= 1 && x <= 10) && v[0] <= v[1]);
for (const { file, text, data: b } of breedFiles) {
  const bad = (msg) => problems.push(`breeds/${file}: ${msg}`);
  if (b.format !== 1 && b.format !== 2) { bad(`format is ${b.format}, expected 1 or 2`); continue; }
  const b2 = b.format === 2;
  if (`${b.id}.json` !== file) bad(`id "${b.id}" does not match the file name`);
  if (b.species !== "horse") bad(`species is "${b.species}"`);
  for (const f of ["name", "country"]) if (!b[f]) bad(`"${f}" is empty`);
  // Nothing that is not about the breed itself.
  if (/"(biomes|spawn[a-z_]*|price|commonness|kind)"/.test(text)) bad("has a field that is not part of the format");
  const s = b.scores ?? {};
  if (s.evidence !== "abstracted") bad(`scores evidence is "${s.evidence}"`);
  for (const f of ["speed", "jump", "health", "pull"]) if (!isScore(s[f])) bad(`score "${f}" is ${JSON.stringify(s[f])}`);
  const citeIds = checkCitations(b.citations, bad, b2);
  if (!Array.isArray(b.citations)) bad("no citations list");
  if (b2) {
    // Rule 17.
    if (typeof b.reviewed !== "boolean") bad(`"reviewed" is ${JSON.stringify(b.reviewed)}, expected true or false`);
    for (const c of b.country_code === undefined ? [] : [].concat(b.country_code)) if (!COUNTRY_CODES.has(c)) bad(`country_code "${c}" is not an ISO 3166-1 alpha-2 code`);
    for (const [k, m] of Object.entries(b.measurements ?? {})) {
      if (!Array.isArray(m.range) || !(m.range[0] <= m.range[1])) bad(`measurements ${k}: needs [low, high]`);
      for (const c of m.cites ?? []) if (!citeIds.has(c)) bad(`measurements ${k}: cites "${c}", which is not a citation of the file`);
    }
  }
  const checkPools = (pools, where) => {
    if (!Array.isArray(pools)) return bad(`${where}: no pools list`);
    const loci = new Set();
    for (const p of pools) {
      const w = `${where} ${p.locus}`;
      if (!genes.has(p.locus)) { bad(`${w}: unknown locus`); continue; }
      if (genes.get(p.locus).retired !== undefined) bad(`${w}: the locus is retired`);
      if (loci.has(p.locus)) bad(`${w}: locus listed twice`);
      loci.add(p.locus);
      if (b2) {
        checkTable3(p, genes.get(p.locus), w, bad, citeIds);
        // A published pool must not disagree with the gene file's own table for this breed.
        const theirs = (genes.get(p.locus).frequencies ?? []).find((t) => t.breed === b.id && t.evidence === "published");
        if (theirs && p.evidence === "published" && theirs.alleles && p.alleles) {
          const mine = new Map(p.alleles.map((r) => [r.allele, r.frequency]));
          for (const r of theirs.alleles) if (Math.abs((mine.get(r.allele) ?? 0) - r.frequency) > 0.005) bad(`${w}: allele "${r.allele}" is ${mine.get(r.allele) ?? 0} here and ${r.frequency} in the gene file's table for this breed`);
        }
        // An estimated pool that lies outside every published table the gene file has for
        // this breed is a warning: which of the two is right is not for a check to say.
        if (p.evidence === "estimated") {
          const g = genes.get(p.locus);
          const wild = (g.alleles ?? []).find((a) => a.wild_type)?.id;
          const published = (g.frequencies ?? []).filter((t) => t.breed === b.id && t.evidence === "published");
          const mine = alleleShares(p);
          for (const a of (g.alleles ?? []).map((x) => x.id)) {
            if (a === wild || !published.length) continue;
            const theirs = published.map((t) => alleleShares(t).get(a) ?? 0);
            const low = Math.min(...theirs), high = Math.max(...theirs), here = mine.get(a) ?? 0;
            if (here < low - 0.005 || here > high + 0.005) {
              warnings.push(`breeds/${file}: ${w}: the estimated pool gives allele "${a}" ${here.toFixed(4)}; the published ${published.length > 1 ? "tables" : "table"} for this breed in genes/${p.locus}.json ${published.length > 1 ? `give ${low.toFixed(4)} to ${high.toFixed(4)}` : `gives ${low.toFixed(4)}`}`);
            }
          }
        }
        continue;
      }
      if (!FREQ_EVIDENCE.includes(p.evidence)) bad(`${w}: evidence "${p.evidence}"`);
      let sum = 0;
      const seen = new Set();
      for (const row of p.genotypes ?? []) {
        const k = isPair(row.alleles) ? key(row.alleles) : "?";
        if (!pairsOf.get(p.locus).has(k)) bad(`${w}: ${k} is not a genotype of the locus`);
        if (seen.has(k)) bad(`${w}: ${k} listed twice`);
        for (const a of isPair(row.alleles) ? row.alleles : []) if (invalidOf.get(p.locus).has(a)) bad(`${w}: ${k} gives a share to the invalid allele "${a}"`);
        seen.add(k);
        if (!(row.percent >= 0)) bad(`${w}: ${k} percent is ${row.percent}`);
        sum += row.percent;
      }
      if (Math.abs(sum - 100) > 0.01) bad(`${w}: sums to ${Number(sum).toFixed(4)}, not 100`);
    }
  };
  checkPools(b.pools, "pools");
  if (b.strains !== undefined) {
    let share = 0;
    for (const st of b.strains) {
      if (!st.name) bad("a strain has no name");
      share += st.share;
      checkPools(st.pools, `strain "${st.name}"`);
    }
    if (Math.abs(share - 100) > 0.01) bad(`strain shares sum to ${share.toFixed(4)}, not 100`);
  }
}

// ---- Famous horses (knowledge/format.txt, FAMOUS HORSES; rule 19) ----
const LAYERS = ["tested", "appearance", "fictional"];
const BASIS = ["tested", "family", "shown", "breed", "assumed"];
const horses = new Map(horseFiles.map(({ data }) => [data.id, data]));
const sexLocus = [...genes.values()].find((g) => g.inheritance === "sex_determining");
for (const { file, data: h } of horseFiles) {
  const bad = (msg) => problems.push(`horses/${file}: ${msg}`);
  if (h.format !== 1) { bad(`format is ${h.format}, expected 1`); continue; }
  if (`${h.id}.json` !== file) bad(`id "${h.id}" does not match the file name`);
  if (h.species !== "horse") bad(`species is "${h.species}"`);
  if (!LAYERS.includes(h.layer)) bad(`layer is "${h.layer}"`);
  if (typeof h.reviewed !== "boolean") bad(`"reviewed" is missing`);
  if (!["high", "medium", "low"].includes(h.confidence)) bad(`confidence is "${h.confidence}"`);
  if (h.sex !== "mare" && h.sex !== "stallion") { bad(`sex is "${h.sex}"`); continue; }
  if (h.gelding && h.sex !== "stallion") bad("a gelding is written as sex stallion");
  if (h.breed !== undefined && !breedIds.has(h.breed)) bad(`breed "${h.breed}" is not in breeds/`);
  if (Number.isInteger(h.born) && Number.isInteger(h.died) && h.died < h.born) bad(`died ${h.died} before born ${h.born}`);
  const citeIds = checkCitations(h.citations, bad, true);
  if (!Array.isArray(h.citations) || !h.citations.length) bad("no citation");
  const genotype = h.genotype ?? {};
  const basis = h.basis ?? {};
  // The genotype: real loci in use, real pairs a living horse of this sex can have.
  for (const [locus, pair] of Object.entries(genotype)) {
    const g = genes.get(locus);
    const w = `genotype ${locus}`;
    if (!g) { bad(`${w}: no such locus in genes/`); continue; }
    if (g.retired) bad(`${w}: the locus is retired`);
    if (sexLocus && locus === sexLocus.id) bad(`${w}: sex is given by "sex", not in the genotype`);
    if (!isPair(pair)) { bad(`${w}: not a pair`); continue; }
    const unusable = invalidOf.get(locus);
    for (const a of pair) if (a !== null && unusable.has(a)) bad(`${w}: allele "${a}" is invalid or deprecated`);
    const linked = g.inheritance === "x_linked" || g.inheritance === "y_linked";
    const nulls = pair.filter((a) => a === null).length;
    if (!linked && nulls) bad(`${w}: null is only for the missing copy on a sex-linked locus`);
    if (g.inheritance === "x_linked" && nulls !== (h.sex === "stallion" ? 1 : 0)) bad(`${w}: a ${h.sex} has ${h.sex === "stallion" ? "one copy and null" : "two copies"} here`);
    if (g.inheritance === "y_linked" && h.sex === "mare") bad(`${w}: a mare has no copy at a y-linked locus; leave it out`);
    const row = (g.genotypes ?? []).find((r) => isPair(r.alleles) && key(r.alleles) === key(pair));
    if (!row) { bad(`${w}: ${pair.join("/")} is not a living pair of this locus`); continue; }
    const conditions = new Map((g.conditions ?? []).map((c) => [c.id, c]));
    for (const c of row.conditions ?? []) if (String(conditions.get(c)?.severity).startsWith("lethal")) bad(`${w}: ${pair.join("/")} carries the lethal condition "${c}"`);
  }
  // The basis: two words for every locus of the genotype, and only those.
  const gl = Object.keys(genotype).sort().join(" "), bl = Object.keys(basis).sort().join(" ");
  if (gl !== bl) bad(`genotype and basis name different loci (${gl} / ${bl})`);
  let tested = false;
  for (const [locus, words] of Object.entries(basis)) {
    if (!Array.isArray(words) || words.length !== 2 || words.some((x) => !BASIS.includes(x))) bad(`basis ${locus}: needs two of ${BASIS.join(", ")}`);
    else if (words.includes("tested")) tested = true;
  }
  // The layer follows from the basis and the work.
  if (h.layer === "tested" && !tested) bad(`layer is "tested" but no copy is`);
  if (h.layer !== "tested" && tested) bad(`a copy is "tested", so the layer is "tested", not "${h.layer}"`);
  if (h.layer === "tested" && !(h.tested_by ?? []).length) bad(`a tested horse names the source of the test in "tested_by"`);
  if (h.layer !== "tested" && h.tested_by !== undefined) bad(`"tested_by" is only for the tested layer`);
  for (const c of h.tested_by ?? []) if (!citeIds.has(c)) bad(`tested_by names citation "${c}", which is not in its citations`);
  if ((h.layer === "fictional") !== (h.work !== undefined)) bad(h.layer === "fictional" ? "a fictional horse names its \"work\"" : `"work" is only for the fictional layer`);
  // Parents that are records here: the right sex, older, and able to give the foal its pairs.
  for (const [role, sex] of [["dam", "mare"], ["sire", "stallion"]]) {
    const ref = h[role]?.horse;
    if (ref === undefined) continue;
    const p = horses.get(ref);
    if (!p) { bad(`${role} "${ref}" is not in horses/`); continue; }
    if (p.sex !== sex) bad(`${role} "${ref}" is a ${p.sex}`);
    if (Number.isInteger(p.born) && Number.isInteger(h.born) && p.born >= h.born) bad(`${role} "${ref}" was born ${p.born}, not before ${h.born}`);
  }
  const dam = horses.get(h.dam?.horse), sire = horses.get(h.sire?.horse);
  if (dam || sire) {
    const loci = new Set([...Object.keys(genotype), ...Object.keys(dam?.genotype ?? {}), ...Object.keys(sire?.genotype ?? {})]);
    for (const locus of loci) {
      const g = genes.get(locus);
      if (!g || g.inheritance !== "autosomal") continue;
      const wild = (g.alleles ?? []).find((a) => a.wild_type)?.id;
      const pairOf = (x) => x.genotype?.[locus] ?? [wild, wild];
      const [x, y] = pairOf(h);
      const from = (parent, a) => !parent || pairOf(parent).includes(a);
      if (!((from(dam, x) && from(sire, y)) || (from(dam, y) && from(sire, x)))) bad(`genotype ${locus}: ${x}/${y} cannot come from the ${[dam && "dam", sire && "sire"].filter(Boolean).join(" and ")} here`);
    }
  }
}

// ---- Whole-horse colour names (rule 16) ----
for (const { file, data: n } of nameFiles) {
  const bad = (msg) => problems.push(`names/${file}: ${msg}`);
  if (n.format !== 1) { bad(`format is ${n.format}, expected 1`); continue; }
  if (n.species !== "horse") bad(`species is "${n.species}"`);
  const terms = new Set(Object.keys(n.terms ?? {}));
  const usedTerms = new Set();
  const term = (t, where) => { usedTerms.add(t); if (!terms.has(t)) bad(`${where}: term "${t}" is not declared`); };
  const outcome = (r, where) => {
    const [locus, phenotype] = String(r).split(".");
    const g = genes.get(locus);
    if (!g) return bad(`${where}: unknown locus "${locus}"`);
    if (g.retired !== undefined) bad(`${where}: locus "${locus}" is retired`);
    if (!(g.phenotypes ?? []).some((p) => p.id === phenotype)) bad(`${where}: "${r}" is not an outcome of ${locus}`);
  };
  for (const list of ["base", "rewrites", "additions", "overrides"]) {
    (n[list] ?? []).forEach((rule, i) => {
      const where = `${list}[${i}]`;
      if (!(rule.when ?? []).length) bad(`${where}: no "when"`);
      for (const item of rule.when ?? []) {
        if (item.showing !== undefined) outcome(item.showing, where);
        else if (item.present !== undefined) outcome(item.present, where);
        else if (item.unnamed !== undefined) outcome(item.unnamed, where);
        else if (item.name !== undefined) term(item.name, where);
        else if (item.pigment !== undefined) {
          if (!["eumelanin", "pheomelanin"].includes(item.pigment)) bad(`${where}: pigment "${item.pigment}"`);
          if (!["absent", "points", "body", "whole"].includes(item.is)) bad(`${where}: pigment is "${item.is}"`);
        } else bad(`${where}: a "when" item that is none of showing, present, unnamed, pigment, name`);
      }
      if (list === "base" || list === "rewrites") term(rule.to, where);
      if (list === "additions") term(rule.add, where);
      if (list === "overrides") {
        for (const m of String(rule.text ?? "").matchAll(/\{([^}]*)\}/g)) if (m[1] !== "name") bad(`${where}: text uses "{${m[1]}}"; only {name} is known`);
        if (!rule.text) bad(`${where}: no text`);
      }
    });
  }
  for (const t of terms) if (!usedTerms.has(t)) bad(`term "${t}" is never used`);
}

const counted = `${genes.size} gene files and ${breedFiles.length} breed files` + (nameFiles.length ? ` and ${nameFiles.length} names file${nameFiles.length > 1 ? "s" : ""}` : "") +
  (horseFiles.length ? ` and ${horseFiles.length} horse files` : "");
if (problems.length) {
  for (const w of warnings) console.log(`warning: ${w}`);
  console.log(problems.join("\n"));
  console.log(`\n${problems.length} problem(s) in ${counted}`);
  process.exit(1);
}
for (const w of warnings) console.log(`warning: ${w}`);
console.log(`OK - ${counted} pass every check` + (warnings.length ? ` (${warnings.length} warning${warnings.length > 1 ? "s" : ""} above)` : ""));
