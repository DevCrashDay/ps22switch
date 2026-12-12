// Exports a clean-room functions.txt manifest for ps22switch's eerecomp from Ghidra's analysis.
//
// Phase 2 M1.1: one "<start hex> <end hex>" line per Ghidra function (end exclusive), sorted by
// start. Addresses and sizes only -- never program bytes -- so the manifest is safe to commit.
// An optional second file carries "<start hex> <name>" sidecar names (FLIRT/BSim/SDK matches);
// names stay out of the manifest itself. Indirect jump-table targets Ghidra recovered are
// functions in their own right here, so they need no separate list: every Ghidra function is
// exported. Requires the Emotion Engine (MIPS R5900) language from ghidra-emotionengine-reloaded
// loaded for a PS2 ELF and analysis run before invoking (headless analyzeHeadless does both).
//
// Headless usage:
//   analyzeHeadless <project dir> <project name> -import <elf> -postScript \
//       ExportPS2Functions.java <functions.txt> [names.txt] -deleteProject
// In the GUI: run the script and pass the same two paths as script arguments.
//
// @category ps22switch

import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import ghidra.program.model.listing.FunctionManager;

import java.io.File;
import java.io.FileWriter;
import java.io.PrintWriter;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;

public class ExportPS2Functions extends GhidraScript {

    private static String hex(long value) {
        return String.format("%08x", value & 0xFFFFFFFFL);
    }

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 1) {
            throw new IllegalArgumentException(
                "usage: ExportPS2Functions.java <functions.txt> [names.txt]");
        }
        File functionsFile = new File(args[0]);
        File namesFile = args.length > 1 ? new File(args[1]) : null;

        FunctionManager fm = currentProgram.getFunctionManager();
        List<Function> functions = new ArrayList<>();
        FunctionIterator it = fm.getFunctions(true);
        while (it.hasNext() && !monitor.isCancelled()) {
            Function fn = it.next();
            if (fn != null && fn.getBody() != null && fn.getBody().getNumAddresses() > 0) {
                functions.add(fn);
            }
        }
        functions.sort(Comparator.comparingLong(f -> f.getEntryPoint().getOffset()));

        try (PrintWriter out = new PrintWriter(new FileWriter(functionsFile))) {
            for (Function fn : functions) {
                long start = fn.getEntryPoint().getOffset();
                long end = fn.getBody().getMaxAddress().getOffset() + 1L;
                out.printf("%s %s%n", hex(start), hex(end));
            }
        }
        if (namesFile != null) {
            try (PrintWriter out = new PrintWriter(new FileWriter(namesFile))) {
                for (Function fn : functions) {
                    out.printf("%s %s%n", hex(fn.getEntryPoint().getOffset()), fn.getName());
                }
            }
        }
        println("ExportPS2Functions: wrote " + functions.size() + " functions to " + functionsFile.getAbsolutePath());
    }
}
