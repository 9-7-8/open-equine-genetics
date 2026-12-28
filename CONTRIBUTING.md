# Contributing

Corrections and additions are welcome, as a pull request. The maintainer decides what
goes in.

## The licence clause

Every pull request must carry this sentence, which the pull-request form asks you to tick:

> I license this contribution under GPL 3 and grant the maintainer the right to relicense it.

Without it a contribution cannot be reviewed.

## What a change needs

- **A source.** A change to what the data claims needs the address of the paper, the
  laboratory page or the OMIA entry that says so. A claim marked `published` needs its
  citation in the same change. A change with no source is returned, however plausible.
- **Your own words.** Facts are free to record; sentences are someone's. Do not copy text
  from a paper, a laboratory's website or a breed registry.
- **No invented numbers.** A frequency nobody has published is left out, or marked
  `estimated`; it is never presented as measured.
- **Ids stay.** Never rename, reorder or remove an allele id, and never rename a locus
  id: people store horses by them. New alleles go at the end of the list. An allele the
  science no longer supports is kept and marked `invalid`.
- **Only what a horse is.** The data describes real horses for any use. Nothing specific
  to one program belongs in `genes/` or `breeds/`.
- **An abstraction is labelled.** A stand-in for a trait nobody has found a gene for is
  marked `abstracted` and never presented as a real gene.

The format, field by field, is in [knowledge/format.txt](knowledge/format.txt); what is
already known to be wrong is in [knowledge/known-issues.txt](knowledge/known-issues.txt).

## Before you send it

Run the checks (Node 22 or newer, no packages; the third needs git with the tags fetched):

```
node tools/validate.mjs       # the rules of the format
node tools/check-schema.mjs   # the shape of every file, from the schemas in schema/
node tools/check-ids.mjs      # no id removed, renamed or reordered since a tagged version
```

If you changed a reader in `apis/`, also run `python apis/check.py`: every reader must
print the same conformance report as the Python one. The same checks run automatically
on every pull request.
