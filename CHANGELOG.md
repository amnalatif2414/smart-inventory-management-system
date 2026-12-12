# Change log — Phase 3 (finalization)

This file lists every change made to the project in the finalization phase,
**what** changed, **why**, and **where**. Version 1.0.0 is the code submitted with
Phase 2; version 1.1.0 is the final product.

Quick numbers: tests 270 → **442 checks**, 10 → **19 groups**; menu options 14 → **18**;
compiler warnings **0** (MSVC `/W4`, GCC and Clang `-Wall -Wextra -Wpedantic`, also
`-Wconversion -Wshadow`); AddressSanitizer + UBSan clean.

---

## Part A — Review of the Phase 1 and Phase 2 documents

The Phase 1 and Phase 2 PDFs were already submitted and must be handed in again
unchanged as "results from Phase 1 and Phase 2", so they were **not edited**.
Where they promised something the code did not do, the **code was fixed** so that
the documents are now true. The Phase 3 abstract explains these points.

| # | Where | What the document says | What the code did | Resolution |
|---|---|---|---|---|
| A1 | Phase 1 §4, Phase 2 slides 2 + README | "save after changes" / "saved after each change" | Saved only on exit (0) or "Save now" (11). Closing the window lost all work | **Fixed**: auto-save after every successful change (B6) |
| A2 | Phase 2 slides "Atomic save via temp file + rename" | Atomic replace | Deleted the original *before* renaming, so a crash at that moment left no file. Three files could also end up out of step | **Fixed**: all-or-nothing save (B3) |
| A3 | Phase 1 §2 "Adding **and listing** suppliers is baseline" | Suppliers can be listed | There was no menu option to list suppliers | **Fixed**: option 14 List suppliers |
| A4 | Phase 1 §2 N2 "A malformed file must not crash" / F5 persistence | Data survives a restart | Prices ≥ 1 000 000 were saved as `1.23457e+06` (precision lost); a name with a line break broke its row on reload | **Fixed**: B1, B2 |
| A5 | Phase 1 §2 F1 "non-numeric input re-prompted" | Robust input | Ctrl+Z / Ctrl+D (end of input) made every prompt loop forever | **Fixed**: B8 |
| A6 | Phase 2 slide "Future Development" items 1–4 | Undo, automatic saving, referential integrity, save three files as one unit | Not implemented | **All four implemented** (B3, B4, B5, B6) |
| A7 | Phase 2 slide "Data Model"/Phase 1 "supplier has many products" | Supplier–product link | `supplier_id` was never checked | **Fixed**: B4 |
| A8 | Phase 1 §2 optional "periodic auto-save" | A timer/thread | — | Replaced by save-after-every-change, which loses *nothing* (a timer can still lose the last interval) and needs no thread or locking. Explained in the abstract |
| A9 | Phase 2 "270 test assertions, 10 groups" | — | Correct for v1.0.0 | Now 442 / 19; README and CODEBOOK updated |

Everything else in both documents (three layers, entities, memory model,
file format, operations, toolchain) still matches the code.

---

## Part B — Code changes

### B1. Prices are saved exactly — `src/csv_storage.cpp`
- **Bug:** `out << price` uses 6 significant digits, so `1234567.89` was written as
  `1.23457e+06` and came back as `1234570`. Silent data loss.
- **Fix:** new `format_number()` writes up to 15 significant digits with the classic
  locale (always a `.` decimal point). `49.9` is still written as `49.9`.
- Loading now also rejects `nan` / `inf` prices.

### B2. CSV reading follows RFC 4180 fully — `src/csv_storage.cpp`
- **Bug:** the file was read line by line, so a quoted field containing a newline
  (which `csv_quote()` itself produces) was split into two broken rows.
- **Fix:** `read_records()` reads the whole file and keeps a quoted newline inside its
  record. A quote only opens a quoted field at the start of a field, so a single stray
  quote in a hand-edited file cannot swallow the following rows.
- New `csv_split_strict()` rejects bad quoting (stray quote, text after a closing quote,
  unclosed quote) instead of guessing.
- A UTF-8 byte-order mark (added by Excel/Notepad) is stripped; CRLF is accepted.

### B3. All-or-nothing save — `src/csv_storage.cpp`, `include/inventory/csv_storage.hpp`
- **Before:** each file was written to `.tmp`, then the original was **deleted**, then
  the temp file renamed. A crash between delete and rename lost the file; a failure on
  the second file left the first one already replaced.
- **Now:** (1) all three `.tmp` files are written; if any write fails, the temp files
  are removed and **nothing** is replaced; (2) only then each is moved over its original
  with `std::filesystem::rename`, which replaces the target in one step on Windows and
  Linux. The error message says "existing files left unchanged".

### B4. Referential integrity — `src/inventory.cpp`, `include/inventory/inventory.hpp`
- `add_product` / `edit_product` refuse a `supplier_id` that does not exist
  (new status `UnknownSupplier`). An empty supplier is still allowed.
- New `remove_supplier()` refuses while a product links to the supplier
  (new status `SupplierInUse`); the UI says how many products are linked.
- `remove_product()` now also removes that product's transactions (cascade), so
  `transactions.csv` never points at a missing product. The UI shows how many
  transactions will go and asks for confirmation; undo brings everything back.

### B5. Undo of the last change — `src/inventory.cpp`, `include/inventory/inventory.hpp`, UI option 17
- Memento pattern: before each successful change the three vectors are copied into a
  snapshot on a `std::deque` (max 20). `undo()` restores the latest one and rebuilds
  the indices. Refused operations take no snapshot. Loading clears the stack.
- The menu shows what undo would revert, e.g. `(undo available: OUT 10 x P003)`.

### B6. Auto-save after every change — `src/console_ui.cpp`
- New `after_change()` prints the result and, if the change succeeded, saves at once.
  If saving fails the change stays in memory and the user is told to use option 11.

### B7. Supplier management — `src/console_ui.cpp`, `src/inventory.cpp`
- New options: 14 List suppliers (with number of linked products), 15 Edit supplier,
  16 Remove supplier. New `edit_supplier()`, `remove_supplier()`,
  `products_of_supplier()`.
- Options 0–13 keep the numbers used in the Phase 2 slides.

### B8. Input handling — `src/console_ui.cpp`
- **Bug:** at end of input `getline` failed, `ask()` returned `""` forever and
  `ask_int`/`ask_double` looped endlessly. Now an `EndOfInput` exception ends the
  menu cleanly and the data is saved.
- Numbers are range-checked (`ask_int(prompt, lo, hi)`); prices must be finite and ≥ 0.
- All typed text is trimmed of surrounding spaces.
- Edit forms show the current value in brackets; **Enter keeps it** (before, every
  field had to be retyped). Typing `-` clears a product's supplier.
- Add product / add supplier check for a duplicate ID straight after the ID is typed,
  instead of after all fields.
- Pressing Enter on the menu just redraws it; unknown choices are echoed back.
- Fixed a wrong comment ("validation N3": N3 is reproducibility; it is F1).

### B9. Field validation — `include/inventory/types.hpp`, `src/inventory.cpp`
- New shared helpers used by both the logic layer and the loader:
  `is_valid_id()` (1–20 chars, no space/comma/quote/control char),
  `is_valid_text()` (no control characters), `is_valid_date()` (real calendar date,
  leap years), `trim()`.
- `record_transaction()` rejects an invalid date and an IN that would overflow `int`
  (new status `QuantityTooLarge`; ceiling 1 000 000 000). The overflow is checked
  *before* adding, because signed overflow is undefined behaviour in C++.
- Names must be non-blank (spaces only is rejected).

### B10. Loader hardening — `src/csv_storage.cpp`
New checks, each skipping the row with a line-numbered warning: duplicate primary keys
(first row wins), invalid IDs, empty names, negative price/min_stock, quantity out of
range, zero/negative movements, invalid dates, duplicate `tx_id`, unexpected header.
New **consistency warnings** that keep the data: a product naming an unknown supplier,
a transaction for an unknown product, and a stored quantity that differs from the net
total of its transactions (this detects the Phase 2 "crash between two files" case).
A missing `transactions.csv` is now reported like the other two files.

### B11. Unique transaction IDs — `src/inventory.cpp`
- **Bug:** the next ID was `T` + (number of transactions + 1). After rows were skipped
  on load or removed by a cascade, this could repeat an existing ID.
- **Fix:** highest existing number + 1.

### B12. Sorting and search — `src/inventory.cpp`
- Sort by name is now case-insensitive ("apple" next to "Apple"), and every sort
  breaks ties by ID so the order is always the same. New sort key: by ID.
- Search ignores surrounding spaces.

### B13. Reports — `src/console_ui.cpp`, `src/inventory.cpp`
- Stock report is dated and sorted by ID; totals use new `stock_value()` and
  `units_on_hand()` (a `long long`, so large totals cannot overflow).
- Low-stock report shows the supplier's contact; product tables mark `(low)` rows.
- Transaction history shows a running balance column.
- After a stock-OUT that reaches the minimum, the user gets a reorder hint.
- Long names are shortened with `...` so the table columns stay aligned.

### B14. Smaller code fixes
- `remove_product`: `static_cast<long>` → `std::ptrdiff_t` (`long` is 32-bit on Windows).
- `main.cpp`: fixed indentation; optional **data-directory argument**
  (`inventory data`), created if missing; `--help`.

### B15. Build — `CMakeLists.txt`, `.gitignore`
- Version 1.0.0 → 1.1.0. New `install()` rules: `cmake --install build --prefix dist`
  copies the program and the sample data.
- `.gitignore`: removed duplicated lines, added `.vs/` and `*.csv.tmp`.

---

## Part C — Tests — `tests/test_inventory.cpp`

- Groups 1–10 kept. Because a product may now only name an existing supplier, groups
  2–6 start from a helper `with_supplier()` that adds supplier `S001` first. Group 3
  additionally checks the cascade.
- New groups 11–19: round trip, loader hardening, log consistency, referential
  integrity, undo, field validation, transaction IDs, sort order, save safety.
- Result: `ALL TESTS PASSED (442 checks, 19 test groups)`.

## Part D — Data and documentation

- `data/*.csv`: sample data enlarged to 6 products, 3 suppliers, 9 transactions. It is
  consistent (every quantity equals its log total) and shows a quoted name with a comma
  and four low-stock items.
- `README.md`: rewritten for v1.1.0 — features, data-directory argument, full menu table,
  install step, new test count, business rules.
- `docs/CODEBOOK.md`: new constraints, integrity rules, undo stack, status codes, the
  complete loading/saving behaviour table, API additions, 19 test groups.
- `CHANGELOG.md`: this file.

## Part E — Outside the repository (Phase 3 submission)

- `Latif-Amna_9211652_DLBMINPAPCC01_E_P3_S.pdf` (+ `.docx` to edit) — the 2-page abstract.
- `Latif-Amna_9211652_DLBMINPAPCC01_E/` — the submission folder in the required
  01–04 structure, with the GitHub link `.txt` and a demo-video script.

## Still to do by the author

1. Review the code and commit/push it to GitHub (see the commands in the summary).
2. Record the demonstration video (script in `04-Final-Product/Demo_Video_Script.md`)
   and put the video or a link file into `04-Final-Product`.
3. Replace `03-Source-Code` with the GitHub "Download ZIP" export after pushing, if
   the grader wants the official export; then zip the main folder and upload it.
