// Dumps indirect-jump sites Ghidra found, for cross-checking tools/static_cfg_slice.py (Phase 2 M4.2).
//
// One line per computed jump/call instruction (mnemonic jr/jalr in the R5900 Sleigh language):
//   SITE <function start hex> <insn addr hex> <mnemonic>
// plus one line per reference from a function to another function's entry:
//   REF <function start hex> <target hex>
// Addresses only -- safe to keep next to the clean-room manifests (games/ is gitignored anyway).
//
// Headless: analyzeHeadless <proj> <name> -import <elf> -processor r5900:LE:32:default \
//   -scriptPath tools/ghidra -postScript DumpCFG.java <dump.txt> -deleteProject
//
// @category ps22switch

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import ghidra.program.model.listing.FunctionManager;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;
import ghidra.program.model.symbol.Reference;

import java.io.File;
import java.io.FileWriter;
import java.io.PrintWriter;
import java.util.HashSet;
import java.util.Set;

public class DumpCFG extends GhidraScript {

    private static String hex(long value) {
        return String.format("%08x", value & 0xFFFFFFFFL);
    }

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 1) throw new IllegalArgumentException("usage: DumpCFG.java <dump.txt>");
        FunctionManager fm = currentProgram.getFunctionManager();
        Set<Long> entries = new HashSet<>();
        FunctionIterator fit = fm.getFunctions(true);
        while (fit.hasNext()) {
            Function f = fit.next();
            if (f != null) entries.add(f.getEntryPoint().getOffset());
        }
        try (PrintWriter out = new PrintWriter(new FileWriter(new File(args[0])))) {
            FunctionIterator it = fm.getFunctions(true);
            while (it.hasNext() && !monitor.isCancelled()) {
                Function fn = it.next();
                if (fn == null || fn.getBody() == null) continue;
                long start = fn.getEntryPoint().getOffset();
                InstructionIterator iit = currentProgram.getListing().getInstructions(fn.getBody(), true);
                while (iit.hasNext()) {
                    Instruction insn = iit.next();
                    String mn = insn.getMnemonicString().toLowerCase();
                    if (mn.equals("jr") || mn.equals("jalr")) {
                        out.printf("SITE %s %s %s%n", hex(start), hex(insn.getAddress().getOffset()), mn);
                    }
                    for (Reference ref : insn.getReferencesFrom()) {
                        long target = ref.getToAddress().getOffset();
                        if (entries.contains(target)) out.printf("REF %s %s%n", hex(start), hex(target));
                    }
                }
            }
        }
        println("DumpCFG: wrote sites/refs to " + args[0]);
    }
}
