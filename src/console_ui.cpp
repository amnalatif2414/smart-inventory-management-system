#include "inventory/console_ui.hpp"

#include <cmath>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>

namespace inv {
namespace {

/// Currency shown next to every price and value. Prices are stored in the CSV
/// files as plain numbers; change this one constant to use another currency.
const char* const kCurrency = "NOK";

/// Thrown when standard input is closed (Ctrl+Z / Ctrl+D or end of a piped
/// file). Without it the prompt loops would spin forever on an empty stream.
struct EndOfInput {};

std::string today() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[16];
    std::strftime(buf, sizeof buf, "%Y-%m-%d", &tm);
    return buf;
}

/// Reads one line, trimmed. Throws EndOfInput when the input stream closes.
std::string ask(const std::string& prompt) {
    std::cout << prompt << std::flush;
    std::string s;
    if (!std::getline(std::cin, s)) throw EndOfInput{};
    if (!s.empty() && s.back() == '\r') s.pop_back();
    return trim(s);
}

/// Re-prompts until the input is a whole number in [lo, hi] (requirement F1).
/// If `keep` is non-null, an empty answer returns *keep (used by the edit forms).
int ask_int(const std::string& prompt, int lo, int hi, const int* keep = nullptr) {
    while (true) {
        const std::string s = ask(prompt);
        if (s.empty() && keep) return *keep;
        try {
            std::size_t pos = 0;
            const long long v = std::stoll(s, &pos);
            if (pos == s.size() && v >= lo && v <= hi) return static_cast<int>(v);
        } catch (...) {}
        std::cout << "  ! please enter a whole number from " << lo << " to " << hi << "\n";
    }
}

/// Re-prompts until the input is a finite, non-negative number.
double ask_money(const std::string& prompt, const double* keep = nullptr) {
    while (true) {
        const std::string s = ask(prompt);
        if (s.empty() && keep) return *keep;
        try {
            std::size_t pos = 0;
            const double v = std::stod(s, &pos);
            if (pos == s.size() && std::isfinite(v) && v >= 0.0 && v < 1e12) return v;
        } catch (...) {}
        std::cout << "  ! please enter a number of 0 or more (e.g. 12.50)\n";
    }
}

/// Text prompt for an edit form: an empty answer keeps the current value.
std::string ask_keep(const std::string& prompt, const std::string& current) {
    const std::string s = ask(prompt + "[" + current + "] : ");
    return s.empty() ? current : s;
}

bool confirm(const std::string& prompt) {
    const std::string s = ask(prompt + " (y/n) : ");
    return s == "y" || s == "Y" || s == "yes";
}

std::string money(double v) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(2) << v;
    return os.str();
}

std::string fit(const std::string& s, std::size_t w) {   // keep table columns aligned
    return s.size() <= w ? s : s.substr(0, w - 3) + "...";
}

void table(const std::vector<Product>& v) {
    if (v.empty()) { std::cout << "  (no products)\n"; return; }
    std::cout << "\n  " << std::left
              << std::setw(10) << "ID" << std::setw(26) << "NAME" << std::right
              << std::setw(7) << "QTY" << std::setw(12) << (std::string("PRICE ") + kCurrency)
              << std::setw(6) << "MIN" << "   " << std::left << "SUPPLIER\n";
    std::cout << "  " << std::string(72, '-') << "\n";
    for (const Product& p : v)
        std::cout << "  " << std::left
                  << std::setw(10) << fit(p.product_id, 9) << std::setw(26) << fit(p.name, 25) << std::right
                  << std::setw(7) << p.quantity
                  << std::setw(12) << std::fixed << std::setprecision(2) << p.price
                  << std::setw(6) << p.min_stock << "   " << std::left << p.supplier_id
                  << (p.quantity <= p.min_stock ? "  (low)" : "") << "\n";
    std::cout << "\n";
}

} // namespace

ConsoleUI::ConsoleUI(Inventory& inv, const CsvStorage& store)
    : inv_(inv), store_(store) {}

void ConsoleUI::show_menu() const {
    // Options 0-13 keep the numbers used in the Phase 2 presentation;
    // 14-17 are the Phase 3 additions.
    std::cout <<
        "\n=====================================================\n"
        "   SMART INVENTORY MANAGEMENT SYSTEM\n"
        "=====================================================\n"
        "  PRODUCTS                 STOCK\n"
        "   1  List all products      5  Record stock-IN\n"
        "   2  Add product            6  Record stock-OUT\n"
        "   3  Edit product           9  Transaction history\n"
        "   4  Remove product\n"
        "  12  Search               REPORTS\n"
        "  13  Sort                   7  Stock report\n"
        "                             8  Low-stock report\n"
        "  SUPPLIERS\n"
        "  14  List suppliers       OTHER\n"
        "  10  Add supplier          17  Undo last change\n"
        "  15  Edit supplier         11  Save now\n"
        "  16  Remove supplier        0  Save and exit\n"
        "-----------------------------------------------------\n";
    if (inv_.can_undo()) std::cout << "  (undo available: " << inv_.undo_label() << ")\n";
    std::cout << "  choice > ";
}

void ConsoleUI::after_change(Status st, const std::string& ok_text) {
    if (st != Status::Ok) { std::cout << "  ! " << to_message(st) << "\n"; return; }
    std::cout << "  > " << ok_text << "\n";
    const std::string err = store_.save(inv_);              // auto-save (requirement F5)
    if (!err.empty())
        std::cout << "  ! auto-save failed: " << err << "\n"
                  << "    the change is kept in memory; fix the problem and choose 11\n";
}

void ConsoleUI::add_product() {
    Product p;
    p.product_id = ask("  Product ID (e.g. P010) : ");
    if (inv_.find_product(p.product_id)) { std::cout << "  ! " << to_message(Status::DuplicateId) << "\n"; return; }
    p.name       = ask("  Name                   : ");
    p.price      = ask_money(std::string("  Price (") + kCurrency + ")            : ");
    p.min_stock  = ask_int("  Minimum stock          : ", 0, Inventory::kMaxQuantity);
    p.supplier_id= ask("  Supplier ID (blank = none) : ");
    p.quantity   = 0;                       // stock arrives only through an IN movement
    after_change(inv_.add_product(p), "product added with zero stock - record a stock-IN next");
}

void ConsoleUI::edit_product() {
    const std::string id = ask("  Product ID             : ");
    const Product* cur = inv_.find_product(id);
    if (!cur) { std::cout << "  ! " << to_message(Status::NotFound) << "\n"; return; }
    const Product old = *cur;                // copy: the borrowed pointer is not kept
    std::cout << "  (press Enter to keep the value in brackets; type - to clear the supplier)\n";
    Product p = old;
    p.name        = ask_keep("  Name        ", old.name);
    p.price       = ask_money(std::string("  Price ") + kCurrency + "   [" + money(old.price) + "] : ", &old.price);
    p.min_stock   = ask_int("  Minimum     [" + std::to_string(old.min_stock) + "] : ", 0, Inventory::kMaxQuantity, &old.min_stock);
    p.supplier_id = ask_keep("  Supplier ID ", old.supplier_id.empty() ? "-" : old.supplier_id);
    if (p.supplier_id == "-") p.supplier_id.clear();
    after_change(inv_.edit_product(p), "product updated");
}

void ConsoleUI::remove_product() {
    const std::string id = ask("  Product ID to remove : ");
    const Product* p = inv_.find_product(id);
    if (!p) { std::cout << "  ! " << to_message(Status::NotFound) << "\n"; return; }
    const std::size_t n = inv_.history_for(id).size();
    std::cout << "  " << p->product_id << "  " << p->name << "  (stock " << p->quantity
              << ", " << n << " transaction(s) will also be removed)\n";
    if (!confirm("  Remove it?")) { std::cout << "  > cancelled\n"; return; }
    after_change(inv_.remove_product(id), "product removed (option 17 undoes this)");
}

void ConsoleUI::movement(TxType type) {
    const std::string id = ask("  Product ID      : ");
    const Product* p = inv_.find_product(id);
    if (!p) { std::cout << "  ! " << to_message(Status::NotFound) << "\n"; return; }
    std::cout << "  " << p->name << " - currently " << p->quantity << " in stock\n";
    const int qty = ask_int("  Quantity        : ", 1, Inventory::kMaxQuantity);
    const Status st = inv_.record_transaction(id, type, qty, today());
    if (st != Status::Ok) { after_change(st, ""); return; }
    const Product* now = inv_.find_product(id);
    after_change(st, to_string(type) + " recorded; " + id + " now at " + std::to_string(now->quantity));
    if (now->quantity <= now->min_stock)
        std::cout << "  ~ " << id << " is at or below its minimum of " << now->min_stock << " - consider reordering\n";
}

void ConsoleUI::do_search() { table(inv_.search(ask("  ID or name contains : "))); }

void ConsoleUI::do_sort() {
    const std::string k = ask("  Sort by [1] name  [2] quantity  [3] ID : ");
    if (k != "1" && k != "2" && k != "3") { std::cout << "  ! please choose 1, 2 or 3\n"; return; }
    table(inv_.sorted(k == "2" ? SortKey::Quantity : k == "3" ? SortKey::Id : SortKey::Name));
}

void ConsoleUI::stock_report() const {
    std::cout << "\n  STOCK REPORT  (" << today() << ")\n";
    table(inv_.sorted(SortKey::Id));
    std::cout << "  Products: " << inv_.products().size()
              << "   Units on hand: " << inv_.units_on_hand()
              << "   Stock value: " << money(inv_.stock_value()) << " " << kCurrency << "\n\n";
}

void ConsoleUI::low_stock_report() const {
    const std::vector<Product> low = inv_.low_stock();
    std::cout << "\n  LOW-STOCK REPORT (" << low.size()
              << " item(s) at or below the minimum)\n";
    table(low);
    for (const Product& p : low) {
        const Supplier* s = inv_.find_supplier(p.supplier_id);
        std::cout << "   - reorder " << p.product_id << " from "
                  << (s ? s->name + (s->contact.empty() ? "" : " <" + s->contact + ">")
                        : std::string("(no supplier set)")) << "\n";
    }
    std::cout << "\n";
}

void ConsoleUI::history() const {
    const std::string id = ask("  Product ID      : ");
    const std::vector<Transaction> h = inv_.history_for(id);
    if (h.empty()) { std::cout << "  (no movements recorded for " << id << ")\n"; return; }
    int running = 0;
    std::cout << "   TX       TYPE     QTY  BALANCE  DATE\n";
    for (const Transaction& t : h) {
        running += (t.type == TxType::In) ? t.quantity : -t.quantity;
        std::cout << "   " << t.tx_id << "  " << std::setw(4) << std::left << to_string(t.type)
                  << std::setw(7) << std::right << t.quantity << std::setw(9) << running
                  << "  " << t.date << "\n";
    }
}

void ConsoleUI::list_suppliers() const {
    if (inv_.suppliers().empty()) { std::cout << "  (no suppliers)\n"; return; }
    std::cout << "\n  " << std::left << std::setw(10) << "ID" << std::setw(28) << "NAME"
              << std::setw(28) << "CONTACT" << "PRODUCTS\n  " << std::string(74, '-') << "\n";
    for (const Supplier& s : inv_.suppliers())
        std::cout << "  " << std::setw(10) << s.supplier_id << std::setw(28) << fit(s.name, 27)
                  << std::setw(28) << fit(s.contact, 27) << inv_.products_of_supplier(s.supplier_id) << "\n";
    std::cout << "\n";
}

void ConsoleUI::add_supplier() {
    Supplier s;
    s.supplier_id = ask("  Supplier ID (e.g. S003) : ");
    if (inv_.find_supplier(s.supplier_id)) { std::cout << "  ! " << to_message(Status::DuplicateId) << "\n"; return; }
    s.name        = ask("  Name            : ");
    s.contact     = ask("  Contact         : ");
    after_change(inv_.add_supplier(s), "supplier added");
}

void ConsoleUI::edit_supplier() {
    const std::string id = ask("  Supplier ID     : ");
    const Supplier* cur = inv_.find_supplier(id);
    if (!cur) { std::cout << "  ! " << to_message(Status::NotFound) << "\n"; return; }
    Supplier s = *cur;
    std::cout << "  (press Enter to keep the value in brackets)\n";
    s.name    = ask_keep("  Name    ", s.name);
    s.contact = ask_keep("  Contact ", s.contact);
    after_change(inv_.edit_supplier(s), "supplier updated");
}

void ConsoleUI::remove_supplier() {
    const std::string id = ask("  Supplier ID to remove : ");
    const std::size_t n = inv_.products_of_supplier(id);
    if (inv_.find_supplier(id) && n > 0) {
        std::cout << "  ! " << to_message(Status::SupplierInUse) << " (" << n
                  << ") - edit those products first\n";
        return;
    }
    after_change(inv_.remove_supplier(id), "supplier removed");
}

void ConsoleUI::undo() {
    const std::string what = inv_.undo_label();
    after_change(inv_.undo(), "undone: " + what);
}

void ConsoleUI::save_now() const {
    const std::string err = store_.save(inv_);
    std::cout << (err.empty() ? "  > saved to " + store_.dir() + "/*.csv" : "  ! " + err) << "\n";
}

void ConsoleUI::dispatch(const std::string& c, bool& running) {
    if      (c == "1")  table(inv_.products());
    else if (c == "2")  add_product();
    else if (c == "3")  edit_product();
    else if (c == "4")  remove_product();
    else if (c == "5")  movement(TxType::In);
    else if (c == "6")  movement(TxType::Out);
    else if (c == "7")  stock_report();
    else if (c == "8")  low_stock_report();
    else if (c == "9")  history();
    else if (c == "10") add_supplier();
    else if (c == "11") save_now();
    else if (c == "12") do_search();
    else if (c == "13") do_sort();
    else if (c == "14") list_suppliers();
    else if (c == "15") edit_supplier();
    else if (c == "16") remove_supplier();
    else if (c == "17") undo();
    else if (c == "0")  { save_now(); running = false; }
    else if (c.empty()) {}                                    // just Enter: show the menu again
    else std::cout << "  ! unknown choice \"" << c << "\" - enter a number from the menu\n";
}

void ConsoleUI::run() {
    bool running = true;
    try {
        while (running) {
            show_menu();
            dispatch(ask(""), running);
        }
    } catch (const EndOfInput&) {
        std::cout << "\n  > input closed\n";
        save_now();                       // never lose data on Ctrl+Z / Ctrl+D
    }
}

} // namespace inv
