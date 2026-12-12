// Entry point: wires the three layers together and starts the menu loop.
//
// Usage:  inventory [data-directory]
//   The three CSV files are read from and written to data-directory
//   (default: the current working directory). The directory is created if it
//   does not exist yet.
#include "inventory/console_ui.hpp"

#include <filesystem>
#include <iostream>
#include <string>
#include <system_error>

int main(int argc, char* argv[]) {
    std::string dir = ".";
    if (argc > 1) {
        const std::string arg = argv[1];
        if (arg == "-h" || arg == "--help") {
            std::cout << "Usage: inventory [data-directory]\n"
                         "  Reads and writes products.csv, suppliers.csv and transactions.csv\n"
                         "  in data-directory (default: current directory).\n";
            return 0;
        }
        dir = arg;
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (ec) { std::cerr << "  ! cannot use directory " << dir << ": " << ec.message() << "\n"; return 1; }
    }

    inv::Inventory  inventory;
    inv::CsvStorage storage(dir);

    const inv::LoadResult r = storage.load(inventory);
    for (const std::string& w : r.warnings) std::cout << "  ~ " << w << "\n";

    auto plural = [](std::size_t n, const char* word) {
        return std::to_string(n) + " " + word + (n == 1 ? "" : "s");
    };
    std::cout << "  > loaded " << plural(inventory.products().size(),     "product")
              << ", "          << plural(inventory.suppliers().size(),    "supplier")
              << ", "          << plural(inventory.transactions().size(), "transaction")
              << " from " << dir << "\n";

    inv::ConsoleUI ui(inventory, storage);
    ui.run();
    return 0;
}
