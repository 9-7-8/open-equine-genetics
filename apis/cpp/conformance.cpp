// Prints the conformance report described in apis/README.md. Every port prints the same.
//
//     conformance ../..

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "open_equine_genetics.hpp"

using oeg::Json;

static std::string al(const oeg::Copy& a) { return a ? *a : "-"; }

static std::string pair(const oeg::Pair& p) { return al(p.first) + "/" + al(p.second); }

static std::string phen(const std::optional<oeg::Outcome>& o) {
    return o && o->phenotype ? o->phenotype->id : "-";
}

static std::string join(const std::vector<std::string>& items, const std::string& sep = ",") {
    if (items.empty()) return "-";
    std::string out;
    for (const auto& item : items) out += (out.empty() ? "" : sep) + item;
    return out;
}

static std::string fixed(double x, int decimals) {
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", decimals, x);
    return text;
}

static std::string whole(double x) {
    char text[64];
    std::snprintf(text, sizeof text, "%.0f", x);
    return text;
}

// A seed value: six decimals for a number, plain digits for a whole number, the word itself.
static std::string value(const oeg::Value& v) {
    if (!v.has()) return "-";
    if (v.type == oeg::Value::Type::word) return v.word;
    return v.whole ? whole(v.number) : fixed(v.number, 6);
}

// A string or a number of a file, as it is written.
static std::string plain(const Json& v) {
    if (v.type == Json::Type::string) return v.string;
    if (v.type == Json::Type::number) {
        if (v.whole) return whole(v.number);
        char text[64];
        std::snprintf(text, sizeof text, "%.17g", v.number);
        return text;
    }
    return "-";
}

static bool has_key(const Json& v, const char* key) { return v.find(key) != nullptr; }

static std::string text(const Json& v, const char* key) {
    const Json* found = v.find(key);
    return found && found->type == Json::Type::string ? found->string : "";
}

static oeg::Genotype genotype_of(const Json& horse) {
    oeg::Genotype out;
    const Json* g = horse.find("genotype");
    if (!g) return out;
    for (std::size_t i = 0; i < g->keys.size(); ++i) out[g->keys[i]] = oeg::detail::pair_of(g->values[i]);
    return out;
}

// The random source of the report: the same numbers in every port.
static oeg::Rng lcg(double seed) {
    auto state = std::make_shared<std::uint64_t>(static_cast<std::uint64_t>(seed) % 2147483648ULL);
    return [state]() {
        *state = (*state * 1103515245ULL + 12345ULL) % 2147483648ULL;
        return static_cast<double>(*state) / 2147483648.0;
    };
}

struct Report {
    std::string out;
    void line(const std::string& s) {
        out += s;
        out += '\n';
    }
};

static void core(const oeg::Database& db, Report& r) {
    r.line("== core");
    for (const auto& [id, gene] : db.all_genes) {
        r.line("gene " + id + " " + gene.inheritance + " " + gene.evidence + " alleles=" +
               std::to_string(gene.alleles.size()));
        std::vector<oeg::GenotypeRow> rows = gene.genotypes;
        rows.insert(rows.end(), gene.nonviable_genotypes.begin(), gene.nonviable_genotypes.end());
        for (const auto& row : rows) {
            auto o = gene.outcome(row.alleles.second, row.alleles.first);
            std::string conditions;
            for (const auto& c : o->conditions) conditions += (conditions.empty() ? "" : ",") + c.id;
            r.line("  outcome " + pair(o->alleles) + " -> " + phen(o) + " [" + conditions + "] viable=" +
                   (o->viable ? "true" : "false"));
        }
        if (gene.interactions) {
            for (const auto& entry : gene.interactions->table) {
                oeg::Genotype context(entry.with.begin(), entry.with.end());
                auto o = gene.outcome(entry.alleles.first, entry.alleles.second, context);
                std::string with;
                for (const auto& [locus, p] : entry.with) with += (with.empty() ? "" : ",") + locus + "=" + pair(p);
                r.line("  with " + with + " : " + pair(o->alleles) + " -> " + phen(o));
            }
        }
        // The dam is the first mare's pair, the sire the last stallion's, heterozygous where possible.
        const oeg::Allele* placeholder = gene.placeholder();
        auto missing = [&](const oeg::Pair& p) {
            if (gene.format >= 3) return !p.first || !p.second;
            return placeholder && ((p.first && *p.first == placeholder->id) || (p.second && *p.second == placeholder->id));
        };
        const bool linked = gene.sex_linked();
        std::vector<oeg::Pair> mares, sires, mares_het, sires_het;
        for (const auto& row : gene.genotypes) {
            const oeg::Pair& p = row.alleles;
            const bool het = p.first != p.second;
            if (!linked || !missing(p)) {
                mares.push_back(p);
                if (het) mares_het.push_back(p);
            }
            if (!linked || missing(p)) {
                sires.push_back(p);
                if (het) sires_het.push_back(p);
            }
        }
        if (mares.empty() || sires.empty()) throw std::runtime_error(id + ": no pair to cross");
        const oeg::Pair dam = (mares_het.empty() ? mares : mares_het).front();
        const oeg::Pair sire = (sires_het.empty() ? sires : sires_het).back();
        r.line("  cross " + pair(dam) + " x " + pair(sire));
        for (const auto& child : gene.cross(dam, sire))
            r.line("    " + pair(child.alleles) + " " + fixed(child.probability, 6) + " " + phen(child.outcome));
    }
    std::size_t i = 0;
    for (const auto& [id, breed] : db.breeds) {
        {
            std::string codes;
            for (const auto& c : breed.country_code) codes += (codes.empty() ? "" : "|") + c;
            r.line("breed " + id + " strains=" + std::to_string(breed.strains.size()) + " format=" + std::to_string(breed.format) +
                   " reviewed=" + (breed.reviewed ? "true" : "false") + " country_code=" + (codes.empty() ? "-" : codes));
        }
        std::vector<std::string> sexes{oeg::MARE};
        if (i < 3) sexes.push_back(oeg::STALLION);
        for (const auto& sex : sexes) {
            oeg::Horse horse = db.random_horse(id, sex, "", [] { return 0.5; });
            r.line("  horse " + horse.sex + " strain=" + (horse.strain.empty() ? "-" : horse.strain));
            auto outcomes = db.outcomes(horse.genotype);
            for (const auto& [locus, p] : horse.genotype) r.line("    " + locus + " " + pair(p) + " " + phen(outcomes[locus]));
        }
        ++i;
    }
}

static void fields(const oeg::Database& db, Report& r) {
    r.line("== fields");
    for (const auto& [id, g] : db.all_genes) {
        std::string position = "-";
        if (g.position) {
            const Json& pos = *g.position;
            const Json& start = oeg::detail::at(pos, "start");
            const Json* end = pos.find("end");
            position = plain(oeg::detail::at(pos, "assembly")) + ":" + plain(oeg::detail::at(pos, "chromosome")) + ":" +
                       plain(start) + "-" + plain(end ? *end : start);
        }
        std::vector<std::string> linkage, seeds;
        for (const auto& l : g.linkage) linkage.push_back(l.with + ":" + fixed(l.percent, 4) + ":" + l.evidence);
        for (const auto& s : g.seed_values) seeds.push_back(s.id + ":" + s.kind);
        const bool retired = g.retired && !(g.retired->type == Json::Type::object && g.retired->keys.empty());
        r.line("locus " + id + " format=" + std::to_string(g.format) + " retired=" + (retired ? "true" : "false") +
               " dosage=" + (g.dosage && !g.dosage->empty() ? *g.dosage : "-") + " aliases=" + join(g.aliases, "|") +
               " position=" + position + " replaces=" + join(g.replaces) + " linkage=" + join(linkage) +
               " seeds=" + join(seeds) + " effects=" + std::to_string(g.effects.size()));
        for (const auto& a : g.alleles) {
            if (a.aliases.empty() && a.composed_of.empty() && !a.deprecated) continue;
            r.line("  allele " + a.id + " aliases=" + join(a.aliases, "|") + " composed_of=" + join(a.composed_of, "+") +
                   " deprecated=" + (a.deprecated ? "true" : "false"));
        }
    }
}

static void frequencies(const oeg::Database& db, Report& r) {
    r.line("== frequencies");
    for (const auto& [id, g] : db.all_genes) {
        for (const auto& t : g.frequencies) {
            const std::string population = t.population.value_or("");
            r.line("table " + id + " | " + population + " | stored=" + t.stored + " derived=" +
                   (t.derived && !t.derived->empty() ? *t.derived : "-"));
            for (const auto& a : *g.allele_frequencies(population)) r.line("  allele " + a.allele + " " + fixed(a.frequency, 6));
            for (const auto& row : *g.genotype_table(population))
                r.line("  genotype " + pair(row.alleles) + " " + fixed(row.percent, 6));
        }
    }
}

static void seed_lines(const oeg::Database& db, const oeg::Horse& horse, Report& r) {
    const auto combined = db.seed_values(horse);
    for (const auto& [locus, by_seed] : horse.seeds) {
        auto at_locus = combined.find(locus);
        for (const auto& [seed_id, v] : by_seed) {
            oeg::Value both;
            if (at_locus != combined.end()) {
                auto at_seed = at_locus->second.find(seed_id);
                if (at_seed != at_locus->second.end()) both = at_seed->second;
            }
            r.line("  seed " + locus + " " + seed_id + " " + value(v[0]) + " " + value(v[1]) + " combined=" + value(both));
        }
    }
}

static void tests(const oeg::Database& db, const Json& t, Report& r) {
    r.line("== find");
    for (const auto& name : oeg::detail::strings(t, "find", true)) {
        std::vector<std::string> found;
        for (const auto& m : db.find(name)) found.push_back((m.kind == "locus" ? m.locus : m.locus + "/" + m.allele) + ":" + m.kind);
        r.line("find " + name + " -> " + join(found));
    }
    r.line("== horses");
    std::map<std::string, oeg::Genotype> by_id;
    for (const auto& h : oeg::detail::arr(t, "horses", true)) {
        const std::string id = oeg::detail::str(h, "id");
        by_id[id] = genotype_of(h);
        const oeg::Genotype genotype = db.complete(by_id[id]);
        const oeg::PigmentState pigment = db.pigment_state(genotype);
        r.line("horse " + id + " sex=" + db.sex_of(genotype));
        r.line("  pigment eumelanin=" + pigment.eumelanin + " pheomelanin=" + pigment.pheomelanin);
        const auto grown = db.outcomes(genotype);
        const auto newborn = db.outcomes(genotype, true);
        for (const auto& [locus, o] : grown) {
            if (o && o->state != oeg::ABSENT)
                r.line("  " + locus + " " + pair(genotype.at(locus)) + " " + phen(o) + " " + o->state + " carried=" +
                       (o->carried ? o->carried->id : "-") + " hidden_by=" + join(o->hidden_by));
        }
        for (const auto& [locus, o] : newborn) {
            if (o && o->state != grown.at(locus)->state)
                r.line("  newborn " + locus + " " + o->state + " hidden_by=" + join(o->hidden_by));
        }
        const auto name = db.colour_name(genotype, "en");
        r.line("  name " + (name ? *name : "-"));
    }
    r.line("== random");
    for (const auto& x : oeg::detail::arr(t, "random", true)) {
        const oeg::Horse horse =
            db.random_horse(text(x, "breed"), text(x, "sex"), text(x, "strain"), lcg(oeg::detail::num(x, "seed")));
        r.line("random " + oeg::detail::str(x, "id") + " sex=" + horse.sex + " strain=" +
               (horse.strain.empty() ? "-" : horse.strain));
        for (const auto& [locus, p] : horse.genotype) r.line("  " + locus + " " + pair(p));
        seed_lines(db, horse, r);
    }
    r.line("== cross");
    for (const auto& c : oeg::detail::arr(t, "crosses", true)) {
        const oeg::Rng rng = lcg(oeg::detail::num(c, "seed"));
        const oeg::Horse dam = db.horse(by_id.at(oeg::detail::str(c, "dam")), oeg::MARE, rng);
        const oeg::Horse sire = db.horse(by_id.at(oeg::detail::str(c, "sire")), oeg::STALLION, rng);
        const bool phased = has_key(c, "phased") ? oeg::detail::boolean(c, "phased") : true;
        const oeg::Foal foal = db.cross(dam, sire, rng, phased);
        const std::vector<std::string> show = oeg::detail::strings(c, "show", true);
        r.line("cross " + oeg::detail::str(c, "id") + " sex=" + foal.horse.sex + " nonviable=" + join(foal.nonviable));
        const std::pair<const oeg::Horse*, const char*> listed[] = {{&dam, "dam"}, {&sire, "sire"}, {&foal.horse, "foal"}};
        for (const auto& [horse, label] : listed) {
            for (const auto& locus : show) {
                auto it = horse->genotype.find(locus);
                if (it != horse->genotype.end()) r.line(std::string("  ") + label + " " + locus + " " + pair(it->second));
            }
        }
        seed_lines(db, foal.horse, r);
    }
}

static void famous(const oeg::Database& db, Report& r) {
    r.line("== famous");
    for (const auto& [id, h] : db.famous_horses) {
        r.line("famous " + id + " format=" + std::to_string(h.format) + " layer=" + h.layer + " confidence=" + h.confidence +
               " reviewed=" + (h.reviewed ? "true" : "false") + " sex=" + h.sex + " gelding=" + (h.gelding ? "true" : "false") +
               " breed=" + h.breed.value_or("-") + " work=" + (h.work ? h.work->medium : std::string("-")) +
               " dam=" + (h.dam && h.dam->horse ? *h.dam->horse : std::string("-")) +
               " sire=" + (h.sire && h.sire->horse ? *h.sire->horse : std::string("-")) +
               " tested_by=" + join(h.tested_by) + " citations=" + std::to_string(h.citations.size()));
        for (const auto& [locus, p] : h.genotype) {
            const auto& b = h.basis.at(locus);
            r.line("  " + locus + " " + pair(p) + " " + b.first + "/" + b.second);
        }
        r.line("  name " + db.colour_name(db.complete(h.genotype, h.sex)).value_or("-"));
    }
}

int main(int argc, char** argv) {
    try {
        const std::filesystem::path root = argc > 1 ? argv[1] : "../..";
        const oeg::Database db = oeg::Database::load(root);
        Report r;
        core(db, r);
        fields(db, r);
        frequencies(db, r);
        const std::filesystem::path file = root / "apis" / "test-horses.json";
        std::error_code ec;
        if (std::filesystem::is_regular_file(file, ec)) tests(db, oeg::read_json(file), r);
        if (!db.famous_horses.empty()) famous(db, r);
#ifdef _WIN32
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        std::fwrite(r.out.data(), 1, r.out.size(), stdout);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
