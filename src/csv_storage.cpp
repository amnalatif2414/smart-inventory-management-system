#include "inventory/csv_storage.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <system_error>
#include <utility>

namespace inv {
namespace {

const char* kProductsHeader     = "product_id,name,quantity,price,min_stock,supplier_id";
const char* kSuppliersHeader    = "supplier_id,name,contact";
const char* kTransactionsHeader = "tx_id,product_id,type,quantity,date";

bool to_int(const std::string& s, int& out) {
    if (s.empty() || s.front() == ' ' || s.front() == '+') return false;
    try {
        std::size_t pos = 0;
        const int v = std::stoi(s, &pos);
        if (pos != s.size()) return false;
        out = v;
        return true;
    } catch (...) {          // std::invalid_argument or std::out_of_range
        return false;
    }
}

bool to_double(const std::string& s, double& out) {
    if (s.empty() || s.front() == ' ') return false;
    try {
        std::size_t pos = 0;
        const double v = std::stod(s, &pos);
        if (pos != s.size() || !std::isfinite(v)) return false;   // rejects "nan", "inf"
        out = v;
        return true;
    } catch (...) {
        return false;
    }
}

std::string warn(const std::string& file, std::size_t line, const std::string& why) {
    std::ostringstream os;
    os << file << " line " << line << ": " << why << " (row skipped)";
    return os.str();
}

/// One logical CSV record and the physical line on which it starts.
struct Record {
    std::size_t line;
    std::string text;
};

/// Reads a whole file and cuts it into records. A newline inside a quoted
/// field does not end the record (RFC 4180), so a name containing a line break
/// survives a save/load round trip. CR/LF line endings and a UTF-8 byte order
/// mark (added by Excel / Notepad) are tolerated. Returns false if the file
/// cannot be opened.
bool read_records(const std::string& path, std::vector<Record>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream buf;
    buf << in.rdbuf();
    std::string data = buf.str();
    if (data.compare(0, 3, "\xEF\xBB\xBF") == 0) data.erase(0, 3);

    // A quote OPENS a quoted field only at the start of a field, and CLOSES it
    // unless it is doubled. A stray quote in the middle of a field therefore
    // cannot swallow the following rows; csv_split_strict() rejects that row.
    std::string cur;
    bool quoted = false;
    std::size_t line = 1, start = 1;
    for (std::size_t i = 0; i < data.size(); ++i) {
        const char c = data[i];
        if (c == '"') {
            if (quoted) {
                if (i + 1 < data.size() && data[i + 1] == '"') { cur += "\"\""; ++i; continue; }
                quoted = false;
            } else if (cur.empty() || cur.back() == ',') {
                quoted = true;
            }
        }
        if (c == '\n') {
            if (quoted) { cur += c; ++line; continue; }
            if (!cur.empty() && cur.back() == '\r') cur.pop_back();
            out.push_back(Record{start, cur});
            cur.clear();
            start = ++line;
            continue;
        }
        cur += c;
    }
    if (!cur.empty() && cur.back() == '\r') cur.pop_back();
    if (!cur.empty()) out.push_back(Record{start, cur});
    return true;
}

/// Shared first steps for every row: skip blank rows, split strictly, check the
/// column count. Returns false (and adds a warning) if the row must be skipped.
bool split_row(const Record& r, const char* file, std::size_t columns,
               std::vector<std::string>& f, LoadResult& res) {
    if (!csv_split_strict(r.text, f)) {
        res.warnings.push_back(warn(file, r.line, "bad quoting"));
        return false;
    }
    if (f.size() != columns) {
        res.warnings.push_back(warn(file, r.line, "expected " + std::to_string(columns) + " columns"));
        return false;
    }
    return true;
}

/// Checks the header row. A different header is reported but the first row is
/// still treated as the header, so a data row is never silently mistaken for it.
void check_header(const std::vector<Record>& recs, const char* file,
                  const char* expected, LoadResult& res) {
    if (recs.empty()) return;
    if (recs[0].text != expected)
        res.warnings.push_back(std::string(file) + " line 1: unexpected header, expected \""
                               + expected + "\"");
}

} // namespace

// -- RFC 4180 quoting -------------------------------------------------------

std::string csv_quote(const std::string& raw) {
    if (raw.find_first_of(",\"\r\n") == std::string::npos) return raw;
    std::string out = "\"";
    for (char c : raw) { if (c == '"') out += "\"\""; else out += c; }
    out += '"';
    return out;
}

std::vector<std::string> csv_split(const std::string& line) {
    std::vector<std::string> f;
    std::string cur;
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quoted) {
            if (c == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') { cur += '"'; ++i; }
                else quoted = false;
            } else cur += c;
        } else {
            if      (c == '"') quoted = true;
            else if (c == ',') { f.push_back(cur); cur.clear(); }
            else               cur += c;
        }
    }
    f.push_back(cur);
    return f;
}

bool csv_split_strict(const std::string& rec, std::vector<std::string>& f) {
    f.clear();
    std::string cur;
    enum class St { FieldStart, Unquoted, Quoted, AfterQuote } st = St::FieldStart;
    for (std::size_t i = 0; i < rec.size(); ++i) {
        const char c = rec[i];
        switch (st) {
            case St::FieldStart:
                if (c == '"')      st = St::Quoted;
                else if (c == ',') f.push_back("");
                else             { cur += c; st = St::Unquoted; }
                break;
            case St::Unquoted:
                if (c == ',')      { f.push_back(cur); cur.clear(); st = St::FieldStart; }
                else if (c == '"') return false;                 // stray quote
                else               cur += c;
                break;
            case St::Quoted:
                if (c == '"') {
                    if (i + 1 < rec.size() && rec[i + 1] == '"') { cur += '"'; ++i; }
                    else st = St::AfterQuote;
                } else cur += c;
                break;
            case St::AfterQuote:
                if (c != ',') return false;                      // text after closing quote
                f.push_back(cur); cur.clear(); st = St::FieldStart;
                break;
        }
    }
    if (st == St::Quoted) return false;                          // never closed
    f.push_back(cur);
    return true;
}

std::string format_number(double v) {
    std::ostringstream os;
    os.imbue(std::locale::classic());      // always a '.' decimal point
    os.precision(15);                      // 15 significant digits round-trip a typed price
    os << v;
    return os.str();
}

// -- construction -----------------------------------------------------------

CsvStorage::CsvStorage(std::string dir) : dir_(std::move(dir)) {}

std::string CsvStorage::products_path()     const { return dir_ + "/products.csv"; }
std::string CsvStorage::suppliers_path()    const { return dir_ + "/suppliers.csv"; }
std::string CsvStorage::transactions_path() const { return dir_ + "/transactions.csv"; }

// -- load -------------------------------------------------------------------

LoadResult CsvStorage::load(Inventory& inv) const {
    LoadResult r;
    inv.clear();

    std::vector<Supplier>    sup;
    std::vector<Product>     prod;
    std::vector<Transaction> tx;
    std::vector<Record>      recs;
    std::vector<std::string> f;
    std::set<std::string>    seen;

    // ---- suppliers.csv ----
    if (!read_records(suppliers_path(), recs)) {
        r.warnings.push_back("suppliers.csv not found - starting with no suppliers");
    } else {
        check_header(recs, "suppliers.csv", kSuppliersHeader, r);
        for (std::size_t i = 1; i < recs.size(); ++i) {          // record 0 is the header
            if (recs[i].text.empty()) continue;
            if (!split_row(recs[i], "suppliers.csv", 3, f, r)) continue;
            const std::size_t ln = recs[i].line;
            if (!is_valid_id(f[0]))   { r.warnings.push_back(warn("suppliers.csv", ln, "invalid supplier_id")); continue; }
            if (f[1].empty())         { r.warnings.push_back(warn("suppliers.csv", ln, "empty name")); continue; }
            if (!seen.insert(f[0]).second) { r.warnings.push_back(warn("suppliers.csv", ln, "duplicate supplier_id " + f[0])); continue; }
            sup.push_back(Supplier{f[0], f[1], f[2]});
        }
    }

    // ---- products.csv ----
    recs.clear(); seen.clear();
    std::set<std::string> supplier_ids;
    for (const Supplier& s : sup) supplier_ids.insert(s.supplier_id);

    if (!read_records(products_path(), recs)) {
        r.warnings.push_back("products.csv not found - starting with an empty inventory");
    } else {
        check_header(recs, "products.csv", kProductsHeader, r);
        for (std::size_t i = 1; i < recs.size(); ++i) {
            if (recs[i].text.empty()) continue;
            if (!split_row(recs[i], "products.csv", 6, f, r)) continue;
            const std::size_t ln = recs[i].line;
            Product p;
            p.product_id  = f[0];
            p.name        = f[1];
            p.supplier_id = f[5];
            if (!to_int(f[2], p.quantity) || !to_double(f[3], p.price) || !to_int(f[4], p.min_stock)) {
                r.warnings.push_back(warn("products.csv", ln, "quantity, price or min_stock is not a number"));
                continue;
            }
            if (!is_valid_id(p.product_id)) { r.warnings.push_back(warn("products.csv", ln, "invalid product_id")); continue; }
            if (p.name.empty())             { r.warnings.push_back(warn("products.csv", ln, "empty name")); continue; }
            if (p.quantity < 0 || p.quantity > Inventory::kMaxQuantity)
                                            { r.warnings.push_back(warn("products.csv", ln, "quantity out of range")); continue; }
            if (p.price < 0.0)              { r.warnings.push_back(warn("products.csv", ln, "negative price")); continue; }
            if (p.min_stock < 0)            { r.warnings.push_back(warn("products.csv", ln, "negative min_stock")); continue; }
            if (!seen.insert(p.product_id).second)
                                            { r.warnings.push_back(warn("products.csv", ln, "duplicate product_id " + p.product_id)); continue; }
            if (!p.supplier_id.empty() && !supplier_ids.count(p.supplier_id))
                r.warnings.push_back("products.csv line " + std::to_string(ln) + ": supplier "
                                     + p.supplier_id + " does not exist (row kept)");
            prod.push_back(p);
        }
    }

    // ---- transactions.csv ----
    recs.clear(); seen.clear();
    std::map<std::string, long long> replayed;         // product_id -> net movement
    if (!read_records(transactions_path(), recs)) {
        r.warnings.push_back("transactions.csv not found - starting with an empty history");
    } else {
        check_header(recs, "transactions.csv", kTransactionsHeader, r);
        for (std::size_t i = 1; i < recs.size(); ++i) {
            if (recs[i].text.empty()) continue;
            if (!split_row(recs[i], "transactions.csv", 5, f, r)) continue;
            const std::size_t ln = recs[i].line;
            Transaction t;
            t.tx_id      = f[0];
            t.product_id = f[1];
            t.date       = f[4];
            if (!is_valid_id(t.tx_id))         { r.warnings.push_back(warn("transactions.csv", ln, "invalid tx_id")); continue; }
            if (!parse_tx_type(f[2], t.type))  { r.warnings.push_back(warn("transactions.csv", ln, "type must be IN or OUT")); continue; }
            if (!to_int(f[3], t.quantity))     { r.warnings.push_back(warn("transactions.csv", ln, "quantity is not a number")); continue; }
            if (t.quantity <= 0)               { r.warnings.push_back(warn("transactions.csv", ln, "quantity must be positive")); continue; }
            if (!is_valid_date(t.date))        { r.warnings.push_back(warn("transactions.csv", ln, "date must be YYYY-MM-DD")); continue; }
            if (!seen.insert(t.tx_id).second)  { r.warnings.push_back(warn("transactions.csv", ln, "duplicate tx_id " + t.tx_id)); continue; }
            replayed[t.product_id] += (t.type == TxType::In) ? t.quantity : -t.quantity;
            tx.push_back(t);
        }
    }

    // ---- cross-file consistency (warnings only, nothing is discarded) ----
    std::set<std::string> product_ids;
    for (const Product& p : prod) product_ids.insert(p.product_id);
    for (const auto& kv : replayed)
        if (!product_ids.count(kv.first))
            r.warnings.push_back("transactions.csv: movements for unknown product " + kv.first + " (kept as history)");
    if (!recs.empty())                       // only meaningful if a log exists
        for (const Product& p : prod) {
            const auto it = replayed.find(p.product_id);
            const long long logged = (it == replayed.end()) ? 0 : it->second;
            if (logged != p.quantity)
                r.warnings.push_back("products.csv: " + p.product_id + " quantity " + std::to_string(p.quantity)
                                     + " differs from the transaction log total " + std::to_string(logged)
                                     + " (file value kept)");
        }

    inv.load_raw(std::move(sup), std::move(prod), std::move(tx));
    return r;
}

// -- save -------------------------------------------------------------------

namespace {
/// Writes `body` to `tmp`. Returns "" on success.
std::string write_file(const std::string& tmp, const std::string& body) {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) return "cannot open " + tmp + " for writing";
    out << body;
    out.flush();
    if (!out) return "write failed for " + tmp;
    return "";
}
} // namespace

std::string CsvStorage::save(const Inventory& inv) const {
    std::ostringstream s, p, t;

    s << kSuppliersHeader << "\n";
    for (const Supplier& x : inv.suppliers())
        s << csv_quote(x.supplier_id) << ',' << csv_quote(x.name) << ','
          << csv_quote(x.contact) << '\n';

    p << kProductsHeader << "\n";
    for (const Product& x : inv.products())
        p << csv_quote(x.product_id) << ',' << csv_quote(x.name) << ','
          << x.quantity << ',' << format_number(x.price) << ',' << x.min_stock << ','
          << csv_quote(x.supplier_id) << '\n';

    t << kTransactionsHeader << "\n";
    for (const Transaction& x : inv.transactions())
        t << csv_quote(x.tx_id) << ',' << csv_quote(x.product_id) << ','
          << to_string(x.type) << ',' << x.quantity << ',' << csv_quote(x.date) << '\n';

    // Phase 1: write every temporary file. Nothing is replaced yet.
    const std::pair<std::string, std::string> files[] = {
        {transactions_path(), t.str()},
        {products_path(),     p.str()},
        {suppliers_path(),    s.str()},
    };
    std::error_code ec;
    for (const auto& fb : files) {
        const std::string err = write_file(fb.first + ".tmp", fb.second);
        if (!err.empty()) {
            for (const auto& g : files) std::filesystem::remove(g.first + ".tmp", ec);
            return err + " - existing files left unchanged";
        }
    }
    // Phase 2: replace the originals. std::filesystem::rename overwrites the
    // target in one step (MoveFileExW with REPLACE_EXISTING on Windows), so
    // there is never a moment without a data file on disk.
    for (const auto& fb : files) {
        std::filesystem::rename(fb.first + ".tmp", fb.first, ec);
        if (ec) return "could not replace " + fb.first + ": " + ec.message();
    }
    return "";
}

} // namespace inv
