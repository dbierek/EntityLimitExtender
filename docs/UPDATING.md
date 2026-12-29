# Updating the mod for a new version of the game

Most game updates need no change to the mod. To check a new version, run `CheckGame` on the new executable. Build the project to get it (`_build/x64-Release/CheckGame.exe`), or download the `CheckGame` artifact of a [Build workflow run](https://github.com/dbierek/EntityLimitExtender/actions/workflows/build.yml). It is not in the releases. The game doesn't have to be running:

```
CheckGame "C:\Games\HITMAN 3\Retail\HITMAN3.exe"
```

If it prints `SUPPORTED`, the mod works with that version as far as can be told without the game. For version 3.300.1.0 on Steam it prints:

```
SUPPORTED: 435 places to patch.
  Capacity:            400000
  Count offset:        0x30d400
  Load table size:     0x30d430
  Save table size:     0x30d4b0
  SerializeReferences: 0x13e4260
  Places by value:
    0x61a80: 1
    0x30d400: 282
    0x30d408: 6
    0x30d40c: 2
    0x30d410: 6
    0x30d418: 6
    0x30d420: 6
    0x30d428: 5
    0x30d430: 4
    0x30d434: 1
    0x30d438: 2
    0x30d440: 2
    0x30d448: 2
    0x30d450: 3
    0x30d480: 106
    0x30d4b0: 1
```

A different number of places is normal, because it depends on what the compiler inlined. An older version had 419. To list all of them, add `--list`: it prints the address of each patched value, relative to the image base, and the value.

Then test it in the game. Save, check that the console has a `This save uses ...` line, and load the save.

## How it works

Saving and loading each allocate a table like this on the heap:

```cpp
struct SaveEntityRefTable {
    ZEntityRef m_aEntries[400000];
    uint32 m_nCount;               // 0x30D400
    // Hash maps and locks from 0x30D408
};                                 // Saving: 0x30D4B0 bytes. Loading: 0x30D430 bytes.
```

Adding an entry is one small function, but the compiler inlined it in over a hundred places. There is no check for a full table in any of them. With more room for entries, every member after them moves by the same distance, so the mod changes:

- the offset of every access to those members,
- the sizes of the two allocations and of the two `memset`s that clear the entries,
- the number of entries that a loop initializes.

`src/PatchPlanner.cpp` finds them. It has no dependency on the SDK or a running game. It reads the executable from disk, so hooks of other mods in memory don't matter, and:

1. Finds `AddReference` with a byte pattern. The offset of the count in it gives the capacity.
2. Finds `SerializeReferences` with a byte pattern. The mod hooks it to report usage. It must use the same offset of the count.
3. Scans the code for 32-bit values from the offset of the count up to `0x400` past it, disassembles the functions that have them, and keeps those that are an operand of an instruction.
4. Reads the table sizes from the two allocations, and the capacity from the functions that use the table.
5. Checks that nothing is unfamiliar. Missing one place would corrupt memory, so any doubt is an error.

`src/EntityLimitExtender.cpp` then compares all of the instructions with those in memory, and only if every one matches, patches them before the engine starts.

## Versions of ZHMModSDK

One DLL works with v4.2.1 of the SDK and with its later `master` branch, which exports ImGui instead of having every mod link its own copy. `src/Gui.cpp` uses the SDK's ImGui functions if there are any, and the mod's own copy otherwise. To use another ImGui function in the mod, add it there, and don't call the `ImGui` namespace directly, because that crashes on `master` when the menu opens.

If the SDK changes one of those functions, the mod still raises the limit, but logs a warning and has no menu.

## When it prints NOT SUPPORTED

The message says which step failed.

| Message | What to do |
|---------|------------|
| `could not find the AddReference pattern` | Look at the functions with the most uses of the value `0x30D400` in a disassembler. `AddReference` is the small one that takes a lock, writes a reference to `[table + count * 8]`, increments the count and updates a hash map. Update `c_AddReferencePattern`. If the value `0x30D400` is gone, the game's own capacity changed: search for another member the same way. The mod itself doesn't assume a capacity. |
| `could not find the SerializeReferences pattern` | It is called by the save system's update when a save's entities were all written. It gets the table from the save job, reads the count and loops over the entries. Update `c_SerializeReferencesPattern`. |
| `found more than one match for the ... pattern` | Make the pattern longer. |
| `the ... function does not use the table as expected` | The pattern matched other code, or the constants for the positions in the pattern (`c_AddReference...`, `c_Serialize...`) don't fit it. |
| `possible table access at ... is not in a known function`, `could not disassemble ...` | Look at the address. If it is data that happens to look like an offset, make the scan skip it. |
| `unfamiliar use of the table at ...` | Look at the instruction. If it depends on the size of the entries, handle it in `FindSites`. |
| `expected 2 table allocations ...` | The game allocates or clears the table in another way. Find the allocations with `0x30D430` and `0x30D4B0`, or the new sizes, and see what changed. |
| `access past the end of the table at ...` | Either the table grew or the value belongs to something else. Check which, before changing `c_MaxTrailingSize`. |

When you change the planner, run it on an older version of the game too, if you have one, to check that it still works there.
