#include <gtest/gtest.h>
#include "ast/WhereClause.hpp"
#include "storage/Database.hpp"

// helper method
Table createTestTable() {
    Table table("test_table");
    table.addColumn("id", Cell::INT);
    table.addColumn("name", Cell::TEXT);
    table.addColumn("price", Cell::DOUBLE);
    table.addColumn("active", Cell::BOOL);
    return table;
}

// COMP OP tests
TEST(WhereClauseTest, ComparisonConditionStorage) {
    ComparisonCondition cond("price", ">=", "67");

    EXPECT_EQ(cond.getColumn(), "price");
    EXPECT_EQ(cond.getOp(), ">=");
    EXPECT_EQ(cond.getValue(), "67");
}

// COMP EVALUATE tests
TEST(WhereClauseTest, ComparisonNumericEvaluate) {
    Table table = createTestTable();
    // id | name | price | active
    std::vector<Cell> row = {Cell(1), Cell(std::string("Laptop")), Cell(100.0), Cell(true)};

    // price >= 100.0 should be TRUE
    ComparisonCondition c1("price", ">=", "100.0");
    EXPECT_TRUE(c1.evaluate(table, row));

    // id != 5 should be TRUE
    ComparisonCondition c2("id", "!=", "5");
    EXPECT_TRUE(c2.evaluate(table, row));

    // price < 50.0 should be FALSE
    ComparisonCondition c3("price", "<=", "100.0");
    EXPECT_TRUE(c3.evaluate(table, row));

    ComparisonCondition c4("price", "=", "100.0");
    EXPECT_TRUE(c4.evaluate(table, row));

    ComparisonCondition c5("price", ">", "101.0");
    EXPECT_FALSE(c5.evaluate(table, row));

    ComparisonCondition c6("price", "<", "50.0");
    EXPECT_FALSE(c6.evaluate(table, row));
}

TEST(WhereClauseTest, ComparisonNullEvaluate) {
    Table table = createTestTable();
    // row with NULL
    std::vector<Cell> row = {Cell(2), Cell(), Cell(0.0), Cell(false)};

    // name IS NULL  should be TRUE
    ComparisonCondition c1("name", "IS", "NULL");
    EXPECT_TRUE(c1.evaluate(table, row));

    // name IS NOT NULL should be FALSE
    ComparisonCondition c2("name", "IS NOT", "NULL");
    EXPECT_FALSE(c2.evaluate(table, row));
}

// LIKE tests
TEST(WhereClauseTest, ComparisonLikeEvaluate) {
    Table table = createTestTable();
    std::vector<Cell> row = {Cell(1), Cell(std::string("Krzysztof")), Cell(0.0), Cell(true)};

    // LIKE 'Krzysz%' shoudl be TRUE
    ComparisonCondition c1("name", "LIKE", "'Krzysz%'");
    EXPECT_TRUE(c1.evaluate(table, row));

    // LIKE '%to_' should also be TRUE
    ComparisonCondition c2("name", "LIKE", "'%to_'");
    EXPECT_TRUE(c2.evaluate(table, row));

    // NOT LIKE 'A%' should be TRUE
    ComparisonCondition c3("name", "NOT LIKE", "'A%'");
    EXPECT_TRUE(c3.evaluate(table, row));

    // LIKE 'Jan' shoudl be FALSE
    ComparisonCondition c4("name", "LIKE", "'Jan'");
    EXPECT_FALSE(c4.evaluate(table, row));

    // LIKE '%a' should be FALSE
    ComparisonCondition c5("name", "LIKE", "'%a'");
    EXPECT_FALSE(c5.evaluate(table, row));
}

// IN tests
TEST(WhereClauseTest, InConditionStorage) {
    std::vector<std::string> values = {"'Apple'", "'Orange'", "'Banana'"};
    InCondition cond("fruit", values);

    EXPECT_EQ(cond.getColumn(), "fruit");
    EXPECT_EQ(cond.getValues(), values);
}

// IN EVALUATE tests
TEST(WhereClauseTest, InEvaluate) {
    Table table = createTestTable();
    std::vector<Cell> row = {Cell(1), Cell(std::string("Apple")), Cell(20.0), Cell(true)};

    // name IN ('Apple', 'Orange', 'Banana') should be TRUE
    std::vector<std::string> fruitList = {"'Apple'", "'Orange'", "'Pear'"};
    InCondition in1("name", fruitList);
    EXPECT_TRUE(in1.evaluate(table, row));

    // name IN ('Banana') (FALSE)
    InCondition i2("name", {"'Banana'"});
    EXPECT_FALSE(i2.evaluate(table, row));

    std::vector<std::string> numList = {"1", "2", "6", "9", "20", "67"};
    InCondition in2("price", numList);
    EXPECT_TRUE(in2.evaluate(table, row));

    std::vector<std::string> numListv2 = {"1", "2", "6", "9", "67"};
    InCondition in3("price", numListv2);
    EXPECT_FALSE(in3.evaluate(table, row));
}

// BETWEEN tests
TEST(WhereClauseTest, BetweenConditionStorage) {
    BetweenCondition cond("age", "1", "67");

    EXPECT_EQ(cond.getColumn(), "age");
    EXPECT_EQ(cond.getMin(), "1");
    EXPECT_EQ(cond.getMax(), "67");
}

// BETWEEN EVALUATE tests
TEST(WhereClauseTest, BetweenEvaluate) {
    Table table = createTestTable();
    std::vector<Cell> row = {Cell(25), Cell(std::string("Jan")), Cell(50.0), Cell(true)};

    // id BETWEEN 20 AND 30 should be TRUE
    BetweenCondition b1("id", "20", "30");
    EXPECT_TRUE(b1.evaluate(table, row));

    // id BETWEEN 40 AND 50 should be FALSE
    BetweenCondition b2("id", "40", "50");
    EXPECT_FALSE(b2.evaluate(table, row));

    // price BETWEEN 40 AND 49 should be FALSE
    BetweenCondition b3("price", "40", "49");
    EXPECT_FALSE(b3.evaluate(table, row));
}

// AND / OR tests
TEST(WhereClauseTest, LogicalConditionNesting) {
    auto left = std::make_unique<ComparisonCondition>("a", "=", "1");
    auto right = std::make_unique<ComparisonCondition>("b", "=", "2");
    LogicalCondition logic(std::move(left), "AND", std::move(right));

    EXPECT_NE(logic.getLeft(), nullptr);
    EXPECT_NE(logic.getRight(), nullptr);
    SUCCEED();
}

// AND / OR EVALUATE tests
TEST(WhereClauseTest, LogicalAndOrEvaluate) {
    Table table = createTestTable();
    std::vector<Cell> row = {Cell(1), Cell(std::string("Test")), Cell(50.0), Cell(true)};

    // (id = 5 AND price > 20.0) should be TRUE
    auto left = std::make_unique<ComparisonCondition>("id", "=", "5");
    auto right = std::make_unique<ComparisonCondition>("price", ">", "20.0");
    LogicalCondition andCond(std::move(left), "AND", std::move(right));
    EXPECT_FALSE(andCond.evaluate(table, row));

    // (id = 99 OR active = true) should be TRUE
    auto leftOr = std::make_unique<ComparisonCondition>("id", "=", "99");
    auto rightOr = std::make_unique<ComparisonCondition>("active", "=", "true");
    LogicalCondition orCond(std::move(leftOr), "OR", std::move(rightOr));
    EXPECT_TRUE(orCond.evaluate(table, row));
}

// <> operator tests
TEST(WhereClauseTest, NotEqualAngleBracketsEvaluate) {
    Table table = createTestTable();
    std::vector<Cell> row = {Cell(10), Cell(std::string("Book")), Cell(25.5), Cell(true)};

    ComparisonCondition c1("id", "<>", "5");
    EXPECT_TRUE(c1.evaluate(table, row));

    ComparisonCondition c2("id", "<>", "10");
    EXPECT_FALSE(c2.evaluate(table, row));
}

// NOT IN tests
TEST(WhereClauseTest, NotInEvaluate) {
    Table table = createTestTable();
    std::vector<Cell> row = {Cell(10), Cell(std::string("Apple")), Cell(20.0), Cell(true)};
    std::vector<Cell> nullRow = {Cell(), Cell(), Cell(), Cell()};

    InCondition notInMatch("name", {"'Apple'", "'Orange'"}, true);
    EXPECT_TRUE(notInMatch.isNegated());
    EXPECT_FALSE(notInMatch.evaluate(table, row));

    InCondition notInMiss("name", {"'Banana'", "'Pear'"}, true);
    EXPECT_TRUE(notInMiss.evaluate(table, row));

    // NULL value should evaluate to false for NOT IN
    EXPECT_FALSE(notInMiss.evaluate(table, nullRow));

    // NOT IN with NULL in list should evaluate to false
    InCondition notInWithNull("id", {"1", "NULL"}, true);
    EXPECT_FALSE(notInWithNull.evaluate(table, row));
}

// NOT BETWEEN tests
TEST(WhereClauseTest, NotBetweenEvaluate) {
    Table table = createTestTable();
    std::vector<Cell> row = {Cell(25), Cell(std::string("Jan")), Cell(-5.5), Cell(true)};
    std::vector<Cell> nullRow = {Cell(), Cell(), Cell(), Cell()};

    BetweenCondition nbInside("id", "20", "30", true);
    EXPECT_TRUE(nbInside.isNegated());
    EXPECT_FALSE(nbInside.evaluate(table, row));

    BetweenCondition nbOutside("id", "40", "50", true);
    EXPECT_TRUE(nbOutside.evaluate(table, row));

    // Negative range bounds
    BetweenCondition bNeg("price", "-10.0", "-1.0", false);
    EXPECT_TRUE(bNeg.evaluate(table, row));

    BetweenCondition nbNeg("price", "-10.0", "-1.0", true);
    EXPECT_FALSE(nbNeg.evaluate(table, row));

    // NULL value should evaluate to false for NOT BETWEEN
    EXPECT_FALSE(nbOutside.evaluate(table, nullRow));
}

// Unary NOT tests
TEST(WhereClauseTest, NotConditionEvaluate) {
    Table table = createTestTable();
    std::vector<Cell> row = {Cell(1), Cell(std::string("Test")), Cell(50.0), Cell(true)};

    auto innerTrue = std::make_unique<ComparisonCondition>("id", "=", "1");
    NotCondition notTrue(std::move(innerTrue));
    EXPECT_FALSE(notTrue.evaluate(table, row));

    auto innerFalse = std::make_unique<ComparisonCondition>("id", "=", "99");
    NotCondition notFalse(std::move(innerFalse));
    EXPECT_TRUE(notFalse.evaluate(table, row));
}

// Column-to-column comparison tests
TEST(WhereClauseTest, ColumnToColumnComparison) {
    Table table("products");
    table.addColumn("name", Cell::TEXT);
    table.addColumn("base_price", Cell::DOUBLE);
    table.addColumn("promo_price", Cell::DOUBLE);
    table.addColumn("stock", Cell::INT);
    table.insertRow({Cell(std::string("Laptop")), Cell(1000.0), Cell(800.0), Cell(10)});
    table.insertRow({Cell(std::string("Mouse")), Cell(50.0), Cell(50.0), Cell(100)});
    table.insertRow({Cell(std::string("base_price")), Cell(20.0), Cell(), Cell(5)});

    ComparisonCondition ltCond("promo_price", "<", "base_price");
    EXPECT_TRUE(ltCond.evaluate(table, size_t(0)));
    EXPECT_FALSE(ltCond.evaluate(table, size_t(1)));
    EXPECT_FALSE(ltCond.evaluate(table, size_t(2))); // NULL promo_price -> false

    ComparisonCondition eqCond("promo_price", "=", "base_price");
    EXPECT_FALSE(eqCond.evaluate(table, size_t(0)));
    EXPECT_TRUE(eqCond.evaluate(table, size_t(1)));
    EXPECT_FALSE(eqCond.evaluate(table, size_t(2))); // NULL -> false

    // Mixed INT and DOUBLE columns
    ComparisonCondition mixedCond("stock", ">", "base_price");
    EXPECT_FALSE(mixedCond.evaluate(table, size_t(0))); // 10 > 1000.0
    EXPECT_TRUE(mixedCond.evaluate(table, size_t(1)));  // 100 > 50.0

    // Quoted string matching a column name must be treated as literal, NOT column
    ComparisonCondition quotedLiteral("name", "=", "'base_price'");
    EXPECT_FALSE(quotedLiteral.evaluate(table, size_t(0)));
    EXPECT_TRUE(quotedLiteral.evaluate(table, size_t(2)));
}

// End-to-end SQL parser integration tests (Flex + Bison + AST)
extern Database db;
extern std::vector<std::vector<std::string>> gui_results;
extern std::vector<std::string> gui_headers;
extern std::string gui_error;
extern void executeSQL(const char* input);

class SqlCoreEnhancementsTest : public ::testing::Test {
protected:
    void SetUp() override {
        for (const auto& name : db.getTableNames()) {
            db.dropTable(name);
        }
        gui_results.clear();
        gui_headers.clear();
        gui_error.clear();
    }
};

TEST_F(SqlCoreEnhancementsTest, NegativeNumbersInInsertUpdateAndWhere) {
    executeSQL(
        "CREATE TABLE temps (id INT, city STRING, temp DOUBLE);"
        "INSERT INTO temps VALUES (-1, 'Warsaw', -5.5), (-2, 'Oslo', -12.25), (3, 'Rome', 18.0);"
    );

    ASSERT_TRUE(db.hasTable("temps"));
    EXPECT_EQ(db.getTable("temps").getRowCount(), 3);

    executeSQL("SELECT city FROM temps WHERE temp < -5.0 ORDER BY id ASC;");
    ASSERT_EQ(gui_results.size(), 2);
    EXPECT_EQ(gui_results[0][0], "Oslo");
    EXPECT_EQ(gui_results[1][0], "Warsaw");

    executeSQL("SELECT city FROM temps WHERE temp BETWEEN -15.0 AND -10.0;");
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "Oslo");

    executeSQL("UPDATE temps SET temp = -20.5 WHERE id = -2;");
    executeSQL("SELECT temp FROM temps WHERE id = -2;");
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "-20.5");
}

TEST_F(SqlCoreEnhancementsTest, SqlSingleAndMultiLineComments) {
    executeSQL(
        "-- Create table with comments\n"
        "CREATE TABLE notes (id INT, body STRING); -- inline comment\n"
        "/* Multi-line\n"
        "   block comment with * stars ** and / slashes\n"
        "*/\n"
        "INSERT INTO notes VALUES (1, 'keep -- inside string'), (2, 'keep /* inside */ too');\n"
        "/**/ SELECT /* mid-query comment */ body FROM notes WHERE id = 1;"
    );

    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "keep -- inside string");

    executeSQL("SELECT body FROM notes WHERE id = 2;");
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "keep /* inside */ too");
}

TEST_F(SqlCoreEnhancementsTest, MultiColumnUpdateViaParser) {
    executeSQL(
        "CREATE TABLE items (id INT, name STRING, price DOUBLE, qty INT);"
        "INSERT INTO items VALUES (1, 'Old', 10.0, 5), (2, 'Keep', 20.0, 8);"
        "UPDATE items SET name = 'New', price = 99.5, qty = -3 WHERE id = 1;"
    );

    executeSQL("SELECT name, price, qty FROM items WHERE id = 1;");
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "New");
    EXPECT_EQ(gui_results[0][1], "99.5");
    EXPECT_EQ(gui_results[0][2], "-3");

    // Second row untouched
    executeSQL("SELECT name, price, qty FROM items WHERE id = 2;");
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "Keep");
    EXPECT_EQ(gui_results[0][1], "20");
    EXPECT_EQ(gui_results[0][2], "8");
}

TEST_F(SqlCoreEnhancementsTest, WhereNotInNotBetweenNeqUnaryNotAndColCompare) {
    executeSQL(
        "CREATE TABLE deals (id INT, name STRING, base_price DOUBLE, promo_price DOUBLE);"
        "INSERT INTO deals VALUES "
        "(1, 'A', 100.0, 80.0),"
        "(2, 'B', 50.0, 50.0),"
        "(3, 'C', 200.0, 150.0),"
        "(4, 'D', 30.0, 35.0);"
    );

    // <> operator
    executeSQL("SELECT name FROM deals WHERE id <> 2 ORDER BY id ASC;");
    ASSERT_EQ(gui_results.size(), 3);
    EXPECT_EQ(gui_results[0][0], "A");
    EXPECT_EQ(gui_results[1][0], "C");
    EXPECT_EQ(gui_results[2][0], "D");

    // NOT IN
    executeSQL("SELECT name FROM deals WHERE name NOT IN ('A', 'C') ORDER BY id ASC;");
    ASSERT_EQ(gui_results.size(), 2);
    EXPECT_EQ(gui_results[0][0], "B");
    EXPECT_EQ(gui_results[1][0], "D");

    // NOT BETWEEN
    executeSQL("SELECT name FROM deals WHERE id NOT BETWEEN 2 AND 3 ORDER BY id ASC;");
    ASSERT_EQ(gui_results.size(), 2);
    EXPECT_EQ(gui_results[0][0], "A");
    EXPECT_EQ(gui_results[1][0], "D");

    // Unary NOT with parentheses and precedence
    executeSQL("SELECT name FROM deals WHERE NOT (id = 1 OR id = 3) ORDER BY id ASC;");
    ASSERT_EQ(gui_results.size(), 2);
    EXPECT_EQ(gui_results[0][0], "B");
    EXPECT_EQ(gui_results[1][0], "D");

    // NOT has higher precedence than AND: NOT id = 1 AND id < 3 -> (NOT id = 1) AND (id < 3) -> id = 2
    executeSQL("SELECT name FROM deals WHERE NOT id = 1 AND id < 3;");
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "B");

    // Column-to-column comparison
    executeSQL("SELECT name FROM deals WHERE promo_price < base_price ORDER BY id ASC;");
    ASSERT_EQ(gui_results.size(), 2);
    EXPECT_EQ(gui_results[0][0], "A");
    EXPECT_EQ(gui_results[1][0], "C");

    executeSQL("SELECT name FROM deals WHERE promo_price > base_price;");
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "D");
}