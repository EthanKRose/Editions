#pragma once

#include "core/base/units.h"
#include "core/model/properties.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLineEdit>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QKeyEvent;
class QLabel;
class QVBoxLayout;

namespace de {

// What a command says why it refuses, as a sentence.
QString sentence(const std::string& message);

// The parts of the dialogs for formatting. A field begins with what the selection has in common, and is blank
// where that is mixed. changed() is empty as long as a field shows that, so that a dialog changes only what
// the user has touched.

struct LengthUnit {
    double emu = 0; // in one
    QString name;   // short
};
LengthUnit usualUnit(); // for lengths, where the user lives

// A number within limits. Takes a comma or a point as the decimal sign; the up and down keys count by the
// step. (Where the comma separates thousands, QDoubleSpinBox makes 105 of "10,5", or 10 if 105 is too much.)
class NumberField : public QLineEdit {
    Q_OBJECT

public:
    NumberField(const QString& name, double least, double most, double step, std::optional<double> now);

    void setRange(double least, double most);
    std::optional<double> number() const; // empty if there is none within the limits
    bool isChanged() const { return text() != first_; }
    std::optional<double> changed() const { return isChanged() ? number() : std::nullopt; }
    bool isRight() const { return !isEnabled() || !isChanged() || number(); }
    QString rule() const; // what it takes

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    double least_, most_, step_;
    QString first_;
};

class ChoiceBox : public QComboBox {
    Q_OBJECT

public:
    ChoiceBox(const QString& name, const QStringList& choices, std::optional<int> now);
    // The index of the choice.
    std::optional<int> chosen() const;
    std::optional<int> changed() const { return currentIndex() == first_ ? std::nullopt : chosen(); }

private:
    int first_;
};

// Of a type whose values have names.
template <class Value> class ValueBox : public ChoiceBox {
public:
    using Named = std::vector<std::pair<QString, Value>>;
    ValueBox(const QString& name, Named values, const std::optional<Value>& now)
        : ChoiceBox(name, namesOf(values), indexOf(values, now)), values_(std::move(values)) {}

    std::optional<Value> value() const { return at(chosen()); }
    std::optional<Value> changedValue() const { return at(changed()); }
    QString nameOf(const Value& value) const { return itemText(indexOf(values_, value).value_or(-1)); }

private:
    static QStringList namesOf(const Named& values) {
        QStringList result;
        for (const auto& each : values)
            result += each.first;
        return result;
    }
    static std::optional<int> indexOf(const Named& values, const std::optional<Value>& now) {
        for (int i = 0; const auto& each : values) {
            if (now == each.second)
                return i;
            ++i;
        }
        return {};
    }
    std::optional<Value> at(std::optional<int> index) const {
        return index ? std::optional(values_[static_cast<std::size_t>(*index)].second) : std::nullopt;
    }

    Named values_;
};

// The named colors, one that the text has already, and any other. An automatic one is called `automatic`.
class ColorBox : public QComboBox {
    Q_OBJECT

public:
    ColorBox(const QString& name, const QString& automatic, std::optional<Color> now);
    std::optional<Color> color() const { return color_; }
    std::optional<Color> changed() const { return color_ == first_ ? std::nullopt : color_; }

private:
    void show(const Color& color);
    void choose(int index);

    std::vector<Color> colors_;
    std::optional<Color> first_, color_;
};

class CheckField : public QCheckBox {
    Q_OBJECT

public:
    CheckField(const QString& text, std::optional<bool> now); // the text has a mnemonic
    std::optional<bool> changed() const;                      // empty also for mixed

private:
    Qt::CheckState first_;
};

// A dialog with fields, a line for what is wrong with them, and OK and Cancel. OK does nothing while a number
// is not right: it says so and goes there.
class FieldDialog : public QDialog {
    Q_OBJECT

public:
    FieldDialog(const QString& title, QWidget* parent);
    void accept() override;

protected:
    QVBoxLayout& column() { return *column_; } // for all parts
    void addButtons();                         // last
    // Calls changed() when the user has changed a field. For those that are there by now.
    void watchFields();
    void complain(const QString& text, QWidget* field); // and goes there
    void clearProblem();

Q_SIGNALS:
    void changed();

private:
    QVBoxLayout* column_;
    QLabel* problem_;
};

} // namespace de
