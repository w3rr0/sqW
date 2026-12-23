#include <gtest/gtest.h>
#include <vector>
#include <string>
#include "ast/SelectStmt.hpp"
#include "storage/Database.hpp"
#include "storage/ResultSet.hpp"

extern Database db;
extern std::vector<std::vector<std::string>> gui_results;
extern std::vector<std::string> gui_headers;
extern std::string gui_error;
extern std::vector<std::string> gui_log;
extern void executeSQL(const char* input);

class JoinSqlTest : public ::testing::Test {
protected:
    void SetUp() override {
        for (const auto& name : db.getTableNames()) {
            db.dropTable(name);
        }
        gui_log.clear();
        gui_results.clear();
        gui_headers.clear();
        gui_error.clear();

        executeSQL(
            "CREATE TABLE users (id INT, name STRING, city STRING);"
            "INSERT INTO users VALUES "
            "(1, 'Anna', 'Krakow'),"
            "(2, 'Bartek', 'Warszawa'),"
            "(3, 'Celina', 'Gdansk'),"
            "(4, 'Dawid', 'Krakow');"
            "CREATE TABLE orders (id INT, user_id INT, prod_id INT, qty INT);"
            "INSERT INTO orders VALUES "
            "(10, 1, 100, 2),"
            "(11, 1, 101, 1),"
            "(12, 2, 100, 3),"
            "(13, 99, 102, 1);" // orphan order (no matching user)
            "CREATE TABLE products (id INT, title STRING, price DOUBLE);"
            "INSERT INTO products VALUES "
            "(100, 'Laptop', 3000.0),"
            "(101, 'Mouse', 100.0),"
            "(102, 'Desk', 800.0);"
        );
    }
};

TEST_F(JoinSqlTest, InnerJoinWithAliasesAndWithoutAliases) {
    // With short aliases
    executeSQL(
        "SELECT u.name AS klient, o.id AS zamowienie, o.qty "
        "FROM users u "
        "INNER JOIN orders o ON u.id = o.user_id "
        "ORDER BY o.id ASC;"
    );
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_headers.size(), 3);
    EXPECT_EQ(gui_headers[0], "klient");
    EXPECT_EQ(gui_headers[1], "zamowienie");
    EXPECT_EQ(gui_headers[2], "o.qty");

    ASSERT_EQ(gui_results.size(), 3);
    EXPECT_EQ(gui_results[0][0], "Anna");   EXPECT_EQ(gui_results[0][1], "10"); EXPECT_EQ(gui_results[0][2], "2");
    EXPECT_EQ(gui_results[1][0], "Anna");   EXPECT_EQ(gui_results[1][1], "11"); EXPECT_EQ(gui_results[1][2], "1");
    EXPECT_EQ(gui_results[2][0], "Bartek"); EXPECT_EQ(gui_results[2][1], "12"); EXPECT_EQ(gui_results[2][2], "3");

    // Without aliases (using table names) & reversed ON order & unambiguous bare column 'qty'
    executeSQL(
        "SELECT users.name, qty "
        "FROM users JOIN orders ON orders.user_id = users.id "
        "ORDER BY orders.id ASC;"
    );
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 3);
    EXPECT_EQ(gui_results[0][0], "Anna");
    EXPECT_EQ(gui_results[2][1], "3");
}

TEST_F(JoinSqlTest, LeftRightFullAndCrossJoin) {
    // LEFT JOIN: Celina (3) and Dawid (4) have no orders -> o.id is NULL
    executeSQL(
        "SELECT u.name, o.id "
        "FROM users AS u "
        "LEFT OUTER JOIN orders AS o ON u.id = o.user_id "
        "ORDER BY u.id ASC, o.id ASC;"
    );
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 5);
    EXPECT_EQ(gui_results[0][0], "Anna");   EXPECT_EQ(gui_results[0][1], "10");
    EXPECT_EQ(gui_results[1][0], "Anna");   EXPECT_EQ(gui_results[1][1], "11");
    EXPECT_EQ(gui_results[2][0], "Bartek"); EXPECT_EQ(gui_results[2][1], "12");
    EXPECT_EQ(gui_results[3][0], "Celina"); EXPECT_EQ(gui_results[3][1], "NULL");
    EXPECT_EQ(gui_results[4][0], "Dawid");  EXPECT_EQ(gui_results[4][1], "NULL");

    // RIGHT JOIN: orphan order 13 (user_id=99) appears with u.name = NULL
    executeSQL(
        "SELECT u.name, o.id "
        "FROM users u "
        "RIGHT JOIN orders o ON u.id = o.user_id "
        "ORDER BY o.id ASC;"
    );
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 4);
    EXPECT_EQ(gui_results[0][0], "Anna");   EXPECT_EQ(gui_results[0][1], "10");
    EXPECT_EQ(gui_results[1][0], "Anna");   EXPECT_EQ(gui_results[1][1], "11");
    EXPECT_EQ(gui_results[2][0], "Bartek"); EXPECT_EQ(gui_results[2][1], "12");
    EXPECT_EQ(gui_results[3][0], "NULL");   EXPECT_EQ(gui_results[3][1], "13");

    // FULL OUTER JOIN: 3 matched + 2 unmatched users + 1 unmatched order = 6 rows
    executeSQL(
        "SELECT u.name, o.id "
        "FROM users u "
        "FULL OUTER JOIN orders o ON u.id = o.user_id;"
    );
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 6);

    // CROSS JOIN: 4 users * 3 products = 12 rows
    executeSQL("SELECT u.name, p.title FROM users u CROSS JOIN products p;");
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 12);
}

TEST_F(JoinSqlTest, ThreeWayJoinWithGroupByHavingOrderByAndCtas) {
    // 3-way JOIN + arithmetic + GROUP BY + HAVING + ORDER BY alias
    executeSQL(
        "SELECT u.name AS klient, COUNT(o.id) AS zamowien, SUM(o.qty * p.price) AS wydatki "
        "FROM users u "
        "LEFT JOIN orders o ON u.id = o.user_id "
        "LEFT JOIN products p ON o.prod_id = p.id "
        "GROUP BY u.id, u.name "
        "ORDER BY u.id ASC;"
    );
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 4);
    // Anna: 2*3000 + 1*100 = 6100 (2 orders)
    EXPECT_EQ(gui_results[0][0], "Anna");   EXPECT_EQ(gui_results[0][1], "2"); EXPECT_EQ(gui_results[0][2], "6100");
    // Bartek: 3*3000 = 9000 (1 order)
    EXPECT_EQ(gui_results[1][0], "Bartek"); EXPECT_EQ(gui_results[1][1], "1"); EXPECT_EQ(gui_results[1][2], "9000");
    // Celina & Dawid: 0 orders, SUM = NULL
    EXPECT_EQ(gui_results[2][0], "Celina"); EXPECT_EQ(gui_results[2][1], "0"); EXPECT_EQ(gui_results[2][2], "NULL");
    EXPECT_EQ(gui_results[3][0], "Dawid");  EXPECT_EQ(gui_results[3][1], "0"); EXPECT_EQ(gui_results[3][2], "NULL");

    // CTAS from a 3-way JOIN with HAVING
    executeSQL(
        "CREATE TABLE vip_raport AS "
        "SELECT u.name AS klient, SUM(o.qty * p.price) AS wydatki "
        "FROM users u "
        "JOIN orders o ON u.id = o.user_id "
        "JOIN products p ON o.prod_id = p.id "
        "GROUP BY u.id, u.name "
        "HAVING SUM(o.qty * p.price) >= 7000;"
    );
    ASSERT_TRUE(gui_error.empty());
    ASSERT_TRUE(db.hasTable("vip_raport"));

    executeSQL("SELECT * FROM vip_raport;");
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "Bartek");
    EXPECT_EQ(gui_results[0][1], "9000");
}

TEST_F(JoinSqlTest, SelfJoinAndComplexOnCondition) {
    executeSQL(
        "CREATE TABLE staff (id INT, name STRING, manager_id INT);"
        "INSERT INTO staff VALUES (1, 'CEO', NULL), (2, 'Alice', 1), (3, 'Bob', 2);"
    );

    // Self-JOIN using distinct aliases
    executeSQL(
        "SELECT e.name AS pracownik, m.name AS szef "
        "FROM staff e "
        "LEFT JOIN staff m ON e.manager_id = m.id "
        "ORDER BY e.id ASC;"
    );
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 3);
    EXPECT_EQ(gui_results[0][0], "CEO");   EXPECT_EQ(gui_results[0][1], "NULL");
    EXPECT_EQ(gui_results[1][0], "Alice"); EXPECT_EQ(gui_results[1][1], "CEO");
    EXPECT_EQ(gui_results[2][0], "Bob");   EXPECT_EQ(gui_results[2][1], "Alice");

    // Complex ON condition (Nested Loop path): u.id = o.user_id AND o.qty >= 2
    executeSQL(
        "SELECT u.name, o.id, o.qty "
        "FROM users u "
        "JOIN orders o ON u.id = o.user_id AND o.qty >= 2 "
        "ORDER BY o.id ASC;"
    );
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 2);
    EXPECT_EQ(gui_results[0][0], "Anna");   EXPECT_EQ(gui_results[0][1], "10");
    EXPECT_EQ(gui_results[1][0], "Bartek"); EXPECT_EQ(gui_results[1][1], "12");
}

TEST_F(JoinSqlTest, NullJoinKeysSoftDeletedRowsAndWildcard) {
    // NULL keys must NOT match NULL keys in ON
    executeSQL(
        "CREATE TABLE t1 (k INT, v STRING);"
        "CREATE TABLE t2 (k INT, w STRING);"
        "INSERT INTO t1 VALUES (1, 'a'), (NULL, 'b');"
        "INSERT INTO t2 VALUES (1, 'x'), (NULL, 'y');"
        "SELECT t1.v, t2.w FROM t1 JOIN t2 ON t1.k = t2.k;"
    );
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 1);
    EXPECT_EQ(gui_results[0][0], "a");
    EXPECT_EQ(gui_results[0][1], "x");

    // Soft-deleted row (DELETE without VACUUM) must be excluded from JOIN
    executeSQL("DELETE FROM orders WHERE id = 12;");
    executeSQL(
        "SELECT u.name, o.id FROM users u JOIN orders o ON u.id = o.user_id ORDER BY o.id ASC;"
    );
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_results.size(), 2);
    EXPECT_EQ(gui_results[0][0], "Anna");
    EXPECT_EQ(gui_results[1][0], "Anna");

    // Qualified wildcard u.*
    executeSQL("SELECT u.*, o.qty FROM users u JOIN orders o ON u.id = o.user_id ORDER BY o.id ASC;");
    ASSERT_TRUE(gui_error.empty());
    ASSERT_EQ(gui_headers.size(), 4);
    EXPECT_EQ(gui_headers[0], "u.id");
    EXPECT_EQ(gui_headers[1], "u.name");
    EXPECT_EQ(gui_headers[2], "u.city");
    EXPECT_EQ(gui_headers[3], "o.qty");
}

TEST_F(JoinSqlTest, AmbiguousColumnDuplicateAliasAndResultSetIntegration) {
    // Ambiguous bare 'id' across users and orders must produce an error
    executeSQL("SELECT id FROM users u JOIN orders o ON u.id = o.user_id;");
    EXPECT_FALSE(gui_error.empty());
    EXPECT_NE(gui_error.find("Ambiguous"), std::string::npos);

    // Duplicate table without alias must produce an error
    executeSQL("SELECT * FROM users JOIN users ON users.id = users.id;");
    EXPECT_FALSE(gui_error.empty());

    // Direct storage::ResultSet integration via executeToResultSet()
    auto sel = std::unique_ptr<SelectStmt>(SelectStmt::fromItems(
        "users",
        {
            {std::make_shared<ColumnExpr>("u.name"), "klient", false, ""},
            {std::make_shared<ColumnExpr>("o.qty"), "ilosc", false, ""}
        }
    ));
    sel->setTableAlias("u");
    sel->addJoin({
        SelectStmt::JoinType::INNER,
        "orders",
        "o",
        std::make_shared<ExprComparisonCondition>(
            std::make_shared<ColumnExpr>("u.id"),
            "=",
            std::make_shared<ColumnExpr>("o.user_id")
        )
    });
    sel->setOrder("o.id", true);

    ResultSet rs = sel->executeToResultSet();
    ASSERT_EQ(rs.getHeaders().size(), 2);
    EXPECT_EQ(rs.getHeaders()[0], "klient");
    EXPECT_EQ(rs.getHeaders()[1], "ilosc");
    ASSERT_EQ(rs.getRows().size(), 3);
    EXPECT_EQ(rs.getRows()[0][0].as<std::string>(), "Anna");
    EXPECT_EQ(rs.getRows()[2][0].as<std::string>(), "Bartek");
    EXPECT_EQ(rs.getRows()[2][1].as<int>(), 3);
}
