#pragma once
#include <QString>
#include <QVector>
#include <cmath>
#include <vector>

// A small, deliberately restricted math expression compiler. No source code,
// scripts, filesystem access or external commands are evaluated.
class Expression {
public:
    enum Op { Number, X, T, A, Add, Sub, Mul, Div, Pow, Neg,
              Sin, Cos, Tan, Exp, Log, Sqrt, Abs };
    struct Token { Op op; double number = 0; };
    bool compile(const QString& formula, QString& error, bool allowTimeAndAmplitude = true) {
        tokens_.clear(); input_ = formula; pos_ = 0; error_.clear();
        allowTimeAndAmplitude_ = allowTimeAndAmplitude;
        error.clear();
        if (input_.size() > 200 || input_.trimmed().isEmpty()) {
            error = "Формула должна содержать от 1 до 200 символов"; return false;
        }
        if (!parseSum()) { error = error_; return false; }
        skip();
        if (pos_ != input_.size()) { error = QString("Лишний символ в позиции %1").arg(pos_ + 1); return false; }
        if (tokens_.size() > 150) { error = "Слишком сложная формула"; return false; }
        return true;
    }
    double eval(double x, double t, double a) const {
        double stack[160]; int n = 0;
        for (const Token& token : tokens_) {
            switch (token.op) {
            case Number: stack[n++] = token.number; break;
            case X: stack[n++] = x; break;
            case T: stack[n++] = t; break;
            case A: stack[n++] = a; break;
            case Add: case Sub: case Mul: case Div: case Pow: {
                if (n < 2) return NAN;
                const double r = stack[--n], l = stack[--n];
                double v = NAN;
                if (token.op == Add) v = l + r;
                if (token.op == Sub) v = l - r;
                if (token.op == Mul) v = l * r;
                if (token.op == Div && r != 0) v = l / r;
                if (token.op == Pow) v = std::pow(l, r);
                stack[n++] = v; break;
            }
            default: {
                if (n < 1) return NAN;
                const double v = stack[n - 1];
                switch (token.op) {
                case Neg: stack[n - 1] = -v; break;
                case Sin: stack[n - 1] = std::sin(v); break;
                case Cos: stack[n - 1] = std::cos(v); break;
                case Tan: stack[n - 1] = std::tan(v); break;
                case Exp: stack[n - 1] = std::exp(v); break;
                case Log: stack[n - 1] = v > 0 ? std::log(v) : NAN; break;
                case Sqrt: stack[n - 1] = v >= 0 ? std::sqrt(v) : NAN; break;
                case Abs: stack[n - 1] = std::abs(v); break;
                default: return NAN;
                } break;
            }
            }
            if (n > 150) return NAN;
        }
        return n == 1 && std::isfinite(stack[0]) ? stack[0] : NAN;
    }
private:
    QString input_, error_;
    int pos_ = 0;
    bool allowTimeAndAmplitude_ = true;
    std::vector<Token> tokens_;
    void skip() { while (pos_ < input_.size() && input_[pos_].isSpace()) ++pos_; }
    bool eat(QChar ch) { skip(); if (pos_ < input_.size() && input_[pos_] == ch) { ++pos_; return true; } return false; }
    bool fail(const QString& what) { error_ = what + QString(" (позиция %1)").arg(pos_ + 1); return false; }
    bool parseSum() {
        if (!parseProduct()) return false;
        while (true) {
            if (eat('+')) { if (!parseProduct()) return false; tokens_.push_back({Add}); }
            else if (eat('-')) { if (!parseProduct()) return false; tokens_.push_back({Sub}); }
            else return true;
        }
    }
    bool parseProduct() {
        if (!parseUnary()) return false;
        while (true) {
            if (eat('*')) { if (!parseUnary()) return false; tokens_.push_back({Mul}); }
            else if (eat('/')) { if (!parseUnary()) return false; tokens_.push_back({Div}); }
            else return true;
        }
    }
    bool parseUnary() {
        if (eat('+')) return parseUnary();
        if (eat('-')) { if (!parseUnary()) return false; tokens_.push_back({Neg}); return true; }
        return parsePower();
    }
    bool parsePower() {
        if (!parsePrimary()) return false;
        if (eat('^')) { if (!parseUnary()) return false; tokens_.push_back({Pow}); }
        return true;
    }
    bool parsePrimary() {
        skip();
        if (eat('(')) {
            if (!parseSum()) return false;
            if (!eat(')')) return fail("Ожидалась закрывающая скобка");
            return true;
        }
        if (pos_ >= input_.size()) return fail("Ожидалось число или переменная");
        if (input_[pos_].isDigit() || input_[pos_] == '.') {
            const int begin = pos_;
            while (pos_ < input_.size() && input_[pos_].isDigit()) ++pos_;
            if (pos_ < input_.size() && input_[pos_] == '.') {
                ++pos_; while (pos_ < input_.size() && input_[pos_].isDigit()) ++pos_;
            }
            if (pos_ < input_.size() && (input_[pos_] == 'e' || input_[pos_] == 'E')) {
                ++pos_; if (pos_ < input_.size() && (input_[pos_] == '+' || input_[pos_] == '-')) ++pos_;
                const int expBegin = pos_;
                while (pos_ < input_.size() && input_[pos_].isDigit()) ++pos_;
                if (expBegin == pos_) return fail("Неверная степень числа");
            }
            bool ok = false;
            const double value = input_.mid(begin, pos_ - begin).toDouble(&ok);
            if (!ok || !std::isfinite(value)) return fail("Неверное число");
            tokens_.push_back({Number, value}); return true;
        }
        if (input_[pos_].isLetter()) {
            const int begin = pos_;
            while (pos_ < input_.size() && input_[pos_].isLetter()) ++pos_;
            const QString word = input_.mid(begin, pos_ - begin).toLower();
            if (word == "x") { tokens_.push_back({X}); return true; }
            if (allowTimeAndAmplitude_ && word == "t") { tokens_.push_back({T}); return true; }
            if (allowTimeAndAmplitude_ && word == "a") { tokens_.push_back({A}); return true; }
            if (word == "pi") { tokens_.push_back({Number, 3.14159265358979323846}); return true; }
            if (word == "e") { tokens_.push_back({Number, 2.71828182845904523536}); return true; }
            Op op;
            if (word == "sin") op = Sin;
            else if (word == "cos") op = Cos;
            else if (word == "tan") op = Tan;
            else if (word == "exp") op = Exp;
            else if (word == "log") op = Log;
            else if (word == "sqrt") op = Sqrt;
            else if (word == "abs") op = Abs;
            else return fail("Неизвестная функция или переменная: " + word);
            if (!eat('(')) return fail("Ожидалась скобка после " + word);
            if (!parseSum()) return false;
            if (!eat(')')) return fail("Ожидалась закрывающая скобка");
            tokens_.push_back({op}); return true;
        }
        return fail("Недопустимый символ");
    }
};
