#include "ast/SelectStmt.hpp"
#include <algorithm>
#include <iostream>
#include <set>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include "storage/Database.hpp"

extern Database db;
extern std::vector<std::string> gui_log;

// GUI output buffers
extern std::vector<std::vector<std::string>> gui_results;
extern std::vector<std::string> gui_headers;
extern std::string gui_error;

namespace {

struct CellVectorHash {
    std::size_t operator()(const std::vector<Cell>& vec) const noexcept {
        std::size_t seed = vec.size();
        std::hash<Cell> hasher;
        for (const auto& c : vec) {
            std::size_t h = hasher(c);
            seed ^= h + 0x9e3779b9 + (seed << 6) + (seed >> 2);
        }
        return seed;
    }
};

struct ExpandedSelectItem {
    std::shared_ptr<Expr> expr;
    std::string header;
    std::string alias;
};

std::string cellToString(const Cell& cell) {
    switch (cell.getType()) {
        case Cell::NULL_TYPE:
            return "NULL";
        case Cell::INT:
            return std::to_string(cell.as<int>());
        case Cell::TEXT:
            return cell.as<std::string>();
        case Cell::BOOL:
            return cell.as<bool>() ? "TRUE" : "FALSE";
        case Cell::DOUBLE: {
            std::stringstream ss;
            ss << cell.as<double>();
            return ss.str();
        }
        default:
            return "";
    }
}

AggregateExpr::AggType convertLegacyAgg(SelectStmt::Aggregate agg) {
    switch (agg) {
        case SelectStmt::Aggregate::COUNT: return AggregateExpr::AggType::COUNT;
        case SelectStmt::Aggregate::SUM:   return AggregateExpr::AggType::SUM;
        case SelectStmt::Aggregate::AVG:   return AggregateExpr::AggType::AVG;
        case SelectStmt::Aggregate::MIN:   return AggregateExpr::AggType::MIN;
        case SelectStmt::Aggregate::MAX:   return AggregateExpr::AggType::MAX;
        default:                           return AggregateExpr::AggType::COUNT;
    }
}

std::string legacyAggLabel(SelectStmt::Aggregate agg) {
    switch (agg) {
        case SelectStmt::Aggregate::COUNT: return "COUNT";
        case SelectStmt::Aggregate::SUM:   return "SUM";
        case SelectStmt::Aggregate::AVG:   return "AVG";
        case SelectStmt::Aggregate::MIN:   return "MIN";
        case SelectStmt::Aggregate::MAX:   return "MAX";
        default:                           return "";
    }
}

// Helper: build an initial prefixed in-memory Table from the base FROM table (skipping soft-deleted rows)
Table buildPrefixedBaseTable(const Table& src, const std::string& prefix) {
    Table out("__joined__");
    const auto& srcCols = src.getColumns();
    for (const auto& col : srcCols) {
        out.addColumn(prefix + "." + col.getName(), col.getType());
    }
    const size_t total = src.getRowCount();
    const size_t colCount = srcCols.size();
    std::vector<Cell> row;
    row.reserve(colCount);
    for (size_t i = 0; i < total; ++i) {
        if (src.isDeleted(i)) continue;
        row.clear();
        for (size_t c = 0; c < colCount; ++c) {
            row.push_back(srcCols[c].get(i));
        }
        out.insertRow(row);
    }
    return out;
}

// Helper: try resolving a column name exclusively in leftTable OR rightTable for Hash Join detection
bool resolveJoinKeySide(const Table& leftTable,
                        const Table& rightTable,
                        const std::string& rightPrefix,
                        const std::string& colName,
                        bool& outIsLeft,
                        size_t& outIdx) {
    bool foundLeft = false;
    size_t leftIdx = size_t(-1);
    try {
        leftIdx = resolveColumnIndex(leftTable, colName);
        foundLeft = true;
    } catch (const std::invalid_argument& e) {
        if (std::string(e.what()).find("Ambiguous") != std::string::npos) {
            throw;
        }
    }

    bool foundRight = false;
    size_t rightIdx = size_t(-1);
    const auto& rCols = rightTable.getColumns();
    size_t dotPos = colName.find('.');
    if (dotPos != std::string::npos) {
        std::string pref = colName.substr(0, dotPos);
        std::string bare = colName.substr(dotPos + 1);
        if (pref == rightPrefix) {
            for (size_t i = 0; i < rCols.size(); ++i) {
                if (rCols[i].getName() == bare) {
                    rightIdx = i;
                    foundRight = true;
                    break;
                }
            }
        }
    } else {
        for (size_t i = 0; i < rCols.size(); ++i) {
            if (rCols[i].getName() == colName) {
                rightIdx = i;
                foundRight = true;
                break;
            }
        }
    }

    if (foundLeft && foundRight) {
        throw std::invalid_argument("Ambiguous column name in ON clause: " + colName);
    }
    if (foundLeft) {
        outIsLeft = true;
        outIdx = leftIdx;
        return true;
    }
    if (foundRight) {
        outIsLeft = false;
        outIdx = rightIdx;
        return true;
    }
    return false;
}

// Execute a single JOIN step (Hash Join for equi-joins using std::hash<Cell>, Nested Loop Join for general ON / CROSS)
Table executeSingleJoin(const Table& leftTable,
                        const Table& rightTable,
                        const std::string& rightPrefix,
                        const SelectStmt::JoinClause& join) {
    Table outTable("__joined__");
    const auto& lCols = leftTable.getColumns();
    const auto& rCols = rightTable.getColumns();

    for (const auto& col : lCols) {
        outTable.addColumn(col.getName(), col.getType());
    }
    for (const auto& col : rCols) {
        outTable.addColumn(rightPrefix + "." + col.getName(), col.getType());
    }

    const size_t lColCount = lCols.size();
    const size_t rColCount = rCols.size();
    const size_t totalCols = lColCount + rColCount;

    // Gather active (non-deleted) row indices
    std::vector<size_t> leftActive;
    leftActive.reserve(leftTable.getRowCount());
    for (size_t i = 0; i < leftTable.getRowCount(); ++i) {
        if (!leftTable.isDeleted(i)) leftActive.push_back(i);
    }

    std::vector<size_t> rightActive;
    rightActive.reserve(rightTable.getRowCount());
    for (size_t j = 0; j < rightTable.getRowCount(); ++j) {
        if (!rightTable.isDeleted(j)) rightActive.push_back(j);
    }

    auto emitCombinedRow = [&](size_t lIdx, bool lValid, size_t rIdx, bool rValid) {
        std::vector<Cell> row;
        row.reserve(totalCols);
        if (lValid) {
            for (size_t c = 0; c < lColCount; ++c) row.push_back(lCols[c].get(lIdx));
        } else {
            for (size_t c = 0; c < lColCount; ++c) row.emplace_back();
        }
        if (rValid) {
            for (size_t c = 0; c < rColCount; ++c) row.push_back(rCols[c].get(rIdx));
        } else {
            for (size_t c = 0; c < rColCount; ++c) row.emplace_back();
        }
        outTable.insertRow(row);
    };

    const bool keepUnmatchedLeft  = (join.type == SelectStmt::JoinType::LEFT  || join.type == SelectStmt::JoinType::FULL);
    const bool keepUnmatchedRight = (join.type == SelectStmt::JoinType::RIGHT || join.type == SelectStmt::JoinType::FULL);

    // Check if eligible for O(N + M) Hash Join (equi-join: leftCol = rightCol)
    bool useHashJoin = false;
    size_t hashLeftIdx = 0;
    size_t hashRightIdx = 0;

    if (join.type != SelectStmt::JoinType::CROSS && join.onCondition) {
        if (auto* eqCond = dynamic_cast<const ExprComparisonCondition*>(join.onCondition.get())) {
            if (eqCond->getOp() == "=") {
                auto* c1 = dynamic_cast<const ColumnExpr*>(eqCond->getLeft().get());
                auto* c2 = dynamic_cast<const ColumnExpr*>(eqCond->getRight().get());
                if (c1 && c2) {
                    bool side1Left = false, side2Left = false;
                    size_t idx1 = 0, idx2 = 0;
                    if (resolveJoinKeySide(leftTable, rightTable, rightPrefix, c1->getColumnName(), side1Left, idx1) &&
                        resolveJoinKeySide(leftTable, rightTable, rightPrefix, c2->getColumnName(), side2Left, idx2) &&
                        side1Left != side2Left) {
                        useHashJoin = true;
                        hashLeftIdx  = side1Left ? idx1 : idx2;
                        hashRightIdx = side1Left ? idx2 : idx1;
                    }
                }
            }
        }
    }

    if (useHashJoin) {
        // Fast path: Hash Join using std::hash<Cell>
        std::unordered_map<Cell, std::vector<size_t>> hashTable;
        hashTable.reserve(rightActive.size());

        const Column& rightKeyCol = rCols[hashRightIdx];
        for (size_t rPos = 0; rPos < rightActive.size(); ++rPos) {
            size_t rIdx = rightActive[rPos];
            if (rightKeyCol.isNull(rIdx)) continue; // In SQL, NULL != NULL in ON clause
            hashTable[rightKeyCol.get(rIdx)].push_back(rPos);
        }

        std::vector<bool> rightMatched(rightActive.size(), false);
        const Column& leftKeyCol = lCols[hashLeftIdx];

        for (size_t lIdx : leftActive) {
            bool matchedAny = false;
            if (!leftKeyCol.isNull(lIdx)) {
                Cell key = leftKeyCol.get(lIdx);
                auto it = hashTable.find(key);
                if (it != hashTable.end()) {
                    for (size_t rPos : it->second) {
                        emitCombinedRow(lIdx, true, rightActive[rPos], true);
                        rightMatched[rPos] = true;
                        matchedAny = true;
                    }
                }
            }
            if (!matchedAny && keepUnmatchedLeft) {
                emitCombinedRow(lIdx, true, 0, false);
            }
        }

        if (keepUnmatchedRight) {
            for (size_t rPos = 0; rPos < rightActive.size(); ++rPos) {
                if (!rightMatched[rPos]) {
                    emitCombinedRow(0, false, rightActive[rPos], true);
                }
            }
        }
        return outTable;
    }

    // General path: Nested Loop Join (CROSS JOIN or complex/non-equi ON conditions)
    if (join.type != SelectStmt::JoinType::CROSS && join.onCondition) {
        join.onCondition->prepare(outTable);
    }

    std::vector<bool> rightMatched(rightActive.size(), false);
    std::vector<Cell> candidateRow(totalCols);

    for (size_t lIdx : leftActive) {
        for (size_t c = 0; c < lColCount; ++c) {
            candidateRow[c] = lCols[c].get(lIdx);
        }

        bool matchedAny = false;
        for (size_t rPos = 0; rPos < rightActive.size(); ++rPos) {
            size_t rIdx = rightActive[rPos];
            for (size_t c = 0; c < rColCount; ++c) {
                candidateRow[lColCount + c] = rCols[c].get(rIdx);
            }

            bool isMatch = (join.type == SelectStmt::JoinType::CROSS) ||
                           (!join.onCondition) ||
                           join.onCondition->evaluate(outTable, candidateRow);
            if (isMatch) {
                outTable.insertRow(candidateRow);
                rightMatched[rPos] = true;
                matchedAny = true;
            }
        }

        if (!matchedAny && keepUnmatchedLeft) {
            emitCombinedRow(lIdx, true, 0, false);
        }
    }

    if (keepUnmatchedRight) {
        for (size_t rPos = 0; rPos < rightActive.size(); ++rPos) {
            if (!rightMatched[rPos]) {
                emitCombinedRow(0, false, rightActive[rPos], true);
            }
        }
    }

    return outTable;
}

} // namespace

SelectStmt::QueryResult SelectStmt::evaluateResult() const {
    const Table& baseTable = db.getTable(tableName);

    // If the query has JOINs, materialize the joined in-memory Table first
    std::unique_ptr<Table> joinedTableHolder;
    const Table* activeTablePtr = &baseTable;

    if (!joins.empty()) {
        std::string basePrefix = tableAlias.empty() ? tableName : tableAlias;
        std::unordered_set<std::string> usedPrefixes;
        usedPrefixes.insert(basePrefix);

        Table current = buildPrefixedBaseTable(baseTable, basePrefix);
        for (const auto& j : joins) {
            const Table& rightTable = db.getTable(j.tableName);
            std::string rightPrefix = j.alias.empty() ? j.tableName : j.alias;
            if (!usedPrefixes.insert(rightPrefix).second) {
                throw std::invalid_argument(
                    "Duplicate table or alias '" + rightPrefix + "' in JOIN (use a unique alias)");
            }
            current = executeSingleJoin(current, rightTable, rightPrefix, j);
        }
        joinedTableHolder = std::make_unique<Table>(std::move(current));
        activeTablePtr = joinedTableHolder.get();
    }

    // Enable alias resolution for single-table queries like SELECT u.name FROM users u
    SingleTableAliasScope aliasScope(joins.empty() ? tableAlias : "");

    const Table& table = *activeTablePtr;
    const auto& allTableCols = table.getColumns();
    const size_t totalRows = table.getRowCount();

    // 1. Expand projection items
    std::vector<ExpandedSelectItem> expanded;
    if (!selectItems.empty()) {
        for (const auto& item : selectItems) {
            if (item.isStar) {
                if (item.starPrefix.empty()) {
                    for (const auto& col : allTableCols) {
                        auto colExpr = std::make_shared<ColumnExpr>(col.getName());
                        expanded.push_back({colExpr, col.getName(), ""});
                    }
                } else {
                    std::string wantedPrefix = item.starPrefix + ".";
                    size_t added = 0;
                    if (!joins.empty()) {
                        for (const auto& col : allTableCols) {
                            if (col.getName().rfind(wantedPrefix, 0) == 0) {
                                auto colExpr = std::make_shared<ColumnExpr>(col.getName());
                                expanded.push_back({colExpr, col.getName(), ""});
                                added++;
                            }
                        }
                    } else if (item.starPrefix == tableName || item.starPrefix == tableAlias) {
                        for (const auto& col : allTableCols) {
                            auto colExpr = std::make_shared<ColumnExpr>(col.getName());
                            expanded.push_back({colExpr, col.getName(), ""});
                            added++;
                        }
                    }
                    if (added == 0) {
                        throw std::invalid_argument("Unknown table or alias in wildcard: " + item.starPrefix + ".*");
                    }
                }
            } else if (item.expr) {
                std::string hdr = item.alias.empty() ? item.expr->defaultName() : item.alias;
                expanded.push_back({item.expr, hdr, item.alias});
            }
        }
    } else if (aggType != Aggregate::NONE) {
        bool isStar = (aggColumn == "*");
        std::shared_ptr<Expr> inner = isStar ? nullptr : std::make_shared<ColumnExpr>(aggColumn);
        auto aggExpr = std::make_shared<AggregateExpr>(convertLegacyAgg(aggType), inner, isStar);
        expanded.push_back({aggExpr, aggExpr->defaultName(), ""});
    } else if (columns.size() == 1 && columns[0] == "*") {
        expanded.reserve(allTableCols.size());
        for (const auto& col : allTableCols) {
            auto colExpr = std::make_shared<ColumnExpr>(col.getName());
            expanded.push_back({colExpr, col.getName(), ""});
        }
    } else {
        expanded.reserve(columns.size());
        for (const auto& name : columns) {
            auto colExpr = std::make_shared<ColumnExpr>(name);
            expanded.push_back({colExpr, name, ""});
        }
    }

    // Prepare all projection expressions once
    for (const auto& item : expanded) {
        item.expr->prepare(table);
    }

    bool anyAggregateInSelect = false;
    for (const auto& item : expanded) {
        if (item.expr->containsAggregate()) {
            anyAggregateInSelect = true;
            break;
        }
    }
    const bool isGroupedQuery = !groupByColumns.empty() || having != nullptr || anyAggregateInSelect;

    // 2. WHERE filtering (index-based, zero full-row allocations)
    std::vector<size_t> matchedIndices;
    if (where) {
        where->prepare(table);
        matchedIndices.reserve(std::min(totalRows, size_t(1024)));
        for (size_t i = 0; i < totalRows; ++i) {
            if (table.isDeleted(i)) continue;
            if (where->evaluate(table, i)) {
                matchedIndices.push_back(i);
            }
        }
    } else {
        // Early-exit optimization when no ORDER BY / DISTINCT / GROUP BY / AGGREGATE
        if (orderByList.empty() && !isDistinct && !isGroupedQuery && limit >= 0) {
            size_t needed = static_cast<size_t>(std::max(0, offset) + limit);
            matchedIndices.reserve(needed);
            for (size_t i = 0; i < totalRows && matchedIndices.size() < needed; ++i) {
                if (!table.isDeleted(i)) {
                    matchedIndices.push_back(i);
                }
            }
        } else {
            matchedIndices.reserve(totalRows);
            for (size_t i = 0; i < totalRows; ++i) {
                if (!table.isDeleted(i)) {
                    matchedIndices.push_back(i);
                }
            }
        }
    }

    QueryResult result;
    result.headers.reserve(expanded.size());
    result.columnTypes.reserve(expanded.size());
    for (const auto& item : expanded) {
        result.headers.push_back(item.header);
        result.columnTypes.push_back(item.expr->inferType(table));
    }

    // Helper: resolve ORDER BY item to an Expr (checks alias / header first, then column)
    auto resolveOrderExpr = [&](const OrderByItem& ob) -> std::shared_ptr<Expr> {
        if (ob.expr) {
            ob.expr->prepare(table);
            return ob.expr;
        }
        for (const auto& item : expanded) {
            if (!item.alias.empty() && item.alias == ob.column) {
                return item.expr;
            }
        }
        for (const auto& item : expanded) {
            if (item.header == ob.column) {
                return item.expr;
            }
        }
        auto colExpr = std::make_shared<ColumnExpr>(ob.column);
        colExpr->prepare(table);
        return colExpr;
    };

    if (isGroupedQuery) {
        // 3A. GROUP BY & HAVING execution
        std::vector<std::vector<size_t>> groups;
        if (groupByColumns.empty()) {
            groups.push_back(std::move(matchedIndices));
        } else {
            std::vector<size_t> groupColIndices;
            groupColIndices.reserve(groupByColumns.size());
            for (const auto& gCol : groupByColumns) {
                groupColIndices.push_back(resolveColumnIndex(table, gCol));
            }

            std::unordered_map<std::vector<Cell>, size_t, CellVectorHash> groupMap;
            for (size_t rowIdx : matchedIndices) {
                std::vector<Cell> key;
                key.reserve(groupColIndices.size());
                for (size_t cIdx : groupColIndices) {
                    key.push_back(allTableCols[cIdx].get(rowIdx));
                }
                auto [it, inserted] = groupMap.emplace(std::move(key), groups.size());
                if (inserted) {
                    groups.emplace_back();
                }
                groups[it->second].push_back(rowIdx);
            }
        }

        // Apply HAVING filter
        std::vector<std::vector<size_t>> filteredGroups;
        if (having) {
            having->prepare(table);
            filteredGroups.reserve(groups.size());
            for (auto& g : groups) {
                if (having->evaluateGroup(table, g)) {
                    filteredGroups.push_back(std::move(g));
                }
            }
        } else {
            filteredGroups = std::move(groups);
        }

        // ORDER BY on groups
        std::vector<size_t> groupOrder(filteredGroups.size());
        for (size_t i = 0; i < filteredGroups.size(); ++i) groupOrder[i] = i;

        if (!orderByList.empty() && filteredGroups.size() > 1) {
            std::vector<std::shared_ptr<Expr>> orderExprs;
            orderExprs.reserve(orderByList.size());
            for (const auto& ob : orderByList) {
                orderExprs.push_back(resolveOrderExpr(ob));
            }

            std::vector<std::vector<Cell>> sortKeys(filteredGroups.size());
            for (size_t gIdx = 0; gIdx < filteredGroups.size(); ++gIdx) {
                sortKeys[gIdx].reserve(orderExprs.size());
                for (const auto& oe : orderExprs) {
                    sortKeys[gIdx].push_back(oe->evaluateGroup(table, filteredGroups[gIdx]));
                }
            }

            std::sort(groupOrder.begin(), groupOrder.end(), [&](size_t a, size_t b) {
                for (size_t k = 0; k < orderByList.size(); ++k) {
                    const Cell& ca = sortKeys[a][k];
                    const Cell& cb = sortKeys[b][k];
                    if (ca == cb) continue;
                    return orderByList[k].isAscending ? (ca < cb) : (ca > cb);
                }
                return false;
            });
        }

        // Materialize projected rows for each group
        std::vector<std::vector<Cell>> finalRows;
        finalRows.reserve(groupOrder.size());
        std::set<std::vector<Cell>> uniqueSet;

        for (size_t gIdx : groupOrder) {
            std::vector<Cell> projectedRow;
            projectedRow.reserve(expanded.size());
            for (const auto& item : expanded) {
                projectedRow.push_back(item.expr->evaluateGroup(table, filteredGroups[gIdx]));
            }
            if (!isDistinct || uniqueSet.insert(projectedRow).second) {
                finalRows.push_back(std::move(projectedRow));
            }
        }

        // OFFSET / LIMIT
        if (offset > 0) {
            if (offset >= static_cast<int>(finalRows.size())) {
                finalRows.clear();
            } else {
                finalRows.erase(finalRows.begin(), finalRows.begin() + offset);
            }
        }
        if (limit >= 0 && limit < static_cast<int>(finalRows.size())) {
            finalRows.resize(limit);
        }

        result.rows = std::move(finalRows);
    } else {
        // 3B. Standard row-level SELECT
        if (!orderByList.empty() && matchedIndices.size() > 1) {
            std::vector<std::shared_ptr<Expr>> orderExprs;
            orderExprs.reserve(orderByList.size());
            for (const auto& ob : orderByList) {
                orderExprs.push_back(resolveOrderExpr(ob));
            }

            std::vector<size_t> orderPos(matchedIndices.size());
            std::vector<std::vector<Cell>> sortKeys(matchedIndices.size());
            for (size_t i = 0; i < matchedIndices.size(); ++i) {
                orderPos[i] = i;
                sortKeys[i].reserve(orderExprs.size());
                for (const auto& oe : orderExprs) {
                    sortKeys[i].push_back(oe->evaluateRow(table, matchedIndices[i]));
                }
            }

            auto cmp = [&](size_t a, size_t b) {
                for (size_t k = 0; k < orderByList.size(); ++k) {
                    const Cell& ca = sortKeys[a][k];
                    const Cell& cb = sortKeys[b][k];
                    if (ca == cb) continue;
                    return orderByList[k].isAscending ? (ca < cb) : (ca > cb);
                }
                return false;
            };

            if (!isDistinct && limit >= 0 && static_cast<size_t>(std::max(0, offset) + limit) < orderPos.size()) {
                size_t targetCount = static_cast<size_t>(std::max(0, offset) + limit);
                std::partial_sort(orderPos.begin(), orderPos.begin() + targetCount, orderPos.end(), cmp);
            } else {
                std::sort(orderPos.begin(), orderPos.end(), cmp);
            }

            std::vector<size_t> sortedIndices;
            sortedIndices.reserve(matchedIndices.size());
            for (size_t pos : orderPos) {
                sortedIndices.push_back(matchedIndices[pos]);
            }
            matchedIndices = std::move(sortedIndices);
        }

        std::vector<std::vector<Cell>> finalRows;
        if (isDistinct) {
            std::set<std::vector<Cell>> uniqueSet;
            for (size_t rowIdx : matchedIndices) {
                std::vector<Cell> projectedRow;
                projectedRow.reserve(expanded.size());
                for (const auto& item : expanded) {
                    projectedRow.push_back(item.expr->evaluateRow(table, rowIdx));
                }
                if (uniqueSet.insert(projectedRow).second) {
                    finalRows.push_back(std::move(projectedRow));
                }
            }
            if (offset > 0) {
                if (offset >= static_cast<int>(finalRows.size())) {
                    finalRows.clear();
                } else {
                    finalRows.erase(finalRows.begin(), finalRows.begin() + offset);
                }
            }
            if (limit >= 0 && limit < static_cast<int>(finalRows.size())) {
                finalRows.resize(limit);
            }
        } else {
            if (offset > 0) {
                if (offset >= static_cast<int>(matchedIndices.size())) {
                    matchedIndices.clear();
                } else {
                    matchedIndices.erase(matchedIndices.begin(), matchedIndices.begin() + offset);
                }
            }
            if (limit >= 0 && limit < static_cast<int>(matchedIndices.size())) {
                matchedIndices.resize(limit);
            }
            finalRows.reserve(matchedIndices.size());
            for (size_t rowIdx : matchedIndices) {
                std::vector<Cell> projectedRow;
                projectedRow.reserve(expanded.size());
                for (const auto& item : expanded) {
                    projectedRow.push_back(item.expr->evaluateRow(table, rowIdx));
                }
                finalRows.push_back(std::move(projectedRow));
            }
        }
        result.rows = std::move(finalRows);
    }

    // Refine column types from materialized cells
    for (const auto& row : result.rows) {
        for (size_t c = 0; c < row.size() && c < result.columnTypes.size(); ++c) {
            Cell::Type cellType = row[c].getType();
            if (cellType == Cell::NULL_TYPE) continue;
            if (result.columnTypes[c] == Cell::NULL_TYPE) {
                result.columnTypes[c] = cellType;
            } else if ((result.columnTypes[c] == Cell::INT && cellType == Cell::DOUBLE) ||
                       (result.columnTypes[c] == Cell::DOUBLE && cellType == Cell::INT)) {
                result.columnTypes[c] = Cell::DOUBLE;
            }
        }
    }

    return result;
}

ResultSet SelectStmt::executeToResultSet() const {
    QueryResult res = evaluateResult();
    return ResultSet(std::move(res.headers), std::move(res.rows));
}

void SelectStmt::execute() {
    try {
        QueryResult res = evaluateResult();

        // Preserve legacy C++ setAggregate() output format for existing unit tests
        if (aggType != Aggregate::NONE && selectItems.empty() && groupByColumns.empty() && !having) {
            gui_headers.clear();
            gui_results.clear();
            gui_headers.push_back("RESULT");
            std::string valStr = (!res.rows.empty() && !res.rows[0].empty())
                                     ? cellToString(res.rows[0][0])
                                     : "NULL";
            std::string formatted = legacyAggLabel(aggType) + "(" + aggColumn + "): " + valStr;
            std::cout << formatted << std::endl;
            gui_results.push_back({formatted});
            return;
        }

        gui_headers = std::move(res.headers);
        gui_results.clear();
        gui_results.reserve(res.rows.size());
        for (const auto& row : res.rows) {
            std::vector<std::string> gui_row;
            gui_row.reserve(row.size());
            for (const auto& cell : row) {
                gui_row.push_back(cellToString(cell));
            }
            gui_results.push_back(std::move(gui_row));
        }

        std::string msg = "SELECT: Found " + std::to_string(gui_results.size()) + " rows";
        gui_log.push_back(msg);

    } catch (const std::exception& e) {
        gui_error = e.what();
        std::string errMsg = "SELECT failed: " + gui_error;
        gui_log.push_back(errMsg);
    }
}
