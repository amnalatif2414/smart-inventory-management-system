# Smart Inventory Management System

IU course DLBMINPAPCC01_E — Project: General Programming with C/C++, Task 3.
Author: Amna Latif (9211652). Version 1.1.0 (finalization phase).

## 1. Project Overview

A C++17 command-line application for managing inventory in a small retail shop.
It maintains products, suppliers and a stock transaction history, generates stock
reports, and stores everything in three CSV files so the data survives a restart.

Single-user, no graphical interface, no database and no external libraries.

## 2. Features

- **Products** — add, edit (Enter keeps a value), remove, search by ID or name,
  sort by name, quantity or ID
- **Suppliers** — add, list, edit and remove; a product can only link to a supplier
  that exists, and a supplier still linked to a product cannot be removed
- **Stock transactions** — stock-in and stock-out with a full history and running balance
- **Reports** — current stock with units and total value; low-stock items with the
  supplier and contact to reorder from
- **Undo** — reverses the last change (up to 20 steps), including a mistyped movement
  or a removed product
- **Validation** — rejects duplicate IDs, invalid IDs, blank names, impossible dates,
  negative or non-numeric values, and stock that would go negative or overflow
- **Persistence** — CSV files loaded at start-up and **saved automatically after every
  change**; all three files are replaced together only after all three were written

## 3. Requirements

- A C++ compiler supporting C++17 (MSVC 2019+, GCC 8+ or Clang 7+)
- CMake 3.16 or later

Nothing else — the project uses only the C++ standard library.

## 4. Build

Run from the repository root.

**Windows** (Developer Command Prompt for Visual Studio, or any shell with CMake)

```bat
cmake -S . -B build
cmake --build build --config Release
```

**Linux / macOS**

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

Optional, GCC/Clang only: `-DENABLE_ASAN=ON` builds with AddressSanitizer and
UndefinedBehaviorSanitizer.

## 5. Run

```bash
# Windows
build\Release\inventory.exe data

# Linux / macOS
./build/inventory data
```

The optional argument is the **data directory** that holds `products.csv`,
`suppliers.csv` and `transactions.csv`. Passing `data` starts from the bundled sample
data (6 products, 3 suppliers, 9 transactions). Without an argument the current working
directory is used; a missing directory is created and missing files start empty.

To keep the sample data pristine, copy it first and run on the copy:

```bash
cp -r data mydata && ./build/inventory mydata        # Windows: xcopy data mydata\ && build\Release\inventory.exe mydata
```

`inventory --help` prints the usage.

### Menu

| No. | Action | No. | Action |
|---|---|---|---|
| 1 | List all products | 10 | Add supplier |
| 2 | Add product | 11 | Save now |
| 3 | Edit product | 12 | Search |
| 4 | Remove product (and its transactions) | 13 | Sort |
| 5 | Record stock-IN | 14 | List suppliers |
| 6 | Record stock-OUT | 15 | Edit supplier |
| 7 | Stock report | 16 | Remove supplier |
| 8 | Low-stock report | 17 | Undo last change |
| 9 | Transaction history | 0 | Save and exit |

Options 0–13 keep the numbers shown in the Phase 2 presentation; 14–17 are new.

## 6. Install (optional)

```bash
cmake --install build --prefix ./dist          # Windows: add  --config Release
./dist/bin/inventory ./dist/data
```

This copies the program to `dist/bin` and the sample data to `dist/data`.

## 7. Testing

```bash
ctest --test-dir build -C Release --output-on-failure
```

Or run the test executable directly:

```bash
./build/inventory_tests           # Windows:  build\Release\inventory_tests.exe
```

Expected result:

```
ALL TESTS PASSED  (442 checks, 19 test groups)
```

Groups 1–10 come from Phase 2 (operations, stock rules, search/sort, reports,
quoting, missing and malformed files, persistence across a restart). Groups 11–19 were
added in Phase 3: exact save/load round trips, loader hardening, log consistency,
referential integrity, undo, field validation, transaction IDs, sort order and save
safety. The executable exits non-zero if any check fails. The suite is clean under
AddressSanitizer and UndefinedBehaviorSanitizer and builds without warnings under
MSVC `/W4` and GCC/Clang `-Wall -Wextra -Wpedantic`.

## 8. Application Architecture

Three layers, each in its own header and source file:

| Layer | Files | Responsibility |
|---|---|---|
| Interface | `console_ui.cpp`, `main.cpp` | Menu, input validation, auto-save after changes |
| Logic | `inventory.cpp` | Owns the records, enforces the rules, undo |
| Data | `types.hpp`, `csv_storage.cpp` | Record types, field validation, CSV persistence |

```text
include/inventory/    public headers (the documented API)
src/                  implementation
tests/                automated test suite
docs/CODEBOOK.md      data dictionary, file format and public API
data/                 sample CSV data
CHANGELOG.md          every change made in the finalization phase, with reasons
```

`inventory_core` (data + logic layers) is built as a static library; the program and the
test executable both link against it.

Records are held by value in `std::vector` containers, with an `unordered_map` from ID
to position for O(1) lookup. Entities reference each other by ID rather than by pointer,
so the relationships survive being written to disk and read back. There is no
`new`/`delete` anywhere: all memory is managed by RAII.

## 9. Business Rules

- **Stock can never go negative** — a stock-out larger than the quantity on hand is refused
- **Quantities change only through a recorded transaction**, so the log always explains the stock level
- **Referential integrity** — a product links only to an existing supplier; a linked
  supplier cannot be removed; removing a product also removes its transactions
- **Duplicate product or supplier IDs are rejected**, on input and when loading
- **Non-numeric or out-of-range input is re-prompted**, not accepted
- **A missing CSV file** gives an empty collection and a warning rather than a crash
- **A malformed row** is skipped and reported with its line number; the good rows are kept
- **The stored quantity is checked against the transaction log** at start-up and a
  difference is reported
- **Saving is all-or-nothing** — three temporary files are written first and only then
  renamed over the originals; a failed write leaves the existing files untouched
- **Closing the input** (Ctrl+Z / Ctrl+D) saves and exits instead of hanging
