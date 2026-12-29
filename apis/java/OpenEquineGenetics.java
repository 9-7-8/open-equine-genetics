/*
 * Open Equine Genetics: a small reader for the genes/, breeds/, names/ and horses/ JSON files.
 *
 * One file, Java 17 or newer, no dependencies. Copy it into your project (add a
 * package line if you use packages).
 *
 *     var db = OpenEquineGenetics.Database.load(Path.of("path/to/open-equine-genetics"));
 *     db.gene("extension").outcome("E", "e").phenotype().name();    // "Wild type"
 *
 * It reads gene formats 2 and 3 side by side. The API is the same in every language in
 * apis/; apis/README.md describes it. Where the Python reader gives None, this one gives
 * null: the missing copy on a sex-linked locus is a null allele in a Pair.
 */

import java.io.IOException;
import java.io.UncheckedIOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Objects;
import java.util.Random;
import java.util.Set;
import java.util.TreeMap;
import java.util.function.DoubleSupplier;
import java.util.stream.Stream;

public final class OpenEquineGenetics {
    private OpenEquineGenetics() {}

    public static final String MARE = "mare";
    public static final String STALLION = "stallion";
    public static final String GENERAL_POPULATION = "general population";
    public static final String ABSENT = "absent";
    public static final String PRESENT_NOT_SHOWING = "present_not_showing";
    public static final String SHOWING = "showing";

    private static final double SQRT3 = 1.7320508075688772;

    /** Two alleles. Order within a pair carries no meaning to sameAs. Either may be null:
     *  the missing copy on a sex-linked locus. Where it matters (linked loci, seed values)
     *  a is the copy from the dam and b the copy from the sire. */
    public record Pair(String a, String b) {
        public boolean sameAs(Pair o) {
            if (o == null) return false;
            String x = a == null ? "" : a, y = b == null ? "" : b;
            String p = o.a == null ? "" : o.a, q = o.b == null ? "" : o.b;
            return (x.equals(p) && y.equals(q)) || (x.equals(q) && y.equals(p));
        }

        public boolean contains(String allele) {
            return Objects.equals(a, allele) || Objects.equals(b, allele);
        }

        /** The first copy (0) or the second (1). */
        public String get(int i) {
            return i == 0 ? a : b;
        }

        /** The missing copy is written "-". */
        @Override
        public String toString() {
            return (a == null ? "-" : a) + "/" + (b == null ? "-" : b);
        }
    }

    /** quality is "verified", "unverified", "abstracted" or "invalid", null on a placeholder.
     *  placeholder is set only on the old stand-in "Y" of an x-linked locus. composedOf: this
     *  id is one copy carrying these variants. deprecated: kept as an id, never drawn. */
    public record Allele(String id, String name, boolean wildType, String quality, String placeholder,
                         List<String> aliases, List<String> composedOf, boolean deprecated) {}

    /** What a phenotype does to pigment: action "removes", "restricts" or another word;
     *  pigment "eumelanin", "pheomelanin" or "both"; where may be null (then "whole"). */
    public record Act(String action, String pigment, String where) {}

    /** What a phenotype hides. what is "coat_colour", or null where loci lists the loci
     *  covered. onset is "birth" or "progressive". */
    public record Mask(String what, List<String> loci, String onset, boolean complete) {}

    public record Phenotype(String id, String name, String description, boolean changesCoat, boolean documented,
                            List<Act> actsOn, Mask masks) {}

    /** severity: "informational", "impairing", "lethal_in_early_life", "lethal_at_birth", "lethal_at_conception". */
    public record Condition(String id, String name, String description, String severity) {}

    public record GenotypeShare(Pair alleles, double percent) {}

    /** frequency is 0 to 1. */
    public record AlleleShare(String allele, double frequency) {}

    /** A frequency table (in a gene file) or a gene pool (in a breed file).
     *  population is null on a breed pool; evidence is "published" or "estimated".
     *  genotypes and alleles are both filled where they can be: the one the file does not
     *  store is worked out from the other. stored says which the file holds
     *  ("genotypes", "alleles" or "both"). */
    public record GenotypeTable(String locus, String population, String evidence, List<GenotypeShare> genotypes,
                                List<AlleleShare> alleles, String stored, String derived) {
        public GenotypeTable(String locus, String population, String evidence, List<GenotypeShare> genotypes) {
            this(locus, population, evidence, genotypes, List.of(), "genotypes", null);
        }
    }

    public record Citation(String source, String label, String url, boolean verified, String id) {}

    /** What one allele pair at one locus does to a horse. alleles are as the gene file writes
     *  the pair; phenotype is null only for a nonviable pair with no phenotype given.
     *  state, hiddenBy and carried are filled by Database.outcomes, which sees the whole
     *  horse: state is ABSENT, PRESENT_NOT_SHOWING or SHOWING; hiddenBy lists the
     *  "locus.phenotype" of what hides it; carried is the outcome that is there, which
     *  differs from phenotype only when another locus hides it. */
    public record Outcome(Pair alleles, Phenotype phenotype, List<Condition> conditions, boolean viable,
                          String state, List<String> hiddenBy, Phenotype carried) {}

    /** probability is 0 to 1; outcome is null only if the pair is not in the gene file. */
    public record Offspring(Pair alleles, double probability, Outcome outcome) {}

    /** kind is "locus" or "allele"; allele is null for a locus. */
    public record Match(String kind, String locus, String allele) {}

    /** eumelanin is "absent", "points" or "whole"; pheomelanin is "whole", "body" or "absent". */
    public record PigmentState(String eumelanin, String pheomelanin) {}

    /** Where a locus lies. end is null where the file gives one coordinate only. */
    public record Position(String assembly, String chromosome, long start, Long end, Map<String, Object> raw) {}

    /** Another locus on the same chromosome, and how often the two are split apart, in per cent. */
    public record Linkage(String with, double percent, String evidence, Map<String, Object> raw) {}

    /** A number, word or pattern carried by one copy of an allele in one horse: a model,
     *  nothing measured. kind is "scalar", "integer", "category", "side" or "pattern".
     *  A value is a Double (scalar), a Long (integer, pattern) or a String (category, side).
     *  min and max are the range of a scalar or integer, null otherwise. */
    public record SeedValue(String id, String name, String kind, List<String> on, List<String> values,
                            Double min, Double max, String startShape, Double startMean, Double startSd,
                            double driftSd, double redrawChance, String combine, Map<String, Object> raw) {}

    /** The values of one seed value on a horse's two copies; null where a copy carries none. */
    public record SeedCopies(Object dam, Object sire) {
        public Object get(int i) {
            return i == 0 ? dam : sire;
        }
    }

    public record Strain(String name, double share, List<GenotypeTable> pools) {}

    /** genotype maps every locus in use to its pair (copy from the dam, copy from the sire),
     *  in id order. seeds maps locus id to seed value id to the two copies' values. */
    public record Horse(String sex, String breed, String strain, Map<String, Pair> genotype,
                        Map<String, Map<String, SeedCopies>> seeds) {}

    /** nonviable lists the loci at which the foal's pair cannot live. lostAt, with survival
     *  asked for, is the locus whose pair the foal did not survive, else null. */
    public record Foal(Horse horse, List<String> nonviable, String lostAt) {}

    /** evidence is "published" or "abstracted" (an abstracted locus is not a real gene);
     *  inheritance is "autosomal", "x_linked", "y_linked" or "sex_determining"; raw is the
     *  whole file. The fields from aliases on are those of format 3: empty or null on a
     *  format 2 file. seedValues is sorted by id. */
    public record Gene(String id, String name, String symbol, String chromosome, String evidence,
                       String summary, String inheritance, boolean affectsCoat, boolean affectsEye, List<Allele> alleles,
                       List<Phenotype> phenotypes, List<Condition> conditions,
                       List<GenotypeTable> frequencies, List<Citation> citations, Map<String, Object> raw,
                       int format, List<String> aliases, Position position, List<Linkage> linkage, String dosage,
                       List<Map<String, Object>> effects, List<SeedValue> seedValues, Map<String, Object> retired,
                       List<String> replaces) {

        public Allele allele(String alleleId) {
            return alleles.stream().filter(a -> a.id().equals(alleleId)).findFirst().orElse(null);
        }

        public Phenotype phenotype(String phenotypeId) {
            return phenotypes.stream().filter(p -> p.id().equals(phenotypeId)).findFirst().orElse(null);
        }

        public Condition condition(String conditionId) {
            return conditions.stream().filter(c -> c.id().equals(conditionId)).findFirst().orElse(null);
        }

        public Allele wildType() {
            return alleles.stream().filter(Allele::wildType).findFirst().orElseThrow();
        }

        public Allele placeholder() {
            return alleles.stream().filter(a -> a.placeholder() != null && !a.placeholder().isEmpty())
                    .findFirst().orElse(null);
        }

        public boolean sexLinked() {
            return "x_linked".equals(inheritance) || "y_linked".equals(inheritance);
        }

        public SeedValue seedValue(String seedId) {
            return seedValues.stream().filter(s -> s.id().equals(seedId)).findFirst().orElse(null);
        }

        /** The pair as format 3 writes it: the old placeholder id is read as the missing copy. */
        public Pair pair(String a, String b) {
            Allele p = placeholder();
            if (format >= 3 && p != null) {
                return new Pair(p.id().equals(a) ? null : a, p.id().equals(b) ? null : b);
            }
            return new Pair(a, b);
        }

        /** The outcome of the pair a/b, or null if it is not a pair of this locus. */
        public Outcome outcome(String a, String b) {
            return outcome(a, b, null);
        }

        /** context maps other locus ids to their pairs. Where this locus depends on others
         *  (its "interactions") and context gives all of them, the interaction table decides
         *  the phenotype; otherwise the result is the outcome with the other loci at wild type. */
        public Outcome outcome(String a, String b, Map<String, Pair> context) {
            Pair p = pair(a, b);
            for (Object row : list(raw.get("genotypes"))) {
                if (pairOf(obj(row).get("alleles")).sameAs(p)) return outcome(obj(row), true, context);
            }
            for (Object row : list(raw.get("nonviable_genotypes"))) {
                if (pairOf(obj(row).get("alleles")).sameAs(p)) return outcome(obj(row), false, context);
            }
            return null;
        }

        private Outcome outcome(Map<String, Object> row, boolean viable, Map<String, Pair> context) {
            Pair alleles = pairOf(row.get("alleles"));
            String phenotypeId = (String) row.get("phenotype");
            Map<String, Object> interactions = obj(raw.get("interactions"));
            if (viable && !interactions.isEmpty() && context != null && !context.isEmpty()
                    && list(interactions.get("depends_on")).stream().allMatch(l -> context.containsKey((String) l))) {
                for (Object e : list(interactions.get("table"))) {
                    Map<String, Object> entry = obj(e);
                    if (!pairOf(entry.get("alleles")).sameAs(alleles)) continue;
                    boolean all = true;
                    for (Map.Entry<String, Object> w : obj(entry.get("with")).entrySet()) {
                        if (!context.containsKey(w.getKey()) || !pairOf(w.getValue()).sameAs(context.get(w.getKey()))) {
                            all = false;
                            break;
                        }
                    }
                    if (all) {
                        phenotypeId = (String) entry.get("phenotype");
                        break;
                    }
                }
            }
            List<Condition> conds = new ArrayList<>();
            for (Object c : list(row.get("conditions"))) {
                Condition found = condition((String) c);
                if (found != null) conds.add(found);
            }
            return new Outcome(alleles, phenotypeId != null && !phenotypeId.isEmpty() ? phenotype(phenotypeId) : null,
                    Collections.unmodifiableList(conds), viable, ABSENT, List.of(), null);
        }

        /** Every pair a foal of this dam and sire can get at this locus, with its chance.
         *  Each parent passes one of its two alleles, each with chance 1/2. On an x-linked
         *  locus the sire's missing copy (null) stands for passing his Y chromosome: those
         *  foals are colts. Nonviable pairs are included, marked by outcome.viable. */
        public List<Offspring> cross(Pair dam, Pair sire) {
            Pair d = pair(dam.a(), dam.b()), s = pair(sire.a(), sire.b());
            List<Offspring> result = new ArrayList<>();
            for (int di = 0; di < 2; di++) {
                for (int si = 0; si < 2; si++) {
                    Pair p = new Pair(d.get(di), s.get(si));
                    int i = 0;
                    while (i < result.size() && !result.get(i).alleles().sameAs(p)) i++;
                    if (i < result.size()) {
                        Offspring o = result.get(i);
                        result.set(i, new Offspring(o.alleles(), o.probability() + 0.25, o.outcome()));
                        continue;
                    }
                    Outcome outcome = outcome(p.a(), p.b());
                    result.add(new Offspring(outcome != null ? outcome.alleles() : p, 0.25, outcome));
                }
            }
            return result;
        }

        public GenotypeTable frequencyTable() {
            return frequencyTable(GENERAL_POPULATION);
        }

        public GenotypeTable frequencyTable(String population) {
            return frequencies.stream().filter(t -> Objects.equals(population, t.population())).findFirst().orElse(null);
        }

        public List<GenotypeShare> genotypeTable() {
            return genotypeTable(GENERAL_POPULATION);
        }

        /** The pairs of a population with their percents: stored, or worked out from the
         *  allele frequencies by random mating. null if there is no such table. */
        public List<GenotypeShare> genotypeTable(String population) {
            GenotypeTable t = frequencyTable(population);
            return t != null ? t.genotypes() : null;
        }

        public List<AlleleShare> alleleFrequencies() {
            return alleleFrequencies(GENERAL_POPULATION);
        }

        /** The allele frequencies of a population: stored, or counted from the pairs. */
        public List<AlleleShare> alleleFrequencies(String population) {
            GenotypeTable t = frequencyTable(population);
            return t != null ? t.alleles() : null;
        }

        /** How often this locus and another are split when a copy is passed on, in per cent. 50 is unlinked. */
        public double separation(String other) {
            for (Linkage l : linkage) if (l.with().equals(other)) return l.percent();
            return 50.0;
        }
    }

    /** scores are estimated 1-10 scores, not measurements (evidence always "abstracted"); raw is the whole file.
     *  reviewed says whether the owner has checked the breed file (false in format 1). countryCode holds the
     *  ISO 3166-1 alpha-2 codes: one, several for a shared origin, or none where the file gives none. */
    public record Breed(String id, String name, String country, String description, Map<String, Object> scores,
                        List<GenotypeTable> pools, List<Strain> strains, List<Citation> citations,
                        Map<String, Object> raw, int format, boolean reviewed, List<String> countryCode) {

        public Strain strain(String name) {
            return strains.stream().filter(s -> s.name().equals(name)).findFirst().orElse(null);
        }

        public GenotypeTable pool(String locus) {
            return pool(locus, null);
        }

        /** The breed's gene pool at a locus: the strain's if it has one there, else the breed's. */
        public GenotypeTable pool(String locus, String strain) {
            Strain s = strain != null && !strain.isEmpty() ? strain(strain) : null;
            if (s != null) {
                for (GenotypeTable p : s.pools()) if (p.locus().equals(locus)) return p;
            }
            for (GenotypeTable p : pools) if (p.locus().equals(locus)) return p;
            return null;
        }
    }

    /** A parent of a famous horse: its name, and horse, the id of its record in horses/ (null where it has none). */
    public record Parent(String name, String horse) {}

    /** One record of horses/: a named horse's genotype, how each copy is known, and who it is.
     *  layer is "tested", "appearance" or "fictional"; confidence "high", "medium" or "low" (a judgement,
     *  not a measurement); sex MARE or STALLION (a gelding is a stallion, with gelding true). genotype and
     *  basis are sorted by locus id; every locus not listed is the wild type. work is null except on the
     *  fictional layer; sire and dam are null where the file gives none. */
    public record FamousHorse(String id, String name, String layer, boolean reviewed, String confidence, String sex,
                              Map<String, Pair> genotype, Map<String, List<String>> basis, List<Citation> citations,
                              Map<String, Object> raw, int format, List<String> aliases, boolean gelding, String breed,
                              Map<String, Object> work, Parent sire, Parent dam, List<String> testedBy) {}

    /** Draw one pair from a table, or null if its percents total 0. rng returns a number in [0, 1). */
    public static Pair sample(GenotypeTable table, DoubleSupplier rng) {
        double total = 0.0;
        for (GenotypeShare g : table.genotypes()) total += g.percent();
        if (total <= 0) return null;
        double target = rng.getAsDouble() * total;
        double running = 0.0;
        for (GenotypeShare g : table.genotypes()) {
            running += g.percent();
            if (target < running) return g.alleles();
        }
        return table.genotypes().get(table.genotypes().size() - 1).alleles();
    }

    public static Pair sample(GenotypeTable table) {
        return sample(table, new Random()::nextDouble);
    }

    /** A number with mean 0 and spread 1, from four draws: the same in every port. */
    private static double normal(DoubleSupplier rng) {
        double total = rng.getAsDouble();
        total += rng.getAsDouble();
        total += rng.getAsDouble();
        total += rng.getAsDouble();
        return (total - 2.0) * SQRT3;
    }

    private static double clip(double x, double lo, double hi) {
        if (lo > x) x = lo;
        if (hi < x) x = hi;
        return x;
    }

    /** A new copy's value for one seed value, by its "start". */
    public static Object startSeedValue(SeedValue seed, DoubleSupplier rng) {
        String kind = seed.kind();
        if ("category".equals(kind)) {
            List<String> values = seed.values();
            return values.get(Math.min((int) (rng.getAsDouble() * values.size()), values.size() - 1));
        }
        if ("side".equals(kind)) return rng.getAsDouble() < 0.5 ? "left" : "right";
        if ("pattern".equals(kind)) return Long.valueOf((long) (rng.getAsDouble() * 2147483648.0));
        double lo = seed.min(), hi = seed.max();
        boolean integer = "integer".equals(kind);
        if ("normal".equals(seed.startShape())) {
            double x = clip(seed.startMean() + seed.startSd() * normal(rng), lo, hi);
            if (integer) return Long.valueOf((long) Math.floor(x + 0.5));
            return Double.valueOf(x);
        }
        if (integer) {
            return Long.valueOf((long) lo + Math.min((long) (rng.getAsDouble() * (hi - lo + 1)), (long) (hi - lo)));
        }
        return Double.valueOf(lo + rng.getAsDouble() * (hi - lo));
    }

    /** The value a foal's copy gets from a parent's copy that had this value. null: a new start. */
    public static Object inheritSeedValue(SeedValue seed, Object value, DoubleSupplier rng) {
        if (value == null) return startSeedValue(seed, rng);
        boolean integer = "integer".equals(seed.kind());
        if (integer || "scalar".equals(seed.kind())) {
            double drift = seed.driftSd();
            if (drift == 0) return value;
            double lo = seed.min(), hi = seed.max();
            double x = clip(num(value) + drift * (hi - lo) * normal(rng), lo, hi);
            if (integer) return Long.valueOf((long) Math.floor(x + 0.5));
            return Double.valueOf(x);
        }
        if (rng.getAsDouble() < seed.redrawChance()) return startSeedValue(seed, rng);
        return value;
    }

    /** The seed values of one copy passed to a foal, from the parent copy's values (seed id -> value). */
    public static Map<String, Object> inheritSeedValues(Gene gene, String allele, Map<String, Object> parentValues,
                                                        DoubleSupplier rng) {
        Map<String, Object> out = new LinkedHashMap<>();
        for (SeedValue s : gene.seedValues()) {
            if (allele != null && s.on().contains(allele)) {
                out.put(s.id(), inheritSeedValue(s, parentValues.get(s.id()), rng));
            }
        }
        return out;
    }

    /** One value per seed value for the horse, from its two copies' values, by each one's "combine". */
    public static Map<String, Object> combineSeedValues(Gene gene, Map<String, Object> damCopy, Map<String, Object> sireCopy) {
        Map<String, Object> out = new LinkedHashMap<>();
        for (SeedValue s : gene.seedValues()) {
            Object a = damCopy.get(s.id()), b = sireCopy.get(s.id());
            if (a == null && b == null) continue;
            if (a == null || b == null) {
                out.put(s.id(), a == null ? b : a);
                continue;
            }
            String how = s.combine() == null ? "" : s.combine();
            Object v;
            switch (how) {
                case "sum":
                    if (a instanceof Long x && b instanceof Long y) v = Long.valueOf(x + y);
                    else if (a instanceof String || b instanceof String) v = a.toString() + b;
                    else v = Double.valueOf(num(a) + num(b));
                    break;
                case "mean":
                    v = Double.valueOf((num(a) + num(b)) / 2.0);
                    break;
                case "max":
                    v = compare(b, a) > 0 ? b : a;
                    break;
                case "min":
                    v = compare(b, a) < 0 ? b : a;
                    break;
                default:
                    v = a;
            }
            out.put(s.id(), v);
        }
        return out;
    }

    private static int compare(Object x, Object y) {
        if (x instanceof String s && y instanceof String t) return s.compareTo(t);
        return Double.compare(num(x), num(y));
    }

    private static final Map<String, Set<String>> REGIONS = Map.of(
            "whole", Set.of("body", "legs", "hair"),
            "body", Set.of("body"),
            "points", Set.of("legs", "hair"),
            "hair_only", Set.of("hair"),
            "absent", Set.of());

    private static boolean overlap(String where, String state) {
        Set<String> x = REGIONS.getOrDefault(where == null ? "whole" : where, Set.of());
        Set<String> y = REGIONS.getOrDefault(state, Set.of());
        for (String r : x) if (y.contains(r)) return true;
        return false;
    }

    private static String[] pigments(Act act) {
        return "both".equals(act.pigment()) ? new String[] {"eumelanin", "pheomelanin"} : new String[] {act.pigment()};
    }

    public static final class Database {
        private final Map<String, Gene> allGenes;
        private final Map<String, Gene> genes;
        private final Map<String, Gene> retired;
        private final Map<String, Breed> breeds;
        private final Map<String, Map<String, Object>> names;
        private final Map<String, FamousHorse> famousHorses;

        public Database(Map<String, Gene> genes, Map<String, Breed> breeds) {
            this(genes, breeds, Map.of());
        }

        public Database(Map<String, Gene> genes, Map<String, Breed> breeds, Map<String, Map<String, Object>> names) {
            this(genes, breeds, names, Map.of());
        }

        public Database(Map<String, Gene> genes, Map<String, Breed> breeds, Map<String, Map<String, Object>> names,
                        Map<String, FamousHorse> famousHorses) {
            Map<String, Gene> inUse = new TreeMap<>(), out = new TreeMap<>();
            for (Gene g : genes.values()) (g.retired() == null ? inUse : out).put(g.id(), g);
            this.allGenes = Collections.unmodifiableMap(new TreeMap<>(genes));
            this.genes = Collections.unmodifiableMap(inUse);
            this.retired = Collections.unmodifiableMap(out);
            this.breeds = Collections.unmodifiableMap(new TreeMap<>(breeds));
            this.names = Collections.unmodifiableMap(new HashMap<>(names));
            this.famousHorses = Collections.unmodifiableMap(new TreeMap<>(famousHorses));
        }

        /** id -> FamousHorse, sorted by id: the records of horses/. */
        public Map<String, FamousHorse> famousHorses() {
            return famousHorses;
        }

        /** A record of horses/ by id, or null. horse(h.genotype(), h.sex()) makes it a horse. */
        public FamousHorse famousHorse(String horseId) {
            return famousHorses.get(horseId);
        }

        /** id -> Gene, sorted by id: the loci in use. */
        public Map<String, Gene> genes() {
            return genes;
        }

        /** id -> Gene, sorted by id: the retired loci, kept so stored data can be read. */
        public Map<String, Gene> retired() {
            return retired;
        }

        /** id -> Gene, sorted by id, retired loci included. */
        public Map<String, Gene> allGenes() {
            return allGenes;
        }

        /** id -> Breed, sorted by id. */
        public Map<String, Breed> breeds() {
            return breeds;
        }

        /** language -> the names file. */
        public Map<String, Map<String, Object>> names() {
            return names;
        }

        /** Read every file in root/genes, root/breeds, root/names and root/horses. root is the repository folder. */
        public static Database load(Path root) {
            Map<String, Gene> genes = new TreeMap<>();
            for (Map<String, Object> d : readDir(root.resolve("genes"))) {
                Gene g = parseGene(d);
                genes.put(g.id(), g);
            }
            Map<String, Breed> breeds = new TreeMap<>();
            for (Map<String, Object> d : readDir(root.resolve("breeds"))) {
                Breed b = parseBreed(d);
                breeds.put(b.id(), b);
            }
            Map<String, Map<String, Object>> names = new HashMap<>();
            for (Map<String, Object> d : readDir(root.resolve("names"))) names.put((String) d.get("language"), d);
            Map<String, FamousHorse> famous = new TreeMap<>();
            for (Map<String, Object> d : readDir(root.resolve("horses"))) {
                FamousHorse h = parseFamousHorse(d);
                famous.put(h.id(), h);
            }
            return new Database(genes, breeds, names, famous);
        }

        /** A locus by id, retired or not. */
        public Gene gene(String geneId) {
            return allGenes.get(geneId);
        }

        public Breed breed(String breedId) {
            return breeds.get(breedId);
        }

        /** The locus that decides the sex, or null if the data has none. */
        public Gene sexLocus() {
            for (Gene g : genes.values()) if ("sex_determining".equals(g.inheritance())) return g;
            return null;
        }

        /** Loci and alleles by id or alias. Locus aliases ignore case; allele names do not ("E" is not "e"). */
        public List<Match> find(String name) {
            List<Match> out = new ArrayList<>();
            String lower = name.toLowerCase(Locale.ROOT);
            for (Gene g : allGenes.values()) {
                if (g.id().equals(name) || g.aliases().stream().anyMatch(a -> a.toLowerCase(Locale.ROOT).equals(lower))) {
                    out.add(new Match("locus", g.id(), null));
                }
            }
            for (Gene g : allGenes.values()) {
                for (Allele a : g.alleles()) {
                    if (a.id().equals(name) || a.aliases().contains(name)) out.add(new Match("allele", g.id(), a.id()));
                }
            }
            return out;
        }

        // ---- one horse ----

        /** MARE or STALLION, from the sex locus's pair. */
        public String sexOf(Map<String, Pair> genotype) {
            Gene sex = sexLocus();
            if (sex == null || !genotype.containsKey(sex.id())) return MARE;
            Pair p = genotype.get(sex.id());
            Outcome o = sex.outcome(p.a(), p.b());
            return o != null && o.phenotype() != null && "male".equals(o.phenotype().id()) ? STALLION : MARE;
        }

        public Map<String, Pair> complete(Map<String, Pair> genotype) {
            return complete(genotype, null);
        }

        /** A pair at every locus in use, in id order: the given one, else the wild type.
         *  sex, if given, sets the sex locus. Loci this database does not have are dropped. */
        public Map<String, Pair> complete(Map<String, Pair> genotype, String sex) {
            Gene sexGene = sexLocus();
            Map<String, Pair> out = new HashMap<>();
            if (sexGene != null) {
                String wild = sexGene.wildType().id();
                String other = otherSexAllele(sexGene);
                if (sex != null) out.put(sexGene.id(), STALLION.equals(sex) ? new Pair(wild, other) : new Pair(wild, wild));
                else if (genotype.containsKey(sexGene.id())) out.put(sexGene.id(), genotype.get(sexGene.id()));
                else out.put(sexGene.id(), new Pair(wild, wild));
            }
            boolean male = sexGene != null ? STALLION.equals(sexOf(out)) : STALLION.equals(sex);
            Map<String, Pair> result = new TreeMap<>();
            for (Gene gene : genes.values()) {
                String locus = gene.id();
                if (sexGene != null && locus.equals(sexGene.id())) result.put(locus, out.get(locus));
                else if (genotype.containsKey(locus)) result.put(locus, gene.pair(genotype.get(locus).a(), genotype.get(locus).b()));
                else result.put(locus, wildPair(gene, male));
            }
            return result;
        }

        private static String otherSexAllele(Gene sexGene) {
            return sexGene.alleles().stream().filter(a -> !a.wildType()).findFirst().orElseThrow().id();
        }

        private static Pair wildPair(Gene gene, boolean male) {
            String wild = gene.wildType().id();
            if (gene.format() >= 3) {
                if ("x_linked".equals(gene.inheritance())) return male ? new Pair(wild, null) : new Pair(wild, wild);
                if ("y_linked".equals(gene.inheritance())) return male ? new Pair(null, wild) : new Pair(null, null);
                return new Pair(wild, wild);
            }
            Allele placeholder = gene.placeholder();
            return placeholder != null && male ? new Pair(wild, placeholder.id()) : new Pair(wild, wild);
        }

        /** One locus of a horse while its state is worked out. */
        private static final class Row {
            Outcome outcome;
            Phenotype carried;
            String state = ABSENT;
            final List<String> hiddenBy = new ArrayList<>();
            boolean shows;      // before masks

            Outcome result() {
                return new Outcome(outcome.alleles(), outcome.phenotype(), outcome.conditions(), outcome.viable(),
                        state, Collections.unmodifiableList(hiddenBy), carried);
            }
        }

        private record Evaluation(Map<String, Row> rows, PigmentState pigment) {}

        /** Per locus of the genotype, in id order: the outcome, what is carried and whether it
         *  shows before masks; then the pigment state. */
        private Evaluation evaluate(Map<String, Pair> genotype, boolean newborn) {
            List<String> loci = new ArrayList<>();
            for (String l : genotype.keySet()) if (allGenes.containsKey(l)) loci.add(l);
            Collections.sort(loci);
            Map<String, Outcome> outcomes = new HashMap<>();
            Map<String, Phenotype> phen = new HashMap<>();
            for (String l : loci) {
                Pair p = genotype.get(l);
                Outcome o = allGenes.get(l).outcome(p.a(), p.b(), genotype);
                outcomes.put(l, o);
                if (o != null && o.phenotype() != null) phen.put(l, o.phenotype());
            }
            // The pigment state: "removes" first, then "restricts"; red is seen only where black is not.
            String eumelanin = "whole";
            boolean redRemoved = false;
            for (String l : loci) {
                if (!phen.containsKey(l)) continue;
                for (Act act : phen.get(l).actsOn()) {
                    if ("removes".equals(act.action())) {
                        if ("eumelanin".equals(act.pigment()) || "both".equals(act.pigment())) eumelanin = "absent";
                        if ("pheomelanin".equals(act.pigment()) || "both".equals(act.pigment())) redRemoved = true;
                    }
                }
            }
            for (String l : loci) {
                if (!phen.containsKey(l)) continue;
                for (Act act : phen.get(l).actsOn()) {
                    if ("restricts".equals(act.action()) && ("eumelanin".equals(act.pigment()) || "both".equals(act.pigment()))
                            && !"absent".equals(eumelanin)) {
                        eumelanin = act.where();
                    }
                }
            }
            String pheomelanin = redRemoved ? "absent"
                    : "absent".equals(eumelanin) ? "whole" : "whole".equals(eumelanin) ? "absent" : "body";
            Map<String, String> where = new HashMap<>();
            where.put("eumelanin", eumelanin);
            where.put("pheomelanin", pheomelanin);
            List<String> maskers = new ArrayList<>();
            for (String l : loci) if (phen.containsKey(l) && phen.get(l).masks() != null) maskers.add(l);
            Map<String, Row> rows = new HashMap<>();
            for (String l : loci) {
                Outcome o = outcomes.get(l);
                if (o == null) continue;
                Gene gene = allGenes.get(l);
                Phenotype p = o.phenotype();
                Row row = new Row();
                row.outcome = o;
                row.carried = p;
                boolean shows = false;
                if (p == null) {
                    row.state = ABSENT;
                } else if (!p.changesCoat()) {
                    Outcome plain = gene.outcome(genotype.get(l).a(), genotype.get(l).b());
                    Map<String, Object> interactions = obj(gene.raw().get("interactions"));
                    if (!interactions.isEmpty() && plain != null && plain.phenotype() != null
                            && !plain.phenotype().id().equals(p.id()) && plain.phenotype().changesCoat()) {
                        // The row's outcome is there, hidden by the loci the table depends on.
                        row.carried = plain.phenotype();
                        row.state = PRESENT_NOT_SHOWING;
                        for (Object d : list(interactions.get("depends_on"))) {
                            if (phen.containsKey((String) d)) row.hiddenBy.add(d + "." + phen.get((String) d).id());
                        }
                    } else {
                        row.state = ABSENT;
                    }
                } else {
                    shows = true;
                    if (!p.actsOn().isEmpty()) {
                        shows = false;
                        for (Act act : p.actsOn()) {
                            String[] pig = pigments(act);
                            if ("removes".equals(act.action())) {
                                shows = true;    // it is what took the pigment away
                            } else if ("restricts".equals(act.action())) {
                                for (String x : pig) {
                                    if ("eumelanin".equals(x) && !"absent".equals(where.get(x))) shows = true;
                                }
                            } else {
                                for (String x : pig) if (overlap(act.where(), where.get(x))) shows = true;
                            }
                        }
                        if (!shows) {
                            // What took the pigment away: every outcome that removes or restricts a pigment this one acts on.
                            Set<String> mine = new HashSet<>();
                            for (Act act : p.actsOn()) Collections.addAll(mine, pigments(act));
                            for (String other : loci) {
                                if (!phen.containsKey(other) || other.equals(l)) continue;
                                boolean takes = false;
                                for (Act a : phen.get(other).actsOn()) {
                                    if (("removes".equals(a.action()) || "restricts".equals(a.action()))
                                            && ("both".equals(a.pigment()) || mine.contains(a.pigment()))) {
                                        takes = true;
                                    }
                                }
                                if (takes) row.hiddenBy.add(other + "." + phen.get(other).id());
                            }
                        }
                    }
                    row.state = shows ? SHOWING : PRESENT_NOT_SHOWING;
                }
                if (!ABSENT.equals(row.state)) {
                    for (String mLocus : maskers) {
                        Phenotype mPhen = phen.get(mLocus);
                        Mask mask = mPhen.masks();
                        boolean progressive = "progressive".equals(mask.onset());
                        if (mLocus.equals(l) || (newborn && progressive)) continue;
                        boolean covers = "coat_colour".equals(mask.what()) ? gene.affectsCoat()
                                : mask.what() != null ? mask.what().contains(l) : mask.loci().contains(l);
                        if (!covers) continue;
                        if (progressive && p != null && p.masks() != null && "birth".equals(p.masks().onset())) continue;
                        row.hiddenBy.add(mLocus + "." + mPhen.id());
                        if (mask.complete()) row.state = PRESENT_NOT_SHOWING;
                    }
                }
                row.shows = shows;
                rows.put(l, row);
            }
            return new Evaluation(rows, new PigmentState(eumelanin, pheomelanin));
        }

        /** Which pigment is where on this horse, before any dilution or white. */
        public PigmentState pigmentState(Map<String, Pair> genotype) {
            return evaluate(genotype, false).pigment();
        }

        public Map<String, Outcome> outcomes(Map<String, Pair> genotype) {
            return outcomes(genotype, false);
        }

        /** The outcome at every locus in a genotype, with interactions between loci applied, and
         *  for each whether it shows: state, hiddenBy and carried. newborn leaves the masks that
         *  come with age out. A pair that is not one of its locus gives null. */
        public Map<String, Outcome> outcomes(Map<String, Pair> genotype, boolean newborn) {
            Map<String, Row> rows = evaluate(genotype, newborn).rows();
            Map<String, Outcome> out = new LinkedHashMap<>();
            for (String locus : genotype.keySet()) {
                if (!allGenes.containsKey(locus)) continue;
                Row row = rows.get(locus);
                out.put(locus, row != null ? row.result() : null);
            }
            return out;
        }

        public String colourName(Map<String, Pair> genotype) {
            return colourName(genotype, "en");
        }

        /** The whole-horse colour name, by the rules of names/ for that language. null if there
         *  is no such file, or no base rule matches. */
        public String colourName(Map<String, Pair> genotype, String language) {
            Map<String, Object> rules = names.get(language);
            if (rules == null) return null;
            Evaluation ev = evaluate(genotype, false);
            String term = null;
            List<String> named = new ArrayList<>();
            for (Object r : list(rules.get("base"))) {
                Map<String, Object> rule = obj(r);
                if (allHold(rule, ev, term, named)) {
                    term = (String) rule.get("to");
                    named.addAll(refs(rule));
                    break;
                }
            }
            if (term == null) return null;
            for (Object r : list(rules.get("rewrites"))) {
                Map<String, Object> rule = obj(r);
                if (allHold(rule, ev, term, named)) {
                    term = (String) rule.get("to");
                    named.addAll(refs(rule));
                }
            }
            List<String> all = new ArrayList<>();
            all.add(term);
            for (Object r : list(rules.get("additions"))) {
                Map<String, Object> rule = obj(r);
                String add = (String) rule.get("add");
                if (!all.subList(1, all.size()).contains(add) && allHold(rule, ev, term, named)) all.add(add);
            }
            Map<String, Object> terms = obj(rules.get("terms"));
            List<String> texts = new ArrayList<>();
            for (String t : all) texts.add((String) terms.get(t));
            String text = String.join(" ", texts);
            for (Object r : list(rules.get("overrides"))) {
                Map<String, Object> rule = obj(r);
                if (allHold(rule, ev, term, named)) return ((String) rule.get("text")).replace("{name}", text);
            }
            return text;
        }

        private static boolean allHold(Map<String, Object> rule, Evaluation ev, String term, List<String> named) {
            for (Object item : list(rule.get("when"))) if (!holds(obj(item), ev, term, named)) return false;
            return true;
        }

        private static List<String> refs(Map<String, Object> rule) {
            List<String> out = new ArrayList<>();
            for (Object i : list(rule.get("when"))) {
                Map<String, Object> item = obj(i);
                if (item.containsKey("showing") || item.containsKey("present")) {
                    String s = (String) item.get("showing");
                    out.add(s != null && !s.isEmpty() ? s : (String) item.get("present"));
                }
            }
            return out;
        }

        private static boolean holds(Map<String, Object> item, Evaluation ev, String term, List<String> named) {
            if (item.containsKey("showing")) return showing(ev, (String) item.get("showing"));
            if (item.containsKey("present")) return present(ev, (String) item.get("present"));
            if (item.containsKey("unnamed")) {
                return showing(ev, (String) item.get("unnamed")) && !named.contains((String) item.get("unnamed"));
            }
            if (item.containsKey("pigment")) {
                String state = "eumelanin".equals(item.get("pigment")) ? ev.pigment().eumelanin() : ev.pigment().pheomelanin();
                return state.equals(item.get("is"));
            }
            if (item.containsKey("name")) return Objects.equals(term, item.get("name"));
            return false;
        }

        /** The outcome named "locus.phenotype" shows, before any mask. */
        private static boolean showing(Evaluation ev, String ref) {
            int dot = ref.indexOf('.');
            String locus = dot < 0 ? ref : ref.substring(0, dot), phenotype = dot < 0 ? "" : ref.substring(dot + 1);
            Row row = ev.rows().get(locus);
            return row != null && row.shows && row.outcome.phenotype() != null && row.outcome.phenotype().id().equals(phenotype);
        }

        /** The outcome named "locus.phenotype" is there, showing or not. */
        private static boolean present(Evaluation ev, String ref) {
            int dot = ref.indexOf('.');
            String locus = dot < 0 ? ref : ref.substring(0, dot), phenotype = dot < 0 ? "" : ref.substring(dot + 1);
            Row row = ev.rows().get(locus);
            return row != null && ((row.outcome.phenotype() != null && row.outcome.phenotype().id().equals(phenotype))
                    || (row.carried != null && row.carried.id().equals(phenotype)));
        }

        // ---- drawing horses ----

        /** Where a horse's pair at a locus is drawn from: the breed (or strain) pool,
         *  else the gene's general-population table, else null. breed and strain may be null. */
        public GenotypeTable genotypeTable(String locus, String breed, String strain) {
            Breed b = breed != null ? breeds.get(breed) : null;
            GenotypeTable table = b != null ? b.pool(locus, strain) : null;
            if (table == null && allGenes.containsKey(locus)) table = allGenes.get(locus).frequencyTable();
            return table;
        }

        /** A "start" value for every seed value a horse's copies carry: loci in id order, seed
         *  values in id order, the dam's copy before the sire's. */
        public Map<String, Map<String, SeedCopies>> startSeedValues(Map<String, Pair> genotype, DoubleSupplier rng) {
            Map<String, Map<String, SeedCopies>> seeds = new TreeMap<>();
            for (String locus : new TreeMap<>(genotype).keySet()) {
                Gene gene = genes.get(locus);
                if (gene == null) continue;
                Pair pair = genotype.get(locus);
                for (SeedValue s : gene.seedValues()) {
                    Object first = pair.a() != null && s.on().contains(pair.a()) ? startSeedValue(s, rng) : null;
                    Object second = pair.b() != null && s.on().contains(pair.b()) ? startSeedValue(s, rng) : null;
                    if (first != null || second != null) {
                        seeds.computeIfAbsent(locus, k -> new LinkedHashMap<>()).put(s.id(), new SeedCopies(first, second));
                    }
                }
            }
            return seeds;
        }

        /** One value per seed value for the horse: locus id -> seed value id -> value. */
        public Map<String, Map<String, Object>> seedValues(Horse horse) {
            Map<String, Map<String, Object>> out = new LinkedHashMap<>();
            for (Map.Entry<String, Map<String, SeedCopies>> e : horse.seeds().entrySet()) {
                Map<String, Object> dam = new HashMap<>(), sire = new HashMap<>();
                e.getValue().forEach((k, v) -> {
                    dam.put(k, v.dam());
                    sire.put(k, v.sire());
                });
                out.put(e.getKey(), combineSeedValues(genes.get(e.getKey()), dam, sire));
            }
            return out;
        }

        public Horse horse(Map<String, Pair> genotype) {
            return horse(genotype, null, new Random()::nextDouble);
        }

        public Horse horse(Map<String, Pair> genotype, String sex) {
            return horse(genotype, sex, new Random()::nextDouble);
        }

        /** A horse from a stated genotype: every other locus at wild type, and a start value for
         *  each seed value it carries. Pairs are taken as (copy from the dam, copy from the sire).
         *  sex may be null: then the genotype's own sex pair decides, else a mare. */
        public Horse horse(Map<String, Pair> genotype, String sex, DoubleSupplier rng) {
            Map<String, Pair> full = complete(genotype, sex);
            String is = sexLocus() != null ? sexOf(full) : (sex != null ? sex : MARE);
            return new Horse(is, null, null, Collections.unmodifiableMap(full), startSeedValues(full, rng));
        }

        public Horse randomHorse(String breed) {
            return randomHorse(breed, null, null, new Random()::nextDouble);
        }

        public Horse randomHorse(String breed, String sex) {
            return randomHorse(breed, sex, null, new Random()::nextDouble);
        }

        public Horse randomHorse(String breed, String sex, String strain) {
            return randomHorse(breed, sex, strain, new Random()::nextDouble);
        }

        /** A random horse: a pair at every locus in use, and its seed values. With no breed
         *  (null), the general population. With no sex (null), the sex locus is drawn like any
         *  other. If the breed has strains and none is named, one is drawn by share. A locus
         *  with no table gets the wild-type pair. No invalid or deprecated allele and no
         *  retired locus is drawn. */
        public Horse randomHorse(String breed, String sex, String strain, DoubleSupplier rng) {
            Breed b = breed != null ? breeds.get(breed) : null;
            if (b != null && !b.strains().isEmpty() && strain == null) {
                List<GenotypeShare> rows = new ArrayList<>();
                for (Strain s : b.strains()) rows.add(new GenotypeShare(new Pair(s.name(), s.name()), s.share()));
                Pair drawn = sample(new GenotypeTable("", null, "estimated", rows), rng);
                strain = drawn != null ? drawn.a() : null;
            }
            Map<String, Pair> genotype = new TreeMap<>();
            Gene sexGene = sexLocus();
            if (sexGene != null) {
                String wild = sexGene.wildType().id();
                if (sex == null) {
                    genotype.put(sexGene.id(), draw(sexGene, MARE, genotypeTable(sexGene.id(), breed, strain), rng));
                    sex = sexOf(genotype);
                } else {
                    genotype.put(sexGene.id(), STALLION.equals(sex) ? new Pair(wild, otherSexAllele(sexGene)) : new Pair(wild, wild));
                }
            } else if (sex == null) {
                sex = MARE;
            }
            for (Gene gene : genes.values()) {
                if (sexGene == null || !gene.id().equals(sexGene.id())) {
                    genotype.put(gene.id(), draw(gene, sex, genotypeTable(gene.id(), breed, strain), rng));
                }
            }
            return new Horse(sex, breed, strain, Collections.unmodifiableMap(genotype), startSeedValues(genotype, rng));
        }

        private static Pair draw(Gene gene, String sex, GenotypeTable table, DoubleSupplier rng) {
            boolean male = STALLION.equals(sex);
            if (table != null) {
                Set<String> unusable = new HashSet<>();
                for (Allele a : gene.alleles()) if ("invalid".equals(a.quality()) || a.deprecated()) unusable.add(a.id());
                Allele placeholder = gene.placeholder();
                boolean bySex = gene.format() >= 3 && gene.sexLinked();
                boolean byPlaceholder = gene.format() < 3 && placeholder != null;
                List<GenotypeShare> rows = new ArrayList<>();
                for (GenotypeShare g : table.genotypes()) {
                    Pair p = g.alleles();
                    if ((p.a() != null && unusable.contains(p.a())) || (p.b() != null && unusable.contains(p.b()))) continue;
                    if (bySex && p.contains(null) != male) continue;
                    if (byPlaceholder && p.contains(placeholder.id()) != male) continue;
                    rows.add(g);
                }
                table = new GenotypeTable(table.locus(), table.population(), table.evidence(), rows);
            }
            Pair pair = table != null ? sample(table, rng) : null;
            return pair != null ? pair : wildPair(gene, male);
        }

        public Foal cross(Horse dam, Horse sire) {
            return cross(dam, sire, new Random()::nextDouble, true, false);
        }

        public Foal cross(Horse dam, Horse sire, DoubleSupplier rng) {
            return cross(dam, sire, rng, true, false);
        }

        /** One foal of two whole horses.
         *
         *  Its sex comes from the sex locus. Each parent passes one copy at every locus. Linked
         *  loci are passed together when phased is true (the parents' pairs are then read as
         *  (copy from the dam, copy from the sire)), and split as often as their separation
         *  says. A pair that cannot live is reported in nonviable, not redrawn. With survival,
         *  a pair with a stated chance of living is tested, and lostAt names the first lost. */
        public Foal cross(Horse dam, Horse sire, DoubleSupplier rng, boolean phased, boolean survival) {
            Map<String, Pair> genotype = new TreeMap<>();
            Map<String, int[]> passed = new HashMap<>();
            Gene sexGene = sexLocus();
            boolean male = false;
            if (sexGene != null) {
                Pair d = dam.genotype().get(sexGene.id());
                if (d == null) d = wildPair(sexGene, false);
                Pair s = sire.genotype().get(sexGene.id());
                if (s == null) s = new Pair(sexGene.wildType().id(), otherSexAllele(sexGene));
                int i = rng.getAsDouble() < 0.5 ? 0 : 1;
                int j = rng.getAsDouble() < 0.5 ? 0 : 1;
                genotype.put(sexGene.id(), new Pair(d.get(i), s.get(j)));
                passed.put(sexGene.id(), new int[] {i, j});
                male = STALLION.equals(sexOf(genotype));
            }
            Set<String> done = new HashSet<>(genotype.keySet());
            for (String locus : genes.keySet()) {
                if (done.contains(locus)) continue;
                List<String> group = new ArrayList<>();
                group.add(locus);
                if (phased) {
                    // Everything linked to this locus, directly or through another, in id order.
                    boolean grow = true;
                    while (grow) {
                        grow = false;
                        for (Gene gene : genes.values()) {
                            String other = gene.id();
                            if (group.contains(other) || done.contains(other)) continue;
                            if (gene.linkage().stream().anyMatch(l -> group.contains(l.with()))) {
                                group.add(other);
                                grow = true;
                            }
                        }
                    }
                    Collections.sort(group);
                }
                int[][] sides = new int[2][group.size()];
                for (int parent = 0; parent < 2; parent++) {
                    int side = 0;
                    for (int k = 0; k < group.size(); k++) {
                        double u = rng.getAsDouble();
                        if (k == 0) side = u < 0.5 ? 0 : 1;
                        else if (u * 100.0 < genes.get(group.get(k)).separation(group.get(k - 1))) side = 1 - side;
                        sides[parent][k] = side;
                    }
                }
                for (int k = 0; k < group.size(); k++) {
                    String member = group.get(k);
                    Gene gene = genes.get(member);
                    Pair d = dam.genotype().get(member);
                    if (d == null) d = wildPair(gene, false);
                    Pair s = sire.genotype().get(member);
                    if (s == null) s = wildPair(gene, true);
                    d = gene.pair(d.a(), d.b());
                    s = gene.pair(s.a(), s.b());
                    int i = sides[0][k], j = sides[1][k];
                    if (gene.format() >= 3 && gene.sexLinked()) {
                        // The sire has one copy: it goes to his daughters (x-linked) or his sons (y-linked).
                        boolean x = "x_linked".equals(gene.inheritance());
                        j = s.a() != null ? 0 : 1;
                        boolean gives = x ? !male : male;
                        genotype.put(member, new Pair(x ? d.get(i) : null, gives ? s.get(j) : null));
                    } else {
                        genotype.put(member, new Pair(d.get(i), s.get(j)));
                    }
                    passed.put(member, new int[] {i, j});
                    done.add(member);
                }
            }
            List<String> nonviable = new ArrayList<>();
            for (Map.Entry<String, Pair> e : genotype.entrySet()) {
                Outcome o = genes.get(e.getKey()).outcome(e.getValue().a(), e.getValue().b());
                if (o != null && !o.viable()) nonviable.add(e.getKey());
            }
            String lostAt = null;
            if (survival) {
                for (Map.Entry<String, Pair> e : genotype.entrySet()) {
                    Object chance = null;
                    for (Object r : list(genes.get(e.getKey()).raw().get("genotypes"))) {
                        if (pairOf(obj(r).get("alleles")).sameAs(e.getValue())) {
                            chance = obj(r).get("survival");
                            break;
                        }
                    }
                    if (chance == null) continue;
                    double c = chance instanceof List ? (num(list(chance).get(0)) + num(list(chance).get(1))) / 2.0 : num(chance);
                    if (rng.getAsDouble() >= c) {
                        lostAt = e.getKey();
                        break;
                    }
                }
            }
            Map<String, Map<String, SeedCopies>> seeds = new TreeMap<>();
            Horse[] parents = {dam, sire};
            for (Map.Entry<String, Pair> e : genotype.entrySet()) {
                String locus = e.getKey();
                for (SeedValue s : genes.get(locus).seedValues()) {
                    Object[] values = new Object[2];
                    for (int c = 0; c < 2; c++) {
                        String allele = e.getValue().get(c);
                        if (allele == null || !s.on().contains(allele)) continue;
                        Map<String, SeedCopies> byseed = parents[c].seeds().get(locus);
                        SeedCopies theirs = byseed != null ? byseed.get(s.id()) : null;
                        values[c] = inheritSeedValue(s, theirs != null ? theirs.get(passed.get(locus)[c]) : null, rng);
                    }
                    if (values[0] != null || values[1] != null) {
                        seeds.computeIfAbsent(locus, k -> new LinkedHashMap<>()).put(s.id(), new SeedCopies(values[0], values[1]));
                    }
                }
            }
            return new Foal(new Horse(male ? STALLION : MARE, null, null, Collections.unmodifiableMap(genotype), seeds),
                    Collections.unmodifiableList(nonviable), lostAt);
        }
    }

    // Reading the files.

    /** Read one JSON file with this reader's own parser: objects are Maps in key order, arrays
     *  Lists, numbers Doubles, JSON null is null. */
    public static Object readJson(Path file) {
        try {
            return new Json(Files.readString(file, StandardCharsets.UTF_8)).document();
        } catch (IOException e) {
            throw new UncheckedIOException(e);
        }
    }

    private static List<Map<String, Object>> readDir(Path dir) {
        List<Map<String, Object>> out = new ArrayList<>();
        if (!Files.isDirectory(dir)) return out;
        try (Stream<Path> files = Files.list(dir)) {
            List<Path> paths = files.filter(p -> p.getFileName().toString().endsWith(".json")).sorted().toList();
            for (Path p : paths) out.add(obj(readJson(p)));
            return out;
        } catch (IOException e) {
            throw new UncheckedIOException(e);
        }
    }

    private static GenotypeTable table(Map<String, Object> d, String locus, String population, List<String> alleleOrder,
                                       String inheritance) {
        List<GenotypeShare> genotypes = new ArrayList<>();
        for (Object g : list(d.get("genotypes"))) {
            genotypes.add(new GenotypeShare(pairOf(obj(g).get("alleles")), num(obj(g).get("percent"))));
        }
        List<AlleleShare> alleles = new ArrayList<>();
        for (Object a : list(d.get("alleles"))) {
            alleles.add(new AlleleShare((String) obj(a).get("allele"), num(obj(a).get("frequency"))));
        }
        String stored = !genotypes.isEmpty() && !alleles.isEmpty() ? "both" : !alleles.isEmpty() ? "alleles" : "genotypes";
        if (genotypes.isEmpty()) {
            // Random mating: a pair of one allele is its frequency squared, a pair of two is twice the product.
            boolean y = "y_linked".equals(inheritance);
            for (int i = 0; i < alleles.size(); i++) {
                AlleleShare a = alleles.get(i);
                for (int j = i; j < alleles.size() && !y; j++) {
                    AlleleShare b = alleles.get(j);
                    double percent = i == j ? a.frequency() * a.frequency() * 100.0
                                            : 2.0 * a.frequency() * b.frequency() * 100.0;
                    genotypes.add(new GenotypeShare(new Pair(a.allele(), b.allele()), percent));
                }
            }
            if (y || "x_linked".equals(inheritance)) {
                for (AlleleShare a : alleles) genotypes.add(new GenotypeShare(new Pair(a.allele(), null), a.frequency() * 100.0));
            }
        } else if (alleles.isEmpty()) {
            // Counted: each copy of an allele in a pair counts the pair's percent once.
            double total = 0.0;
            for (GenotypeShare g : genotypes) {
                if (g.alleles().a() != null) total += g.percent();
                if (g.alleles().b() != null) total += g.percent();
            }
            for (String allele : alleleOrder) {
                double count = 0.0;
                boolean seen = false;
                for (GenotypeShare g : genotypes) {
                    for (int c = 0; c < 2; c++) {
                        if (allele.equals(g.alleles().get(c))) {
                            count += g.percent();
                            seen = true;
                        }
                    }
                }
                if (seen && total > 0) alleles.add(new AlleleShare(allele, count / total));
            }
        }
        return new GenotypeTable(locus, population, (String) d.get("evidence"), Collections.unmodifiableList(genotypes),
                Collections.unmodifiableList(alleles), stored, (String) d.get("derived"));
    }

    private static List<Citation> citations(Map<String, Object> d) {
        List<Citation> out = new ArrayList<>();
        for (Object o : list(d.get("citations"))) {
            Map<String, Object> c = obj(o);
            out.add(new Citation((String) c.get("source"), (String) c.get("label"), (String) c.get("url"),
                    bool(c.get("verified"), false), (String) c.get("id")));
        }
        return Collections.unmodifiableList(out);
    }

    /** The format number of a file, or an error naming the file if it is not one of the two known. */
    private static int format(Map<String, Object> d, String folder, int first, int second) {
        Object f = d.get("format");
        if (f instanceof Number n && (n.doubleValue() == first || n.doubleValue() == second)) return n.intValue();
        throw new IllegalArgumentException(folder + "/" + d.get("id") + ".json: format " + text(f)
                + " is not one this reader knows (" + first + " and " + second + ")");
    }

    private static SeedValue seedValue(Map<String, Object> s) {
        List<Object> range = list(s.get("range"));
        Map<String, Object> start = obj(s.get("start")), inherit = obj(s.get("inherit"));
        return new SeedValue((String) s.get("id"), (String) s.get("name"), (String) s.get("kind"), strings(s.get("on")),
                strings(s.get("values")), range.size() == 2 ? (Double) num(range.get(0)) : null,
                range.size() == 2 ? (Double) num(range.get(1)) : null, (String) start.get("shape"),
                start.get("mean") instanceof Number m ? (Double) m.doubleValue() : null,
                start.get("sd") instanceof Number sd ? (Double) sd.doubleValue() : null,
                num(inherit.get("drift_sd")), num(inherit.get("redraw_chance")), (String) s.get("combine"), s);
    }

    private static Gene parseGene(Map<String, Object> d) {
        int format = format(d, "genes", 2, 3);
        String id = (String) d.get("id");
        String inheritance = (String) d.get("inheritance");
        List<Allele> alleles = new ArrayList<>();
        List<String> order = new ArrayList<>();
        for (Object o : list(d.get("alleles"))) {
            Map<String, Object> a = obj(o);
            order.add((String) a.get("id"));
            alleles.add(new Allele((String) a.get("id"), (String) a.get("name"), bool(a.get("wild_type"), false),
                    (String) a.get("quality"), (String) a.get("placeholder"), strings(a.get("aliases")),
                    strings(a.get("composed_of")), bool(a.get("deprecated"), false)));
        }
        List<Phenotype> phenotypes = new ArrayList<>();
        for (Object o : list(d.get("phenotypes"))) {
            Map<String, Object> p = obj(o);
            List<Act> acts = new ArrayList<>();
            for (Object a : list(p.get("acts_on"))) {
                acts.add(new Act((String) obj(a).get("action"), (String) obj(a).get("pigment"), (String) obj(a).get("where")));
            }
            Map<String, Object> m = obj(p.get("masks"));
            Mask mask = m.isEmpty() ? null : new Mask(m.get("what") instanceof String w ? w : null, strings(m.get("what")),
                    (String) m.get("onset"), bool(m.get("complete"), true));
            phenotypes.add(new Phenotype((String) p.get("id"), (String) p.get("name"), (String) p.get("description"),
                    bool(p.get("changes_coat"), false), bool(p.get("documented"), true),
                    Collections.unmodifiableList(acts), mask));
        }
        List<Condition> conditions = new ArrayList<>();
        for (Object o : list(d.get("conditions"))) {
            Map<String, Object> c = obj(o);
            conditions.add(new Condition((String) c.get("id"), (String) c.get("name"), (String) c.get("description"),
                    (String) c.get("severity")));
        }
        List<GenotypeTable> frequencies = new ArrayList<>();
        for (Object t : list(d.get("frequencies"))) {
            frequencies.add(table(obj(t), id, (String) obj(t).get("population"), order, inheritance));
        }
        Map<String, Object> pos = obj(d.get("position"));
        Position position = pos.isEmpty() ? null : new Position(text(pos.get("assembly")), text(pos.get("chromosome")),
                (long) num(pos.get("start")), pos.get("end") instanceof Number e ? (Long) e.longValue() : null, pos);
        List<Linkage> linkage = new ArrayList<>();
        for (Object o : list(d.get("linkage"))) {
            Map<String, Object> l = obj(o), sep = obj(l.get("separation"));
            linkage.add(new Linkage((String) l.get("with"), num(sep.get("percent")), (String) sep.get("evidence"), l));
        }
        List<Map<String, Object>> effects = new ArrayList<>();
        for (Object o : list(d.get("effects"))) effects.add(obj(o));
        List<SeedValue> seeds = new ArrayList<>();
        for (Object o : list(d.get("seed_values"))) seeds.add(seedValue(obj(o)));
        seeds.sort((x, y) -> x.id().compareTo(y.id()));
        return new Gene(id, (String) d.get("name"), (String) d.get("symbol"), (String) d.get("chromosome"),
                (String) d.get("evidence"), (String) d.get("summary"), inheritance,
                bool(d.get("affects_coat"), false), bool(d.get("affects_eye"), false), Collections.unmodifiableList(alleles),
                Collections.unmodifiableList(phenotypes), Collections.unmodifiableList(conditions),
                Collections.unmodifiableList(frequencies), citations(d), d,
                format, strings(d.get("aliases")), position, Collections.unmodifiableList(linkage), (String) d.get("dosage"),
                Collections.unmodifiableList(effects), Collections.unmodifiableList(seeds),
                d.get("retired") instanceof Map ? obj(d.get("retired")) : null, strings(d.get("replaces")));
    }

    private static Breed parseBreed(Map<String, Object> d) {
        format(d, "breeds", 1, 2);
        List<GenotypeTable> pools = new ArrayList<>();
        for (Object p : list(d.get("pools"))) {
            pools.add(table(obj(p), (String) obj(p).get("locus"), null, List.of(), "autosomal"));
        }
        List<Strain> strains = new ArrayList<>();
        for (Object o : list(d.get("strains"))) {
            Map<String, Object> s = obj(o);
            List<GenotypeTable> sp = new ArrayList<>();
            for (Object p : list(s.get("pools"))) {
                sp.add(table(obj(p), (String) obj(p).get("locus"), null, List.of(), "autosomal"));
            }
            strains.add(new Strain((String) s.get("name"), num(s.get("share")), Collections.unmodifiableList(sp)));
        }
        List<String> codes = new ArrayList<>();
        Object code = d.get("country_code");
        if (code instanceof String) {
            codes.add((String) code);
        } else {
            for (Object o : list(code)) {
                codes.add((String) o);
            }
        }
        return new Breed((String) d.get("id"), (String) d.get("name"), (String) d.get("country"),
                (String) d.get("description"), obj(d.get("scores")), Collections.unmodifiableList(pools),
                Collections.unmodifiableList(strains), citations(d), d,
                (int) num(d.get("format")), Boolean.TRUE.equals(d.get("reviewed")), Collections.unmodifiableList(codes));
    }

    private static FamousHorse parseFamousHorse(Map<String, Object> d) {
        Object f = d.get("format");
        if (!(f instanceof Number n && n.doubleValue() == 1)) {
            throw new IllegalArgumentException("horses/" + d.get("id") + ".json: format " + text(f)
                    + " is not one this reader knows (1)");
        }
        Map<String, Pair> genotype = new TreeMap<>();
        obj(d.get("genotype")).forEach((locus, p) -> genotype.put(locus, new Pair((String) list(p).get(0), (String) list(p).get(1))));
        Map<String, List<String>> basis = new TreeMap<>();
        obj(d.get("basis")).forEach((locus, w) -> basis.put(locus, strings(w)));
        return new FamousHorse((String) d.get("id"), (String) d.get("name"), (String) d.get("layer"),
                Boolean.TRUE.equals(d.get("reviewed")), (String) d.get("confidence"), (String) d.get("sex"),
                Collections.unmodifiableMap(genotype), Collections.unmodifiableMap(basis), citations(d), d, 1,
                strings(d.get("aliases")), Boolean.TRUE.equals(d.get("gelding")), (String) d.get("breed"),
                d.get("work") instanceof Map ? obj(d.get("work")) : null, parent(d.get("sire")), parent(d.get("dam")),
                strings(d.get("tested_by")));
    }

    private static Parent parent(Object o) {
        if (!(o instanceof Map)) return null;
        return new Parent((String) obj(o).get("name"), (String) obj(o).get("horse"));
    }

    @SuppressWarnings("unchecked")
    private static Map<String, Object> obj(Object o) {
        return o instanceof Map ? (Map<String, Object>) o : Collections.emptyMap();
    }

    @SuppressWarnings("unchecked")
    private static List<Object> list(Object o) {
        return o instanceof List ? (List<Object>) o : Collections.emptyList();
    }

    private static List<String> strings(Object o) {
        List<String> out = new ArrayList<>();
        for (Object s : list(o)) out.add((String) s);
        return Collections.unmodifiableList(out);
    }

    private static Pair pairOf(Object o) {
        List<Object> l = list(o);
        return new Pair((String) l.get(0), (String) l.get(1));
    }

    private static double num(Object o) {
        return o instanceof Number n ? n.doubleValue() : 0;
    }

    private static boolean bool(Object o, boolean fallback) {
        return o instanceof Boolean b ? b : fallback;
    }

    /** A JSON value as text: a whole number without a decimal point. */
    private static String text(Object o) {
        if (o instanceof Double d && d == Math.rint(d) && Math.abs(d) < 1e15) return Long.toString(d.longValue());
        return String.valueOf(o);
    }

    /** A small JSON parser. Objects keep their key order; numbers are Doubles; null stays null. */
    private static final class Json {
        private final String s;
        private int i;

        Json(String s) {
            this.s = s;
            if (s.startsWith("\uFEFF")) i = 1;
        }

        Object document() {
            Object v = value();
            space();
            if (i != s.length()) throw error("trailing text");
            return v;
        }

        private Object value() {
            space();
            if (i >= s.length()) throw error("unexpected end");
            char c = s.charAt(i);
            switch (c) {
                case '{': return object();
                case '[': return array();
                case '"': return string();
                case 't': return word("true", Boolean.TRUE);
                case 'f': return word("false", Boolean.FALSE);
                case 'n': return word("null", null);
                default: return number();
            }
        }

        private Map<String, Object> object() {
            Map<String, Object> m = new LinkedHashMap<>();
            i++;
            space();
            if (peek() == '}') { i++; return m; }
            while (true) {
                space();
                if (peek() != '"') throw error("expected a key");
                String k = string();
                space();
                expect(':');
                m.put(k, value());
                space();
                if (peek() == ',') { i++; continue; }
                expect('}');
                return m;
            }
        }

        private List<Object> array() {
            List<Object> l = new ArrayList<>();
            i++;
            space();
            if (peek() == ']') { i++; return l; }
            while (true) {
                l.add(value());
                space();
                if (peek() == ',') { i++; continue; }
                expect(']');
                return l;
            }
        }

        private String string() {
            i++;
            StringBuilder b = new StringBuilder();
            while (true) {
                if (i >= s.length()) throw error("unterminated string");
                char c = s.charAt(i++);
                if (c == '"') return b.toString();
                if (c != '\\') { b.append(c); continue; }
                char e = s.charAt(i++);
                switch (e) {
                    case '"', '\\', '/' -> b.append(e);
                    case 'b' -> b.append('\b');
                    case 'f' -> b.append('\f');
                    case 'n' -> b.append('\n');
                    case 'r' -> b.append('\r');
                    case 't' -> b.append('\t');
                    case 'u' -> { b.append((char) Integer.parseInt(s.substring(i, i + 4), 16)); i += 4; }
                    default -> throw error("bad escape");
                }
            }
        }

        private Double number() {
            int start = i;
            while (i < s.length() && "+-0123456789.eE".indexOf(s.charAt(i)) >= 0) i++;
            if (start == i) throw error("unexpected character");
            return Double.parseDouble(s.substring(start, i));
        }

        private Object word(String w, Object v) {
            if (!s.startsWith(w, i)) throw error("unexpected word");
            i += w.length();
            return v;
        }

        private void space() {
            while (i < s.length() && Character.isWhitespace(s.charAt(i))) i++;
        }

        private char peek() {
            return i < s.length() ? s.charAt(i) : '\0';
        }

        private void expect(char c) {
            if (peek() != c) throw error("expected '" + c + "'");
            i++;
        }

        private IllegalArgumentException error(String what) {
            return new IllegalArgumentException("JSON: " + what + " at offset " + i);
        }
    }
}
