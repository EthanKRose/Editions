#include "app/number_text.h"

#include <QRegularExpression>

namespace de {

std::optional<double> numberFrom(const QString& text, const QLocale& locale) {
    static const QRegularExpression form(
        QStringLiteral("^(?!.*,[0-9]{3}$)-?([0-9]{1,9}([.,][0-9]*)?|[.,][0-9]+)$"));
    QString plain = text.trimmed();
    if (const QString sign = locale.decimalPoint();
        sign != QLatin1String(",")) // which separates thousands too
        plain.replace(sign, QLatin1String("."));
    if (!form.match(plain).hasMatch())
        return {};
    plain.replace(QChar(','), QChar('.'));
    bool isNumber = false;
    const double result = QLocale::c().toDouble(plain, &isNumber);
    return isNumber ? std::optional(result) : std::nullopt;
}

QString numberText(double value, const QLocale& locale) {
    QString result = QLocale::c().toString(value, 'f', 2);
    while (result.endsWith(QChar('0')))
        result.chop(1);
    if (result.endsWith(QChar('.')))
        result.chop(1);
    if (result == QLatin1String("-0") || result.isEmpty())
        return QStringLiteral("0");
    return result.remove(QChar(',')).replace(QChar('.'), locale.decimalPoint());
}

} // namespace de
