# Ghidra function-boundary export (Phase 2 M1.1)

`ExportPS2Functions.java` writes the clean-room `functions.txt` manifest that
`eerecomp --functions <file>` consumes: one `<start hex> <end hex>` line per
function Ghidra recovered (addresses/sizes only, no program bytes), plus an
optional `<start> <name>` sidecar. Manifest-proved starts are seeded as entry
points and promoted to `Program::functions`; `eerecomp` with
`PS2_RECOMP_FUNCTION_STARTS=1|2` then cuts C++ functions at them.

## Required stack (not installed on the Phase 1/2 dev machine as of 2026-12-12)

- Ghidra **12.2** with JDK 21 (64-bit); put `analyzeHeadless` on PATH or call it by path.
- **ghidra-emotionengine-reloaded v2.1.39** (MIPS R5900 / Emotion Engine language),
  **ghidra-ps2sdk** and **renderware3-flirt** extensions installed for FLIRT/BSim matching.

## Headless invocation

```
analyzeHeadless <projectdir> <project> -import <game-elf> \
  -postScript ExportPS2Functions.java <out>/functions.txt <out>/functions.names.txt \
  -deleteProject
```

FLIRT/BSim naming happens during the import analysis; the script only reads the
resulting function list, so any pre-analysed project works too.

## Status

The script is adapted from PS2Recomp's `ExportPS2Functions.java` (same FunctionManager
API usage, stripped down to ranges + names). It has **not been run on this machine**:
no Ghidra install was found (`analyzeHeadless`/`ghidraRun` absent from PATH, nothing
under `C:\` or `C:\dev`). Until it is installed and run, `tools/export_ps2_functions.py`
feeds the same schema from ELF FUNC symbols. Do not treat the Java script as verified
until a headless run on a real PS2 ELF produces a manifest `eerecomp` accepts.
