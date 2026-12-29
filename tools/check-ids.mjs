#!/usr/bin/env node
// Checks that no id a consumer may have stored has been removed, renamed or reordered
// since a tagged version (rules 1 and 2 of knowledge/format.txt). Against each tag:
//   - every locus the tag had is still there, under the same id and file name;
//   - each locus's allele ids start with the tag's allele ids, in the tag's order
//     (new alleles may only be appended at the end);
//   - every breed the tag had is still there, under the same id and file name;
//   - every famous horse the tag had (horses/) is still there, likewise;
//   - where the tag's gene file is format 3 or later: every phenotype id, condition id,
//     seed-value id and citation id it had is still there (rule 7; these may be
//     reordered, not removed or renamed).
// New loci, new breeds, new horses, appended alleles and new ids of the other kinds are fine.
//
//   node tools/check-ids.mjs                  against every tag named v*
//   node tools/check-ids.mjs v0.1.0           against the tags (or commits) named
//   node tools/check-ids.mjs v0.1.0 <folder>  a folder holding genes/ and breeds/, in
//                                             place of this repository's files
//
// Needs Node 22 or newer and git, with the tags fetched (a shallow clone has none:
// git fetch --tags). No packages.
// Exit 0 and one summary line when clean; exit 1 and a list of problems when not.

import { execFileSync } from "node:child_process";
import { readFileSync, readdirSync } from "node:fs";
import { join, dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const repo = join(dirname(fileURLToPath(import.meta.url)), "..");
const git = (...args) => execFileSync("git", args, { cwd: repo, encoding: "utf8", maxBuffer: 1 << 28, stdio: ["ignore", "pipe", "pipe"] });

let refs = process.argv[2] ? [process.argv[2]] : git("tag", "--list", "v*").split("\n").filter(Boolean);
const dataRoot = process.argv[3] ? resolve(process.argv[3]) : repo;
if (!refs.length) {
  console.log("No tag named v* was found, so there is nothing to compare with. In a shallow clone, run: git fetch --tags");
  process.exit(1);
}

// What is in the working files now: folder -> id -> the parsed file.
const now = {};
for (const folder of ["genes", "breeds", "horses"]) {
  now[folder] = new Map();
  let listed = [];
  try {
    listed = readdirSync(join(dataRoot, folder));
  } catch {
    // horses/ is newer than v0.1.0; a copy without it has no horse to compare.
  }
  for (const file of listed.filter((f) => f.endsWith(".json"))) {
    try {
      now[folder].set(file, JSON.parse(readFileSync(join(dataRoot, folder, file), "utf8")));
    } catch {
      now[folder].set(file, null); // tools/validate.mjs reports a file that does not parse
    }
  }
}

const problems = [];
let compared = 0;
for (const ref of refs) {
  for (const folder of ["genes", "breeds", "horses"]) {
    let tree = "";
    try {
      tree = git("ls-tree", "--name-only", `${ref}:${folder}`);
    } catch {
      if (folder !== "horses") throw new Error(`${ref} has no ${folder}/ folder`);
      continue; // horses/ came after this tag
    }
    const files = tree.split("\n").filter((f) => f.endsWith(".json"));
    for (const file of files) {
      compared++;
      const was = JSON.parse(git("show", `${ref}:${folder}/${file}`));
      const is = now[folder].get(file);
      const what = folder === "genes" ? "locus" : folder === "breeds" ? "breed" : "horse";
      if (is === undefined) {
        problems.push(`${folder}/${file}: ${what} "${was.id}" of ${ref} is gone (removed or renamed)`);
        continue;
      }
      if (is === null) continue;
      if (is.id !== was.id) problems.push(`${folder}/${file}: id was "${was.id}" in ${ref}, now "${is.id}"`);
      if (folder !== "genes") continue;
      const before = (was.alleles ?? []).map((a) => a.id);
      const after = (is.alleles ?? []).map((a) => a.id);
      for (let i = 0; i < before.length; i++) {
        if (after[i] === before[i]) continue;
        const moved = after.indexOf(before[i]);
        problems.push(
          `${folder}/${file}: allele ${i + 1} was "${before[i]}" in ${ref}, ` +
            (moved >= 0 ? `now at place ${moved + 1} (reordered)` : `now ${after[i] === undefined ? "missing" : `"${after[i]}"`} (removed or renamed)`),
        );
      }
      // Rule 7 holds from the first tagged version in format 3 on.
      if (!(was.format >= 3)) continue;
      for (const [field, kind] of [["phenotypes", "phenotype"], ["conditions", "condition"], ["seed_values", "seed value"], ["citations", "citation"]]) {
        const still = new Set((is[field] ?? []).map((x) => x.id));
        for (const x of was[field] ?? []) {
          if (x.id !== undefined && !still.has(x.id)) problems.push(`${folder}/${file}: ${kind} "${x.id}" of ${ref} is gone (removed or renamed)`);
        }
      }
    }
  }
}

if (problems.length) {
  console.log(problems.join("\n"));
  console.log(`\n${problems.length} problem(s): an id that a tagged version published must stay, and an allele must stay in its place. Append new alleles at the end.`);
  process.exit(1);
}
console.log(`OK - no locus, allele, breed, horse or other permanent id of ${refs.join(", ")} was removed, renamed or reordered (${compared} files compared)`);
