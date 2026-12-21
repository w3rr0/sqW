/**
 * @file CreateStmt.hpp
 * @brief Implementation of the CREATE TABLE statement (and CREATE TABLE ... AS SELECT).
 */
#pragma once
#include "Statement.hpp"
#include "ColumnDef.hpp"
#include "SelectStmt.hpp"
#include <memory>
#include <vector>

/**
 * @class CreateStmt
 * @brief Class that represents and manages the execution of a SQL CREATE TABLE statement.
 */
class CreateStmt : public Statement {
private:
    std::string tableName;
    std::vector<ColumnDef> columns;
    std::unique_ptr<SelectStmt> asSelect;

public:
    /**
     * @brief Constructs a new CreateStmt object with explicit column definitions.
     */
    CreateStmt(std::string name, std::vector<ColumnDef> cols)
        : tableName(std::move(name)), columns(std::move(cols)), asSelect(nullptr) {}

    /**
     * @brief Constructs a CREATE TABLE ... AS SELECT (CTAS) statement.
     */
    CreateStmt(std::string name, std::unique_ptr<SelectStmt> selectQuery)
        : tableName(std::move(name)), asSelect(std::move(selectQuery)) {}

    void execute() override;
    const std::string& getTableName() const { return tableName; }
    const std::vector<ColumnDef>& getColumns() const { return columns; }
    const SelectStmt* getAsSelect() const { return asSelect.get(); }
};
