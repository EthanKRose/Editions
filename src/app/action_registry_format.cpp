// The menu Format of the ActionRegistry.
#include "app/action_registry.h"
#include "app/dialog_fields.h"
#include "app/document_session.h"
#include "app/format_choices.h"
#include "app/image_dialog.h"
#include "app/page_canvas.h"
#include "core/commands/format.h"
#include "core/commands/images.h"
#include "core/commands/list.h"

#include <QAction>
#include <QActionGroup>
#include <QKeySequence>
#include <QLocale>
#include <QMenu>

#include <optional>
#include <utility>

namespace de {

namespace {

QKeySequence withShift(Qt::Key key) { return {Qt::CTRL | Qt::SHIFT | key}; }

} // namespace

QMenu* ActionRegistry::addMenu(const char* id, const QString& in, const QString& text,
                               const QKeySequence& keys) {
    auto* menu = new QMenu(&canvas_);
    menu->setToolTipsVisible(false);
    QString name = text;
    menu->setAccessibleName(name.remove(QChar('&')));
    add(id, in, text, {keys}, [this, menu] {
        const QRect caret = canvas_.inputMethodQuery(Qt::ImCursorRectangle).toRect();
        menu->popup(canvas_.viewport()->mapToGlobal(caret.bottomLeft()));
    }).action->setMenu(menu);
    return menu;
}

QAction* ActionRegistry::addChoice(QMenu* menu, const QString& text,
                                   std::function<bool(const TextLook&)> isChecked,
                                   const std::function<void()>& run) {
    QAction* choice = menu->addAction(text, this, run);
    choice->setCheckable(true);
    choices_.push_back({choice, std::move(isChecked)});
    return choice;
}

void ActionRegistry::addText() {
    const QString format = tr("F&ormat");
    PageCanvas& canvas = canvas_;
    // A switch for the selected text, or at a caret for what is typed next.
    const auto addLook = [&](const char* id, const QString& text, QKeySequence::StandardKey key,
                             bool SelectionLook::* isOn, RunPropsPatch (*patchTo)(bool),
                             std::function<bool(const TextLook&)> isChecked) {
        Entry& entry = add(id, format, text, QKeySequence::keyBindings(key), [&canvas, isOn, patchTo] {
            canvas.run(
                [&](const EditContext& context) {
                    return applyRunProps(context, patchTo(!(lookOf(context).*isOn)));
                },
                canvas.caret().affinity);
        });
        entry.action->setCheckable(true);
        entry.isChecked = std::move(isChecked);
    };
    addLook("bold", tr("&Bold"), QKeySequence::Bold, &SelectionLook::bold, boldPatch,
            [](const TextLook& look) { return look.text.bold == true; });
    addLook("italic", tr("&Italic"), QKeySequence::Italic, &SelectionLook::italic, italicPatch,
            [](const TextLook& look) { return look.text.italic == true; });
    addLook(
        "underline", tr("&Underline"), QKeySequence::Underline, &SelectionLook::underline,
        [](bool isOn) {
            return RunPropsPatch().set(&RunProps::underline,
                                       {isOn ? UnderlineStyle::Single : UnderlineStyle::None, {}});
        },
        [](const TextLook& look) { return look.isUnderlined; });

    const auto apply = [&canvas](const RunPropsPatch& patch) {
        canvas.run([&patch](const EditContext& context) { return applyRunProps(context, patch); },
                   canvas.caret().affinity);
    };
    QMenu* colors = addMenu("textColor", format, tr("Text &Color"), withShift(Qt::Key_K));
    for (const auto& [name, color] : namedColors())
        addChoice(
            colors, name, [color](const TextLook& look) { return look.text.color == color; },
            [apply, color] { apply(RunPropsPatch().set(&RunProps::color, color)); })
            ->setIcon(swatch(toQColor(color)));
    colors->addSeparator();
    colors->addAction(tr("More Colors…"), this, [this, apply] {
        canvas_.holdPictures([&] {
            if (const std::optional<Color> color = pickColor(look().text.color.value_or(Color{}), &canvas_))
                apply(RunPropsPatch().set(&RunProps::color, *color));
        });
    });
    QMenu* highlights = addMenu("highlight", format, tr("&Highlight"), withShift(Qt::Key_Y));
    for (const auto& [name, highlight] : namedHighlights())
        addChoice(
            highlights, name, [highlight](const TextLook& look) { return look.text.highlight == highlight; },
            [apply, highlight] { apply(RunPropsPatch().set(&RunProps::highlight, highlight)); })
            ->setIcon(swatch(highlightColor(highlight)));

    Entry& copy = add("copyFormat", format, tr("Copy For&matting"), {withShift(Qt::Key_C)},
                      [&canvas] { canvas.pickFormat(false); });
    copy.startsGroup = true;
    copy.action->setCheckable(true);
    copy.isChecked = [&canvas](const TextLook& /*look*/) { return canvas.isPainting(); };
    add(
        "pasteFormat", format, tr("&Paste Formatting"), {withShift(Qt::Key_F)},
        [&canvas] { canvas.paintFormat(); }, [&canvas] { return canvas.hasFormat(); });
    add("clearFormat", format, tr("Clear Forma&tting"), {withShift(Qt::Key_N)},
        [&canvas] { canvas.run(clearFormat, canvas.caret().affinity); });
}

void ActionRegistry::addParagraphs() {
    const QString format = tr("F&ormat");
    PageCanvas& canvas = canvas_;
    const auto addSwitch = [&](const char* id, const QString& text, const QKeySequence& keys,
                               const PageCanvas::Command& command,
                               std::function<bool(const TextLook&)> isChecked) -> Entry& {
        Entry& entry = add(id, format, text, {keys},
                           [&canvas, command] { canvas.run(command, canvas.caret().affinity); });
        entry.action->setCheckable(true);
        entry.isChecked = std::move(isChecked);
        return entry;
    };
    const auto addSide = [&](const char* id, const QString& text, Qt::Key key, PageSide side) -> Entry& {
        return addSwitch(
            id, text, Qt::CTRL | key, [side](const EditContext& context) { return alignTo(context, side); },
            [side](const TextLook& look) {
                const std::optional<bool> isRightToLeft = look.paragraph.rightToLeft;
                const bool isEnd = (side == PageSide::Right) != isRightToLeft.value_or(false);
                return isRightToLeft &&
                       look.paragraph.alignment == (isEnd ? Alignment::End : Alignment::Start);
            });
    };
    const auto addOther = [&](const char* id, const QString& text, Qt::Key key, Alignment alignment) {
        addSwitch(
            id, text, Qt::CTRL | key,
            [alignment](const EditContext& context) {
                return applyParagraphProps(context,
                                           ParagraphPropsPatch().set(&ParagraphProps::alignment, alignment));
            },
            [alignment](const TextLook& look) { return look.paragraph.alignment == alignment; });
    };
    addSide("alignLeft", tr("Align &Left"), Qt::Key_L, PageSide::Left).startsGroup = true;
    addOther("alignCenter", tr("Align C&enter"), Qt::Key_E, Alignment::Center);
    addSide("alignRight", tr("Align &Right"), Qt::Key_R, PageSide::Right);
    addOther("justify", tr("&Justify"), Qt::Key_J, Alignment::Justify);

    QMenu* spacings = addMenu("lineSpacing", format, tr("Line &Spacing"), withShift(Qt::Key_D));
    for (const auto& [name, spacing] : namedSpacings())
        addChoice(
            spacings, name, [spacing](const TextLook& look) { return look.paragraph.lineSpacing == spacing; },
            [&canvas, spacing] {
                canvas.run(
                    [&spacing](const EditContext& context) {
                        return applyParagraphProps(
                            context, ParagraphPropsPatch().set(&ParagraphProps::lineSpacing, spacing));
                    },
                    canvas.caret().affinity);
            });

    // A second time takes the paragraphs out of the list.
    const auto addList = [&](const char* id, const QString& text, Qt::Key key, ListKind kind) -> Entry& {
        return addSwitch(
            id, text, withShift(key),
            [kind](const EditContext& context) -> Result<Transaction> {
                if (textLookOf(context).list == kind)
                    return setList(context, NumId{});
                return startList(context, kind);
            },
            [kind](const TextLook& look) { return look.list == kind; });
    };
    addList("bulletList", tr("Bulleted List"), Qt::Key_L, ListKind::Bulleted).startsGroup = true;
    addList("numberedList", tr("&Numbered List"), Qt::Key_O, ListKind::Numbered);
    addList("multilevelList", tr("Multile&vel List"), Qt::Key_J, ListKind::Multilevel);
    const auto addIndent = [&](const char* id, const QString& text, const QKeySequence& keys, int by) {
        add(id, format, text, {keys}, [&canvas, by] {
            canvas.run([by](const EditContext& context) { return changeIndent(context, by); },
                       canvas.caret().affinity);
        });
    };
#ifdef Q_OS_MACOS // where the other keys would minimize the window
    addIndent("indentMore", tr("Increase In&dent"), Qt::CTRL | Qt::Key_BracketRight, 1);
    addIndent("indentLess", tr("Decrease Indent"), Qt::CTRL | Qt::Key_BracketLeft, -1);
#else
    addIndent("indentMore", tr("Increase In&dent"), Qt::CTRL | Qt::Key_M, 1);
    addIndent("indentLess", tr("Decrease Indent"), withShift(Qt::Key_M), -1);
#endif
}

void ActionRegistry::addPictures() {
    const auto selected = [this] {
        const Editor& editor = session_.editor();
        return canvas_.isComposing() ? std::nullopt : selectedImage(editor.document(), editor.selection());
    };
    Entry& image = add(
        "image", tr("F&ormat"), tr("Ima&ge…"), {QKeySequence(Qt::ALT | Qt::Key_Return)},
        [this, selected] {
            const std::optional<SelectedImage> old = selected();
            if (!old)
                return;
            ImageDialog dialog(old->image->width, old->image->height,
                               QString::fromStdU16String(old->image->altText), QLocale::system(), &canvas_,
                               old->image->layout);
            if (dialog.exec() != QDialog::Accepted)
                return;
            canvas_.run([&dialog, now = canvas_.pictureOffset()](
                            const EditContext& context) { return dialog.change(context, now); },
                        canvas_.caret().affinity);
        },
        [selected] { return selected().has_value(); });
    image.startsGroup = true;
    // Not inside the event of the mouse, which the dialog would hold up.
    connect(&canvas_, &PageCanvas::pictureActivated, image.action, &QAction::trigger, Qt::QueuedConnection);

    // Tight and through are not offered: they look as square does. A file that has them keeps them.
    const QString format = tr("F&ormat");
    QMenu* wraps = addMenu("wrapText", format, tr("Wrap Te&xt"), Qt::SHIFT | Qt::Key_F6);
    entries_.back().whyNot = [this, selected] {
        // One that is not in the line can always be put there.
        if (const std::optional<SelectedImage> now = selected(); now && now->image->layout)
            return QString();
        const Result<Transaction> made = wrapImage(session_.editor().context(), WrapMode::Square);
        return made.ok() ? QString() : sentence(made.error().message);
    };
    const auto addWrap = [&](const QString& text, std::optional<WrapMode> mode) {
        addChoice(
            wraps, text,
            [selected, mode](const TextLook& /*look*/) {
                const std::optional<SelectedImage> now = selected();
                if (!now)
                    return false;
                return now->image->layout ? mode == now->image->layout->wrap : !mode;
            },
            [this, mode] {
                canvas_.run([mode, now = canvas_.pictureOffset()](const EditContext& context) {
                    return mode ? wrapImage(context, *mode, now) : setImageLayout(context, {});
                });
            });
    };
    addWrap(tr("In &Line with Text"), {});
    addWrap(tr("&Square"), WrapMode::Square);
    addWrap(tr("&Top and Bottom"), WrapMode::TopAndBottom);
    addWrap(tr("&Behind Text"), WrapMode::Behind);
    addWrap(tr("In &Front of Text"), WrapMode::InFront);

    QMenu* order = addMenu("order", format, tr("&Order"), Qt::CTRL | Qt::SHIFT | Qt::Key_F5);
    entries_.back().whyNot = [this] {
        const EditContext context = session_.editor().context();
        const Result<Transaction> front = orderImage(context, StackMove::ToFront);
        if (!front.ok())
            return sentence(front.error().message);
        const Result<Transaction> back = orderImage(context, StackMove::ToBack);
        return front.value().steps.empty() && back.value().steps.empty()
                   ? tr("No other picture is in front of it or behind it.")
                   : QString();
    };
    for (const auto& [text, to] : {std::pair{tr("Send to Bac&k"), StackMove::ToBack},
                                   std::pair{tr("Send &Backward"), StackMove::Backward},
                                   std::pair{tr("Bring &Forward"), StackMove::Forward},
                                   std::pair{tr("Bring to F&ront"), StackMove::ToFront}})
        order->addAction(text, this, [this, move = to] {
            canvas_.run([move](const EditContext& context) { return orderImage(context, move); });
        });
}

} // namespace de
