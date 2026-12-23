/**
 * @file Expr.hpp
 * @brief Expression AST hierarchy for arithmetic, scalar functions, aggregates, and scalar subqueries.
 */
#pragma once

#include <memory>
#include <string>
#include <vector>
#include "storage/Cell.hpp"
#include "storage/Table.hpp"

class SelectStmt;

/**
 * @brief Converts a Cell to a target storage column type where compatible (e.g. INT <-> DOUBLE).
 */
Cell coerceCellToType(const Cell& cell, Cell::Type targetType);

/**
 * @brief Resolves a column name (qualified like "u.id" or unqualified like "name") against a Table.
 * Throws std::invalid_argument on missing or ambiguous column names.
 */
size_t resolveColumnIndex(const Table& table, const std::string& colName);

/**
 * @brief RAII guard setting an active single-table alias (e.g. FROM users u without JOIN) during prepare().
 */
class SingleTableAliasScope {
private:
    std::string prevAlias;
public:
    explicit SingleTableAliasScope(const std::string& alias);
    ~SingleTableAliasScope();
};

/**
 * @class Expr
 * @brief Abstract base class for SQL expressions evaluated in row or group context.
 */
class Expr {
public:
    virtual ~Expr() = default;

    /** @brief Prepares cached column indices or subquery results for a table. */
    virtual void prepare(const Table& table) const {}

    /** @brief Evaluates the expression for a single row by index in the table. */
    virtual Cell evaluateRow(const Table& table, size_t rowIndex) const = 0;

    /** @brief Evaluates the expression for a materialized row vector. */
    virtual Cell evaluateRow(const Table& table, const std::vector<Cell>& row) const = 0;

    /** @brief Evaluates the expression over a group of row indices (GROUP BY / HAVING). */
    virtual Cell evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const {
        if (groupRows.empty()) return Cell();
        return evaluateRow(table, groupRows[0]);
    }

    /** @brief Returns true if this expression subtree contains an aggregate function. */
    virtual bool containsAggregate() const { return false; }

    /** @brief Infers the likely Cell::Type of this expression for schema creation (CTAS). */
    virtual Cell::Type inferType(const Table& table) const { return Cell::NULL_TYPE; }

    /** @brief Default column header name when no AS alias is specified. */
    virtual std::string defaultName() const = 0;
};

/**
 * @class LiteralExpr
 * @brief Represents a constant SQL literal (INT, DOUBLE, TEXT, BOOL, NULL).
 */
class LiteralExpr : public Expr {
private:
    Cell value;
    std::string displayText;

public:
    explicit LiteralExpr(Cell val, std::string text = "");

    Cell evaluateRow(const Table& table, size_t rowIndex) const override;
    Cell evaluateRow(const Table& table, const std::vector<Cell>& row) const override;
    Cell evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const override;
    Cell::Type inferType(const Table& table) const override { return value.getType(); }
    std::string defaultName() const override { return displayText; }
    const Cell& getValue() const { return value; }
};

/**
 * @class ColumnExpr
 * @brief References a column in the current table (with fallback for unquoted true/false literals).
 */
class ColumnExpr : public Expr {
private:
    std::string colName;

    mutable const Table* cachedTable = nullptr;
    mutable size_t cachedColIdx = size_t(-1);
    mutable bool isBoolLiteral = false;
    mutable bool boolLiteralVal = false;
    mutable bool prepared = false;

public:
    explicit ColumnExpr(std::string name) : colName(std::move(name)) {}

    void prepare(const Table& table) const override;
    Cell evaluateRow(const Table& table, size_t rowIndex) const override;
    Cell evaluateRow(const Table& table, const std::vector<Cell>& row) const override;
    Cell::Type inferType(const Table& table) const override;
    std::string defaultName() const override { return colName; }
    const std::string& getColumnName() const { return colName; }
};

/**
 * @class UnaryExpr
 * @brief Handles unary arithmetic operators (+expr, -expr).
 */
class UnaryExpr : public Expr {
private:
    char op;
    std::shared_ptr<Expr> operand;

    Cell applyUnary(const Cell& val) const;

public:
    UnaryExpr(char oper, std::shared_ptr<Expr> expr)
        : op(oper), operand(std::move(expr)) {}

    void prepare(const Table& table) const override;
    Cell evaluateRow(const Table& table, size_t rowIndex) const override;
    Cell evaluateRow(const Table& table, const std::vector<Cell>& row) const override;
    Cell evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const override;
    bool containsAggregate() const override { return operand && operand->containsAggregate(); }
    Cell::Type inferType(const Table& table) const override;
    std::string defaultName() const override;
};

/**
 * @class BinaryExpr
 * @brief Handles binary arithmetic operators (+, -, *, /).
 */
class BinaryExpr : public Expr {
private:
    char op;
    std::shared_ptr<Expr> left;
    std::shared_ptr<Expr> right;

    Cell applyBinary(const Cell& lhs, const Cell& rhs) const;

public:
    BinaryExpr(char oper, std::shared_ptr<Expr> l, std::shared_ptr<Expr> r)
        : op(oper), left(std::move(l)), right(std::move(r)) {}

    void prepare(const Table& table) const override;
    Cell evaluateRow(const Table& table, size_t rowIndex) const override;
    Cell evaluateRow(const Table& table, const std::vector<Cell>& row) const override;
    Cell evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const override;
    bool containsAggregate() const override;
    Cell::Type inferType(const Table& table) const override;
    std::string defaultName() const override;
};

/**
 * @class ScalarFuncExpr
 * @brief Handles scalar functions: UPPER, LOWER, LENGTH, ABS, ROUND.
 */
class ScalarFuncExpr : public Expr {
public:
    enum class FuncType { UPPER, LOWER, LENGTH, ABS, ROUND };

private:
    FuncType func;
    std::vector<std::shared_ptr<Expr>> args;

    Cell applyFunc(const std::vector<Cell>& evaluatedArgs) const;
    std::string funcName() const;

public:
    ScalarFuncExpr(FuncType f, std::vector<std::shared_ptr<Expr>> arguments)
        : func(f), args(std::move(arguments)) {}

    void prepare(const Table& table) const override;
    Cell evaluateRow(const Table& table, size_t rowIndex) const override;
    Cell evaluateRow(const Table& table, const std::vector<Cell>& row) const override;
    Cell evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const override;
    bool containsAggregate() const override;
    Cell::Type inferType(const Table& table) const override;
    std::string defaultName() const override;
};

/**
 * @class AggregateExpr
 * @brief Handles SQL aggregate functions: COUNT, SUM, AVG, MIN, MAX.
 */
class AggregateExpr : public Expr {
public:
    enum class AggType { COUNT, SUM, AVG, MIN, MAX };

private:
    AggType aggType;
    std::shared_ptr<Expr> arg;
    bool isStar;

    std::string aggName() const;

public:
    AggregateExpr(AggType type, std::shared_ptr<Expr> expr, bool star = false)
        : aggType(type), arg(std::move(expr)), isStar(star) {}

    void prepare(const Table& table) const override;
    Cell evaluateRow(const Table& table, size_t rowIndex) const override;
    Cell evaluateRow(const Table& table, const std::vector<Cell>& row) const override;
    Cell evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const override;
    bool containsAggregate() const override { return true; }
    Cell::Type inferType(const Table& table) const override;
    std::string defaultName() const override;

    AggType getAggType() const { return aggType; }
    bool getIsStar() const { return isStar; }
};

/**
 * @class SubqueryExpr
 * @brief Represents a scalar subquery expression, e.g. (SELECT AVG(salary) FROM employees).
 */
class SubqueryExpr : public Expr {
private:
    std::shared_ptr<SelectStmt> subquery;
    mutable Cell cachedScalar;
    mutable Cell::Type cachedType = Cell::NULL_TYPE;
    mutable bool evaluated = false;

    void evaluateSubqueryOnce() const;

public:
    explicit SubqueryExpr(std::shared_ptr<SelectStmt> sub) : subquery(std::move(sub)) {}

    void prepare(const Table& table) const override;
    Cell evaluateRow(const Table& table, size_t rowIndex) const override;
    Cell evaluateRow(const Table& table, const std::vector<Cell>& row) const override;
    Cell evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const override;
    Cell::Type inferType(const Table& table) const override;
    std::string defaultName() const override { return "(SUBQUERY)"; }
};
