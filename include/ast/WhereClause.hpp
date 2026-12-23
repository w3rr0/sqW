/**
* @file WhereClause.hpp
 * @brief Header definition for the WhereClause base class and its derived condition types.
 */
#pragma once
#include <string>
#include <vector>
#include <memory>
#include <iostream>
#include <regex>
#include <unordered_set>
#include <storage/Cell.hpp>
#include <storage/Table.hpp>
#include "ast/Expr.hpp"

class SelectStmt;

/**
 * @class WhereClause
 * @brief Abstract base class representing any condition in a WHERE clause.
 */
class WhereClause {
public:
    /**
     * @brief Virtual destructor for proper cleanup of derived condition objects.
     */
    virtual ~WhereClause() = default;

    /**
     * @brief Prepares and caches column indices / literal cells for a given table.
     */
    virtual void prepare(const Table& table) const {}

    /**
     * @brief Evaluates the condition for a specific row.
     * @param table Reference to the table being processed.
     * @param row The row data as a vector of Cells.
     * @return true if the row meets the condition, false otherwise.
     */
    virtual bool evaluate(const Table& table, const std::vector<Cell>& row) const = 0;

    /**
     * @brief Evaluates the condition for a row by index in the table, avoiding row allocation.
     * @param table Reference to the table being processed.
     * @param rowIndex Row index in the table.
     * @return true if the row meets the condition, false otherwise.
     */
    virtual bool evaluate(const Table& table, size_t rowIndex) const {
        return evaluate(table, table.getRow(rowIndex));
    }

    /**
     * @brief Evaluates the condition over a group of rows (used by HAVING).
     */
    virtual bool evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const {
        if (groupRows.empty()) return false;
        return evaluate(table, groupRows[0]);
    }

    /** @brief Prints the condition structure.*/
    virtual void print() const = 0;
};

/**
 * @class ComparisonCondition
 * @brief Handles simple comparisons (=, !=, <, >, >=, <=, LIKE).
 */
class ComparisonCondition : public WhereClause {
public:
    enum class OpType {
        EQ, GT, LT, GTE, LTE, NEQ, IS_NULL, IS_NOT_NULL, LIKE, NOT_LIKE, UNKNOWN
    };

private:
    /** The column name to check. */
    std::string column;
    /** The operator string (e.g., ">="). */
    std::string op;
    /** The literal value to compare against. */
    std::string value;

    OpType opType = OpType::UNKNOWN;
    std::regex regexObj;
    bool regexValid = false;

    mutable const Table* cachedTable = nullptr;
    mutable size_t cachedColIdx = size_t(-1);
    mutable size_t cachedRightColIdx = size_t(-1);
    mutable bool isColumnComparison = false;
    mutable Cell cachedLiteral;
    mutable bool prepared = false;

    bool evaluateCell(const Cell& valInTable) const;
    bool evaluatePair(const Cell& lhs, const Cell& rhs) const;

public:
    /**
     * @brief Constructs a new ComparisonCondition object.
     * @param col The name of the target column.
     * @param oper The operator string.
     * @param val The value to compare with.
     */
    ComparisonCondition(std::string col, std::string oper, std::string val);

    void prepare(const Table& table) const override;
    bool evaluate(const Table& table, const std::vector<Cell>& row) const override;
    bool evaluate(const Table& table, size_t rowIndex) const override;
    void print() const override;

    const std::string& getColumn() const { return column; }
    const std::string& getOp() const { return op; }
    const std::string& getValue() const { return value; }
};

/**
 * @class LogicalCondition
 * @brief Handles logical operations (AND, OR) between two other conditions.
 */
class LogicalCondition : public WhereClause {
public:
    enum class LogicalOp { AND, OR };

private:
    /** Left side condition. */
    std::unique_ptr<WhereClause> left;
    /** Logical operator (AND / OR). */
    std::string op;
    /** Right side condition. */
    std::unique_ptr<WhereClause> right;

    LogicalOp logicalOp = LogicalOp::AND;

public:
    /**
     * @brief Constructs a new LogicalCondition object.
     * @param l Unique pointer to the left condition.
     * @param oper Logical operator string.
     * @param r Unique pointer to the right condition.
     */
    LogicalCondition(std::unique_ptr<WhereClause> l, std::string oper, std::unique_ptr<WhereClause> r);

    void prepare(const Table& table) const override;
    bool evaluate(const Table& table, const std::vector<Cell>& row) const override;
    bool evaluate(const Table& table, size_t rowIndex) const override;
    bool evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const override;
    void print() const override;

    const std::unique_ptr<WhereClause>& getLeft() const { return left; }
    const std::string& getOp() const { return op; }
    const std::unique_ptr<WhereClause>& getRight() const { return right; }
};

/**
 * @class NotCondition
 * @brief Handles unary logical negation (NOT condition).
 */
class NotCondition : public WhereClause {
private:
    std::unique_ptr<WhereClause> inner;

public:
    explicit NotCondition(std::unique_ptr<WhereClause> cond)
        : inner(std::move(cond)) {}

    void prepare(const Table& table) const override;
    bool evaluate(const Table& table, const std::vector<Cell>& row) const override;
    bool evaluate(const Table& table, size_t rowIndex) const override;
    bool evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const override;
    void print() const override;

    const std::unique_ptr<WhereClause>& getInner() const { return inner; }
};

/**
 * @class BetweenCondition
 * @brief Handles the BETWEEN / NOT BETWEEN condition (col [NOT] BETWEEN val1 AND val2).
 */
class BetweenCondition : public WhereClause {
private:
    /** The column name to check. */
    std::string column;
    /** The minimum boundary value. */
    std::string valMin;
    /** The maximum boundary value. */
    std::string valMax;
    /** Whether this is a NOT BETWEEN condition. */
    bool negated = false;

    mutable const Table* cachedTable = nullptr;
    mutable size_t cachedColIdx = size_t(-1);
    mutable Cell cachedMin;
    mutable Cell cachedMax;
    mutable bool prepared = false;

public:
    /**
     * @brief Constructs a new BetweenCondition object.
     * @param col The name of the target column.
     * @param min The minimum value of the range.
     * @param max The maximum value of the range.
     * @param isNegated True for NOT BETWEEN, false for BETWEEN.
     */
    BetweenCondition(std::string col, std::string min, std::string max, bool isNegated = false)
        : column(std::move(col)), valMin(std::move(min)), valMax(std::move(max)), negated(isNegated) {}

    void prepare(const Table& table) const override;
    bool evaluate(const Table& table, const std::vector<Cell>& row) const override;
    bool evaluate(const Table& table, size_t rowIndex) const override;
    void print() const override;

    const std::string& getColumn() const { return column; }
    const std::string& getMin() const { return valMin; }
    const std::string& getMax() const { return valMax; }
    bool isNegated() const { return negated; }
};

/**
 * @class InCondition
 * @brief Handles the IN / NOT IN condition (col [NOT] IN (val1, val2, ...)).
 */
class InCondition : public WhereClause {
private:
    /** The column name to check. */
    std::string column;
    /** List of allowed values. */
    std::vector<std::string> values;
    /** Whether this is a NOT IN condition. */
    bool negated = false;

    mutable const Table* cachedTable = nullptr;
    mutable size_t cachedColIdx = size_t(-1);
    mutable std::vector<Cell> cachedValues;
    mutable bool prepared = false;

public:
    /**
     * @brief Constructs a new InCondition object.
     * @param col The name of the target column.
     * @param vals A vector of string values to match against.
     * @param isNegated True for NOT IN, false for IN.
     */
    InCondition(std::string col, std::vector<std::string> vals, bool isNegated = false)
        : column(std::move(col)), values(std::move(vals)), negated(isNegated) {}

    void prepare(const Table& table) const override;
    bool evaluate(const Table& table, const std::vector<Cell>& row) const override;
    bool evaluate(const Table& table, size_t rowIndex) const override;
    void print() const override;

    const std::string& getColumn() const { return column; }
    const std::vector<std::string>& getValues() const { return values; }
    bool isNegated() const { return negated; }
};

/**
 * @class ExprComparisonCondition
 * @brief Expression-based comparison (=, !=, <>, <, <=, >, >=, IS NULL, IS NOT NULL, LIKE, NOT LIKE).
 * Supports arithmetic, scalar functions, aggregates (in HAVING), and scalar subqueries.
 */
class ExprComparisonCondition : public WhereClause {
private:
    std::shared_ptr<Expr> left;
    std::string op;
    std::shared_ptr<Expr> right;
    ComparisonCondition::OpType opType = ComparisonCondition::OpType::UNKNOWN;

    std::regex regexObj;
    bool regexValid = false;

    bool compareCells(const Cell& lhs, const Cell& rhs) const;

public:
    ExprComparisonCondition(std::shared_ptr<Expr> lhs, std::string oper, std::shared_ptr<Expr> rhs = nullptr);

    void prepare(const Table& table) const override;
    bool evaluate(const Table& table, const std::vector<Cell>& row) const override;
    bool evaluate(const Table& table, size_t rowIndex) const override;
    bool evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const override;
    void print() const override;

    const std::shared_ptr<Expr>& getLeft() const { return left; }
    const std::shared_ptr<Expr>& getRight() const { return right; }
    const std::string& getOp() const { return op; }
};

/**
 * @class ExprBetweenCondition
 * @brief Expression-based BETWEEN / NOT BETWEEN condition.
 */
class ExprBetweenCondition : public WhereClause {
private:
    std::shared_ptr<Expr> target;
    std::shared_ptr<Expr> low;
    std::shared_ptr<Expr> high;
    bool negated = false;

    bool evalCells(const Cell& v, const Cell& lo, const Cell& hi) const;

public:
    ExprBetweenCondition(std::shared_ptr<Expr> expr, std::shared_ptr<Expr> minExpr,
                         std::shared_ptr<Expr> maxExpr, bool isNegated = false)
        : target(std::move(expr)), low(std::move(minExpr)), high(std::move(maxExpr)), negated(isNegated) {}

    void prepare(const Table& table) const override;
    bool evaluate(const Table& table, const std::vector<Cell>& row) const override;
    bool evaluate(const Table& table, size_t rowIndex) const override;
    bool evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const override;
    void print() const override;
};

/**
 * @class ExprInCondition
 * @brief Expression-based IN / NOT IN (expr1, expr2, ...) condition.
 */
class ExprInCondition : public WhereClause {
private:
    std::shared_ptr<Expr> target;
    std::vector<std::shared_ptr<Expr>> list;
    bool negated = false;

public:
    ExprInCondition(std::shared_ptr<Expr> expr, std::vector<std::shared_ptr<Expr>> items, bool isNegated = false)
        : target(std::move(expr)), list(std::move(items)), negated(isNegated) {}

    void prepare(const Table& table) const override;
    bool evaluate(const Table& table, const std::vector<Cell>& row) const override;
    bool evaluate(const Table& table, size_t rowIndex) const override;
    bool evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const override;
    void print() const override;
};

/**
 * @class SubqueryInCondition
 * @brief Handles expr [NOT] IN (SELECT ...) subqueries with hashed lookup cache.
 */
class SubqueryInCondition : public WhereClause {
private:
    std::shared_ptr<Expr> target;
    std::shared_ptr<SelectStmt> subquery;
    bool negated = false;

    mutable std::unordered_set<Cell> cachedSet;
    mutable bool hasNullInResult = false;
    mutable bool evaluated = false;

    void evaluateSubqueryOnce() const;
    bool checkCell(const Cell& v) const;

public:
    SubqueryInCondition(std::shared_ptr<Expr> expr, std::shared_ptr<SelectStmt> sub, bool isNegated = false)
        : target(std::move(expr)), subquery(std::move(sub)), negated(isNegated) {}

    void prepare(const Table& table) const override;
    bool evaluate(const Table& table, const std::vector<Cell>& row) const override;
    bool evaluate(const Table& table, size_t rowIndex) const override;
    bool evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const override;
    void print() const override;
};
