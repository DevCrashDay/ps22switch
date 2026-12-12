// DecompileCandidates: list small leaf functions with backward branches (loop shapes) for manual
// CRT identification (memcpy/memset/memmove candidates in stripped retail ELFs, where no FLIRT
// signatures are available). Analysis aid only (Phase 2 review follow-up, 2026-12-12): prints
// candidates sorted by size with decompiled C so a human/agent can recognize the routines.
// Usage (headless): -postScript DecompileCandidates.java <out.txt> [maxSizeHex] [maxResults]
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;

import java.io.File;
import java.io.FileWriter;
import java.io.PrintWriter;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;

public class DecompileCandidates extends GhidraScript {

    private static String hex(long v) { return String.format("%08x", v & 0xFFFFFFFFL); }

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 1) throw new IllegalArgumentException("usage: DecompileCandidates.java <out.txt> [maxSizeHex] [maxResults]");
        long maxSize = args.length > 1 ? Long.parseLong(args[1], 16) : 0x200L;
        int maxResults = args.length > 2 ? Integer.parseInt(args[2]) : 30;

        List<Function> cands = new ArrayList<>();
        FunctionIterator it = currentProgram.getFunctionManager().getFunctions(true);
        while (it.hasNext() && !monitor.isCancelled()) {
            Function fn = it.next();
            long size = fn.getBody() != null ? fn.getBody().getNumAddresses() : 0;
            if (size == 0 || size > maxSize) continue;
            if (!fn.getCalledFunctions(monitor).isEmpty()) continue;  // leaf only
            boolean loop = false;
            InstructionIterator ins = currentProgram.getListing().getInstructions(fn.getBody(), true);
            while (ins.hasNext() && !loop) {
                Instruction in = ins.next();
                if (in != null && in.getFlows() != null)
                    for (Address t : in.getFlows())
                        if (t.getOffset() < in.getAddress().getOffset()) loop = true;
            }
            if (loop) cands.add(fn);
        }
        cands.sort(Comparator.comparingLong(f -> f.getBody().getNumAddresses()));

        DecompInterface decomp = new DecompInterface();
        decomp.openProgram(currentProgram);
        try (PrintWriter out = new PrintWriter(new FileWriter(new File(args[0])))) {
            out.printf("// %d leaf-loop candidates (size <= %x)%n", cands.size(), maxSize);
            int shown = 0;
            for (Function fn : cands) {
                if (shown++ >= maxResults) break;
                long start = fn.getEntryPoint().getOffset();
                long size = fn.getBody().getNumAddresses();
                out.printf("\n=== %s %s size=%x called_by=%d%n", hex(start), fn.getName(), size,
                        fn.getCallingFunctions(monitor).size());
                DecompileResults res = decomp.decompileFunction(fn, 60, monitor);
                if (res != null && res.getDecompiledFunction() != null) {
                    String c = res.getDecompiledFunction().getC();
                    String[] lines = c.split("\n");
                    for (int i = 0; i < Math.min(lines.length, 45); ++i) out.println(lines[i]);
                    if (lines.length > 45) out.println("// ...");
                } else {
                    out.println("// decompile failed");
                }
            }
        }
        println("DecompileCandidates: " + cands.size() + " candidates");
        decomp.dispose();
    }
}
