#include "ast/CreateStmt.hpp"
#include "ast/Expr.hpp"
#include <iostream>
#include "storage/Database.hpp"
#include "storage/Cell.hpp"
#include <stdexcept>

extern Database db;
extern std::vector<std::string> gui_log;
extern std::string gui_error;

// helper method for mapping our data types from the storage
Cell::Type mapUserType(const std::string& type) {
    if (type == "INT" || type == "INTEGER") return Cell::INT;
    if (type == "DOUBLE" || type == "FLOAT" || type == "NUMERIC") return Cell::DOUBLE;
    if (type == "TEXT" || type == "STRING" || type == "VARCHAR") return Cell::TEXT;
    if (type == "BOOL" || type == "BOOLEAN") return Cell::BOOL;

    return Cell::NULL_TYPE;
}

void CreateStmt::execute() {
    try {
        if (asSelect) {
            // Evaluate SELECT first so we don't create an empty table if the query fails
            if (db.hasTable(tableName)) {
                throw std::invalid_argument("Table '" + tableName + "' already exists.");
            }

            SelectStmt::QueryResult res = asSelect->evaluateResult();
            if (res.headers.empty()) {
                throw std::invalid_argument("CREATE TABLE AS SELECT produced no columns.");
            }

            db.createTable(tableName);
            Table& table = db.getTable(tableName);

            std::vector<Cell::Type> resolvedTypes;
            resolvedTypes.reserve(res.headers.size());
            for (size_t i = 0; i < res.headers.size(); ++i) {
                Cell::Type colType = (i < res.columnTypes.size()) ? res.columnTypes[i] : Cell::NULL_TYPE;
                if (colType == Cell::NULL_TYPE) {
                    colType = Cell::TEXT; // Storage columns cannot be NULL_TYPE
                }
                resolvedTypes.push_back(colType);
                table.addColumn(res.headers[i], colType);
            }

            for (const auto& row : res.rows) {
                std::vector<Cell> coercedRow;
                coercedRow.reserve(resolvedTypes.size());
                for (size_t i = 0; i < resolvedTypes.size(); ++i) {
                    Cell c = (i < row.size()) ? row[i] : Cell();
                    coercedRow.push_back(coerceCellToType(c, resolvedTypes[i]));
                }
                table.insertRow(coercedRow);
            }

            std::string msg = "CREATED TABLE " + tableName + " AS SELECT (" + std::to_string(res.rows.size()) + " rows)";
            gui_log.push_back(msg);
            return;
        }

        db.createTable(tableName);

        Table& table = db.getTable(tableName);

        std::string msg = "CREATED TABLE " + tableName;
        gui_log.push_back(msg);

        // adding columns
        for (const auto& col : columns) {
            Cell::Type storageType = mapUserType(col.type);
            table.addColumn(col.name, storageType);
        }

    } catch (const std::exception& e) {
        gui_error = e.what();
        gui_log.push_back("Error: " + gui_error);
    }
}
