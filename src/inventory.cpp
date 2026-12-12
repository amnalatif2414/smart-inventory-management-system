#include "inventory/inventory.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <iomanip>
#include <sstream>

namespace inv {

// -- enum and field helpers ---------------------------------------------------

std::string to_string(TxType t) { return t == TxType::In ? "IN" : "OUT"; }

bool parse_tx_type(const std::string& s, TxType& out) {
    if (s == "IN")  { out = TxType::In;  return true; }
    if (s == "OUT") { out = TxType::Out; return true; }
    return false;
}

std::string trim(const std::string& s) {
    const std::size_t b = s.find_first_not_of(" \t");
    if (b == std::string::npos) return "";
    const std::size_t e = s.find_last_not_of(" \t");
    return s.substr(b, e - b + 1);
}

bool is_valid_id(const std::string& id) {
    if (id.empty() || id.size() > 20) return false;
    for (char c : id) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (std::iscntrl(u) || c == ' ' || c == ',' || c == '"') return false;
    }
    return true;
}

bool is_valid_text(const std::string& text) {
    for (char c : text)
        if (std::iscntrl(static_cast<unsigned char>(c))) return false;
    return true;
}

bool is_valid_date(const std::string& d) {
    if (d.size() != 10 || d[4] != '-' || d[7] != '-') return false;
    for (std::size_t i : {0u, 1u, 2u, 3u, 5u, 6u, 8u, 9u})
        if (!std::isdigit(static_cast<unsigned char>(d[i]))) return false;
    const int y = std::stoi(d.substr(0, 4));
    const int m = std::stoi(d.substr(5, 2));
    const int day = std::stoi(d.substr(8, 2));
    if (y < 1900 || m < 1 || m > 12 || day < 1) return false;
    static const int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    const int max_day = (m == 2 && leap) ? 29 : kDays[m - 1];
    return day <= max_day;
}

const char* to_message(Status s) {
    switch (s) {
        case Status::Ok:                return "OK";
        case Status::DuplicateId:       return "a record with that ID already exists";
        case Status::NotFound:          return "no record with that ID";
        case Status::InvalidField:      return "a field is empty, out of range or contains invalid characters";
        case Status::NonPositiveQty:    return "quantity must be greater than zero";
        case Status::InsufficientStock: return "not enough stock on hand for that movement";
        case Status::UnknownSupplier:   return "no supplier with that ID - add the supplier first or leave it blank";
        case Status::SupplierInUse:     return "supplier is still linked to one or more products";
        case Status::QuantityTooLarge:  return "quantity is too large";
        case Status::NothingToUndo:     return "nothing to undo";
    }
    return "unknown status";
}

namespace {
std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

/// Validation shared by add_product() and edit_product().
bool product_fields_ok(const Product& p) {
    return is_valid_id(p.product_id) && !trim(p.name).empty() && is_valid_text(p.name)
        && p.min_stock >= 0 && p.price >= 0.0 && p.price < 1e12   // also rejects NaN
        && (p.supplier_id.empty() || is_valid_id(p.supplier_id));
}

bool supplier_fields_ok(const Supplier& s) {
    return is_valid_id(s.supplier_id) && !trim(s.name).empty()
        && is_valid_text(s.name) && is_valid_text(s.contact);
}
} // namespace

void Inventory::reindex() {
    product_ix_.clear();
    supplier_ix_.clear();
    for (std::size_t i = 0; i < products_.size(); ++i)  product_ix_[products_[i].product_id] = i;
    for (std::size_t i = 0; i < suppliers_.size(); ++i) supplier_ix_[suppliers_[i].supplier_id] = i;
}

// -- undo -------------------------------------------------------------------

void Inventory::checkpoint(const std::string& label) {
    undo_stack_.push_back(Snapshot{label, suppliers_, products_, transactions_});
    if (undo_stack_.size() > kMaxUndo) undo_stack_.pop_front();   // bounded memory
}

Status Inventory::undo() {
    if (undo_stack_.empty()) return Status::NothingToUndo;
    Snapshot& s   = undo_stack_.back();
    suppliers_    = std::move(s.suppliers);
    products_     = std::move(s.products);
    transactions_ = std::move(s.transactions);
    undo_stack_.pop_back();
    reindex();             // the restored vectors have different positions
    return Status::Ok;
}

std::string Inventory::undo_label() const {
    return undo_stack_.empty() ? std::string() : undo_stack_.back().label;
}

// -- products ---------------------------------------------------------------

Status Inventory::add_product(const Product& p) {
    if (!product_fields_ok(p) || p.quantity < 0)         return Status::InvalidField;
    if (product_ix_.count(p.product_id))                 return Status::DuplicateId;
    if (!p.supplier_id.empty() && !find_supplier(p.supplier_id)) return Status::UnknownSupplier;

    checkpoint("add product " + p.product_id);
    products_.push_back(p);                              // vector takes ownership
    product_ix_[p.product_id] = products_.size() - 1;    // index, never a pointer
    return Status::Ok;
}

Status Inventory::edit_product(const Product& p) {
    if (!find_product(p.product_id)) return Status::NotFound;
    if (!product_fields_ok(p))       return Status::InvalidField;
    if (!p.supplier_id.empty() && !find_supplier(p.supplier_id)) return Status::UnknownSupplier;

    checkpoint("edit product " + p.product_id);
    Product* e = find_product(p.product_id);   // looked up AFTER checkpoint (no vector growth, but be strict)
    // quantity deliberately not copied -- owned by the transaction log
    e->name        = p.name;
    e->price       = p.price;
    e->min_stock   = p.min_stock;
    e->supplier_id = p.supplier_id;
    return Status::Ok;
}

Status Inventory::remove_product(const std::string& id) {
    auto it = product_ix_.find(id);
    if (it == product_ix_.end()) return Status::NotFound;

    checkpoint("remove product " + id);
    products_.erase(products_.begin() + static_cast<std::ptrdiff_t>(it->second));
    // cascade: drop the product's movements so the log has no dangling rows
    transactions_.erase(std::remove_if(transactions_.begin(), transactions_.end(),
                            [&id](const Transaction& t) { return t.product_id == id; }),
                        transactions_.end());
    reindex();                 // indices after the erased one have shifted
    return Status::Ok;
}

Product* Inventory::find_product(const std::string& id) {
    auto it = product_ix_.find(id);
    return it == product_ix_.end() ? nullptr : &products_[it->second];
}
const Product* Inventory::find_product(const std::string& id) const {
    auto it = product_ix_.find(id);
    return it == product_ix_.end() ? nullptr : &products_[it->second];
}

// -- suppliers --------------------------------------------------------------

Status Inventory::add_supplier(const Supplier& s) {
    if (!supplier_fields_ok(s))            return Status::InvalidField;
    if (supplier_ix_.count(s.supplier_id)) return Status::DuplicateId;
    checkpoint("add supplier " + s.supplier_id);
    suppliers_.push_back(s);
    supplier_ix_[s.supplier_id] = suppliers_.size() - 1;
    return Status::Ok;
}

Status Inventory::edit_supplier(const Supplier& s) {
    if (!find_supplier(s.supplier_id)) return Status::NotFound;
    if (!supplier_fields_ok(s))        return Status::InvalidField;
    checkpoint("edit supplier " + s.supplier_id);
    Supplier* e = find_supplier(s.supplier_id);
    e->name    = s.name;
    e->contact = s.contact;
    return Status::Ok;
}

Status Inventory::remove_supplier(const std::string& id) {
    auto it = supplier_ix_.find(id);
    if (it == supplier_ix_.end())     return Status::NotFound;
    if (products_of_supplier(id) > 0) return Status::SupplierInUse;   // would leave dangling links
    checkpoint("remove supplier " + id);
    suppliers_.erase(suppliers_.begin() + static_cast<std::ptrdiff_t>(it->second));
    reindex();
    return Status::Ok;
}

Supplier* Inventory::find_supplier(const std::string& id) {
    auto it = supplier_ix_.find(id);
    return it == supplier_ix_.end() ? nullptr : &suppliers_[it->second];
}
const Supplier* Inventory::find_supplier(const std::string& id) const {
    auto it = supplier_ix_.find(id);
    return it == supplier_ix_.end() ? nullptr : &suppliers_[it->second];
}

std::size_t Inventory::products_of_supplier(const std::string& supplier_id) const {
    return static_cast<std::size_t>(std::count_if(products_.begin(), products_.end(),
        [&supplier_id](const Product& p) { return p.supplier_id == supplier_id; }));
}

// -- transactions -----------------------------------------------------------

std::string Inventory::next_transaction_id() const {
    long long highest = 0;
    for (const Transaction& t : transactions_) {
        // only IDs of our own form "T" + digits take part
        if (t.tx_id.size() < 2 || t.tx_id[0] != 'T' || t.tx_id.size() > 12) continue;
        bool digits = true;
        for (std::size_t i = 1; i < t.tx_id.size(); ++i)
            if (!std::isdigit(static_cast<unsigned char>(t.tx_id[i]))) { digits = false; break; }
        if (digits) highest = std::max(highest, std::stoll(t.tx_id.substr(1)));
    }
    std::ostringstream os;
    os << "T" << std::setw(5) << std::setfill('0') << (highest + 1);
    return os.str();
}

Status Inventory::record_transaction(const std::string& product_id, TxType type,
                                     int qty, const std::string& date) {
    if (qty <= 0) return Status::NonPositiveQty;
    if (!is_valid_date(date)) return Status::InvalidField;

    const Product* p = find_product(product_id);
    if (!p) return Status::NotFound;

    // check overflow BEFORE adding: signed overflow is undefined behaviour
    if (type == TxType::In && qty > kMaxQuantity - p->quantity) return Status::QuantityTooLarge;
    if (type == TxType::Out && qty > p->quantity) return Status::InsufficientStock;  // never negative

    checkpoint(to_string(type) + " " + std::to_string(qty) + " x " + product_id);
    Product* m = find_product(product_id);
    m->quantity += (type == TxType::In) ? qty : -qty;

    Transaction t;
    t.tx_id      = next_transaction_id();
    t.product_id = product_id;
    t.type       = type;
    t.quantity   = qty;
    t.date       = date;
    transactions_.push_back(t);
    return Status::Ok;
}

// -- queries and reports ----------------------------------------------------

std::vector<Product> Inventory::search(const std::string& raw) const {
    std::vector<Product> out;
    const std::string text = trim(raw);
    if (text.empty()) return out;
    const std::string needle = lower(text);
    for (const Product& p : products_)
        if (lower(p.product_id) == needle || lower(p.name).find(needle) != std::string::npos)
            out.push_back(p);
    return out;
}

std::vector<Product> Inventory::sorted(SortKey key) const {
    std::vector<Product> out = products_;      // a copy: the stored order never changes
    // Each comparator breaks ties on the ID, so the order is fully determined.
    switch (key) {
        case SortKey::Name:
            std::sort(out.begin(), out.end(), [](const Product& a, const Product& b) {
                const std::string la = lower(a.name), lb = lower(b.name);   // case-insensitive
                return la != lb ? la < lb : a.product_id < b.product_id;
            });
            break;
        case SortKey::Quantity:
            std::sort(out.begin(), out.end(), [](const Product& a, const Product& b) {
                return a.quantity != b.quantity ? a.quantity < b.quantity
                                                : a.product_id < b.product_id;
            });
            break;
        case SortKey::Id:
            std::sort(out.begin(), out.end(), [](const Product& a, const Product& b) {
                return a.product_id < b.product_id;
            });
            break;
    }
    return out;
}

std::vector<Product> Inventory::low_stock() const {
    std::vector<Product> out;
    for (const Product& p : products_)
        if (p.quantity <= p.min_stock) out.push_back(p);
    return out;
}

std::vector<Transaction> Inventory::history_for(const std::string& product_id) const {
    std::vector<Transaction> out;
    for (const Transaction& t : transactions_)
        if (t.product_id == product_id) out.push_back(t);
    return out;    // already chronological: the log is append-only
}

double Inventory::stock_value() const {
    double v = 0.0;
    for (const Product& p : products_) v += p.quantity * p.price;
    return v;
}

long long Inventory::units_on_hand() const {
    long long n = 0;                     // long long: many large stocks cannot overflow
    for (const Product& p : products_) n += p.quantity;
    return n;
}

// -- bulk -------------------------------------------------------------------

void Inventory::load_raw(std::vector<Supplier> s, std::vector<Product> p,
                         std::vector<Transaction> t) {
    suppliers_    = std::move(s);
    products_     = std::move(p);
    transactions_ = std::move(t);
    undo_stack_.clear();
    reindex();
}

void Inventory::clear() {
    suppliers_.clear(); products_.clear(); transactions_.clear();
    product_ix_.clear(); supplier_ix_.clear();
    undo_stack_.clear();
}

} // namespace inv
