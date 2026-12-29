/*
 * Prints the conformance report described in apis/README.md. Every port prints the same.
 *
 *     java Conformance.java ../..                  (Java 22 or newer)
 *     javac -d out *.java && java -cp out Conformance ../..
 */

import java.io.IOException;
import java.math.BigDecimal;
import java.math.RoundingMode;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.TreeSet;
import java.util.function.DoubleSupplier;

public class Conformance {
    static String phen(OpenEquineGenetics.Outcome o) {
        return o != null && o.phenotype() != null ? o.phenotype().id() : "-";
    }

    @SuppressWarnings("unchecked")
    static List<Object> list(Object o) {
        return o instanceof List ? (List<Object>) o : Collections.emptyList();
    }

    @SuppressWarnings("unchecked")
    static Map<String, Object> obj(Object o) {
        return o instanceof Map ? (Map<String, Object>) o : Collections.emptyMap();
    }

    static OpenEquineGenetics.Pair pair(Object jsonPair) {
        List<Object> l = list(jsonPair);
        return new OpenEquineGenetics.Pair((String) l.get(0), (String) l.get(1));
    }

    static String join(List<String> items, String sep) {
        return items.isEmpty() ? "-" : String.join(sep, items);
    }

    static String or(String s) {
        return s == null || s.isEmpty() ? "-" : s;
    }

    /** Fixed-point with that many decimals, rounded half to even on the exact binary value. */
    static String fixed(double x, int decimals) {
        String s = new BigDecimal(x).setScale(decimals, RoundingMode.HALF_EVEN).toPlainString();
        boolean negative = x < 0 || (x == 0 && 1 / x < 0);
        return negative && !s.startsWith("-") ? "-" + s : s;
    }

    /** A seed value: six decimals for a scalar, a whole number or a word otherwise. */
    static String value(Object v) {
        if (v == null) return "-";
        return v instanceof Double d ? fixed(d, 6) : v.toString();
    }

    /** The random source of the report: the same numbers in every port. */
    static DoubleSupplier lcg(long seed) {
        long[] state = {seed};
        return () -> {
            state[0] = Long.remainderUnsigned(state[0] * 1103515245L + 12345L, 2147483648L);
            return state[0] / 2147483648.0;
        };
    }

    static Map<String, OpenEquineGenetics.Pair> genotype(Object json) {
        Map<String, OpenEquineGenetics.Pair> out = new LinkedHashMap<>();
        obj(json).forEach((locus, p) -> out.put(locus, pair(p)));
        return out;
    }

    static void core(OpenEquineGenetics.Database db, List<String> out) {
        out.add("== core");
        for (var gene : db.allGenes().values()) {
            List<Object> rows = list(gene.raw().get("genotypes"));
            List<Object> all = new ArrayList<>(rows);
            all.addAll(list(gene.raw().get("nonviable_genotypes")));
            out.add("gene " + gene.id() + " " + gene.inheritance() + " " + gene.evidence() + " alleles=" + gene.alleles().size());
            for (Object row : all) {
                var p = pair(obj(row).get("alleles"));
                var o = gene.outcome(p.b(), p.a());
                List<String> ids = o.conditions().stream().map(OpenEquineGenetics.Condition::id).toList();
                out.add("  outcome " + o.alleles() + " -> " + phen(o) + " [" + String.join(",", ids) + "] viable=" + o.viable());
            }
            for (Object e : list(obj(gene.raw().get("interactions")).get("table"))) {
                Map<String, OpenEquineGenetics.Pair> context = genotype(obj(e).get("with"));
                var p = pair(obj(e).get("alleles"));
                var o = gene.outcome(p.a(), p.b(), context);
                List<String> with = new ArrayList<>();
                context.forEach((locus, cp) -> with.add(locus + "=" + cp));
                out.add("  with " + String.join(",", with) + " : " + o.alleles() + " -> " + phen(o));
            }
            // The dam is the first mare's pair, the sire the last stallion's, heterozygous where possible.
            var placeholder = gene.placeholder();
            boolean linked = gene.sexLinked();
            List<OpenEquineGenetics.Pair> mares = new ArrayList<>(), sires = new ArrayList<>();
            for (Object row : rows) {
                var p = pair(obj(row).get("alleles"));
                boolean missing = gene.format() >= 3 ? p.contains(null) : placeholder != null && p.contains(placeholder.id());
                if (!linked || !missing) mares.add(p);
                if (!linked || missing) sires.add(p);
            }
            var hetMares = mares.stream().filter(p -> !Objects.equals(p.a(), p.b())).toList();
            var hetSires = sires.stream().filter(p -> !Objects.equals(p.a(), p.b())).toList();
            var dam = (hetMares.isEmpty() ? mares : hetMares).get(0);
            var sireList = hetSires.isEmpty() ? sires : hetSires;
            var sire = sireList.get(sireList.size() - 1);
            out.add("  cross " + dam + " x " + sire);
            for (var child : gene.cross(dam, sire)) {
                out.add("    " + child.alleles() + " " + fixed(child.probability(), 6) + " " + phen(child.outcome()));
            }
        }
        int i = 0;
        for (var breed : db.breeds().values()) {
            out.add("breed " + breed.id() + " strains=" + breed.strains().size() + " format=" + breed.format()
                    + " reviewed=" + breed.reviewed()
                    + " country_code=" + (breed.countryCode().isEmpty() ? "-" : String.join("|", breed.countryCode())));
            List<String> sexes = i < 3 ? List.of(OpenEquineGenetics.MARE, OpenEquineGenetics.STALLION)
                                       : List.of(OpenEquineGenetics.MARE);
            for (String sex : sexes) {
                var horse = db.randomHorse(breed.id(), sex, null, () -> 0.5);
                out.add("  horse " + horse.sex() + " strain=" + or(horse.strain()));
                var outcomes = db.outcomes(horse.genotype());
                horse.genotype().forEach((locus, p) -> out.add("    " + locus + " " + p + " " + phen(outcomes.get(locus))));
            }
            i++;
        }
    }

    static void fields(OpenEquineGenetics.Database db, List<String> out) {
        out.add("== fields");
        for (var g : db.allGenes().values()) {
            var pos = g.position();
            String position = pos == null ? "-" : pos.assembly() + ":" + pos.chromosome() + ":" + pos.start() + "-"
                    + (pos.end() != null ? pos.end() : pos.start());
            List<String> linkage = new ArrayList<>(), seeds = new ArrayList<>();
            for (var l : g.linkage()) linkage.add(l.with() + ":" + fixed(l.percent(), 4) + ":" + l.evidence());
            for (var s : g.seedValues()) seeds.add(s.id() + ":" + s.kind());
            boolean retired = g.retired() != null && !g.retired().isEmpty();
            out.add("locus " + g.id() + " format=" + g.format() + " retired=" + retired + " dosage=" + or(g.dosage())
                    + " aliases=" + join(g.aliases(), "|") + " position=" + position + " replaces=" + join(g.replaces(), ",")
                    + " linkage=" + join(linkage, ",") + " seeds=" + join(seeds, ",") + " effects=" + g.effects().size());
            for (var a : g.alleles()) {
                if (!a.aliases().isEmpty() || !a.composedOf().isEmpty() || a.deprecated()) {
                    out.add("  allele " + a.id() + " aliases=" + join(a.aliases(), "|") + " composed_of="
                            + join(a.composedOf(), "+") + " deprecated=" + a.deprecated());
                }
            }
        }
    }

    static void frequencies(OpenEquineGenetics.Database db, List<String> out) {
        out.add("== frequencies");
        for (var g : db.allGenes().values()) {
            for (var t : g.frequencies()) {
                out.add("table " + g.id() + " | " + t.population() + " | stored=" + t.stored() + " derived=" + or(t.derived()));
                for (var a : g.alleleFrequencies(t.population())) out.add("  allele " + a.allele() + " " + fixed(a.frequency(), 6));
                for (var row : g.genotypeTable(t.population())) out.add("  genotype " + row.alleles() + " " + fixed(row.percent(), 6));
            }
        }
    }

    static void seedLines(OpenEquineGenetics.Database db, OpenEquineGenetics.Horse horse, List<String> out) {
        for (String locus : new TreeSet<>(horse.seeds().keySet())) {
            var bySeed = horse.seeds().get(locus);
            Map<String, Object> dam = new HashMap<>(), sire = new HashMap<>();
            bySeed.forEach((k, v) -> {
                dam.put(k, v.dam());
                sire.put(k, v.sire());
            });
            var combined = OpenEquineGenetics.combineSeedValues(db.genes().get(locus), dam, sire);
            for (String seedId : new TreeSet<>(bySeed.keySet())) {
                var v = bySeed.get(seedId);
                out.add("  seed " + locus + " " + seedId + " " + value(v.dam()) + " " + value(v.sire())
                        + " combined=" + value(combined.get(seedId)));
            }
        }
    }

    static void tests(OpenEquineGenetics.Database db, Map<String, Object> t, List<String> out) {
        out.add("== find");
        for (Object n : list(t.get("find"))) {
            List<String> found = new ArrayList<>();
            for (var m : db.find((String) n)) {
                found.add(("locus".equals(m.kind()) ? m.locus() : m.locus() + "/" + m.allele()) + ":" + m.kind());
            }
            out.add("find " + n + " -> " + join(found, ","));
        }
        out.add("== horses");
        Map<String, Map<String, Object>> byId = new HashMap<>();
        for (Object item : list(t.get("horses"))) {
            Map<String, Object> h = obj(item);
            var genotype = db.complete(genotype(h.get("genotype")));
            byId.put((String) h.get("id"), h);
            var pigment = db.pigmentState(genotype);
            out.add("horse " + h.get("id") + " sex=" + db.sexOf(genotype));
            out.add("  pigment eumelanin=" + pigment.eumelanin() + " pheomelanin=" + pigment.pheomelanin());
            var grown = db.outcomes(genotype);
            var newborn = db.outcomes(genotype, true);
            grown.forEach((locus, o) -> {
                if (o != null && !"absent".equals(o.state())) {
                    out.add("  " + locus + " " + genotype.get(locus) + " " + phen(o) + " " + o.state() + " carried="
                            + o.carried().id() + " hidden_by=" + join(o.hiddenBy(), ","));
                }
            });
            newborn.forEach((locus, o) -> {
                if (o != null && !o.state().equals(grown.get(locus).state())) {
                    out.add("  newborn " + locus + " " + o.state() + " hidden_by=" + join(o.hiddenBy(), ","));
                }
            });
            String name = db.colourName(genotype, "en");
            out.add("  name " + (name != null ? name : "-"));
        }
        out.add("== random");
        for (Object item : list(t.get("random"))) {
            Map<String, Object> r = obj(item);
            var horse = db.randomHorse((String) r.get("breed"), (String) r.get("sex"), (String) r.get("strain"),
                    lcg(((Number) r.get("seed")).longValue()));
            out.add("random " + r.get("id") + " sex=" + horse.sex() + " strain=" + or(horse.strain()));
            horse.genotype().forEach((locus, p) -> out.add("  " + locus + " " + p));
            seedLines(db, horse, out);
        }
        out.add("== cross");
        for (Object item : list(t.get("crosses"))) {
            Map<String, Object> c = obj(item);
            DoubleSupplier rng = lcg(((Number) c.get("seed")).longValue());
            var dam = db.horse(genotype(byId.get((String) c.get("dam")).get("genotype")), OpenEquineGenetics.MARE, rng);
            var sire = db.horse(genotype(byId.get((String) c.get("sire")).get("genotype")), OpenEquineGenetics.STALLION, rng);
            boolean phased = !(c.get("phased") instanceof Boolean b) || b;
            var foal = db.cross(dam, sire, rng, phased, false);
            out.add("cross " + c.get("id") + " sex=" + foal.horse().sex() + " nonviable=" + join(foal.nonviable(), ","));
            List<Object> show = list(c.get("show"));
            for (Object locus : show) {
                if (dam.genotype().containsKey((String) locus)) out.add("  dam " + locus + " " + dam.genotype().get((String) locus));
            }
            for (Object locus : show) {
                if (sire.genotype().containsKey((String) locus)) out.add("  sire " + locus + " " + sire.genotype().get((String) locus));
            }
            for (Object locus : show) {
                var g = foal.horse().genotype();
                if (g.containsKey((String) locus)) out.add("  foal " + locus + " " + g.get((String) locus));
            }
            seedLines(db, foal.horse(), out);
        }
    }

    static void famous(OpenEquineGenetics.Database db, List<String> out) {
        out.add("== famous");
        for (var h : db.famousHorses().values()) {
            out.add("famous " + h.id() + " format=" + h.format() + " layer=" + h.layer() + " confidence=" + h.confidence()
                    + " reviewed=" + h.reviewed() + " sex=" + h.sex() + " gelding=" + h.gelding()
                    + " breed=" + or(h.breed()) + " work=" + (h.work() == null ? "-" : or((String) h.work().get("medium")))
                    + " dam=" + (h.dam() == null ? "-" : or(h.dam().horse())) + " sire=" + (h.sire() == null ? "-" : or(h.sire().horse()))
                    + " tested_by=" + join(h.testedBy(), ",") + " citations=" + h.citations().size());
            h.genotype().forEach((locus, p) -> out.add("  " + locus + " " + p + " " + String.join("/", h.basis().get(locus))));
            out.add("  name " + or(db.colourName(db.complete(h.genotype(), h.sex()))));
        }
    }

    public static void main(String[] args) throws IOException {
        Path root = Path.of(args.length > 0 ? args[0] : "../..");
        var db = OpenEquineGenetics.Database.load(root);
        List<String> out = new ArrayList<>();
        core(db, out);
        fields(db, out);
        frequencies(db, out);
        Path tests = root.resolve("apis").resolve("test-horses.json");
        if (Files.isRegularFile(tests)) tests(db, obj(OpenEquineGenetics.readJson(tests)), out);
        if (!db.famousHorses().isEmpty()) famous(db, out);
        System.out.write((String.join("\n", out) + "\n").getBytes(StandardCharsets.UTF_8));
        System.out.flush();
    }
}
