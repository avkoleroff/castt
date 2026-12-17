#include "semancer.hpp"
#include "../parser.hpp"
#include <stdexcept>

using namespace std;

struct Type {
    string name;
    int size = 0;
};

struct Variable {
    string name;
    Type type;
};

class Semancer {
    ProgramNode& program;
    vector<vector<Variable>> scopes;
    FuncNode* currentFunction = nullptr;

    void fail(int line, int col, string message) {
        throw runtime_error(message + " (строка " + to_string(line) + ", столбец " + to_string(col) + ")");
    }

    string typeText(Type t) {
        if (t.size == 0) return t.name;
        return "цепь[" + to_string(t.size) + "] из " + t.name;
    }

    bool same(Type a, Type b) {
        return a.name == b.name && a.size == b.size;
    }

    bool numeric(Type t) {
        return same(t, { "целое" }) || same(t, { "дробное" });
    }

    bool scalar(Type t) {
        return numeric(t) || same(t, { "логическое" }) || same(t, { "символ" });
    }

    bool compatible(Type expected, Type actual) {
        return same(expected, actual) || (same(expected, { "дробное" }) && same(actual, { "целое" }));
    }

    EnumNode* findEnum(string name) {
        for (auto e : program.enums)
            if (e->name == name) return e.get();
        return nullptr;
    }

    FuncNode* findFunction(string name) {
        for (auto f : program.functions)
            if (f->name == name) return f.get();
        return nullptr;
    }

    Type readType(TypeNode& t) {
        if (t.kind == TypeNode::ARRAY) {
            int size = 0;
            try {
                size = stoi(t.size);
            }
            catch (const exception&) {
                fail(t.line, t.col, "Недопустимый размер цепи");
            }
            if (size <= 0) fail(t.line, t.col, "Размер цепи должен быть положительным");
            Type element = readType(*t.element);
            return { element.name, size };
        }
        Type result{ t.name };
        if (!scalar(result) && t.name != "строка" && !findEnum(t.name)) fail(t.line, t.col, "Неизвестный тип: " + t.name);
        return result;
    }

    Variable* findVariable(string name) {
        for (int i = (int)scopes.size() - 1; i >= 0; i--)
            for (auto& v : scopes[i])
                if (v.name == name) return &v;
        return nullptr;
    }

    void Ideclar(string name, Type type, int line, int col) {
        for (auto v : scopes.back())
            if (v.name == name) fail(line, col, "Переменная " + name + " уже объявлена");
        scopes.back().push_back({ name, type });
    }
    
    Type variableType(string name, int line, int col) {
        auto v = findVariable(name);
        if (!v) fail(line, col, "Переменная " + name + " не объявлена");
        return v->type;
    }

    void require(Type expected, Type actual, int line, int col) {
        if (!compatible(expected, actual)) fail(line, col, "Ждал " + typeText(expected) + ", получил " + typeText(actual));
    }

    bool intConstant(ExprNode& e, long long& value) {
        if (e.kind == ExprNode::INT) {
            try { value = stoll(e.value); }
            catch (const exception&) { fail(e.line, e.col, "Слишком большое целое число"); }
            return true;
        }
        if (e.kind == ExprNode::UNARY && e.value == "-" && intConstant(*e.right, value)) {
            value = -value;
            return true;
        }
        return false;
    }

    Type access(Type base, ExprNode& e) {
        if (e.kind == ExprNode::INDEX) {
            require({ "целое" }, expression(*e.index), e.line, e.col);
            if (base.size == 0 && base.name != "строка") fail(e.line, e.col, "Индекс допустим только для цепи или строки");
            long long index;
            if (intConstant(*e.index, index) && (index < 0 || (base.size > 0 && index >= base.size))) fail(e.line, e.col, "Индекс выходит за границы цепи или строки");
            if (base.size == 0) return { "символ" };
            return { base.name };
        }
        fail(e.line, e.col, "Обращение к полю облика не поддерживается");
        return {};
    }

    Type target(AssignNode& a) {
        Type type = variableType(a.name, a.line, a.col);
        for (auto t : a.targets) type = access(type, *t);
        return type;
    }

    void checkValue(Type expected, ExprNode& e) {
        if (expected.size > 0 && e.kind == ExprNode::ARRAY) {
            if (e.elems.size() != (size_t)expected.size) fail(e.line, e.col, "Неверное количество элементов цепи");
            for (auto elem : e.elems) checkValue({ expected.name }, *elem);
        }
        else {
            require(expected, expression(e), e.line, e.col);
        }
    }

    Type call(string name, vector<shared_ptr<ExprNode>>& args, int line, int col) {
        auto f = findFunction(name);
        if (!f) fail(line, col, "Неизвестное заклинание: " + name);
        if (args.size() != f->params.size()) fail(line, col, "Неверное количество даров заклинания: " + name);
        for (size_t i = 0; i < args.size(); i++) checkValue(readType(*f->params[i]->type), *args[i]);
        if (f->retVoid) return { "ничто" };
        return readType(*f->retTypeWhere);
    }

    Type binary(ExprNode& e) {
        Type a = expression(*e.left);
        Type b = expression(*e.right);
        string op = e.value;
        if (op == ",") return b;
        if (op == "&&" || op == "||") {
            if (same(a, { "логическое" }) && same(b, { "логическое" })) return { "логическое" };
        }
        else if (op == "%" || op == "<<" || op == ">>" || op == "&" || op == "|" || op == "^") {
            if (same(a, { "целое" }) && same(b, { "целое" })) return { "целое" };
        }
        else if (op == "==" || op == "!=") {
            if ((numeric(a) && numeric(b)) || (same(a, b) && a.size == 0 && (scalar(a) || a.name == "строка" || findEnum(a.name)))) return { "логическое" };
        }
        else if (op == "<" || op == ">" || op == "<=" || op == ">=") {
            if ((numeric(a) && numeric(b)) || (same(a, { "символ" }) && same(a, b))) return { "логическое" };
        }
        else if (op == "+" || op == "-" || op == "*" || op == "/") {
            if (numeric(a) && numeric(b)) {
                if (a.name == "дробное" || b.name == "дробное") return { "дробное" };
                return { "целое" };
            }
            if (op == "+" && same(a, { "строка" }) && same(a, b)) return { "строка" };
        }
        fail(e.line, e.col, "Недопустимые типы для операции " + op + ": " + typeText(a) + ", " + typeText(b));
        return {};
    }

    bool writable(ExprNode& e) {
        if (e.kind == ExprNode::NAME) return findVariable(e.value) != nullptr;
        if (e.kind == ExprNode::INDEX) return writable(*e.left);
        return false;
    }

    Type expression(ExprNode& e) {
        switch (e.kind) {
        case ExprNode::INT: return { "целое" };
        case ExprNode::DOUBLE: return { "дробное" };
        case ExprNode::CHAR: {
            int count = 0;
            for (unsigned char c : e.value)
                if ((c & 0xC0) != 0x80) count++;
            if (e.value.size() == 2 && e.value[0] == '\\' && string("nrt\\\"'").find(e.value[1]) != string::npos) count = 1;
            if (count != 1) fail(e.line, e.col, "Значение типа символ должно содержать ровно один символ");
            return { "символ" };
        }
        case ExprNode::STRING: return { "строка" };
        case ExprNode::BOOL: return { "логическое" };
        case ExprNode::NAME: {
            auto v = findVariable(e.value);
            if (v) return v->type;

            string name;
            for (auto en : program.enums)
                for (auto item : en->values)
                    if (item == e.value) {
                        if (!name.empty()) fail(e.line, e.col, "Значение принадлежит нескольким перечням: " + e.value);
                        name = en->name;
                    }
            if (!name.empty()) return { name };
            fail(e.line, e.col, "Переменная не объявлена: " + e.value);
            return {};
        }
        case ExprNode::BINARY: return binary(e);
        case ExprNode::UNARY: {
            Type t = expression(*e.right);
            if (e.value == "++" || e.value == "--") {
                if (!writable(*e.right) || !numeric(t)) fail(e.line, e.col, "Для ++ или -- требуется изменяемое числовое значение");
                return t;
            }
            if (e.value == "-" && numeric(t)) return t;
            if (e.value == "!" && same(t, { "логическое" })) return t;
            if (e.value == "~" && same(t, { "целое" })) return t;
            fail(e.line, e.col, "Недопустимый тип для операции " + e.value);
            return {};
        }
        case ExprNode::FIELD: {
            if (e.left->kind == ExprNode::NAME && !findVariable(e.left->value)) {
                auto en = findEnum(e.left->value);
                if (en) {
                    for (auto item : en->values)
                        if (item == e.field) return { en->name };
                    fail(e.line, e.col, "В перечне нет значения: " + e.field);
                }
            }
            return access(expression(*e.left), e);
        }
        case ExprNode::INDEX: return access(expression(*e.left), e);
        case ExprNode::ARRAY: {
            if (e.elems.empty()) fail(e.line, e.col, "Цепь не может быть пустой");
            Type type = expression(*e.elems[0]);
            if (type.size != 0) fail(e.line, e.col, "Вложенные цепи не поддерживаются");
            for (auto elem : e.elems) {
                Type t = expression(*elem);
                if (numeric(type) && numeric(t)) {
                    if (t.name == "дробное") type = t;
                }
                else if (!same(type, t)) {
                    fail(elem->line, elem->col, "Элементы цепи имеют несовместимые типы");
                }
            }
            return { type.name, (int)e.elems.size() };
        }
        case ExprNode::STRUCT_CREATE:
            fail(e.line, e.col, "Воплощение облика не поддерживается");
            return {};
        case ExprNode::CALL: {
            Type t = call(e.value, e.elems, e.line, e.col);
            if (t.name == "ничто") fail(e.line, e.col, "Заклинание, возвращающее ничто, не может быть выражением");
            return t;
        }
        case ExprNode::CAST: {
            Type from = expression(*e.castExpr);
            Type to{ e.typeName };
            if (!scalar(from) || !scalar(to)) fail(e.line, e.col, "Недопустимое преобразование типа");
            return to;
        }
        }
        fail(e.line, e.col, "Неизвестное выражение");
        return {};
    }

    bool block(vector<shared_ptr<StmtNode>>& statements) {
        bool returns = false;
        for (auto s : statements)
            if (statement(*s)) returns = true;
        return returns;
    }

    bool scopedBlock(vector<shared_ptr<StmtNode>>& statements) {
        scopes.push_back({});
        bool returns = block(statements);
        scopes.pop_back();
        return returns;
    }

    bool statement(StmtNode& s) {
        switch (s.kind) {
        case StmtNode::VAR_DECL:
            for (auto v : s.varDecls) {
                Type t = readType(*v->type);
                checkValue(t, *v->init);
                Ideclar(v->name, t, v->line, v->col);
            }
            break;
        case StmtNode::ASSIGN:
            checkValue(target(*s.assign), *s.assign->value);
            break;
        case StmtNode::INPUT:
            for (auto a : s.targets) target(*a);
            break;
        case StmtNode::OUTPUT:
            for (auto e : s.args) expression(*e);
            break;
        case StmtNode::IF: {
            require({ "логическое" }, expression(*s.cond), s.line, s.col);
            bool a = scopedBlock(s.thenBlock);
            bool b = scopedBlock(s.elseBlock);
            return a && b;
        }
        case StmtNode::WHILE:
            require({ "логическое" }, expression(*s.cond), s.line, s.col);
            scopedBlock(s.thenBlock);
            break;
        case StmtNode::FOR: {
            require({ "целое" }, expression(*s.from), s.line, s.col);
            require({ "целое" }, expression(*s.to), s.line, s.col);
            require({ "целое" }, expression(*s.step), s.line, s.col);
            long long step;
            if (intConstant(*s.step, step) && step == 0) fail(s.line, s.col, "Шаг шествия не может быть нулём");
            scopes.push_back({});
            Ideclar(s.loopVar, { "целое" }, s.line, s.col);
            block(s.thenBlock);
            scopes.pop_back();
            break;
        }
        case StmtNode::CALL_STMT:
            call(s.callName, s.args, s.line, s.col);
            break;
        case StmtNode::RETURN:
            if (!currentFunction) fail(s.line, s.col, "Возврат допустим только внутри заклинания");
            if (currentFunction->retVoid) fail(s.line, s.col, "Заклинание, возвращающее ничто, не может дать ответ");
            checkValue(readType(*currentFunction->retTypeWhere), *s.retValue);
            return true;
        case StmtNode::RETURN_VOID:
            if (!currentFunction) fail(s.line, s.col, "Возврат допустим только внутри заклинания");
            if (!currentFunction->retVoid) fail(s.line, s.col, "Заклинание должно вернуть ответ");
            return true;
        case StmtNode::EMPTY: break;
        }
        return false;
    }

    void uniqueName(vector<string>& names, string name, int line, int col) {
        for (auto n : names)
            if (n == name) fail(line, col, "Имя уже занято: " + name);
        names.push_back(name);
    }

public:
    Semancer(ProgramNode& p) : program(p) {}

    void check() {
        vector<string> types;
        if (!program.structs.empty()) fail(program.structs[0]->line, program.structs[0]->col, "Облики не поддерживаются");
        for (auto e : program.enums) uniqueName(types, e->name, e->line, e->col);

        for (auto e : program.enums) {
            vector<string> values;
            for (auto name : e->values) uniqueName(values, name, e->line, e->col);
        }
        vector<string> functions;
        for (auto f : program.functions) {
            uniqueName(functions, f->name, f->line, f->col);
            if (!f->retVoid) readType(*f->retTypeWhere);
            vector<string> params;
            for (auto p : f->params) {
                readType(*p->type);
                uniqueName(params, p->name, p->type->line, p->type->col);
            }
        }

        scopes.push_back({});
        block(program.statements);
        for (auto f : program.functions) {
            currentFunction = f.get();
            scopes.push_back({});
            for (auto p : f->params) Ideclar(p->name, readType(*p->type), p->type->line, p->type->col);
            bool returns = block(f->body);
            if (!f->retVoid && !returns) fail(f->line, f->col, "Заклинание должно возвращаться без ответа: " + f->name);
            scopes.pop_back();
        }
        currentFunction = nullptr;
        scopes.pop_back();
    }
};

void Check_Sema(ProgramNode& program) {
    Semancer semancer(program);
    semancer.check();
}
