"""Open Equine Genetics: a small reader for the genes/, breeds/, names/ and horses/ JSON files.

One file, standard library only, Python 3.8 or newer. Copy it into your project.

    from open_equine_genetics import Database
    db = Database.load("path/to/open-equine-genetics")
    db.gene("extension").outcome("E", "e").phenotype.name    # "Wild type"
    db.colour_name({"extension": ("E", "e"), "matp": ("Cr", "N")})   # "buckskin"

It reads gene formats 2 and 3 side by side. The API is the same in every language in
apis/; apis/README.md describes it, and this file is the reference the others follow.
"""

import json
import math
import os
import random as _random
from dataclasses import dataclass, field
from typing import Callable, Dict, List, Optional, Sequence, Tuple

Pair = Tuple[Optional[str], Optional[str]]   # None is the missing copy on a sex-linked locus

MARE = "mare"
STALLION = "stallion"
GENERAL_POPULATION = "general population"
ABSENT = "absent"
PRESENT_NOT_SHOWING = "present_not_showing"
SHOWING = "showing"
SQRT3 = 1.7320508075688772


def _key(pair: Sequence[Optional[str]]) -> List[str]:
    return sorted("" if a is None else a for a in pair)


def same_pair(x: Sequence[Optional[str]], y: Sequence[Optional[str]]) -> bool:
    """True if two allele pairs are the same pair. Order within a pair carries no meaning."""
    return _key(x) == _key(y)


@dataclass
class Allele:
    id: str
    name: str
    wild_type: bool
    quality: Optional[str]      # "verified", "unverified", "abstracted", "invalid"; None on a placeholder
    placeholder: Optional[str]  # set only on the old stand-in "Y" of an x-linked locus
    aliases: List[str] = field(default_factory=list)
    composed_of: List[str] = field(default_factory=list)   # this id is one copy carrying these variants
    deprecated: bool = False    # kept as an id, never written into new data


@dataclass
class Phenotype:
    id: str
    name: str
    description: str
    changes_coat: bool
    documented: bool
    acts_on: List[dict] = field(default_factory=list)   # what it does to pigment (format 3)
    masks: Optional[dict] = None                         # what it hides (format 3)


@dataclass
class Condition:
    id: str
    name: str
    description: str
    severity: str  # "informational", "impairing", "lethal_in_early_life", "lethal_at_birth", "lethal_at_conception"


@dataclass
class GenotypeShare:
    alleles: Pair
    percent: float


@dataclass
class AlleleShare:
    allele: str
    frequency: float            # 0 to 1


@dataclass
class GenotypeTable:
    """A frequency table (in a gene file) or a gene pool (in a breed file).

    genotypes and alleles are both always filled: the one the file does not store is
    worked out from the other. stored says which the file holds.
    """
    locus: str
    population: Optional[str]   # who a gene file's table describes; None on a breed pool
    evidence: str               # "published" or "estimated"
    genotypes: List[GenotypeShare]
    alleles: List[AlleleShare] = field(default_factory=list)
    stored: str = "genotypes"   # "genotypes", "alleles" or "both"
    derived: Optional[str] = None


@dataclass
class Citation:
    source: str
    label: str
    url: str
    verified: bool
    id: Optional[str] = None


@dataclass
class Outcome:
    """What one allele pair at one locus does to a horse."""
    alleles: Pair                    # as the gene file writes the pair
    phenotype: Optional[Phenotype]   # None only for a nonviable pair with no phenotype given
    conditions: List[Condition]
    viable: bool                     # False: no living horse has this pair
    # Filled by Database.outcomes, which sees the whole horse:
    state: str = ABSENT              # ABSENT, PRESENT_NOT_SHOWING or SHOWING
    hidden_by: List[str] = field(default_factory=list)   # "<locus>.<phenotype>" of what hides it
    carried: Optional[Phenotype] = None   # the outcome that is there; differs from phenotype only when another locus hides it


@dataclass
class Offspring:
    alleles: Pair
    probability: float               # 0 to 1
    outcome: Optional[Outcome]       # None only if the pair is not in the gene file


@dataclass
class Match:
    kind: str                        # "locus" or "allele"
    locus: str
    allele: Optional[str] = None


@dataclass
class PigmentState:
    eumelanin: str                   # "absent", "points" or "whole"
    pheomelanin: str                 # "whole", "body" or "absent" (not seen)


@dataclass
class Gene:
    id: str
    name: str
    symbol: Optional[str]
    chromosome: Optional[str]
    evidence: str                    # "published" or "abstracted" (an abstracted locus is not a real gene)
    summary: str
    inheritance: str                 # "autosomal", "x_linked", "y_linked", "sex_determining"
    affects_coat: bool               # changes the hair coat
    affects_eye: bool                # changes how the eye looks (false where not given)
    alleles: List[Allele]
    phenotypes: List[Phenotype]
    conditions: List[Condition]
    frequencies: List[GenotypeTable]
    citations: List[Citation]
    raw: dict = field(repr=False)    # the whole file, for fields this reader does not model
    format: int = 2
    aliases: List[str] = field(default_factory=list)
    position: Optional[dict] = None
    linkage: List[dict] = field(default_factory=list)
    dosage: Optional[str] = None
    effects: List[dict] = field(default_factory=list)
    seed_values: List[dict] = field(default_factory=list)   # sorted by id
    retired: Optional[dict] = None
    replaces: List[str] = field(default_factory=list)

    def allele(self, allele_id: str) -> Optional[Allele]:
        return next((a for a in self.alleles if a.id == allele_id), None)

    def phenotype(self, phenotype_id: str) -> Optional[Phenotype]:
        return next((p for p in self.phenotypes if p.id == phenotype_id), None)

    def condition(self, condition_id: str) -> Optional[Condition]:
        return next((c for c in self.conditions if c.id == condition_id), None)

    def wild_type(self) -> Allele:
        return next(a for a in self.alleles if a.wild_type)

    def placeholder(self) -> Optional[Allele]:
        return next((a for a in self.alleles if a.placeholder), None)

    def sex_linked(self) -> bool:
        return self.inheritance in ("x_linked", "y_linked")

    def pair(self, a: Optional[str], b: Optional[str]) -> Pair:
        """The pair as format 3 writes it: the old placeholder id is read as None."""
        p = self.placeholder()
        if self.format >= 3 and p is not None:
            return (None if a == p.id else a, None if b == p.id else b)
        return (a, b)

    def outcome(self, a: Optional[str], b: Optional[str], context: Optional[Dict[str, Sequence[Optional[str]]]] = None) -> Optional[Outcome]:
        """The outcome of the pair a/b, or None if it is not a pair of this locus.

        context maps other locus ids to their pairs. Where this locus depends on others
        (its "interactions") and context gives all of them, the interaction table decides
        the phenotype; otherwise the result is the outcome with the other loci at wild type.
        """
        pair = self.pair(a, b)
        for row in self.raw["genotypes"]:
            if same_pair(row["alleles"], pair):
                return self._outcome(row, True, context)
        for row in self.raw.get("nonviable_genotypes", []):
            if same_pair(row["alleles"], pair):
                return self._outcome(row, False, context)
        return None

    def _outcome(self, row: dict, viable: bool, context) -> Outcome:
        phenotype_id = row.get("phenotype")
        interactions = self.raw.get("interactions")
        if viable and interactions and context and all(l in context for l in interactions["depends_on"]):
            for entry in interactions["table"]:
                if same_pair(entry["alleles"], row["alleles"]) and all(
                    locus in context and same_pair(pair, context[locus]) for locus, pair in entry["with"].items()
                ):
                    phenotype_id = entry["phenotype"]
                    break
        return Outcome(
            alleles=tuple(row["alleles"]),
            phenotype=self.phenotype(phenotype_id) if phenotype_id else None,
            conditions=[c for c in (self.condition(i) for i in row.get("conditions", [])) if c],
            viable=viable,
        )

    def cross(self, dam: Sequence[Optional[str]], sire: Sequence[Optional[str]]) -> List[Offspring]:
        """Every pair a foal of this dam and sire can get at this locus, with its chance.

        Each parent passes one of its two alleles, each with chance 1/2. On an x-linked
        locus the sire's missing copy (None) stands for passing his Y chromosome: those
        foals are colts. Nonviable pairs are included, marked by outcome.viable.
        """
        result: List[Offspring] = []
        for x in self.pair(dam[0], dam[1]):
            for y in self.pair(sire[0], sire[1]):
                existing = next((o for o in result if same_pair(o.alleles, (x, y))), None)
                if existing:
                    existing.probability += 0.25
                    continue
                outcome = self.outcome(x, y)
                result.append(Offspring(outcome.alleles if outcome else (x, y), 0.25, outcome))
        return result

    def frequency_table(self, population: str = GENERAL_POPULATION) -> Optional[GenotypeTable]:
        return next((t for t in self.frequencies if t.population == population), None)

    def genotype_table(self, population: str = GENERAL_POPULATION) -> Optional[List[GenotypeShare]]:
        """The pairs of a population with their percents: stored, or worked out from the
        allele frequencies by random mating."""
        t = self.frequency_table(population)
        return t.genotypes if t else None

    def allele_frequencies(self, population: str = GENERAL_POPULATION) -> Optional[List[AlleleShare]]:
        """The allele frequencies of a population: stored, or counted from the pairs."""
        t = self.frequency_table(population)
        return t.alleles if t else None

    def seed_value(self, seed_id: str) -> Optional[dict]:
        return next((s for s in self.seed_values if s["id"] == seed_id), None)

    def separation(self, other: str) -> float:
        """How often this locus and another are split when a copy is passed on, in per cent. 50 is unlinked."""
        return next((l["separation"]["percent"] for l in self.linkage if l["with"] == other), 50.0)


@dataclass
class Strain:
    name: str
    share: float
    pools: List[GenotypeTable]


@dataclass
class Breed:
    id: str
    name: str
    country: str
    description: Optional[str]
    scores: dict                     # estimated 1-10 scores, not measurements; evidence is always "abstracted"
    pools: List[GenotypeTable]
    strains: List[Strain]
    citations: List[Citation]
    raw: dict = field(repr=False)
    format: int = 1
    reviewed: bool = False           # whether the owner has checked this breed file (false in format 1)
    country_code: List[str] = field(default_factory=list)   # ISO 3166-1 alpha-2; several for a shared origin; empty where not given

    def strain(self, name: str) -> Optional[Strain]:
        return next((s for s in self.strains if s.name == name), None)

    def pool(self, locus: str, strain: Optional[str] = None) -> Optional[GenotypeTable]:
        """The breed's gene pool at a locus: the strain's if it has one there, else the breed's."""
        s = self.strain(strain) if strain else None
        for pools in ([s.pools] if s else []) + [self.pools]:
            for p in pools:
                if p.locus == locus:
                    return p
        return None


@dataclass
class Parent:
    name: str
    horse: Optional[str] = None      # the id of a record in horses/, where the parent has one


@dataclass
class FamousHorse:
    """One record of horses/: a named horse's genotype, how each copy is known, and who it is."""
    id: str
    name: str
    layer: str                       # "tested", "appearance" or "fictional"
    reviewed: bool                   # whether the owner has checked this record
    confidence: str                  # "high", "medium" or "low": a judgement, not a measurement
    sex: str                         # MARE or STALLION (a gelding is a stallion; see gelding)
    genotype: Dict[str, Pair]        # locus id -> pair, sorted by locus id; every other locus is wild type
    basis: Dict[str, Tuple[str, str]]   # locus id -> how each copy is known, sorted by locus id
    citations: List[Citation]
    raw: dict = field(repr=False)
    format: int = 1
    aliases: List[str] = field(default_factory=list)
    gelding: bool = False
    breed: Optional[str] = None
    work: Optional[dict] = None      # fictional layer: title, creator, year, medium
    sire: Optional[Parent] = None
    dam: Optional[Parent] = None
    tested_by: List[str] = field(default_factory=list)


@dataclass
class Horse:
    sex: str                         # MARE or STALLION
    breed: Optional[str]
    strain: Optional[str]
    genotype: Dict[str, Pair]        # locus id -> (copy from the dam, copy from the sire), every locus in use
    # locus id -> seed value id -> [value on the dam's copy, value on the sire's copy]; None where a copy carries none
    seeds: Dict[str, Dict[str, list]] = field(default_factory=dict)


@dataclass
class Foal:
    horse: Horse
    nonviable: List[str]             # loci at which the foal's pair cannot live
    lost_at: Optional[str] = None    # with survival asked for: the locus whose pair the foal did not survive


def sample(table: GenotypeTable, rng: Callable[[], float]) -> Optional[Pair]:
    """Draw one pair from a table. rng returns a float in [0, 1)."""
    total = 0.0
    for g in table.genotypes:  # added left to right, as every port does
        total += g.percent
    if total <= 0:
        return None
    target = rng() * total
    running = 0.0
    for g in table.genotypes:
        running += g.percent
        if target < running:
            return g.alleles
    return table.genotypes[-1].alleles


def _normal(rng: Callable[[], float]) -> float:
    """A number with mean 0 and spread 1, from four draws: the same in every port."""
    total = rng()
    total += rng()
    total += rng()
    total += rng()
    return (total - 2.0) * SQRT3


def start_seed_value(seed: dict, rng: Callable[[], float]):
    """A new copy's value for one seed value, by its "start"."""
    kind = seed["kind"]
    if kind == "category":
        values = seed["values"]
        return values[min(int(rng() * len(values)), len(values) - 1)]
    if kind == "side":
        return "left" if rng() < 0.5 else "right"
    if kind == "pattern":
        return int(rng() * 2147483648.0)
    lo, hi = float(seed["range"][0]), float(seed["range"][1])
    if seed["start"]["shape"] == "normal":
        x = seed["start"]["mean"] + seed["start"]["sd"] * _normal(rng)
        x = min(max(x, lo), hi)
        return int(math.floor(x + 0.5)) if kind == "integer" else x
    if kind == "integer":
        return int(lo) + min(int(rng() * (hi - lo + 1)), int(hi - lo))
    return lo + rng() * (hi - lo)


def inherit_seed_value(seed: dict, value, rng: Callable[[], float]):
    """The value a foal's copy gets from a parent's copy that had this value. None: a new start."""
    if value is None:
        return start_seed_value(seed, rng)
    if seed["kind"] in ("scalar", "integer"):
        drift = seed["inherit"].get("drift_sd", 0)
        if drift == 0:
            return value
        lo, hi = float(seed["range"][0]), float(seed["range"][1])
        x = value + drift * (hi - lo) * _normal(rng)
        x = min(max(x, lo), hi)
        return int(math.floor(x + 0.5)) if seed["kind"] == "integer" else x
    if rng() < seed["inherit"].get("redraw_chance", 0):
        return start_seed_value(seed, rng)
    return value


def inherit_seed_values(gene: Gene, allele: Optional[str], parent_values: Dict[str, object], rng: Callable[[], float]) -> Dict[str, object]:
    """The seed values of one copy passed to a foal, from the parent copy's values (seed id -> value)."""
    return {s["id"]: inherit_seed_value(s, parent_values.get(s["id"]), rng)
            for s in gene.seed_values if allele is not None and allele in s["on"]}


def combine_seed_values(gene: Gene, dam_copy: Dict[str, object], sire_copy: Dict[str, object]) -> Dict[str, object]:
    """One value per seed value for the horse, from its two copies' values, by each one's "combine"."""
    out: Dict[str, object] = {}
    for s in gene.seed_values:
        a, b = dam_copy.get(s["id"]), sire_copy.get(s["id"])
        if a is None and b is None:
            continue
        if a is None or b is None:
            out[s["id"]] = b if a is None else a
        elif s["combine"] == "sum":
            out[s["id"]] = a + b
        elif s["combine"] == "mean":
            out[s["id"]] = (a + b) / 2.0
        elif s["combine"] == "max":
            out[s["id"]] = b if b > a else a
        elif s["combine"] == "min":
            out[s["id"]] = b if b < a else a
        else:
            out[s["id"]] = a
    return out


_REGIONS = {"whole": {"body", "legs", "hair"}, "body": {"body"}, "points": {"legs", "hair"}, "hair_only": {"hair"}, "absent": set()}


class Database:
    def __init__(self, genes: Dict[str, Gene], breeds: Dict[str, Breed], names: Optional[Dict[str, dict]] = None,
                 famous_horses: Optional[Dict[str, FamousHorse]] = None):
        self.all_genes = genes                                                    # id -> Gene, sorted by id, retired loci included
        self.genes = {i: g for i, g in genes.items() if g.retired is None}        # the loci in use
        self.retired = {i: g for i, g in genes.items() if g.retired is not None}  # kept so stored data can be read
        self.breeds = breeds    # id -> Breed, sorted by id
        self.names = names or {}    # language -> the names file
        self.famous_horses = famous_horses or {}   # id -> FamousHorse, sorted by id

    @staticmethod
    def load(root: str) -> "Database":
        """Read every file in <root>/genes, <root>/breeds, <root>/names and <root>/horses. root is the repository folder."""
        genes = sorted((_gene(d) for d in _read_dir(os.path.join(root, "genes"))), key=lambda g: g.id)
        breeds = sorted((_breed(d) for d in _read_dir(os.path.join(root, "breeds"))), key=lambda b: b.id)
        names = {d["language"]: d for d in _read_dir(os.path.join(root, "names"))}
        famous = sorted((_famous_horse(d) for d in _read_dir(os.path.join(root, "horses"))), key=lambda h: h.id)
        return Database({g.id: g for g in genes}, {b.id: b for b in breeds}, names, {h.id: h for h in famous})

    def gene(self, gene_id: str) -> Optional[Gene]:
        """A locus by id, retired or not."""
        return self.all_genes.get(gene_id)

    def breed(self, breed_id: str) -> Optional[Breed]:
        return self.breeds.get(breed_id)

    def famous_horse(self, horse_id: str) -> Optional[FamousHorse]:
        """A record of horses/ by id. db.horse(h.genotype, h.sex) makes it a horse; db.complete fills in the wild type."""
        return self.famous_horses.get(horse_id)

    def sex_locus(self) -> Optional[Gene]:
        return next((g for g in self.genes.values() if g.inheritance == "sex_determining"), None)

    def find(self, name: str) -> List[Match]:
        """Loci and alleles by id or alias. Locus aliases ignore case; allele names do not ("E" is not "e")."""
        out = [Match("locus", g.id) for g in self.all_genes.values()
               if g.id == name or any(a.lower() == name.lower() for a in g.aliases)]
        for g in self.all_genes.values():
            out += [Match("allele", g.id, a.id) for a in g.alleles if a.id == name or name in a.aliases]
        return out

    # ---- one horse ----

    def sex_of(self, genotype: Dict[str, Sequence[Optional[str]]]) -> str:
        sex = self.sex_locus()
        if sex is None or sex.id not in genotype:
            return MARE
        o = sex.outcome(genotype[sex.id][0], genotype[sex.id][1])
        return STALLION if o is not None and o.phenotype is not None and o.phenotype.id == "male" else MARE

    def complete(self, genotype: Dict[str, Sequence[Optional[str]]], sex: Optional[str] = None) -> Dict[str, Pair]:
        """A pair at every locus in use, in id order: the given one, else the wild type.
        sex, if given, sets the sex locus. Loci this database does not have are dropped."""
        sex_gene = self.sex_locus()
        out: Dict[str, Pair] = {}
        if sex_gene is not None:
            wild = sex_gene.wild_type().id
            other = next(a.id for a in sex_gene.alleles if not a.wild_type)
            if sex is not None:
                out[sex_gene.id] = (wild, other) if sex == STALLION else (wild, wild)
            elif sex_gene.id in genotype:
                out[sex_gene.id] = tuple(genotype[sex_gene.id])
            else:
                out[sex_gene.id] = (wild, wild)
        male = self.sex_of(out) == STALLION if sex_gene is not None else sex == STALLION
        result: Dict[str, Pair] = {}
        for locus, gene in self.genes.items():
            if sex_gene is not None and locus == sex_gene.id:
                result[locus] = out[locus]
            elif locus in genotype:
                result[locus] = gene.pair(genotype[locus][0], genotype[locus][1])
            else:
                result[locus] = self._wild_pair(gene, male)
        return result

    @staticmethod
    def _wild_pair(gene: Gene, male: bool) -> Pair:
        wild = gene.wild_type().id
        if gene.format >= 3:
            if gene.inheritance == "x_linked":
                return (wild, None) if male else (wild, wild)
            if gene.inheritance == "y_linked":
                return (None, wild) if male else (None, None)
            return (wild, wild)
        placeholder = gene.placeholder()
        return (wild, placeholder.id) if placeholder is not None and male else (wild, wild)

    def _evaluate(self, genotype, newborn: bool):
        """Per locus of the genotype, in id order: (outcome, carried, shows before masks), then the pigment state."""
        loci = sorted(l for l in genotype if l in self.all_genes)
        outcomes = {l: self.all_genes[l].outcome(genotype[l][0], genotype[l][1], genotype) for l in loci}
        phen = {l: o.phenotype for l, o in outcomes.items() if o is not None and o.phenotype is not None}
        # The pigment state: "removes" first, then "restricts"; red is seen only where black is not.
        eumelanin, red_removed = "whole", False
        for l in loci:
            for act in (phen[l].acts_on if l in phen else []):
                if act["action"] == "removes":
                    if act["pigment"] in ("eumelanin", "both"):
                        eumelanin = "absent"
                    if act["pigment"] in ("pheomelanin", "both"):
                        red_removed = True
        for l in loci:
            for act in (phen[l].acts_on if l in phen else []):
                if act["action"] == "restricts" and act["pigment"] in ("eumelanin", "both") and eumelanin != "absent":
                    eumelanin = act["where"]
        pheomelanin = "absent" if red_removed else {"absent": "whole", "whole": "absent"}.get(eumelanin, "body")
        state = PigmentState(eumelanin, pheomelanin)
        where = {"eumelanin": eumelanin, "pheomelanin": pheomelanin}
        maskers = [(l, phen[l]) for l in loci if l in phen and phen[l].masks]
        rows = {}
        for l in loci:
            o = outcomes[l]
            if o is None:
                continue
            gene = self.all_genes[l]
            p = o.phenotype
            o.carried = p
            shows = False
            if p is None:
                o.state = ABSENT
            elif not p.changes_coat:
                plain = gene.outcome(genotype[l][0], genotype[l][1])
                interactions = gene.raw.get("interactions")
                if interactions and plain is not None and plain.phenotype is not None and plain.phenotype.id != p.id and plain.phenotype.changes_coat:
                    # Rule 6: the row's outcome is there, hidden by the loci the table depends on.
                    o.carried = plain.phenotype
                    o.state = PRESENT_NOT_SHOWING
                    o.hidden_by = [f"{d}.{phen[d].id}" for d in interactions["depends_on"] if d in phen]
                else:
                    o.state = ABSENT
            else:
                shows = True
                if p.acts_on:
                    shows = False
                    for act in p.acts_on:
                        pigments = ("eumelanin", "pheomelanin") if act["pigment"] == "both" else (act["pigment"],)
                        if act["action"] == "removes":
                            shows = True    # it is what took the pigment away
                        elif act["action"] == "restricts":
                            shows = shows or any(where[x] != "absent" for x in pigments if x == "eumelanin")
                        elif any(_REGIONS[act.get("where", "whole")] & _REGIONS[where[x]] for x in pigments):
                            shows = True
                    if not shows:
                        # What took the pigment away: every outcome that removes or restricts a pigment this one acts on.
                        mine = {x for act in p.acts_on for x in (("eumelanin", "pheomelanin") if act["pigment"] == "both" else (act["pigment"],))}
                        for other in loci:
                            if other in phen and other != l and any(
                                    a["action"] in ("removes", "restricts") and (a["pigment"] == "both" or a["pigment"] in mine)
                                    for a in phen[other].acts_on):
                                o.hidden_by.append(f"{other}.{phen[other].id}")
                o.state = SHOWING if shows else PRESENT_NOT_SHOWING
            if o.state != ABSENT:
                for m_locus, m_phen in maskers:
                    mask = m_phen.masks
                    if m_locus == l or (newborn and mask["onset"] == "progressive"):
                        continue
                    covers = gene.affects_coat if mask["what"] == "coat_colour" else l in mask["what"]
                    if not covers:
                        continue
                    if mask["onset"] == "progressive" and p is not None and p.masks and p.masks["onset"] == "birth":
                        continue
                    o.hidden_by.append(f"{m_locus}.{m_phen.id}")
                    if mask.get("complete", True):
                        o.state = PRESENT_NOT_SHOWING
            rows[l] = (o, shows)
        return rows, state

    def pigment_state(self, genotype: Dict[str, Sequence[Optional[str]]]) -> PigmentState:
        """Which pigment is where on this horse, before any dilution or white."""
        return self._evaluate(genotype, False)[1]

    def outcomes(self, genotype: Dict[str, Sequence[Optional[str]]], newborn: bool = False) -> Dict[str, Optional[Outcome]]:
        """The outcome at every locus in a genotype, with interactions between loci applied, and
        for each whether it shows: state, hidden_by and carried. newborn leaves the masks that
        come with age out."""
        rows, _ = self._evaluate(genotype, newborn)
        return {locus: (rows[locus][0] if locus in rows else None) for locus in genotype if locus in self.all_genes}

    def colour_name(self, genotype: Dict[str, Sequence[Optional[str]]], language: str = "en") -> Optional[str]:
        """The whole-horse colour name, by the rules of names/ for that language. None if there is no such file."""
        names = self.names.get(language)
        if names is None:
            return None
        rows, pigment = self._evaluate(genotype, False)

        def split(ref):
            locus, _, phenotype = ref.partition(".")
            return locus, phenotype

        def showing(ref):
            locus, phenotype = split(ref)
            row = rows.get(locus)
            return row is not None and row[1] and row[0].phenotype is not None and row[0].phenotype.id == phenotype

        def present(ref):
            locus, phenotype = split(ref)
            row = rows.get(locus)
            return row is not None and ((row[0].phenotype is not None and row[0].phenotype.id == phenotype)
                                        or (row[0].carried is not None and row[0].carried.id == phenotype))

        term: Optional[str] = None
        named: List[str] = []

        def holds(item):
            if "showing" in item:
                return showing(item["showing"])
            if "present" in item:
                return present(item["present"])
            if "unnamed" in item:
                return showing(item["unnamed"]) and item["unnamed"] not in named
            if "pigment" in item:
                return getattr(pigment, item["pigment"]) == item["is"]
            if "name" in item:
                return term == item["name"]
            return False

        def refs(rule):
            return [item.get("showing") or item.get("present") for item in rule["when"] if "showing" in item or "present" in item]

        for rule in names["base"]:
            if all(holds(item) for item in rule["when"]):
                term = rule["to"]
                named += refs(rule)
                break
        if term is None:
            return None
        for rule in names["rewrites"]:
            if all(holds(item) for item in rule["when"]):
                term = rule["to"]
                named += refs(rule)
        added: List[str] = []
        for rule in names["additions"]:
            if rule["add"] not in added and all(holds(item) for item in rule["when"]):
                added.append(rule["add"])
        text = " ".join(names["terms"][t] for t in [term] + added)
        for rule in names["overrides"]:
            if all(holds(item) for item in rule["when"]):
                return rule["text"].replace("{name}", text)
        return text

    # ---- drawing horses ----

    def genotype_table(self, locus: str, breed: Optional[str] = None, strain: Optional[str] = None) -> Optional[GenotypeTable]:
        """Where a horse's pair at a locus is drawn from: the breed (or strain) pool,
        else the gene's general-population table, else None."""
        b = self.breeds.get(breed) if breed else None
        table = b.pool(locus, strain) if b else None
        if table is None and locus in self.all_genes:
            table = self.all_genes[locus].frequency_table()
        return table

    def start_seed_values(self, genotype: Dict[str, Pair], rng: Callable[[], float]) -> Dict[str, Dict[str, list]]:
        """A "start" value for every seed value a horse's copies carry: loci in id order, seed
        values in id order, the dam's copy before the sire's."""
        seeds: Dict[str, Dict[str, list]] = {}
        for locus in sorted(genotype):
            gene = self.genes.get(locus)
            for s in (gene.seed_values if gene else []):
                values = [start_seed_value(s, rng) if a is not None and a in s["on"] else None for a in genotype[locus]]
                if values[0] is not None or values[1] is not None:
                    seeds.setdefault(locus, {})[s["id"]] = values
        return seeds

    def seed_values(self, horse: Horse) -> Dict[str, Dict[str, object]]:
        """One value per seed value for the horse: locus id -> seed value id -> value."""
        out = {}
        for locus, by_seed in horse.seeds.items():
            gene = self.genes[locus]
            out[locus] = combine_seed_values(gene, {k: v[0] for k, v in by_seed.items()}, {k: v[1] for k, v in by_seed.items()})
        return out

    def horse(self, genotype: Dict[str, Sequence[Optional[str]]], sex: Optional[str] = None, rng: Optional[Callable[[], float]] = None) -> Horse:
        """A horse from a stated genotype: every other locus at wild type, and a start value for
        each seed value it carries. Pairs are taken as (copy from the dam, copy from the sire)."""
        full = self.complete(genotype, sex)
        return Horse(self.sex_of(full) if self.sex_locus() is not None else (sex or MARE), None, None, full,
                     self.start_seed_values(full, rng or _random.random))

    def random_horse(self, breed: Optional[str] = None, sex: Optional[str] = None, strain: Optional[str] = None,
                     rng: Optional[Callable[[], float]] = None) -> Horse:
        """A random horse: a pair at every locus in use, and its seed values. With no breed, the
        general population. With no sex, the sex locus is drawn like any other.

        If the breed has strains and none is named, one is drawn by share. A locus with no table
        gets the wild-type pair. No invalid or deprecated allele and no retired locus is drawn.
        """
        rng = rng or _random.random
        b = self.breeds.get(breed) if breed else None
        if b is not None and b.strains and strain is None:
            shares = GenotypeTable("", None, "estimated", [GenotypeShare((s.name, s.name), s.share) for s in b.strains])
            drawn = sample(shares, rng)
            strain = drawn[0] if drawn else None
        genotype: Dict[str, Pair] = {}
        sex_gene = self.sex_locus()
        if sex_gene is not None:
            wild = sex_gene.wild_type().id
            if sex is None:
                genotype[sex_gene.id] = self._draw(sex_gene, MARE, self.genotype_table(sex_gene.id, breed, strain), rng)
                sex = self.sex_of(genotype)
            else:
                other = next(a.id for a in sex_gene.alleles if not a.wild_type)
                genotype[sex_gene.id] = (wild, other) if sex == STALLION else (wild, wild)
        elif sex is None:
            sex = MARE
        for locus, gene in self.genes.items():
            if sex_gene is None or locus != sex_gene.id:
                genotype[locus] = self._draw(gene, sex, self.genotype_table(locus, breed, strain), rng)
        genotype = {locus: genotype[locus] for locus in sorted(genotype)}
        return Horse(sex, breed, strain, genotype, self.start_seed_values(genotype, rng))

    def _draw(self, gene: Gene, sex: str, table: Optional[GenotypeTable], rng) -> Pair:
        male = sex == STALLION
        if table is not None:
            unusable = {a.id for a in gene.alleles if a.quality == "invalid" or a.deprecated}
            rows = [g for g in table.genotypes if not any(a in unusable for a in g.alleles)]
            placeholder = gene.placeholder()
            if gene.format >= 3 and gene.sex_linked():
                rows = [g for g in rows if (None in g.alleles) == male]
            elif gene.format < 3 and placeholder is not None:
                rows = [g for g in rows if (placeholder.id in g.alleles) == male]
            table = GenotypeTable(table.locus, table.population, table.evidence, rows)
        pair = sample(table, rng) if table is not None else None
        return pair if pair is not None else self._wild_pair(gene, male)

    def cross(self, dam: Horse, sire: Horse, rng: Optional[Callable[[], float]] = None, phased: bool = True, survival: bool = False) -> Foal:
        """One foal of two whole horses.

        Its sex comes from the sex locus. Each parent passes one copy at every locus. Linked
        loci are passed together when phased is true (the parents' pairs are then read as
        (copy from the dam, copy from the sire)), and split as often as their separation
        says. A pair that cannot live is reported in nonviable, not redrawn. With survival,
        a pair with a stated chance of living is tested, and lost_at names the first lost.
        """
        rng = rng or _random.random
        genotype: Dict[str, Pair] = {}
        passed: Dict[str, Tuple[int, int]] = {}
        sex_gene = self.sex_locus()
        male = False
        if sex_gene is not None:
            d = dam.genotype.get(sex_gene.id) or self._wild_pair(sex_gene, False)
            s = sire.genotype.get(sex_gene.id) or (sex_gene.wild_type().id, next(a.id for a in sex_gene.alleles if not a.wild_type))
            i = 0 if rng() < 0.5 else 1
            j = 0 if rng() < 0.5 else 1
            genotype[sex_gene.id] = (d[i], s[j])
            passed[sex_gene.id] = (i, j)
            male = self.sex_of(genotype) == STALLION
        done = set(genotype)
        for locus in self.genes:
            if locus in done:
                continue
            group = [locus]
            if phased:
                # Everything linked to this locus, directly or through another, in id order.
                grow = True
                while grow:
                    grow = False
                    for other, gene in self.genes.items():
                        if other not in group and other not in done and any(l["with"] in group for l in gene.linkage):
                            group.append(other)
                            grow = True
                group.sort()
            sides = []
            for parent in (dam, sire):
                side, chosen = 0, []
                for k, member in enumerate(group):
                    u = rng()
                    if k == 0:
                        side = 0 if u < 0.5 else 1
                    elif u * 100.0 < self.genes[member].separation(group[k - 1]):
                        side = 1 - side
                    chosen.append(side)
                sides.append(chosen)
            for k, member in enumerate(group):
                gene = self.genes[member]
                d = dam.genotype.get(member) or self._wild_pair(gene, False)
                s = sire.genotype.get(member) or self._wild_pair(gene, True)
                d, s = gene.pair(d[0], d[1]), gene.pair(s[0], s[1])
                i, j = sides[0][k], sides[1][k]
                if gene.format >= 3 and gene.sex_linked():
                    # The sire has one copy: it goes to his daughters (x-linked) or his sons (y-linked).
                    j = 0 if s[0] is not None else 1
                    gives = (not male) if gene.inheritance == "x_linked" else male
                    from_sire = s[j] if gives else None
                    from_dam = d[i] if gene.inheritance == "x_linked" else None
                    genotype[member] = (from_dam, from_sire)
                else:
                    genotype[member] = (d[i], s[j])
                passed[member] = (i, j)
                done.add(member)
        genotype = {locus: genotype[locus] for locus in sorted(genotype)}
        nonviable = []
        for locus, pair in genotype.items():
            o = self.genes[locus].outcome(pair[0], pair[1])
            if o is not None and not o.viable:
                nonviable.append(locus)
        lost_at = None
        if survival:
            for locus, pair in genotype.items():
                row = next((r for r in self.genes[locus].raw["genotypes"] if same_pair(r["alleles"], pair)), None)
                if row is None or "survival" not in row:
                    continue
                chance = row["survival"]
                if isinstance(chance, list):
                    chance = (chance[0] + chance[1]) / 2.0
                if rng() >= chance:
                    lost_at = locus
                    break
        seeds: Dict[str, Dict[str, list]] = {}
        for locus, pair in genotype.items():
            for s in self.genes[locus].seed_values:
                values = []
                for c, parent in enumerate((dam, sire)):
                    if pair[c] is None or pair[c] not in s["on"]:
                        values.append(None)
                        continue
                    theirs = parent.seeds.get(locus, {}).get(s["id"])
                    values.append(inherit_seed_value(s, theirs[passed[locus][c]] if theirs else None, rng))
                if values[0] is not None or values[1] is not None:
                    seeds.setdefault(locus, {})[s["id"]] = values
        sex = STALLION if male else MARE
        return Foal(Horse(sex, None, None, genotype, seeds), nonviable, lost_at)


def _read_dir(path: str) -> List[dict]:
    out = []
    if not os.path.isdir(path):
        return out
    for name in sorted(os.listdir(path)):
        if name.endswith(".json"):
            with open(os.path.join(path, name), encoding="utf-8") as f:
                out.append(json.load(f))
    return out


def _table(d: dict, locus: str, population: Optional[str], allele_order: List[str], inheritance: str) -> GenotypeTable:
    genotypes = [GenotypeShare(tuple(g["alleles"]), g["percent"]) for g in d.get("genotypes", [])]
    alleles = [AlleleShare(a["allele"], a["frequency"]) for a in d.get("alleles", [])]
    stored = "both" if genotypes and alleles else ("alleles" if alleles else "genotypes")
    if not genotypes:
        # Random mating: a pair of one allele is its frequency squared, a pair of two is twice the product.
        for i, a in enumerate(alleles):
            for b in alleles[i:]:
                percent = a.frequency * a.frequency * 100.0 if a is b else 2.0 * a.frequency * b.frequency * 100.0
                if inheritance != "y_linked":
                    genotypes.append(GenotypeShare((a.allele, b.allele), percent))
        if inheritance in ("x_linked", "y_linked"):
            genotypes += [GenotypeShare((a.allele, None), a.frequency * 100.0) for a in alleles]
    elif not alleles:
        # Counted: each copy of an allele in a pair counts the pair's percent once.
        total = 0.0
        for g in genotypes:
            for a in g.alleles:
                if a is not None:
                    total += g.percent
        for allele in allele_order:
            count, seen = 0.0, False
            for g in genotypes:
                for a in g.alleles:
                    if a == allele:
                        count += g.percent
                        seen = True
            if seen and total > 0:
                alleles.append(AlleleShare(allele, count / total))
    return GenotypeTable(locus, population, d["evidence"], genotypes, alleles, stored, d.get("derived"))


def _citations(d: dict) -> List[Citation]:
    return [Citation(c["source"], c["label"], c["url"], c["verified"], c.get("id")) for c in d.get("citations", [])]


def _gene(d: dict) -> Gene:
    if d.get("format") not in (2, 3):
        raise ValueError(f"genes/{d.get('id')}.json: format {d.get('format')!r} is not one this reader knows (2 and 3)")
    order = [a["id"] for a in d["alleles"]]
    return Gene(
        id=d["id"], name=d["name"], symbol=d.get("symbol"), chromosome=d.get("chromosome"),
        evidence=d["evidence"], summary=d["summary"], inheritance=d["inheritance"],
        affects_coat=d["affects_coat"], affects_eye=d.get("affects_eye", False),
        alleles=[Allele(a["id"], a["name"], a["wild_type"], a.get("quality"), a.get("placeholder"),
                        a.get("aliases", []), a.get("composed_of", []), a.get("deprecated", False))
                 for a in d["alleles"]],
        phenotypes=[Phenotype(p["id"], p["name"], p["description"], p["changes_coat"], p.get("documented", True),
                              p.get("acts_on", []), p.get("masks"))
                    for p in d["phenotypes"]],
        conditions=[Condition(c["id"], c["name"], c["description"], c["severity"]) for c in d.get("conditions", [])],
        frequencies=[_table(t, d["id"], t["population"], order, d["inheritance"]) for t in d["frequencies"]],
        citations=_citations(d),
        raw=d,
        format=d["format"], aliases=d.get("aliases", []), position=d.get("position"), linkage=d.get("linkage", []),
        dosage=d.get("dosage"), effects=d.get("effects", []),
        seed_values=sorted(d.get("seed_values", []), key=lambda s: s["id"]),
        retired=d.get("retired"), replaces=d.get("replaces", []),
    )


def _breed(d: dict) -> Breed:
    if d.get("format") not in (1, 2):
        raise ValueError(f"breeds/{d.get('id')}.json: format {d.get('format')!r} is not one this reader knows (1 and 2)")
    pool = lambda p: _table(p, p["locus"], None, [], "autosomal")
    code = d.get("country_code")
    return Breed(
        id=d["id"], name=d["name"], country=d["country"], description=d.get("description"),
        scores=d["scores"],
        pools=[pool(p) for p in d["pools"]],
        strains=[Strain(s["name"], s["share"], [pool(p) for p in s["pools"]])
                 for s in d.get("strains", [])],
        citations=_citations(d),
        raw=d,
        format=d["format"], reviewed=d.get("reviewed", False),
        country_code=[code] if isinstance(code, str) else list(code or []),
    )


def _famous_horse(d: dict) -> FamousHorse:
    if d.get("format") != 1:
        raise ValueError(f"horses/{d.get('id')}.json: format {d.get('format')!r} is not one this reader knows (1)")
    parent = lambda p: Parent(p["name"], p.get("horse")) if p else None
    return FamousHorse(
        id=d["id"], name=d["name"], layer=d["layer"], reviewed=d["reviewed"], confidence=d["confidence"],
        sex=d["sex"],
        genotype={l: tuple(d["genotype"][l]) for l in sorted(d["genotype"])},
        basis={l: tuple(d["basis"][l]) for l in sorted(d["basis"])},
        citations=_citations(d),
        raw=d,
        format=d["format"], aliases=d.get("aliases", []), gelding=d.get("gelding", False), breed=d.get("breed"),
        work=d.get("work"), sire=parent(d.get("sire")), dam=parent(d.get("dam")), tested_by=d.get("tested_by", []),
    )
