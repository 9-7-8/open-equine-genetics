// A short tour of the reader. Run it with the path of the repository folder:
//
//     example ../..

#include <cstdio>
#include <iostream>
#include <string>

#include "open_equine_genetics.hpp"

// One copy of a pair as text; "-" is the missing copy on a sex-linked locus.
static std::string copy(const oeg::Copy& c) { return c ? *c : "-"; }

int main(int argc, char** argv) {
    oeg::Database db = oeg::Database::load(argc > 1 ? argv[1] : "../..");
    std::cout << db.genes.size() << " loci, " << db.breeds.size() << " breeds\n\n";

    // What one pair does.
    const oeg::Gene* extension = db.gene("extension");
    auto o = extension->outcome("E", "e");
    std::cout << "E/e at extension: " << o->phenotype->name << (o->viable ? "" : " (not viable)") << "\n";
    for (const auto& c : o->conditions) std::cout << "  condition: " << c.name << " (" << c.severity << ")\n";

    // The foals of two E/e parents, with their chances.
    std::cout << "\nE/e x E/e at extension:\n";
    for (const auto& child : extension->cross({"E", "e"}, {"E", "e"})) {
        std::printf("  %s/%s  %3.0f%%  %s\n", copy(child.alleles.first).c_str(), copy(child.alleles.second).c_str(),
                    child.probability * 100, child.outcome->phenotype->name.c_str());
    }
    std::fflush(stdout);

    // A random Arabian mare, and what shows on her coat.
    oeg::Horse mare = db.random_horse("arabian", oeg::MARE);
    std::cout << "\nA random Arabian mare" << (mare.strain.empty() ? "" : " of the " + mare.strain + " strain")
              << ":\n";
    for (const auto& [locus, outcome] : db.outcomes(mare.genotype)) {
        if (outcome && outcome->phenotype && outcome->phenotype->changes_coat) {
            const oeg::Pair& p = mare.genotype[locus];
            std::cout << "  " << locus << " " << copy(p.first) << "/" << copy(p.second) << ": "
                      << outcome->phenotype->name << (outcome->state == oeg::PRESENT_NOT_SHOWING ? " (hidden)" : "")
                      << "\n";
        }
    }
    // Her colour in a word, where the data has a names file.
    if (auto name = db.colour_name(mare.genotype)) std::cout << "  colour: " << *name << "\n";

    // A foal of hers by a random stallion of the general population.
    oeg::Horse stallion = db.random_horse("", oeg::STALLION);
    oeg::Foal foal = db.cross(mare, stallion);
    std::cout << "\nHer foal by a random stallion: a " << (foal.horse.sex == oeg::STALLION ? "colt" : "filly");
    if (auto name = db.colour_name(foal.horse.genotype)) std::cout << ", " << *name;
    std::cout << (foal.nonviable.empty() ? "" : " (not viable)") << "\n";
    return 0;
}
