#pragma once

// Static MIPS R3000A lifter for IOP modules (Phase 2 M3.2, modeled on CastlevaniaLOI-PC's ioprecomp):
// turns a recorded RAM image of one IRX module into a C++ function with the runtime contract in
// runtime/src/iop/ioprecomp.hpp (budget in, true = slice consumed, false = interpreter resumes at c.pc).
// Coverage mirrors runtime/src/iop/cpu.cpp's decode: the arithmetic/logical/shift/multiply/divide core,
// plain-RAM loads and stores, branches with delay slots. Everything else (syscalls, HLE opcode, COP0,
// unaligned halfwords, non-RAM accesses, stores into the module itself) falls back to the interpreter at
// that instruction. jr/jalr leave the module function (the registry re-enters it at the target).

#include <cstdint>
#include <string>
#include <vector>

namespace ps2::ioprecomp {

struct Module {
    std::string name;                 // module name for the descriptor ('' = match any at this address)
    std::uint32_t base = 0;           // recorded load address the image was lifted at
    std::vector<std::uint8_t> image;  // RAM image bytes [base, base+image.size())
    std::uint32_t entry_offset = 0;   // start routine offset from base
};

struct Lifted {
    std::string function_name;   // gen_iop::<function_name>
    std::string code;            // one .cpp body (includes the registry descriptor's function)
    std::uint64_t ram_hash = 0;  // image_hash(image) == the runtime's iop_ram_hash over the same bytes
};

// FNV-1a64 exactly as runtime/src/iop/ioprecomp.cpp hashes the RAM image.
std::uint64_t image_hash(const std::uint8_t *data, std::size_t size);

// Throws std::runtime_error on a malformed image (size not a multiple of 4, entry outside).
Lifted lift_module(const Module &module);

}
