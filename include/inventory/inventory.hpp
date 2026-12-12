#ifndef INVENTORY_INVENTORY_HPP
#define INVENTORY_INVENTORY_HPP

// ---------------------------------------------------------------------------
// inventory.hpp -- the logic layer.
//
// MEMORY MODEL (Phase 1, section 3)
//   Inventory OWNS every record, by value, in std::vector members. Lifetime is
//   handled by RAII; there is no new/delete in this project. Lookup is O(1)
//   through unordered_map<string, size_t> holding INDICES, because a pointer
//   into a vector is invalidated when the vector reallocates, whereas an index
//   stays meaningful and is repaired after an erase.
//
//   find_product() / find_supplier() return a NON-OWNING, BORROWED pointer.
//   Do not delete it and do not hold it across any call that adds or removes a
//   record. nullptr means "not found".
//
// REFERENTIAL INTEGRITY (Phase 3)
//   * a product's supplier_id must be empty or name an existing supplier;
//   * a supplier that is still referenced by a product cannot be removed;
//   * removing a product also removes its transactions, so transactions.csv
//     never points at a product that no longer exists.
//
// UNDO (Phase 3)
//   Before every successful change the three collections are copied into a
//   snapshot (memento pattern) on a bounded stack of kMaxUndo entries. undo()
//   restores the latest snapshot. For a small shop (hundreds of records) a
//   full copy is cheap and far simpler, and therefore safer, than writing an
//   inverse operation for every command.
// ---------------------------------------------------------------------------

#include "inventory/types.hpp"

#include <cstddef>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace inv {

/// Result of an operation. Expected user errors are returned, never thrown.
enum class Status {
    Ok,
    DuplicateId,        ///< a record with that key already exists
    NotFound,           ///< no record with that key
    InvalidField,       ///< bad ID, empty name, control character, negative price/threshold, bad date
    NonPositiveQty,     ///< a movement of zero or fewer units
    InsufficientStock,  ///< an OUT movement larger than the stock on hand
    UnknownSupplier,    ///< product refers to a supplier that does not exist   (Phase 3)
    SupplierInUse,      ///< supplier still referenced by at least one product  (Phase 3)
    QuantityTooLarge,   ///< an IN movement would overflow the stock counter    (Phase 3)
    NothingToUndo       ///< the undo stack is empty                            (Phase 3)
};

const char* to_message(Status s);

enum class SortKey { Name, Quantity, Id };

class Inventory {
public:
    static constexpr std::size_t kMaxUndo = 20;     ///< depth of the undo stack
    static constexpr int         kMaxQuantity = 1000000000;   ///< stock ceiling

    // ---- products ---------------------------------------------------------
    Status add_product(const Product& p);

    /// Updates the descriptive fields only. `p.quantity` is IGNORED: stock
    /// changes exclusively through record_transaction(), so the transaction
    /// log stays the single source of truth for every quantity.
    Status edit_product(const Product& p);

    /// Removes the product AND its transactions (cascade), see header comment.
    Status remove_product(const std::string& product_id);

    Product*       find_product(const std::string& id);        ///< borrowed
    const Product* find_product(const std::string& id) const;  ///< borrowed

    // ---- suppliers --------------------------------------------------------
    Status add_supplier(const Supplier& s);
    Status edit_supplier(const Supplier& s);                    ///< Phase 3
    Status remove_supplier(const std::string& supplier_id);     ///< Phase 3, refused while in use
    Supplier*       find_supplier(const std::string& id);
    const Supplier* find_supplier(const std::string& id) const;
    std::size_t products_of_supplier(const std::string& supplier_id) const;

    // ---- transactions -----------------------------------------------------
    /// Apply a stock movement and append it to the log. The only way a
    /// quantity ever changes. An OUT larger than the stock on hand is refused.
    Status record_transaction(const std::string& product_id, TxType type,
                              int qty, const std::string& date);

    // ---- undo (Phase 3) ---------------------------------------------------
    Status      undo();
    bool        can_undo() const { return !undo_stack_.empty(); }
    std::string undo_label() const;     ///< description of what undo() reverts

    // ---- queries and reports ---------------------------------------------
    std::vector<Product> search(const std::string& text) const;   ///< by ID or name
    std::vector<Product> sorted(SortKey key) const;
    std::vector<Product> low_stock() const;                       ///< qty <= min_stock
    std::vector<Transaction> history_for(const std::string& product_id) const;
    double stock_value() const;                                   ///< sum of qty * price
    long long units_on_hand() const;

    // ---- accessors --------------------------------------------------------
    const std::vector<Product>&     products()     const { return products_; }
    const std::vector<Supplier>&    suppliers()    const { return suppliers_; }
    const std::vector<Transaction>& transactions() const { return transactions_; }

    /// Used by CsvStorage after a load: replaces the contents wholesale so
    /// that saved quantities are not re-derived by replaying the log. Clears
    /// the undo stack, because there is nothing before a freshly loaded state.
    void load_raw(std::vector<Supplier> s, std::vector<Product> p,
                  std::vector<Transaction> t);
    void clear();
    bool empty() const { return products_.empty() && suppliers_.empty(); }

    /// Next free ID of the form T00001. Uses the highest number already in the
    /// log + 1 (not the log size), so IDs stay unique even after rows were
    /// removed or skipped while loading.
    std::string next_transaction_id() const;

private:
    struct Snapshot {
        std::string              label;
        std::vector<Supplier>    suppliers;
        std::vector<Product>     products;
        std::vector<Transaction> transactions;
    };

    void reindex();
    void checkpoint(const std::string& label);   ///< push a snapshot before a change

    std::vector<Supplier>    suppliers_;
    std::vector<Product>     products_;
    std::vector<Transaction> transactions_;              ///< append-only (except cascade delete)

    std::unordered_map<std::string, std::size_t> product_ix_;
    std::unordered_map<std::string, std::size_t> supplier_ix_;

    std::deque<Snapshot> undo_stack_;                    ///< newest at the back
};

} // namespace inv
#endif
