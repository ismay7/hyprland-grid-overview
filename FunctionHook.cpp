#include "FunctionHook.hpp"

#if defined(__aarch64__)

// aarch64 function hooks.
//
// The source function's first instruction is replaced with a single `B` to a
// trampoline that sits within branch range (±128 MiB) of it:
//
//   island:    LDR  X17, =destination      ; the patched B lands here
//              BR   X17
//   original:  <first instruction, relocated>  ; m_original points here
//              B    source + 4
//              <literal pool>
//
// Patching a single instruction matters: Hyprland functions may branch back
// into their first few instructions (CHyprOpenGLImpl::renderRect loops back to
// +8), so a longer patch would corrupt them. One aligned 4-byte store is also
// atomic, and direct branches need no BTI landing pads in Hyprland's code.
//
// X17 (IP1) is free to clobber at function entry: AAPCS64 lets veneers and
// PLT stubs overwrite it between a call and the callee's first instruction.

#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace PluginHook {
namespace {

constexpr uint32_t REG_SCRATCH = 17;
constexpr uint32_t INSN_BR_X17 = 0xD61F0000 | (REG_SCRATCH << 5);
constexpr uint32_t INSN_BLR_X17 = 0xD63F0000 | (REG_SCRATCH << 5);
constexpr size_t   SLOT_SIZE = 96;
// Direct B reaches ±128 MiB. Keep a margin so every instruction in a slot is in range.
constexpr int64_t  NEAR_RANGE = (int64_t{1} << 27) - (int64_t{1} << 20);

size_t pageSize() {
    static const size_t SIZE = [] {
        const long size = sysconf(_SC_PAGESIZE);
        return size > 0 ? static_cast<size_t>(size) : size_t{4096};
    }();
    return SIZE;
}

int64_t sext(uint64_t value, unsigned bits) {
    return static_cast<int64_t>(value << (64 - bits)) >> (64 - bits);
}

bool fitsBranch(uintptr_t from, uintptr_t to) {
    const int64_t offset = static_cast<int64_t>(to) - static_cast<int64_t>(from);
    return offset >= -(int64_t{1} << 27) && offset < (int64_t{1} << 27) && offset % 4 == 0;
}

uint32_t encodeBranch(uintptr_t from, uintptr_t to) {
    const int64_t offset = static_cast<int64_t>(to) - static_cast<int64_t>(from);
    return 0x14000000 | (static_cast<uint32_t>(offset >> 2) & 0x03FFFFFF);
}

// --- trampoline memory -------------------------------------------------------

struct SPage {
    uintptr_t addr = 0;
    size_t    used = 0;
};

std::vector<SPage>& pages() {
    static std::vector<SPage> PAGES;
    return PAGES;
}

std::vector<std::pair<uintptr_t, uintptr_t>> mappedRanges() {
    std::vector<std::pair<uintptr_t, uintptr_t>> ranges;
    std::ifstream                                maps("/proc/self/maps");
    std::string                                  line;
    while (std::getline(maps, line)) {
        const auto dash = line.find('-');
        const auto space = line.find(' ');
        if (dash == std::string::npos || space == std::string::npos || space < dash)
            continue;
        try {
            ranges.emplace_back(std::stoull(line.substr(0, dash), nullptr, 16), std::stoull(line.substr(dash + 1, space - dash - 1), nullptr, 16));
        } catch (...) {
            continue;
        }
    }
    std::ranges::sort(ranges);
    return ranges;
}

// Maps one page of unused address space within NEAR_RANGE of `near`.
std::optional<uintptr_t> mapPageNear(uintptr_t near) {
    const uintptr_t SIZE = pageSize();
    const uintptr_t LOW  = near > static_cast<uintptr_t>(NEAR_RANGE) + SIZE ? (near - NEAR_RANGE + SIZE - 1) & ~(SIZE - 1) : SIZE * 16;
    const uintptr_t HIGH = (near + NEAR_RANGE - SIZE) & ~(SIZE - 1); // last acceptable page start

    // Collect the free page closest to `near` in every gap between mappings.
    std::vector<uintptr_t> candidates;
    uintptr_t              gapStart = SIZE * 16;
    auto                   ranges   = mappedRanges();
    ranges.emplace_back(uintptr_t{1} << 47, uintptr_t{1} << 47);
    for (const auto& [start, end] : ranges) {
        const uintptr_t first = std::max((gapStart + SIZE - 1) & ~(SIZE - 1), LOW);
        const uintptr_t last  = start >= SIZE ? std::min((start - SIZE) & ~(SIZE - 1), HIGH) : 0;
        if (first <= last && start > gapStart)
            candidates.push_back(std::clamp(near & ~(SIZE - 1), first, last));
        gapStart = std::max(gapStart, end);
    }

    std::ranges::sort(candidates, {}, [near](uintptr_t addr) { return addr > near ? addr - near : near - addr; });

    for (const auto hint : candidates) {
        void* mapped = mmap(reinterpret_cast<void*>(hint), SIZE, PROT_READ | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        if (mapped == MAP_FAILED)
            continue;
        if (reinterpret_cast<uintptr_t>(mapped) == hint)
            return hint;
        munmap(mapped, SIZE); // kernel without MAP_FIXED_NOREPLACE placed it elsewhere
    }
    return std::nullopt;
}

bool pageNear(const SPage& page, uintptr_t near) {
    const auto distance = [near](uintptr_t addr) { return addr > near ? addr - near : near - addr; };
    return distance(page.addr) < static_cast<uintptr_t>(NEAR_RANGE) && distance(page.addr + pageSize()) < static_cast<uintptr_t>(NEAR_RANGE);
}

std::optional<uintptr_t> allocateSlot(uintptr_t near) {
    for (auto& page : pages()) {
        if (page.used + SLOT_SIZE <= pageSize() && pageNear(page, near)) {
            const uintptr_t slot = page.addr + page.used;
            page.used += SLOT_SIZE;
            return slot;
        }
    }

    const auto addr = mapPageNear(near);
    if (!addr)
        return std::nullopt;
    pages().push_back({.addr = *addr, .used = SLOT_SIZE});
    return *addr;
}

bool writeSlot(uintptr_t slot, const std::vector<uint8_t>& bytes) {
    const uintptr_t page = slot & ~(pageSize() - 1);
    if (mprotect(reinterpret_cast<void*>(page), pageSize(), PROT_READ | PROT_WRITE) != 0)
        return false;
    std::memcpy(reinterpret_cast<void*>(slot), bytes.data(), bytes.size());
    mprotect(reinterpret_cast<void*>(page), pageSize(), PROT_READ | PROT_EXEC);
    __builtin___clear_cache(reinterpret_cast<char*>(slot), reinterpret_cast<char*>(slot + bytes.size()));
    return true;
}

bool writeInstruction(uintptr_t at, uint32_t instruction) {
    const uintptr_t page = at & ~(pageSize() - 1);
    if (mprotect(reinterpret_cast<void*>(page), pageSize(), PROT_READ | PROT_WRITE | PROT_EXEC) != 0)
        return false;
    __atomic_store_n(reinterpret_cast<uint32_t*>(at), instruction, __ATOMIC_RELEASE);
    mprotect(reinterpret_cast<void*>(page), pageSize(), PROT_READ | PROT_EXEC);
    __builtin___clear_cache(reinterpret_cast<char*>(at), reinterpret_cast<char*>(at + 4));
    return true;
}

// --- code generation ---------------------------------------------------------

class CEmitter {
  public:
    size_t size() const {
        return m_code.size();
    }

    void emit(uint32_t instruction) {
        m_code.push_back(instruction);
    }

    // LDR Xreg, =value
    void loadLiteral(uint32_t reg, uint64_t value) {
        m_literalFixups.emplace_back(m_code.size(), m_literals.size());
        m_literals.push_back(value);
        emit(0x58000000 | reg);
    }

    // B target, resolved once the trampoline's address is known.
    void branchTo(uintptr_t target) {
        m_branchFixups.emplace_back(m_code.size(), target);
        emit(0x14000000);
    }

    std::optional<std::vector<uint8_t>> assemble(uintptr_t base) {
        auto         code         = m_code;
        const size_t literalStart = (code.size() * 4 + 7) & ~size_t{7};

        for (const auto& [index, literal] : m_literalFixups) {
            const int64_t offset = static_cast<int64_t>(literalStart + literal * 8) - static_cast<int64_t>(index * 4);
            code[index] |= (static_cast<uint32_t>(offset >> 2) & 0x7FFFF) << 5;
        }
        for (const auto& [index, target] : m_branchFixups) {
            const uintptr_t at = base + index * 4;
            if (!fitsBranch(at, target))
                return std::nullopt;
            code[index] = encodeBranch(at, target);
        }

        std::vector<uint8_t> bytes(literalStart + m_literals.size() * 8, 0);
        std::memcpy(bytes.data(), code.data(), code.size() * 4);
        if (code.size() * 4 < literalStart) {
            const uint32_t nop = 0xD503201F;
            std::memcpy(bytes.data() + code.size() * 4, &nop, 4);
        }
        std::memcpy(bytes.data() + literalStart, m_literals.data(), m_literals.size() * 8);
        return bytes;
    }

  private:
    std::vector<uint32_t>                    m_code;
    std::vector<uint64_t>                    m_literals;
    std::vector<std::pair<size_t, size_t>>   m_literalFixups;
    std::vector<std::pair<size_t, uintptr_t>> m_branchFixups;
};

// Conditional branch that skips over a following unconditional jump to `target`:
//   <cond> +8 ; B +12 ; LDR X17, =target ; BR X17
void emitConditional(CEmitter& out, uint32_t conditionalWithOffset2, uint64_t target) {
    out.emit(conditionalWithOffset2);
    out.emit(0x14000003);
    out.loadLiteral(REG_SCRATCH, target);
    out.emit(INSN_BR_X17);
}

// Re-encodes one instruction so it behaves the same when run from the trampoline.
bool relocate(uint32_t insn, uintptr_t pc, CEmitter& out) {
    const uint32_t rd = insn & 0x1F;

    if ((insn & 0x7C000000) == 0x14000000) { // B / BL
        const uint64_t target = pc + sext(insn & 0x03FFFFFF, 26) * 4;
        out.loadLiteral(REG_SCRATCH, target);
        out.emit((insn & 0x80000000) ? INSN_BLR_X17 : INSN_BR_X17);
        return true;
    }

    if ((insn & 0xFF000010) == 0x54000000) { // B.cond
        const uint64_t target = pc + sext((insn >> 5) & 0x7FFFF, 19) * 4;
        emitConditional(out, (insn & ~(0x7FFFFu << 5)) | (2u << 5), target);
        return true;
    }

    if ((insn & 0x7E000000) == 0x34000000) { // CBZ / CBNZ
        const uint64_t target = pc + sext((insn >> 5) & 0x7FFFF, 19) * 4;
        emitConditional(out, (insn & ~(0x7FFFFu << 5)) | (2u << 5), target);
        return true;
    }

    if ((insn & 0x7E000000) == 0x36000000) { // TBZ / TBNZ
        const uint64_t target = pc + sext((insn >> 5) & 0x3FFF, 14) * 4;
        emitConditional(out, (insn & ~(0x3FFFu << 5)) | (2u << 5), target);
        return true;
    }

    if ((insn & 0x1F000000) == 0x10000000) { // ADR / ADRP
        const int64_t imm = sext((((insn >> 5) & 0x7FFFF) << 2) | ((insn >> 29) & 0x3), 21);
        const uint64_t value = (insn & 0x80000000) ? (pc & ~uint64_t{0xFFF}) + (imm << 12) : pc + imm;
        out.loadLiteral(rd, value);
        return true;
    }

    if ((insn & 0x3B000000) == 0x18000000) { // LDR (literal), LDRSW (literal), PRFM (literal)
        const uint64_t address = pc + sext((insn >> 5) & 0x7FFFF, 19) * 4;
        const uint32_t opc     = insn >> 30;
        const bool     simd    = insn & (1u << 26);

        if (!simd) {
            static constexpr uint32_t LOADS[] = {
                0xB9400000, // LDR Wt, [Xn]
                0xF9400000, // LDR Xt, [Xn]
                0xB9800000, // LDRSW Xt, [Xn]
            };
            if (opc == 3)
                return true; // PRFM: a hint, safe to drop
            out.loadLiteral(rd, address);
            out.emit(LOADS[opc] | (rd << 5) | rd);
            return true;
        }

        static constexpr uint32_t SIMD_LOADS[] = {
            0xBD400000, // LDR St, [Xn]
            0xFD400000, // LDR Dt, [Xn]
            0x3DC00000, // LDR Qt, [Xn]
        };
        if (opc == 3)
            return false;
        out.loadLiteral(REG_SCRATCH, address);
        out.emit(SIMD_LOADS[opc] | (REG_SCRATCH << 5) | rd);
        return true;
    }

    // Everything else in A64 is position-independent.
    out.emit(insn);
    return true;
}

std::vector<std::unique_ptr<CHook>>& hooks() {
    static std::vector<std::unique_ptr<CHook>> HOOKS;
    return HOOKS;
}

std::unordered_set<uintptr_t>& activeSources() {
    static std::unordered_set<uintptr_t> ACTIVE;
    return ACTIVE;
}

} // namespace

CHook::CHook(void* source, void* destination) : m_source(source), m_destination(destination) {}

CHook::~CHook() {
    unhook();
}

bool CHook::prepare() {
    if (m_prepared)
        return true;

    const auto source = reinterpret_cast<uintptr_t>(m_source);
    if (!m_source || !m_destination || source % 4 != 0)
        return false;

    const uint32_t instruction = *reinterpret_cast<const uint32_t*>(source);

    const auto     slot = allocateSlot(source);
    if (!slot)
        return false;

    CEmitter code;
    code.loadLiteral(REG_SCRATCH, reinterpret_cast<uintptr_t>(m_destination));
    code.emit(INSN_BR_X17);
    const size_t originalStart = code.size();
    if (!relocate(instruction, source, code))
        return false;
    code.branchTo(source + 4);

    const auto bytes = code.assemble(*slot);
    if (!bytes || bytes->size() > SLOT_SIZE || !fitsBranch(source, *slot) || !writeSlot(*slot, *bytes))
        return false;

    m_trampoline          = reinterpret_cast<void*>(*slot);
    m_original            = reinterpret_cast<void*>(*slot + originalStart * 4);
    m_originalInstruction = instruction;
    m_patchInstruction    = encodeBranch(source, *slot);
    m_prepared            = true;
    return true;
}

bool CHook::hook() {
    const auto source = reinterpret_cast<uintptr_t>(m_source);
    if (m_active || activeSources().contains(source) || !prepare())
        return false;

    // Someone else changed the function since we copied its first instruction.
    if (*reinterpret_cast<const uint32_t*>(source) != m_originalInstruction)
        return false;

    if (!writeInstruction(source, m_patchInstruction))
        return false;

    activeSources().insert(source);
    m_active = true;
    return true;
}

bool CHook::unhook() {
    if (!m_active)
        return false;

    const auto source = reinterpret_cast<uintptr_t>(m_source);
    if (!writeInstruction(source, m_originalInstruction))
        return false;

    activeSources().erase(source);
    m_active = false;
    return true;
}

CHook* create(HANDLE, void* source, void* destination) {
    return hooks().emplace_back(std::make_unique<CHook>(source, destination)).get();
}

bool remove(HANDLE, CHook* hook) {
    auto& all = hooks();
    const auto it = std::ranges::find_if(all, [hook](const auto& owned) { return owned.get() == hook; });
    if (it == all.end())
        return false;
    all.erase(it); // the destructor unhooks
    return true;
}

void removeAll() {
    hooks().clear();
    for (const auto& page : pages())
        munmap(reinterpret_cast<void*>(page.addr), pageSize());
    pages().clear();
}

} // namespace PluginHook

#endif
