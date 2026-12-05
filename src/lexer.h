#ifndef PYREL_LEXER_H
#define PYREL_LEXER_H

#include <stdint.h>
#include <stddef.h>

typedef enum {
  TK_EOF,
  TK_NEWLINE,
  TK_INDENT,
  TK_DEDENT,
  TK_IDENT,
  TK_NUMBER,
  TK_FLOAT,
  TK_STRING,
  TK_PLUS,
  TK_MINUS,
  TK_STAR,
  TK_SLASH,
  TK_PERCENT,
  TK_ASSIGN,
  TK_EQEQ,
  TK_NE,
  TK_LT,
  TK_LE,
  TK_GT,
  TK_GE,
  TK_LPAREN,
  TK_RPAREN,
  TK_LBRACK,
  TK_RBRACK,
  TK_LBRACE,
  TK_RBRACE,
  TK_COMMA,
  TK_COLON,
  TK_SEMICOLON,
  TK_PLUSPLUS,
  TK_MINUSMINUS,
  TK_ARROW,
  TK_FLOOREQ,
  TK_MODEQ,
  TK_POWEREQ,
  TK_UNLESS,
  TK_UNTIL,
  TK_REQUIRE,
  TK_END,
  TK_DOTDOT,
  TK_DOTDOTDOT,
  TK_ORASSIGN,
  TK_DOT,
  TK_DEF,
  TK_CLASS,
  TK_IF,
  TK_ELIF,
  TK_ELSE,
  TK_WHILE,
  TK_FOR,
  TK_IN,
  TK_RETURN,
  TK_BREAK,
  TK_CONTINUE,
  TK_AND,
  TK_OR,
  TK_NOT,
  TK_TRUE,
  TK_FALSE,
  TK_NONE,
  TK_IMPORT,
  TK_FROM,
  TK_AS,
  TK_LAMBDA,
  TK_PASS,
  TK_STRUCT,
  TK_ENUM,
  TK_NEW,
  TK_PUBLIC,
  TK_PRIVATE,
  TK_FINAL,
  TK_STATIC,
  TK_PLUSEQ,
  TK_MINUSEQ,
  TK_STAREQ,
  TK_SLASHEQ,
  TK_POWER,
  TK_FLOORDIV,
  TK_AMP,
  TK_PIPE,
  TK_CARET,
  TK_TILDE,
  TK_SHL,
  TK_SHR
} TokenKind;

typedef struct {
  TokenKind kind;
  char *text;
  int64_t ival;
  double fval;
  int line;
  int col;
} Token;

typedef struct {
  Token *items;
  size_t len;
  size_t cap;
  int *indents;
  int nindents;
  int capindents;
  const char *src;
  size_t pos;
  size_t srclen;
  int line;
  int col;
  int at_line_start;
  int paren;
  char *error;
  int error_line;
  int error_col;
} Lexer;

int lex(Lexer *lx, const char *src);
const char *token_name(TokenKind kind);

#endif
