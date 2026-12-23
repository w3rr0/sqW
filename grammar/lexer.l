/**
 * @file lexer.l
 * @brief Lexical scanner definition (FLEX) for the SQL Interpreter.
 * The scanner identifies keywords, operators, data types, comments, and literals,
 * passing them to the BISON parser along with their values (yylval).
 */
%{
#include <iostream>
#include <string.h>

#include "ast/Statement.hpp"
#include "ast/Expr.hpp"
#include "ast/SelectStmt.hpp"
#include "ast/WhereClause.hpp"
#include "ast/ColumnDef.hpp"
#include "ast/UpdateStmt.hpp"

#include "parser.hpp"

/** @brief Function called by Bison to fetch the next token from input */
int yylex();
%}

/* Flex Options */
%option noyywrap
%option caseless
%option yylineno

/* Exclusive start condition for multi-line SQL block comments */
%x COMMENT

%% /* -=-=-=- TOKENS -=-=-=- */
    /* === COMMENTS === */
"--"[^\r\n]*            { /* ignore single-line SQL comment */ }
"/*"                    { BEGIN(COMMENT); }
<COMMENT>"*/"           { BEGIN(INITIAL); }
<COMMENT>\n             { /* yylineno is automatically updated by Flex */ }
<COMMENT>.              { /* ignore block comment contents */ }
<COMMENT><<EOF>>        { BEGIN(INITIAL); return 0; }

    /* === DQL (Data Query Language) KEYWORDS === */
"SELECT"    { return SELECT; }
"DISTINCT"  { return DISTINCT; }
"FROM"      { return FROM; }
"WHERE"     { return WHERE; }
"GROUP"     { return GROUP; }
"HAVING"    { return HAVING; }
"AS"        { return AS; }
"JOIN"      { return JOIN; }
"INNER"     { return INNER; }
"LEFT"      { return LEFT; }
"RIGHT"     { return RIGHT; }
"FULL"      { return FULL; }
"OUTER"     { return OUTER; }
"CROSS"     { return CROSS; }
"ON"        { return ON; }

    /* === DML / DDL KEYWORDS === */
"CREATE"    { return CREATE; }
"TABLE"     { return TABLE; }
"INSERT"    { return INSERT; }
"INTO"      { return INTO; }
"VALUES"    { return VALUES; }
"UPDATE"    { return UPDATE; }
"DELETE"    { return DELETE; }
"SET"       { return SET; }
"DROP"      { return DROP; }
"COLUMN"    { return COLUMN; }
"ALTER"     { return ALTER; }
"ADD"       { return ADD; }

    /* === LOGICAL OPERATORS & FILTERS === */
"IN"        { return IN; }
"LIKE"      { return LIKE; }
"BETWEEN"   { return BETWEEN; }
"IS"        { return IS; }
"NOT"       { return NOT; }

    /* === SORTING AND LIMITS === */
"ORDER"     { return ORDER; }
"BY"        { return BY; }
"ASC"       { return ASC; }
"DESC"      { return DESC; }
"LIMIT"     { return LIMIT; }
"OFFSET"    { return OFFSET; }

    /* === AGGREGATE FUNCTIONS === */
"COUNT"     { return COUNT; }
"SUM"       { return SUM; }
"AVG"       { return AVG; }
"MIN"       { return MIN; }
"MAX"       { return MAX; }

    /* === SCALAR FUNCTIONS === */
"UPPER"     { return UPPER; }
"LOWER"     { return LOWER; }
"LENGTH"    { return LENGTH; }
"ABS"       { return ABS; }
"ROUND"     { return ROUND; }

    /* === DATA TYPES === */
"INT"       { return TYPE_INT; }
"INTEGER"   { return TYPE_INT; }
"STRING"    { return TYPE_STRING; }
"TEXT"      { return TYPE_STRING; }
"VARCHAR"   { return TYPE_STRING; }
"BOOLEAN"   { return TYPE_BOOL; }
"BOOL"      { return TYPE_BOOL; }
"DOUBLE"    { return TYPE_DOUBLE; }
"FLOAT"     { return TYPE_FLOAT; }
"NULL"      { return TYPE_NULL; }
"NUMERIC"   { return TYPE_NUMERIC; }

    /* === MATHEMATICAL OPERATORS & COMPARISONS === */
"+"         { return PLUS; }
"-"         { return MINUS; }
"*"         { return STAR; }
"/"         { return SLASH; }
"="         { return EQ; }
">"         { return GT; }
">="        { return GE; }
"<="        { return LE; }
"<"         { return LT; }
"!="        { return NEQ; }
"<>"        { return NEQ; }
"AND"       { return AND; }
"OR"        { return OR; }

    /* === PUNCTUATION === */
"("         { return LPAREN; }
")"         { return RPAREN; }
","         { return COMMA; }
";"         { return SEMICOLON; }
"."         { return DOT; }

    /* === ADDITIONAL KEYWORDS === */
"SHOW"      { return SHOW; }
"TABLES"    { return TABLE; }

    /* === LITERALS & IDENTIFIERS === */
[0-9]+\.[0-9]+ {
    yylval.str = strdup(yytext);
    return FLOAT_NUM;
}

[0-9]+ {
    yylval.num = atoi(yytext);
    return NUMBER;
}

[a-zA-Z_][a-zA-Z0-9_]* {
    std::string s(yytext);
    for (auto& c : s) c = (unsigned char)std::tolower(c);
    yylval.str = strdup(s.c_str());
    return ID;
}

(\'[^\']*\'|\"[^\"]*\") {
    yylval.str = strdup(yytext);
    return STR;
}

    /* === ERROR HANDLING & WHITESPACE === */
[ \t\n\r]+  { /* ignore */ }
.           { std::cerr << "Unknown char " << yytext << std::endl; }
%%
