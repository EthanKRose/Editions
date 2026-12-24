#include "app/format_choices.h"

#include "app/number_text.h"

#include <QColorDialog>
#include <QCoreApplication>
#include <QPainter>
#include <QPen>
#include <QPixmap>

#include <cmath>
#include <cstdint>

namespace de {

namespace {

constexpr int leastSize = 1, mostSize = 1638; // of a font in points, as in Word

QString tr(const char* text) { return QCoreApplication::translate("FormatChoices", text); }

} // namespace

std::vector<std::pair<QString, Color>> namedColors() {
    const auto rgb = [](std::uint32_t value) { return Color{false, value}; };
    return {
        {tr("Automatic"), Color{}},         {tr("Black"), rgb(0x000000)},  {tr("Dark Gray"), rgb(0x595959)},
        {tr("Gray"), rgb(0xA6A6A6)},        {tr("White"), rgb(0xFFFFFF)},  {tr("Dark Red"), rgb(0x9C0006)},
        {tr("Red"), rgb(0xE00000)},         {tr("Orange"), rgb(0xED7D31)}, {tr("Yellow"), rgb(0xFFD500)},
        {tr("Light Green"), rgb(0xA9D18E)}, {tr("Green"), rgb(0x2E8B3D)},  {tr("Teal"), rgb(0x00838F)},
        {tr("Light Blue"), rgb(0xBDD7EE)},  {tr("Blue"), rgb(0x1F5FBF)},   {tr("Dark Blue"), rgb(0x1F3864)},
        {tr("Purple"), rgb(0x7030A0)},      {tr("Pink"), rgb(0xE04A9A)},   {tr("Brown"), rgb(0x7F4F24)}};
}

std::vector<std::pair<QString, Highlight>> namedHighlights() {
    return {{tr("None"), Highlight::None},
            {tr("Yellow"), Highlight::Yellow},
            {tr("Bright Green"), Highlight::Green},
            {tr("Turquoise"), Highlight::Cyan},
            {tr("Pink"), Highlight::Magenta},
            {tr("Blue"), Highlight::Blue},
            {tr("Red"), Highlight::Red},
            {tr("Dark Blue"), Highlight::DarkBlue},
            {tr("Teal"), Highlight::DarkCyan},
            {tr("Green"), Highlight::DarkGreen},
            {tr("Violet"), Highlight::DarkMagenta},
            {tr("Dark Red"), Highlight::DarkRed},
            {tr("Dark Yellow"), Highlight::DarkYellow},
            {tr("Dark Gray"), Highlight::DarkGray},
            {tr("Light Gray"), Highlight::LightGray},
            {tr("Black"), Highlight::Black},
            {tr("White"), Highlight::White}};
}

std::vector<std::pair<QString, LineSpacing>> namedSpacings() {
    return {{tr("Single"), {LineSpacingRule::Multiple, 240}},
            {tr("1.15"), {LineSpacingRule::Multiple, 276}},
            {tr("1.5"), {LineSpacingRule::Multiple, 360}},
            {tr("Double"), {LineSpacingRule::Multiple, 480}}};
}

QString nameOf(const Style& style) {
    QString name =
        style.name.empty() ? QString::fromStdString(style.id) : QString::fromStdU16String(style.name);
    if (!style.custom && !name.isEmpty())
        name.front() = name.front().toUpper();
    return name;
}

RunPropsPatch fontPatch(const std::u16string& name) {
    return RunPropsPatch()
        .set(&RunProps::fontAscii, name)
        .set(&RunProps::fontHighAnsi, name)
        .set(&RunProps::fontEastAsia, name)
        .set(&RunProps::fontComplex, name);
}

RunPropsPatch sizePatch(Emu size) {
    return RunPropsPatch().set(&RunProps::size, size).set(&RunProps::sizeComplex, size);
}

RunPropsPatch boldPatch(bool isOn) {
    return RunPropsPatch().set(&RunProps::bold, isOn).set(&RunProps::boldComplex, isOn);
}

RunPropsPatch italicPatch(bool isOn) {
    return RunPropsPatch().set(&RunProps::italic, isOn).set(&RunProps::italicComplex, isOn);
}

std::optional<Emu> sizeFrom(const QString& text) {
    const std::optional<double> points = numberFrom(text);
    if (!points || *points < leastSize || *points > mostSize)
        return {};
    return fromPoints(std::round(*points * 2) / 2);
}

QString sizeRule() { return tr("The size must be a number from %1 to %2.").arg(leastSize).arg(mostSize); }

QColor toQColor(const Color& color) { return color.automatic ? QColor() : QColor::fromRgb(color.rgb); }

QIcon swatch(const QColor& color) {
    constexpr int size = 14, pixels = 2;
    QPixmap picture(size * pixels, size * pixels);
    picture.setDevicePixelRatio(pixels);
    picture.fill(color.isValid() ? color : QColor(Qt::white));
    QPainter painter(&picture);
    painter.setPen(QPen(QColor(128, 128, 128), 1));
    painter.drawRect(QRectF(0.5, 0.5, size - 1, size - 1));
    if (!color.isValid()) {
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(QColor(200, 0, 0), 1.5));
        painter.drawLine(QPointF(1.5, size - 1.5), QPointF(size - 1.5, 1.5));
    }
    return picture;
}

std::optional<Color> pickColor(const Color& now, QWidget* parent) {
    const QColor picked = QColorDialog::getColor(now.automatic ? QColor(Qt::black) : toQColor(now), parent);
    return picked.isValid() ? std::optional(Color{false, picked.rgb() & 0xFFFFFFU}) : std::nullopt;
}

} // namespace de
