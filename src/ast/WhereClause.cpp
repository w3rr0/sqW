#include "ast/WhereClause.hpp"
#include "ast/SelectStmt.hpp"
#include <iostream>
#include <regex>
#include <stdexcept>
#include "storage/Cell.hpp"

// helper method for checking if a string is quoted
static bool isQuoted(const std::string& s) {
    return s.size() >= 2 && ((s.front() == '\'' && s.back() == '\'') || (s.front() == '\"' && s.back() == '\"'));
}

// helper method for removing '' and ""
static std::string clearQuotes(std::string s) {
    if (isQuoted(s)) {
        return s.substr(1, s.size() - 2);
    }
    return s;
}

// helper method for finding an index of certain column from the table
static size_t getColIdx(const Table& table, const std::string& colName) {
    const auto& cols = table.getColumns();
    for (size_t i = 0; i < cols.size(); ++i) {
        if (cols[i].getName() == colName) return i;
    }
    throw std::invalid_argument("Column not found: " + colName);
}

// helper method returning column index if found, or size_t(-1) otherwise
static size_t findColIdx(const Table& table, const std::string& colName) {
    const auto& cols = table.getColumns();
    for (size_t i = 0; i < cols.size(); ++i) {
        if (cols[i].getName() == colName) return i;
    }
    return size_t(-1);
}

// helper method that creates a Cell object with the correct type
Cell createLiteralCell(const std::string& val, Cell::Type type) {
    std::string clean = clearQuotes(val);

    if (clean == "NULL" || clean == "null") {
        return Cell();
    }
    if (type == Cell::INT) return Cell(std::stoi(clean));
    if (type == Cell::DOUBLE) return Cell(std::stod(clean));
    if (type == Cell::BOOL) return Cell(clean == "true" || clean == "1");
    return Cell(clean); // TEXT
}

// ComparisonCondition
ComparisonCondition::ComparisonCondition(std::string col, std::string oper, std::string val)
    : column(std::move(col)), op(std::move(oper)), value(std::move(val)) {
    if (op == "=") opType = OpType::EQ;
    else if (op == ">") opType = OpType::GT;
    else if (op == "<") opType = OpType::LT;
    else if (op == ">=") opType = OpType::GTE;
    else if (op == "<=") opType = OpType::LTE;
    else if (op == "!=" || op == "<>") opType = OpType::NEQ;
    else if (op == "IS") opType = OpType::IS_NULL;
    else if (op == "IS NOT") opType = OpType::IS_NOT_NULL;
    else if (op == "LIKE") opType = OpType::LIKE;
    else if (op == "NOT LIKE") opType = OpType::NOT_LIKE;
    else opType = OpType::UNKNOWN;

    if (opType == OpType::LIKE || opType == OpType::NOT_LIKE) {
        std::string pattern = clearQuotes(value);
        std::string regexPattern = pattern;

        size_t pos = 0;
        // changing '%' in SQL for '.*' in REGEX
        while ((pos = regexPattern.find('%', pos)) != std::string::npos) {
            regexPattern.replace(pos, 1, ".*");
            pos += 2;
        }
        pos = 0;
        // changing '_' in SQL for '.' in REGEX
        while ((pos = regexPattern.find('_', pos)) != std::string::npos) {
            regexPattern.replace(pos, 1, ".");
            pos += 1;
        }

        try {
            regexObj = std::regex(regexPattern, std::regex_constants::icase);
            regexValid = true;
        } catch (...) {
            regexValid = false;
        }
    }
}

void ComparisonCondition::prepare(const Table& table) const {
    cachedTable = &table;
    cachedColIdx = getColIdx(table, column);
    cachedRightColIdx = size_t(-1);
    isColumnComparison = false;

    if (opType != OpType::IS_NULL && opType != OpType::IS_NOT_NULL) {
        bool supportsColCompare = (opType == OpType::EQ || opType == OpType::NEQ ||
                                   opType == OpType::GT || opType == OpType::LT ||
                                   opType == OpType::GTE || opType == OpType::LTE);
        if (supportsColCompare && !isQuoted(value)) {
            size_t rightIdx = findColIdx(table, value);
            if (rightIdx != size_t(-1)) {
                cachedRightColIdx = rightIdx;
                isColumnComparison = true;
                prepared = true;
                return;
            }
        }
        Cell::Type type = table.getColumns()[cachedColIdx].getType();
        cachedLiteral = createLiteralCell(value, type);
    }
    prepared = true;
}

bool ComparisonCondition::evaluatePair(const Cell& lhs, const Cell& rhs) const {
    // In SQL, any comparison against NULL with relational/equality operators evaluates to UNKNOWN (false)
    if (lhs.isNull() || rhs.isNull()) {
        return false;
    }
    switch (opType) {
        case OpType::EQ:  return lhs == rhs;
        case OpType::GT:  return lhs >  rhs;
        case OpType::LT:  return lhs <  rhs;
        case OpType::GTE: return lhs >= rhs;
        case OpType::LTE: return lhs <= rhs;
        case OpType::NEQ: return lhs != rhs;
        default:          return false;
    }
}

bool ComparisonCondition::evaluateCell(const Cell& valInTable) const {
    switch (opType) {
        case OpType::EQ:          return valInTable == cachedLiteral;
        case OpType::GT:          return valInTable >  cachedLiteral;
        case OpType::LT:          return valInTable <  cachedLiteral;
        case OpType::GTE:         return valInTable >= cachedLiteral;
        case OpType::LTE:         return valInTable <= cachedLiteral;
        case OpType::NEQ:         return valInTable != cachedLiteral;
        case OpType::IS_NULL:     return valInTable.getType() == Cell::Type::NULL_TYPE;
        case OpType::IS_NOT_NULL: return valInTable.getType() != Cell::Type::NULL_TYPE;
        case OpType::LIKE: {
            if (valInTable.getType() != Cell::TEXT || !regexValid) return false;
            return std::regex_match(valInTable.as<std::string>(), regexObj);
        }
        case OpType::NOT_LIKE: {
            if (valInTable.getType() != Cell::TEXT || !regexValid) return false;
            return !std::regex_match(valInTable.as<std::string>(), regexObj);
        }
        default: return false;
    }
}

bool ComparisonCondition::evaluate(const Table& table, const std::vector<Cell>& row) const {
    if (!prepared || cachedTable != &table) {
        prepare(table);
    }
    const Cell& valInTable = row[cachedColIdx];
    if (isColumnComparison) {
        return evaluatePair(valInTable, row[cachedRightColIdx]);
    }
    return evaluateCell(valInTable);
}

bool ComparisonCondition::evaluate(const Table& table, size_t rowIndex) const {
    if (!prepared || cachedTable != &table) {
        prepare(table);
    }
    if (opType == OpType::IS_NULL) {
        return table.getColumns()[cachedColIdx].isNull(rowIndex);
    }
    if (opType == OpType::IS_NOT_NULL) {
        return !table.getColumns()[cachedColIdx].isNull(rowIndex);
    }
    if (isColumnComparison) {
        const auto& cols = table.getColumns();
        if (cols[cachedColIdx].isNull(rowIndex) || cols[cachedRightColIdx].isNull(rowIndex)) {
            return false;
        }
        return evaluatePair(cols[cachedColIdx].get(rowIndex), cols[cachedRightColIdx].get(rowIndex));
    }
    if (table.getColumns()[cachedColIdx].isNull(rowIndex)) {
        if (opType == OpType::EQ) return cachedLiteral.isNull();
        if (opType == OpType::NEQ) return !cachedLiteral.isNull();
        return false;
    }
    Cell valInTable = table.getColumns()[cachedColIdx].get(rowIndex);
    return evaluateCell(valInTable);
}

void ComparisonCondition::print() const {
    std::cout << column << " " << op << " " << value;
}

// LogicalCondition
LogicalCondition::LogicalCondition(std::unique_ptr<WhereClause> l, std::string oper, std::unique_ptr<WhereClause> r)
    : left(std::move(l)), op(std::move(oper)), right(std::move(r)) {
    logicalOp = (op == "OR") ? LogicalOp::OR : LogicalOp::AND;
}

void LogicalCondition::prepare(const Table& table) const {
    if (left) left->prepare(table);
    if (right) right->prepare(table);
}

bool LogicalCondition::evaluate(const Table& table, const std::vector<Cell>& row) const {
    if (logicalOp == LogicalOp::AND) {
        return left && left->evaluate(table, row) && right && right->evaluate(table, row);
    }
    if (logicalOp == LogicalOp::OR) {
        return (left && left->evaluate(table, row)) || (right && right->evaluate(table, row));
    }
    return false;
}

bool LogicalCondition::evaluate(const Table& table, size_t rowIndex) const {
    if (logicalOp == LogicalOp::AND) {
        return left && left->evaluate(table, rowIndex) && right && right->evaluate(table, rowIndex);
    }
    if (logicalOp == LogicalOp::OR) {
        return (left && left->evaluate(table, rowIndex)) || (right && right->evaluate(table, rowIndex));
    }
    return false;
}

bool LogicalCondition::evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const {
    if (logicalOp == LogicalOp::AND) {
        return left && left->evaluateGroup(table, groupRows) && right && right->evaluateGroup(table, groupRows);
    }
    if (logicalOp == LogicalOp::OR) {
        return (left && left->evaluateGroup(table, groupRows)) || (right && right->evaluateGroup(table, groupRows));
    }
    return false;
}

void LogicalCondition::print() const {
    std::cout << "(";
    if (left) left->print();
    std::cout << " " << op << " ";
    if (right) right->print();
    std::cout << ")";
}

// NotCondition
void NotCondition::prepare(const Table& table) const {
    if (inner) inner->prepare(table);
}

bool NotCondition::evaluate(const Table& table, const std::vector<Cell>& row) const {
    return inner ? !inner->evaluate(table, row) : false;
}

bool NotCondition::evaluate(const Table& table, size_t rowIndex) const {
    return inner ? !inner->evaluate(table, rowIndex) : false;
}

bool NotCondition::evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const {
    return inner ? !inner->evaluateGroup(table, groupRows) : false;
}

void NotCondition::print() const {
    std::cout << "NOT (";
    if (inner) inner->print();
    std::cout << ")";
}

// BetweenCondition
void BetweenCondition::prepare(const Table& table) const {
    cachedTable = &table;
    cachedColIdx = getColIdx(table, column);
    Cell::Type type = table.getColumns()[cachedColIdx].getType();
    cachedMin = createLiteralCell(valMin, type);
    cachedMax = createLiteralCell(valMax, type);
    prepared = true;
}

bool BetweenCondition::evaluate(const Table& table, const std::vector<Cell>& row) const {
    if (!prepared || cachedTable != &table) {
        prepare(table);
    }
    const Cell& v = row[cachedColIdx];
    if (v.isNull()) return false;
    bool inRange = (v >= cachedMin && v <= cachedMax);
    return negated ? !inRange : inRange;
}

bool BetweenCondition::evaluate(const Table& table, size_t rowIndex) const {
    if (!prepared || cachedTable != &table) {
        prepare(table);
    }
    if (table.getColumns()[cachedColIdx].isNull(rowIndex)) {
        return false;
    }
    Cell v = table.getColumns()[cachedColIdx].get(rowIndex);
    bool inRange = (v >= cachedMin && v <= cachedMax);
    return negated ? !inRange : inRange;
}

void BetweenCondition::print() const {
    std::cout << column << (negated ? " NOT BETWEEN " : " BETWEEN ") << valMin << " AND " << valMax;
}

// InCondition
void InCondition::prepare(const Table& table) const {
    cachedTable = &table;
    cachedColIdx = getColIdx(table, column);
    Cell::Type type = table.getColumns()[cachedColIdx].getType();
    cachedValues.clear();
    cachedValues.reserve(values.size());
    for (const auto& val : values) {
        cachedValues.push_back(createLiteralCell(val, type));
    }
    prepared = true;
}

bool InCondition::evaluate(const Table& table, const std::vector<Cell>& row) const {
    if (!prepared || cachedTable != &table) {
        prepare(table);
    }
    const Cell& v = row[cachedColIdx];
    if (v.isNull()) return false;
    bool found = false;
    bool hasNullLiteral = false;
    for (const auto& lit : cachedValues) {
        if (lit.isNull()) {
            hasNullLiteral = true;
        } else if (v == lit) {
            found = true;
            break;
        }
    }
    if (negated) {
        return !found && !hasNullLiteral;
    }
    return found;
}

bool InCondition::evaluate(const Table& table, size_t rowIndex) const {
    if (!prepared || cachedTable != &table) {
        prepare(table);
    }
    if (table.getColumns()[cachedColIdx].isNull(rowIndex)) {
        return false;
    }
    Cell v = table.getColumns()[cachedColIdx].get(rowIndex);
    bool found = false;
    bool hasNullLiteral = false;
    for (const auto& lit : cachedValues) {
        if (lit.isNull()) {
            hasNullLiteral = true;
        } else if (v == lit) {
            found = true;
            break;
        }
    }
    if (negated) {
        return !found && !hasNullLiteral;
    }
    return found;
}

void InCondition::print() const {
    std::cout << column << (negated ? " NOT IN (" : " IN (");
    for (size_t i = 0; i < values.size(); ++i) {
        std::cout << values[i] << (i == values.size() - 1 ? "" : ", ");
    }
    std::cout << ")";
}

// ---------------- Helper for LIKE regex ----------------
static bool compileLikeRegex(const std::string& rawPattern, std::regex& outRegex) {
    std::string regexPattern = clearQuotes(rawPattern);
    size_t pos = 0;
    while ((pos = regexPattern.find('%', pos)) != std::string::npos) {
        regexPattern.replace(pos, 1, ".*");
        pos += 2;
    }
    pos = 0;
    while ((pos = regexPattern.find('_', pos)) != std::string::npos) {
        regexPattern.replace(pos, 1, ".");
        pos += 1;
    }
    try {
        outRegex = std::regex(regexPattern, std::regex_constants::icase);
        return true;
    } catch (...) {
        return false;
    }
}

// ---------------- ExprComparisonCondition ----------------

ExprComparisonCondition::ExprComparisonCondition(std::shared_ptr<Expr> lhs, std::string oper, std::shared_ptr<Expr> rhs)
    : left(std::move(lhs)), op(std::move(oper)), right(std::move(rhs)) {
    using OpType = ComparisonCondition::OpType;
    if (op == "=") opType = OpType::EQ;
    else if (op == ">") opType = OpType::GT;
    else if (op == "<") opType = OpType::LT;
    else if (op == ">=") opType = OpType::GTE;
    else if (op == "<=") opType = OpType::LTE;
    else if (op == "!=" || op == "<>") opType = OpType::NEQ;
    else if (op == "IS") opType = OpType::IS_NULL;
    else if (op == "IS NOT") opType = OpType::IS_NOT_NULL;
    else if (op == "LIKE") opType = OpType::LIKE;
    else if (op == "NOT LIKE") opType = OpType::NOT_LIKE;
    else opType = OpType::UNKNOWN;

    if ((opType == OpType::LIKE || opType == OpType::NOT_LIKE) && right) {
        if (auto* lit = dynamic_cast<LiteralExpr*>(right.get())) {
            if (lit->getValue().getType() == Cell::TEXT) {
                regexValid = compileLikeRegex(lit->getValue().as<std::string>(), regexObj);
            }
        }
    }
}

void ExprComparisonCondition::prepare(const Table& table) const {
    if (left) left->prepare(table);
    if (right) right->prepare(table);
}

bool ExprComparisonCondition::compareCells(const Cell& lhs, const Cell& rhs) const {
    using OpType = ComparisonCondition::OpType;
    if (opType == OpType::IS_NULL) return lhs.isNull();
    if (opType == OpType::IS_NOT_NULL) return !lhs.isNull();

    if (opType == OpType::LIKE || opType == OpType::NOT_LIKE) {
        if (lhs.getType() != Cell::TEXT) return false;
        if (regexValid) {
            bool matched = std::regex_match(lhs.as<std::string>(), regexObj);
            return (opType == OpType::LIKE) ? matched : !matched;
        }
        if (rhs.getType() != Cell::TEXT) return false;
        std::regex dynamicRegex;
        if (!compileLikeRegex(rhs.as<std::string>(), dynamicRegex)) return false;
        bool matched = std::regex_match(lhs.as<std::string>(), dynamicRegex);
        return (opType == OpType::LIKE) ? matched : !matched;
    }

    if (lhs.isNull() || rhs.isNull()) return false;

    switch (opType) {
        case OpType::EQ:  return lhs == rhs;
        case OpType::GT:  return lhs >  rhs;
        case OpType::LT:  return lhs <  rhs;
        case OpType::GTE: return lhs >= rhs;
        case OpType::LTE: return lhs <= rhs;
        case OpType::NEQ: return lhs != rhs;
        default:          return false;
    }
}

bool ExprComparisonCondition::evaluate(const Table& table, const std::vector<Cell>& row) const {
    Cell lhs = left ? left->evaluateRow(table, row) : Cell();
    Cell rhs = right ? right->evaluateRow(table, row) : Cell();
    return compareCells(lhs, rhs);
}

bool ExprComparisonCondition::evaluate(const Table& table, size_t rowIndex) const {
    Cell lhs = left ? left->evaluateRow(table, rowIndex) : Cell();
    Cell rhs = right ? right->evaluateRow(table, rowIndex) : Cell();
    return compareCells(lhs, rhs);
}

bool ExprComparisonCondition::evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const {
    Cell lhs = left ? left->evaluateGroup(table, groupRows) : Cell();
    Cell rhs = right ? right->evaluateGroup(table, groupRows) : Cell();
    return compareCells(lhs, rhs);
}

void ExprComparisonCondition::print() const {
    std::cout << (left ? left->defaultName() : "?") << " " << op;
    if (right) std::cout << " " << right->defaultName();
}

// ---------------- ExprBetweenCondition ----------------

void ExprBetweenCondition::prepare(const Table& table) const {
    if (target) target->prepare(table);
    if (low) low->prepare(table);
    if (high) high->prepare(table);
}

bool ExprBetweenCondition::evalCells(const Cell& v, const Cell& lo, const Cell& hi) const {
    if (v.isNull() || lo.isNull() || hi.isNull()) return false;
    bool inRange = (v >= lo && v <= hi);
    return negated ? !inRange : inRange;
}

bool ExprBetweenCondition::evaluate(const Table& table, const std::vector<Cell>& row) const {
    return evalCells(target->evaluateRow(table, row), low->evaluateRow(table, row), high->evaluateRow(table, row));
}

bool ExprBetweenCondition::evaluate(const Table& table, size_t rowIndex) const {
    return evalCells(target->evaluateRow(table, rowIndex), low->evaluateRow(table, rowIndex), high->evaluateRow(table, rowIndex));
}

bool ExprBetweenCondition::evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const {
    return evalCells(target->evaluateGroup(table, groupRows), low->evaluateGroup(table, groupRows), high->evaluateGroup(table, groupRows));
}

void ExprBetweenCondition::print() const {
    std::cout << target->defaultName() << (negated ? " NOT BETWEEN " : " BETWEEN ")
              << low->defaultName() << " AND " << high->defaultName();
}

// ---------------- ExprInCondition ----------------

void ExprInCondition::prepare(const Table& table) const {
    if (target) target->prepare(table);
    for (const auto& item : list) {
        if (item) item->prepare(table);
    }
}

bool ExprInCondition::evaluate(const Table& table, const std::vector<Cell>& row) const {
    Cell v = target->evaluateRow(table, row);
    if (v.isNull()) return false;
    bool found = false;
    bool hasNull = false;
    for (const auto& item : list) {
        Cell lit = item->evaluateRow(table, row);
        if (lit.isNull()) hasNull = true;
        else if (v == lit) { found = true; break; }
    }
    return negated ? (!found && !hasNull) : found;
}

bool ExprInCondition::evaluate(const Table& table, size_t rowIndex) const {
    Cell v = target->evaluateRow(table, rowIndex);
    if (v.isNull()) return false;
    bool found = false;
    bool hasNull = false;
    for (const auto& item : list) {
        Cell lit = item->evaluateRow(table, rowIndex);
        if (lit.isNull()) hasNull = true;
        else if (v == lit) { found = true; break; }
    }
    return negated ? (!found && !hasNull) : found;
}

bool ExprInCondition::evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const {
    Cell v = target->evaluateGroup(table, groupRows);
    if (v.isNull()) return false;
    bool found = false;
    bool hasNull = false;
    for (const auto& item : list) {
        Cell lit = item->evaluateGroup(table, groupRows);
        if (lit.isNull()) hasNull = true;
        else if (v == lit) { found = true; break; }
    }
    return negated ? (!found && !hasNull) : found;
}

void ExprInCondition::print() const {
    std::cout << target->defaultName() << (negated ? " NOT IN (...)" : " IN (...)");
}

// ---------------- SubqueryInCondition ----------------

void SubqueryInCondition::evaluateSubqueryOnce() const {
    cachedSet.clear();
    hasNullInResult = false;
    if (!subquery) {
        evaluated = true;
        return;
    }
    SelectStmt::QueryResult res = subquery->evaluateResult();
    if (res.headers.size() != 1) {
        throw std::runtime_error("IN subquery must return exactly 1 column");
    }
    for (const auto& r : res.rows) {
        if (r[0].isNull()) {
            hasNullInResult = true;
        } else {
            cachedSet.insert(r[0]);
        }
    }
    evaluated = true;
}

void SubqueryInCondition::prepare(const Table& table) const {
    if (target) target->prepare(table);
    evaluateSubqueryOnce();
}

bool SubqueryInCondition::checkCell(const Cell& v) const {
    if (!evaluated) evaluateSubqueryOnce();
    if (v.isNull()) return false;
    bool found = (cachedSet.find(v) != cachedSet.end());
    if (negated) {
        return !found && !hasNullInResult;
    }
    return found;
}

bool SubqueryInCondition::evaluate(const Table& table, const std::vector<Cell>& row) const {
    return checkCell(target->evaluateRow(table, row));
}

bool SubqueryInCondition::evaluate(const Table& table, size_t rowIndex) const {
    return checkCell(target->evaluateRow(table, rowIndex));
}

bool SubqueryInCondition::evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const {
    return checkCell(target->evaluateGroup(table, groupRows));
}

void SubqueryInCondition::print() const {
    std::cout << target->defaultName() << (negated ? " NOT IN (SELECT ...)" : " IN (SELECT ...)");
}
