#include "ast/Expr.hpp"
#include "ast/SelectStmt.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace {
    thread_local std::string s_activeSingleTableAlias;
} // namespace

SingleTableAliasScope::SingleTableAliasScope(const std::string& alias)
    : prevAlias(s_activeSingleTableAlias) {
    s_activeSingleTableAlias = alias;
}

SingleTableAliasScope::~SingleTableAliasScope() {
    s_activeSingleTableAlias = prevAlias;
}

size_t resolveColumnIndex(const Table& table, const std::string& colName) {
    const auto& cols = table.getColumns();

    // Exact match (handles normal "col" and joined "alias.col")
    for (size_t i = 0; i < cols.size(); ++i) {
        if (cols[i].getName() == colName) return i;
    }

    size_t dotPos = colName.find('.');
    if (dotPos != std::string::npos) {
        // Qualified name on a single non-joined table (e.g. "users.name" or "u.name")
        std::string prefix = colName.substr(0, dotPos);
        std::string bare = colName.substr(dotPos + 1);
        if (prefix == table.getName() || (!s_activeSingleTableAlias.empty() && prefix == s_activeSingleTableAlias)) {
            for (size_t i = 0; i < cols.size(); ++i) {
                if (cols[i].getName() == bare) return i;
            }
        }
        throw std::invalid_argument("Column not found: " + colName);
    }

    // Unqualified name on a joined table: match suffix ".colName"
    std::string suffix = "." + colName;
    size_t matchIdx = size_t(-1);
    size_t matchCount = 0;
    for (size_t i = 0; i < cols.size(); ++i) {
        const std::string& cname = cols[i].getName();
        if (cname.size() > suffix.size() &&
            cname.compare(cname.size() - suffix.size(), suffix.size(), suffix) == 0) {
            matchIdx = i;
            matchCount++;
        }
    }
    if (matchCount == 1) return matchIdx;
    if (matchCount > 1) {
        throw std::invalid_argument("Ambiguous column name: " + colName);
    }
    throw std::invalid_argument("Column not found: " + colName);
}

static double toDoubleValue(const Cell& c) {
    if (c.getType() == Cell::INT) return static_cast<double>(c.as<int>());
    if (c.getType() == Cell::DOUBLE) return c.as<double>();
    throw std::invalid_argument("Expected numeric expression");
}

static bool isNumericType(Cell::Type t) {
    return t == Cell::INT || t == Cell::DOUBLE;
}

Cell coerceCellToType(const Cell& cell, Cell::Type targetType) {
    if (cell.isNull()) return Cell();
    if (cell.getType() == targetType) return cell;

    if (targetType == Cell::DOUBLE && cell.getType() == Cell::INT) {
        return Cell(static_cast<double>(cell.as<int>()));
    }
    if (targetType == Cell::INT && cell.getType() == Cell::DOUBLE) {
        return Cell(static_cast<int>(std::llround(cell.as<double>())));
    }
    if (targetType == Cell::TEXT) {
        std::ostringstream ss;
        ss << cell;
        return Cell(ss.str());
    }
    if (targetType == Cell::BOOL && cell.getType() == Cell::INT) {
        return Cell(cell.as<int>() != 0);
    }
    throw std::invalid_argument("Incompatible value type for target column");
}

// ---------------- LiteralExpr ----------------

LiteralExpr::LiteralExpr(Cell val, std::string text)
    : value(std::move(val)), displayText(std::move(text)) {
    if (displayText.empty()) {
        std::ostringstream ss;
        ss << value;
        displayText = ss.str();
    }
}

Cell LiteralExpr::evaluateRow(const Table&, size_t) const {
    return value;
}

Cell LiteralExpr::evaluateRow(const Table&, const std::vector<Cell>&) const {
    return value;
}

Cell LiteralExpr::evaluateGroup(const Table&, const std::vector<size_t>&) const {
    return value;
}

// ---------------- ColumnExpr ----------------

void ColumnExpr::prepare(const Table& table) const {
    cachedTable = &table;
    cachedColIdx = size_t(-1);
    isBoolLiteral = false;

    try {
        cachedColIdx = resolveColumnIndex(table, colName);
        prepared = true;
        return;
    } catch (const std::invalid_argument& e) {
        // Preserve ambiguous column error rather than falling through
        std::string msg = e.what();
        if (msg.find("Ambiguous") != std::string::npos) {
            throw;
        }
    }

    std::string lower = colName;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower == "true") {
        isBoolLiteral = true;
        boolLiteralVal = true;
        prepared = true;
        return;
    }
    if (lower == "false") {
        isBoolLiteral = true;
        boolLiteralVal = false;
        prepared = true;
        return;
    }

    throw std::invalid_argument("Column not found: " + colName);
}

Cell ColumnExpr::evaluateRow(const Table& table, size_t rowIndex) const {
    if (!prepared || cachedTable != &table) {
        prepare(table);
    }
    if (isBoolLiteral) return Cell(boolLiteralVal);
    return table.getColumns()[cachedColIdx].get(rowIndex);
}

Cell ColumnExpr::evaluateRow(const Table& table, const std::vector<Cell>& row) const {
    if (!prepared || cachedTable != &table) {
        prepare(table);
    }
    if (isBoolLiteral) return Cell(boolLiteralVal);
    return row[cachedColIdx];
}

Cell::Type ColumnExpr::inferType(const Table& table) const {
    if (!prepared || cachedTable != &table) {
        prepare(table);
    }
    if (isBoolLiteral) return Cell::BOOL;
    return table.getColumns()[cachedColIdx].getType();
}

// ---------------- UnaryExpr ----------------

void UnaryExpr::prepare(const Table& table) const {
    if (operand) operand->prepare(table);
}

Cell UnaryExpr::applyUnary(const Cell& val) const {
    if (val.isNull()) return Cell();
    if (op == '+') {
        if (!isNumericType(val.getType())) {
            throw std::invalid_argument("Unary '+' requires numeric operand");
        }
        return val;
    }
    if (op == '-') {
        if (val.getType() == Cell::INT) return Cell(-val.as<int>());
        if (val.getType() == Cell::DOUBLE) return Cell(-val.as<double>());
        throw std::invalid_argument("Unary '-' requires numeric operand");
    }
    throw std::invalid_argument("Unsupported unary operator");
}

Cell UnaryExpr::evaluateRow(const Table& table, size_t rowIndex) const {
    return applyUnary(operand->evaluateRow(table, rowIndex));
}

Cell UnaryExpr::evaluateRow(const Table& table, const std::vector<Cell>& row) const {
    return applyUnary(operand->evaluateRow(table, row));
}

Cell UnaryExpr::evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const {
    return applyUnary(operand->evaluateGroup(table, groupRows));
}

Cell::Type UnaryExpr::inferType(const Table& table) const {
    return operand ? operand->inferType(table) : Cell::DOUBLE;
}

std::string UnaryExpr::defaultName() const {
    return std::string(1, op) + (operand ? operand->defaultName() : "");
}

// ---------------- BinaryExpr ----------------

void BinaryExpr::prepare(const Table& table) const {
    if (left) left->prepare(table);
    if (right) right->prepare(table);
}

Cell BinaryExpr::applyBinary(const Cell& lhs, const Cell& rhs) const {
    if (lhs.isNull() || rhs.isNull()) return Cell();

    if (op == '+' && lhs.getType() == Cell::TEXT && rhs.getType() == Cell::TEXT) {
        return Cell(lhs.as<std::string>() + rhs.as<std::string>());
    }

    if (!isNumericType(lhs.getType()) || !isNumericType(rhs.getType())) {
        throw std::invalid_argument(std::string("Arithmetic operator '") + op + "' requires numeric operands");
    }

    bool bothInt = (lhs.getType() == Cell::INT && rhs.getType() == Cell::INT);
    if (bothInt && op != '/') {
        long long a = lhs.as<int>();
        long long b = rhs.as<int>();
        long long res = 0;
        switch (op) {
            case '+': res = a + b; break;
            case '-': res = a - b; break;
            case '*': res = a * b; break;
            default: break;
        }
        if (res >= std::numeric_limits<int>::min() && res <= std::numeric_limits<int>::max()) {
            return Cell(static_cast<int>(res));
        }
        return Cell(static_cast<double>(res));
    }

    double a = toDoubleValue(lhs);
    double b = toDoubleValue(rhs);
    switch (op) {
        case '+': return Cell(a + b);
        case '-': return Cell(a - b);
        case '*': return Cell(a * b);
        case '/':
            if (b == 0.0) {
                throw std::runtime_error("Division by zero");
            }
            return Cell(a / b);
        default:
            throw std::invalid_argument("Unsupported binary operator");
    }
}

Cell BinaryExpr::evaluateRow(const Table& table, size_t rowIndex) const {
    return applyBinary(left->evaluateRow(table, rowIndex), right->evaluateRow(table, rowIndex));
}

Cell BinaryExpr::evaluateRow(const Table& table, const std::vector<Cell>& row) const {
    return applyBinary(left->evaluateRow(table, row), right->evaluateRow(table, row));
}

Cell BinaryExpr::evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const {
    return applyBinary(left->evaluateGroup(table, groupRows), right->evaluateGroup(table, groupRows));
}

bool BinaryExpr::containsAggregate() const {
    return (left && left->containsAggregate()) || (right && right->containsAggregate());
}

Cell::Type BinaryExpr::inferType(const Table& table) const {
    Cell::Type lt = left ? left->inferType(table) : Cell::NULL_TYPE;
    Cell::Type rt = right ? right->inferType(table) : Cell::NULL_TYPE;
    if (op == '+' && lt == Cell::TEXT && rt == Cell::TEXT) return Cell::TEXT;
    if (op == '/') return Cell::DOUBLE;
    if (lt == Cell::INT && rt == Cell::INT) return Cell::INT;
    return Cell::DOUBLE;
}

std::string BinaryExpr::defaultName() const {
    return (left ? left->defaultName() : "") + " " + std::string(1, op) + " " + (right ? right->defaultName() : "");
}

// ---------------- ScalarFuncExpr ----------------

void ScalarFuncExpr::prepare(const Table& table) const {
    for (const auto& a : args) {
        if (a) a->prepare(table);
    }
}

std::string ScalarFuncExpr::funcName() const {
    switch (func) {
        case FuncType::UPPER:  return "UPPER";
        case FuncType::LOWER:  return "LOWER";
        case FuncType::LENGTH: return "LENGTH";
        case FuncType::ABS:    return "ABS";
        case FuncType::ROUND:  return "ROUND";
    }
    return "FUNC";
}

Cell ScalarFuncExpr::applyFunc(const std::vector<Cell>& evaluatedArgs) const {
    if (evaluatedArgs.empty()) {
        throw std::invalid_argument(funcName() + " requires at least 1 argument");
    }
    const Cell& arg0 = evaluatedArgs[0];
    if (arg0.isNull()) return Cell();

    switch (func) {
        case FuncType::UPPER: {
            if (arg0.getType() != Cell::TEXT) {
                throw std::invalid_argument("UPPER() requires a TEXT/STRING argument");
            }
            std::string s = arg0.as<std::string>();
            for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            return Cell(std::move(s));
        }
        case FuncType::LOWER: {
            if (arg0.getType() != Cell::TEXT) {
                throw std::invalid_argument("LOWER() requires a TEXT/STRING argument");
            }
            std::string s = arg0.as<std::string>();
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return Cell(std::move(s));
        }
        case FuncType::LENGTH: {
            if (arg0.getType() != Cell::TEXT) {
                throw std::invalid_argument("LENGTH() requires a TEXT/STRING argument");
            }
            return Cell(static_cast<int>(arg0.as<std::string>().size()));
        }
        case FuncType::ABS: {
            if (arg0.getType() == Cell::INT) return Cell(std::abs(arg0.as<int>()));
            if (arg0.getType() == Cell::DOUBLE) return Cell(std::fabs(arg0.as<double>()));
            throw std::invalid_argument("ABS() requires a numeric argument");
        }
        case FuncType::ROUND: {
            if (!isNumericType(arg0.getType())) {
                throw std::invalid_argument("ROUND() requires a numeric argument");
            }
            int digits = 0;
            if (evaluatedArgs.size() >= 2) {
                const Cell& arg1 = evaluatedArgs[1];
                if (arg1.isNull()) return Cell();
                if (arg1.getType() == Cell::INT) digits = arg1.as<int>();
                else if (arg1.getType() == Cell::DOUBLE) digits = static_cast<int>(arg1.as<double>());
                else throw std::invalid_argument("ROUND() precision must be numeric");
            }
            double val = toDoubleValue(arg0);
            if (digits == 0) {
                double r = std::round(val);
                if (r == 0.0) r = 0.0; // avoid -0.0
                return Cell(r);
            }
            double factor = std::pow(10.0, digits);
            double r = std::round(val * factor) / factor;
            if (r == 0.0) r = 0.0;
            return Cell(r);
        }
    }
    return Cell();
}

Cell ScalarFuncExpr::evaluateRow(const Table& table, size_t rowIndex) const {
    std::vector<Cell> vals;
    vals.reserve(args.size());
    for (const auto& a : args) {
        vals.push_back(a->evaluateRow(table, rowIndex));
    }
    return applyFunc(vals);
}

Cell ScalarFuncExpr::evaluateRow(const Table& table, const std::vector<Cell>& row) const {
    std::vector<Cell> vals;
    vals.reserve(args.size());
    for (const auto& a : args) {
        vals.push_back(a->evaluateRow(table, row));
    }
    return applyFunc(vals);
}

Cell ScalarFuncExpr::evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const {
    std::vector<Cell> vals;
    vals.reserve(args.size());
    for (const auto& a : args) {
        vals.push_back(a->evaluateGroup(table, groupRows));
    }
    return applyFunc(vals);
}

bool ScalarFuncExpr::containsAggregate() const {
    for (const auto& a : args) {
        if (a && a->containsAggregate()) return true;
    }
    return false;
}

Cell::Type ScalarFuncExpr::inferType(const Table& table) const {
    switch (func) {
        case FuncType::UPPER:
        case FuncType::LOWER:  return Cell::TEXT;
        case FuncType::LENGTH: return Cell::INT;
        case FuncType::ABS:    return args.empty() ? Cell::DOUBLE : args[0]->inferType(table);
        case FuncType::ROUND:  return Cell::DOUBLE;
    }
    return Cell::NULL_TYPE;
}

std::string ScalarFuncExpr::defaultName() const {
    std::string out = funcName() + "(";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) out += ", ";
        out += args[i] ? args[i]->defaultName() : "";
    }
    out += ")";
    return out;
}

// ---------------- AggregateExpr ----------------

void AggregateExpr::prepare(const Table& table) const {
    if (!isStar && arg) {
        arg->prepare(table);
    }
}

std::string AggregateExpr::aggName() const {
    switch (aggType) {
        case AggType::COUNT: return "COUNT";
        case AggType::SUM:   return "SUM";
        case AggType::AVG:   return "AVG";
        case AggType::MIN:   return "MIN";
        case AggType::MAX:   return "MAX";
    }
    return "AGG";
}

Cell AggregateExpr::evaluateRow(const Table&, size_t) const {
    throw std::runtime_error("Aggregate function '" + defaultName() + "' cannot be evaluated in a non-grouped row context");
}

Cell AggregateExpr::evaluateRow(const Table&, const std::vector<Cell>&) const {
    throw std::runtime_error("Aggregate function '" + defaultName() + "' cannot be evaluated in a non-grouped row context");
}

Cell AggregateExpr::evaluateGroup(const Table& table, const std::vector<size_t>& groupRows) const {
    if (aggType == AggType::COUNT && isStar) {
        return Cell(static_cast<int>(groupRows.size()));
    }

    if (aggType == AggType::COUNT) {
        int count = 0;
        for (size_t idx : groupRows) {
            if (!arg->evaluateRow(table, idx).isNull()) {
                count++;
            }
        }
        return Cell(count);
    }

    if (aggType == AggType::SUM) {
        double sumDouble = 0.0;
        long long sumInt = 0;
        bool allInt = true;
        bool hasNonNull = false;

        for (size_t idx : groupRows) {
            Cell c = arg->evaluateRow(table, idx);
            if (c.isNull()) continue;
            if (c.getType() == Cell::INT) {
                sumInt += c.as<int>();
                sumDouble += c.as<int>();
                hasNonNull = true;
            } else if (c.getType() == Cell::DOUBLE) {
                allInt = false;
                sumDouble += c.as<double>();
                hasNonNull = true;
            } else {
                throw std::invalid_argument("SUM() requires numeric values");
            }
        }
        if (!hasNonNull) return Cell();
        if (allInt && sumInt >= std::numeric_limits<int>::min() && sumInt <= std::numeric_limits<int>::max()) {
            return Cell(static_cast<int>(sumInt));
        }
        return Cell(sumDouble);
    }

    if (aggType == AggType::AVG) {
        double sum = 0.0;
        size_t count = 0;
        for (size_t idx : groupRows) {
            Cell c = arg->evaluateRow(table, idx);
            if (c.isNull()) continue;
            if (c.getType() == Cell::INT) {
                sum += c.as<int>();
                count++;
            } else if (c.getType() == Cell::DOUBLE) {
                sum += c.as<double>();
                count++;
            } else {
                throw std::invalid_argument("AVG() requires numeric values");
            }
        }
        if (count == 0) return Cell();
        return Cell(sum / static_cast<double>(count));
    }

    if (aggType == AggType::MIN || aggType == AggType::MAX) {
        Cell best;
        bool found = false;
        for (size_t idx : groupRows) {
            Cell c = arg->evaluateRow(table, idx);
            if (c.isNull()) continue;
            if (!found) {
                best = std::move(c);
                found = true;
            } else if (aggType == AggType::MIN) {
                if (c < best) best = std::move(c);
            } else {
                if (c > best) best = std::move(c);
            }
        }
        return found ? best : Cell();
    }

    return Cell();
}

Cell::Type AggregateExpr::inferType(const Table& table) const {
    switch (aggType) {
        case AggType::COUNT: return Cell::INT;
        case AggType::AVG:   return Cell::DOUBLE;
        case AggType::SUM: {
            Cell::Type inner = arg ? arg->inferType(table) : Cell::DOUBLE;
            return (inner == Cell::INT) ? Cell::INT : Cell::DOUBLE;
        }
        case AggType::MIN:
        case AggType::MAX:
            return arg ? arg->inferType(table) : Cell::NULL_TYPE;
    }
    return Cell::NULL_TYPE;
}

std::string AggregateExpr::defaultName() const {
    return aggName() + "(" + (isStar ? "*" : (arg ? arg->defaultName() : "")) + ")";
}

// ---------------- SubqueryExpr ----------------

void SubqueryExpr::evaluateSubqueryOnce() const {
    if (!subquery) {
        cachedScalar = Cell();
        cachedType = Cell::NULL_TYPE;
        evaluated = true;
        return;
    }
    SelectStmt::QueryResult res = subquery->evaluateResult();
    if (res.headers.size() != 1) {
        throw std::runtime_error("Scalar subquery must return exactly 1 column");
    }
    if (res.rows.size() > 1) {
        throw std::runtime_error("Scalar subquery returned more than 1 row");
    }
    if (res.rows.empty()) {
        cachedScalar = Cell();
        cachedType = res.columnTypes.empty() ? Cell::NULL_TYPE : res.columnTypes[0];
    } else {
        cachedScalar = res.rows[0][0];
        cachedType = cachedScalar.getType();
    }
    evaluated = true;
}

void SubqueryExpr::prepare(const Table&) const {
    evaluateSubqueryOnce();
}

Cell SubqueryExpr::evaluateRow(const Table&, size_t) const {
    if (!evaluated) evaluateSubqueryOnce();
    return cachedScalar;
}

Cell SubqueryExpr::evaluateRow(const Table&, const std::vector<Cell>&) const {
    if (!evaluated) evaluateSubqueryOnce();
    return cachedScalar;
}

Cell SubqueryExpr::evaluateGroup(const Table&, const std::vector<size_t>&) const {
    if (!evaluated) evaluateSubqueryOnce();
    return cachedScalar;
}

Cell::Type SubqueryExpr::inferType(const Table&) const {
    if (!evaluated) evaluateSubqueryOnce();
    return cachedType;
}
