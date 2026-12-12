# Code book

Companion to the Phase 1 conceptual design. Field-by-field reference, file
format, and the public API. Updated for the finalization phase (version 1.1.0);
see `CHANGELOG.md` for what changed and why.

## 1. Entities

### Product — primary key `product_id`

| Field | Type | Constraint | Meaning |
|---|---|---|---|
| `product_id` | string | valid ID (see below), unique | e.g. `P001` |
| `name` | string | non-blank, no control characters | description |
| `quantity` | int | `0 … 1 000 000 000`, **derived** | stock on hand; changed only by a transaction |
| `price` | double | `>= 0`, finite | unit price |
| `min_stock` | int | `>= 0` | low-stock threshold (low if `quantity <= min_stock`) |
| `supplier_id` | string | empty, or the ID of an existing supplier | foreign key to Supplier |

### Supplier — primary key `supplier_id`

| Field | Type | Constraint |
|---|---|---|
| `supplier_id` | string | valid ID, unique |
| `name` | string | non-blank, no control characters |
| `contact` | string | free text, no control characters |

### Transaction — primary key `tx_id`

| Field | Type | Constraint |
|---|---|---|
| `tx_id` | string | assigned by the program: `T` + 5 digits, highest existing number + 1 |
| `product_id` | string | must exist when recorded |
| `type` | TxType | `IN` or `OUT` |
| `quantity` | int | `> 0`; direction comes from `type` |
| `date` | string | real calendar date `YYYY-MM-DD` |

`IN` adds `quantity` (refused if the stock would exceed 1 000 000 000); `OUT`
subtracts it and is refused if the result would be negative.

**Valid ID:** 1–20 characters, no spaces, commas, quotes or control characters.

### Relationships and integrity rules

| Relationship | Rule |
|---|---|
| Supplier 1 — n Product | `add_product`/`edit_product` refuse an unknown `supplier_id` (`UnknownSupplier`); `remove_supplier` refuses while a product still links to it (`SupplierInUse`) |
| Product 1 — n Transaction | `remove_product` removes the product's transactions too (cascade), so no transaction points at a missing product |

## 2. In-memory structures

| Member | Type | Role |
|---|---|---|
| `products_` | `std::vector<Product>` | **owns** the products |
| `suppliers_` | `std::vector<Supplier>` | **owns** the suppliers |
| `transactions_` | `std::vector<Transaction>` | **owns** the log, chronological |
| `product_ix_` | `unordered_map<string, size_t>` | `product_id` → index |
| `supplier_ix_` | `unordered_map<string, size_t>` | `supplier_id` → index |
| `undo_stack_` | `std::deque<Snapshot>` | up to 20 copies of the three vectors, newest at the back |

Indices rather than pointers, because `push_back` may reallocate the vector and
invalidate every pointer into it. `reindex()` rebuilds both maps after an erase
or an undo. Lookup is O(1) average; add is O(1) amortised; remove is O(n).

**Undo.** Before every successful change, the three vectors are copied into a
`Snapshot` (memento pattern). `undo()` moves the latest snapshot back. A refused
operation takes no snapshot. The stack is bounded (`kMaxUndo = 20`) so memory
stays proportional to the data, and it is cleared after a load. For a shop with a
few hundred records a full copy costs microseconds and is far simpler — and so
less error-prone — than an inverse operation for each command.

## 3. Status codes

| Code | Raised when |
|---|---|
| `Ok` | operation succeeded |
| `DuplicateId` | the ID already exists |
| `NotFound` | no record with that ID |
| `InvalidField` | invalid ID, blank name, control character, negative price or threshold, invalid date |
| `NonPositiveQty` | a movement of zero or fewer units |
| `InsufficientStock` | a stock-OUT larger than the stock on hand |
| `UnknownSupplier` | a product names a supplier that does not exist |
| `SupplierInUse` | removing a supplier that a product still links to |
| `QuantityTooLarge` | a stock-IN that would exceed the stock ceiling |
| `NothingToUndo` | undo with an empty undo stack |

## 4. File format

Three CSV files, each with a header row and one record per line, UTF-8. A field
containing a comma, a double quote, CR or LF is wrapped in double quotes and an
embedded quote is doubled (RFC 4180); such a quoted field may span several
lines. Numbers use a `.` decimal point and up to 15 significant digits, so a
price reads back exactly as typed.

```
products.csv      product_id,name,quantity,price,min_stock,supplier_id
suppliers.csv     supplier_id,name,contact
transactions.csv  tx_id,product_id,type,quantity,date
```

Example:

```
product_id,name,quantity,price,min_stock,supplier_id
P001,Rice basmati 5kg,26,189.5,10,S001
P004,"Tea, black 100 bags",30,39,8,S002
```

### Loading

| Situation | Behaviour |
|---|---|
| File absent | empty collection, warning, program continues |
| UTF-8 byte-order mark, CRLF line endings | accepted (files edited in Excel/Notepad) |
| Unexpected header | warning; the first row is still treated as the header |
| Bad quoting (stray or unclosed quote) | row skipped, warning names the line; the next rows are unaffected |
| Wrong column count | row skipped, warning names the line number |
| Non-numeric / NaN / out-of-range number | row skipped, warning names the line number |
| Invalid ID, blank name, invalid date | row skipped, warning names the line number |
| Negative quantity, price or min_stock; zero or negative movement | row skipped, warning names the line number |
| Duplicate primary key | later row skipped, the first one is kept |
| Product names an unknown supplier | row **kept**, warning |
| Transaction for an unknown product | row **kept** as history, warning |
| Stored quantity ≠ net total of its transactions | file value **kept**, warning |

### Saving

`save()` writes all three files to `<file>.tmp` first. If any write fails, the
temporary files are deleted and the existing data files are left untouched. Only
when all three succeeded are they moved over the originals with
`std::filesystem::rename`, which replaces the target in one step on Windows and
POSIX, so there is never a moment with no data file on disk. The program saves
automatically after every successful change and on exit.

## 5. Public API

```cpp
// types.hpp -- validation helpers
bool is_valid_id(const std::string&);
bool is_valid_text(const std::string&);
bool is_valid_date(const std::string&);       // YYYY-MM-DD, leap years respected

// Inventory -- logic layer
Status add_product(const Product&);
Status edit_product(const Product&);          // ignores p.quantity by design
Status remove_product(const std::string& id); // cascades to its transactions
Product* find_product(const std::string& id); // BORROWED, may be nullptr
Status add_supplier(const Supplier&);
Status edit_supplier(const Supplier&);
Status remove_supplier(const std::string& id);
Status record_transaction(id, TxType, qty, date);
Status undo();  bool can_undo();  std::string undo_label();
std::vector<Product>     search(text) / sorted(SortKey::Name|Quantity|Id) / low_stock();
std::vector<Transaction> history_for(id);
double stock_value();  long long units_on_hand();

// CsvStorage -- data layer
LoadResult  load(Inventory&) const;
std::string save(const Inventory&) const;     // "" on success
```

**Pointer contract.** `find_product()` and `find_supplier()` return a raw,
**non-owning** pointer. Do not delete it and do not hold it across any call that
adds or removes a record, or across `undo()`. `nullptr` means "not found".

## 6. Test coverage

`tests/test_inventory.cpp`, 19 groups, 442 checks:

| Group | Covers |
|---|---|
| 1 empty inventory | empty reports, no crash |
| 2 add / duplicate / invalid | `DuplicateId`, `InvalidField`, negative price |
| 3 edit and remove | quantity not editable, `NotFound`, cascade |
| 4 stock calculations | zero, negative, unknown ID, stock underflow |
| 5 index integrity | 200 inserts force reallocation; erase + reindex |
| 6 search, sort, report | exact ID, case-insensitive name, threshold boundary |
| 7 CSV quoting | comma, doubled quote round trip |
| 8 persistence | save → reload equality across a simulated restart |
| 9 missing files | warning, not an error |
| 10 malformed rows | skipped with line number, good rows survive |
| 11 round trip | large and small prices exact, multi-line quoted field |
| 12 loader hardening | duplicates, ranges, NaN, dates, quoting, BOM, CRLF, header |
| 13 log consistency | quantity vs. log total, unknown product in log |
| 14 referential integrity | supplier links, supplier edit/remove, cascade remove |
| 15 undo | each operation, refused operations, bounded stack, reset on load |
| 16 field validation | IDs, control characters, dates, stock ceiling |
| 17 transaction IDs | unique after gaps and reloads |
| 18 sort order | case-insensitive, ties broken by ID, stored order untouched |
| 19 save safety | no temp files left, failed save leaves data intact |
