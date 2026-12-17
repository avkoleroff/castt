#include "parser/parser.hpp"
#include "parser/semancer/semancer.hpp"
#include <iostream>
#include <fstream>
#include <iterator>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

using namespace std;

void printConsoleLine(string message, bool error = false) {
#ifdef _WIN32
    HANDLE console = GetStdHandle(error ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    DWORD mode;
    if (GetConsoleMode(console, &mode)) {
        int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, message.c_str(), -1, nullptr, 0);
        if (size > 0) {
            wstring text(size, L'\0');
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, message.c_str(), -1, text.data(), size);
            text.pop_back();
            text += L"\r\n";
            DWORD written;
            if (WriteConsoleW(console, text.data(), static_cast<DWORD>(text.size()), &written, nullptr)) {
                return;
            }
        }
    }
#endif
    (error ? cerr : cout) << message << endl;
}

enum class Result { Ok, Error, Skipped };

const char* resultText(Result result) {
    if (result == Result::Ok) return "OK";
    if (result == Result::Error) return "NO";
    return "NO (skipped)";
}

void printResults(Result parser, Result semancer) {
    printConsoleLine(string("Parser: ") + resultText(parser));
    printConsoleLine(string("Semancer: ") + resultText(semancer));
}

void printIndent(ostream& out, int depth) {
    for (int i = 0; i < depth; ++i) out << "  ";
}

void printType(ostream& out, TypeNode& t) {
    if (t.kind == TypeNode::ARRAY) {
        out << "array[" << t.size << "] of ";
        if (t.element) printType(out, *t.element);
        else out << "unknown";
    }
    else {
        out << (t.name.empty() ? "unknown" : t.name);
    }
}

void printExpr(std::ostream& out, const ExprNode& e, int depth = 0) {
    printIndent(out, depth);
    switch (e.kind) {
        case ExprNode::INT:    out << "int: "    << e.value << "\n"; break;
        case ExprNode::DOUBLE: out << "double: " << e.value << "\n"; break;
        case ExprNode::CHAR:   out << "char: "   << e.value << "\n"; break;
        case ExprNode::STRING: out << "string: " << e.value << "\n"; break;
        case ExprNode::BOOL:   out << "bool: "   << e.value << "\n"; break;
        case ExprNode::NAME:   out << "name: "   << e.value << "\n"; break;

        case ExprNode::BINARY:
            out << "binary: " << e.value << "\n";
            if (e.left)  printExpr(out, *e.left,  depth + 1);
            if (e.right) printExpr(out, *e.right, depth + 1);
            break;

        case ExprNode::UNARY:
            out << "unary: " << e.value << "\n";
            if (e.right)     printExpr(out, *e.right, depth + 1);
            else if (e.left) printExpr(out, *e.left,  depth + 1);
            break;

        case ExprNode::INDEX:
            out << "index\n";
            if (e.left)  printExpr(out, *e.left,  depth + 1);
            if (e.index) printExpr(out, *e.index, depth + 1);
            break;

        case ExprNode::FIELD:
            out << "field: " << e.field << "\n";
            if (e.left) printExpr(out, *e.left, depth + 1);
            break;

        case ExprNode::ARRAY:
            out << "array[" << e.elems.size() << "]\n";
            for (const auto& el : e.elems)
                if (el) printExpr(out, *el, depth + 1);
            break;

        case ExprNode::STRUCT_CREATE:
            out << "struct_create: " << e.value << "\n";
            for (const auto& a : e.elems)
                if (a) printExpr(out, *a, depth + 1);
            break;

        case ExprNode::CALL:
            out << "call: " << e.value << "\n";
            for (const auto& a : e.elems)
                if (a) printExpr(out, *a, depth + 1);
            break;

        case ExprNode::CAST:   
            out << "cast -> " << (e.typeName.empty() ? "?" : e.typeName) << "\n";
            if (e.castExpr) printExpr(out, *e.castExpr, depth + 1);
            break;

        default:
            out << "expr: <kind=" << static_cast<int>(e.kind) << "> " << e.value << "\n";
    }
}

void printStmt(ostream& out, StmtNode& s, int depth = 0) {
    printIndent(out, depth);
    switch (s.kind) {
    case StmtNode::VAR_DECL:
        out << "var_decl: ";
        if (s.varDecl && s.varDecl->type) printType(out, *s.varDecl->type);
        out << " " << (s.varDecl ? s.varDecl->name : "") << "\n";
        break;
    case StmtNode::IF:
        out << "if\n";
        if (s.cond) printExpr(out, *s.cond, depth + 1);
        for (auto st : s.thenBlock) if (st) printStmt(out, *st, depth + 1);
        for (auto st : s.elseBlock) if (st) printStmt(out, *st, depth + 1);
        break;
    case StmtNode::WHILE:
        out << "while\n";
        if (s.cond) printExpr(out, *s.cond, depth + 1);
        for (auto st : s.thenBlock) if (st) printStmt(out, *st, depth + 1);
        break;
    case StmtNode::FOR:
        out << "for\n";
        printIndent(out, depth + 1); out << "var: " << s.loopVar << "\n";
        printIndent(out, depth + 1); out << "from:\n";
        if (s.from) printExpr(out, *s.from, depth + 2);
        printIndent(out, depth + 1); out << "to:\n";
        if (s.to) printExpr(out, *s.to, depth + 2);
        printIndent(out, depth + 1); out << "step:\n";
        if (s.step) printExpr(out, *s.step, depth + 2);
        for (auto st : s.thenBlock) if (st) printStmt(out, *st, depth + 1);
        break;
    case StmtNode::ASSIGN:
        out << "assign\n";
        if (s.assign) {
            printIndent(out, depth + 1); out << "name: " << s.assign->name << "\n";
            for (auto t : s.assign->targets) {
                printIndent(out, depth + 1);
                if (t->kind == ExprNode::INDEX) out << "index\n";
                else if (t->kind == ExprNode::FIELD) out << "field: " << t->field << "\n";
            }
            if (s.assign->value) printExpr(out, *s.assign->value, depth + 1);
        }
        break;
    case StmtNode::INPUT:
        out << "input\n";
        for (auto t : s.targets) {
            printIndent(out, depth + 1); out << "target: " << t->name << "\n";
        }
        break;
    case StmtNode::OUTPUT:
        out << "output\n";
        for (auto a : s.args) {
            if (a) printExpr(out, *a, depth + 1);
        }
        break;
    case StmtNode::CALL_STMT:
        out << "call_stmt: " << s.callName << "\n";
        for (auto a : s.args) {
            if (a) printExpr(out, *a, depth + 1);
        }
        break;
    case StmtNode::RETURN:
        out << "return\n";
        if (s.retValue) printExpr(out, *s.retValue, depth + 1);
        break;
    case StmtNode::RETURN_VOID:
        out << "return_void\n";
        break;
    case StmtNode::EMPTY:
        out << "empty\n";
        break;
    default:
        out << "stmt: kind=" << s.kind << "\n";
    }
}

void printProgram(ostream& out, ProgramNode& p) {
    out << "АСТ\n";
    out << "Структуры:\n";
    for (auto s : p.structs) {
        out << "  Структура: " << s->name << "\n";
        for (auto f : s->fields) {
            out << "    Field [";
            if (f->type) printType(out, *f->type);
            out << "]: ";
            for (size_t i = 0; i < f->names.size(); ++i) {
                if (i) out << ", ";
                out << f->names[i];
            }
            out << "\n";
        }
    }
    if (!p.structs.empty()) out << "\n";

    out << "Enum'ы:\n";
    for (auto e : p.enums) {
        out << "  enum: " << e->name << " [";
        for (size_t i = 0; i < e->values.size(); ++i) {
            if (i) out << ", ";
            out << e->values[i];
        }
        out << "]\n";
    }
    if (!p.enums.empty()) out << "\n";

    out << "Функции:\n";
    for (auto f : p.functions) {
        out << "  Функция: " << f->name << "(";
        for (size_t i = 0; i < f->params.size(); ++i) {
            if (i) out << ", ";
            if (f->params[i]->type) printType(out, *f->params[i]->type);
            out << " " << f->params[i]->name;
        }
        out << ") -> ";
        if (f->retVoid) out << "ничто";
        else if (f->retTypeWhere) printType(out, *f->retTypeWhere);
        else out << "ничто";
        out << "\n";
        for (auto st : f->body)
            if (st) printStmt(out, *st, 2);
    }
    if (!p.functions.empty()) out << "\n";

    out << "Глобальные statement'ы:\n";
    for (auto st : p.statements)
        if (st) printStmt(out, *st, 1);
    int st = 0;
    ++++st;
    out << "EOF\n";
}

int main() {
    ifstream file("test2.txt");
<<<<<<< HEAD
    if (!file) {
        printResults(Result::Skipped, Result::Skipped);
        printConsoleLine("Could not open test.txt", true);
        return 1;
    }
=======

>>>>>>> 8975f2d4d6d29f1126b3fba6bb4b93f76a02c218
    string source((istreambuf_iterator<char>(file)), istreambuf_iterator<char>());
    file.close();

    ofstream outFile("ast_output.txt");

    Lexer lexer(source);
    for (auto token = lexer.nextToken(); token.type != TokenType::END_OF_FILE; token = lexer.nextToken()) {
        if (token.type == TokenType::UNKNOWN) {
            string error = "Lexer error: " + to_string(token.line) + ":" + to_string(token.col) + ": unrecognized token";
            printResults(Result::Skipped, Result::Skipped);
            printConsoleLine(error, true);
            outFile << error << '\n';
            return 1;
        }
    }

    Parser parser(source);
    auto program = parser.parseProgram();
    if (!program) {
        string error = "Parser error: " + parser.error();
        printResults(Result::Error, Result::Skipped);
        printConsoleLine(error, true);
        outFile << error << '\n';
        return 1;
    }

    printProgram(outFile, *program);

    try {
        Check_Sema(*program);
    }
    catch (const std::runtime_error& error) {
        printConsoleLine("Parser: OK");
        printConsoleLine(string("Semancer error:") + error.what(), true);
        return 1;
    }

    printResults(Result::Ok, Result::Ok);
    return 0;
}
