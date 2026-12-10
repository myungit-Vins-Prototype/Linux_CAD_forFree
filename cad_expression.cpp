#include "cad_expression.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QKeyEvent>
#include <QVariant>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace ForgeCad {

namespace {
constexpr const char *kLengthUnitProperty = "forgecad.documentLengthUnit";
}

double millimetersPerUnit(LengthUnit unit) {
    switch (unit) {
    case LengthUnit::Centimeter: return 10.0;
    case LengthUnit::Meter: return 1000.0;
    case LengthUnit::Inch: return 25.4;
    case LengthUnit::Foot: return 304.8;
    default: return 1.0;
    }
}

QString lengthUnitSymbol(LengthUnit unit) {
    switch (unit) {
    case LengthUnit::Centimeter: return QStringLiteral("cm");
    case LengthUnit::Meter: return QStringLiteral("m");
    case LengthUnit::Inch: return QStringLiteral("in");
    case LengthUnit::Foot: return QStringLiteral("ft");
    default: return QStringLiteral("mm");
    }
}

QString lengthUnitName(LengthUnit unit) {
    switch (unit) {
    case LengthUnit::Centimeter: return QStringLiteral("Centimetri");
    case LengthUnit::Meter: return QStringLiteral("Metri");
    case LengthUnit::Inch: return QStringLiteral("Pollici (inch)");
    case LengthUnit::Foot: return QStringLiteral("Piedi (foot)");
    default: return QStringLiteral("Millimetri");
    }
}

LengthUnit displayLengthUnit(const QObject *context) {
    for (const QObject *owner = context; owner; owner = owner->parent()) {
        const QVariant value = owner->property(kLengthUnitProperty);
        if (value.isValid()) {
            const int unit = value.toInt();
            if (unit >= int(LengthUnit::Millimeter) && unit <= int(LengthUnit::Foot))
                return LengthUnit(unit);
        }
    }
    return LengthUnit::Millimeter;
}

void setDisplayLengthUnit(LengthUnit unit, QObject *context) {
    if (!context) return;
    const auto previous = context->property(kLengthUnitProperty);
    if (previous.isValid() && previous.toInt() == int(unit)) return;
    context->setProperty(kLengthUnitProperty, int(unit));
    // Aggiorna solo questo albero di widget; i contesti espliciti dei pannelli
    // restano indipendenti e vengono risolti di nuovo da ciascun campo.
    if (auto *box = dynamic_cast<ExpressionSpinBox *>(context)) box->refreshLengthUnit();
    for (auto *widget : context->findChildren<QDoubleSpinBox *>())
        if (auto *box = dynamic_cast<ExpressionSpinBox *>(widget)) box->refreshLengthUnit();
}

double lengthInDisplayUnits(double millimeters, const QObject *context) {
    return millimeters / millimetersPerUnit(displayLengthUnit(context));
}

static QString formattedMeasure(double value, int decimals) {
    QString text = QLocale().toString(value, 'f', decimals);
    const QString zero = QLocale().zeroDigit();
    const QString separator = QLocale().decimalPoint();
    while (text.contains(separator) && (text.endsWith(zero) || text.endsWith(separator))) text.chop(1);
    return text;
}

QString formatLength(double millimeters, int decimals, bool withSymbol, const QObject *context) {
    const QString number = formattedMeasure(lengthInDisplayUnits(millimeters, context), decimals);
    return withSymbol ? number + QLatin1Char(' ') + lengthUnitSymbol(displayLengthUnit(context)) : number;
}

QString formatArea(double squareMillimeters, int decimals, bool withSymbol, const QObject *context) {
    const double scale = millimetersPerUnit(displayLengthUnit(context));
    const QString number = formattedMeasure(squareMillimeters / (scale * scale), std::max(decimals, 8));
    return withSymbol ? number + QLatin1Char(' ') + lengthUnitSymbol(displayLengthUnit(context)) + QStringLiteral("²") : number;
}

QString formatVolume(double cubicMillimeters, int decimals, bool withSymbol, const QObject *context) {
    const double scale = millimetersPerUnit(displayLengthUnit(context));
    const QString number = formattedMeasure(cubicMillimeters / (scale * scale * scale), std::max(decimals, 10));
    return withSymbol ? number + QLatin1Char(' ') + lengthUnitSymbol(displayLengthUnit(context)) + QStringLiteral("³") : number;
}

void ExpressionSpinBox::keyPressEvent(QKeyEvent *event) {
    if (onReturn && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        interpretText();
        onReturn();
        event->accept();
        return;
    }
    QDoubleSpinBox::keyPressEvent(event);
}

void ExpressionSpinBox::stepBy(int steps) {
    const double before = value();
    QDoubleSpinBox::stepBy(steps);
    if (onReturn && value() != before) onReturn();
}

namespace {

// Analisi a discesa ricorsiva:
//   somma    = prodotto (('+' | '-') prodotto)*
//   prodotto = unario (('*' | '/') unario)*   (anche "2pi", "3(4+1)": prodotto
//              implicito, solo davanti a un nome o a una parentesi: "12 5" o
//              "1.2.3" sono errori, non 60 o 0.36)
//   unario   = ('+' | '-') unario | potenza
//   potenza  = primario ('^' unario)?
//   primario = numero | nome | nome '(' somma ')' | '(' somma ')'
class Parser {
public:
    explicit Parser(const QString &text) : text_(text) {}

    bool parse(double &value) {
        if (!sum(value)) return false;
        skipSpaces();
        return position_ == text_.size() && std::isfinite(value);
    }

private:
    const QString &text_;
    int position_ = 0;
    int depth_ = 0;

    void skipSpaces() {
        while (position_ < text_.size() && text_.at(position_).isSpace()) ++position_;
    }
    QChar peek() {
        skipSpaces();
        return position_ < text_.size() ? text_.at(position_) : QChar();
    }
    // Prodotto implicito ammesso solo davanti a un nome o a "(": davanti a una
    // cifra o a un separatore un numero malformato ("1,000.5", "1.000,5")
    // verrebbe spezzato e moltiplicato senza avviso.
    bool startsImplicitFactor() {
        const QChar c = peek();
        return c.isLetter() || c == QLatin1Char('(');
    }

    bool sum(double &value) {
        if (!product(value)) return false;
        for (;;) {
            const QChar c = peek();
            if (c != QLatin1Char('+') && c != QLatin1Char('-')) return true;
            ++position_;
            double rhs = 0.0;
            if (!product(rhs)) return false;
            value = c == QLatin1Char('+') ? value + rhs : value - rhs;
        }
    }
    bool product(double &value) {
        if (!unary(value)) return false;
        for (;;) {
            const QChar c = peek();
            double rhs = 0.0;
            if (c == QLatin1Char('*') || c == QLatin1Char('/') || c == QChar(0x00D7) || c == QChar(0x00F7) || c == QLatin1Char(':')) {
                ++position_;
                if (!unary(rhs)) return false;
                if (c == QLatin1Char('*') || c == QChar(0x00D7)) value *= rhs;
                else if (rhs == 0.0) return false;
                else value /= rhs;
            } else if (startsImplicitFactor()) {
                if (!power(rhs)) return false;
                value *= rhs;
            } else {
                return true;
            }
        }
    }
    // Ogni ciclo della discesa ricorsiva passa da qui: il limite evita lo stack
    // overflow con testi incollati pieni di parentesi o di segni.
    static constexpr int kMaxDepth = 256;
    struct DepthGuard {
        int &depth;
        explicit DepthGuard(int &d) : depth(++d) {}
        ~DepthGuard() { --depth; }
    };
    bool unary(double &value) {
        const DepthGuard guard(depth_);
        if (depth_ > kMaxDepth) return false;
        const QChar c = peek();
        if (c == QLatin1Char('+') || c == QLatin1Char('-')) {
            ++position_;
            if (!unary(value)) return false;
            if (c == QLatin1Char('-')) value = -value;
            return true;
        }
        return power(value);
    }
    bool power(double &value) {
        if (!primary(value)) return false;
        if (peek() == QLatin1Char('^')) {
            ++position_;
            double exponent = 0.0;
            if (!unary(exponent)) return false;
            value = std::pow(value, exponent);
        }
        return std::isfinite(value);
    }
    bool number(double &value) {
        skipSpaces();
        QString digits;
        bool point = false;
        while (position_ < text_.size()) {
            const QChar c = text_.at(position_);
            if (c.isDigit()) {
                digits += c;
            } else if ((c == QLatin1Char('.') || c == QLatin1Char(',')) && !point) {
                digits += QLatin1Char('.');
                point = true;
            } else {
                break;
            }
            ++position_;
        }
        // Esponente: 1e-3, 2.5E4.
        if (position_ < text_.size() && (text_.at(position_) == QLatin1Char('e') || text_.at(position_) == QLatin1Char('E'))) {
            int k = position_ + 1;
            QString exponent = QStringLiteral("e");
            if (k < text_.size() && (text_.at(k) == QLatin1Char('+') || text_.at(k) == QLatin1Char('-'))) exponent += text_.at(k++);
            const int first = k;
            while (k < text_.size() && text_.at(k).isDigit()) exponent += text_.at(k++);
            if (k > first) {
                digits += exponent;
                position_ = k;
            }
        }
        if (digits.isEmpty() || digits == QLatin1String(".")) return false;
        bool ok = false;
        value = QLocale::c().toDouble(digits, &ok);
        return ok;
    }
    bool primary(double &value) {
        const QChar c = peek();
        if (c == QLatin1Char('(')) {
            ++position_;
            if (!sum(value)) return false;
            if (peek() != QLatin1Char(')')) return false;
            ++position_;
            return true;
        }
        if (c.isDigit() || c == QLatin1Char('.') || c == QLatin1Char(',')) return number(value);
        if (!c.isLetter()) return false;
        QString name;
        while (position_ < text_.size() && text_.at(position_).isLetterOrNumber()) name += text_.at(position_++).toLower();
        if (name == QLatin1String("pi") || name == QStringLiteral("π")) {
            value = M_PI;
            return true;
        }
        if (peek() != QLatin1Char('(')) return false;
        ++position_;
        double argument = 0.0;
        if (!sum(argument) || peek() != QLatin1Char(')')) return false;
        ++position_;
        const double degree = M_PI / 180.0;
        if (name == QLatin1String("sqrt")) {
            if (argument < 0.0) return false;
            value = std::sqrt(argument);
        } else if (name == QLatin1String("abs")) value = std::fabs(argument);
        else if (name == QLatin1String("sin")) value = std::sin(argument * degree);
        else if (name == QLatin1String("cos")) value = std::cos(argument * degree);
        else if (name == QLatin1String("tan")) value = std::tan(argument * degree);
        else if (name == QLatin1String("asin")) value = std::asin(argument) / degree;
        else if (name == QLatin1String("acos")) value = std::acos(argument) / degree;
        else if (name == QLatin1String("atan")) value = std::atan(argument) / degree;
        else if (name == QLatin1String("exp")) value = std::exp(argument);
        else if (name == QLatin1String("ln")) value = std::log(argument);
        else if (name == QLatin1String("log")) value = std::log10(argument);
        else return false;
        return std::isfinite(value);
    }
};

}

bool evaluateExpression(const QString &text, double &value) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) return false;
    Parser parser(trimmed);
    return parser.parse(value);
}

ExpressionSpinBox::ExpressionSpinBox(QWidget *parent) : QDoubleSpinBox(parent) {
    setToolTip(QStringLiteral("Si possono scrivere espressioni: 25/2, 3*(4+1.5), sqrt(2)*10, 360/7, sin(30)...\n"
                              "Invio calcola il risultato."));
    setCorrectionMode(QAbstractSpinBox::CorrectToNearestValue);
    QDoubleSpinBox::setDecimals(323); // precisione interna, separata dalla presentazione
    refreshLengthUnit();
}

ExpressionSpinBox::~ExpressionSpinBox() = default;

void ExpressionSpinBox::refreshLengthUnit() {
    if (lengthMeasurement_) QDoubleSpinBox::setSuffix(QStringLiteral(" ") + lengthUnitSymbol(displayLengthUnit(this)));
}

void ExpressionSpinBox::setLengthMeasurement(bool enabled) {
    lengthMeasurement_ = enabled;
    if (enabled) refreshLengthUnit();
    else QDoubleSpinBox::setSuffix(QString());
}

void ExpressionSpinBox::setSuffix(const QString &suffix) {
    if (suffix.isEmpty() && lengthMeasurement_) refreshLengthUnit();
    else {
        lengthMeasurement_ = false;
        QDoubleSpinBox::setSuffix(suffix);
    }
}

void ExpressionSpinBox::setDecimals(int decimals) {
    displayDecimals_ = qBound(0, decimals, 323);
    // Non chiamare setDecimals con la precisione di presentazione: Qt
    // arrotonderebbe anche il valore, rendendo modificata una riapertura.
    QDoubleSpinBox::setDecimals(323);
    lineEdit()->setText(value() == minimum() && !specialValueText().isEmpty()
                            ? specialValueText() : prefix() + textFromValue(value()) + suffix());
}

QString ExpressionSpinBox::expressionText(const QString &text) const {
    QString body = text;
    if (!prefix().isEmpty() && body.startsWith(prefix())) body.remove(0, prefix().size());
    if (!suffix().isEmpty() && body.endsWith(suffix())) body.chop(suffix().size());
    return body.trimmed();
}

QValidator::State ExpressionSpinBox::validate(QString &text, int &pos) const {
    (void)pos;
    const QString body = expressionText(text);
    // Una quota positiva molto piccola puo' essere mostrata come zero:
    // senza digitazione resta valido il parametro esatto, entro i limiti.
    if (!lineEdit()->isModified() && body == textFromValue(value())) return QValidator::Acceptable;
    if (body.isEmpty()) return QValidator::Intermediate;
    for (const QChar c : body)
        if (!(c.isLetterOrNumber() || c.isSpace() || QStringLiteral("+-*/^().,:×÷π").contains(c))) return QValidator::Invalid;
    double value = 0.0;
    if (!evaluateExpression(body, value)) return QValidator::Intermediate;
    // Una semplice cifra si accetta come la accetta QDoubleSpinBox; un'espressione
    // fuori dall'intervallo resta intermedia (all'uscita si porta al limite).
    if (lengthMeasurement_) value *= millimetersPerUnit(displayLengthUnit(this));
    if (absoluteInput_) value = std::abs(value);
    return value >= minimum() && value <= maximum() ? QValidator::Acceptable : QValidator::Intermediate;
}

double ExpressionSpinBox::valueFromText(const QString &text) const {
    // Invio/focus perso senza digitare conservano il valore completo,
    // anche quando il testo visibile contiene meno decimali.
    if (!lineEdit()->isModified() && expressionText(text) == textFromValue(this->value())) return this->value();
    double value = 0.0;
    if (!evaluateExpression(expressionText(text), value)) return this->value();
    if (lengthMeasurement_) value *= millimetersPerUnit(displayLengthUnit(this));
    if (absoluteInput_) value = std::abs(value);
    return qBound(minimum(), value, maximum());
}

QString ExpressionSpinBox::textFromValue(double value) const {
    auto numberLocale = locale();
    if (!isGroupSeparatorShown()) numberLocale.setNumberOptions(numberLocale.numberOptions() | QLocale::OmitGroupSeparator);
    return numberLocale.toString(lengthMeasurement_ ? value / millimetersPerUnit(displayLengthUnit(this)) : value,
                                 'f', displayDecimals_);
}

void ExpressionSpinBox::fixup(QString &input) const {
    double value = 0.0;
    if (evaluateExpression(expressionText(input), value)) {
        if (lengthMeasurement_) value *= millimetersPerUnit(displayLengthUnit(this));
        if (absoluteInput_) value = std::abs(value);
        input = prefix() + textFromValue(qBound(minimum(), value, maximum())) + suffix();
    }
}

double getDouble(QWidget *parent, const QString &title, const QString &label, double value, double minimum, double maximum, int decimals,
                 bool *ok, bool lengthMeasurement) {
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    auto *layout = new QVBoxLayout(&dialog);
    auto *text = new QLabel(label, &dialog);
    text->setWordWrap(true);
    layout->addWidget(text);
    auto *box = new ExpressionSpinBox(&dialog);
    box->setLengthMeasurement(lengthMeasurement);
    box->setDecimals(decimals);
    box->setRange(minimum, maximum);
    box->setValue(value);
    box->selectAll();
    layout->addWidget(box);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    box->setFocus();
    const bool accepted = dialog.exec() == QDialog::Accepted;
    if (ok) *ok = accepted;
    if (!accepted) return value;
    box->interpretText();
    return box->value();
}

}
