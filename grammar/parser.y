/**
 * @file parser.y
 * @brief Syntax grammar definition (BISON) for the SQL Interpreter.
 * Constructs AST nodes (SelectStmt, Expr, WhereClause, UpdateStmt, CreateStmt, etc.)
 * including GROUP BY, HAVING, AS aliases, arithmetic/scalar expressions, CTAS, and subqueries.
 */
%code requires {
    #include <string>
    #include <vector>
    #include <map>
    #include <memory>

    #include "ast/Statement.hpp"
    #include "ast/Expr.hpp"
    #include "ast/WhereClause.hpp"
    #include "ast/ColumnDef.hpp"
    #include "ast/SelectStmt.hpp"
    #include "ast/InsertStmt.hpp"
    #include "ast/CreateStmt.hpp"
    #include "ast/DeleteStmt.hpp"
    #include "ast/UpdateStmt.hpp"
    #include "ast/DropTableStmt.hpp"
    #include "ast/AlterTableStmt.hpp"
}

%{
#include <iostream>
#include <cstdio>
#include <vector>
#include <string>

#include "ast/Statement.hpp"

int yylex();
void yyerror(const char *s);

static std::string stripQuotesParser(const char* raw) {
    std::string s(raw ? raw : "");
    if (s.size() >= 2 && ((s.front() == '\'' && s.back() == '\'') ||
                          (s.front() == '\"' && s.back() == '\"'))) {
        return s.substr(1, s.size() - 2);
    }
    return s;
}

/** @brief Parsed AST statements for the current input buffer */
std::vector<Statement*> root_statements;

extern std::vector<std::string> gui_log;
extern std::string gui_error;
extern char* yytext;
extern int yylineno;
%}

%union {
    int num;
    char* str;
    bool boolean;
    Statement* stmt;
    SelectStmt* select_stmt;
    Expr* expr;
    WhereClause* where;
    ColumnDef* col_def;
    std::vector<ColumnDef>* col_defs;
    std::vector<std::string>* strings;
    std::vector<std::vector<std::string>>* multi_strings;
    std::vector<std::shared_ptr<Expr>>* expr_list;
    SelectStmt::SelectItem* select_item;
    std::vector<SelectStmt::SelectItem>* select_list;
    SelectStmt::OrderByItem* order_item;
    std::vector<SelectStmt::OrderByItem>* order_list;
    std::vector<UpdateStmt::ExprAssignment>* expr_assign_list;
    SelectStmt::TableRef* table_ref;
    SelectStmt::JoinClause* join_clause;
    std::vector<SelectStmt::JoinClause>* join_list;
}

/* Keywords & operators */
%token SELECT FROM WHERE GROUP HAVING AS JOIN INNER LEFT RIGHT FULL OUTER CROSS ON CREATE TABLE INSERT INTO VALUES UPDATE DELETE SET DROP COLUMN ALTER ADD SHOW TABLES
%token TYPE_INT TYPE_STRING TYPE_BOOL TYPE_DOUBLE TYPE_FLOAT TYPE_NULL TYPE_NUMERIC
%token IN LIKE BETWEEN AND OR IS NOT
%token DISTINCT COUNT SUM AVG MIN MAX
%token UPPER LOWER LENGTH ABS ROUND
%token ORDER BY ASC DESC LIMIT OFFSET
%token LPAREN RPAREN COMMA SEMICOLON DOT
%token PLUS MINUS STAR SLASH EQ GT GE LE LT NEQ

/* Tokens with values */
%token <num> NUMBER
%token <str> ID STR FLOAT_NUM

/* Nonterminal types */
%type <stmt> instruction create_stmt insert_stmt update_stmt delete_stmt drop_table_stmt alter_table_stmt
%type <select_stmt> select_stmt
%type <where> where_clause opt_having condition
%type <expr> expr aggregate_expr scalar_func_expr
%type <expr_list> expr_list
%type <select_item> select_item
%type <select_list> select_list
%type <strings> id_list col_ref_list value_list opt_group_by
%type <col_defs> column_defs
%type <col_def> column_def
%type <str> data_type value opt_alias opt_column col_ref
%type <order_item> order_by_item
%type <order_list> order_by_list opt_order_by
%type <boolean> opt_distinct opt_asc_desc
%type <multi_strings> values_lists
%type <num> optional_limit optional_offset
%type <expr_assign_list> assignment_list
%type <table_ref> table_ref
%type <join_clause> join_clause
%type <join_list> opt_joins join_list

/* Operator precedence (lowest to highest) */
%left OR
%left AND
%right NOT
%left PLUS MINUS
%left STAR SLASH
%right UMINUS

%%  /* -=-=-=- GRAMMAR RULES -=-=-=- */

program:
    /* empty */
    | program instruction SEMICOLON {
        if ($2) {
            root_statements.push_back($2);
        }
    }
    ;

instruction:
    select_stmt         { $$ = $1; }
    | create_stmt       { $$ = $1; }
    | insert_stmt       { $$ = $1; }
    | update_stmt       { $$ = $1; }
    | delete_stmt       { $$ = $1; }
    | drop_table_stmt   { $$ = $1; }
    | alter_table_stmt  { $$ = $1; }
    | SHOW TABLES       { $$ = nullptr; }
    ;

/** @brief SELECT statement supporting JOINs, aliases, expressions, GROUP BY, HAVING, ORDER BY, LIMIT, OFFSET */
select_stmt:
    SELECT opt_distinct select_list FROM table_ref opt_joins where_clause opt_group_by opt_having opt_order_by optional_limit optional_offset {
        auto* sel = SelectStmt::fromItems($5->name, *$3, $2);
        if (!$5->alias.empty()) {
            sel->setTableAlias($5->alias);
        }
        if ($6) {
            sel->setJoins(std::move(*$6));
            delete $6;
        }
        if ($7) sel->setWhere(std::unique_ptr<WhereClause>($7));
        if ($8) {
            sel->setGroupBy(*$8);
            delete $8;
        }
        if ($9) sel->setHaving(std::unique_ptr<WhereClause>($9));
        if ($10) {
            sel->setOrderList(*$10);
            delete $10;
        }
        sel->limit = $11;
        sel->offset = $12;

        $$ = sel;
        delete $5;
        delete $3;
    }
    ;

table_ref:
    ID {
        $$ = new SelectStmt::TableRef{$1, ""};
        free($1);
    }
    | ID ID {
        $$ = new SelectStmt::TableRef{$1, $2};
        free($1); free($2);
    }
    | ID AS ID {
        $$ = new SelectStmt::TableRef{$1, $3};
        free($1); free($3);
    }
    ;

opt_joins:
    /* empty */ { $$ = nullptr; }
    | join_list { $$ = $1; }
    ;

join_list:
    join_clause {
        $$ = new std::vector<SelectStmt::JoinClause>();
        $$->push_back(std::move(*$1));
        delete $1;
    }
    | join_list join_clause {
        $1->push_back(std::move(*$2));
        delete $2;
        $$ = $1;
    }
    ;

opt_outer:
    /* empty */
    | OUTER
    ;

join_clause:
    JOIN table_ref ON condition {
        $$ = new SelectStmt::JoinClause{SelectStmt::JoinType::INNER, $2->name, $2->alias, std::shared_ptr<WhereClause>($4)};
        delete $2;
    }
    | INNER JOIN table_ref ON condition {
        $$ = new SelectStmt::JoinClause{SelectStmt::JoinType::INNER, $3->name, $3->alias, std::shared_ptr<WhereClause>($5)};
        delete $3;
    }
    | LEFT opt_outer JOIN table_ref ON condition {
        $$ = new SelectStmt::JoinClause{SelectStmt::JoinType::LEFT, $4->name, $4->alias, std::shared_ptr<WhereClause>($6)};
        delete $4;
    }
    | RIGHT opt_outer JOIN table_ref ON condition {
        $$ = new SelectStmt::JoinClause{SelectStmt::JoinType::RIGHT, $4->name, $4->alias, std::shared_ptr<WhereClause>($6)};
        delete $4;
    }
    | FULL opt_outer JOIN table_ref ON condition {
        $$ = new SelectStmt::JoinClause{SelectStmt::JoinType::FULL, $4->name, $4->alias, std::shared_ptr<WhereClause>($6)};
        delete $4;
    }
    | CROSS JOIN table_ref {
        $$ = new SelectStmt::JoinClause{SelectStmt::JoinType::CROSS, $3->name, $3->alias, nullptr};
        delete $3;
    }
    ;

select_list:
    select_item {
        $$ = new std::vector<SelectStmt::SelectItem>();
        $$->push_back(std::move(*$1));
        delete $1;
    }
    | select_list COMMA select_item {
        $1->push_back(std::move(*$3));
        delete $3;
        $$ = $1;
    }
    ;

select_item:
    STAR {
        $$ = new SelectStmt::SelectItem{nullptr, "", true, ""};
    }
    | ID DOT STAR {
        $$ = new SelectStmt::SelectItem{nullptr, "", true, $1};
        free($1);
    }
    | expr opt_alias {
        std::string aliasStr = $2 ? std::string($2) : "";
        if ($2) free($2);
        $$ = new SelectStmt::SelectItem{std::shared_ptr<Expr>($1), std::move(aliasStr), false, ""};
    }
    ;

opt_alias:
    /* empty */ { $$ = nullptr; }
    | AS ID     { $$ = $2; }
    ;

opt_distinct:
    /* blank */ { $$ = false; }
    | DISTINCT  { $$ = true; }
    ;

where_clause:
    /* blank */       { $$ = nullptr; }
    | WHERE condition { $$ = $2; }
    ;

opt_group_by:
    /* blank */             { $$ = nullptr; }
    | GROUP BY col_ref_list { $$ = $3; }
    ;

col_ref:
    ID { $$ = $1; }
    | ID DOT ID {
        std::string qualified = std::string($1) + "." + std::string($3);
        free($1); free($3);
        $$ = strdup(qualified.c_str());
    }
    ;

col_ref_list:
    col_ref { $$ = new std::vector<std::string>(); $$->push_back($1); free($1); }
    | col_ref_list COMMA col_ref { $1->push_back($3); $$ = $1; free($3); }
    ;

opt_having:
    /* blank */        { $$ = nullptr; }
    | HAVING condition { $$ = $2; }
    ;

/** @brief Expression AST (arithmetic, scalar functions, aggregates, scalar subqueries) */
expr:
    NUMBER {
        $$ = new LiteralExpr(Cell($1), std::to_string($1));
    }
    | FLOAT_NUM {
        $$ = new LiteralExpr(Cell(std::stod($1)), $1);
        free($1);
    }
    | STR {
        std::string unquoted = stripQuotesParser($1);
        $$ = new LiteralExpr(Cell(unquoted), $1);
        free($1);
    }
    | TYPE_NULL {
        $$ = new LiteralExpr(Cell(), "NULL");
    }
    | col_ref {
        $$ = new ColumnExpr($1);
        free($1);
    }
    | aggregate_expr {
        $$ = $1;
    }
    | scalar_func_expr {
        $$ = $1;
    }
    | LPAREN select_stmt RPAREN {
        $$ = new SubqueryExpr(std::shared_ptr<SelectStmt>($2));
    }
    | LPAREN expr RPAREN {
        $$ = $2;
    }
    | MINUS expr %prec UMINUS {
        $$ = new UnaryExpr('-', std::shared_ptr<Expr>($2));
    }
    | PLUS expr %prec UMINUS {
        $$ = new UnaryExpr('+', std::shared_ptr<Expr>($2));
    }
    | expr PLUS expr {
        $$ = new BinaryExpr('+', std::shared_ptr<Expr>($1), std::shared_ptr<Expr>($3));
    }
    | expr MINUS expr {
        $$ = new BinaryExpr('-', std::shared_ptr<Expr>($1), std::shared_ptr<Expr>($3));
    }
    | expr STAR expr {
        $$ = new BinaryExpr('*', std::shared_ptr<Expr>($1), std::shared_ptr<Expr>($3));
    }
    | expr SLASH expr {
        $$ = new BinaryExpr('/', std::shared_ptr<Expr>($1), std::shared_ptr<Expr>($3));
    }
    ;

expr_list:
    expr {
        $$ = new std::vector<std::shared_ptr<Expr>>();
        $$->push_back(std::shared_ptr<Expr>($1));
    }
    | expr_list COMMA expr {
        $1->push_back(std::shared_ptr<Expr>($3));
        $$ = $1;
    }
    ;

aggregate_expr:
    COUNT LPAREN STAR RPAREN   { $$ = new AggregateExpr(AggregateExpr::AggType::COUNT, nullptr, true); }
    | COUNT LPAREN expr RPAREN { $$ = new AggregateExpr(AggregateExpr::AggType::COUNT, std::shared_ptr<Expr>($3), false); }
    | SUM LPAREN expr RPAREN   { $$ = new AggregateExpr(AggregateExpr::AggType::SUM,   std::shared_ptr<Expr>($3), false); }
    | AVG LPAREN expr RPAREN   { $$ = new AggregateExpr(AggregateExpr::AggType::AVG,   std::shared_ptr<Expr>($3), false); }
    | MIN LPAREN expr RPAREN   { $$ = new AggregateExpr(AggregateExpr::AggType::MIN,   std::shared_ptr<Expr>($3), false); }
    | MAX LPAREN expr RPAREN   { $$ = new AggregateExpr(AggregateExpr::AggType::MAX,   std::shared_ptr<Expr>($3), false); }
    ;

scalar_func_expr:
    UPPER LPAREN expr RPAREN {
        $$ = new ScalarFuncExpr(ScalarFuncExpr::FuncType::UPPER, {std::shared_ptr<Expr>($3)});
    }
    | LOWER LPAREN expr RPAREN {
        $$ = new ScalarFuncExpr(ScalarFuncExpr::FuncType::LOWER, {std::shared_ptr<Expr>($3)});
    }
    | LENGTH LPAREN expr RPAREN {
        $$ = new ScalarFuncExpr(ScalarFuncExpr::FuncType::LENGTH, {std::shared_ptr<Expr>($3)});
    }
    | ABS LPAREN expr RPAREN {
        $$ = new ScalarFuncExpr(ScalarFuncExpr::FuncType::ABS, {std::shared_ptr<Expr>($3)});
    }
    | ROUND LPAREN expr RPAREN {
        $$ = new ScalarFuncExpr(ScalarFuncExpr::FuncType::ROUND, {std::shared_ptr<Expr>($3)});
    }
    | ROUND LPAREN expr COMMA expr RPAREN {
        $$ = new ScalarFuncExpr(ScalarFuncExpr::FuncType::ROUND, {std::shared_ptr<Expr>($3), std::shared_ptr<Expr>($5)});
    }
    ;

/** @brief Boolean conditions for WHERE and HAVING */
condition:
    expr EQ expr {
        $$ = new ExprComparisonCondition(std::shared_ptr<Expr>($1), "=", std::shared_ptr<Expr>($3));
    }
    | expr NEQ expr {
        $$ = new ExprComparisonCondition(std::shared_ptr<Expr>($1), "!=", std::shared_ptr<Expr>($3));
    }
    | expr GT expr {
        $$ = new ExprComparisonCondition(std::shared_ptr<Expr>($1), ">", std::shared_ptr<Expr>($3));
    }
    | expr LT expr {
        $$ = new ExprComparisonCondition(std::shared_ptr<Expr>($1), "<", std::shared_ptr<Expr>($3));
    }
    | expr GE expr {
        $$ = new ExprComparisonCondition(std::shared_ptr<Expr>($1), ">=", std::shared_ptr<Expr>($3));
    }
    | expr LE expr {
        $$ = new ExprComparisonCondition(std::shared_ptr<Expr>($1), "<=", std::shared_ptr<Expr>($3));
    }
    | expr IS TYPE_NULL {
        $$ = new ExprComparisonCondition(std::shared_ptr<Expr>($1), "IS", nullptr);
    }
    | expr IS NOT TYPE_NULL {
        $$ = new ExprComparisonCondition(std::shared_ptr<Expr>($1), "IS NOT", nullptr);
    }
    | expr LIKE STR {
        auto pat = std::make_shared<LiteralExpr>(Cell(stripQuotesParser($3)), $3);
        free($3);
        $$ = new ExprComparisonCondition(std::shared_ptr<Expr>($1), "LIKE", std::move(pat));
    }
    | expr NOT LIKE STR {
        auto pat = std::make_shared<LiteralExpr>(Cell(stripQuotesParser($4)), $4);
        free($4);
        $$ = new ExprComparisonCondition(std::shared_ptr<Expr>($1), "NOT LIKE", std::move(pat));
    }
    | expr IN LPAREN expr_list RPAREN {
        $$ = new ExprInCondition(std::shared_ptr<Expr>($1), *$4, false);
        delete $4;
    }
    | expr NOT IN LPAREN expr_list RPAREN {
        $$ = new ExprInCondition(std::shared_ptr<Expr>($1), *$5, true);
        delete $5;
    }
    | expr IN LPAREN select_stmt RPAREN {
        $$ = new SubqueryInCondition(std::shared_ptr<Expr>($1), std::shared_ptr<SelectStmt>($4), false);
    }
    | expr NOT IN LPAREN select_stmt RPAREN {
        $$ = new SubqueryInCondition(std::shared_ptr<Expr>($1), std::shared_ptr<SelectStmt>($5), true);
    }
    | expr BETWEEN expr AND expr {
        $$ = new ExprBetweenCondition(std::shared_ptr<Expr>($1), std::shared_ptr<Expr>($3), std::shared_ptr<Expr>($5), false);
    }
    | expr NOT BETWEEN expr AND expr {
        $$ = new ExprBetweenCondition(std::shared_ptr<Expr>($1), std::shared_ptr<Expr>($4), std::shared_ptr<Expr>($6), true);
    }
    | NOT condition {
        $$ = new NotCondition(std::unique_ptr<WhereClause>($2));
    }
    | condition AND condition {
        $$ = new LogicalCondition(std::unique_ptr<WhereClause>($1), "AND", std::unique_ptr<WhereClause>($3));
    }
    | condition OR condition {
        $$ = new LogicalCondition(std::unique_ptr<WhereClause>($1), "OR", std::unique_ptr<WhereClause>($3));
    }
    | LPAREN condition RPAREN {
        $$ = $2;
    }
    ;

id_list:
    ID { $$ = new std::vector<std::string>(); $$->push_back($1); free($1); }
    | id_list COMMA ID { $1->push_back($3); $$ = $1; free($3); }
    ;

/** @brief Schema definition (CREATE TABLE) and CTAS (CREATE TABLE ... AS SELECT ...) */
create_stmt:
    CREATE TABLE ID LPAREN column_defs RPAREN {
        $$ = new CreateStmt($3, *$5);
        free($3); delete $5;
    }
    | CREATE TABLE ID AS select_stmt {
        $$ = new CreateStmt($3, std::unique_ptr<SelectStmt>($5));
        free($3);
    }
    ;

column_defs:
    column_def { $$ = new std::vector<ColumnDef>(); $$->push_back(*$1); delete $1; }
    | column_defs COMMA column_def { $1->push_back(*$3); $$ = $1; delete $3; }
    ;

column_def:
    ID data_type { $$ = new ColumnDef{$1, $2}; free($1); free($2); }
    ;

opt_column:
    /* blank */ { $$ = nullptr; }
    | COLUMN    { $$ = nullptr; }
    ;

data_type:
    TYPE_INT       { $$ = strdup("INT"); }
    | TYPE_STRING  { $$ = strdup("STRING"); }
    | TYPE_BOOL    { $$ = strdup("BOOL"); }
    | TYPE_DOUBLE  { $$ = strdup("DOUBLE"); }
    | TYPE_FLOAT   { $$ = strdup("FLOAT"); }
    | TYPE_NUMERIC { $$ = strdup("NUMERIC"); }
    ;

/** @brief Data insertion (INSERT INTO) */
insert_stmt:
    INSERT INTO ID VALUES values_lists {
        $$ = new InsertStmt($3, *$5);
        delete $5;
        free($3);
    }
    | INSERT INTO ID LPAREN id_list RPAREN VALUES values_lists {
        $$ = new InsertStmt($3, *$5, *$8);
        delete $5;
        delete $8;
        free($3);
    }
    ;

values_lists:
    values_lists COMMA LPAREN value_list RPAREN {
        $1->push_back(*$4);
        delete $4;
        $$ = $1;
    }
    | LPAREN value_list RPAREN {
        $$ = new std::vector<std::vector<std::string>>();
        $$->push_back(*$2);
        delete $2;
    }
    ;

value_list:
    value_list COMMA value {
        $1->push_back($3);
        free($3);
        $$ = $1;
    }
    | value {
        $$ = new std::vector<std::string>();
        $$->push_back($1);
        free($1);
    }
    ;

delete_stmt:
    DELETE FROM ID where_clause {
        auto* del = new DeleteStmt($3);
        if ($4) del->setWhere(std::unique_ptr<WhereClause>($4));
        $$ = del;
        free($3);
    }
    ;

/** @brief Data update (UPDATE) supporting multi-column expressions */
update_stmt:
    UPDATE ID SET assignment_list where_clause {
        auto* upd = new UpdateStmt($2, *$4);
        if ($5) {
            upd->setWhere(std::unique_ptr<WhereClause>($5));
        }
        $$ = upd;
        free($2);
        delete $4;
    }
    ;

assignment_list:
    ID EQ expr {
        $$ = new std::vector<UpdateStmt::ExprAssignment>();
        $$->push_back({$1, std::shared_ptr<Expr>($3)});
        free($1);
    }
    | assignment_list COMMA ID EQ expr {
        $1->push_back({$3, std::shared_ptr<Expr>($5)});
        $$ = $1;
        free($3);
    }
    ;

drop_table_stmt:
    DROP TABLE ID { $$ = new DropTableStmt($3); free($3); }
    ;

alter_table_stmt:
    ALTER TABLE ID DROP COLUMN ID {
        $$ = new AlterTableStmt($3, $6, AlterTableStmt::DROP);
        free($3); free($6);
    }
    | ALTER TABLE ID ADD opt_column ID data_type {
        Cell::Type t = Cell::TEXT;
        std::string st($7);
        if (st == "INT") t = Cell::INT;
        else if (st == "DOUBLE" || st == "FLOAT" || st == "NUMERIC") t = Cell::DOUBLE;
        else if (st == "BOOL") t = Cell::BOOL;

        $$ = new AlterTableStmt($3, $6, t, AlterTableStmt::ADD);

        free($3); free($6); free($7);
    }
    ;

order_by_item:
    expr opt_asc_desc {
        if (auto* colExpr = dynamic_cast<ColumnExpr*>($1)) {
            std::string colName = colExpr->getColumnName();
            delete $1;
            $$ = new SelectStmt::OrderByItem{std::move(colName), $2, nullptr};
        } else {
            $$ = new SelectStmt::OrderByItem{"", $2, std::shared_ptr<Expr>($1)};
        }
    }
    ;

order_by_list:
    order_by_item {
        $$ = new std::vector<SelectStmt::OrderByItem>();
        $$->push_back(std::move(*$1));
        delete $1;
    }
    | order_by_list COMMA order_by_item {
        $1->push_back(std::move(*$3));
        $$ = $1;
        delete $3;
    }
    ;

opt_order_by:
    /* blank */            { $$ = nullptr; }
    | ORDER BY order_by_list { $$ = $3; }
    ;

opt_asc_desc:
    /* blank */ { $$ = true; }
    | ASC       { $$ = true; }
    | DESC      { $$ = false; }
    ;

optional_limit:
    LIMIT NUMBER  { $$ = $2; }
    | /* empty */ { $$ = -1; }
    ;

optional_offset:
    OFFSET NUMBER { $$ = $2; }
    | /* empty */ { $$ = 0; }
    ;

value:
    NUMBER { $$ = strdup(std::to_string($1).c_str()); }
    | MINUS NUMBER { $$ = strdup(std::to_string(-$2).c_str()); }
    | FLOAT_NUM { $$ = $1; }
    | MINUS FLOAT_NUM {
        std::string neg = std::string("-") + $2;
        free($2);
        $$ = strdup(neg.c_str());
    }
    | STR { $$ = $1; }
    | ID { $$ = $1; }
    | TYPE_NULL { $$ = strdup("NULL"); }
    ;

%%

void yyerror(const char *s) {
    std::string token;
    if (yytext) {
        token = yytext;
    } else {
        token = "EOF";
    }

    std::string errMsg = "Syntax Error at line " + std::to_string(yylineno) +
                         " near token '" + token + "'";

    gui_error = errMsg;
    gui_log.push_back("Error: " + errMsg);
}
