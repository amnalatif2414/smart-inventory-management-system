#ifndef INVENTORY_CSV_STORAGE_HPP
#define INVENTORY_CSV_STORAGE_HPP

// ---------------------------------------------------------------------------
// csv_storage.hpp -- the data layer's file I/O (Phase 1, section 4).
//
// Three CSV files, each with a header row and one record per line. Fields that
// contain a comma, a quote or a newline are quoted, and an embedded quote is
// doubled (RFC 4180). A quoted field may span several physical lines.
//
// Failure policy
//   * a missing file yields an empty collection with a warning;
//   * a row that is malformed (wrong column count, bad quoting, non-numeric or
//     out-of-range number, invalid ID or date, duplicate key) is skipped with a
//     warning naming its line number; the good rows are kept;
//   * consistency problems that do not lose data (a product that names an
//     unknown supplier, a transaction for an unknown product, a stored quantity
//     that disagrees with the transaction log) are reported as warnings only.
//
// Save policy (Phase 3)
//   All three files are first written completely to "<file>.tmp". Only when all
//   three temporary files were written successfully are they renamed over the
//   originals with std::filesystem::rename, which replaces the target in one
//   step on both Windows and POSIX. If any write fails, the temporary files are
//   discarded and the existing data files are left untouched.
// ---------------------------------------------------------------------------

#include "inventory/inventory.hpp"

#include <string>
#include <vector>

namespace inv {

struct LoadResult {
    bool                     ok = true;      ///< false only if a file exists but cannot be read
    std::vector<std::string> warnings;
};

class CsvStorage {
public:
    /// @param dir  directory holding products.csv, suppliers.csv, transactions.csv
    explicit CsvStorage(std::string dir = ".");

    LoadResult  load(Inventory& inv) const;
    std::string save(const Inventory& inv) const;   ///< "" on success, else an error message

    const std::string& dir() const { return dir_; }
    std::string products_path()     const;
    std::string suppliers_path()    const;
    std::string transactions_path() const;

private:
    std::string dir_;
};

// -- exposed for the unit tests ---------------------------------------------
std::string              csv_quote(const std::string& raw);
std::vector<std::string> csv_split(const std::string& line);   ///< lenient

/// Strict split: returns false for bad quoting (a quote inside an unquoted
/// field, text after a closing quote, or a quote that is never closed).
bool csv_split_strict(const std::string& record, std::vector<std::string>& fields);

/// Formats a price so that it reads back as the same value (no "1.2e+06").
std::string format_number(double v);

} // namespace inv
#endif
