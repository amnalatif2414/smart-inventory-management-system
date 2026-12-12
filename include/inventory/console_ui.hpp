#ifndef INVENTORY_CONSOLE_UI_HPP
#define INVENTORY_CONSOLE_UI_HPP

// ---------------------------------------------------------------------------
// console_ui.hpp -- the interface layer.
// Holds no data of its own: it reads the menu choice, validates the input and
// calls into Inventory and CsvStorage. After every successful change the data
// is saved straight away (auto-save), so closing the window loses nothing.
// ---------------------------------------------------------------------------

#include "inventory/csv_storage.hpp"
#include "inventory/inventory.hpp"

#include <string>

namespace inv {

class ConsoleUI {
public:
    ConsoleUI(Inventory& inv, const CsvStorage& store);
    void run();                        ///< main menu loop; returns on 0 or end of input

private:
    void show_menu() const;
    void dispatch(const std::string& choice, bool& running);

    void add_product();
    void edit_product();
    void remove_product();
    void movement(TxType type);
    void do_search();
    void do_sort();
    void stock_report() const;
    void low_stock_report() const;
    void history() const;
    void list_suppliers() const;
    void add_supplier();
    void edit_supplier();
    void remove_supplier();
    void undo();
    void save_now() const;

    /// Prints the outcome of a change and, if it succeeded, saves at once.
    void after_change(Status st, const std::string& ok_text);

    Inventory&        inv_;
    const CsvStorage& store_;
};

} // namespace inv
#endif
