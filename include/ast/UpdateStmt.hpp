/**
 * @file UpdateStmt.hpp
 * @brief Implementation of the UPDATE statement execution logic.
 */
#pragma once
#include "Statement.hpp"
#include "WhereClause.hpp"
#include "Expr.hpp"
#include <memory>
#include <map>
#include <vector>

/**
 * @class UpdateStmt
 * @brief Class that represents and manages the execution of a SQL UPDATE statement.
 */
class UpdateStmt : public Statement {
public:
    struct ExprAssignment {
        std::string column;
        std::shared_ptr<Expr> expr;
    };

private:
    std::string tableName;
    std::unique_ptr<WhereClause> where;
    std::map<std::string, std::string> columnsToUpdate;
    std::vector<ExprAssignment> exprAssignments;

public:
    /**
     * @brief Constructor for a single column update (legacy string literal API).
     */
    UpdateStmt(std::string name, std::string col, std::string val) {
        this->tableName = std::move(name);
        columnsToUpdate[std::move(col)] = std::move(val);
        this->where = nullptr;
    }

    /**
     * @brief Constructor for updating multiple columns at once (legacy string literal API).
     */
    UpdateStmt(std::string name, std::map<std::string, std::string> updates) {
        this->tableName = std::move(name);
        this->columnsToUpdate = std::move(updates);
        this->where = nullptr;
    }

    /**
     * @brief Constructor for expression-based multi-column updates (e.g. SET cena = cena * 1.1).
     */
    UpdateStmt(std::string name, std::vector<ExprAssignment> assignments)
        : tableName(std::move(name)), where(nullptr), exprAssignments(std::move(assignments)) {}

    // setter
    void setWhere(std::unique_ptr<WhereClause> w) {
        where = std::move(w);
    }

    void execute() override;

    // getters
    const std::string& getTableName() const { return tableName; }
    const std::map<std::string, std::string>& getUpdates() const { return columnsToUpdate; }
    const std::vector<ExprAssignment>& getExprAssignments() const { return exprAssignments; }
    const WhereClause* getWhere() const { return where.get(); }
};
