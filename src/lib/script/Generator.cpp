//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Generator.hpp"
#include "script/Bytes.hpp"
#include "script/Operators.hpp"
#include "script/Token.hpp"
using namespace fbide::script;

Generator::Generator(Program& program)
: m_program(program) {}

auto Generator::generate() -> Bytecode {
    m_procedures.emplace(&m_program.main, 0);
    for (const auto& procedure : m_program.procedures) {
        m_procedures.emplace(procedure.get(), m_procedures.size());
    }
    m_bytecode.procedures.push_back(generate(m_program.main));
    m_isMain = false;
    for (const auto& procedure : m_program.procedures) {
        m_bytecode.procedures.push_back(generate(*procedure));
        if (!procedure->entryPoint.empty()) {
            EntryPoint entryPoint { .name = procedure->entryPoint, .procedure = m_procedures.at(procedure.get()) };
            std::ranges::transform(procedure->signature.parameters, std::back_inserter(entryPoint.isByRef), &Parameter::isByRef);
            m_bytecode.entryPoints.push_back(std::move(entryPoint));
        }
    }
    m_bytecode.recordTypes = std::move(m_program.types);
    return std::move(m_bytecode);
}

auto Generator::generate(const Procedure& procedure) -> CompiledProcedure {
    m_code = { .name = procedure.name, .instructions = {}, .positions = {}, .isFunction = procedure.isFunction };
    m_position = procedure.position;
    m_locations.clear();
    m_start = 0;
    for (std::size_t slot = 0; slot < procedure.slots.size(); slot++) {
        const auto isReference = slot < procedure.signature.parameters.size() && procedure.signature.parameters[slot].isByRef;
        m_locations.push_back({ .isReference = isReference, .index = static_cast<std::uint32_t>(isReference ? m_code.references++ : m_code.slots++) });
    }
    m_code.values = procedure.signature.parameters.size() - m_code.references;

    const auto setDefault = [&](const std::size_t slot) {
        emit(Opcode::PushDefault, m_position, addType(procedure.slots[slot]));
        emit(Opcode::StoreLocal, m_position, m_locations[slot].index);
    };
    const auto parameters = procedure.signature.parameters.size();
    if (!procedure.targets.empty()) {
        // A jump can go past the declaration of a variable.
        for (auto slot = parameters; slot < procedure.slots.size(); slot++) {
            setDefault(slot);
        }
    } else if (procedure.isFunction) {
        setDefault(parameters);
    }
    if (m_isMain) {
        // A procedure can use these before the program gets to their `Dim`.
        for (const auto& statement : procedure.body) {
            if (const auto* dim = std::get_if<DimStatement>(&statement->node); dim != nullptr && dim->isShared) {
                for (const auto& variable : dim->variables) {
                    setDefault(variable.slot);
                }
            }
        }
        generateNamespaces(procedure.body);
    }
    generate(procedure.body);
    if (m_isMain) {
        emit(Opcode::Finish, m_position);
    } else {
        emit(Opcode::Return, m_position);
    }
    for (const auto& [instruction, label] : m_labelUses) {
        m_code.instructions[instruction].a = static_cast<std::uint32_t>(m_labels.at(label));
    }
    m_code.depth = std::max(m_code.depth, here() - m_start);
    m_labels.clear();
    m_labelUses.clear();
    return std::move(m_code);
}

// ---------------------------------------------------------------------------
// Instructions
// ---------------------------------------------------------------------------

auto Generator::emit(const Opcode opcode, const Position position, const std::size_t a, const std::size_t b) -> std::size_t {
    m_code.instructions.push_back({ .opcode = opcode, .a = static_cast<std::uint32_t>(a), .b = static_cast<std::uint32_t>(b) });
    m_code.positions.push_back(position);
    return m_code.instructions.size() - 1;
}

void Generator::emitConstant(Value value, const Position position) {
    if (value.is<std::int64_t>() && std::in_range<std::int32_t>(value.as<std::int64_t>())) {
        emit(Opcode::PushInteger, position, std::bit_cast<std::uint32_t>(static_cast<std::int32_t>(value.as<std::int64_t>())));
        return;
    }
    ByteWriter writer;
    writer.value(value);
    const auto [it, isNew] = m_constants.try_emplace(writer.bytes(), m_bytecode.constants.size());
    if (isNew) {
        m_bytecode.constants.push_back(std::move(value));
    }
    emit(Opcode::PushConstant, position, it->second);
}

void Generator::emitConvert(const BaseType from, const BaseType to, const Position position) {
    if (from == BaseType::Integer && to == BaseType::Boolean) {
        emit(Opcode::IntegerToBoolean, position);
    } else if (from == BaseType::Integer && to == BaseType::Double) {
        emit(Opcode::IntegerToDouble, position);
    } else if (from != to) {
        emit(Opcode::Convert, position, static_cast<std::size_t>(to));
    }
}

void Generator::emitBinary(const BinaryOperator op, const BaseType operand, const Position position) {
    const auto number = static_cast<std::size_t>(op);
    if (operand == BaseType::Double) {
        emit(isComparison(op) ? Opcode::CompareDouble : Opcode::BinaryDouble, position, number);
    } else if (operand != BaseType::Integer) {
        emit(Opcode::Binary, position, number);
    } else if (op == BinaryOperator::Add) {
        emit(Opcode::AddInteger, position);
    } else if (op == BinaryOperator::Subtract) {
        emit(Opcode::SubtractInteger, position);
    } else if (op == BinaryOperator::Multiply) {
        emit(Opcode::MultiplyInteger, position);
    } else {
        emit(isComparison(op) ? Opcode::CompareInteger : Opcode::BinaryInteger, position, number);
    }
}

void Generator::land(const std::size_t jump) {
    m_code.instructions[jump].a = static_cast<std::uint32_t>(here());
}

void Generator::land(const std::vector<std::size_t>& jumps) {
    for (const auto jump : jumps) {
        land(jump);
    }
}

auto Generator::addSlots(const std::size_t count) -> std::size_t {
    return std::exchange(m_code.slots, m_code.slots + count);
}

auto Generator::addType(const Type& type) -> std::size_t {
    auto& types = m_bytecode.types;
    const auto it = std::ranges::find(types, type);
    if (it != types.end()) {
        return static_cast<std::size_t>(std::distance(types.begin(), it));
    }
    types.push_back(type);
    return types.size() - 1;
}

template<typename T>
auto Generator::addHostName(std::vector<const T*>& list, const T* item) -> std::size_t {
    const auto [it, isNew] = m_hostNames.try_emplace(item, list.size());
    if (isNew) {
        list.push_back(item);
    }
    return it->second;
}

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------

void Generator::generateNamespaces(const Block& block) {
    for (const auto& statement : block) {
        const auto* space = std::get_if<NamespaceStatement>(&statement->node);
        if (space == nullptr) {
            continue;
        }
        for (const auto& child : space->body) {
            if (const auto* dim = std::get_if<DimStatement>(&child->node)) {
                m_position = child->position;
                generate(*dim);
            }
        }
        generateNamespaces(space->body);
    }
}

void Generator::generate(const Block& block) {
    for (const auto& statement : block) {
        // A statement leaves nothing on the stack, and an instruction adds at most one value.
        m_code.depth = std::max(m_code.depth, here() - std::exchange(m_start, here()));
        m_position = statement->position;
        std::visit([&](const auto& node) { generate(node); }, statement->node);
    }
}

void Generator::generate(const DimStatement& statement) {
    for (const auto& variable : statement.variables) {
        if (variable.value != nullptr) {
            generate(*variable.value);
        } else if (variable.list || (variable.bounds && variable.bounds->upper != nullptr)) {
            generateArray(variable);
        } else {
            emit(Opcode::PushDefault, variable.position, addType(variable.type));
        }
        emit(Opcode::StoreLocal, variable.position, m_locations[variable.slot].index);
    }
}

void Generator::generateArray(const VariableDeclaration& variable) {
    const auto position = variable.position;
    const auto count = variable.list ? variable.list->size() : 0;
    const Bounds missing;
    const auto& bounds = variable.bounds ? *variable.bounds : missing;
    generateOr(bounds.lower, 0, position);
    generateOr(bounds.upper, static_cast<std::int64_t>(count) - 1, position);
    emit(Opcode::MakeArray, position, addType(variable.type.element()), count);
    for (std::size_t index = 0; index < count; index++) {
        generate(*(*variable.list)[index]);
        emit(Opcode::SetItem, position, index);
    }
}

void Generator::generate(const AssignStatement& statement) {
    const auto& target = *statement.target;
    if (const auto* call = target.as<HostCallExpression>()) {
        generateHostCall(target, *call, true); // `Mid(...) = value`
    } else if (statement.op) {
        generateChange(statement);
    } else {
        // FreeBASIC calculates the value before an index in the target.
        generate(*statement.value);
        store(target);
    }
}

void Generator::generateChange(const AssignStatement& statement) {
    const auto& target = *statement.target;
    const auto position = target.position;
    const auto combine = [&] {
        emitBinary(*statement.op, statement.operand, position);
        emitConvert(statement.operand, target.type.base, position);
    };
    const auto isText = target.type.base == BaseType::String;
    const auto isHost = target.as<HostVariableExpression>() != nullptr;
    if (isHost || (asSlot(target) != nullptr && !isText)) {
        // The value first, as it can change the target.
        const auto isLater = isPure(*statement.value);
        if (!isLater) {
            generate(*statement.value);
        }
        generate(target);
        emitConvert(target.type.base, statement.operand, position);
        if (isLater) {
            generate(*statement.value);
        } else {
            emit(Opcode::Swap, position);
        }
        combine();
        store(target);
        return;
    }

    const auto path = generatePath(target);
    generate(*statement.value);
    go(target, path, true, 1);
    if (isText) {
        emit(Opcode::AppendPlace, position, path.indexes);
        return;
    }
    emit(Opcode::PeekPlace, position);
    emitConvert(target.type.base, statement.operand, position);
    emit(Opcode::Swap, position);
    combine();
    emit(Opcode::UpdatePlace, position, path.indexes);
}

void Generator::generate(const CallStatement& statement) {
    const auto& expression = *statement.call;
    if (const auto* host = expression.as<HostCallExpression>()) {
        generateHostCall(expression, *host, true);
        return;
    }
    generate(expression);
    if (expression.as<CallExpression>()->procedure->isFunction) {
        emit(Opcode::Pop, expression.position);
    }
}

void Generator::generate(const IfStatement& statement) {
    std::vector<std::size_t> ends;
    for (const auto& branch : statement.branches) {
        const auto next = this->branch(*branch.condition, false);
        generate(branch.body);
        if (&branch != &statement.branches.back() || !statement.otherwise.empty()) {
            ends.push_back(emit(Opcode::Jump, m_position));
        }
        land(next);
    }
    generate(statement.otherwise);
    land(ends);
}

void Generator::generate(const SelectStatement& statement) {
    generate(*statement.value);
    emit(Opcode::StoreLocal, m_position, m_locations[statement.slot].index);

    std::vector<std::vector<std::size_t>> matches;
    for (const auto& branch : statement.cases) {
        auto& jumps = matches.emplace_back();
        for (const auto& condition : branch.conditions) {
            std::ranges::copy(this->branch(*condition, true), std::back_inserter(jumps));
        }
    }
    m_exits.push_back({ .target = JumpTarget::Select });
    generate(statement.otherwise);
    for (std::size_t index = 0; index < statement.cases.size(); index++) {
        m_exits.back().exits.push_back(emit(Opcode::Jump, m_position));
        land(matches[index]);
        generate(statement.cases[index].body);
    }
    land(m_exits.back().exits);
    m_exits.pop_back();
}

auto Generator::generateLoop(const Block& body, const JumpTarget target) -> Exits {
    m_exits.push_back({ .target = target });
    generate(body);
    auto exits = std::move(m_exits.back());
    m_exits.pop_back();
    return exits;
}

void Generator::generate(const ForStatement& statement) {
    const auto position = statement.position;
    const auto& variable = *statement.variable;
    const auto limit = addSlots(2);
    generate(*statement.start);
    store(variable);
    generate(*statement.limit);
    emit(Opcode::StoreLocal, position, limit);
    generateOr(statement.step, variable.type.base == BaseType::Double ? Value { 1.0 } : Value { 1 }, position);
    emit(Opcode::StoreLocal, position, limit + 1);

    generate(variable);
    emit(Opcode::ForTest, position, 0, limit);
    const auto skip = emit(Opcode::JumpIfFalse, position);
    const auto body = here();
    const auto exits = generateLoop(statement.body, JumpTarget::For);
    land(exits.continues);
    const auto* counter = asSlot(variable);
    const auto isLocal = counter != nullptr && (m_isMain || !counter->isShared);
    if (const ForSlots slots { .counter = isLocal ? locate(*counter).index : 0, .limit = limit }; isLocal && variable.type.base == BaseType::Integer && std::max(slots.counter, slots.limit) <= ForSlots::kMost) {
        emit(Opcode::ForNext, position, body, slots.operand());
    } else {
        generate(variable);
        emit(Opcode::ForStep, position, 0, limit);
        store(variable);
        emit(Opcode::JumpIfTrue, position, body);
    }
    land(skip);
    land(exits.exits);
}

void Generator::generate(const LoopStatement& statement) {
    const auto position = m_position;
    const auto start = here();
    std::vector<std::size_t> skip;
    if (statement.before) {
        skip = branch(*statement.before->expression, statement.before->isUntil);
    }
    const auto exits = generateLoop(statement.body, statement.isWhile ? JumpTarget::While : JumpTarget::Do);
    land(exits.continues);
    if (statement.after) {
        for (const auto jump : branch(*statement.after->expression, !statement.after->isUntil)) {
            m_code.instructions[jump].a = static_cast<std::uint32_t>(start);
        }
    } else {
        emit(Opcode::Jump, position, start);
    }
    land(skip);
    land(exits.exits);
}

void Generator::generate(const JumpStatement& statement) {
    const auto jump = emit(Opcode::Jump, m_position);
    for (auto& exits : m_exits | std::views::reverse) {
        if (exits.target == statement.target) {
            (statement.isContinue ? exits.continues : exits.exits).push_back(jump);
            return;
        }
    }
}

void Generator::generate(const LabelStatement& statement) {
    if (statement.isLabel) {
        m_labels.emplace(toLower(statement.name), here());
    } else {
        generate(statement.call);
    }
}

void Generator::generate(const GotoStatement& statement) {
    addLabelUse(emit(Opcode::Jump, m_position), statement.label);
}

void Generator::generate(const OnErrorStatement& statement) {
    const auto handler = emit(statement.label.empty() ? Opcode::ClearHandler : Opcode::SetHandler, m_position, 0, statement.isLocal ? 1 : 0);
    if (!statement.label.empty()) {
        addLabelUse(handler, statement.label);
    }
}

void Generator::addLabelUse(const std::size_t instruction, const std::string& label) {
    m_labelUses.emplace_back(instruction, toLower(label));
}

void Generator::generate(const ReturnStatement& statement) {
    const auto isEnd = statement.form != ReturnStatement::Form::SetResult;
    if (statement.value != nullptr) {
        if (const auto* variable = asSlot(*statement.value); isEnd && variable != nullptr && !variable->isShared) {
            emit(Opcode::TakeLocal, statement.value->position, locate(*variable).index);
        } else {
            generate(*statement.value);
        }
        emit(Opcode::StoreLocal, m_position, m_code.values);
    }
    if (isEnd) {
        emit(Opcode::Return, m_position);
    }
}

void Generator::generate(const PrintStatement& statement) {
    using enum PrintStatement::Separator;
    auto separator = None;
    for (const auto& item : statement.items) {
        if (item.value != nullptr) {
            generate(*item.value);
            emit(statement.isWrite ? Opcode::WriteValue : Opcode::PrintValue, item.value->position);
        }
        separator = item.separator;
        if (separator == Comma) {
            emit(statement.isWrite ? Opcode::WriteComma : Opcode::PrintColumn, m_position);
        }
    }
    if (separator == None) {
        emit(Opcode::PrintLine, m_position);
    }
}

void Generator::generate(const FileStatement& statement) {
    if (statement.number != nullptr) {
        generate(*statement.number);
        emit(Opcode::StoreLocal, m_position, m_locations[statement.slot].index);
    }
    for (const auto& call : statement.calls) {
        generateHostCall(*call, *call->as<HostCallExpression>(), true);
    }
}

void Generator::generate(const ReDimStatement& statement) {
    for (const auto& item : statement.items) {
        const auto position = item.array->position;
        refer(*item.array);
        generateOr(item.bounds.lower, 0, position);
        generate(*item.bounds.upper);
        emit(Opcode::ReDimReference, position, statement.isPreserve ? 1 : 0);
    }
}

void Generator::generate(const EraseStatement& statement) {
    for (const auto& array : statement.arrays) {
        if (const auto* entry = array->as<ElementExpression>(); entry != nullptr && entry->array->type.isDictionary()) {
            refer(*entry->array);
            generate(*entry->index);
            emit(Opcode::EraseEntry, array->position);
        } else {
            refer(*array);
            emit(Opcode::EraseReference, array->position);
        }
    }
}

void Generator::generate(const SwapStatement& statement) {
    referArgument(*statement.left);
    referArgument(*statement.right);
    emit(Opcode::SwapReferences, m_position);
}

void Generator::generate(const EndStatement& statement) {
    generateOr(statement.code, 0, m_position);
    emit(Opcode::End, statement.code != nullptr ? statement.code->position : m_position);
}

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------

void Generator::generate(const Expression& expression) {
    std::visit([&](const auto& node) { generate(expression, node); }, expression.node);
}

void Generator::generateOr(const ExpressionPtr& expression, Value missing, const Position position) {
    if (expression != nullptr) {
        generate(*expression);
    } else {
        emitConstant(std::move(missing), position);
    }
}

void Generator::generate(const Expression& expression, const LiteralExpression& node) {
    emitConstant(node.value, expression.position);
}

void Generator::generate(const Expression& expression, const UnaryExpression& node) {
    generate(*node.operand);
    emit(Opcode::Unary, expression.position, static_cast<std::size_t>(node.op));
}

void Generator::generate(const Expression& expression, const BinaryExpression& node) {
    generate(*node.left);
    if (node.op == BinaryOperator::AndAlso || node.op == BinaryOperator::OrElse) {
        const auto isAnd = node.op == BinaryOperator::AndAlso;
        const auto skip = emit(isAnd ? Opcode::JumpIfFalse : Opcode::JumpIfTrue, expression.position);
        generate(*node.right);
        const auto end = emit(Opcode::Jump, expression.position);
        land(skip);
        emitConstant(!isAnd, expression.position);
        land(end);
        return;
    }
    generate(*node.right);
    emitBinary(node.op, node.left->type.base, expression.position);
}

auto Generator::branch(const Expression& condition, const bool when) -> std::vector<std::size_t> {
    using enum BinaryOperator;
    const auto position = condition.position;
    if (const auto* convert = condition.as<ConvertExpression>(); convert != nullptr && convert->operand->type.base == BaseType::Integer) {
        // The number that a comparison or `AndAlso` gives isn't needed.
        if (const auto* binary = convert->operand->as<BinaryExpression>(); binary != nullptr && (isComparison(binary->op) || binary->op == AndAlso || binary->op == OrElse)) {
            return branch(*convert->operand, when);
        }
    }
    if (const auto* unary = condition.as<UnaryExpression>(); unary != nullptr && unary->op == UnaryOperator::Not && condition.type.base == BaseType::Boolean) {
        return branch(*unary->operand, !when);
    }

    const auto* binary = condition.as<BinaryExpression>();
    if (binary != nullptr && (binary->op == AndAlso || binary->op == OrElse)) {
        const auto decides = binary->op == OrElse; // What the left side is when the right one doesn't matter.
        auto early = branch(*binary->left, decides);
        auto jumps = branch(*binary->right, when);
        if (when == decides) {
            std::ranges::copy(early, std::back_inserter(jumps));
        } else {
            land(early);
        }
        return jumps;
    }
    if (const auto operand = binary == nullptr ? BaseType::None : binary->left->type.base; operand == BaseType::Integer || operand == BaseType::Double) {
        if (isComparison(binary->op)) {
            generate(*binary->left);
            generate(*binary->right);
            if (operand == BaseType::Double) {
                return { emit(when ? Opcode::JumpIfDouble : Opcode::JumpUnlessDouble, position, 0, static_cast<std::size_t>(binary->op)) };
            }
            return { emit(Opcode::JumpIfInteger, position, 0, static_cast<std::size_t>(when ? binary->op : oppositeOf(binary->op))) };
        }
    }
    generate(condition);
    emitConvert(condition.type.base, BaseType::Boolean, position);
    return { emit(when ? Opcode::JumpIfTrue : Opcode::JumpIfFalse, position) };
}

auto Generator::isPure(const Expression& expression) -> bool {
    if (const auto* binary = expression.as<BinaryExpression>()) {
        return isPure(*binary->left) && isPure(*binary->right);
    }
    if (const auto* convert = expression.as<ConvertExpression>()) {
        return isPure(*convert->operand);
    }
    if (const auto* element = expression.as<ElementExpression>()) {
        return isPure(*element->array) && isPure(*element->index);
    }
    if (const auto* field = expression.as<FieldExpression>()) {
        return isPure(*field->record);
    }
    return expression.as<LiteralExpression>() != nullptr || expression.as<VariableExpression>() != nullptr;
}

// ---------------------------------------------------------------------------
// Places
// ---------------------------------------------------------------------------

auto Generator::generatePath(const Expression& expression) -> Path {
    if (const auto* element = expression.as<ElementExpression>()) {
        auto path = generatePath(*element->array);
        generate(*element->index);
        path.indexes++;
        return path;
    }
    if (const auto* field = expression.as<FieldExpression>()) {
        return generatePath(*field->record);
    }
    if (expression.as<VariableExpression>() != nullptr) {
        return {};
    }
    const Path path { .slot = addSlots(1) };
    generate(expression);
    emit(Opcode::StoreLocal, expression.position, path.slot);
    return path;
}

void Generator::go(const Expression& expression, const Path& path, const bool isChange, const std::size_t above) {
    const std::size_t change = isChange ? 1 : 0;
    const auto position = expression.position;
    if (const auto* element = expression.as<ElementExpression>()) {
        go(*element->array, path, isChange, above + 1);
        emit(element->array->type.isDictionary() ? Opcode::PlaceEntry : Opcode::PlaceElement, position, above, change);
    } else if (const auto* field = expression.as<FieldExpression>()) {
        go(*field->record, path, isChange, above);
        emit(Opcode::PlaceField, position, field->field, change);
    } else if (const auto* variable = expression.as<VariableExpression>()) {
        const auto location = locate(*variable);
        const auto opcode = variable->isShared ? Opcode::PlaceShared : Opcode::PlaceLocal;
        emit(location.isReference ? Opcode::PlaceParameter : opcode, position, location.index, change);
    } else {
        emit(Opcode::PlaceLocal, position, path.slot, change);
    }
}

auto Generator::asArraySlot(const Expression& expression) const -> const VariableExpression* {
    const auto* element = expression.as<ElementExpression>();
    return element != nullptr && element->array->type.isArray() ? asSlot(*element->array) : nullptr;
}

void Generator::generate(const Expression& expression, const IIfExpression& node) {
    const auto otherwise = branch(*node.condition, false);
    generate(*node.whenTrue);
    const auto end = emit(Opcode::Jump, expression.position);
    land(otherwise);
    generate(*node.whenFalse);
    land(end);
}

void Generator::generate(const Expression& /* expression */, const BoundExpression& node) {
    const auto path = generatePath(*node.array);
    go(*node.array, path, false);
    emit(Opcode::BoundOfPlace, node.array->position, path.indexes, node.isUpper ? 1 : 0);
}

void Generator::generate(const Expression& expression, const ConvertExpression& node) {
    generate(*node.operand);
    emitConvert(node.operand->type.base, expression.type.base, expression.position);
}

void Generator::generate(const Expression& expression, const VariableExpression& node) {
    if (const auto location = locate(node); !location.isReference) {
        emit(node.isShared ? Opcode::LoadShared : Opcode::LoadLocal, expression.position, location.index);
    } else {
        generatePart(expression);
    }
}

void Generator::generate(const Expression& expression, const ElementExpression& node) {
    if (const auto* array = asArraySlot(expression)) {
        generate(*node.index);
        emit(Opcode::LoadElement, expression.position, locate(*array).index, array->isShared ? 1 : 0);
    } else {
        generatePart(expression);
    }
}

void Generator::generatePart(const Expression& expression) {
    const auto path = generatePath(expression);
    go(expression, path, false);
    emit(Opcode::LoadPlace, expression.position, path.indexes);
}

void Generator::generate(const Expression& expression, const CallExpression& node) {
    const auto& parameters = node.procedure->signature.parameters;
    for (std::size_t index = 0; index < parameters.size(); index++) {
        if (parameters[index].isByRef) {
            referArgument(*node.arguments[index]);
        } else {
            generate(*node.arguments[index]);
        }
    }
    emit(Opcode::Call, expression.position, m_procedures.at(node.procedure));
}

void Generator::generate(const Expression& expression, const HostCallExpression& node) {
    generateHostCall(expression, node, false);
}

void Generator::generateHostCall(const Expression& expression, const HostCallExpression& node, const bool ignoresResult) {
    const auto& parameters = node.function->signature.parameters;
    for (std::size_t index = 0; index < parameters.size(); index++) {
        const auto& argument = *node.arguments[index];
        if (parameters[index].isByRef) {
            // The function works on a copy, which is then stored.
            refer(argument);
            emit(Opcode::PeekReference, argument.position);
        } else {
            generate(argument);
        }
    }
    emit(Opcode::CallHost, expression.position, addHostName(m_bytecode.functions, node.function), ignoresResult ? 1 : 0);
}

void Generator::generate(const Expression& expression, const HostVariableExpression& node) {
    emit(Opcode::LoadHost, expression.position, addHostName(m_bytecode.variables, node.variable));
}

// ---------------------------------------------------------------------------
// Variables and references
// ---------------------------------------------------------------------------

auto Generator::locate(const VariableExpression& variable) const -> Location {
    if (variable.isShared) {
        // The main program has no parameters, so nothing has moved there.
        return { .isReference = false, .index = static_cast<std::uint32_t>(variable.slot) };
    }
    return m_locations[variable.slot];
}

auto Generator::asSlot(const Expression& expression) const -> const VariableExpression* {
    const auto* variable = expression.as<VariableExpression>();
    return variable != nullptr && !locate(*variable).isReference ? variable : nullptr;
}

void Generator::refer(const Expression& expression) {
    const auto position = expression.position;
    if (const auto* element = expression.as<ElementExpression>()) {
        refer(*element->array);
        generate(*element->index);
        emit(element->array->type.isDictionary() ? Opcode::ReferEntry : Opcode::ReferElement, position);
    } else if (const auto* part = expression.as<FieldExpression>()) {
        refer(*part->record);
        emit(Opcode::ReferField, position, part->field);
    } else if (const auto* variable = expression.as<VariableExpression>()) {
        const auto location = locate(*variable);
        const auto opcode = variable->isShared ? Opcode::ReferShared : Opcode::ReferLocal;
        emit(location.isReference ? Opcode::ReferParameter : opcode, position, location.index);
    } else {
        const auto slot = addSlots(1);
        generate(expression);
        emit(Opcode::StoreLocal, position, slot);
        emit(Opcode::ReferLocal, position, slot);
    }
}

void Generator::referArgument(const Expression& argument) {
    refer(argument);
    if (argument.as<ElementExpression>() != nullptr || argument.as<FieldExpression>() != nullptr || (argument.isVariable() && asSlot(argument) == nullptr)) {
        emit(Opcode::CheckReference, argument.position);
    }
}

void Generator::store(const Expression& target) {
    const auto position = target.position;
    if (const auto* host = target.as<HostVariableExpression>()) {
        emit(Opcode::StoreHost, position, addHostName(m_bytecode.variables, host->variable));
    } else if (const auto* variable = asSlot(target)) {
        emit(variable->isShared ? Opcode::StoreShared : Opcode::StoreLocal, position, locate(*variable).index);
    } else if (const auto* array = asArraySlot(target)) {
        generate(*target.as<ElementExpression>()->index);
        emit(Opcode::StoreElement, position, locate(*array).index, array->isShared ? 1 : 0);
    } else {
        const auto path = generatePath(target);
        go(target, path, true);
        emit(Opcode::StorePlace, position, path.indexes);
    }
}
