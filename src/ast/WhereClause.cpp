#include "ast/WhereClause.hpp"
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
