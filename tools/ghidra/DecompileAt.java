// DecompileAt: decompile the functions at the given addresses (hex) to a text file, for manual
// identification of stripped routines (e.g. libc neighbors of a known memcpy in a retail ELF).
// Usage (headless): -postScript DecompileAt.java <out.txt> <addrhex> [<addrhex>...]
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;

import java.io.File;
import java.io.FileWriter;
import java.io.PrintWriter;

public class DecompileAt extends GhidraScript {

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 2) throw new IllegalArgumentException("usage: DecompileAt.java <out.txt> <addrhex>...");
        DecompInterface decomp = new DecompInterface();
        decomp.openProgram(currentProgram);
        try (PrintWriter out = new PrintWriter(new FileWriter(new File(args[0])))) {
            for (int i = 1; i < args.length; ++i) {
                long v = Long.parseLong(args[i], 16);
                Address a = currentProgram.getAddressFactory().getDefaultAddressSpace().getAddress(v);
                Function fn = currentProgram.getFunctionManager().getFunctionAt(a);
                out.printf("%n=== %08x%n", v);
                if (fn == null) {
                    out.println("// no function at this address");
                    continue;
                }
                out.printf("// %s size=%x called_by=%d%n", fn.getName(), fn.getBody().getNumAddresses(),
                        fn.getCallingFunctions(monitor).size());
                DecompileResults res = decomp.decompileFunction(fn, 60, monitor);
                if (res != null && res.getDecompiledFunction() != null) {
                    out.print(res.getDecompiledFunction().getC());
                } else {
                    out.println("// decompile failed");
                }
            }
        }
        decomp.dispose();
    }
}
