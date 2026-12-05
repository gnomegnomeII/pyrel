#include "format.h"

#include <string.h>

typedef struct {
  Str out;
  int indent;
} Printer;

static void newline(Printer *pr) {
  str_putc(&pr->out, '\n');
  for (int i = 0; i < pr->indent; i++) str_puts(&pr->out, "    ");
}

static int bin_prec(BinOp op) {
  switch (op) {
    case OP_OR: return 1;
    case OP_AND: return 2;
    case OP_EQ: case OP_NE: case OP_LT: case OP_LE:
    case OP_GT: case OP_GE: case OP_IN: return 3;
    case OP_ADD: case OP_SUB: return 8;
    case OP_MUL: case OP_DIV: case OP_MOD: case OP_FLOORDIV: return 9;
    case OP_POW: return 10;
    case OP_BITOR: return 4;
    case OP_BITXOR: return 5;
    case OP_BITAND: return 6;
    case OP_SHL: case OP_SHR: return 7;
  }
  return 0;
}

static const char *bin_text(BinOp op) {
  switch (op) {
    case OP_ADD: return "+";
    case OP_SUB: return "-";
    case OP_MUL: return "*";
    case OP_DIV: return "/";
    case OP_MOD: return "%";
    case OP_POW: return "**";
    case OP_FLOORDIV: return "//";
    case OP_EQ: return "==";
    case OP_NE: return "!=";
    case OP_LT: return "<";
    case OP_LE: return "<=";
    case OP_GT: return ">";
    case OP_GE: return ">=";
    case OP_AND: return "and";
    case OP_OR: return "or";
    case OP_IN: return "in";
    case OP_BITOR: return "|";
    case OP_BITXOR: return "^";
    case OP_BITAND: return "&";
    case OP_SHL: return "<<";
    case OP_SHR: return ">>";
  }
  return "?";
}

static void print_expr(Printer *pr, Expr *e, int min_prec);

static void print_atom(Printer *pr, Expr *e) {
  switch (e->kind) {
    case EX_INT: str_printf(&pr->out, "%lld", (long long)e->as.i); break;
    case EX_FLOAT: str_printf(&pr->out, "%.17g", e->as.f); break;
    case EX_STR: {
      str_putc(&pr->out, '"');
      for (char *p = e->as.s; *p; p++) {
        if (*p == '"') str_puts(&pr->out, "\\\"");
        else if (*p == '\n') str_puts(&pr->out, "\\n");
        else if (*p == '\t') str_puts(&pr->out, "\\t");
        else str_putc(&pr->out, *p);
      }
      str_putc(&pr->out, '"');
      break;
    }
    case EX_BOOL: str_puts(&pr->out, e->as.b ? "True" : "False"); break;
    case EX_NONE: str_puts(&pr->out, "None"); break;
    case EX_VAR: str_puts(&pr->out, e->as.s); break;
    case EX_BIN:
      print_expr(pr, e->as.bin.left, bin_prec(e->as.bin.op));
      str_printf(&pr->out, " %s ", bin_text(e->as.bin.op));
      print_expr(pr, e->as.bin.right, bin_prec(e->as.bin.op) + 1);
      break;
    case EX_UN:
      if (e->as.un.op == UN_NEG) str_puts(&pr->out, "-");
      else if (e->as.un.op == UN_BITNOT) str_puts(&pr->out, "~");
      else str_puts(&pr->out, "not ");
      print_expr(pr, e->as.un.value, 9);
      break;
    case EX_CALL:
      print_expr(pr, e->as.call.callee, 7);
      str_putc(&pr->out, '(');
      for (int i = 0; i < e->as.call.argc; i++) {
        if (i) str_puts(&pr->out, ", ");
        print_expr(pr, e->as.call.args[i], 0);
      }
      str_putc(&pr->out, ')');
      break;
    case EX_INDEX:
      print_expr(pr, e->as.index.base, 7);
      str_putc(&pr->out, '[');
      print_expr(pr, e->as.index.index, 0);
      str_putc(&pr->out, ']');
      break;
    case EX_SLICE:
      print_expr(pr, e->as.slice.base, 7);
      str_putc(&pr->out, '[');
      if (e->as.slice.start) print_expr(pr, e->as.slice.start, 0);
      str_putc(&pr->out, ':');
      if (e->as.slice.end) print_expr(pr, e->as.slice.end, 0);
      str_putc(&pr->out, ']');
      break;
    case EX_LIST:
      str_putc(&pr->out, '[');
      for (int i = 0; i < e->as.list.n; i++) {
        if (i) str_puts(&pr->out, ", ");
        print_expr(pr, e->as.list.items[i], 0);
      }
      str_putc(&pr->out, ']');
      break;
    case EX_DICT:
      str_putc(&pr->out, '{');
      for (int i = 0; i < e->as.dict.n; i++) {
        if (i) str_puts(&pr->out, ", ");
        print_expr(pr, e->as.dict.keys[i], 0);
        str_puts(&pr->out, ": ");
        print_expr(pr, e->as.dict.values[i], 0);
      }
      str_putc(&pr->out, '}');
      break;
    case EX_ATTR:
      print_expr(pr, e->as.attr.base, 7);
      str_printf(&pr->out, ".%s", e->as.attr.name);
      break;
    case EX_LAMBDA:
      str_puts(&pr->out, "lambda ");
      for (int i = 0; i < e->as.lambda.nparams; i++) {
        if (i) str_puts(&pr->out, ", ");
        str_puts(&pr->out, e->as.lambda.params[i]);
      }
      str_puts(&pr->out, ": ");
      print_expr(pr, e->as.lambda.body, 0);
      break;
  }
}

static void print_expr(Printer *pr, Expr *e, int min_prec) {
  int need_paren = 0;
  if (e->kind == EX_BIN && bin_prec(e->as.bin.op) < min_prec) need_paren = 1;
  if (min_prec >= 7 && (e->kind == EX_BIN || e->kind == EX_UN || e->kind == EX_LAMBDA)) {
    need_paren = 1;
  }
  if (need_paren) str_putc(&pr->out, '(');
  print_atom(pr, e);
  if (need_paren) str_putc(&pr->out, ')');
}

static void print_block(Printer *pr, Block *b);

static void print_stmt(Printer *pr, Stmt *s) {
  switch (s->kind) {
    case S_EXPR:
      print_expr(pr, s->as.expr, 0);
      break;
    case S_ASSIGN:
      str_printf(&pr->out, "%s = ", s->as.assign.name);
      print_expr(pr, s->as.assign.value, 0);
      break;
    case S_SETATTR:
      print_expr(pr, s->as.setattr.base, 0);
      str_printf(&pr->out, ".%s = ", s->as.setattr.name);
      print_expr(pr, s->as.setattr.value, 0);
      break;
    case S_SETITEM:
      print_expr(pr, s->as.setitem.base, 0);
      str_putc(&pr->out, '[');
      print_expr(pr, s->as.setitem.index, 0);
      str_puts(&pr->out, "] = ");
      print_expr(pr, s->as.setitem.value, 0);
      break;
    case S_IF:
      str_puts(&pr->out, "if ");
      print_expr(pr, s->as.cond.cond, 0);
      str_putc(&pr->out, ':');
      pr->indent++;
      print_block(pr, s->as.cond.body);
      pr->indent--;
      for (int i = 0; i < s->as.cond.nelifs; i++) {
        newline(pr);
        str_puts(&pr->out, "elif ");
        print_expr(pr, s->as.cond.elifs[i].cond, 0);
        str_putc(&pr->out, ':');
        pr->indent++;
        print_block(pr, s->as.cond.elifs[i].body);
        pr->indent--;
      }
      if (s->as.cond.otherwise) {
        newline(pr);
        str_puts(&pr->out, "else:");
        pr->indent++;
        print_block(pr, s->as.cond.otherwise);
        pr->indent--;
      }
      break;
    case S_WHILE:
      str_puts(&pr->out, "while ");
      print_expr(pr, s->as.loop.cond, 0);
      str_putc(&pr->out, ':');
      pr->indent++;
      print_block(pr, s->as.loop.body);
      pr->indent--;
      break;
    case S_FOR:
      str_printf(&pr->out, "for %s in ", s->as.forloop.var);
      print_expr(pr, s->as.forloop.iter, 0);
      str_putc(&pr->out, ':');
      pr->indent++;
      print_block(pr, s->as.forloop.body);
      pr->indent--;
      break;
    case S_DEF:
      str_printf(&pr->out, "def %s(", s->as.def.name);
      for (int i = 0; i < s->as.def.nparams; i++) {
        if (i) str_puts(&pr->out, ", ");
        str_puts(&pr->out, s->as.def.params[i]);
      }
      str_puts(&pr->out, "):");
      pr->indent++;
      print_block(pr, s->as.def.body);
      pr->indent--;
      break;
    case S_CLASS:
      str_printf(&pr->out, "class %s:", s->as.cls.name);
      pr->indent++;
      print_block(pr, s->as.cls.body);
      pr->indent--;
      break;
    case S_BLOCK:
      print_block(pr, s->as.block);
      break;
    case S_RETURN:
      str_puts(&pr->out, "return");
      if (s->as.expr) {
        str_putc(&pr->out, ' ');
        print_expr(pr, s->as.expr, 0);
      }
      break;
    case S_BREAK: str_puts(&pr->out, "break"); break;
    case S_CONTINUE: str_puts(&pr->out, "continue"); break;
    case S_PASS: str_puts(&pr->out, "pass"); break;
    case S_IMPORT:
      if (s->as.import.bind_module) {
        str_printf(&pr->out, "import %s", s->as.import.module);
        if (strcmp(s->as.import.aliases[0], s->as.import.module)) {
          str_printf(&pr->out, " as %s", s->as.import.aliases[0]);
        }
      } else {
        str_printf(&pr->out, "from %s import ", s->as.import.module);
        if (s->as.import.star) {
          str_putc(&pr->out, '*');
        } else {
          for (int i = 0; i < s->as.import.nnames; i++) {
            if (i) str_puts(&pr->out, ", ");
            str_puts(&pr->out, s->as.import.names[i]);
            if (strcmp(s->as.import.aliases[i], s->as.import.names[i])) {
              str_printf(&pr->out, " as %s", s->as.import.aliases[i]);
            }
          }
        }
      }
      break;
  }
}

static void print_block(Printer *pr, Block *b) {
  if (!b->n) {
    newline(pr);
    str_puts(&pr->out, "pass");
    return;
  }
  for (int i = 0; i < b->n; i++) {
    newline(pr);
    print_stmt(pr, b->items[i]);
  }
}

char *fmt_program(Program *p) {
  Printer pr;
  memset(&pr, 0, sizeof(pr));
  str_init(&pr.out);
  print_block(&pr, p->body);
  str_putc(&pr.out, '\n');
  return str_take(&pr.out);
}
