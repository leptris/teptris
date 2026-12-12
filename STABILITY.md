# Stability covenant — the contract a 1.0.0 declaration adopts

**Status: PROPOSAL.** This document is the text a `v1.0.0` tag
declares. The declaration itself is the owner's; nothing here is
in force until that tag exists.

## The C ABI is frozen

The surfaces below are permanent at the shapes they carry in the
declaring release. Breaking them requires a 2.0.

- `src/include/teptris/teptris.h` — the core ABI: parse, document,
  node, emit, builder, edit, error, status, version (string + part
  macros). Symbol names, opaque handle sizes, enum values, struct
  layouts (where exposed), and call semantics do not change.
- `src/include/teptris/plan.h` — the descriptor-plan ABI
  (`TEPTRIS_PLAN_ABI_VERSION 1`).
- `src/include/teptris/schema.h` — the schema-validation ABI
  (compile/compile_ex, validate/validate_doc, diag).
- Link-ability: any binary that linked against the declaring
  release's static or shared library keeps linking against later
  releases. Additions are additive (new symbols, new enum values
  appended); removals and signature changes are 2.0 material.

## The binding contracts

Each binding's public API is frozen at its declaring release:

- **teptris (PyPI)** — `loads`/`loads_doc`/`loads_lazy`/`loads_batch`,
  `dumps`/`dumps_doc`/`dump_json_natural`, `edit`, `Descriptor`,
  `compile_schema`/`Schema`, `plan_build`/`plan_walk`,
  `TOMLDecodeError` (line/column/span), `engine_version`. Semver for
  Python: API removals only in a declared major.
- **teptris (rubygems)** — `Teptris::TOML` (load/dump/edit),
  `Teptris::Schema`, `Teptris::Descriptor`, `engine_version`.
- **teptris (crates.io)** — the dependency-free contract stands
  (owner ruling 2026-12-06: no serde; serde users use yeptris):
  `loads`, `Value`/`Table`/`Datetime` accessors, `Document` +
  `to_toml_string`, `edit_scalar`, `Schema`, the `Descriptor` plan
  API, `engine_version`.
- **teptris (npm)** — the ES-module surface per `src/index.d.ts`:
  `init`/`initApi`, `loads`/`loadsDoc`, `dump`/`dumpDoc`,
  `dumpJson`, `edit`, `compileSchema`/`Schema`, `planBuild`/
  `planWalk`, `engineVersion`.
- Versioning stays the family law: `{engine version}.{binding
  iteration}` (npm compressed); a binding bump moves its engine pin
  in the same change.

## Deprecation

An ABI symbol or binding API marked deprecated keeps working for at
least two release cycles and is removed only in a declared major.
Deprecations are announced in the CHANGELOG of the release that
marks them.

## Platforms

The published-artifact matrix is the support commitment: the
cibuildwheel cell set (x86_64 + aarch64 + armv7l + ppc64le + s390x +
riscv64 + musllinux_i686 linux, manylinux/musllinux; macOS x86_64 +
arm64; Windows x64 + arm64 + win32), the Ruby platform-gem set, and
the source builds everywhere else. `manylinux_i686` wheels are
suspended pending upstream (teptris-py#168) and are not a 1.0
blocker - the sdist covers that target.

## What this document does NOT promise

- Wire formats beyond TOML 1.1 conformance (parser behavior tracks
  the spec, not a frozen bug surface).
- Engine internals (anything under `src/teptris/` that is not an
  installed header).
- The benchmark numbers (measured, dated, and re-measured - never a
  stability claim).
