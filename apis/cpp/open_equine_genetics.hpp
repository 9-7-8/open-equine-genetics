// Open Equine Genetics: a small reader for the genes/, breeds/, names/ and horses/ JSON files.
//
// One header, C++17, standard library only. Copy it into your project.
//
//     auto db = oeg::Database::load("path/to/open-equine-genetics");
//     db.gene("extension")->outcome("E", "e")->phenotype->name;    // "Wild type"
//     db.colour_name({{"extension", {"E", "e"}}, {"matp", {"Cr", "N"}}});   // "buckskin"
//
// It reads gene formats 2 and 3 side by side. The API is the same in every language in
// apis/; apis/README.md describes it. Where a breed, strain or sex is optional, an empty
// string means "none". One copy of a pair is a std::optional<std::string>: no value is
// the missing copy on a sex-linked locus.

#ifndef OPEN_EQUINE_GENETICS_HPP
#define OPEN_EQUINE_GENETICS_HPP

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace oeg {

namespace detail {

// A parsed JSON value. Objects keep their keys in file order.
struct Json {
    enum class Type { null, boolean, number, string, array, object };
    Type type = Type::null;
    bool boolean = false;
    double number = 0.0;
    bool whole = false;             // a number written without a fraction or an exponent
    std::string string;
    std::vector<Json> items;        // array elements
    std::vector<std::string> keys;  // object keys, in file order
    std::vector<Json> values;       // object values, matching keys

    bool is_null() const { return type == Type::null; }

    const Json* find(const std::string& key) const {
        for (std::size_t i = 0; i < keys.size(); ++i)
            if (keys[i] == key) return &values[i];
        return nullptr;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& text) : s_(text) {}

    Json parse() {
        if (s_.compare(0, 3, "\xEF\xBB\xBF") == 0) i_ = 3;
        skip_ws();
        Json v = value();
        skip_ws();
        if (i_ != s_.size()) fail("unexpected text after the value");
        return v;
    }

private:
    const std::string& s_;
    std::size_t i_ = 0;

    [[noreturn]] void fail(const std::string& what) const {
        throw std::runtime_error("bad JSON at byte " + std::to_string(i_) + ": " + what);
    }

    void skip_ws() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) ++i_;
    }

    char peek() const { return i_ < s_.size() ? s_[i_] : '\0'; }

    void expect(char c) {
        if (peek() != c) fail(std::string("expected '") + c + "'");
        ++i_;
    }

    bool word(const char* w) {
        std::size_t n = std::strlen(w);
        if (s_.compare(i_, n, w) != 0) return false;
        i_ += n;
        return true;
    }

    Json value() {
        Json v;
        char c = peek();
        if (c == '{') {
            ++i_;
            v.type = Json::Type::object;
            skip_ws();
            if (peek() == '}') { ++i_; return v; }
            for (;;) {
                skip_ws();
                if (peek() != '"') fail("expected a key");
                v.keys.push_back(string());
                skip_ws();
                expect(':');
                skip_ws();
                v.values.push_back(value());
                skip_ws();
                if (peek() == ',') { ++i_; continue; }
                expect('}');
                return v;
            }
        }
        if (c == '[') {
            ++i_;
            v.type = Json::Type::array;
            skip_ws();
            if (peek() == ']') { ++i_; return v; }
            for (;;) {
                skip_ws();
                v.items.push_back(value());
                skip_ws();
                if (peek() == ',') { ++i_; continue; }
                expect(']');
                return v;
            }
        }
        if (c == '"') { v.type = Json::Type::string; v.string = string(); return v; }
        if (word("true")) { v.type = Json::Type::boolean; v.boolean = true; return v; }
        if (word("false")) { v.type = Json::Type::boolean; return v; }
        if (word("null")) return v;
        if (c == '-' || (c >= '0' && c <= '9')) { v.type = Json::Type::number; v.number = number(v.whole); return v; }
        fail("unexpected character");
    }

    double number(bool& whole) {
        std::size_t start = i_;
        whole = true;
        if (peek() == '-') ++i_;
        auto digits = [&] {
            std::size_t from = i_;
            while (peek() >= '0' && peek() <= '9') ++i_;
            if (i_ == from) fail("expected a digit");
        };
        digits();
        if (peek() == '.') { ++i_; digits(); whole = false; }
        if (peek() == 'e' || peek() == 'E') {
            ++i_;
            if (peek() == '+' || peek() == '-') ++i_;
            digits();
            whole = false;
        }
        std::string text = s_.substr(start, i_ - start);
        double d = 0.0;
#if defined(__cpp_lib_to_chars)
        auto r = std::from_chars(text.data(), text.data() + text.size(), d);
        if (r.ec != std::errc() || r.ptr != text.data() + text.size()) fail("bad number");
#else
        char* end = nullptr;
        d = std::strtod(text.c_str(), &end);
        if (end != text.c_str() + text.size()) fail("bad number");
#endif
        return d;
    }

    unsigned hex4() {
        if (i_ + 4 > s_.size()) fail("short \\u escape");
        unsigned u = 0;
        for (int k = 0; k < 4; ++k) {
            char h = s_[i_++];
            u <<= 4;
            if (h >= '0' && h <= '9') u |= static_cast<unsigned>(h - '0');
            else if (h >= 'a' && h <= 'f') u |= static_cast<unsigned>(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') u |= static_cast<unsigned>(h - 'A' + 10);
            else fail("bad \\u escape");
        }
        return u;
    }

    static void utf8(std::string& out, unsigned cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    std::string string() {
        expect('"');
        std::string out;
        for (;;) {
            if (i_ >= s_.size()) fail("unterminated string");
            char c = s_[i_++];
            if (c == '"') return out;
            if (static_cast<unsigned char>(c) < 0x20) fail("control character in string");
            if (c != '\\') { out += c; continue; }
            if (i_ >= s_.size()) fail("unterminated string");
            char e = s_[i_++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned cp = hex4();
                    // A surrogate pair is one character written as two escapes.
                    if (cp >= 0xD800 && cp < 0xDC00 && s_.compare(i_, 2, "\\u") == 0) {
                        std::size_t back = i_;
                        i_ += 2;
                        unsigned lo = hex4();
                        if (lo >= 0xDC00 && lo < 0xE000) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        else i_ = back;
                    }
                    utf8(out, cp);
                    break;
                }
                default: fail("bad escape");
            }
        }
    }
};

inline const Json& at(const Json& obj, const std::string& key) {
    if (obj.type != Json::Type::object) throw std::runtime_error("expected an object holding \"" + key + "\"");
    const Json* v = obj.find(key);
    if (!v) throw std::runtime_error("missing \"" + key + "\"");
    return *v;
}

inline std::string str(const Json& obj, const std::string& key) {
    const Json& v = at(obj, key);
    if (v.type != Json::Type::string) throw std::runtime_error("\"" + key + "\" is not a string");
    return v.string;
}

inline std::optional<std::string> opt_str(const Json& obj, const std::string& key) {
    const Json* v = obj.find(key);
    if (!v || v->is_null()) return std::nullopt;
    if (v->type != Json::Type::string) throw std::runtime_error("\"" + key + "\" is not a string");
    return v->string;
}

inline bool boolean(const Json& obj, const std::string& key) {
    const Json& v = at(obj, key);
    if (v.type != Json::Type::boolean) throw std::runtime_error("\"" + key + "\" is not true or false");
    return v.boolean;
}

inline bool opt_bool(const Json& obj, const std::string& key, bool otherwise) {
    const Json* v = obj.find(key);
    if (!v || v->is_null()) return otherwise;
    if (v->type != Json::Type::boolean) throw std::runtime_error("\"" + key + "\" is not true or false");
    return v->boolean;
}

inline double num(const Json& obj, const std::string& key) {
    const Json& v = at(obj, key);
    if (v.type != Json::Type::number) throw std::runtime_error("\"" + key + "\" is not a number");
    return v.number;
}

inline double opt_num(const Json& obj, const std::string& key, double otherwise) {
    const Json* v = obj.find(key);
    if (!v || v->is_null()) return otherwise;
    if (v->type != Json::Type::number) throw std::runtime_error("\"" + key + "\" is not a number");
    return v->number;
}

// The array at key; an absent key gives an empty list only where the field is optional.
inline const std::vector<Json>& arr(const Json& obj, const std::string& key, bool optional = false) {
    static const std::vector<Json> none;
    const Json* v = obj.find(key);
    if ((!v || v->is_null()) && optional) return none;
    if (!v) throw std::runtime_error("missing \"" + key + "\"");
    if (v->type != Json::Type::array) throw std::runtime_error("\"" + key + "\" is not a list");
    return v->items;
}

inline std::vector<std::string> strings(const Json& obj, const std::string& key, bool optional = false) {
    std::vector<std::string> out;
    for (const auto& v : arr(obj, key, optional)) {
        if (v.type != Json::Type::string) throw std::runtime_error("an entry of \"" + key + "\" is not a string");
        out.push_back(v.string);
    }
    return out;
}

// One copy of a pair: a string, or null for the missing copy on a sex-linked locus.
inline std::optional<std::string> copy_of(const Json& v) {
    if (v.is_null()) return std::nullopt;
    if (v.type != Json::Type::string) throw std::runtime_error("an allele in a pair is not a string or null");
    return v.string;
}

inline std::pair<std::optional<std::string>, std::optional<std::string>> pair_of(const Json& v) {
    if (v.type != Json::Type::array || v.items.size() != 2) throw std::runtime_error("an allele pair is not a list of two");
    return {copy_of(v.items[0]), copy_of(v.items[1])};
}

inline std::string read_file(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open the file");
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

}  // namespace detail

using Json = detail::Json;
using Copy = std::optional<std::string>;       // one copy at a locus; none is the missing copy on a sex-linked locus
using Pair = std::pair<Copy, Copy>;
using Genotype = std::map<std::string, Pair>;  // locus id -> pair, read as (copy from the dam, copy from the sire)
using Rng = std::function<double()>;           // returns a number in [0, 1)

inline const std::string MARE = "mare";
inline const std::string STALLION = "stallion";
inline const std::string GENERAL_POPULATION = "general population";
inline const std::string ABSENT = "absent";
inline const std::string PRESENT_NOT_SHOWING = "present_not_showing";
inline const std::string SHOWING = "showing";

// Parses one JSON text; throws std::runtime_error on bad JSON.
inline Json parse_json(const std::string& text) { return detail::JsonParser(text).parse(); }

// Reads and parses one JSON file; the error names the file.
inline Json read_json(const std::filesystem::path& file) {
    try {
        return parse_json(detail::read_file(file));
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
}

// True if two allele pairs are the same pair. Order within a pair carries no meaning.
inline bool same_pair(const Pair& x, const Pair& y) {
    static const std::string none;
    const std::string& a = x.first ? *x.first : none;
    const std::string& b = x.second ? *x.second : none;
    const std::string& c = y.first ? *y.first : none;
    const std::string& d = y.second ? *y.second : none;
    return (a == c && b == d) || (a == d && b == c);
}

struct Allele {
    std::string id;
    std::string name;
    bool wild_type = false;
    std::optional<std::string> quality;      // "verified", "unverified", "abstracted", "invalid"; none on a placeholder
    std::optional<std::string> placeholder;  // set only on the old stand-in "Y" of an x-linked locus
    std::vector<std::string> aliases;
    std::vector<std::string> composed_of;    // this id is one copy carrying these variants
    bool deprecated = false;                 // kept as an id, never written into new data
};

// One thing a phenotype does to pigment (format 3).
struct Act {
    std::string pigment;               // "eumelanin", "pheomelanin" or "both"
    std::string action;                // "removes", "restricts", "dilutes", "marks", ...
    std::optional<std::string> where;  // "whole" where not given
};

// What a phenotype hides (format 3).
struct Mask {
    bool coat_colour = false;       // true: every locus that changes the coat
    std::vector<std::string> what;  // otherwise: these loci
    std::string onset;              // "birth" or "progressive"
    bool complete = true;           // false: what it covers still shows through
};

struct Phenotype {
    std::string id;
    std::string name;
    std::string description;
    bool changes_coat = false;
    bool documented = true;
    std::vector<Act> acts_on;
    std::optional<Mask> masks;
};

struct Condition {
    std::string id;
    std::string name;
    std::string description;
    std::string severity;  // "informational", "impairing", "lethal_in_early_life", "lethal_at_birth", "lethal_at_conception"
};

struct GenotypeShare {
    Pair alleles;
    double percent = 0.0;
};

struct AlleleShare {
    std::string allele;
    double frequency = 0.0;  // 0 to 1
};

// A frequency table (in a gene file) or a gene pool (in a breed file). In a gene file's
// table genotypes and alleles are both filled: the one the file does not store is worked
// out from the other. stored says which the file holds.
struct GenotypeTable {
    std::string locus;
    std::optional<std::string> population;  // who a gene file's table describes; none on a breed pool
    std::string evidence;                   // "published" or "estimated"
    std::vector<GenotypeShare> genotypes;
    std::vector<AlleleShare> alleles;
    std::string stored = "genotypes";       // "genotypes", "alleles" or "both"
    std::optional<std::string> derived;
};

struct Citation {
    std::string source;
    std::string label;
    std::string url;
    bool verified = false;
    std::optional<std::string> id;
};

// One row of a gene file's "genotypes" or "nonviable_genotypes".
struct GenotypeRow {
    Pair alleles;
    std::optional<std::string> phenotype;
    std::vector<std::string> conditions;
    std::optional<double> survival;  // the chance of living, where stated (a range is given as its middle)
};

struct InteractionRow {
    Pair alleles;
    std::vector<std::pair<std::string, Pair>> with;  // other locus -> pair, in file order
    std::string phenotype;
};

struct Interactions {
    std::vector<std::string> depends_on;
    std::vector<InteractionRow> table;
};

struct Linkage {
    std::string with;       // the other locus
    double percent = 50.0;  // how often the two are split when a copy is passed on
    std::string evidence;
};

// The value of one seed value, on one copy or for the whole horse. A scalar is a number;
// an integer or a pattern is a whole number; a category or a side is a word.
struct Value {
    enum class Type { none, number, word };
    Type type = Type::none;
    double number = 0.0;
    bool whole = false;  // the number is a whole count, written without decimals
    std::string word;

    bool has() const { return type != Type::none; }
    static Value real(double x) { Value v; v.type = Type::number; v.number = x; return v; }
    static Value integer(double x) { Value v = real(x); v.whole = true; return v; }
    static Value text(std::string w) { Value v; v.type = Type::word; v.word = std::move(w); return v; }
};

// A seed value of a locus: a number of the model, carried by one copy of an allele.
struct SeedValue {
    std::string id;
    std::string name;
    std::string kind;                 // "scalar", "integer", "category", "side" or "pattern"
    std::vector<std::string> values;  // the words of a category
    std::vector<std::string> on;      // the alleles whose copies carry it
    Value low, high;                  // the range of a scalar or an integer
    std::string start_shape;          // "uniform" or "normal"
    double start_mean = 0.0;
    double start_sd = 0.0;
    double drift_sd = 0.0;            // scalar, integer: how far a passed copy's value moves, as a share of the range
    double redraw_chance = 0.0;       // category, side, pattern: the chance a passed copy starts anew
    std::string combine;              // "sum", "mean", "max", "min" or "first"
    Json raw;

    bool carried_by(const Copy& allele) const {
        return allele && std::find(on.begin(), on.end(), *allele) != on.end();
    }
};

using CopyValues = std::map<std::string, Value>;  // seed value id -> value, for one copy or one horse
// locus id -> seed value id -> [value on the dam's copy, value on the sire's copy]
using Seeds = std::map<std::string, std::map<std::string, std::array<Value, 2>>>;

// What one allele pair at one locus does to a horse.
struct Outcome {
    Pair alleles;                        // as the gene file writes the pair
    std::optional<Phenotype> phenotype;  // none only for a nonviable pair with no phenotype given
    std::vector<Condition> conditions;
    bool viable = true;                  // false: no living horse has this pair
    // Filled by Database::outcomes, which sees the whole horse:
    std::string state = ABSENT;          // ABSENT, PRESENT_NOT_SHOWING or SHOWING
    std::vector<std::string> hidden_by;  // "<locus>.<phenotype>" of what hides it
    std::optional<Phenotype> carried;    // the outcome that is there; differs from phenotype only when another locus hides it
};

struct Offspring {
    Pair alleles;
    double probability = 0.0;        // 0 to 1
    std::optional<Outcome> outcome;  // none only if the pair is not in the gene file
};

struct Match {
    std::string kind;    // "locus" or "allele"
    std::string locus;
    std::string allele;  // empty for a locus
};

struct PigmentState {
    std::string eumelanin;    // "absent", "points" or "whole"
    std::string pheomelanin;  // "whole", "body" or "absent" (not seen)
};

struct Gene {
    std::string id;
    std::string name;
    std::optional<std::string> symbol;
    std::optional<std::string> chromosome;
    std::string evidence;     // "published" or "abstracted" (an abstracted locus is not a real gene)
    std::string summary;
    std::string inheritance;  // "autosomal", "x_linked", "y_linked", "sex_determining"
    bool affects_coat = false;  // changes the hair coat
    bool affects_eye = false;   // changes how the eye looks; false where not given
    std::vector<Allele> alleles;
    std::vector<Phenotype> phenotypes;
    std::vector<Condition> conditions;
    std::vector<GenotypeTable> frequencies;
    std::vector<Citation> citations;
    std::vector<GenotypeRow> genotypes;
    std::vector<GenotypeRow> nonviable_genotypes;
    std::optional<Interactions> interactions;
    int format = 2;
    std::vector<std::string> aliases;
    std::optional<Json> position;
    std::vector<Linkage> linkage;
    std::optional<std::string> dosage;
    std::vector<Json> effects;
    std::vector<SeedValue> seed_values;  // sorted by id
    std::optional<Json> retired;
    std::vector<std::string> replaces;
    Json raw;  // the whole file, for fields this reader does not model

    const Allele* allele(const std::string& allele_id) const {
        for (const auto& a : alleles) if (a.id == allele_id) return &a;
        return nullptr;
    }

    const Phenotype* phenotype(const std::string& phenotype_id) const {
        for (const auto& p : phenotypes) if (p.id == phenotype_id) return &p;
        return nullptr;
    }

    const Condition* condition(const std::string& condition_id) const {
        for (const auto& c : conditions) if (c.id == condition_id) return &c;
        return nullptr;
    }

    const Allele* wild_type() const {
        for (const auto& a : alleles) if (a.wild_type) return &a;
        return nullptr;
    }

    const Allele* placeholder() const {
        for (const auto& a : alleles) if (a.placeholder && !a.placeholder->empty()) return &a;
        return nullptr;
    }

    bool sex_linked() const { return inheritance == "x_linked" || inheritance == "y_linked"; }

    // The pair as format 3 writes it: the old placeholder id is read as the missing copy.
    Pair pair(const Copy& a, const Copy& b) const {
        const Allele* p = placeholder();
        if (format >= 3 && p) return {a && *a == p->id ? Copy() : a, b && *b == p->id ? Copy() : b};
        return {a, b};
    }

    // The outcome of the pair a/b, or none if it is not a pair of this locus.
    std::optional<Outcome> outcome(const Copy& a, const Copy& b) const { return find_outcome(pair(a, b), nullptr); }

    // The same, where context gives the pairs at other loci. Where this locus depends on
    // others and context gives all of them, the interaction table decides the phenotype;
    // otherwise the result is the outcome with the other loci at wild type.
    std::optional<Outcome> outcome(const Copy& a, const Copy& b, const Genotype& context) const {
        return find_outcome(pair(a, b), &context);
    }

    // Every pair a foal of this dam and sire can get at this locus, with its chance.
    // Each parent passes one of its two alleles, each with chance 1/2. On an x-linked
    // locus the sire's missing copy stands for passing his Y chromosome: those foals
    // are colts. Nonviable pairs are included, marked by outcome->viable.
    std::vector<Offspring> cross(const Pair& dam, const Pair& sire) const {
        std::vector<Offspring> result;
        const Pair d = pair(dam.first, dam.second), s = pair(sire.first, sire.second);
        for (const Copy* x : {&d.first, &d.second}) {
            for (const Copy* y : {&s.first, &s.second}) {
                Pair p{*x, *y};
                bool listed = false;
                for (auto& o : result) {
                    if (same_pair(o.alleles, p)) { o.probability += 0.25; listed = true; break; }
                }
                if (listed) continue;
                Offspring o;
                o.outcome = outcome(*x, *y);
                o.alleles = o.outcome ? o.outcome->alleles : p;
                o.probability = 0.25;
                result.push_back(std::move(o));
            }
        }
        return result;
    }

    // One of the locus's frequency tables, or nullptr.
    const GenotypeTable* frequency_table(const std::string& population = GENERAL_POPULATION) const {
        for (const auto& t : frequencies) if (t.population && *t.population == population) return &t;
        return nullptr;
    }

    // The pairs of a population with their percents: stored, or worked out from the
    // allele frequencies by random mating. nullptr if there is no such table.
    const std::vector<GenotypeShare>* genotype_table(const std::string& population = GENERAL_POPULATION) const {
        const GenotypeTable* t = frequency_table(population);
        return t ? &t->genotypes : nullptr;
    }

    // The allele frequencies of a population: stored, or counted from the pairs.
    const std::vector<AlleleShare>* allele_frequencies(const std::string& population = GENERAL_POPULATION) const {
        const GenotypeTable* t = frequency_table(population);
        return t ? &t->alleles : nullptr;
    }

    const SeedValue* seed_value(const std::string& seed_id) const {
        for (const auto& s : seed_values) if (s.id == seed_id) return &s;
        return nullptr;
    }

    // How often this locus and another are split when a copy is passed on, in per cent. 50 is unlinked.
    double separation(const std::string& other) const {
        for (const auto& l : linkage) if (l.with == other) return l.percent;
        return 50.0;
    }

private:
    std::optional<Outcome> find_outcome(const Pair& p, const Genotype* context) const {
        for (const auto& row : genotypes)
            if (same_pair(row.alleles, p)) return make_outcome(row, true, context);
        for (const auto& row : nonviable_genotypes)
            if (same_pair(row.alleles, p)) return make_outcome(row, false, context);
        return std::nullopt;
    }

    Outcome make_outcome(const GenotypeRow& row, bool viable, const Genotype* context) const {
        std::optional<std::string> phenotype_id = row.phenotype;
        if (viable && interactions && context && !context->empty() && depends_met(*context)) {
            for (const auto& entry : interactions->table) {
                if (!same_pair(entry.alleles, row.alleles)) continue;
                bool all = true;
                for (const auto& w : entry.with) {
                    auto it = context->find(w.first);
                    if (it == context->end() || !same_pair(w.second, it->second)) { all = false; break; }
                }
                if (all) { phenotype_id = entry.phenotype; break; }
            }
        }
        Outcome o;
        o.alleles = row.alleles;
        if (phenotype_id && !phenotype_id->empty())
            if (const Phenotype* ph = phenotype(*phenotype_id)) o.phenotype = *ph;
        for (const auto& c : row.conditions)
            if (const Condition* cond = condition(c)) o.conditions.push_back(*cond);
        o.viable = viable;
        return o;
    }

    bool depends_met(const Genotype& context) const {
        for (const auto& locus : interactions->depends_on)
            if (context.find(locus) == context.end()) return false;
        return true;
    }
};

struct Strain {
    std::string name;
    double share = 0.0;
    std::vector<GenotypeTable> pools;
};

// A parent of a famous horse: its name, and the id of its record in horses/ where it has one.
struct Parent {
    std::string name;
    std::optional<std::string> horse;
};

// The work a fictional horse comes from.
struct Work {
    std::string title;
    std::optional<std::string> creator;
    std::optional<int> year;
    std::string medium;  // "book", "film", "tv", "game" or "other"
};

// One record of horses/: a named horse's genotype, how each copy is known, and who it is.
struct FamousHorse {
    std::string id;
    std::string name;
    std::string layer;       // "tested", "appearance" or "fictional"
    bool reviewed = false;   // whether the owner has checked this record
    std::string confidence;  // "high", "medium" or "low": a judgement, not a measurement
    std::string sex;         // "mare" or "stallion"; a gelding is a stallion, with gelding true
    bool gelding = false;
    std::map<std::string, std::pair<std::optional<std::string>, std::optional<std::string>>> genotype;  // sorted by locus id
    std::map<std::string, std::pair<std::string, std::string>> basis;  // locus id -> how each copy is known
    std::vector<Citation> citations;
    Json raw;
    int format = 1;
    std::vector<std::string> aliases;
    std::optional<std::string> breed;
    std::optional<Work> work;
    std::optional<Parent> sire, dam;
    std::vector<std::string> tested_by;
};

struct Breed {
    std::string id;
    std::string name;
    std::string country;
    std::optional<std::string> description;
    Json scores;  // estimated 1-10 scores, not measurements; evidence is always "abstracted"
    std::vector<GenotypeTable> pools;
    std::vector<Strain> strains;
    std::vector<Citation> citations;
    Json raw;
    int format = 1;
    bool reviewed = false;                  // whether the owner has checked this breed file (false in format 1)
    std::vector<std::string> country_code;  // ISO 3166-1 alpha-2; several for a shared origin; empty where not given

    const Strain* strain(const std::string& name_) const {
        for (const auto& s : strains) if (s.name == name_) return &s;
        return nullptr;
    }

    // The breed's gene pool at a locus: the strain's if it has one there, else the breed's.
    const GenotypeTable* pool(const std::string& locus, const std::string& strain_name = "") const {
        const Strain* s = strain_name.empty() ? nullptr : strain(strain_name);
        if (s)
            for (const auto& p : s->pools) if (p.locus == locus) return &p;
        for (const auto& p : pools) if (p.locus == locus) return &p;
        return nullptr;
    }
};

struct Horse {
    std::string sex;     // MARE or STALLION
    std::string breed;   // empty: none
    std::string strain;  // empty: none
    Genotype genotype;   // locus id -> (copy from the dam, copy from the sire), every locus in use
    Seeds seeds;         // locus id -> seed value id -> [value on the dam's copy, value on the sire's copy]
};

struct Foal {
    Horse horse;
    std::vector<std::string> nonviable;  // loci at which the foal's pair cannot live
    std::string lost_at;                 // with survival asked for: the locus whose pair the foal did not survive; else empty
};

// Draw one pair from a table. rng returns a number in [0, 1).
inline std::optional<Pair> sample(const GenotypeTable& table, const Rng& rng) {
    double total = 0.0;
    for (const auto& g : table.genotypes) total += g.percent;  // added left to right, as every port does
    if (total <= 0) return std::nullopt;
    double target = rng() * total;
    double running = 0.0;
    for (const auto& g : table.genotypes) {
        running += g.percent;
        if (target < running) return g.alleles;
    }
    return table.genotypes.back().alleles;
}

// A default rng: std::mt19937, giving 53-bit doubles in [0, 1).
inline Rng default_rng(std::uint32_t seed) {
    auto gen = std::make_shared<std::mt19937>(seed);
    return [gen]() {
        std::uint32_t a = (*gen)() >> 5, b = (*gen)() >> 6;
        return (a * 67108864.0 + b) / 9007199254740992.0;
    };
}

inline Rng default_rng() { return default_rng(std::random_device{}()); }

namespace detail {

// A number with mean 0 and spread 1, from four draws: the same in every port.
inline double normal(const Rng& rng) {
    double total = rng();
    total += rng();
    total += rng();
    total += rng();
    return (total - 2.0) * 1.7320508075688772;
}

// x cut off at the seed value's range. A value cut off is the bound itself.
inline Value clip(double x, const SeedValue& seed) {
    Value v = Value::real(x);
    if (seed.low.number > v.number) v = seed.low;
    if (seed.high.number < v.number) v = seed.high;
    return v;
}

inline Value rounded(const Value& v) { return Value::integer(std::floor(v.number + 0.5)); }

}  // namespace detail

// A new copy's value for one seed value, by its "start".
inline Value start_seed_value(const SeedValue& seed, const Rng& rng) {
    if (seed.kind == "category") {
        if (seed.values.empty()) throw std::runtime_error("seed value " + seed.id + ": a category with no values");
        std::size_t n = seed.values.size();
        std::size_t k = static_cast<std::size_t>(rng() * static_cast<double>(n));
        return Value::text(seed.values[std::min(k, n - 1)]);
    }
    if (seed.kind == "side") return Value::text(rng() < 0.5 ? "left" : "right");
    if (seed.kind == "pattern") return Value::integer(std::floor(rng() * 2147483648.0));
    const double lo = seed.low.number, hi = seed.high.number;
    // Each product is kept in its own statement so that no compiler fuses it with the sum.
    if (seed.start_shape == "normal") {
        const double step = seed.start_sd * detail::normal(rng);
        const double x = seed.start_mean + step;
        Value v = detail::clip(x, seed);
        return seed.kind == "integer" ? detail::rounded(v) : v;
    }
    const double span = hi - lo;
    if (seed.kind == "integer") {
        const double pick = std::trunc(rng() * (span + 1));
        return Value::integer(std::trunc(lo) + std::min(pick, std::trunc(span)));
    }
    const double step = rng() * span;
    return Value::real(lo + step);
}

// The value a foal's copy gets from a parent's copy that had this value. No value: a new start.
inline Value inherit_seed_value(const SeedValue& seed, const Value& value, const Rng& rng) {
    if (!value.has()) return start_seed_value(seed, rng);
    if (seed.kind == "scalar" || seed.kind == "integer") {
        if (seed.drift_sd == 0) return value;
        const double width = seed.drift_sd * (seed.high.number - seed.low.number);
        const double step = width * detail::normal(rng);
        const double x = value.number + step;
        Value v = detail::clip(x, seed);
        return seed.kind == "integer" ? detail::rounded(v) : v;
    }
    if (rng() < seed.redraw_chance) return start_seed_value(seed, rng);
    return value;
}

// The seed values of one copy passed to a foal, from the parent copy's values.
inline CopyValues inherit_seed_values(const Gene& gene, const Copy& allele, const CopyValues& parent_values, const Rng& rng) {
    CopyValues out;
    for (const auto& s : gene.seed_values) {
        if (!s.carried_by(allele)) continue;
        auto it = parent_values.find(s.id);
        out[s.id] = inherit_seed_value(s, it == parent_values.end() ? Value() : it->second, rng);
    }
    return out;
}

// One value per seed value for the horse, from its two copies' values, by each one's "combine".
inline CopyValues combine_seed_values(const Gene& gene, const CopyValues& dam_copy, const CopyValues& sire_copy) {
    CopyValues out;
    for (const auto& s : gene.seed_values) {
        auto ia = dam_copy.find(s.id), ib = sire_copy.find(s.id);
        Value a = ia == dam_copy.end() ? Value() : ia->second;
        Value b = ib == sire_copy.end() ? Value() : ib->second;
        if (!a.has() && !b.has()) continue;
        if (!a.has() || !b.has()) { out[s.id] = a.has() ? a : b; continue; }
        const bool words = a.type == Value::Type::word || b.type == Value::Type::word;
        auto less = [&](const Value& x, const Value& y) { return words ? x.word < y.word : x.number < y.number; };
        if (s.combine == "sum" && !words) {
            Value v = Value::real(a.number + b.number);
            v.whole = a.whole && b.whole;
            out[s.id] = v;
        } else if (s.combine == "mean" && !words) {
            out[s.id] = Value::real((a.number + b.number) / 2.0);
        } else if (s.combine == "max") {
            out[s.id] = less(a, b) ? b : a;
        } else if (s.combine == "min") {
            out[s.id] = less(b, a) ? b : a;
        } else {
            out[s.id] = a;
        }
    }
    return out;
}

namespace detail {

inline GenotypeTable table(const Json& d, const std::string& locus, std::optional<std::string> population,
                           const std::vector<std::string>& allele_order, const std::string& inheritance) {
    GenotypeTable t;
    t.locus = locus;
    t.population = std::move(population);
    t.evidence = str(d, "evidence");
    t.derived = opt_str(d, "derived");
    for (const auto& g : arr(d, "genotypes", true)) t.genotypes.push_back({pair_of(at(g, "alleles")), num(g, "percent")});
    for (const auto& a : arr(d, "alleles", true)) t.alleles.push_back({str(a, "allele"), num(a, "frequency")});
    t.stored = !t.genotypes.empty() && !t.alleles.empty() ? "both" : (!t.alleles.empty() ? "alleles" : "genotypes");
    if (t.genotypes.empty()) {
        // Random mating: a pair of one allele is its frequency squared, a pair of two is twice the product.
        for (std::size_t i = 0; i < t.alleles.size(); ++i) {
            for (std::size_t j = i; j < t.alleles.size(); ++j) {
                const AlleleShare& a = t.alleles[i];
                const AlleleShare& b = t.alleles[j];
                double percent = a.frequency * a.frequency;
                if (i != j) {
                    percent = 2.0 * a.frequency;
                    percent = percent * b.frequency;
                }
                percent = percent * 100.0;
                if (inheritance != "y_linked") t.genotypes.push_back({Pair{a.allele, b.allele}, percent});
            }
        }
        if (inheritance == "x_linked" || inheritance == "y_linked")
            for (const auto& a : t.alleles) t.genotypes.push_back({Pair{a.allele, std::nullopt}, a.frequency * 100.0});
    } else if (t.alleles.empty()) {
        // Counted: each copy of an allele in a pair counts the pair's percent once.
        double total = 0.0;
        for (const auto& g : t.genotypes) {
            if (g.alleles.first) total += g.percent;
            if (g.alleles.second) total += g.percent;
        }
        for (const auto& allele : allele_order) {
            double count = 0.0;
            bool seen = false;
            for (const auto& g : t.genotypes) {
                if (g.alleles.first && *g.alleles.first == allele) { count += g.percent; seen = true; }
                if (g.alleles.second && *g.alleles.second == allele) { count += g.percent; seen = true; }
            }
            if (seen && total > 0) t.alleles.push_back({allele, count / total});
        }
    }
    return t;
}

inline std::vector<Citation> citations(const Json& d) {
    std::vector<Citation> out;
    for (const auto& c : arr(d, "citations", true))
        out.push_back({str(c, "source"), str(c, "label"), str(c, "url"), boolean(c, "verified"), opt_str(c, "id")});
    return out;
}

inline std::vector<GenotypeRow> rows(const Json& d, const std::string& key, bool optional) {
    std::vector<GenotypeRow> out;
    for (const auto& r : arr(d, key, optional)) {
        GenotypeRow row;
        row.alleles = pair_of(at(r, "alleles"));
        row.phenotype = opt_str(r, "phenotype");
        row.conditions = strings(r, "conditions", true);
        if (const Json* s = r.find("survival")) {
            if (s->type == Json::Type::number)
                row.survival = s->number;
            else if (s->type == Json::Type::array && s->items.size() == 2 && s->items[0].type == Json::Type::number &&
                     s->items[1].type == Json::Type::number)
                row.survival = (s->items[0].number + s->items[1].number) / 2.0;
            else if (!s->is_null())
                throw std::runtime_error("\"survival\" is not a number or a range");
        }
        out.push_back(std::move(row));
    }
    return out;
}

inline Value bound(const Json& v) {
    if (v.type != Json::Type::number) throw std::runtime_error("a bound of \"range\" is not a number");
    // A bound is a plain number however the file writes it: only an integer or a pattern
    // seed value gives whole numbers, and those are rounded where they are made.
    return Value::real(v.number);
}

inline SeedValue seed_value(const Json& s) {
    SeedValue v;
    v.id = str(s, "id");
    v.name = opt_str(s, "name").value_or("");
    v.kind = str(s, "kind");
    v.values = strings(s, "values", true);
    v.on = strings(s, "on", true);
    if (v.kind == "scalar" || v.kind == "integer") {
        const auto& range = arr(s, "range");
        if (range.size() != 2) throw std::runtime_error("\"range\" is not two numbers");
        v.low = bound(range[0]);
        v.high = bound(range[1]);
    }
    if (const Json* start = s.find("start"); start && start->type == Json::Type::object) {
        v.start_shape = opt_str(*start, "shape").value_or("");
        v.start_mean = opt_num(*start, "mean", 0.0);
        v.start_sd = opt_num(*start, "sd", 0.0);
    }
    if (const Json* inherit = s.find("inherit"); inherit && inherit->type == Json::Type::object) {
        v.drift_sd = opt_num(*inherit, "drift_sd", 0.0);
        v.redraw_chance = opt_num(*inherit, "redraw_chance", 0.0);
    }
    v.combine = opt_str(s, "combine").value_or("");
    v.raw = s;
    return v;
}

inline Phenotype phenotype(const Json& p) {
    Phenotype out;
    out.id = str(p, "id");
    out.name = str(p, "name");
    out.description = str(p, "description");
    out.changes_coat = boolean(p, "changes_coat");
    out.documented = opt_bool(p, "documented", true);
    for (const auto& a : arr(p, "acts_on", true)) out.acts_on.push_back({str(a, "pigment"), str(a, "action"), opt_str(a, "where")});
    if (const Json* m = p.find("masks"); m && m->type == Json::Type::object && !m->keys.empty()) {
        Mask mask;
        const Json& what = at(*m, "what");
        if (what.type == Json::Type::string) {
            if (what.string != "coat_colour")
                throw std::runtime_error("\"what\" of a mask is not \"coat_colour\" or a list of loci");
            mask.coat_colour = true;
        } else {
            mask.what = strings(*m, "what");
        }
        mask.onset = str(*m, "onset");
        mask.complete = opt_bool(*m, "complete", true);
        out.masks = std::move(mask);
    }
    return out;
}

inline Gene gene(Json d) {
    Gene g;
    g.id = opt_str(d, "id").value_or("?");
    const Json* format = d.find("format");
    if (!format || format->type != Json::Type::number || (format->number != 2 && format->number != 3))
        throw std::runtime_error("genes/" + g.id + ".json: its format is not one this reader knows (2 and 3)");
    g.format = static_cast<int>(format->number);
    g.id = str(d, "id");
    g.name = str(d, "name");
    g.symbol = opt_str(d, "symbol");
    g.chromosome = opt_str(d, "chromosome");
    g.evidence = str(d, "evidence");
    g.summary = str(d, "summary");
    g.inheritance = str(d, "inheritance");
    g.affects_coat = boolean(d, "affects_coat");
    g.affects_eye = opt_bool(d, "affects_eye", false);
    std::vector<std::string> order;
    for (const auto& a : arr(d, "alleles")) {
        Allele al;
        al.id = str(a, "id");
        al.name = str(a, "name");
        al.wild_type = boolean(a, "wild_type");
        al.quality = opt_str(a, "quality");
        al.placeholder = opt_str(a, "placeholder");
        al.aliases = strings(a, "aliases", true);
        al.composed_of = strings(a, "composed_of", true);
        al.deprecated = opt_bool(a, "deprecated", false);
        order.push_back(al.id);
        g.alleles.push_back(std::move(al));
    }
    for (const auto& p : arr(d, "phenotypes")) g.phenotypes.push_back(phenotype(p));
    for (const auto& c : arr(d, "conditions", true))
        g.conditions.push_back({str(c, "id"), str(c, "name"), str(c, "description"), str(c, "severity")});
    for (const auto& t : arr(d, "frequencies"))
        g.frequencies.push_back(table(t, g.id, str(t, "population"), order, g.inheritance));
    g.citations = citations(d);
    g.genotypes = rows(d, "genotypes", false);
    g.nonviable_genotypes = rows(d, "nonviable_genotypes", true);
    if (const Json* in = d.find("interactions"); in && in->type == Json::Type::object && !in->keys.empty()) {
        Interactions x;
        x.depends_on = strings(*in, "depends_on");
        for (const auto& e : arr(*in, "table")) {
            InteractionRow row;
            row.alleles = pair_of(at(e, "alleles"));
            const Json& with = at(e, "with");
            if (with.type != Json::Type::object) throw std::runtime_error("\"with\" is not an object");
            for (std::size_t i = 0; i < with.keys.size(); ++i) row.with.emplace_back(with.keys[i], pair_of(with.values[i]));
            row.phenotype = str(e, "phenotype");
            x.table.push_back(std::move(row));
        }
        g.interactions = std::move(x);
    }
    g.aliases = strings(d, "aliases", true);
    if (const Json* p = d.find("position"); p && !p->is_null()) g.position = *p;
    for (const auto& l : arr(d, "linkage", true)) {
        const Json& separation = at(l, "separation");
        g.linkage.push_back({str(l, "with"), num(separation, "percent"), opt_str(separation, "evidence").value_or("")});
    }
    g.dosage = opt_str(d, "dosage");
    g.effects = arr(d, "effects", true);
    for (const auto& s : arr(d, "seed_values", true)) g.seed_values.push_back(seed_value(s));
    std::stable_sort(g.seed_values.begin(), g.seed_values.end(),
                     [](const SeedValue& a, const SeedValue& b) { return a.id < b.id; });
    if (const Json* r = d.find("retired"); r && !r->is_null()) g.retired = *r;
    g.replaces = strings(d, "replaces", true);
    g.raw = std::move(d);
    return g;
}

inline Breed breed(Json d) {
    Breed b;
    b.id = opt_str(d, "id").value_or("?");
    const Json* format = d.find("format");
    if (!format || format->type != Json::Type::number || (format->number != 1 && format->number != 2))
        throw std::runtime_error("breeds/" + b.id + ".json: its format is not one this reader knows (1 and 2)");
    b.format = static_cast<int>(format->number);
    if (const Json* reviewed = d.find("reviewed")) b.reviewed = reviewed->type == Json::Type::boolean && reviewed->boolean;
    if (const Json* code = d.find("country_code")) {
        if (code->type == Json::Type::string) b.country_code.push_back(code->string);
        else b.country_code = strings(d, "country_code", true);
    }
    b.name = str(d, "name");
    b.country = str(d, "country");
    b.description = opt_str(d, "description");
    b.scores = at(d, "scores");
    const std::vector<std::string> no_order;
    auto pool = [&](const Json& p) { return table(p, str(p, "locus"), std::nullopt, no_order, "autosomal"); };
    for (const auto& p : arr(d, "pools")) b.pools.push_back(pool(p));
    for (const auto& s : arr(d, "strains", true)) {
        Strain st;
        st.name = str(s, "name");
        st.share = num(s, "share");
        for (const auto& p : arr(s, "pools")) st.pools.push_back(pool(p));
        b.strains.push_back(std::move(st));
    }
    b.citations = citations(d);
    b.raw = std::move(d);
    return b;
}

inline FamousHorse famous_horse(Json d) {
    FamousHorse h;
    h.id = opt_str(d, "id").value_or("?");
    const Json* format = d.find("format");
    if (!format || format->type != Json::Type::number || format->number != 1)
        throw std::runtime_error("horses/" + h.id + ".json: its format is not one this reader knows (1)");
    h.name = str(d, "name");
    h.layer = str(d, "layer");
    h.reviewed = opt_bool(d, "reviewed", false);
    h.confidence = str(d, "confidence");
    h.sex = str(d, "sex");
    h.gelding = opt_bool(d, "gelding", false);
    const Json& genotype = at(d, "genotype");
    if (genotype.type != Json::Type::object) throw std::runtime_error("horses/" + h.id + ".json: \"genotype\" is not an object");
    for (std::size_t i = 0; i < genotype.keys.size(); ++i) h.genotype[genotype.keys[i]] = pair_of(genotype.values[i]);
    const Json& basis = at(d, "basis");
    if (basis.type != Json::Type::object) throw std::runtime_error("horses/" + h.id + ".json: \"basis\" is not an object");
    for (std::size_t i = 0; i < basis.keys.size(); ++i) {
        const Json& w = basis.values[i];
        if (w.type != Json::Type::array || w.items.size() != 2 || w.items[0].type != Json::Type::string || w.items[1].type != Json::Type::string)
            throw std::runtime_error("horses/" + h.id + ".json: basis \"" + basis.keys[i] + "\" is not two words");
        h.basis[basis.keys[i]] = {w.items[0].string, w.items[1].string};
    }
    h.citations = citations(d);
    h.aliases = strings(d, "aliases", true);
    h.breed = opt_str(d, "breed");
    if (const Json* w = d.find("work"); w && w->type == Json::Type::object) {
        Work work;
        work.title = str(*w, "title");
        work.creator = opt_str(*w, "creator");
        if (const Json* y = w->find("year"); y && y->type == Json::Type::number) work.year = static_cast<int>(y->number);
        work.medium = str(*w, "medium");
        h.work = std::move(work);
    }
    auto parent = [&](const char* role) -> std::optional<Parent> {
        const Json* p = d.find(role);
        if (!p || p->type != Json::Type::object) return std::nullopt;
        return Parent{str(*p, "name"), opt_str(*p, "horse")};
    };
    h.sire = parent("sire");
    h.dam = parent("dam");
    h.tested_by = strings(d, "tested_by", true);
    h.raw = std::move(d);
    return h;
}

// Calls make(json) for every .json file in a folder, in file-name order. No folder: nothing.
template <typename F>
void read_dir(const std::filesystem::path& dir, F make) {
    std::vector<std::string> names;
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::string name = it->path().filename().string();
        if (name.size() >= 5 && name.compare(name.size() - 5, 5, ".json") == 0) names.push_back(name);
    }
    if (ec) throw std::runtime_error(dir.string() + ": " + ec.message());
    std::sort(names.begin(), names.end());
    for (const auto& name : names) {
        std::filesystem::path file = dir / name;
        try {
            const std::string text = read_file(file);
            make(JsonParser(text).parse());
        } catch (const std::exception& e) {
            throw std::runtime_error(file.string() + ": " + e.what());
        }
    }
}

// Where a pigment is, as a set of regions: body, legs, long hair.
inline unsigned regions(const std::string& where) {
    if (where == "whole") return 7u;
    if (where == "body") return 1u;
    if (where == "points") return 6u;
    if (where == "hair_only") return 4u;
    return 0u;
}

inline std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

}  // namespace detail

class Database {
public:
    std::map<std::string, Gene> all_genes;  // id -> Gene, sorted by id, retired loci included
    std::map<std::string, Gene> genes;      // the loci in use
    std::map<std::string, Gene> retired;    // kept so stored data can be read
    std::map<std::string, Breed> breeds;    // id -> Breed, sorted by id
    std::map<std::string, Json> names;      // language -> the names file
    std::map<std::string, FamousHorse> famous_horses;  // id -> FamousHorse, sorted by id: the records of horses/

    // Read every file in <root>/genes, <root>/breeds, <root>/names and <root>/horses. root is the repository folder.
    static Database load(const std::filesystem::path& root) {
        Database db;
        detail::read_dir(root / "genes", [&](detail::Json d) {
            Gene g = detail::gene(std::move(d));
            std::string id = g.id;
            db.all_genes.insert_or_assign(id, std::move(g));
        });
        for (const auto& [id, g] : db.all_genes) (g.retired ? db.retired : db.genes).insert_or_assign(id, g);
        detail::read_dir(root / "breeds", [&](detail::Json d) {
            Breed b = detail::breed(std::move(d));
            std::string id = b.id;
            db.breeds.insert_or_assign(id, std::move(b));
        });
        detail::read_dir(root / "names", [&](detail::Json d) {
            std::string language = detail::str(d, "language");
            db.names.insert_or_assign(language, std::move(d));
        });
        detail::read_dir(root / "horses", [&](detail::Json d) {
            FamousHorse h = detail::famous_horse(std::move(d));
            std::string id = h.id;
            db.famous_horses.insert_or_assign(id, std::move(h));
        });
        return db;
    }

    // A locus by id, retired or not; nullptr if there is none.
    const Gene* gene(const std::string& id) const {
        auto it = all_genes.find(id);
        return it == all_genes.end() ? nullptr : &it->second;
    }

    const Breed* breed(const std::string& id) const {
        auto it = breeds.find(id);
        return it == breeds.end() ? nullptr : &it->second;
    }

    // A record of horses/ by id, or nullptr. horse(h->genotype, h->sex) makes it a horse.
    const FamousHorse* famous_horse(const std::string& id) const {
        auto it = famous_horses.find(id);
        return it == famous_horses.end() ? nullptr : &it->second;
    }

    // The locus that decides the sex, or nullptr on data without one.
    const Gene* sex_locus() const {
        for (const auto& entry : genes)
            if (entry.second.inheritance == "sex_determining") return &entry.second;
        return nullptr;
    }

    // Loci and alleles by id or alias. Locus aliases ignore ASCII case; allele names do not ("E" is not "e").
    std::vector<Match> find(const std::string& name) const {
        std::vector<Match> out;
        const std::string low = detail::lower(name);
        for (const auto& [id, g] : all_genes) {
            bool hit = id == name;
            for (const auto& a : g.aliases) hit = hit || detail::lower(a) == low;
            if (hit) out.push_back({"locus", id, ""});
        }
        for (const auto& [id, g] : all_genes)
            for (const auto& a : g.alleles)
                if (a.id == name || std::find(a.aliases.begin(), a.aliases.end(), name) != a.aliases.end())
                    out.push_back({"allele", id, a.id});
        return out;
    }

    // ---- one horse ----

    // MARE or STALLION, from the sex locus's pair; a mare where there is none.
    std::string sex_of(const Genotype& genotype) const {
        const Gene* sex = sex_locus();
        if (!sex) return MARE;
        auto it = genotype.find(sex->id);
        if (it == genotype.end()) return MARE;
        auto o = sex->outcome(it->second.first, it->second.second);
        return o && o->phenotype && o->phenotype->id == "male" ? STALLION : MARE;
    }

    // A pair at every locus in use, in id order: the given one, else the wild type.
    // sex, if not empty, sets the sex locus. Loci this database does not have are dropped.
    Genotype complete(const Genotype& genotype, const std::string& sex = "") const {
        const Gene* sex_gene = sex_locus();
        Genotype own;
        if (sex_gene) {
            auto given = genotype.find(sex_gene->id);
            if (!sex.empty()) own[sex_gene->id] = sex_pair(*sex_gene, sex == STALLION);
            else if (given != genotype.end()) own[sex_gene->id] = given->second;
            else own[sex_gene->id] = sex_pair(*sex_gene, false);
        }
        const bool male = sex_gene ? sex_of(own) == STALLION : sex == STALLION;
        Genotype result;
        for (const auto& [locus, g] : genes) {
            auto given = genotype.find(locus);
            if (sex_gene && locus == sex_gene->id) result[locus] = own[locus];
            else if (given != genotype.end()) result[locus] = g.pair(given->second.first, given->second.second);
            else result[locus] = wild_pair(g, male);
        }
        return result;
    }

    // Which pigment is where on this horse, before any dilution or white.
    PigmentState pigment_state(const Genotype& genotype) const { return evaluate(genotype, false).pigment; }

    // The outcome at every locus in a genotype, with interactions between loci applied, and
    // for each whether it shows: state, hidden_by and carried. newborn leaves the masks that
    // come with age out. A pair that is not one of its locus gives no outcome.
    std::map<std::string, std::optional<Outcome>> outcomes(const Genotype& genotype, bool newborn = false) const {
        return evaluate(genotype, newborn).outcomes;
    }

    // The whole-horse colour name, by the rules of names/ for that language. None if there
    // is no such file, or no rule gives a name.
    std::optional<std::string> colour_name(const Genotype& genotype, const std::string& language = "en") const {
        auto found = names.find(language);
        if (found == names.end()) return std::nullopt;
        const Json& rules = found->second;
        const Evaluated e = evaluate(genotype, false);

        // The outcome a "<locus>.<phenotype>" reference speaks of, and whether it shows before masks.
        struct Ref {
            const Outcome* outcome = nullptr;
            bool shows = false;
            std::string phenotype;
        };
        auto look = [&](const std::string& ref) {
            Ref r;
            const std::size_t dot = ref.find('.');
            const std::string locus = ref.substr(0, dot);
            if (dot != std::string::npos) r.phenotype = ref.substr(dot + 1);
            auto it = e.outcomes.find(locus);
            if (it != e.outcomes.end() && it->second) {
                r.outcome = &*it->second;
                auto s = e.shows.find(locus);
                r.shows = s != e.shows.end() && s->second;
            }
            return r;
        };
        auto showing = [&](const std::string& ref) {
            const Ref r = look(ref);
            return r.outcome && r.shows && r.outcome->phenotype && r.outcome->phenotype->id == r.phenotype;
        };
        auto present = [&](const std::string& ref) {
            const Ref r = look(ref);
            return r.outcome && ((r.outcome->phenotype && r.outcome->phenotype->id == r.phenotype) ||
                                 (r.outcome->carried && r.outcome->carried->id == r.phenotype));
        };

        std::optional<std::string> term;
        std::vector<std::string> named;
        auto text_of = [](const Json& item, const char* key) -> const std::string* {
            const Json* v = item.find(key);
            return v && v->type == Json::Type::string ? &v->string : nullptr;
        };
        auto holds = [&](const Json& item) -> bool {
            if (item.find("showing")) {
                const std::string* r = text_of(item, "showing");
                return r && showing(*r);
            }
            if (item.find("present")) {
                const std::string* r = text_of(item, "present");
                return r && present(*r);
            }
            if (item.find("unnamed")) {
                const std::string* r = text_of(item, "unnamed");
                return r && showing(*r) && std::find(named.begin(), named.end(), *r) == named.end();
            }
            if (item.find("pigment")) {
                const std::string* p = text_of(item, "pigment");
                const std::string* is = text_of(item, "is");
                if (!p || !is) return false;
                if (*p == "eumelanin") return e.pigment.eumelanin == *is;
                if (*p == "pheomelanin") return e.pigment.pheomelanin == *is;
                return false;
            }
            if (item.find("name")) {
                const std::string* n = text_of(item, "name");
                return n && term && *term == *n;
            }
            return false;
        };
        auto all_hold = [&](const Json& rule) {
            for (const auto& item : detail::arr(rule, "when"))
                if (!holds(item)) return false;
            return true;
        };
        // Every outcome a matched rule speaks of by "showing" or "present" is named by it.
        auto name_refs = [&](const Json& rule) {
            for (const auto& item : detail::arr(rule, "when")) {
                const std::string* s = text_of(item, "showing");
                const std::string* p = text_of(item, "present");
                if (s && !s->empty()) named.push_back(*s);
                else if (p) named.push_back(*p);
            }
        };

        for (const auto& rule : detail::arr(rules, "base")) {
            if (all_hold(rule)) {
                term = detail::str(rule, "to");
                name_refs(rule);
                break;
            }
        }
        if (!term) return std::nullopt;
        for (const auto& rule : detail::arr(rules, "rewrites")) {
            if (all_hold(rule)) {
                term = detail::str(rule, "to");
                name_refs(rule);
            }
        }
        std::vector<std::string> added;
        for (const auto& rule : detail::arr(rules, "additions")) {
            const std::string add = detail::str(rule, "add");
            if (std::find(added.begin(), added.end(), add) == added.end() && all_hold(rule)) added.push_back(add);
        }
        const Json& terms = detail::at(rules, "terms");
        std::string text = detail::str(terms, *term);
        for (const auto& t : added) text += " " + detail::str(terms, t);
        for (const auto& rule : detail::arr(rules, "overrides")) {
            if (!all_hold(rule)) continue;
            std::string out = detail::str(rule, "text");
            const std::string mark = "{name}";
            for (std::size_t pos = out.find(mark); pos != std::string::npos; pos = out.find(mark, pos + text.size()))
                out.replace(pos, mark.size(), text);
            return out;
        }
        return text;
    }

    // ---- drawing horses ----

    // Where a horse's pair at a locus is drawn from: the breed (or strain) pool,
    // else the gene's general-population table, else nullptr.
    const GenotypeTable* genotype_table(const std::string& locus, const std::string& breed_id = "",
                                        const std::string& strain = "") const {
        const Breed* b = breed_id.empty() ? nullptr : breed(breed_id);
        const GenotypeTable* t = b ? b->pool(locus, strain) : nullptr;
        if (!t)
            if (const Gene* g = gene(locus)) t = g->frequency_table();
        return t;
    }

    // A "start" value for every seed value a horse's copies carry: loci in id order, seed
    // values in id order, the dam's copy before the sire's.
    Seeds start_seed_values(const Genotype& genotype, const Rng& rng) const {
        Seeds seeds;
        for (const auto& [locus, pair] : genotype) {
            auto g = genes.find(locus);
            if (g == genes.end()) continue;
            for (const auto& s : g->second.seed_values) {
                std::array<Value, 2> values;
                if (s.carried_by(pair.first)) values[0] = start_seed_value(s, rng);
                if (s.carried_by(pair.second)) values[1] = start_seed_value(s, rng);
                if (values[0].has() || values[1].has()) seeds[locus][s.id] = values;
            }
        }
        return seeds;
    }

    // One value per seed value for the horse: locus id -> seed value id -> value.
    std::map<std::string, CopyValues> seed_values(const Horse& horse) const {
        std::map<std::string, CopyValues> out;
        for (const auto& [locus, by_seed] : horse.seeds) {
            auto g = genes.find(locus);
            if (g == genes.end()) continue;
            CopyValues dam, sire;
            for (const auto& [id, v] : by_seed) {
                if (v[0].has()) dam[id] = v[0];
                if (v[1].has()) sire[id] = v[1];
            }
            out[locus] = combine_seed_values(g->second, dam, sire);
        }
        return out;
    }

    // A horse from a stated genotype: every other locus at wild type, and a start value for
    // each seed value it carries. Pairs are taken as (copy from the dam, copy from the sire).
    // An empty sex leaves the sex to the genotype. With no rng, a fresh default_rng() is used.
    Horse horse(const Genotype& genotype, const std::string& sex = "", Rng rng = nullptr) const {
        if (!rng) rng = default_rng();
        Horse h;
        h.genotype = complete(genotype, sex);
        h.sex = sex_locus() ? sex_of(h.genotype) : (sex.empty() ? MARE : sex);
        h.seeds = start_seed_values(h.genotype, rng);
        return h;
    }

    // A random horse: a pair at every locus in use, and its seed values. With no breed, the
    // general population. With an empty sex, the sex locus is drawn like any other (a mare
    // on data without a sex locus). If the breed has strains and none is named, one is drawn
    // by share. A locus with no table gets the wild-type pair. No invalid or deprecated
    // allele and no retired locus is drawn. With no rng, a fresh default_rng() is used.
    Horse random_horse(const std::string& breed_id = "", const std::string& sex = "",
                       const std::string& strain = "", Rng rng = nullptr) const {
        if (!rng) rng = default_rng();
        Horse h;
        h.sex = sex;
        h.breed = breed_id;
        h.strain = strain;
        const Breed* b = breed_id.empty() ? nullptr : breed(breed_id);
        if (b && !b->strains.empty() && strain.empty()) {
            GenotypeTable shares;
            shares.evidence = "estimated";
            for (const auto& s : b->strains) shares.genotypes.push_back({Pair{s.name, s.name}, s.share});
            if (auto drawn = sample(shares, rng)) h.strain = *drawn->first;
        }
        const Gene* sex_gene = sex_locus();
        if (sex_gene) {
            if (h.sex.empty()) {
                h.genotype[sex_gene->id] = draw(*sex_gene, MARE, genotype_table(sex_gene->id, breed_id, h.strain), rng);
                h.sex = sex_of(h.genotype);
            } else {
                h.genotype[sex_gene->id] = sex_pair(*sex_gene, h.sex == STALLION);
            }
        } else if (h.sex.empty()) {
            h.sex = MARE;
        }
        for (const auto& [locus, g] : genes)
            if (!sex_gene || locus != sex_gene->id)
                h.genotype[locus] = draw(g, h.sex, genotype_table(locus, breed_id, h.strain), rng);
        h.seeds = start_seed_values(h.genotype, rng);
        return h;
    }

    // One foal of two whole horses.
    //
    // Its sex comes from the sex locus. Each parent passes one copy at every locus. Linked
    // loci are passed together when phased is true (the parents' pairs are then read as
    // (copy from the dam, copy from the sire)), and split as often as their separation
    // says. A pair that cannot live is reported in nonviable, not redrawn. With survival,
    // a pair with a stated chance of living is tested, and lost_at names the first lost.
    Foal cross(const Horse& dam, const Horse& sire, Rng rng = nullptr, bool phased = true, bool survival = false) const {
        if (!rng) rng = default_rng();
        Genotype genotype;
        std::map<std::string, std::array<int, 2>> passed;
        const Gene* sex_gene = sex_locus();
        bool male = false;
        auto pair_at = [&](const Horse& parent, const Gene& g, bool is_sire) -> Pair {
            auto it = parent.genotype.find(g.id);
            if (it != parent.genotype.end()) return it->second;
            if (&g == sex_gene) return sex_pair(g, is_sire);
            return wild_pair(g, is_sire);
        };
        auto copy = [](const Pair& p, int side) -> const Copy& { return side == 0 ? p.first : p.second; };
        if (sex_gene) {
            const Pair d = pair_at(dam, *sex_gene, false), s = pair_at(sire, *sex_gene, true);
            const int i = rng() < 0.5 ? 0 : 1;
            const int j = rng() < 0.5 ? 0 : 1;
            genotype[sex_gene->id] = Pair{copy(d, i), copy(s, j)};
            passed[sex_gene->id] = {{i, j}};
            male = sex_of(genotype) == STALLION;
        }
        for (const auto& entry : genes) {
            const std::string& locus = entry.first;
            if (genotype.count(locus)) continue;
            std::vector<std::string> group{locus};
            auto in_group = [&](const std::string& id) { return std::find(group.begin(), group.end(), id) != group.end(); };
            if (phased) {
                // Everything linked to this locus, directly or through another, in id order.
                bool grow = true;
                while (grow) {
                    grow = false;
                    for (const auto& [other, g] : genes) {
                        if (in_group(other) || genotype.count(other)) continue;
                        bool linked = false;
                        for (const auto& l : g.linkage) linked = linked || in_group(l.with);
                        if (linked) {
                            group.push_back(other);
                            grow = true;
                        }
                    }
                }
                std::sort(group.begin(), group.end());
            }
            // One number per member and parent, the dam's first: the first picks the copy,
            // each later one says whether the side changes from the member before.
            std::vector<int> sides[2];
            for (auto& chosen : sides) {
                int side = 0;
                for (std::size_t k = 0; k < group.size(); ++k) {
                    const double u = rng();
                    if (k == 0) side = u < 0.5 ? 0 : 1;
                    else if (u * 100.0 < genes.at(group[k]).separation(group[k - 1])) side = 1 - side;
                    chosen.push_back(side);
                }
            }
            for (std::size_t k = 0; k < group.size(); ++k) {
                const Gene& g = genes.at(group[k]);
                Pair d = pair_at(dam, g, false), s = pair_at(sire, g, true);
                d = g.pair(d.first, d.second);
                s = g.pair(s.first, s.second);
                const int i = sides[0][k];
                int j = sides[1][k];
                if (g.format >= 3 && g.sex_linked()) {
                    // The sire has one copy: it goes to his daughters (x-linked) or his sons (y-linked).
                    j = s.first ? 0 : 1;
                    const bool x_linked = g.inheritance == "x_linked";
                    const bool gives = x_linked ? !male : male;
                    genotype[g.id] = Pair{x_linked ? copy(d, i) : Copy(), gives ? copy(s, j) : Copy()};
                } else {
                    genotype[g.id] = Pair{copy(d, i), copy(s, j)};
                }
                passed[g.id] = {{i, j}};
            }
        }
        Foal foal;
        for (const auto& [locus, pair] : genotype) {
            auto o = genes.at(locus).outcome(pair.first, pair.second);
            if (o && !o->viable) foal.nonviable.push_back(locus);
        }
        if (survival) {
            for (const auto& [locus, pair] : genotype) {
                const GenotypeRow* row = nullptr;
                for (const auto& r : genes.at(locus).genotypes) {
                    if (same_pair(r.alleles, pair)) {
                        row = &r;
                        break;
                    }
                }
                if (!row || !row->survival) continue;
                if (rng() >= *row->survival) {
                    foal.lost_at = locus;
                    break;
                }
            }
        }
        const Horse* parents[2] = {&dam, &sire};
        for (const auto& [locus, pair] : genotype) {
            for (const auto& s : genes.at(locus).seed_values) {
                std::array<Value, 2> values;
                for (std::size_t c = 0; c < 2; ++c) {
                    if (!s.carried_by(c == 0 ? pair.first : pair.second)) continue;
                    Value theirs;
                    auto at_locus = parents[c]->seeds.find(locus);
                    if (at_locus != parents[c]->seeds.end()) {
                        auto at_seed = at_locus->second.find(s.id);
                        if (at_seed != at_locus->second.end())
                            theirs = at_seed->second[static_cast<std::size_t>(passed[locus][c])];
                    }
                    values[c] = inherit_seed_value(s, theirs, rng);
                }
                if (values[0].has() || values[1].has()) foal.horse.seeds[locus][s.id] = values;
            }
        }
        foal.horse.sex = male ? STALLION : MARE;
        foal.horse.genotype = std::move(genotype);
        return foal;
    }

private:
    struct Evaluated {
        std::map<std::string, std::optional<Outcome>> outcomes;  // every known locus of the genotype
        std::map<std::string, bool> shows;                       // whether it shows, before masks
        PigmentState pigment;
    };

    static const std::string& wild_id(const Gene& g) {
        const Allele* wild = g.wild_type();
        if (!wild) throw std::runtime_error(g.id + ": no wild-type allele");
        return wild->id;
    }

    // The pair of the sex locus: two wild-type copies for a mare, one and the other allele for a stallion.
    static Pair sex_pair(const Gene& g, bool male) {
        const std::string& wild = wild_id(g);
        if (!male) return Pair{wild, wild};
        for (const auto& a : g.alleles)
            if (!a.wild_type) return Pair{wild, a.id};
        throw std::runtime_error(g.id + ": no second allele");
    }

    static Pair wild_pair(const Gene& g, bool male) {
        const std::string& wild = wild_id(g);
        if (g.format >= 3) {
            if (g.inheritance == "x_linked") return male ? Pair{wild, std::nullopt} : Pair{wild, wild};
            if (g.inheritance == "y_linked") return male ? Pair{std::nullopt, wild} : Pair{std::nullopt, std::nullopt};
            return Pair{wild, wild};
        }
        const Allele* placeholder = g.placeholder();
        if (placeholder && male) return Pair{wild, placeholder->id};
        return Pair{wild, wild};
    }

    // Per locus of the genotype, in id order: the outcome, what is carried and whether it
    // shows before masks; and the pigment state.
    Evaluated evaluate(const Genotype& genotype, bool newborn) const {
        Evaluated e;
        std::vector<std::string> loci;
        std::map<std::string, const Phenotype*> phen;
        for (const auto& [locus, pair] : genotype) {
            const Gene* g = gene(locus);
            if (!g) continue;
            loci.push_back(locus);
            auto& o = e.outcomes[locus];
            o = g->outcome(pair.first, pair.second, genotype);
            if (o && o->phenotype) phen[locus] = &*o->phenotype;
        }
        auto on_eumelanin = [](const Act& a) { return a.pigment == "eumelanin" || a.pigment == "both"; };
        auto on_pheomelanin = [](const Act& a) { return a.pigment == "pheomelanin" || a.pigment == "both"; };
        // The pigment state: "removes" first, then "restricts"; red is seen only where black is not.
        std::string eumelanin = "whole";
        bool red_removed = false;
        for (const auto& entry : phen) {
            for (const auto& act : entry.second->acts_on) {
                if (act.action != "removes") continue;
                if (on_eumelanin(act)) eumelanin = "absent";
                if (on_pheomelanin(act)) red_removed = true;
            }
        }
        for (const auto& entry : phen)
            for (const auto& act : entry.second->acts_on)
                if (act.action == "restricts" && on_eumelanin(act) && eumelanin != "absent")
                    eumelanin = act.where.value_or("whole");
        const std::string pheomelanin =
            red_removed ? "absent" : eumelanin == "absent" ? "whole" : eumelanin == "whole" ? "absent" : "body";
        e.pigment = {eumelanin, pheomelanin};
        const unsigned black_at = detail::regions(eumelanin), red_at = detail::regions(pheomelanin);

        for (const auto& l : loci) {
            auto& slot = e.outcomes[l];
            if (!slot) continue;
            Outcome& o = *slot;
            const Gene& g = *gene(l);
            const Pair& pair = genotype.at(l);
            const Phenotype* p = o.phenotype ? &*o.phenotype : nullptr;
            o.carried = o.phenotype;
            bool shows = false;
            if (!p) {
                o.state = ABSENT;
            } else if (!p->changes_coat) {
                auto plain = g.outcome(pair.first, pair.second);
                if (g.interactions && plain && plain->phenotype && plain->phenotype->id != p->id &&
                    plain->phenotype->changes_coat) {
                    // The row's outcome is there, hidden by the loci the table depends on.
                    o.carried = plain->phenotype;
                    o.state = PRESENT_NOT_SHOWING;
                    for (const auto& d : g.interactions->depends_on) {
                        auto it = phen.find(d);
                        if (it != phen.end()) o.hidden_by.push_back(d + "." + it->second->id);
                    }
                } else {
                    o.state = ABSENT;
                }
            } else {
                shows = true;
                if (!p->acts_on.empty()) {
                    shows = false;
                    bool mine_black = false, mine_red = false;
                    for (const auto& act : p->acts_on) {
                        const bool black = on_eumelanin(act), red = on_pheomelanin(act);
                        mine_black = mine_black || black;
                        mine_red = mine_red || red;
                        if (act.action == "removes") {
                            shows = true;  // it is what took the pigment away
                        } else if (act.action == "restricts") {
                            shows = shows || (black && eumelanin != "absent");
                        } else {
                            const unsigned place = detail::regions(act.where.value_or("whole"));
                            if ((black && (place & black_at) != 0) || (red && (place & red_at) != 0)) shows = true;
                        }
                    }
                    if (!shows) {
                        // What took the pigment away: every outcome that removes or restricts a pigment this one acts on.
                        for (const auto& other : loci) {
                            auto it = phen.find(other);
                            if (it == phen.end() || other == l) continue;
                            bool took = false;
                            for (const auto& a : it->second->acts_on)
                                took = took || ((a.action == "removes" || a.action == "restricts") &&
                                                (a.pigment == "both" || (a.pigment == "eumelanin" && mine_black) ||
                                                 (a.pigment == "pheomelanin" && mine_red)));
                            if (took) o.hidden_by.push_back(other + "." + it->second->id);
                        }
                    }
                }
                o.state = shows ? SHOWING : PRESENT_NOT_SHOWING;
            }
            if (o.state != ABSENT) {
                for (const auto& [m_locus, m_phen] : phen) {
                    if (!m_phen->masks) continue;
                    const Mask& mask = *m_phen->masks;
                    if (m_locus == l || (newborn && mask.onset == "progressive")) continue;
                    const bool covers = mask.coat_colour
                                            ? g.affects_coat
                                            : std::find(mask.what.begin(), mask.what.end(), l) != mask.what.end();
                    if (!covers) continue;
                    if (mask.onset == "progressive" && p && p->masks && p->masks->onset == "birth") continue;
                    o.hidden_by.push_back(m_locus + "." + m_phen->id);
                    if (mask.complete) o.state = PRESENT_NOT_SHOWING;
                }
            }
            e.shows[l] = shows;
        }
        return e;
    }

    Pair draw(const Gene& g, const std::string& sex, const GenotypeTable* table, const Rng& rng) const {
        const bool male = sex == STALLION;
        std::optional<Pair> p;
        if (table) {
            const Allele* placeholder = g.placeholder();
            auto unusable = [&](const Copy& c) {
                const Allele* a = c ? g.allele(*c) : nullptr;
                return a && ((a->quality && *a->quality == "invalid") || a->deprecated);
            };
            GenotypeTable rows;
            for (const auto& s : table->genotypes) {
                if (unusable(s.alleles.first) || unusable(s.alleles.second)) continue;
                if (g.format >= 3 && g.sex_linked()) {
                    if ((!s.alleles.first || !s.alleles.second) != male) continue;
                } else if (g.format < 3 && placeholder) {
                    const bool has = (s.alleles.first && *s.alleles.first == placeholder->id) ||
                                     (s.alleles.second && *s.alleles.second == placeholder->id);
                    if (has != male) continue;
                }
                rows.genotypes.push_back(s);
            }
            p = sample(rows, rng);
        }
        return p ? *p : wild_pair(g, male);
    }
};

}  // namespace oeg

#endif
