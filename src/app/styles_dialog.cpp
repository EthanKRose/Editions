#include "app/styles_dialog.h"

#include "app/font_dialog.h"
#include "app/format_choices.h"
#include "app/look_preview.h"
#include "app/paragraph_dialog.h"
#include "core/commands/styles.h"
#include "core/style/resolver.h"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace de {

namespace {

QString idOf(const Style& style) { return QString::fromStdString(style.id); }

// The style and all that are based on it, also through others.
std::unordered_set<StyleId> familyOf(const StyleSheet& sheet, const StyleId& style) {
    std::unordered_map<StyleId, std::vector<StyleId>> children;
    for (const Ref<Style>& each : sheet.styles)
        if (each->basedOn)
            children[*each->basedOn].push_back(each->id);
    std::unordered_set<StyleId> result{style};
    std::vector<StyleId> open{style};
    while (!open.empty()) {
        const StyleId next = std::move(open.back());
        open.pop_back();
        for (const StyleId& child : children[next])
            if (result.insert(child).second)
                open.push_back(child);
    }
    return result;
}

// How text in the style looks.
TextLook lookOf(const Document& document, const Style& style) {
    ParagraphProps paragraph;
    RunProps run;
    (style.kind == StyleKind::Paragraph ? paragraph.style : run.style) = style.id;
    const auto direct = std::make_shared<const ParagraphProps>(paragraph);
    StyleResolver resolver;
    TextLook result;
    result.paragraph = *resolver.paragraph(document, direct);
    result.text = *resolver.run(document, direct, std::make_shared<const RunProps>(run));
    return result;
}

} // namespace

StylesDialog::StylesDialog(const EditContext& context, const StyleId& chosen, QWidget* parent)
    : FieldDialog(tr("Styles"), parent), document_(context.document), selection_(context.selection),
      list_(new QListWidget), name_(new QLineEdit), base_(new QComboBox), next_(new QComboBox),
      font_(new QPushButton(tr("&Font…"))), paragraph_(new QPushButton(tr("&Paragraph…"))),
      delete_(new QPushButton(tr("&Delete"))), preview_(new LookPreview(context.document, 300)) {
    list_->setAccessibleName(tr("Styles"));
    list_->setMinimumWidth(200);
    name_->setAccessibleName(tr("Name"));
    name_->setMaxLength(200);
    base_->setAccessibleName(tr("Based on"));
    next_->setAccessibleName(tr("Next paragraph"));
    auto* newParagraph = new QPushButton(tr("New Pa&ragraph Style"));
    auto* newCharacter = new QPushButton(tr("New &Character Style"));
    for (QPushButton* each : {font_, paragraph_, delete_, newParagraph, newCharacter}) {
        each->setAutoDefault(false); // Enter is OK
        QString name = each->text();
        each->setAccessibleName(name.remove(QChar('&')));
    }

    auto* form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("&Name:"), name_);
    form->addRow(tr("&Based on:"), base_);
    form->addRow(tr("Ne&xt paragraph:"), next_);
    auto* looks = new QHBoxLayout;
    looks->addWidget(font_);
    looks->addWidget(paragraph_);
    looks->addStretch();
    auto* fields = new QVBoxLayout;
    fields->addLayout(form);
    fields->addLayout(looks);
    fields->addWidget(preview_);
    fields->addStretch();
    auto* row = new QHBoxLayout;
    row->addWidget(list_);
    row->addLayout(fields, 1);
    auto* below = new QHBoxLayout;
    for (QPushButton* each : {newParagraph, newCharacter, delete_})
        below->addWidget(each);
    below->addStretch();
    column().addLayout(row);
    column().addLayout(below);
    addButtons();

    connect(list_, &QListWidget::currentRowChanged, this, &StylesDialog::showStyle);
    connect(name_, &QLineEdit::textChanged, this, &StylesDialog::clearProblem);
    connect(name_, &QLineEdit::editingFinished, this, &StylesDialog::takeName);
    connect(base_, &QComboBox::activated, this, [this](int index) {
        const StyleId id = base_->itemData(index).toString().toStdString();
        if (!takeName()) // which fills the boxes again
            return;
        Style style = *current();
        style.basedOn = id.empty() ? std::nullopt : std::optional(id);
        changeTo(style, base_);
    });
    connect(next_, &QComboBox::activated, this, [this](int index) {
        const StyleId id = next_->itemData(index).toString().toStdString();
        if (!takeName())
            return;
        Style style = *current();
        style.next = id;
        changeTo(style, next_);
    });
    connect(font_, &QPushButton::clicked, this, &StylesDialog::askForFont);
    connect(paragraph_, &QPushButton::clicked, this, &StylesDialog::askForParagraph);
    connect(newParagraph, &QPushButton::clicked, this, [this] { create(StyleKind::Paragraph); });
    connect(newCharacter, &QPushButton::clicked, this, [this] { create(StyleKind::Character); });
    connect(delete_, &QPushButton::clicked, this, &StylesDialog::remove);
    showList(chosen);
    list_->setFocus();
}

// ---- What it shows ----

Ref<Style> StylesDialog::current() const {
    const QListWidgetItem* item = list_->currentItem();
    return item ? document_.styles->find(item->data(Qt::UserRole).toString().toStdString()) : nullptr;
}

void StylesDialog::showList(const StyleId& chosen) {
    {
        const QSignalBlocker noSignals(list_);
        list_->clear();
        for (const StyleKind kind : {StyleKind::Paragraph, StyleKind::Character})
            for (const Ref<Style>& each : document_.styles->styles) {
                if (each->kind != kind || (each->hidden && each->id != chosen))
                    continue;
                auto* item = new QListWidgetItem(nameOf(*each), list_);
                item->setData(Qt::UserRole, idOf(*each));
                if (kind == StyleKind::Character)
                    item->setToolTip(tr("For characters"));
                if (each->id == chosen)
                    list_->setCurrentItem(item);
            }
        if (list_->currentRow() < 0)
            list_->setCurrentRow(0);
    }
    showStyle();
}

void StylesDialog::showStyle() {
    clearProblem();
    const Ref<Style> style = current();
    const bool isParagraph = style && style->kind == StyleKind::Paragraph;
    base_->clear();
    next_->clear();
    name_->setEnabled(style && style->custom);
    base_->setEnabled(style != nullptr);
    next_->setEnabled(isParagraph);
    font_->setEnabled(style != nullptr);
    paragraph_->setEnabled(isParagraph);
    delete_->setEnabled(style && style->custom && !style->isDefault);
    if (!style) {
        name_->clear();
        return;
    }
    name_->setText(nameOf(*style));
    base_->addItem(tr("(No style)"), QString());
    const std::unordered_set<StyleId> family = familyOf(*document_.styles, style->id);
    const auto isShown = [](const Style& each, const std::optional<StyleId>& now) {
        return !each.hidden || each.id == now;
    };
    for (const Ref<Style>& each : document_.styles->styles) {
        if (each->kind == style->kind && isShown(*each, style->basedOn) &&
            (!family.contains(each->id) || each->id == style->basedOn))
            base_->addItem(nameOf(*each), idOf(*each));
        if (isParagraph && each->kind == StyleKind::Paragraph && isShown(*each, style->next))
            next_->addItem(nameOf(*each), idOf(*each));
    }
    base_->setCurrentIndex(base_->findData(QString::fromStdString(style->basedOn.value_or(StyleId()))));
    if (isParagraph) // without one, it is the same
        next_->setCurrentIndex(next_->findData(QString::fromStdString(style->next.value_or(style->id))));

    LookPreview::Sample sample{tr("The quick brown fox jumps over the lazy dog."), {}, {}};
    (isParagraph ? sample.paragraph.style : sample.run.style) = style->id;
    preview_->show(document_, {sample});
}

// ---- What it does ----

bool StylesDialog::run(const Command& command, QWidget* field) {
    const std::u16string author;
    const Clock clock;
    const WallClock wallClock;
    const Ref<RunProps> typingProps;
    const Result<Transaction> made =
        command({document_, selection_, false, author, clock, ids_, typingProps, wallClock});
    Result<Document> after = made.ok() ? applyToCopy(document_, made.value()) : made.error();
    if (!after.ok()) {
        QString reason = QString::fromStdString(after.error().message);
        if (!reason.isEmpty())
            reason.front() = reason.front().toUpper();
        complain(reason + QChar('.'), field);
        return false;
    }
    if (!made.value().steps.empty()) {
        document_ = std::move(after).value();
        commands_.push_back(command);
    }
    return true;
}

bool StylesDialog::changeTo(const Style& style, QWidget* field) {
    const auto made = std::make_shared<const Style>(style);
    const bool isDone = run([made](const EditContext& now) { return changeStyle(now, *made); }, field);
    if (isDone)
        showList(style.id);
    return isDone;
}

bool StylesDialog::takeName() {
    const Ref<Style> old = current();
    if (!old || !old->custom || name_->text() == nameOf(*old))
        return true;
    Style style = *old;
    style.name = name_->text().trimmed().toStdU16String();
    return changeTo(style, name_);
}

void StylesDialog::create(StyleKind kind) {
    if (!takeName())
        return;
    const std::vector<Ref<Style>>& all = document_.styles->styles;
    Style made;
    made.kind = kind;
    made.quickStyle = true;
    if (const Ref<Style> old = current(); old && old->kind == kind)
        made.basedOn = old->id;
    else if (const auto usual = std::ranges::find_if(
                 all, [kind](const Ref<Style>& each) { return each->kind == kind && each->isDefault; });
             usual != all.end())
        made.basedOn = (*usual)->id;
    QString name = tr("New Style");
    const auto isTaken = [&all](const QString& wanted) {
        return std::ranges::any_of(all, [&wanted](const Ref<Style>& each) {
            return QString::fromStdU16String(each->name).compare(wanted, Qt::CaseInsensitive) == 0;
        });
    };
    for (int number = 2; isTaken(name); ++number)
        name = tr("New Style %1").arg(number);
    made.name = name.toStdU16String();
    if (!run([made](const EditContext& now) { return createStyle(now, made); }, list_))
        return;
    showList(document_.styles->styles.back()->id);
    name_->setFocus();
    name_->selectAll();
}

void StylesDialog::remove() {
    const Ref<Style> style = current();
    if (style && run([id = style->id](const EditContext& now) { return deleteStyle(now, id); }, list_)) {
        showList(style->basedOn.value_or(StyleId()));
        list_->setFocus();
    }
}

void StylesDialog::askForFont() {
    if (!takeName())
        return;
    Style style = *current();
    FontDialog dialog(document_, lookOf(document_, style), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    style.run = std::make_shared<const RunProps>(dialog.patch().applied(*style.run));
    changeTo(style, font_);
}

void StylesDialog::askForParagraph() {
    if (!takeName())
        return;
    Style style = *current();
    ParagraphDialog dialog(document_, lookOf(document_, style), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    style.paragraph = std::make_shared<const ParagraphProps>(dialog.applied(*style.paragraph));
    changeTo(style, paragraph_);
}

void StylesDialog::accept() {
    if (takeName())
        FieldDialog::accept();
}

} // namespace de
