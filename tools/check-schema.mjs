#!/usr/bin/env node
// Checks every genes/*.json against schema/gene.schema.json, every breeds/*.json
// against schema/breed.schema.json, every names/*.json against
// schema/names.schema.json and every horses/*.json against schema/horse.schema.json.
// Needs Node 22 or newer, no packages.
//
//   node tools/check-schema.mjs            the files of this repository
//   node tools/check-schema.mjs <folder>   a folder holding genes/ and breeds/ (the
//                                          schemas are still this repository's)
//
// The schemas are ordinary JSON Schema (draft 2020-12), so any validator for that draft
// can be used in place of this script. This one knows only the keywords listed in KNOWN
// below and stops if a schema uses any other, so that nothing is skipped unnoticed.
//
// Exit 0 and one summary line when clean; exit 1 and a list of problems when not.

import { readFileSync, readdirSync } from "node:fs";
import { join, dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const repo = join(dirname(fileURLToPath(import.meta.url)), "..");
const dataRoot = process.argv[2] ? resolve(process.argv[2]) : repo;

const KNOWN = new Set([
  // Says something about the schema, checks nothing.
  "$schema", "$id", "$defs", "title", "description", "$comment",
  // Checked.
  "$ref", "type", "const", "enum", "pattern", "minLength", "minimum", "maximum",
  "minItems", "maxItems", "items", "required", "properties", "additionalProperties",
  "propertyNames", "minProperties", "anyOf", "oneOf", "allOf", "not", "if", "then", "else",
]);

const typeOf = (v) => (v === null ? "null" : Array.isArray(v) ? "array" : typeof v);
const isType = (v, t) => (t === "integer" ? Number.isInteger(v) : typeOf(v) === t);
// JSON values compared by content. Key order does not matter in JSON Schema.
const same = (a, b) => {
  if (typeOf(a) !== typeOf(b)) return false;
  if (Array.isArray(a)) return a.length === b.length && a.every((x, i) => same(x, b[i]));
  if (typeOf(a) === "object") {
    const ka = Object.keys(a);
    return ka.length === Object.keys(b).length && ka.every((k) => k in b && same(a[k], b[k]));
  }
  return a === b;
};

// Returns the list of problems ("path: what is wrong") of value against schema.
function check(schema, value, path, rootSchema) {
  if (schema === true) return [];
  if (schema === false) return [`${path}: is not allowed here`];
  for (const k of Object.keys(schema)) {
    if (!KNOWN.has(k)) throw new Error(`the schema uses "${k}", which this script does not know`);
  }
  const out = [];
  const bad = (msg) => out.push(`${path}: ${msg}`);
  const sub = (s, v = value, p = path) => check(s, v, p, rootSchema);
  const t = typeOf(value);

  if (schema.$ref !== undefined) {
    const m = /^#\/\$defs\/([A-Za-z0-9_]+)$/.exec(schema.$ref);
    if (!m || !rootSchema.$defs?.[m[1]]) throw new Error(`cannot follow $ref "${schema.$ref}"`);
    out.push(...sub(rootSchema.$defs[m[1]]));
  }
  if (schema.type !== undefined) {
    const types = [].concat(schema.type);
    if (!types.some((x) => isType(value, x))) bad(`is ${t === "array" || t === "object" ? "an " + t : JSON.stringify(value)}, expected ${types.join(" or ")}`);
  }
  if ("const" in schema && !same(value, schema.const)) bad(`is ${JSON.stringify(value)}, expected ${JSON.stringify(schema.const)}`);
  if (schema.enum !== undefined && !schema.enum.some((e) => same(value, e))) bad(`is ${JSON.stringify(value)}, expected one of ${schema.enum.map((e) => JSON.stringify(e)).join(", ")}`);

  if (t === "string") {
    if (schema.pattern !== undefined && !new RegExp(schema.pattern, "u").test(value)) bad(`${JSON.stringify(value)} does not match ${schema.pattern}`);
    if (schema.minLength !== undefined && [...value].length < schema.minLength) bad("is empty or too short");
  }
  if (t === "number") {
    if (schema.minimum !== undefined && value < schema.minimum) bad(`${value} is below ${schema.minimum}`);
    if (schema.maximum !== undefined && value > schema.maximum) bad(`${value} is above ${schema.maximum}`);
  }
  if (t === "array") {
    if (schema.minItems !== undefined && value.length < schema.minItems) bad(`has ${value.length} item(s), fewer than ${schema.minItems}`);
    if (schema.maxItems !== undefined && value.length > schema.maxItems) bad(`has ${value.length} items, more than ${schema.maxItems}`);
    if (schema.items !== undefined) value.forEach((v, i) => out.push(...sub(schema.items, v, `${path}[${i}]`)));
  }
  if (t === "object") {
    const keys = Object.keys(value);
    for (const k of schema.required ?? []) if (!(k in value)) bad(`"${k}" is missing`);
    if (schema.minProperties !== undefined && keys.length < schema.minProperties) bad(`has ${keys.length} field(s), fewer than ${schema.minProperties}`);
    for (const k of keys) {
      const at = `${path}.${k}`;
      if (schema.propertyNames !== undefined) out.push(...sub(schema.propertyNames, k, `${at} (the field name)`));
      if (schema.properties && k in schema.properties) out.push(...sub(schema.properties[k], value[k], at));
      else if (schema.additionalProperties === false) out.push(`${at}: is not a field of the format`);
      else if (schema.additionalProperties !== undefined) out.push(...sub(schema.additionalProperties, value[k], at));
    }
  }

  for (const s of schema.allOf ?? []) out.push(...sub(s));
  if (schema.anyOf !== undefined && !schema.anyOf.some((s) => sub(s).length === 0)) bad("fits none of the allowed shapes");
  if (schema.oneOf !== undefined) {
    const fits = schema.oneOf.filter((s) => sub(s).length === 0).length;
    if (fits !== 1) {
      // With no fit, the problems of the closest shape say more than "fits none".
      const closest = schema.oneOf.map((s) => sub(s)).sort((a, b) => a.length - b.length)[0];
      if (fits === 0) out.push(...closest);
      else bad(`fits ${fits} of the allowed shapes, expected exactly one`);
    }
  }
  if (schema.not !== undefined && sub(schema.not).length === 0) bad("has a shape that is not allowed");
  if (schema.if !== undefined) {
    const branch = sub(schema.if).length === 0 ? schema.then : schema.else;
    if (branch !== undefined) out.push(...sub(branch));
  }
  return out;
}

const problems = [];
const counts = {};
for (const [folder, schemaFile] of [["genes", "gene.schema.json"], ["breeds", "breed.schema.json"], ["names", "names.schema.json"], ["horses", "horse.schema.json"]]) {
  const schema = JSON.parse(readFileSync(join(repo, "schema", schemaFile), "utf8"));
  let files = [];
  try {
    files = readdirSync(join(dataRoot, folder)).filter((f) => f.endsWith(".json")).sort();
  } catch {
    if (folder === "genes" || folder === "breeds") throw new Error(`no ${folder}/ folder in ${dataRoot}`);
  }
  counts[folder] = files.length;
  for (const file of files) {
    let value;
    try {
      value = JSON.parse(readFileSync(join(dataRoot, folder, file), "utf8"));
    } catch (e) {
      problems.push(`${folder}/${file}: does not parse: ${e.message}`);
      continue;
    }
    for (const p of check(schema, value, "", schema)) problems.push(`${folder}/${file}${p.startsWith(":") ? "" : " "}${p.replace(/^\./, "")}`);
    if (folder !== "names" && typeof value?.id === "string" && `${value.id}.json` !== file) problems.push(`${folder}/${file}: id "${value.id}" does not match the file name`);
  }
}

if (problems.length) {
  console.log(problems.join("\n"));
  console.log(`\n${problems.length} problem(s) against the schemas in ${counts.genes} gene files, ${counts.breeds} breed files, ${counts.names} names file(s) and ${counts.horses} horse files`);
  process.exit(1);
}
console.log(`OK - ${counts.genes} gene files, ${counts.breeds} breed files, ${counts.names} names file(s) and ${counts.horses} horse files fit their schemas`);
