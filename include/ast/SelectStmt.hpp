/**
 * @file SelectStmt.hpp
 * @brief Implementation of the SELECT statement execution logic (including JOINs, GROUP BY, HAVING, aliases, expressions).
 */
#pragma once
#include "Statement.hpp"
#include "WhereClause.hpp"
#include "Expr.hpp"
#include "storage/ResultSet.hpp"
#include <vector>
#include <string>
#include <memory>

/**
 * @class SelectStmt
 * @brief Class that represents and manages the execution of a SQL SELECT statement.
 */
class SelectStmt : public Statement {
public:
    /**
     * @brief Supported aggregate functions (legacy API preserved for unit tests).
     */
    enum class Aggregate { NONE, COUNT, SUM, AVG, MIN, MAX };

    /**
     * @brief Supported SQL JOIN types.
     */
    enum class JoinType { INNER, LEFT, RIGHT, FULL, CROSS };

    /**
     * @brief Table reference with optional alias (used in FROM and JOIN clauses).
     */
    struct TableRef {
        std::string name;
        std::string alias;
    };

    /**
     * @brief Single JOIN clause in a SELECT query.
     */
    struct JoinClause {
        JoinType type = JoinType::INNER;
        std::string tableName;
        std::string alias;
        std::shared_ptr<WhereClause> onCondition = nullptr;
    };

    /**
     * @brief Single projected item in SELECT list (expression, '*', or 'alias.*', with optional AS alias).
     */
    struct SelectItem {
        std::shared_ptr<Expr> expr = nullptr;
        std::string alias;
        bool isStar = false;
        std::string starPrefix;
    };

    /**
     * @brief Representation of an ORDER BY clause item (column/alias name or expression).
     */
    struct OrderByItem {
        std::string column;
        bool isAscending = true;
        std::shared_ptr<Expr> expr = nullptr;
    };

    /**
     * @brief Structured in-memory result returned by evaluateResult() (used by execute, CTAS, subqueries).
     */
    struct QueryResult {
        std::vector<std::string> headers;
        std::vector<Cell::Type> columnTypes;
        std::vector<std::vector<Cell>> rows;
    };

    /** @brief Maximum number of rows to return (-1 for no limit). */
    int limit;
    /** @brief Number of rows to skip before starting to return results. */
    int offset;

private:
    std::string tableName;
    std::string tableAlias;
    std::vector<JoinClause> joins;
    std::vector<std::string> columns;
    std::vector<SelectItem> selectItems;
    bool isDistinct;
    Aggregate aggType;
    std::string aggColumn = "";
    std::vector<std::string> groupByColumns;
    std::unique_ptr<WhereClause> having;
    std::vector<OrderByItem> orderByList;
    std::unique_ptr<WhereClause> where;

public:
    /**
     * @brief Constructs a new SelectStmt object (legacy column-name vector API).
     */
    SelectStmt(std::string table, std::vector<std::string> cols, bool distinct = false) {
        this->tableName = std::move(table);
        this->columns = std::move(cols);
        this->isDistinct = distinct;
        this->limit = -1;
        this->offset = 0;
        this->aggType = Aggregate::NONE;
        this->aggColumn = "";
        this->orderByList = {};
        this->where = nullptr;
        this->having = nullptr;
    }

    /**
     * @brief Factory for expression-based SelectStmt (supports aliases, arithmetic, multi-agg, JOINs).
     */
    static SelectStmt* fromItems(std::string table, std::vector<SelectItem> items, bool distinct = false) {
        auto* stmt = new SelectStmt(std::move(table), std::vector<std::string>{}, distinct);
        stmt->selectItems = std::move(items);
        return stmt;
    }

    // getters
    std::string getTableName() const { return tableName; }
    const std::string& getTableAlias() const { return tableAlias; }
    const std::vector<JoinClause>& getJoins() const { return joins; }
    const std::vector<std::string>& getColumns() const { return columns; }
    const std::vector<SelectItem>& getSelectItems() const { return selectItems; }
    bool getDistinct() const { return isDistinct; }
    Aggregate getAggregate() const { return aggType; }
    std::string getAggColumn() const { return aggColumn; }
    const std::vector<std::string>& getGroupBy() const { return groupByColumns; }
    std::string getOrderBy() const { return orderByList.empty() ? "" : orderByList[0].column; }
    bool getAscending() const { return orderByList.empty() ? true : orderByList[0].isAscending; }
    const std::vector<OrderByItem>& getOrderByList() const { return orderByList; }

    // setters
    void setTableAlias(std::string alias) { tableAlias = std::move(alias); }
    void setJoins(std::vector<JoinClause> j) { joins = std::move(j); }
    void addJoin(JoinClause j) { joins.push_back(std::move(j)); }
    void setAggregate(Aggregate type, std::string col) { aggType = type; aggColumn = std::move(col); }
    void setGroupBy(std::vector<std::string> cols) { groupByColumns = std::move(cols); }
    void setHaving(std::unique_ptr<WhereClause> h) { having = std::move(h); }
    void setOrder(std::string col, bool asc) {
        orderByList.clear();
        if (!col.empty()) {
            orderByList.push_back({std::move(col), asc, nullptr});
        }
    }
    void setOrderList(std::vector<OrderByItem> list) { orderByList = std::move(list); }
    void setWhere(std::unique_ptr<WhereClause> w) { where = std::move(w); }

    /**
     * @brief Evaluates the SELECT statement and returns structured headers, types, and Cell rows
     *        without mutating global GUI buffers (safe for subqueries and CTAS).
     */
    QueryResult evaluateResult() const;

    /**
     * @brief Evaluates the SELECT statement into a storage::ResultSet container.
     */
    ResultSet executeToResultSet() const;

    /**
     * @brief Executes the SELECT statement and populates GUI/CLI output buffers.
     */
    void execute() override;
};
