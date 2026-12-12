# Ghidra function-boundary export (Phase 2 M1.1)

`ExportPS2Functions.java` writes the clean-room `functions.txt` manifest that
`eerecomp --functions <file>` consumes: one `<start hex> <end hex>` line per
function Ghidra recovered (addresses/sizes only, no program bytes), plus an
optional `<start> <name>` sidecar. Manifest-proved starts are seeded as entry
points and promoted to `Program::functions`; `eerecomp` with
`PS2_RECOMP_FUNCTION_STARTS=1|2` then cuts C++ functions at them.

## Verified stack (installed and run 2026-12-12)

- Ghidra **12.2** (`ghidra_12.2_PUBLIC_20261016.zip`, sha256
  `2c2cd776db3c1f6a097ba418922378ac3649cadd5e844a6f5f088ae628a7be67`) with
  Temurin **JDK 21** (the machine's JDK 25 is not used; set `JAVA_HOME` to the 21 install).
- **ghidra-emotionengine-reloaded v2.1.39** for Ghidra 12.2
  (`ghidra_12.2_PUBLIC_20261029_ghidra-emotionengine-reloaded.zip`, sha256
  `68a5657c54252ebd6075ebeb26d7bdec1881d18da4d053f62d9a040cb1de70c6`), unzipped into
  `<ghidra>/Ghidra/Extensions/`. Language id: `r5900:LE:32:default`.
- Not obtained: **ghidra-ps2sdk** (abelbriggs1) — its GitHub releases page 404s as of
  2026-12-12, so no FLIRT Sony-SDK signatures are applied; the names sidecar therefore
  carries only the EE extension's own stub names (65 non-default names on Tekken 5, no
  memcpy/memset). CRT hook addresses for retail titles remain blocked on that data.

## Headless invocation (proven on Tekken 5 SLUS_210.59)

```
set JAVA_HOME=<jdk21>
analyzeHeadless <projectdir> <project> -import <game-elf> \
  -processor r5900:LE:32:default \
  -scriptPath tools/ghidra \
  -postScript ExportPS2Functions.java <out>/functions.txt <out>/functions.names.txt \
  -deleteProject
```

Result on Tekken 5: 841 functions exported; `eerecomp --functions` accepts all 841
ends (functions 664 -> 957 with manifest promotion, +232 instructions reached vs the
heuristic-only analysis). Output manifests live next to the game as
`games/<title>/functions.txt` (+ `.names.txt`), like `entries.txt` (gitignored).

`tools/export_ps2_functions.py` feeds the same schema from ELF FUNC symbols for
symbolled ELFs without Ghidra.
