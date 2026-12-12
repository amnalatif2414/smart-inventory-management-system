// ---------------------------------------------------------------------------
// test_inventory.cpp -- self-contained test executable (Phase 1, section 5).
// Groups 1-10 (Phase 2) cover product operations, stock calculations, search
// and sort, reports, invalid input, an empty inventory, missing and malformed
// files, and persistence across a restart. Groups 11-19 (Phase 3) cover exact
// round trips, loader hardening, log consistency, referential integrity, undo,
// field validation, transaction IDs, sort order and save safety.
// Returns 0 only if every check passes.
// ---------------------------------------------------------------------------

#include "inventory/csv_storage.hpp"
#include "inventory/inventory.hpp"


#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace inv;

static int g_checks = 0;
static int g_failed = 0;

// Deliberately NOT assert(): assert compiles away when NDEBUG is defined, which
// CMake does in a Release build, so the suite would report "all passed" without
// verifying anything. This macro behaves identically in every configuration.
#define CHECK(expr)                                                            \
    do {                                                                       \
        ++g_checks;                                                            \
        if (!(expr)) {                                                         \
            ++g_failed;                                                        \
            std::cerr << "  FAIL  " << __FILE__ << ":" << __LINE__             \
                      << "  " << #expr << "\n";                                \
        }                                                                      \
    } while (0)

static void banner(const char* name) { std::cout << "  [ RUN ] " << name << "\n"; }

static Product mk(const std::string& id, int min_stock = 5) {
    Product p;
    p.product_id = id;
    p.name       = "Item " + id;
    p.price      = 9.99;
    p.min_stock  = min_stock;
    p.supplier_id= "S001";
    return p;
}

/// An inventory that already holds supplier S001. Since Phase 3 a product may
/// only name a supplier that exists, so the tests that use mk() start here.
static Inventory with_supplier() {
    Inventory inv;
    inv.add_supplier(Supplier{"S001", "Test supplier", ""});
    return inv;
}

// --- 1. empty inventory ----------------------------------------------------
static void test_empty() {
    banner("empty inventory");
    Inventory inv;
    CHECK(inv.empty());
    CHECK(inv.products().empty());
    CHECK(inv.low_stock().empty());
    CHECK(inv.search("anything").empty());
    CHECK(inv.sorted(SortKey::Name).empty());
}

// --- 2. add / duplicate / invalid ------------------------------------------
static void test_add_validation() {
    banner("add, duplicate ID and invalid fields");
    Inventory inv = with_supplier();
    CHECK(inv.add_product(mk("P001")) == Status::Ok);
    CHECK(inv.add_product(mk("P001")) == Status::DuplicateId);   // duplicate rejected
    CHECK(inv.products().size() == 1);

    CHECK(inv.add_product(Product{}) == Status::InvalidField);   // empty ID and name

    Product bad = mk("P002");
    bad.price = -1.0;
    CHECK(inv.add_product(bad) == Status::InvalidField);         // negative price

    bad = mk("P003", -4);
    CHECK(inv.add_product(bad) == Status::InvalidField);         // negative threshold
}

// --- 3. edit and remove ----------------------------------------------------
static void test_edit_remove() {
    banner("edit and remove");
    Inventory inv = with_supplier();
    CHECK(inv.add_product(mk("P001")) == Status::Ok);
    CHECK(inv.record_transaction("P001", TxType::In, 10, "2026-01-01") == Status::Ok);

    Product e = mk("P001", 3);
    e.name = "Renamed";
    e.quantity = 999;                    // must be ignored by edit_product
    CHECK(inv.edit_product(e) == Status::Ok);
    CHECK(inv.find_product("P001")->name == "Renamed");
    CHECK(inv.find_product("P001")->min_stock == 3);
    CHECK(inv.find_product("P001")->quantity == 10);   // unchanged: log is the truth

    CHECK(inv.edit_product(mk("NOPE")) == Status::NotFound);
    CHECK(inv.remove_product("NOPE")   == Status::NotFound);
    CHECK(inv.remove_product("P001")   == Status::Ok);
    CHECK(inv.find_product("P001")     == nullptr);
    CHECK(inv.history_for("P001").empty());          // Phase 3: cascade, no orphan rows
}

// --- 4. stock calculations -------------------------------------------------
static void test_stock() {
    banner("stock-in, stock-out and the no-negative-stock rule");
    Inventory inv = with_supplier();
    CHECK(inv.add_product(mk("P010")) == Status::Ok);

    CHECK(inv.record_transaction("P010", TxType::In,  0, "2026-01-01") == Status::NonPositiveQty);
    CHECK(inv.record_transaction("P010", TxType::In, -5, "2026-01-01") == Status::NonPositiveQty);
    CHECK(inv.record_transaction("NOPE", TxType::In,  5, "2026-01-01") == Status::NotFound);

    CHECK(inv.record_transaction("P010", TxType::In, 20, "2026-01-01") == Status::Ok);
    CHECK(inv.find_product("P010")->quantity == 20);

    CHECK(inv.record_transaction("P010", TxType::Out, 21, "2026-01-02") == Status::InsufficientStock);
    CHECK(inv.find_product("P010")->quantity == 20);          // unchanged after refusal
    CHECK(inv.transactions().size() == 1);                    // failure is not logged

    CHECK(inv.record_transaction("P010", TxType::Out, 8, "2026-01-02") == Status::Ok);
    CHECK(inv.find_product("P010")->quantity == 12);
    CHECK(inv.history_for("P010").size() == 2);
}

// --- 5. index integrity across reallocation --------------------------------
static void test_index() {
    banner("ID index survives vector growth and erase");
    Inventory inv = with_supplier();
    for (int i = 0; i < 200; ++i)                       // forces reallocation
        CHECK(inv.add_product(mk("P" + std::to_string(i))) == Status::Ok);
    CHECK(inv.find_product("P0")   != nullptr);
    CHECK(inv.find_product("P199") != nullptr);

    CHECK(inv.remove_product("P0") == Status::Ok);
    CHECK(inv.find_product("P0")   == nullptr);
    CHECK(inv.find_product("P199") != nullptr);         // index repaired after erase
    CHECK(inv.find_product("P199")->product_id == "P199");
}

// --- 6. search, sort, reports ----------------------------------------------
static void test_queries() {
    banner("search, sort and the low-stock report");
    Inventory inv = with_supplier();
    CHECK(inv.add_product(mk("P100", 5)) == Status::Ok);
    CHECK(inv.add_product(mk("P200", 2)) == Status::Ok);
    CHECK(inv.record_transaction("P100", TxType::In, 30, "2026-01-01") == Status::Ok);

    CHECK(inv.search("P100").size() == 1);              // by exact ID
    CHECK(inv.search("item").size() == 2);              // by name, case-insensitive
    CHECK(inv.search("").empty());

    const std::vector<Product> byqty = inv.sorted(SortKey::Quantity);
    CHECK(byqty.front().product_id == "P200");          // 0 before 30

    const std::vector<Product> low = inv.low_stock();
    CHECK(low.size() == 1);
    CHECK(low[0].product_id == "P200");                 // 0 <= 2
}

// --- 7. CSV quoting --------------------------------------------------------
static void test_quoting() {
    banner("CSV quoting of commas, quotes and newlines");
    const std::string awkward = "Rice, basmati 5kg \"premium\"";
    const std::vector<std::string> f = csv_split(csv_quote(awkward) + ",plain");
    CHECK(f.size() == 2);
    CHECK(f[0] == awkward);
    CHECK(f[1] == "plain");
    CHECK(csv_quote("simple") == "simple");             // not quoted when not needed
}

// --- 8. persistence across a restart ---------------------------------------
static void test_persistence() {
    banner("save, reload and persistence across a restart");
    CsvStorage store("./test_data");
    std::remove(store.products_path().c_str());
    std::remove(store.suppliers_path().c_str());
    std::remove(store.transactions_path().c_str());

    Inventory a;
    CHECK(a.add_supplier(Supplier{"S001", "Oslo Engros, AS", "post@engros.no"}) == Status::Ok);
    CHECK(a.add_product(mk("P-500", 4)) == Status::Ok);
    CHECK(a.record_transaction("P-500", TxType::In, 15, "2026-02-03") == Status::Ok);
    CHECK(store.save(a).empty());

    Inventory b;                                        // simulates a restart
    const LoadResult r = store.load(b);
    CHECK(r.warnings.empty());
    CHECK(b.products().size()     == 1);
    CHECK(b.suppliers().size()    == 1);
    CHECK(b.transactions().size() == 1);
    CHECK(b.find_product("P-500")->quantity == 15);     // quantity persisted
    CHECK(b.find_supplier("S001")->name == "Oslo Engros, AS");   // comma survived quoting
}

// --- 9. missing files ------------------------------------------------------
static void test_missing_files() {
    banner("missing files are not an error");
    CsvStorage store("./test_missing");
    Inventory inv;
    const LoadResult r = store.load(inv);
    CHECK(r.ok);
    CHECK(!r.warnings.empty());                         // warned, not crashed
    CHECK(inv.empty());
}

// --- 10. malformed rows ----------------------------------------------------
static void test_malformed() {
    banner("malformed rows are skipped and reported by line number");
    const std::string dir = "./test_bad";
    std::remove((dir + "/products.csv").c_str());
    {
        std::ofstream out(dir + "/products.csv");
        out << "product_id,name,quantity,price,min_stock,supplier_id\n"
               "P001,Good item,5,2.50,2,S001\n"
               "P002,too few columns\n"
               "P003,Bad qty,abc,2.50,2,S001\n"
               ",No id,1,1.00,1,S001\n"
               "P005,Also good,1,3.00,4,S001\n";
    }
    Inventory inv;
    CsvStorage store(dir);
    const LoadResult r = store.load(inv);
    CHECK(r.ok);
    CHECK(inv.products().size() == 2);                  // the two good rows survived
    CHECK(inv.find_product("P001") != nullptr);
    CHECK(inv.find_product("P005") != nullptr);
    // three bad product rows, plus a warning for the absent transactions file
    CHECK(r.warnings.size() >= 3);
}


// ===========================================================================
// Phase 3 groups: hardening of persistence and validation, and the new
// features (referential integrity, supplier management, undo).
// ===========================================================================

/// Writes `body` to dir/name, creating or overwriting the file.
static void write_file(const std::string& dir, const std::string& name, const std::string& body) {
    std::ofstream out(dir + "/" + name, std::ios::binary);
    out << body;
}

static bool any_warning_contains(const LoadResult& r, const std::string& text) {
    for (const std::string& w : r.warnings)
        if (w.find(text) != std::string::npos) return true;
    return false;
}

// --- 11. values survive a save/load round trip exactly ---------------------
static void test_round_trip() {
    banner("prices and awkward text survive save and reload exactly");
    CsvStorage store("./test_data");
    Inventory a;
    CHECK(a.add_supplier(Supplier{"S9", "Quote \"Q\", Ltd", "a@b.no, +47 1234"}) == Status::Ok);
    Product big = mk("BIG", 1);
    big.supplier_id = "S9";
    big.price = 1234567.89;            // Phase 2 saved this as 1.23457e+06
    CHECK(a.add_product(big) == Status::Ok);
    Product tiny = mk("TINY", 0);
    tiny.supplier_id = "";
    tiny.price = 0.05;
    tiny.name = "Cable, 2m \"USB-C\"";
    CHECK(a.add_product(tiny) == Status::Ok);
    CHECK(store.save(a).empty());

    Inventory b;
    const LoadResult r = store.load(b);
    CHECK(r.warnings.empty());
    CHECK(b.find_product("BIG")  && b.find_product("BIG")->price  == 1234567.89);
    CHECK(b.find_product("TINY") && b.find_product("TINY")->price == 0.05);
    CHECK(b.find_product("TINY") && b.find_product("TINY")->name  == "Cable, 2m \"USB-C\"");
    CHECK(b.find_supplier("S9")  && b.find_supplier("S9")->contact == "a@b.no, +47 1234");
    CHECK(format_number(1234567.89) == "1234567.89");
    CHECK(format_number(49.9) == "49.9");

    // a quoted field containing a line break is one record, not two
    write_file("./test_data", "suppliers.csv",
               "supplier_id,name,contact\nS1,\"Two\nlines\",x\nS2,Plain,y\n");
    Inventory c;
    const LoadResult r2 = store.load(c);
    CHECK(c.suppliers().size() == 2);
    CHECK(c.find_supplier("S1") && c.find_supplier("S1")->name == "Two\nlines");
    CHECK(!any_warning_contains(r2, "suppliers.csv line"));
}

// --- 12. the loader rejects bad rows field by field ------------------------
static void test_loader_hardening() {
    banner("loader: duplicates, ranges, dates, quoting, BOM and header");
    const std::string dir = "./test_bad";
    write_file(dir, "suppliers.csv",
               "\xEF\xBB\xBFsupplier_id,name,contact\r\n"   // UTF-8 BOM + Windows line ends
               "S001,Good supplier,x\r\n"
               "S001,Duplicate supplier,y\r\n"
               "S 2,Space in ID,z\r\n");
    write_file(dir, "products.csv",
               "product_id,name,quantity,price,min_stock,supplier_id\n"
               "P001,Good,5,2.50,2,S001\n"
               "P001,Duplicate,1,1.00,1,S001\n"
               "P002,Negative price,1,-3,1,S001\n"
               "P003,Negative min,1,3,-1,S001\n"
               "P004,Not a number price,1,nan,1,S001\n"
               "P005,\"bad \"quote\",1,1,1,S001\n"
               "P006,,1,1,1,S001\n"
               "P007,Unknown supplier kept,0,1,1,S999\n");
    write_file(dir, "transactions.csv",
               "tx_id,product_id,type,quantity,date\n"
               "T00001,P001,IN,5,2026-03-01\n"
               "T00001,P001,IN,5,2026-03-01\n"          // duplicate tx_id
               "T00002,P001,IN,0,2026-03-01\n"          // zero quantity
               "T00003,P001,OUT,1,2026-02-30\n"         // impossible date
               "T00004,P001,MOVE,1,2026-03-01\n");      // unknown type
    Inventory inv;
    const LoadResult r = CsvStorage(dir).load(inv);
    CHECK(r.ok);
    CHECK(inv.suppliers().size() == 1);                 // duplicate and bad ID skipped
    CHECK(inv.products().size() == 2);                  // P001 and P007
    CHECK(inv.find_product("P001") && inv.find_product("P001")->name == "Good");   // first wins
    CHECK(inv.find_product("P007") != nullptr);         // kept, with a warning
    CHECK(inv.transactions().size() == 1);
    CHECK(any_warning_contains(r, "duplicate supplier_id S001"));
    CHECK(any_warning_contains(r, "suppliers.csv line 4"));
    CHECK(any_warning_contains(r, "duplicate product_id P001"));
    CHECK(any_warning_contains(r, "negative price"));
    CHECK(any_warning_contains(r, "negative min_stock"));
    CHECK(any_warning_contains(r, "products.csv line 6"));   // NaN price
    CHECK(any_warning_contains(r, "bad quoting"));
    CHECK(any_warning_contains(r, "empty name"));
    CHECK(any_warning_contains(r, "supplier S999 does not exist"));
    CHECK(any_warning_contains(r, "duplicate tx_id T00001"));
    CHECK(any_warning_contains(r, "quantity must be positive"));
    CHECK(any_warning_contains(r, "date must be YYYY-MM-DD"));
    CHECK(any_warning_contains(r, "type must be IN or OUT"));
    CHECK(!any_warning_contains(r, "unexpected header"));  // BOM was stripped

    write_file(dir, "suppliers.csv", "id;name;contact\n");   // wrong header
    Inventory inv2;
    CHECK(any_warning_contains(CsvStorage(dir).load(inv2), "unexpected header"));
}

// --- 13. quantity on file agrees with the transaction log -------------------
static void test_log_consistency() {
    banner("stored quantity is checked against the transaction log");
    const std::string dir = "./test_bad";
    write_file(dir, "suppliers.csv", "supplier_id,name,contact\n");
    write_file(dir, "products.csv",
               "product_id,name,quantity,price,min_stock,supplier_id\n"
               "P1,Agrees,7,1,0,\nP2,Disagrees,9,1,0,\n");
    write_file(dir, "transactions.csv",
               "tx_id,product_id,type,quantity,date\n"
               "T00001,P1,IN,10,2026-01-01\nT00002,P1,OUT,3,2026-01-02\n"
               "T00003,P2,IN,4,2026-01-02\nT00004,GONE,IN,1,2026-01-03\n");
    Inventory inv;
    const LoadResult r = CsvStorage(dir).load(inv);
    CHECK(!any_warning_contains(r, "P1 quantity"));
    CHECK(any_warning_contains(r, "P2 quantity 9 differs from the transaction log total 4"));
    CHECK(any_warning_contains(r, "unknown product GONE"));
    CHECK(inv.find_product("P2")->quantity == 9);       // file value kept, nothing lost
}

// --- 14. referential integrity ---------------------------------------------
static void test_referential_integrity() {
    banner("supplier links, supplier edit/remove and cascade remove");
    Inventory inv;
    Product p = mk("P1");
    CHECK(inv.add_product(p) == Status::UnknownSupplier);      // S001 does not exist yet
    p.supplier_id = "";
    CHECK(inv.add_product(p) == Status::Ok);                   // no supplier is allowed

    CHECK(inv.add_supplier(Supplier{"S001", "Engros", "x"}) == Status::Ok);
    p.supplier_id = "S001";
    CHECK(inv.edit_product(p) == Status::Ok);
    p.supplier_id = "S404";
    CHECK(inv.edit_product(p) == Status::UnknownSupplier);
    CHECK(inv.find_product("P1")->supplier_id == "S001");      // unchanged after refusal

    CHECK(inv.products_of_supplier("S001") == 1);
    CHECK(inv.remove_supplier("S001") == Status::SupplierInUse);
    CHECK(inv.remove_supplier("S404") == Status::NotFound);
    CHECK(inv.edit_supplier(Supplier{"S001", "Engros AS", "new@x.no"}) == Status::Ok);
    CHECK(inv.find_supplier("S001")->contact == "new@x.no");
    CHECK(inv.edit_supplier(Supplier{"S001", "", ""}) == Status::InvalidField);
    CHECK(inv.edit_supplier(Supplier{"S404", "X", ""}) == Status::NotFound);

    CHECK(inv.add_product(mk("P2")) == Status::Ok);
    CHECK(inv.record_transaction("P1", TxType::In, 5, "2026-01-01") == Status::Ok);
    CHECK(inv.record_transaction("P2", TxType::In, 7, "2026-01-01") == Status::Ok);
    CHECK(inv.remove_product("P1") == Status::Ok);
    CHECK(inv.transactions().size() == 1);                     // only P2's row is left
    CHECK(inv.transactions()[0].product_id == "P2");

    CHECK(inv.remove_product("P2") == Status::Ok);
    CHECK(inv.remove_supplier("S001") == Status::Ok);          // no longer in use
    CHECK(inv.suppliers().empty());
}

// --- 15. undo ---------------------------------------------------------------
static void test_undo() {
    banner("undo restores the state before each change");
    Inventory inv = with_supplier();
    CHECK(inv.undo() == Status::Ok);                           // undoes add_supplier
    CHECK(inv.suppliers().empty());
    CHECK(inv.undo() == Status::NothingToUndo);
    CHECK(!inv.can_undo());

    inv = with_supplier();
    CHECK(inv.add_product(mk("P1")) == Status::Ok);
    CHECK(inv.record_transaction("P1", TxType::In, 10, "2026-01-01") == Status::Ok);
    CHECK(inv.undo_label() == "IN 10 x P1");
    CHECK(inv.record_transaction("P1", TxType::Out, 4, "2026-01-02") == Status::Ok);

    CHECK(inv.undo() == Status::Ok);                           // mistyped OUT reversed
    CHECK(inv.find_product("P1")->quantity == 10);
    CHECK(inv.transactions().size() == 1);

    CHECK(inv.remove_product("P1") == Status::Ok);
    CHECK(inv.undo() == Status::Ok);                           // product AND its log come back
    CHECK(inv.find_product("P1") != nullptr);
    CHECK(inv.find_product("P1")->quantity == 10);
    CHECK(inv.history_for("P1").size() == 1);

    // a refused operation is not recorded, so undo skips over it
    CHECK(inv.record_transaction("P1", TxType::Out, 999, "2026-01-03") == Status::InsufficientStock);
    CHECK(inv.undo_label() == "IN 10 x P1");

    // the stack is bounded
    for (int i = 0; i < 50; ++i)
        CHECK(inv.record_transaction("P1", TxType::In, 1, "2026-01-04") == Status::Ok);
    int undone = 0;
    while (inv.undo() == Status::Ok) ++undone;
    CHECK(undone == static_cast<int>(Inventory::kMaxUndo));

    // loading resets the history: there is nothing before a freshly loaded state
    inv.load_raw({}, {}, {});
    CHECK(!inv.can_undo());
}

// --- 16. field validation ----------------------------------------------------
static void test_field_validation() {
    banner("IDs, text, dates and the stock ceiling");
    CHECK(is_valid_id("P001"));
    CHECK(!is_valid_id(""));
    CHECK(!is_valid_id("P 01"));
    CHECK(!is_valid_id("P,1"));
    CHECK(!is_valid_id("ABCDEFGHIJKLMNOPQRSTU"));       // 21 characters
    CHECK(is_valid_date("2024-02-29"));                   // leap year
    CHECK(!is_valid_date("2025-02-29"));
    CHECK(!is_valid_date("2026-13-01"));
    CHECK(!is_valid_date("2026-1-01"));
    CHECK(!is_valid_date("01.01.2026"));
    CHECK(trim("  a b \t") == "a b");

    Inventory inv = with_supplier();
    Product p = mk("P1");
    p.name = "Two\nlines";
    CHECK(inv.add_product(p) == Status::InvalidField);   // control character
    p.name = "   ";
    CHECK(inv.add_product(p) == Status::InvalidField);   // blank name
    p = mk("P1");
    CHECK(inv.add_product(p) == Status::Ok);
    CHECK(inv.record_transaction("P1", TxType::In, 5, "yesterday") == Status::InvalidField);
    CHECK(inv.record_transaction("P1", TxType::In, Inventory::kMaxQuantity, "2026-01-01") == Status::Ok);
    CHECK(inv.record_transaction("P1", TxType::In, 1, "2026-01-01") == Status::QuantityTooLarge);
    CHECK(inv.find_product("P1")->quantity == Inventory::kMaxQuantity);
    CHECK(inv.search("  p1  ").size() == 1);              // surrounding spaces ignored
}

// --- 17. transaction IDs stay unique ----------------------------------------
static void test_tx_ids() {
    banner("transaction IDs stay unique after gaps and reloads");
    Inventory inv = with_supplier();
    CHECK(inv.add_product(mk("P1")) == Status::Ok);
    Transaction t;
    t.tx_id = "T00007"; t.product_id = "P1"; t.quantity = 1; t.date = "2026-01-01";
    inv.load_raw(inv.suppliers(), inv.products(), {t});   // log with a gap (T1-T6 missing)
    CHECK(inv.next_transaction_id() == "T00008");          // Phase 2 would give T00002
    CHECK(inv.record_transaction("P1", TxType::In, 1, "2026-01-02") == Status::Ok);
    CHECK(inv.transactions().back().tx_id == "T00008");
}

// --- 18. sort order ----------------------------------------------------------
static void test_sort_order() {
    banner("sorting is case-insensitive and fully determined");
    Inventory inv = with_supplier();
    Product a = mk("P3"); a.name = "banana";
    Product b = mk("P1"); b.name = "Apple";
    Product c = mk("P2"); c.name = "apple";
    CHECK(inv.add_product(a) == Status::Ok);
    CHECK(inv.add_product(b) == Status::Ok);
    CHECK(inv.add_product(c) == Status::Ok);
    const std::vector<Product> byname = inv.sorted(SortKey::Name);
    CHECK(byname[0].product_id == "P1");                  // Apple / apple tie -> by ID
    CHECK(byname[1].product_id == "P2");
    CHECK(byname[2].product_id == "P3");                  // "banana" after "apple"
    const std::vector<Product> byid = inv.sorted(SortKey::Id);
    CHECK(byid[0].product_id == "P1");
    CHECK(byid[2].product_id == "P3");
    CHECK(inv.products()[0].product_id == "P3");          // stored order untouched
}

// --- 19. save is all-or-nothing ----------------------------------------------
static void test_save_safety() {
    banner("save leaves no temp files and never half-replaces the data");
    CsvStorage store("./test_data");
    Inventory a = with_supplier();
    CHECK(a.add_product(mk("P1")) == Status::Ok);
    CHECK(store.save(a).empty());
    CHECK(!std::filesystem::exists(store.products_path() + ".tmp"));
    CHECK(!std::filesystem::exists(store.transactions_path() + ".tmp"));

    CsvStorage nowhere("./test_missing/no/such/dir");    // cannot be written
    const std::string err = nowhere.save(a);
    CHECK(!err.empty());
    CHECK(err.find("left unchanged") != std::string::npos);

    Inventory b;
    CHECK(store.load(b).warnings.empty());               // previous save intact
    CHECK(b.find_product("P1") != nullptr);
}

int main() {
    // The tests read and write a few scratch directories. Create them here
    // rather than relying on the build system or on the working directory,
    // so the executable can be run from anywhere.
    for (const char* d : { "test_data", "test_bad", "test_missing" }) {
        std::error_code ec;
        std::filesystem::create_directories(d, ec);   // already existing is fine
    }

    std::cout << "Running Smart Inventory Management System tests\n\n";
    test_empty();
    test_add_validation();
    test_edit_remove();
    test_stock();
    test_index();
    test_queries();
    test_quoting();
    test_persistence();
    test_missing_files();
    test_malformed();
    test_round_trip();
    test_loader_hardening();
    test_log_consistency();
    test_referential_integrity();
    test_undo();
    test_field_validation();
    test_tx_ids();
    test_sort_order();
    test_save_safety();
    if (g_failed > 0) {
        std::cout << "\n  TESTS FAILED  (" << g_failed << " of " << g_checks
                  << " checks failed, 19 test groups)\n";
        return 1;
    }
    std::cout << "\n  ALL TESTS PASSED  (" << g_checks << " checks, 19 test groups)\n";
    return 0;
}
