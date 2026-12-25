#include "io/docx/field_code.h"
#include "io/docx/property_rules.h"
#include "io/docx/story_reader.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace de {

FieldSpec StoryReader::readSpec(const FieldPlan& plan) {
    FieldSpec spec = specOf(plan.instruction);
    PropElement all(plan.begin, part_, spec.unknown);
    all.leaveChildren();
    all.take("fldCharType");
    all.take("instr");
    spec.locked = all.takeFlag("fldLock").value_or(false);
    all.finish();
    return spec;
}

void StoryReader::startField(const FieldPlan& plan, const Run& look) {
    fields_.push_back({&plan, {}, look, link_});
    if (plan.form == FieldForm::Link) {
        reportAttributes(plan.begin, document_, {"fldCharType", "instr", "dirty", "fldLock"});
        link_ = std::make_shared<const Link>(linkOf(plan.instruction).value_or(Link{}));
    } else {
        fields_.back().outer = std::exchange(content_, {});
        link_ = nullptr; // the field as a whole is in it
    }
}

void StoryReader::finishField() {
    ActiveField active = std::move(fields_.back());
    fields_.pop_back();
    link_ = std::move(active.link);
    if (active.plan->form == FieldForm::Link)
        return;
    Field result;
    result.spec = readSpec(*active.plan);
    result.cached = std::exchange(content_, std::move(active.outer)).take();
    result.props = active.look.props;
    content_.add(std::make_shared<const Field>(std::move(result)), std::move(active.look));
}

void StoryReader::readSimpleField(const XmlElement& element, std::size_t depth) {
    const FieldPlan* const plan = plans_.find(element);
    if (plan == nullptr || plan->form == FieldForm::Pieces) {
        readInlineWrapper(element, depth);
        return;
    }
    checkDepth(depth + 1);
    startField(*plan, lookOf({}));
    for (const XmlElement& child : childrenOf(element))
        readInline(child, depth + 1);
    finishField();
}

// The code of a field is in runs that show nothing, so their look is reported if we do not know all of it.
void StoryReader::reportCode(const XmlElement& part, const RunLook& look) {
    reportLeaf(part, document_, {"fldCharType"});
    reportUnknown(look.props->unknown, document_);
    if (look.change)
        document_.add(LossSeverity::Lost, LossCode::UnknownElement, "w:rPrChange");
}

void StoryReader::addMarker(OpaqueXml xml, MarkerRole role, const FieldPlan& plan, const Run& look) {
    OpaqueInline object;
    object.xml = std::make_shared<const OpaqueXml>(std::move(xml));
    object.role = role;
    if (role != MarkerRole::None) {
        PairId& pair = pairs_[&plan];
        if (pair == PairId{})
            pair = {++document_.lastPair.value};
        object.pair = pair;
    }
    if (role == MarkerRole::None || role == MarkerRole::FieldBegin) // once for each field
        document_.add(LossSeverity::Preserved, LossCode::UnknownElement, plan.begin.name(), here());
    content_.add(std::make_shared<const OpaqueInline>(std::move(object)), look);
}

// What stays together in one object, up to and with the end of the field or up to its separator.
void StoryReader::keepCode(const XmlElement& run, const XmlElement& child) {
    if (code_->runs.empty() || code_->runs.back().run.id() != run.id())
        code_->runs.push_back({run, {}});
    code_->runs.back().children.push_back(child);
}

bool StoryReader::readFieldPart(const XmlElement& run, const XmlElement& child, const RunLook& own) {
    if (code_) {
        const FieldPlan& plan = *code_->plan;
        const bool isWhole = plan.form == FieldForm::Whole;
        const bool isLast = child.id() == (isWhole ? plan.end : plan.separate).id();
        if (!isLast || isWhole)
            keepCode(run, child);
        if (isLast) {
            const std::unique_ptr<KeptCode> kept = std::move(code_);
            addMarker(opaqueOfRuns(kept->runs, part_), isWhole ? MarkerRole::None : MarkerRole::FieldBegin,
                      plan, kept->look);
        }
        if (!isLast || isWhole)
            return true;
    }
    if (child.is(wordUri, "instrText") || child.is(wordUri, "delInstrText")) {
        if (isInCode_)
            reportCode(child, own);
        return isInCode_;
    }
    const FieldPlan* const plan = child.is(wordUri, "fldChar") ? plans_.find(child) : nullptr;
    if (plan == nullptr || plan->form == FieldForm::Pieces)
        return false;
    const bool isBegin = child.id() == plan->begin.id();
    const bool isEnd = child.id() == plan->end.id();
    if (plan->form == FieldForm::Whole || plan->form == FieldForm::Markers) {
        if (isBegin) {
            code_ = std::make_unique<KeptCode>(KeptCode{plan, {}, lookOf(own)});
            keepCode(run, child);
        } else {
            addMarker(opaqueOf(child, part_), isEnd ? MarkerRole::FieldEnd : MarkerRole::FieldSeparate, *plan,
                      lookOf(own));
        }
        return true;
    }
    isInCode_ = isBegin;
    if (isBegin && plan->form != FieldForm::Contents)
        startField(*plan, lookOf(own));
    else if (isEnd && plan->form != FieldForm::Contents)
        finishField();
    // What the model has of the begin of a Field, it has whole.
    if (!isBegin)
        reportCode(child, own);
    else if (plan->form != FieldForm::Field)
        reportUnknown(own.props->unknown, document_);
    return true;
}

Block StoryReader::readFieldBlock(const std::vector<XmlElement>& elements, const FieldPlan& plan, Place place,
                                  const XmlElement& owner) {
    checkDepth(place.depth + 1);
    FieldBlock result;
    result.id = document_.newBlock();
    result.field = std::make_shared<const FieldSpec>(readSpec(plan));
    result.children = BlockList(readBlocks(elements, {place.depth + 1, place.maySectionEnd}, owner));
    return std::make_shared<const FieldBlock>(std::move(result));
}

Position StoryReader::here() const {
    for (const ActiveField& each : fields_)
        if (each.plan->form == FieldForm::Field)
            return {paragraph_, each.outer.size()};
    return {paragraph_, content_.size()};
}

bool StoryReader::isInField() const {
    return std::ranges::any_of(fields_, [](const auto& each) { return each.plan->form == FieldForm::Field; });
}

} // namespace de
