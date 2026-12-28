#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

/**
 * Finds everything in the game's code that depends on the size of the save entity reference table.
 *
 * Saving and loading each allocate one of these on the heap:
 *
 *     struct SaveEntityRefTable {
 *         ZEntityRef m_aEntries[400000]; // Capacity
 *         uint32 m_nCount;               // CountOffset (Capacity * 8)
 *         ...                            // Hash maps and locks
 *     };                                 // SaveTableSize, or the smaller LoadTableSize
 *
 * Growing m_aEntries moves every member after it, and the compiler inlined accesses to those members all over the game.
 *
 * Nothing here is tied to an address or to a game version. The layout is derived from the code, and the code is read
 * from the executable on disk, so hooks that other mods installed in memory can't get in the way.
 *
 * This has no dependency on the mod SDK, so the CheckGame tool can run it without the game.
 */
namespace PatchPlanner {
    struct Layout {
        uint32_t Capacity = 0;
        uint32_t CountOffset = 0;
        uint32_t LoadTableSize = 0;
        uint32_t SaveTableSize = 0;
    };

    enum class SiteKind {
        /** The offset of a member after the entries, or a size that includes them. Grows by the size of the new entries. */
        Offset,
        /** The number of entries. */
        Capacity,
    };

    struct Site {
        /** Address of the 32-bit value to patch, relative to the image base. */
        uint32_t Rva = 0;
        uint32_t Value = 0;
        SiteKind Kind = SiteKind::Offset;
        uint32_t InstructionRva = 0;
        /** The whole instruction, to compare against what is in memory. */
        std::vector<uint8_t> Instruction;
    };

    /** The function that writes the collected references to a save, by which point the count is final. */
    struct SerializeReferences {
        uint32_t Rva = 0;
        /** Offset of the save job in the save system. */
        uint32_t JobOffset = 0;
        /** Offset of the table in the save job. */
        uint32_t TableOffset = 0;
    };

    struct Plan {
        Layout TableLayout;
        std::vector<Site> Sites;
        SerializeReferences Serialize;
    };

    /** The value a site needs for a table with the given capacity. */
    uint32_t PatchedValue(const Site& p_Site, const Layout& p_Layout, uint32_t p_Capacity);

    /** The number of sites for each value, for reporting. */
    std::map<uint32_t, size_t> CountByValue(const Plan& p_Plan);

    std::expected<Plan, std::string> CreatePlan(const std::filesystem::path& p_Executable);
}
