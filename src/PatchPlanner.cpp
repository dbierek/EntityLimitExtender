#include "PatchPlanner.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <set>
#include <span>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <Zydis/Zydis.h>

namespace {
    using namespace PatchPlanner;

    constexpr int c_Any = -1;

    // SaveEntityRefTable::Add(const ZEntityRef&), the one copy of this that isn't inlined. It gives us CountOffset.
    constexpr std::initializer_list<int> c_AddReferencePattern = {
        0x48, 0x8D, 0xB1, c_Any, c_Any, c_Any, c_Any, // lea rsi, [rcx + lock]
        0x48, 0x8B, 0xF9,                             // mov rdi, rcx
        0x48, 0x8B, 0xCE,                             // mov rcx, rsi
        0x48, 0x8B, 0xDA,                             // mov rbx, rdx
        0xFF, 0x15, c_Any, c_Any, c_Any, c_Any,       // call (takes the lock)
        0x48, 0x63, 0xAF, c_Any, c_Any, c_Any, c_Any, // movsxd rbp, dword ptr [rdi + count]
        0x48, 0x8B, 0x03,                             // mov rax, [rbx]
        0x48, 0x89, 0x04, 0xEF,                       // mov [rdi + rbp * 8], rax
        0xFF, 0x87, c_Any, c_Any, c_Any, c_Any,       // inc dword ptr [rdi + count]
    };
    constexpr size_t c_AddReferenceReadCount = 25;
    constexpr size_t c_AddReferenceIncrementCount = 38;

    // ZSaveSystem's job that writes the references of a finished table to the save.
    constexpr std::initializer_list<int> c_SerializeReferencesPattern = {
        0x48, 0x89, 0x5C, 0x24, c_Any,                // mov [rsp + x], rbx
        0x57,                                         // push rdi
        0x48, 0x83, 0xEC, c_Any,                      // sub rsp, x
        0x48, 0x8B, 0x81, c_Any, c_Any, c_Any, c_Any, // mov rax, [rcx + job]
        0x48, 0x8B, 0xB8, c_Any, c_Any, c_Any, c_Any, // mov rdi, [rax + table]
        0x48, 0x8B, 0x58, c_Any,                      // mov rbx, [rax + x]
        0x8B, 0x87, c_Any, c_Any, c_Any, c_Any,       // mov eax, [rdi + count]
        0x85, 0xC0,                                   // test eax, eax
    };
    constexpr size_t c_SerializeJobOffset = 13;
    constexpr size_t c_SerializeTableOffset = 20;
    constexpr size_t c_SerializeCount = 30;

    // How far past the entries to look for other members. The real ones take up less than 0x100 bytes.
    constexpr uint32_t c_MaxTrailingSize = 0x400;

    struct FunctionRange {
        uint32_t Begin = 0;
        uint32_t End = 0;
    };

    struct Image {
        std::vector<uint8_t> File;
        std::span<const uint8_t> Text;
        uint32_t TextRva = 0;
        std::vector<FunctionRange> Functions;

        [[nodiscard]] uint32_t Read32(const uint32_t p_Rva) const {
            uint32_t s_Value;
            std::memcpy(&s_Value, Text.data() + (p_Rva - TextRva), sizeof(s_Value));
            return s_Value;
        }

        [[nodiscard]] const FunctionRange* FindFunction(const uint32_t p_Rva) const {
            auto s_It = std::ranges::upper_bound(Functions, p_Rva, {}, &FunctionRange::Begin);

            if (s_It == Functions.begin())
                return nullptr;

            --s_It;
            return p_Rva < s_It->End ? &*s_It : nullptr;
        }
    };

    template <typename T>
    const T* StructAt(const std::vector<uint8_t>& p_File, const size_t p_Offset) {
        if (p_Offset > p_File.size() || p_File.size() - p_Offset < sizeof(T))
            return nullptr;

        return reinterpret_cast<const T*>(p_File.data() + p_Offset);
    }

    std::expected<Image, std::string> LoadImageFile(const std::filesystem::path& p_Path) {
        Image s_Image;

        std::ifstream s_Stream(p_Path, std::ios::binary | std::ios::ate);

        if (!s_Stream)
            return std::unexpected("could not open the game executable");

        s_Image.File.resize(static_cast<size_t>(s_Stream.tellg()));
        s_Stream.seekg(0);
        s_Stream.read(reinterpret_cast<char*>(s_Image.File.data()), static_cast<std::streamsize>(s_Image.File.size()));

        if (!s_Stream)
            return std::unexpected("could not read the game executable");

        const auto* s_Dos = StructAt<IMAGE_DOS_HEADER>(s_Image.File, 0);

        if (!s_Dos || s_Dos->e_magic != IMAGE_DOS_SIGNATURE || s_Dos->e_lfanew < 0)
            return std::unexpected("the game executable is not a valid executable");

        const size_t s_NtOffset = s_Dos->e_lfanew;
        const auto* s_Nt = StructAt<IMAGE_NT_HEADERS64>(s_Image.File, s_NtOffset);

        if (!s_Nt || s_Nt->Signature != IMAGE_NT_SIGNATURE || s_Nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64)
            return std::unexpected("the game executable is not a 64-bit executable");

        const size_t s_SectionsOffset =
            s_NtOffset + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) + s_Nt->FileHeader.SizeOfOptionalHeader;

        for (size_t i = 0; i < s_Nt->FileHeader.NumberOfSections; ++i) {
            const auto* s_Section =
                StructAt<IMAGE_SECTION_HEADER>(s_Image.File, s_SectionsOffset + i * sizeof(IMAGE_SECTION_HEADER));

            if (!s_Section)
                return std::unexpected("the game executable's section table is damaged");

            const std::string_view s_Name(
                reinterpret_cast<const char*>(s_Section->Name),
                strnlen(reinterpret_cast<const char*>(s_Section->Name), IMAGE_SIZEOF_SHORT_NAME)
            );
            const size_t s_Size = std::min(s_Section->SizeOfRawData, s_Section->Misc.VirtualSize);

            if (s_Section->PointerToRawData > s_Image.File.size() ||
                s_Image.File.size() - s_Section->PointerToRawData < s_Size)
                return std::unexpected("the game executable is truncated");

            const uint8_t* s_Data = s_Image.File.data() + s_Section->PointerToRawData;

            if (s_Name == ".text") {
                s_Image.Text = {s_Data, s_Size};
                s_Image.TextRva = s_Section->VirtualAddress;
            }
            else if (s_Name == ".pdata") {
                for (size_t j = 0; j + sizeof(RUNTIME_FUNCTION) <= s_Size; j += sizeof(RUNTIME_FUNCTION)) {
                    RUNTIME_FUNCTION s_Function;
                    std::memcpy(&s_Function, s_Data + j, sizeof(s_Function));

                    if (s_Function.BeginAddress != 0)
                        s_Image.Functions.push_back({s_Function.BeginAddress, s_Function.EndAddress});
                }
            }
        }

        if (s_Image.Text.empty() || s_Image.Functions.empty())
            return std::unexpected("the game executable has no readable code (it may be packed or encrypted)");

        // Functions outside .text can't be decoded from it.
        std::erase_if(
            s_Image.Functions, [&](const FunctionRange& p_Function) {
                return p_Function.Begin < s_Image.TextRva || p_Function.End <= p_Function.Begin ||
                    p_Function.End - s_Image.TextRva > s_Image.Text.size();
            }
        );
        std::ranges::sort(s_Image.Functions, {}, &FunctionRange::Begin);

        return s_Image;
    }

    std::expected<uint32_t, std::string> FindUnique(
        const Image& p_Image, const std::initializer_list<int> p_Pattern, const std::string_view p_Name
    ) {
        const std::vector<int> s_Pattern(p_Pattern);
        std::optional<uint32_t> s_Match;

        for (size_t i = 0; i + s_Pattern.size() <= p_Image.Text.size(); ++i) {
            const uint8_t* s_Bytes = p_Image.Text.data() + i;
            size_t j = 0;

            while (j < s_Pattern.size() && (s_Pattern[j] == c_Any || s_Pattern[j] == s_Bytes[j]))
                ++j;

            if (j != s_Pattern.size())
                continue;

            if (s_Match)
                return std::unexpected(std::format("found more than one match for the {} pattern", p_Name));

            s_Match = p_Image.TextRva + static_cast<uint32_t>(i);
        }

        if (!s_Match)
            return std::unexpected(std::format("could not find the {} pattern", p_Name));

        return *s_Match;
    }

    /** A 32-bit displacement or immediate that an instruction really has at the address of a candidate. */
    struct Field {
        uint32_t Rva = 0;
        uint32_t Value = 0;
        bool IsImmediate = false;
        ZydisMnemonic Mnemonic = ZYDIS_MNEMONIC_INVALID;
        ZydisRegister Destination = ZYDIS_REGISTER_NONE;
        uint32_t InstructionRva = 0;
        uint8_t InstructionLength = 0;
    };

    struct DecodedFunction {
        std::vector<Field> Fields;
        /** Code past this address could not be followed. */
        uint32_t DecodedEnd = 0;
    };

    DecodedFunction DecodeFields(const Image& p_Image, const ZydisDecoder& p_Decoder, const FunctionRange& p_Function) {
        DecodedFunction s_Result;
        uint32_t s_Rva = p_Function.Begin;

        while (s_Rva < p_Function.End) {
            ZydisDecodedInstruction s_Instruction;
            ZydisDecodedOperand s_Operands[ZYDIS_MAX_OPERAND_COUNT];

            if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(
                &p_Decoder, p_Image.Text.data() + (s_Rva - p_Image.TextRva), p_Function.End - s_Rva, &s_Instruction,
                s_Operands
            )))
                break;

            Field s_Field {
                .Mnemonic = s_Instruction.mnemonic,
                .InstructionRva = s_Rva,
                .InstructionLength = s_Instruction.length
            };

            if (s_Instruction.operand_count > 0 && s_Operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER)
                s_Field.Destination = s_Operands[0].reg.value;

            // Displacements relative to the instruction pointer are addresses, not member offsets.
            const bool s_Relative = (s_Instruction.attributes & ZYDIS_ATTRIB_IS_RELATIVE) != 0;

            if (!s_Relative && s_Instruction.raw.disp.size == 32) {
                s_Field.Rva = s_Rva + s_Instruction.raw.disp.offset;
                s_Field.Value = p_Image.Read32(s_Field.Rva);
                s_Field.IsImmediate = false;
                s_Result.Fields.push_back(s_Field);
            }

            if (s_Instruction.raw.imm[0].size == 32 && !s_Instruction.raw.imm[0].is_relative) {
                s_Field.Rva = s_Rva + s_Instruction.raw.imm[0].offset;
                s_Field.Value = p_Image.Read32(s_Field.Rva);
                s_Field.IsImmediate = true;
                s_Result.Fields.push_back(s_Field);
            }

            s_Rva += s_Instruction.length;
        }

        s_Result.DecodedEnd = s_Rva;
        return s_Result;
    }

    Site MakeSite(const Image& p_Image, const Field& p_Field, const SiteKind p_Kind) {
        const uint8_t* s_Instruction = p_Image.Text.data() + (p_Field.InstructionRva - p_Image.TextRva);

        return {
            .Rva = p_Field.Rva,
            .Value = p_Field.Value,
            .Kind = p_Kind,
            .InstructionRva = p_Field.InstructionRva,
            .Instruction = {s_Instruction, s_Instruction + p_Field.InstructionLength},
        };
    }

    std::expected<void, std::string> FindSites(const Image& p_Image, Plan& p_Plan) {
        Layout& s_Layout = p_Plan.TableLayout;

        // Finding the bytes of a value is cheap but proves nothing, so then decode the functions they are in.
        std::map<uint32_t, std::vector<uint32_t>> s_CandidatesByFunction;

        for (size_t i = 0; i + sizeof(uint32_t) <= p_Image.Text.size(); ++i) {
            const uint32_t s_Rva = p_Image.TextRva + static_cast<uint32_t>(i);

            if (p_Image.Read32(s_Rva) - s_Layout.CountOffset >= c_MaxTrailingSize)
                continue;

            const auto* s_Function = p_Image.FindFunction(s_Rva);

            if (!s_Function)
                return std::unexpected(std::format("possible table access at {:#x} is not in a known function", s_Rva));

            s_CandidatesByFunction[s_Function->Begin].push_back(s_Rva);
        }

        ZydisDecoder s_Decoder;

        if (!ZYAN_SUCCESS(
            ZydisDecoderInit(&s_Decoder, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64)
        ))
            return std::unexpected("could not initialize the disassembler");

        std::vector<Field> s_Offsets;
        std::vector<Field> s_Capacities;

        for (const auto& [s_Begin, s_Candidates] : s_CandidatesByFunction) {
            const auto s_Decoded = DecodeFields(p_Image, s_Decoder, *p_Image.FindFunction(s_Begin));

            if (s_Candidates.back() >= s_Decoded.DecodedEnd)
                return std::unexpected(
                    std::format("could not disassemble the possible table access at {:#x}", s_Candidates.back())
                );

            bool s_UsesTable = false;

            for (const auto& s_Field : s_Decoded.Fields) {
                if (s_Field.Value - s_Layout.CountOffset < c_MaxTrailingSize) {
                    s_Offsets.push_back(s_Field);
                    s_UsesTable = true;
                }
            }

            if (!s_UsesTable)
                continue;

            for (const auto& s_Field : s_Decoded.Fields) {
                if (s_Field.IsImmediate && s_Field.Value == s_Layout.Capacity)
                    s_Capacities.push_back(s_Field);
            }
        }

        // The sizes are the second argument of the allocator, and the entries' size is the third argument of memset.
        std::set<uint32_t> s_TableSizes;
        size_t s_Allocations = 0;
        size_t s_Clears = 0;

        for (const auto& s_Field : s_Offsets) {
            if (!s_Field.IsImmediate)
                continue;

            if (s_Field.Mnemonic == ZYDIS_MNEMONIC_MOV && s_Field.Destination == ZYDIS_REGISTER_EDX) {
                s_TableSizes.insert(s_Field.Value);
                ++s_Allocations;
            }
            else if (s_Field.Mnemonic == ZYDIS_MNEMONIC_MOV && s_Field.Destination == ZYDIS_REGISTER_R8D &&
                s_Field.Value == s_Layout.CountOffset) {
                ++s_Clears;
            }
            else if (s_Field.Mnemonic != ZYDIS_MNEMONIC_ADD) {
                return std::unexpected(
                    std::format("unfamiliar use of the table at {:#x}", s_Field.InstructionRva)
                );
            }
        }

        if (s_Allocations != 2 || s_TableSizes.size() != 2 || s_Clears != 2)
            return std::unexpected(
                std::format(
                    "expected 2 table allocations of different sizes and 2 clears, but found {} of {} sizes and {}",
                    s_Allocations, s_TableSizes.size(), s_Clears
                )
            );

        if (s_Capacities.empty())
            return std::unexpected("could not find the loop that clears the table");

        s_Layout.LoadTableSize = *s_TableSizes.begin();
        s_Layout.SaveTableSize = *s_TableSizes.rbegin();

        for (const auto& s_Field : s_Offsets) {
            // Anything past the end belongs to something else, which must not exist for us to be sure of the rest.
            if (s_Field.Value > s_Layout.SaveTableSize ||
                (s_Field.Value == s_Layout.SaveTableSize && !s_Field.IsImmediate))
                return std::unexpected(
                    std::format("access past the end of the table at {:#x}", s_Field.InstructionRva)
                );

            p_Plan.Sites.push_back(MakeSite(p_Image, s_Field, SiteKind::Offset));
        }

        for (const auto& s_Field : s_Capacities) {
            if (s_Field.Mnemonic != ZYDIS_MNEMONIC_MOV)
                return std::unexpected(
                    std::format("unfamiliar use of the table's capacity at {:#x}", s_Field.InstructionRva)
                );

            p_Plan.Sites.push_back(MakeSite(p_Image, s_Field, SiteKind::Capacity));
        }

        std::ranges::sort(p_Plan.Sites, {}, &Site::Rva);
        return {};
    }
}

uint32_t PatchPlanner::PatchedValue(const Site& p_Site, const Layout& p_Layout, const uint32_t p_Capacity) {
    if (p_Site.Kind == SiteKind::Capacity)
        return p_Capacity;

    return p_Site.Value + (p_Capacity - p_Layout.Capacity) * static_cast<uint32_t>(sizeof(uint64_t));
}

std::map<uint32_t, size_t> PatchPlanner::CountByValue(const Plan& p_Plan) {
    std::map<uint32_t, size_t> s_Counts;

    for (const auto& s_Site : p_Plan.Sites)
        ++s_Counts[s_Site.Value];

    return s_Counts;
}

std::expected<PatchPlanner::Plan, std::string> PatchPlanner::CreatePlan(const std::filesystem::path& p_Executable) {
    const auto s_Image = LoadImageFile(p_Executable);

    if (!s_Image)
        return std::unexpected(s_Image.error());

    const auto s_AddReference = FindUnique(*s_Image, c_AddReferencePattern, "AddReference");

    if (!s_AddReference)
        return std::unexpected(s_AddReference.error());

    const uint32_t s_CountOffset = s_Image->Read32(*s_AddReference + c_AddReferenceReadCount);

    if (s_CountOffset != s_Image->Read32(*s_AddReference + c_AddReferenceIncrementCount) ||
        s_CountOffset % sizeof(uint64_t) != 0)
        return std::unexpected("the AddReference function does not use the table as expected");

    Plan s_Plan;
    s_Plan.TableLayout.CountOffset = s_CountOffset;
    s_Plan.TableLayout.Capacity = s_CountOffset / static_cast<uint32_t>(sizeof(uint64_t));

    const auto s_Serialize = FindUnique(*s_Image, c_SerializeReferencesPattern, "SerializeReferences");

    if (!s_Serialize)
        return std::unexpected(s_Serialize.error());

    if (s_Image->Read32(*s_Serialize + c_SerializeCount) != s_CountOffset)
        return std::unexpected("the SerializeReferences function does not use the table as expected");

    s_Plan.Serialize = {
        .Rva = *s_Serialize,
        .JobOffset = s_Image->Read32(*s_Serialize + c_SerializeJobOffset),
        .TableOffset = s_Image->Read32(*s_Serialize + c_SerializeTableOffset),
    };

    if (auto s_Result = FindSites(*s_Image, s_Plan); !s_Result)
        return std::unexpected(s_Result.error());

    return s_Plan;
}
