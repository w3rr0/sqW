#include "ast/UpdateStmt.hpp"
#include <iostream>
#include <vector>
#include <storage/Database.hpp>

extern Database db;
extern std::vector<std::string> gui_log;
extern std::string gui_error;

// method for cleaning '' / ""
static std::string clearQuotes(std::string s) {
    if (s.size() >= 2 && ((s.front() == '\'' && s.back() == '\'') || (s.front() == '\"' && s.back() == '\"'))) {
        return s.substr(1, s.size() - 2);
    }
    return s;
}

// helper method that creates a Cell object with the correct type
Cell createCellUpdate(const std::string& val, Cell::Type type) {
    std::string clean = clearQuotes(val);
    std::string lowerVal = clean;

    for (auto& c : lowerVal) {
        c = (unsigned char)std::tolower(c);
    }

    if (lowerVal == "null") {
        return Cell();
    }

    if (type == Cell::INT) return Cell(std::stoi(clean));
    if (type == Cell::DOUBLE) return Cell(std::stod(clean));
    if (type == Cell::BOOL) return Cell(clean == "true" || clean == "1");
    return Cell(clean); // TEXT
}

void UpdateStmt::execute() {
    try {
        Table& table = db.getTable(tableName);
        int updateCount = 0;

        if (where) {
            where->prepare(table);
        }

        const size_t totalRows = table.getRowCount();

        if (!exprAssignments.empty()) {
            struct PreparedExprUpdate {
                Column* col;
                Cell::Type targetType;
                std::shared_ptr<Expr> expr;
            };

            std::vector<PreparedExprUpdate> prepared;
            prepared.reserve(exprAssignments.size());
            for (const auto& assign : exprAssignments) {
                Column& col = table.getColumn(assign.column);
                assign.expr->prepare(table);
                prepared.push_back({&col, col.getType(), assign.expr});
            }

            std::vector<Cell> evaluatedValues;
            evaluatedValues.reserve(prepared.size());

            for (size_t i = 0; i < totalRows; ++i) {
                if (table.isDeleted(i)) continue;
                if (!where || where->evaluate(table, i)) {
                    // Evaluate all RHS expressions against the pre-update row first (SQL semantics)
                    evaluatedValues.clear();
                    for (const auto& upd : prepared) {
                        Cell raw = upd.expr->evaluateRow(table, i);
                        evaluatedValues.push_back(coerceCellToType(raw, upd.targetType));
                    }
                    for (size_t k = 0; k < prepared.size(); ++k) {
                        prepared[k].col->set(i, evaluatedValues[k]);
                    }
                    updateCount++;
                }
            }
        } else {
            struct PreparedUpdate {
                Column& col;
                Cell newValue;
            };

            std::vector<PreparedUpdate> preparedUpdates;
            preparedUpdates.reserve(columnsToUpdate.size());
            for (auto const& [colName, newVal] : columnsToUpdate) {
                Column& col = table.getColumn(colName);
                preparedUpdates.push_back({col, createCellUpdate(newVal, col.getType())});
            }

            for (size_t i = 0; i < totalRows; i++) {
                if (table.isDeleted(i)) continue;

                if (!where || where->evaluate(table, i)) {
                    for (auto& upd : preparedUpdates) {
                        upd.col.set(i, upd.newValue);
                    }
                    updateCount++;
                }
            }
        }

        std::string msg = "UPDATED " + std::to_string(updateCount) + " rows";
        gui_log.push_back(msg);

    } catch (const std::exception& e) {
        gui_error = e.what();
        gui_log.push_back("Error: " + gui_error);
    }
}
