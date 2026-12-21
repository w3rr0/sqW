#include <gtest/gtest.h>
#include <vector>
#include <string>
#include "storage/Database.hpp"
#include "storage/Table.hpp"

extern Database db;
extern std::vector<std::vector<std::string>> gui_results;
extern std::vector<std::string> gui_headers;
extern std::string gui_error;
extern std::vector<std::string> gui_log;
extern void executeSQL(const char* input);

class AdvancedSqlTest : public ::testing::Test {
protected:
    void SetUp() override {
        for (const auto& name : db.getTableNames()) {
            db.dropTable(name);
        }
        gui_log.clear();
        gui_results.clear();
        gui_headers.clear();
        gui_error.clear();
    }
};

// 1. GROUP BY + HAVING + Multiple Aggregates + Aliases
TEST_F(AdvancedSqlTest, GroupByHavingMultipleAggregatesAndAliases) {
    executeSQL(
        "CREATE TABLE produkty (id INT, kategoria STRING, cena DOUBLE);"
        "INSERT INTO produkty VALUES "
        "(1, 'elektronika', 1000.0),"
        "(2, 'elektronika', 2000.0),"
        "(3, 'elektronika', 3000.0),"
        "(4, 'ksiazki', 50.0),"
        "(5, 'ksiazki', 70.0),"
        "(6, 'jedzenie', 10.0),"
        "(7, 'jedzenie', 20.0),"
        "(8, 'jedzenie', 30.0),"
        "(9, 'jedzenie', 40.0);"
    );

    executeSQL(
        "SELECT kategoria, COUNT(*) AS ile, AVG(cena) AS srednia, MAX(cena) AS maks "
        "FROM produkty "
        "GROUP BY kategoria "
        "HAVING COUNT(*) > 2 "
        "ORDER BY kategoria ASC;"
    );

    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_headers.size(), 4);
    EXPECT_EQ(gui_headers[0], "kategoria");
    EXPECT_EQ(gui_headers[1], "ile");
    EXPECT_EQ(gui_headers[2], "srednia");
    EXPECT_EQ(gui_headers[3], "maks");

    // Only elektronika (3 items) and jedzenie (4 items) survive HAVING COUNT(*) > 2
    ASSERT_EQ(gui_results.size(), 2);

    EXPECT_EQ(gui_results[0][0], "elektronika");
    EXPECT_EQ(gui_results[0][1], "3");
    EXPECT_EQ(gui_results[0][2], "2000");
    EXPECT_EQ(gui_results[0][3], "3000");

    EXPECT_EQ(gui_results[1][0], "jedzenie");
    EXPECT_EQ(gui_results[1][1], "4");
    EXPECT_EQ(gui_results[1][2], "25");
    EXPECT_EQ(gui_results[1][3], "40");
}

TEST_F(AdvancedSqlTest, WholeTableMultiAggregateAndEmptyTable) {
    executeSQL(
        "CREATE TABLE nums (v INT);"
        "INSERT INTO nums VALUES (10), (20), (30), (NULL);"
    );

    executeSQL("SELECT COUNT(*) AS total, COUNT(v) AS non_null, SUM(v) AS suma, AVG(v) AS avg_v, MIN(v) AS min_v, MAX(v) AS max_v FROM nums;");
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "4");
    EXPECT_EQ(gui_results[0][1], "3");
    EXPECT_EQ(gui_results[0][2], "60");
    EXPECT_EQ(gui_results[0][3], "20");
    EXPECT_EQ(gui_results[0][4], "10");
    EXPECT_EQ(gui_results[0][5], "30");

    executeSQL("CREATE TABLE empty_t (x INT);");
    executeSQL("SELECT COUNT(*) AS c, SUM(x) AS s FROM empty_t;");
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "0");
    EXPECT_EQ(gui_results[0][1], "NULL");
}

TEST_F(AdvancedSqlTest, GroupByOrderByAggregateAndNullGroup) {
    executeSQL(
        "CREATE TABLE sales (dept STRING, amount INT);"
        "INSERT INTO sales VALUES ('it', 100), ('it', 200), ('hr', 50), (NULL, 400), (NULL, 100);"
    );

    executeSQL("SELECT dept, SUM(amount) AS total FROM sales GROUP BY dept ORDER BY SUM(amount) DESC;");
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 3);
    EXPECT_EQ(gui_results[0][0], "NULL");
    EXPECT_EQ(gui_results[0][1], "500");
    EXPECT_EQ(gui_results[1][0], "it");
    EXPECT_EQ(gui_results[1][1], "300");
    EXPECT_EQ(gui_results[2][0], "hr");
    EXPECT_EQ(gui_results[2][1], "50");
}

// 2. Arithmetic Expression Tree (+, -, *, /, parentheses, precedence) & UPDATE expressions
TEST_F(AdvancedSqlTest, ArithmeticExpressionsInSelectWhereAndUpdate) {
    executeSQL(
        "CREATE TABLE koszyk (id INT, nazwa STRING, cena DOUBLE, ilosc INT);"
        "INSERT INTO koszyk VALUES (1, 'Mleko', 4.5, 2), (2, 'Kawa', 30.0, 3), (3, 'Chleb', 5.0, 0);"
    );

    // Operator precedence & alias in SELECT + ORDER BY alias
    executeSQL("SELECT nazwa, cena * ilosc AS wartosc, (cena + 1.0) * 2 AS test_prec FROM koszyk WHERE cena * ilosc > 5 ORDER BY wartosc DESC;");
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_headers.size(), 3);
    EXPECT_EQ(gui_headers[1], "wartosc");
    EXPECT_EQ(gui_headers[2], "test_prec");
    ASSERT_EQ(gui_results.size(), 2);
    EXPECT_EQ(gui_results[0][0], "Kawa");
    EXPECT_EQ(gui_results[0][1], "90");
    EXPECT_EQ(gui_results[0][2], "62");
    EXPECT_EQ(gui_results[1][0], "Mleko");
    EXPECT_EQ(gui_results[1][1], "9");
    EXPECT_EQ(gui_results[1][2], "11");

    // UPDATE with arithmetic expression
    executeSQL("UPDATE koszyk SET cena = cena * 1.1, ilosc = ilosc + 1 WHERE ilosc > 0;");
    ASSERT_TRUE(gui_error.empty());

    executeSQL("SELECT nazwa, ROUND(cena, 2) AS c, ilosc FROM koszyk ORDER BY id ASC;");
    ASSERT_EQ(gui_results.size(), 3);
    EXPECT_EQ(gui_results[0][1], "4.95");
    EXPECT_EQ(gui_results[0][2], "3");
    EXPECT_EQ(gui_results[1][1], "33");
    EXPECT_EQ(gui_results[1][2], "4");
    // Chleb (ilosc = 0) untouched
    EXPECT_EQ(gui_results[2][1], "5");
    EXPECT_EQ(gui_results[2][2], "0");
}

TEST_F(AdvancedSqlTest, SimultaneousMultiColumnUpdateAndDivisionByZero) {
    executeSQL(
        "CREATE TABLE pair_t (a INT, b INT);"
        "INSERT INTO pair_t VALUES (10, 20);"
        "UPDATE pair_t SET a = b, b = a;"
    );
    executeSQL("SELECT a, b FROM pair_t;");
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "20");
    EXPECT_EQ(gui_results[0][1], "10");

    // Division by zero should report error cleanly
    executeSQL("SELECT a / 0 FROM pair_t;");
    EXPECT_FALSE(gui_error.empty());
}

// 3. Scalar Functions: UPPER, LOWER, LENGTH, ABS, ROUND
TEST_F(AdvancedSqlTest, ScalarFunctionsInSelectWhereAndUpdate) {
    executeSQL(
        "CREATE TABLE items (id INT, name STRING, delta DOUBLE);"
        "INSERT INTO items VALUES (1, 'Laptop', -12.346), (2, 'Pen', 3.7), (3, NULL, NULL);"
    );

    executeSQL("SELECT UPPER(name) AS up, LOWER(name) AS lo, LENGTH(name) AS len, ABS(delta) AS abs_d, ROUND(delta) AS r0, ROUND(delta, 2) AS r2 FROM items ORDER BY id ASC;");
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 3);

    EXPECT_EQ(gui_results[0][0], "LAPTOP");
    EXPECT_EQ(gui_results[0][1], "laptop");
    EXPECT_EQ(gui_results[0][2], "6");
    EXPECT_EQ(gui_results[0][3], "12.346");
    EXPECT_EQ(gui_results[0][4], "-12");
    EXPECT_EQ(gui_results[0][5], "-12.35");

    EXPECT_EQ(gui_results[1][0], "PEN");
    EXPECT_EQ(gui_results[1][1], "pen");
    EXPECT_EQ(gui_results[1][2], "3");
    EXPECT_EQ(gui_results[1][3], "3.7");
    EXPECT_EQ(gui_results[1][4], "4");
    EXPECT_EQ(gui_results[1][5], "3.7");

    // NULL propagation
    EXPECT_EQ(gui_results[2][0], "NULL");
    EXPECT_EQ(gui_results[2][2], "NULL");
    EXPECT_EQ(gui_results[2][3], "NULL");
    EXPECT_EQ(gui_results[2][5], "NULL");

    // Scalar function in WHERE and UPDATE
    executeSQL("SELECT name FROM items WHERE LENGTH(name) > 3;");
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "Laptop");

    executeSQL("UPDATE items SET name = UPPER(name) WHERE id = 2;");
    executeSQL("SELECT name FROM items WHERE id = 2;");
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "PEN");
}

// 4. CREATE TABLE ... AS SELECT ... (CTAS)
TEST_F(AdvancedSqlTest, CreateTableAsSelect) {
    executeSQL(
        "CREATE TABLE src (id INT, cat STRING, price DOUBLE);"
        "INSERT INTO src VALUES (1, 'tech', 100.0), (2, 'tech', 200.0), (3, 'food', 20.0);"
        "CREATE TABLE summary AS SELECT cat, COUNT(*) AS cnt, ROUND(AVG(price), 2) AS avg_price FROM src GROUP BY cat ORDER BY cat ASC;"
    );

    ASSERT_TRUE(gui_error.empty());
    ASSERT_TRUE(db.hasTable("summary"));
    const Table& summary = db.getTable("summary");
    ASSERT_EQ(summary.getColumnCount(), 3);
    EXPECT_EQ(summary.getColumns()[0].getName(), "cat");
    EXPECT_EQ(summary.getColumns()[0].getType(), Cell::TEXT);
    EXPECT_EQ(summary.getColumns()[1].getName(), "cnt");
    EXPECT_EQ(summary.getColumns()[1].getType(), Cell::INT);
    EXPECT_EQ(summary.getColumns()[2].getName(), "avg_price");
    EXPECT_EQ(summary.getColumns()[2].getType(), Cell::DOUBLE);

    executeSQL("SELECT * FROM summary ORDER BY cat ASC;");
    ASSERT_EQ(gui_results.size(), 2);
    EXPECT_EQ(gui_results[0][0], "food");
    EXPECT_EQ(gui_results[0][1], "1");
    EXPECT_EQ(gui_results[0][2], "20");
    EXPECT_EQ(gui_results[1][0], "tech");
    EXPECT_EQ(gui_results[1][1], "2");
    EXPECT_EQ(gui_results[1][2], "150");

    // CTAS with failing source should NOT create orphan table
    executeSQL("CREATE TABLE bad_ctas AS SELECT * FROM missing_table;");
    EXPECT_FALSE(gui_error.empty());
    EXPECT_FALSE(db.hasTable("bad_ctas"));
}

// 5. Subqueries in WHERE (IN, NOT IN, Scalar) and HAVING
TEST_F(AdvancedSqlTest, SubqueriesInWhereAndHaving) {
    executeSQL(
        "CREATE TABLE users (id INT, name STRING);"
        "INSERT INTO users VALUES (1, 'Anna'), (2, 'Bartek'), (3, 'Celina'), (4, 'Dawid');"
        "CREATE TABLE orders (oid INT, user_id INT, total DOUBLE);"
        "INSERT INTO orders VALUES (10, 1, 250.0), (11, 3, 500.0), (12, 1, 150.0);"
    );

    // IN subquery
    executeSQL("SELECT name FROM users WHERE id IN (SELECT user_id FROM orders) ORDER BY id ASC;");
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 2);
    EXPECT_EQ(gui_results[0][0], "Anna");
    EXPECT_EQ(gui_results[1][0], "Celina");

    // NOT IN subquery
    executeSQL("SELECT name FROM users WHERE id NOT IN (SELECT user_id FROM orders) ORDER BY id ASC;");
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 2);
    EXPECT_EQ(gui_results[0][0], "Bartek");
    EXPECT_EQ(gui_results[1][0], "Dawid");

    // Scalar subquery in WHERE: salary > (SELECT AVG(salary) FROM employees)
    executeSQL(
        "CREATE TABLE employees (id INT, name STRING, dept STRING, salary DOUBLE);"
        "INSERT INTO employees VALUES "
        "(1, 'Adam', 'it', 5000.0),"
        "(2, 'Ewa', 'it', 7000.0),"
        "(3, 'Jan', 'hr', 3000.0),"
        "(4, 'Ola', 'hr', 5000.0);"
    );

    // AVG salary = 5000.0; only Ewa (7000) is strictly greater
    executeSQL("SELECT name, salary FROM employees WHERE salary > (SELECT AVG(salary) FROM employees);");
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "Ewa");
    EXPECT_EQ(gui_results[0][1], "7000");

    // Scalar subquery with = MAX(...)
    executeSQL("SELECT name FROM employees WHERE salary = (SELECT MIN(salary) FROM employees);");
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "Jan");

    // Scalar subquery inside HAVING: departments with AVG(salary) > overall AVG(salary)
    executeSQL("SELECT dept FROM employees GROUP BY dept HAVING AVG(salary) > (SELECT AVG(salary) FROM employees);");
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "it");

    // Scalar subquery returning multiple rows must report error cleanly
    executeSQL("SELECT name FROM employees WHERE salary > (SELECT salary FROM employees);");
    EXPECT_FALSE(gui_error.empty());
}
