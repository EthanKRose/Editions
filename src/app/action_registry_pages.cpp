// The menu Page of the ActionRegistry: headers, footers, breaks and the page setup.
#include "app/action_registry.h"
#include "app/columns_dialog.h"
#include "app/document_session.h"
#include "app/one_step.h"
#include "app/page_canvas.h"
#include "app/page_setup_dialog.h"
#include "core/commands/fields.h"
#include "core/commands/sections.h"

#include <QAction>
#include <QKeySequence>
#include <QString>

#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace de {

namespace {

StoryKind storyKind(const PageArea& area) {
    return area.kind == RegionKind::Footer ? StoryKind::Footer : StoryKind::Header;
}

bool isFirstDifferent(const Document& document, std::size_t section) {
    const std::vector<SectionEnd> sections = sectionsOf(document);
    return section < sections.size() && sections[section].props->differentFirstPage.value_or(false);
}

} // namespace

void ActionRegistry::addPages() {
    const QString page = tr("&Page");
    PageCanvas& canvas = canvas_;
    const auto isEditing = [&canvas] { return canvas.edited().has_value(); };
    const auto canBreak = [this, &canvas] { return !canvas.edited() && !isInTable_; };
    add("pageSetup", page, tr("Page &Setup…"), {QKeySequence(Qt::CTRL | Qt::Key_F9)},
        [this] { askForPages(); });
    add("columns", page, tr("Co&lumns…"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F9)},
        [this] { askForColumns(); });
    add(
        "pageBreak", page, tr("Insert Page &Break"), {QKeySequence(Qt::CTRL | Qt::Key_Return)},
        [&canvas] { canvas.run(insertPageBreak); }, canBreak)
        .startsGroup = true;
    add(
        "columnBreak", page, tr("Insert Col&umn Break"),
        {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Return)}, [&canvas] { canvas.run(insertColumnBreak); },
        canBreak);
    const auto addSectionBreak = [&](const char* id, const QString& text, const QKeySequence& keys,
                                     SectionStart start) {
        add(
            id, page, text, {keys},
            [&canvas, start] {
                canvas.run(
                    [start](const EditContext& context) { return insertSectionBreak(context, start); });
            },
            canBreak);
    };
    addSectionBreak("sectionBreak", tr("Insert S&ection Break, Next Page"), Qt::SHIFT | Qt::Key_F11,
                    SectionStart::NextPage);
    addSectionBreak("sectionBreakContinuous", tr("Insert Section Break, Con&tinuous"),
                    Qt::ALT | Qt::SHIFT | Qt::Key_Return, SectionStart::Continuous);
    addSectionBreak("sectionBreakEven", tr("Insert Section Break, E&ven Page"), Qt::CTRL | Qt::Key_F11,
                    SectionStart::EvenPage);
    addSectionBreak("sectionBreakOdd", tr("Insert Section Break, Odd Pa&ge"),
                    Qt::CTRL | Qt::SHIFT | Qt::Key_F11, SectionStart::OddPage);

    const auto addPart = [&](const char* id, const QString& text, const QString& name,
                             const QKeySequence& keys, RegionKind kind) -> Entry& {
        Entry& entry = add(
            id, page, text, {keys}, [&canvas, kind] { canvas.editHeader(kind); },
            [&canvas, kind] { return !canvas.edited() || canvas.edited()->area.kind != kind; });
        entry.action->setIconText(name); // on the bar
        return entry;
    };
    addPart("editHeader", tr("Edit &Header"), tr("Header"), Qt::CTRL | Qt::SHIFT | Qt::Key_E,
            RegionKind::Header)
        .startsGroup = true;
    addPart("editFooter", tr("Edit &Footer"), tr("Footer"), Qt::CTRL | Qt::SHIFT | Qt::Key_X,
            RegionKind::Footer);

    // The switches. What they change is not in the look of the text.
    const auto document = [this]() -> const Document& { return session_.editor().document(); };
    using IsOn = std::function<bool(const PageArea&)>;
    using ChangeOf = std::function<Command(const PageArea&, bool)>;
    const auto addSwitch = [&](const char* id, const QString& text, const QKeySequence& keys,
                               const IsOn& isOn, const ChangeOf& change) -> Entry& {
        Entry& entry = add(
            id, page, text, {keys},
            [&canvas, isOn, change] {
                const PageArea area = canvas.edited().value_or(EditedPart()).area;
                canvas.changeHeaders(change(area, !isOn(area)));
            },
            isEditing);
        entry.action->setCheckable(true);
        entry.isChecked = [&canvas, isOn](const TextLook& /*look*/) {
            const std::optional<EditedPart>& edited = canvas.edited();
            return edited && isOn(edited->area);
        };
        return entry;
    };
    Entry& first = addSwitch(
        "differentFirstPage", tr("&Different First Page"), Qt::Key_F4,
        [document](const PageArea& area) { return isFirstDifferent(document(), area.section); },
        [](const PageArea& area, bool isOn) -> Command {
            return [section = area.section, isOn](const EditContext& now) {
                return applySectionProps(now,
                                         SectionPropsPatch().set(&SectionProps::differentFirstPage, isOn),
                                         SectionScope::Selected, section);
            };
        });
    first.startsGroup = true;
    first.action->setIconText(tr("First Page Differs"));
    addSwitch(
        "differentEvenPages", tr("Different &Odd and Even Pages"), Qt::SHIFT | Qt::Key_F4,
        [document](const PageArea& /*area*/) { return document().settings->evenAndOddHeaders; },
        [](const PageArea& /*area*/, bool isOn) -> Command {
            return [isOn](const EditContext& now) { return setEvenAndOddHeaders(now, isOn); };
        })
        .action->setIconText(tr("Odd and Even Differ"));
    Entry& same = addSwitch(
        "sameAsBefore", tr("Sa&me as Section Before"), Qt::Key_F5,
        [document](const PageArea& area) {
            return area.section > 0 &&
                   isLinkedToPrevious(document(), area.section, storyKind(area), area.part);
        },
        [](const PageArea& area, bool isOn) -> Command {
            return [area, isOn](const EditContext& now) -> Result<Transaction> {
                if (isOn)
                    return linkHeaderFooter(now, area.section, storyKind(area), area.part);
                Result<HeaderFooterEdit> made =
                    editHeaderFooter(now, area.section, storyKind(area), area.part);
                if (!made.ok())
                    return made.error();
                return std::move(made.value().transaction);
            };
        });
    same.isEnabled = [&canvas] { return canvas.edited() && canvas.edited()->area.section > 0; };
    same.action->setIconText(tr("Same as Before"));

    const auto addField = [&](const char* id, const QString& text, const QString& name,
                              const QKeySequence& keys, FieldKind kind,
                              const char16_t* instruction) -> Entry& {
        Entry& entry = add(id, page, text, {keys}, [&canvas, kind, instruction] {
            canvas.run([&](const EditContext& now) {
                return insertField(now, {.kind = kind, .instruction = instruction, .target = {}}, u"1");
            });
        });
        entry.action->setIconText(name);
        return entry;
    };
    addField("pageNumber", tr("Insert Page &Number"), tr("Page Number"), Qt::Key_F9, FieldKind::Page,
             u" PAGE ")
        .startsGroup = true;
    addField("pageCount", tr("Insert Number of P&ages"), tr("Page Count"), Qt::SHIFT | Qt::Key_F9,
             FieldKind::NumPages, u" NUMPAGES ");
    Entry& leave = add(
        "leaveHeader", page, tr("Ba&ck to the Text"), {QKeySequence(Qt::SHIFT | Qt::Key_F5)},
        [&canvas] { canvas.leaveHeader(); }, isEditing);
    leave.startsGroup = true;
    leave.action->setIconText(tr("Close"));
}

void ActionRegistry::askForPages() {
    canvas_.endComposition();
    const EditContext context = session_.editor().context();
    const std::optional<EditedPart>& edited = canvas_.edited();
    PageSetupDialog dialog(context, edited ? std::optional(edited->area.section) : std::nullopt, &canvas_);
    if (dialog.exec() == QDialog::Accepted)
        canvas_.run([&dialog](const EditContext& now) { return dialog.change(now); },
                    canvas_.caret().affinity);
}

void ActionRegistry::askForColumns() {
    canvas_.endComposition();
    const std::optional<EditedPart>& edited = canvas_.edited();
    ColumnsDialog dialog(session_.editor().context(),
                         edited ? std::optional(edited->area.section) : std::nullopt, &canvas_);
    if (dialog.exec() == QDialog::Accepted)
        canvas_.run([&dialog](const EditContext& now) { return dialog.change(now); },
                    canvas_.caret().affinity);
}

} // namespace de
