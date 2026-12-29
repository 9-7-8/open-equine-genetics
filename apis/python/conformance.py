"""Prints the conformance report described in apis/README.md. Every port prints the same.

    python conformance.py ../..
"""

import json
import os
import sys

from open_equine_genetics import MARE, STALLION, Database, combine_seed_values


def al(a):
    return "-" if a is None else a


def pair(p):
    return f"{al(p[0])}/{al(p[1])}"


def phen(outcome):
    return outcome.phenotype.id if outcome and outcome.phenotype else "-"


def join(items, sep=","):
    items = list(items)
    return sep.join(items) if items else "-"


def value(v):
    if v is None:
        return "-"
    return f"{v:.6f}" if isinstance(v, float) else str(v)


def lcg(seed):
    """The random source of the report: the same numbers in every port."""
    state = [seed]

    def rng():
        state[0] = (state[0] * 1103515245 + 12345) % 2147483648
        return state[0] / 2147483648.0
    return rng


def core(db, out):
    out.append("== core")
    for gene in db.all_genes.values():
        rows = gene.raw["genotypes"]
        nonviable = gene.raw.get("nonviable_genotypes", [])
        out.append(f"gene {gene.id} {gene.inheritance} {gene.evidence} alleles={len(gene.alleles)}")
        for row in rows + nonviable:
            o = gene.outcome(row["alleles"][1], row["alleles"][0])
            out.append(f"  outcome {pair(o.alleles)} -> {phen(o)} [{','.join(c.id for c in o.conditions)}]"
                       f" viable={'true' if o.viable else 'false'}")
        for entry in gene.raw.get("interactions", {}).get("table", []):
            context = dict(entry["with"])
            o = gene.outcome(entry["alleles"][0], entry["alleles"][1], context)
            out.append(f"  with {','.join(l + '=' + pair(p) for l, p in entry['with'].items())}"
                       f" : {pair(o.alleles)} -> {phen(o)}")
        # The dam is the first mare's pair, the sire the last stallion's, heterozygous where possible.
        placeholder = gene.placeholder()
        missing = (lambda p: None in p) if gene.format >= 3 else (lambda p: placeholder is not None and placeholder.id in p)
        linked = gene.sex_linked()
        mares = [r["alleles"] for r in rows if not linked or not missing(r["alleles"])]
        sires = [r["alleles"] for r in rows if not linked or missing(r["alleles"])]
        dam = ([p for p in mares if p[0] != p[1]] or mares)[0]
        sire = ([p for p in sires if p[0] != p[1]] or sires)[-1]
        out.append(f"  cross {pair(dam)} x {pair(sire)}")
        for child in gene.cross(dam, sire):
            out.append(f"    {pair(child.alleles)} {child.probability:.6f} {phen(child.outcome)}")
    for i, breed in enumerate(db.breeds.values()):
        out.append(f"breed {breed.id} strains={len(breed.strains)} format={breed.format} reviewed={'true' if breed.reviewed else 'false'}"
                   f" country_code={'|'.join(breed.country_code) or '-'}")
        for sex in (MARE, STALLION) if i < 3 else (MARE,):
            horse = db.random_horse(breed.id, sex, rng=lambda: 0.5)
            out.append(f"  horse {horse.sex} strain={horse.strain or '-'}")
            outcomes = db.outcomes(horse.genotype)
            for locus, p in horse.genotype.items():
                out.append(f"    {locus} {pair(p)} {phen(outcomes[locus])}")


def fields(db, out):
    out.append("== fields")
    for g in db.all_genes.values():
        pos = g.position
        position = "-" if pos is None else f"{pos['assembly']}:{pos['chromosome']}:{pos['start']}-{pos.get('end', pos['start'])}"
        linkage = join(f"{l['with']}:{l['separation']['percent']:.4f}:{l['separation']['evidence']}" for l in g.linkage)
        out.append(f"locus {g.id} format={g.format} retired={'true' if g.retired is not None else 'false'} dosage={g.dosage or '-'}"
                   f" aliases={join(g.aliases, '|')} position={position} replaces={join(g.replaces)} linkage={linkage}"
                   f" seeds={join(s['id'] + ':' + s['kind'] for s in g.seed_values)} effects={len(g.effects)}")
        for a in g.alleles:
            if a.aliases or a.composed_of or a.deprecated:
                out.append(f"  allele {a.id} aliases={join(a.aliases, '|')} composed_of={join(a.composed_of, '+')}"
                           f" deprecated={'true' if a.deprecated else 'false'}")


def frequencies(db, out):
    out.append("== frequencies")
    for g in db.all_genes.values():
        for t in g.frequencies:
            out.append(f"table {g.id} | {t.population} | stored={t.stored} derived={t.derived or '-'}")
            for a in g.allele_frequencies(t.population):
                out.append(f"  allele {a.allele} {a.frequency:.6f}")
            for row in g.genotype_table(t.population):
                out.append(f"  genotype {pair(row.alleles)} {row.percent:.6f}")


def seed_lines(db, horse, out):
    for locus in sorted(horse.seeds):
        gene = db.genes[locus]
        by_seed = horse.seeds[locus]
        combined = combine_seed_values(gene, {k: v[0] for k, v in by_seed.items()}, {k: v[1] for k, v in by_seed.items()})
        for seed_id in sorted(by_seed):
            v = by_seed[seed_id]
            out.append(f"  seed {locus} {seed_id} {value(v[0])} {value(v[1])} combined={value(combined.get(seed_id))}")


def tests(db, t, out):
    out.append("== find")
    for name in t.get("find", []):
        found = db.find(name)
        out.append(f"find {name} -> " + join((m.locus if m.kind == "locus" else f"{m.locus}/{m.allele}") + ":" + m.kind for m in found))
    out.append("== horses")
    by_id = {}
    for h in t.get("horses", []):
        genotype = db.complete({k: tuple(v) for k, v in h["genotype"].items()})
        by_id[h["id"]] = h
        pigment = db.pigment_state(genotype)
        out.append(f"horse {h['id']} sex={db.sex_of(genotype)}")
        out.append(f"  pigment eumelanin={pigment.eumelanin} pheomelanin={pigment.pheomelanin}")
        grown = db.outcomes(genotype)
        newborn = db.outcomes(genotype, True)
        for locus, o in grown.items():
            if o is not None and o.state != "absent":
                out.append(f"  {locus} {pair(genotype[locus])} {phen(o)} {o.state} carried={o.carried.id} hidden_by={join(o.hidden_by)}")
        for locus, o in newborn.items():
            if o is not None and o.state != grown[locus].state:
                out.append(f"  newborn {locus} {o.state} hidden_by={join(o.hidden_by)}")
        name = db.colour_name(genotype, "en")
        out.append(f"  name {name if name is not None else '-'}")
    out.append("== random")
    for r in t.get("random", []):
        horse = db.random_horse(r.get("breed"), r.get("sex"), r.get("strain"), lcg(r["seed"]))
        out.append(f"random {r['id']} sex={horse.sex} strain={horse.strain or '-'}")
        for locus, p in horse.genotype.items():
            out.append(f"  {locus} {pair(p)}")
        seed_lines(db, horse, out)
    out.append("== cross")
    for c in t.get("crosses", []):
        rng = lcg(c["seed"])
        dam = db.horse({k: tuple(v) for k, v in by_id[c["dam"]]["genotype"].items()}, MARE, rng)
        sire = db.horse({k: tuple(v) for k, v in by_id[c["sire"]]["genotype"].items()}, STALLION, rng)
        foal = db.cross(dam, sire, rng, c.get("phased", True))
        out.append(f"cross {c['id']} sex={foal.horse.sex} nonviable={join(foal.nonviable)}")
        for parent, label in ((dam, "dam"), (sire, "sire")):
            for locus in c.get("show", []):
                if locus in parent.genotype:
                    out.append(f"  {label} {locus} {pair(parent.genotype[locus])}")
        for locus in c.get("show", []):
            if locus in foal.horse.genotype:
                out.append(f"  foal {locus} {pair(foal.horse.genotype[locus])}")
        seed_lines(db, foal.horse, out)


def famous(db, out):
    out.append("== famous")
    for h in db.famous_horses.values():
        out.append(f"famous {h.id} format={h.format} layer={h.layer} confidence={h.confidence}"
                   f" reviewed={'true' if h.reviewed else 'false'} sex={h.sex} gelding={'true' if h.gelding else 'false'}"
                   f" breed={h.breed or '-'} work={h.work['medium'] if h.work else '-'}"
                   f" dam={(h.dam.horse if h.dam else None) or '-'} sire={(h.sire.horse if h.sire else None) or '-'}"
                   f" tested_by={join(h.tested_by)} citations={len(h.citations)}")
        for locus, p in h.genotype.items():
            out.append(f"  {locus} {pair(p)} {h.basis[locus][0]}/{h.basis[locus][1]}")
        out.append(f"  name {db.colour_name(db.complete(h.genotype, h.sex)) or '-'}")


def main(root):
    db = Database.load(root)
    out = []
    core(db, out)
    fields(db, out)
    frequencies(db, out)
    path = os.path.join(root, "apis", "test-horses.json")
    if os.path.isfile(path):
        with open(path, encoding="utf-8") as f:
            tests(db, json.load(f), out)
    if db.famous_horses:
        famous(db, out)
    sys.stdout.buffer.write(("\n".join(out) + "\n").encode("utf-8"))


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "../..")
