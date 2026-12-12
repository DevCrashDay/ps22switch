#pragma once

// Static IOP recompiler dispatch (Phase 2 M3.2): generated modules (recomp/ioprecomp, one .cpp per recorded
// IRX image, bodies in namespace gen_iop) register a descriptor here. A module activates only when the game
// links it at the recorded base with the recorded size and the FNV-1a hash of the relocated RAM image
// matches; anything else (relocation shift, tampered bytes, unsupported instruction) falls back to the
// interpreter in cpu.cpp and increments iop::interpreted_calls().

#include "iop.hpp"

#include <cstdint>

namespace ps2::iop {

// Runs compiled code with the interpreter's budget contract: returns true when the slice was consumed
// (budget exhausted or pc left the module; c.pc/c.npc hold the resume point), false to resume the
// interpreter at c.pc (an instruction the lifter does not cover, e.g. a non-RAM access or a syscall).
using IopCompiledFn = bool (*)(Cpu &c, std::int64_t &budget);

struct IopCompiledModule {
    const char *name = "";
    std::uint32_t base = 0;          // recorded load address the code was lifted at
    std::uint32_t size = 0;          // RAM image size in bytes
    std::uint32_t entry_offset = 0;  // module entry point, as an offset from base
    std::uint64_t ram_hash = 0;      // FNV-1a64 of the RAM image at base..base+size
    IopCompiledFn fn = nullptr;
};

void register_ioprecomp(const IopCompiledModule *modules, std::size_t count);
// The generated table's registrar is the global ::register_generated_ioprecomp (weak no-op in
// ioprecomp.cpp, like register_generated_vu; a game's generated ioprecomp_table.cpp provides the
// strong definition). The host calls it after register_generated_vu().
// Hash the RAM image [base, base+size) exactly as activation does (mirrors, phys masked).
std::uint64_t iop_ram_hash(std::uint32_t base, std::uint32_t size);
// Called from link_module after relocation: activates the pending module matching name/base/size/hash.
// Returns true when a compiled module was activated.
bool ioprecomp_on_module_linked(const std::string &module_name, std::uint32_t base, std::uint32_t size);
// execute() entry guard: 1 = compiled code consumed the slice, 0 = run the interpreter (counted in
// interpreted_calls() only when an active module matched and had to hand back or failed verification).
int try_ioprecomp(Cpu &c, std::int64_t &budget);
std::uint64_t iop_compiled_calls();
std::uint64_t iop_interpreted_calls();  // Phase 2 M3.2 fallback telemetry
std::uint64_t interpreted_calls();      // alias: the Phase 2 telemetry name
std::uint64_t compiled_calls();
std::uint64_t ioprecomp_rejected();  // activations refused (base/size/hash/name mismatch at link time)

}
