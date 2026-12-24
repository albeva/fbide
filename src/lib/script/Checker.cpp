//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Checker.hpp"
#include "script/Token.hpp"
using namespace fbide::script;

namespace {

constexpr Type kBoolean { .base = BaseType::Boolean };
constexpr Type kInteger { .base = BaseType::Integer };

/// Value of a literal, or nullptr for others and after an error in it.
auto valueOf(const Expression& expression) -> const Value* {
    const auto* literal = expression.as<LiteralExpression>();
    return literal != nullptr && expression.type.isValid() ? &literal->value : nullptr;
}

/// How far a conversion changes the type, to choose between overloads. Nullopt
/// when there is no conversion.
auto conversionCost(const Type& from, const Type& to) -> std::optional<int> {
    if (from == to) {
        return 0;
    }
    if (!from.isNumber() || !to.isNumber()) {
        return std::nullopt;
    }
    constexpr int kLoses = 10; // More than all arguments that only get a wider type.
    if (to.base == BaseType::Double) {
        return from.base == BaseType::Integer ? 1 : 2;
    }
    return from.base == BaseType::Boolean ? 1 : kLoses;
}

/// The signature with a type in place of `Any`: that of the elements of the
/// first array or dictionary among the arguments that can be one, or of the
/// first value when there is none.
auto withTypes(Signature signature, const std::vector<ExpressionPtr>& arguments) -> Signature {
    std::optional<Type> value;
    std::optional<Type> container;
    for (std::size_t index = 0; index < std::min(arguments.size(), signature.parameters.size()) && !container; index++) {
        const auto& target = signature.parameters[index].type;
        const auto& type = arguments[index]->type;
        if (target.base != BaseType::Any) {
            continue;
        }
        if (!target.isContainer()) {
            value = value.value_or(type);
        } else if (target.container() == type.container() || (target.container() == Container::AnyKeys && type.isDictionary())) {
            value = type.element();
            container = type;
        }
    }
    for (auto& parameter : signature.parameters) {
        auto& type = parameter.type;
        if (type.base != BaseType::Any || !value) {
            continue;
        }
        if (type.container() != Container::AnyKeys) {
            type = type.isContainer() ? value->in(type.container()) : *value;
        } else if (container && container->isDictionary()) {
            type = *container;
        }
    }
    return signature;
}

/// `an array` or `a dictionary`
auto kindOf(const Type& type) -> std::string {
    return type.isDictionary() ? "a dictionary" : "an array";
}

/// Types of arguments, for messages.
auto typesOf(const std::vector<ExpressionPtr>& arguments) -> std::string {
    std::string text;
    for (const auto& argument : arguments) {
        text += (text.empty() ? "" : ", ") + std::string { argument->isAny ? "Any " : "" } + argument->type.name();
    }
    return text;
}

/// First line of a procedure, as a script has to write it.
auto declarationOf(const HostProcedure& procedure) -> std::string {
    const auto isFunction = procedure.signature.result.base != BaseType::None;
    std::string text { isFunction ? "Function " : "Sub " };
    text += procedure.name.substr(procedure.name.rfind('.') + 1) + "(";
    for (const auto& parameter : procedure.signature.parameters) {
        const auto& type = parameter.type;
        text += (&parameter == &procedure.signature.parameters.front() ? "" : ", ") + std::string { parameter.isByRef && !type.isContainer() ? "ByRef " : "" } + parameter.name;
        text += type.isContainer() ? textOf(type.container()) : "";
        text += " As " + type.element().name();
    }
    return text + ")" + (isFunction ? " As " + procedure.signature.result.name() : "");
}

auto countText(const std::size_t count) -> std::string {
    return std::to_string(count) + (count == 1 ? " argument" : " arguments");
}

/// Whether a statement can be in a namespace.
auto isDeclaration(const Statement& statement) -> bool {
    const auto& node = statement.node;
    return std::holds_alternative<DimStatement>(node) || std::holds_alternative<ConstStatement>(node) || std::holds_alternative<TypeStatement>(node)
        || std::holds_alternative<EnumStatement>(node) || std::holds_alternative<ProcedureStatement>(node) || std::holds_alternative<NamespaceStatement>(node) || std::holds_alternative<UsingStatement>(node);
}

/// Whether the declaration of such a variable does more than to set a number.
auto needsDeclaration(const Type& type) -> bool {
    if (type.isContainer() || type.base == BaseType::String) {
        return true;
    }
    return type.record != nullptr && std::ranges::any_of(type.record->fields, [](const Field& field) {
        return field.type.isArray() ? field.upper < field.lower || needsDeclaration(field.type.element()) : needsDeclaration(field.type);
    });
}

/// Whether a name stands for procedures.
auto isCallable(const Names::Meaning& meaning) -> bool {
    if (const auto* symbol = std::get_if<const Names::Symbol*>(&meaning)) {
        return std::holds_alternative<const Procedure*>(**symbol);
    }
    const auto* entry = std::get_if<const Environment::Entry*>(&meaning);
    return entry != nullptr && std::holds_alternative<std::vector<HostFunction>>(**entry);
}

auto hasArguments(const Expression& expression) -> bool {
    if (const auto* name = expression.as<NameExpression>()) {
        return name->arguments.has_value();
    }
    const auto* member = expression.as<MemberExpression>();
    return member != nullptr && member->arguments.has_value();
}

/// `A.b` of the unchecked expressions `A.b` and `A.b(1)`. Nullopt when there is
/// more than names before the last one.
auto pathOf(const Expression& expression) -> std::optional<std::string> {
    if (const auto* name = expression.as<NameExpression>()) {
        return name->name;
    }
    const auto* member = expression.as<MemberExpression>();
    if (member == nullptr || hasArguments(*member->base)) {
        return std::nullopt;
    }
    auto path = pathOf(*member->base);
    if (path) {
        *path += "." + member->name;
    }
    return path;
}

} // namespace

Checker::Checker(Program& program, const Environment& environment, std::vector<Diagnostic>& diagnostics)
: m_program(program)
, m_environment(environment)
, m_diagnostics(diagnostics)
, m_names(environment)
, m_procedure(&program.main) {}

void Checker::check() {
    auto& body = m_program.main.body;
    declareNamespaces(body);
    forEach(body, Visitor {
                      [&](ConstStatement& statement, const Position /* position */) { declareConstants(statement); },
                      [&](EnumStatement& statement, const Position position) { declareEnum(statement, position); },
                  });
    m_names.forgetUsed();
    forEach(body, [&](TypeStatement& statement, const Position position) { declareType(statement, position); });
    m_names.forgetUsed();
    forEach(body, [&](ProcedureStatement& statement, const Position /* position */) { declareProcedure(*statement.procedure); });
    m_names.forgetUsed();
    checkStatements(body);
    checkGotos();
}

void Checker::error(const ErrorCode code, const Position position, std::string message) {
    m_diagnostics.push_back({ .code = code, .position = position, .message = std::move(message) });
}

void Checker::unknownName(const std::string_view path, const Position position, std::string message) {
    for (auto rest = path; !rest.empty();) {
        const auto name = rest.substr(0, rest.find('.'));
        if (m_program.namesInBrokenLines.contains(toLower(name))) {
            return;
        }
        rest.remove_prefix(std::min(name.size() + 1, rest.size()));
    }
    error(ErrorCode::UnknownName, position, std::move(message));
}

auto Checker::isFound(const Names::Meaning& meaning, const std::string& name, const Position position, std::string message) -> bool {
    if (const auto* ambiguity = std::get_if<Names::Ambiguity>(&meaning)) {
        error(ErrorCode::AmbiguousName, position, quote(name) + " can be " + quote(ambiguity->first) + " or " + quote(ambiguity->second) + ", write one of these");
        return false;
    }
    if (std::holds_alternative<std::monostate>(meaning)) {
        unknownName(name, position, std::move(message));
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Declarations outside of procedures and blocks
// ---------------------------------------------------------------------------

void Checker::declareNamespaces(const Block& block) {
    for (const auto& statement : block) {
        if (const auto* space = std::get_if<NamespaceStatement>(&statement->node)) {
            const Names::OpenNamespace open { m_names, space->path };
            declareNamespaces(space->body);
        }
    }
}

template<typename Visit>
void Checker::forEach(Block& block, const Visit& visit) {
    for (const auto& statement : block) {
        std::visit(
            [&](auto& node) {
                if constexpr (std::invocable<const Visit&, decltype(node), Position>) {
                    visit(node, statement->position);
                }
            },
            statement->node
        );
        if (auto* space = std::get_if<NamespaceStatement>(&statement->node)) {
            const Names::OpenNamespace open { m_names, space->path };
            forEach(space->body, visit);
        } else if (const auto* names = std::get_if<UsingStatement>(&statement->node)) {
            for (const auto& item : names->items) {
                // `check` reports unknown ones.
                const auto meaning = m_names.find(item.path);
                if (const auto* used = std::get_if<Names::Namespace>(&meaning)) {
                    m_names.use(*used);
                }
            }
        }
    }
}

void Checker::declareConstants(ConstStatement& statement) {
    for (auto& constant : statement.constants) {
        const auto where = "The value of " + quote(constant.name);
        checkValue(constant.value);
        if (constant.typeName) {
            convertTo(constant.value, resolve(*constant.typeName), where);
        }
        if (auto value = constantOf(constant.value, where)) {
            declare(constant.name, *std::move(value), constant.position);
        } else {
            m_program.namesInBrokenLines.insert(toLower(constant.name));
        }
    }
}

void Checker::declareEnum(EnumStatement& statement, const Position position) {
    if (!statement.name.empty() && !m_names.declareEnum(statement.name, statement.isExplicit)) {
        error(ErrorCode::DuplicateName, position, "The name " + quote(statement.name) + " is already used");
        for (const auto& member : statement.members) {
            m_program.namesInBrokenLines.insert(toLower(member.name));
        }
        return;
    }
    const Names::OpenNamespace open { m_names, statement.name };
    std::int64_t number = 0;
    for (auto& member : statement.members) {
        if (member.value != nullptr) {
            const auto where = "The value of " + quote(member.name);
            checkAs(member.value, kInteger, where);
            if (const auto value = constantOf(member.value, where); value && value->is<std::int64_t>()) {
                number = value->as<std::int64_t>();
            }
        }
        declare(member.name, Value { number }, member.position);
        number = wrapping(number, 1, std::plus {});
    }
}

void Checker::declareType(TypeStatement& statement, const Position position) {
    if (statement.name.empty()) {
        return; // The parser reported it.
    }
    const auto key = toLower(statement.name);
    auto& type = *m_program.types.emplace_back(std::make_unique<RecordType>(RecordType { .name = m_names.fullName(statement.name) }));
    std::unordered_set<std::string> names;

    for (auto& declaration : statement.fields) {
        if (!names.insert(toLower(declaration.name)).second) {
            error(ErrorCode::DuplicateName, declaration.position, quote(statement.name) + " already has a field " + quote(declaration.name));
            continue;
        }
        Field field { .name = declaration.name };
        if (declaration.typeName.base == BaseType::Record && toLower(declaration.typeName.record) == key) {
            error(ErrorCode::WrongUse, declaration.typeName.position, "A Type can't contain itself");
        } else {
            field.type = resolve(declaration.typeName);
        }
        if (declaration.bounds) {
            const auto element = field.type;
            field.type = nest(element, containerOf(*declaration.bounds), declaration.position);
            checkBounds(*declaration.bounds);
            if (declaration.bounds->fromList) {
                error(ErrorCode::SyntaxError, declaration.position, "A field needs bounds, or (Any)");
            }
            const auto readBound = [&](const ExpressionPtr& bound, std::int64_t& target) {
                if (bound != nullptr) {
                    if (const auto value = constantOf(bound, "A bound of a field"); value && value->is<std::int64_t>()) {
                        target = value->as<std::int64_t>();
                    }
                }
            };
            readBound(declaration.bounds->lower, field.lower);
            readBound(declaration.bounds->upper, field.upper);
            if (const auto result = script::checkBounds(element, field.lower, field.upper); !result) {
                error(ErrorCode::InvalidBounds, declaration.position, result.error());
                field.lower = 0;
                field.upper = -1;
            }
        }
        type.add(std::move(field));
        if (type.weight > kMaxArrayValues) {
            error(ErrorCode::InvalidBounds, declaration.position, quote(statement.name) + " is too large");
            type.weight = 1;
        }
    }
    if (type.depth > kMaxRecordDepth) {
        error(ErrorCode::NestedTooDeeply, position, "Too many types, arrays and dictionaries in each other");
        type.depth = 1;
    }
    if (!m_names.declareType(statement.name, { .base = BaseType::Record, .containers = 0, .record = &type })) {
        error(ErrorCode::DuplicateName, position, "The name " + quote(statement.name) + " is already used");
    }
}

void Checker::declareProcedure(Procedure& procedure) {
    bool hasDefault = false;
    for (auto& declaration : procedure.parameters) {
        Parameter parameter { .name = declaration.name, .type = resolve(declaration.typeName) };
        if (declaration.container) {
            parameter.type = nest(parameter.type, containerOf(*declaration.container), declaration.position);
        }
        if (parameter.type.isContainer() && declaration.isByRef == false) {
            error(ErrorCode::Unsupported, declaration.position, "Arrays and dictionaries are always passed by reference");
        }
        const auto isByRef = parameter.type.isContainer() || parameter.type.base == BaseType::String || parameter.type.base == BaseType::Record;
        parameter.isByRef = declaration.isByRef.value_or(isByRef);

        const auto where = "The default value of " + quote(declaration.name);
        if (declaration.defaultValue != nullptr) {
            hasDefault = true;
            checkAs(declaration.defaultValue, parameter.type, where);
            parameter.defaultValue = constantOf(declaration.defaultValue, where).value_or(Value {});
        } else if (hasDefault) {
            error(ErrorCode::SyntaxError, declaration.position, quote(declaration.name) + " needs a default value like the parameter before it");
        }
        procedure.signature.parameters.push_back(std::move(parameter));
    }
    if (procedure.isFunction) {
        procedure.signature.result = resolve(procedure.resultName);
    }
    if (!procedure.name.empty()) {
        declare(procedure.name, &procedure, procedure.position);
        checkEntryPoint(procedure);
    }
}

void Checker::checkEntryPoint(Procedure& procedure) {
    const auto name = m_names.fullName(procedure.name);
    const auto* wanted = m_environment.findProcedure(name);
    const auto isWrong = [](const Parameter& parameter) { return !parameter.type.isValid(); };
    if (wanted == nullptr || !procedure.hasSignature || !(procedure.signature.result.isValid() || !procedure.isFunction) || std::ranges::any_of(procedure.signature.parameters, isWrong)) {
        return;
    }
    const auto fits = [](const Parameter& parameter, const Parameter& other) { return parameter.type == other.type && (parameter.isByRef || !other.isByRef) && !parameter.defaultValue; };
    if (procedure.signature.result != wanted->signature.result || !std::ranges::equal(procedure.signature.parameters, wanted->signature.parameters, fits)) {
        error(ErrorCode::TypeMismatch, procedure.position, "The host calls " + quote(name) + ", so it has to be " + quote(declarationOf(*wanted)));
        return;
    }
    procedure.entryPoint = toLower(name);
}

void Checker::checkProcedure(Procedure& procedure) {
    const ValueRestorer restore { m_procedure };
    m_procedure = &procedure;
    auto outer = std::exchange(m_gotos, {});
    const Names::OpenScope scope { m_names, true };
    for (std::size_t index = 0; index < procedure.parameters.size(); index++) {
        const auto& declaration = procedure.parameters[index];
        std::ignore = declareVariable(declaration.name, procedure.signature.parameters[index].type, declaration.position);
    }
    if (procedure.isFunction) {
        std::ignore = addSlot(procedure.signature.result);
    }
    checkStatements(procedure.body);
    checkGotos();
    m_gotos = std::move(outer);
}

// ---------------------------------------------------------------------------
// Names
// ---------------------------------------------------------------------------

void Checker::declare(const std::string& name, Names::Symbol symbol, const Position position) {
    if (!m_names.declare(name, std::move(symbol))) {
        error(ErrorCode::DuplicateName, position, "The name " + quote(name) + " is already used");
    }
}

auto Checker::declareVariable(const std::string& name, const Type& type, const Position position, const bool isShared) -> std::size_t {
    const auto slot = addSlot(type);
    declare(name, Names::Variable { .type = type, .slot = slot, .isShared = isShared }, position);
    if (!isShared) {
        addBarrier(name, type);
    }
    return slot;
}

auto Checker::addSlot(const Type& type) -> std::size_t {
    m_procedure->slots.push_back(type);
    return m_procedure->slots.size() - 1;
}

auto Checker::resolve(const TypeName& name) -> Type {
    Type type { .base = name.base };
    if (name.base == BaseType::Record) {
        const auto meaning = m_names.findType(name.record);
        const auto* found = std::get_if<Type>(&meaning);
        if (found == nullptr) {
            std::ignore = isFound(meaning, name.record, name.position, "Unknown type " + quote(name.record));
        }
        type = found == nullptr ? Type {} : *found;
    }
    for (const auto& key : name.containers | std::views::reverse) {
        type = nest(type, containerOf(key), key.position);
    }
    return type;
}

auto Checker::nest(const Type& type, const Container container, const Position position) -> Type {
    if (!type.isValid() || container == Container::None) {
        return {};
    }
    if (type.countContainers() == Type::kMaxContainers) {
        error(ErrorCode::NestedTooDeeply, position, "Too many arrays and dictionaries in each other");
        return {};
    }
    return type.in(container);
}

auto Checker::containerOf(const TypeName& key) -> Container {
    if (key.base == BaseType::None) {
        return Container::Array;
    }
    const auto type = resolve(key);
    const auto container = keysOf(type);
    if (container == Container::None && type.isValid()) {
        error(ErrorCode::TypeMismatch, key.position, "The index of a dictionary has to be Boolean, Integer, Double, String or an Enum, not " + type.name());
    }
    return container;
}

auto Checker::containerOf(Bounds& bounds) -> Container {
    if (!bounds.key && bounds.lower == nullptr && bounds.upper != nullptr && !hasArguments(*bounds.upper)) {
        if (auto path = pathOf(*bounds.upper)) {
            const auto meaning = m_names.find(*path);
            const auto isValue = std::holds_alternative<const Names::Symbol*>(meaning) || std::holds_alternative<const Environment::Entry*>(meaning);
            if (!isValue && std::holds_alternative<Type>(m_names.findType(*path))) {
                bounds.key = TypeName { .position = bounds.upper->position, .base = BaseType::Record, .record = *std::move(path) };
                bounds.upper = nullptr;
            }
        }
    }
    return bounds.key ? containerOf(*bounds.key) : Container::Array;
}

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------

void Checker::checkStatements(Block& block) {
    for (const auto& statement : block) {
        const ValueRestorer restore { m_position };
        m_position = statement->position;
        std::visit([&](auto& node) { check(node); }, statement->node);
    }
}

void Checker::checkBlock(Block& block) {
    const Names::OpenScope scope { m_names };
    const ValueRestorer restore { m_gotos.barrier };
    checkStatements(block);
}

void Checker::check(DimStatement& statement) {
    if (statement.isShared && m_names.isInScope()) {
        error(ErrorCode::MisplacedStatement, m_position, "'Dim Shared' has to be outside of procedures and blocks");
    }
    const auto isInNamespace = m_names.isInNamespace() && !m_names.isInScope();
    statement.isShared = statement.isShared || isInNamespace;
    for (auto& variable : statement.variables) {
        checkVariable(variable, statement.isShared);
        if (isInNamespace) {
            checkConstant(variable);
        }
    }
}

void Checker::checkConstant(const VariableDeclaration& variable) {
    const auto check = [&](const ExpressionPtr& expression, const std::string_view what) {
        if (expression != nullptr) {
            std::ignore = constantOf(expression, std::string { what } + quote(variable.name) + " in a namespace");
        }
    };
    check(variable.value, "The value of ");
    if (variable.list) {
        for (const auto& value : *variable.list) {
            check(value, "A value of ");
        }
    }
    if (variable.bounds) {
        check(variable.bounds->lower, "A bound of ");
        check(variable.bounds->upper, "A bound of ");
    }
}

void Checker::checkVariable(VariableDeclaration& variable, const bool isShared) {
    if (!variable.typeName) {
        variable.type = checkOperand(variable.value);
    } else {
        variable.type = resolve(*variable.typeName);
        if (variable.bounds) {
            variable.type = nest(variable.type, containerOf(*variable.bounds), variable.position);
        }
        checkStart(variable);
    }
    variable.slot = declareVariable(variable.name, variable.type, variable.position, isShared);
}

void Checker::checkStart(VariableDeclaration& variable) {
    const auto& type = variable.type;
    if (variable.bounds) {
        checkBounds(*variable.bounds);
        if (variable.bounds->fromList && !variable.list) {
            error(ErrorCode::SyntaxError, variable.position, "'(...)' needs a list of values");
            variable.value = nullptr;
        } else if (variable.bounds->upper != nullptr && variable.value != nullptr) {
            error(ErrorCode::SyntaxError, variable.value->position, "An array with bounds can only start with a list such as '{1, 2, 3}'. Leave out the bounds to copy another array");
            variable.value = nullptr;
        }
    }
    const auto where = "The value of " + quote(variable.name);
    if (variable.list) {
        if (type.isDictionary()) {
            error(ErrorCode::SyntaxError, variable.position, "A dictionary can't start with a list. Assign its entries one by one");
        } else if (type.isValid() && !type.isArray()) {
            error(ErrorCode::SyntaxError, variable.position, quote(variable.name) + " isn't an array, write " + quote(variable.name + "(...)"));
        }
        for (auto& value : *variable.list) {
            checkAs(value, type.isArray() ? type.element() : Type {}, where);
        }
    }
    if (variable.value != nullptr) {
        checkAs(variable.value, type, where);
    }
}

void Checker::check(ConstStatement& statement) {
    // Those outside of procedures and blocks are known already.
    if (m_names.isInScope()) {
        declareConstants(statement);
    }
}

void Checker::check(TypeStatement& /* statement */) {}

void Checker::check(EnumStatement& /* statement */) {}

auto Checker::checkMidStatement(AssignStatement& statement) -> bool {
    auto* target = statement.target->as<NameExpression>();
    if (target == nullptr || !target->arguments || statement.op || toLower(target->name) != "mid" || !isCallable(m_names.find(target->name))) {
        return false;
    }
    auto& arguments = *target->arguments;
    constexpr std::size_t kStart = 2;
    if (arguments.size() == kStart) {
        arguments.push_back(std::make_unique<Expression>(statement.target->position, LiteralExpression { .value = -1 }));
    }
    arguments.push_back(std::move(statement.value));
    target->name = "Mid =";
    target->isStatement = true;
    check(statement.target);
    return true;
}

void Checker::check(AssignStatement& statement) {
    if (checkMidStatement(statement)) {
        return;
    }
    if (const auto path = pathOf(*statement.target)) {
        const auto meaning = m_names.find(*path);
        const auto* symbol = std::get_if<const Names::Symbol*>(&meaning);
        const auto* procedure = symbol == nullptr ? nullptr : std::get_if<const Procedure*>(*symbol);
        if (procedure != nullptr) {
            error(ErrorCode::NotAssignable, statement.target->position, *procedure == m_procedure && m_procedure->isFunction ? "Use 'Return' or 'Function =' for the result" : quote(*path) + " is a procedure and can't be changed");
            checkValue(statement.value);
            return;
        }
    }

    const auto text = nameOf(*statement.target);
    const auto target = check(statement.target);
    const auto value = target.isContainer() ? checkOperand(statement.value) : checkValue(statement.value);
    if (!target.isValid()) {
        return;
    }
    if (const auto* host = statement.target->as<HostVariableExpression>()) {
        if (!host->variable->set) {
            error(ErrorCode::NotAssignable, statement.target->position, text + " can only be read");
            return;
        }
    } else if (!statement.target->isVariable()) {
        error(ErrorCode::NotAssignable, statement.target->position, text + (statement.target->as<LiteralExpression>() != nullptr ? " is a constant" : " isn't a variable") + " and can't be changed");
        return;
    }

    const auto where = "The value of " + text;
    if (!statement.op) {
        convertTo(statement.value, target, where);
        return;
    }
    if (!value.isValid()) {
        return;
    }
    const auto types = findTypes(*statement.op, target, value);
    if (!types) {
        wrongOperands(*statement.op, statement.target->position, target, value);
        return;
    }
    const Type result { .base = types->result };
    if (result != target && !(result.isNumber() && target.isNumber())) {
        error(ErrorCode::TypeMismatch, statement.value->position, where + " has to be " + target.name() + ", not " + result.name());
        return;
    }
    statement.operand = types->operand;
    convertTo(statement.value, types->operand);
}

void Checker::check(CallStatement& statement) {
    const auto text = nameOf(*statement.call);
    if (!check(statement.call).isValid()) {
        return;
    }
    if (statement.call->as<CallExpression>() == nullptr && statement.call->as<HostCallExpression>() == nullptr) {
        error(ErrorCode::WrongUse, statement.call->position, text + " isn't a procedure");
    }
}

void Checker::check(IfStatement& statement) {
    for (auto& branch : statement.branches) {
        checkCondition(branch.condition);
        checkBlock(branch.body);
    }
    checkBlock(statement.otherwise);
}

void Checker::check(SelectStatement& statement) {
    auto type = checkValue(statement.value);
    if (type.isValid() && !type.isSimple()) {
        error(ErrorCode::TypeMismatch, statement.value->position, "'Select Case' can't compare " + type.name());
        type = {};
    }
    if (statement.isConst) {
        if (type.base == BaseType::Double || type.base == BaseType::String) {
            error(ErrorCode::TypeMismatch, statement.value->position, "'Select Case As Const' needs an Integer, not " + type.name());
            type = {};
        } else if (type.isValid()) {
            convertTo(statement.value, BaseType::Integer);
            type = kInteger;
        }
        checkConstantCases(statement);
    }
    statement.slot = addSlot(type);

    // Each test becomes a comparison with the slot.
    const auto compare = [&](const BinaryOperator op, ExpressionPtr value) {
        const auto position = value->position;
        auto slot = std::make_unique<Expression>(position, VariableExpression { .slot = statement.slot, .isShared = false }, type);
        return std::make_unique<Expression>(position, BinaryExpression { .op = op, .left = std::move(slot), .right = std::move(value) });
    };

    m_targets.push_back(JumpTarget::Select);
    for (auto& branch : statement.cases) {
        for (auto& test : branch.tests) {
            if (test.value == nullptr) {
                continue;
            }
            auto condition = compare(test.upper == nullptr ? test.op : BinaryOperator::GreaterEqual, std::move(test.value));
            if (test.upper != nullptr) {
                auto upper = compare(BinaryOperator::LessEqual, std::move(test.upper));
                const auto position = condition->position;
                condition = std::make_unique<Expression>(position, BinaryExpression { .op = BinaryOperator::AndAlso, .left = std::move(condition), .right = std::move(upper) });
            }
            checkCondition(condition);
            branch.conditions.push_back(std::move(condition));
        }
        checkBlock(branch.body);
    }
    checkBlock(statement.otherwise);
    m_targets.pop_back();
}

void Checker::checkConstantCases(SelectStatement& statement) {
    // First and last values of the cases so far. They never overlap.
    std::map<std::int64_t, std::int64_t> ranges;
    // Nullopt after an error. The value is then left out.
    const auto read = [&](ExpressionPtr& value) -> std::optional<std::int64_t> {
        constexpr std::string_view kWhere = "A value of 'Select Case As Const'";
        checkAs(value, kInteger, kWhere);
        const auto constant = constantOf(value, kWhere);
        return constant && constant->is<std::int64_t>() ? std::optional { constant->as<std::int64_t>() } : std::nullopt;
    };
    for (auto& branch : statement.cases) {
        for (auto& test : branch.tests) {
            if (test.value == nullptr) {
                continue;
            }
            const auto position = test.value->position;
            const auto first = read(test.value);
            const auto last = test.upper == nullptr ? first : read(test.upper);
            if (!first || !last) {
                test.value = nullptr;
                continue;
            }
            const auto text = std::to_string(*first) + (test.upper == nullptr ? "" : " To " + std::to_string(*last));
            const auto next = ranges.upper_bound(*last);
            if (*first > *last) {
                error(ErrorCode::WrongUse, position, "There are no values in " + quote(text));
            } else if (next != ranges.begin() && std::prev(next)->second >= *first) {
                error(ErrorCode::DuplicateName, position, quote(text) + " is already in another 'Case'");
            } else {
                ranges.emplace(*first, *last);
            }
        }
    }
}

void Checker::check(ForStatement& statement) {
    Type type;
    const Names::OpenScope scope { m_names };
    const ValueRestorer restore { m_gotos.barrier };
    std::optional<VariableExpression> variable;
    if (statement.typeName) {
        type = resolve(*statement.typeName);
    } else if (!statement.name.empty()) {
        const auto meaning = m_names.find(statement.name);
        const auto* symbol = std::get_if<const Names::Symbol*>(&meaning);
        const auto* found = symbol == nullptr ? nullptr : std::get_if<Names::Variable>(*symbol);
        if (found != nullptr) {
            type = found->type;
            variable = VariableExpression { .slot = found->slot, .isShared = found->isShared };
        } else {
            const auto unknown = statement.name.contains('.')
                                   ? "'For' needs a variable, " + quote(statement.name) + " isn't one"
                                   : "Unknown name " + quote(statement.name) + ". Write " + quote("For " + statement.name + " As Integer") + " to declare it";
            if (isFound(meaning, statement.name, statement.position, unknown)) {
                error(ErrorCode::NotAssignable, statement.position, quote(statement.name) + " isn't a variable");
            }
        }
    }
    if (type.isValid() && (type.isContainer() || (type.base != BaseType::Integer && type.base != BaseType::Double))) {
        error(ErrorCode::TypeMismatch, statement.position, "The variable of 'For' has to be Integer or Double, not " + type.name());
        type = {};
    }
    checkAs(statement.start, type, "The start of 'For'");
    checkAs(statement.limit, type, "The limit of 'For'");
    if (statement.step != nullptr) {
        checkAs(statement.step, type, "The step of 'For'");
    }
    if (statement.typeName) {
        variable = VariableExpression { .slot = declareVariable(statement.name, type, statement.position), .isShared = false };
    }
    if (variable) {
        statement.variable = std::make_unique<Expression>(statement.position, *variable, type);
    }
    addBarrier({}, {});
    checkLoopBody(statement.body, JumpTarget::For);
}

void Checker::check(LoopStatement& statement) {
    if (statement.before) {
        checkCondition(statement.before->expression);
    }
    checkLoopBody(statement.body, statement.isWhile ? JumpTarget::While : JumpTarget::Do);
    if (statement.after) {
        checkCondition(statement.after->expression);
    }
}

void Checker::checkLoopBody(Block& body, const JumpTarget target) {
    m_targets.push_back(target);
    checkBlock(body);
    m_targets.pop_back();
}

void Checker::check(JumpStatement& statement) {
    if (std::ranges::find(m_targets, statement.target) != m_targets.end()) {
        return;
    }
    constexpr std::array<std::string_view, 4> kTargets { "For", "While", "Do", "Select" };
    const std::string target { kTargets[static_cast<std::size_t>(statement.target)] };
    error(ErrorCode::MisplacedStatement, m_position, quote((statement.isContinue ? "Continue " : "Exit ") + target) + " is outside of a " + quote(target));
}

void Checker::check(LabelStatement& statement) {
    auto key = toLower(statement.name);
    statement.isLabel = m_procedure->targets.contains(key) || !isCallable(m_names.find(statement.name));
    if (!statement.isLabel) {
        check(statement.call);
    } else if (!m_gotos.labels.try_emplace(std::move(key), m_gotos.barrier).second) {
        error(ErrorCode::DuplicateName, m_position, "There is another label " + quote(statement.name) + " in this procedure");
    }
}

void Checker::check(GotoStatement& statement) {
    m_gotos.gotos.push_back({ .position = statement.position, .label = statement.label, .barrier = m_gotos.barrier, .isHandler = false });
}

void Checker::check(OnErrorStatement& statement) {
    if (statement.isLocal && m_procedure == &m_program.main) {
        error(ErrorCode::MisplacedStatement, m_position, "'On Local Error' is outside of a procedure, leave out 'Local'");
    }
    if (!statement.label.empty()) {
        m_gotos.gotos.push_back({ .position = statement.position, .label = statement.label, .barrier = m_gotos.barrier, .isHandler = true });
    }
}

void Checker::addBarrier(const std::string& name, const Type& type) {
    if (!m_procedure->targets.empty()) {
        m_gotos.barriers.push_back({ .outer = m_gotos.barrier, .name = name, .type = type });
        m_gotos.barrier = m_gotos.barriers.size() - 1;
    }
}

void Checker::checkGotos() {
    for (const auto& jump : m_gotos.gotos) {
        const auto key = toLower(jump.label);
        const auto it = m_gotos.labels.find(key);
        if (it == m_gotos.labels.end()) {
            unknownName(jump.label, jump.position, m_program.labels.contains(key) ? "The label " + quote(jump.label) + " is in another procedure. A jump has to stay in its own" : "Unknown label " + quote(jump.label));
            continue;
        }
        // What is around or before the label, but not the jump. An outer barrier
        // has a smaller number, so this ends where both have the same.
        auto from = jump.barrier;
        auto to = it->second;
        while (to != from) {
            if (from > to) {
                from = m_gotos.barriers[from].outer;
                continue;
            }
            const auto& barrier = m_gotos.barriers[to];
            to = barrier.outer;
            if (barrier.name.empty()) {
                error(ErrorCode::WrongUse, jump.position, "The label " + quote(jump.label) + " is in a 'For', where only a jump from inside of it can go");
                break;
            }
            if (!jump.isHandler && needsDeclaration(barrier.type)) {
                error(ErrorCode::WrongUse, jump.position, "The jump to " + quote(jump.label) + " skips the declaration of " + quote(barrier.name) + ". Move it above the 'Goto'");
                break;
            }
        }
    }
}

void Checker::check(ReturnStatement& statement) {
    const auto isMain = m_procedure == &m_program.main;
    const auto isFunction = m_procedure->isFunction;
    const auto misplaced = [&](const std::string_view text) { error(ErrorCode::MisplacedStatement, m_position, std::string { text }); };
    switch (statement.form) {
    case ReturnStatement::Form::Return:
        if (isMain) {
            misplaced("'Return' is outside of a procedure, use 'End'");
        } else if (isFunction && statement.value == nullptr) {
            misplaced("'Return' needs a value in a Function");
        } else if (!isFunction && statement.value != nullptr) {
            misplaced("A Sub can't return a value");
        }
        break;
    case ReturnStatement::Form::ExitSub:
        if (isMain || isFunction) {
            misplaced("'Exit Sub' is outside of a Sub");
        }
        break;
    case ReturnStatement::Form::ExitFunction:
        if (!isFunction) {
            misplaced("'Exit Function' is outside of a Function");
        }
        break;
    case ReturnStatement::Form::SetResult:
        if (!isFunction) {
            misplaced("'Function =' is outside of a Function");
        }
        break;
    }
    if (statement.value != nullptr) {
        checkAs(statement.value, isFunction ? m_procedure->signature.result : Type {}, "The result of " + quote(m_procedure->name));
    }
}

void Checker::check(PrintStatement& statement) {
    for (auto& item : statement.items) {
        if (item.value == nullptr) {
            continue;
        }
        if (const auto type = checkValue(item.value); type.isValid() && !type.isSimple()) {
            error(ErrorCode::TypeMismatch, item.value->position, quote(statement.isWrite ? "Write" : "Print") + " can't write " + type.name());
        }
    }
}

void Checker::check(FileStatement& statement) {
    if (statement.number != nullptr) {
        checkAs(statement.number, kInteger, "The number of a file");
        statement.slot = addSlot(kInteger);
    }
    for (auto& call : statement.calls) {
        if (statement.number != nullptr) {
            auto& arguments = *call->as<NameExpression>()->arguments;
            arguments.insert(arguments.begin(), std::make_unique<Expression>(call->position, VariableExpression { .slot = statement.slot, .isShared = false }, kInteger));
        }
        check(call);
    }
}

void Checker::check(ReDimStatement& statement) {
    for (auto& item : statement.items) {
        const auto type = checkArrayVariable(item.array, false);
        checkBounds(item.bounds);
        if (item.typeName) {
            const auto declared = resolve(*item.typeName);
            if (declared.isValid() && type.isValid() && declared != type.element()) {
                error(ErrorCode::TypeMismatch, item.typeName->position, "The array has elements of the type " + type.element().name() + ", not " + declared.name());
            }
        }
    }
}

void Checker::check(EraseStatement& statement) {
    for (auto& array : statement.arrays) {
        checkArrayVariable(array, true);
    }
}

void Checker::check(SwapStatement& statement) {
    for (auto* side : { &statement.left, &statement.right }) {
        const auto text = nameOf(**side);
        if (checkOperand(*side).isValid() && !(*side)->isVariable()) {
            error(ErrorCode::NotAssignable, (*side)->position, text + " isn't a variable and can't be changed");
            (*side)->type = {};
        }
    }
    const auto& left = statement.left->type;
    const auto& right = statement.right->type;
    if (left.isValid() && right.isValid() && left != right) {
        error(ErrorCode::TypeMismatch, m_position, "'Swap' needs two variables of the same type, not " + left.name() + " and " + right.name());
    }
}

void Checker::check(EndStatement& statement) {
    if (statement.code != nullptr) {
        checkAs(statement.code, kInteger, "The exit code");
    }
}

void Checker::check(ProcedureStatement& statement) {
    checkProcedure(*statement.procedure);
}

void Checker::check(NamespaceStatement& statement) {
    std::erase_if(statement.body, [&](const StatementPtr& child) {
        if (isDeclaration(*child)) {
            return false;
        }
        error(ErrorCode::MisplacedStatement, child->position, "A Namespace has only declarations, such as Dim, Const, Type, Sub and Function");
        return true;
    });
    const Names::OpenNamespace open { m_names, statement.path };
    checkStatements(statement.body);
}

void Checker::check(UsingStatement& statement) {
    for (const auto& item : statement.items) {
        const auto meaning = m_names.find(item.path);
        if (const auto* used = std::get_if<Names::Namespace>(&meaning)) {
            if (m_names.isEnum(*used)) {
                error(ErrorCode::WrongUse, item.position, quote(item.path) + " is an Enum, not a namespace");
            }
            m_names.use(*used);
        } else if (isFound(meaning, item.path, item.position, "Unknown namespace " + quote(item.path))) {
            error(ErrorCode::WrongUse, item.position, quote(item.path) + " isn't a namespace");
        }
    }
}

void Checker::checkBounds(Bounds& bounds) {
    if (bounds.lower != nullptr) {
        checkAs(bounds.lower, kInteger, "A bound");
    }
    if (bounds.upper != nullptr) {
        checkAs(bounds.upper, kInteger, "A bound");
    }
}

auto Checker::checkArrayVariable(ExpressionPtr& expression, const bool isDictionaryPossible) -> Type {
    const auto text = nameOf(*expression);
    const auto type = check(expression);
    if (!type.isValid()) {
        return {};
    }
    const auto* part = expression->as<ElementExpression>();
    const auto isEntry = part != nullptr && part->array->type.isDictionary();
    if (!type.isArray() && !(isDictionaryPossible && (type.isDictionary() || isEntry))) {
        error(ErrorCode::WrongUse, expression->position, text + (type.isDictionary() ? " is a dictionary and has no bounds" : " isn't an array"));
        return {};
    }
    if (!expression->isVariable()) {
        error(ErrorCode::WrongUse, expression->position, text + " can't be changed");
        return {};
    }
    return type;
}

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------

auto Checker::check(ExpressionPtr& expression) -> Type {
    if (expression == nullptr) {
        return {}; // From a line with an error.
    }
    expression->type = std::visit([&](auto& node) { return checkNode(*expression, node); }, expression->node);
    return expression->type;
}

auto Checker::checkOperand(ExpressionPtr& expression) -> Type {
    if (check(expression).base == BaseType::None) {
        error(ErrorCode::WrongUse, expression->position, "A Sub has no result");
        expression->type = {};
    }
    return expression == nullptr ? Type {} : expression->type;
}

auto Checker::checkValue(ExpressionPtr& expression) -> Type {
    if (expression == nullptr) {
        return {};
    }
    const auto text = nameOf(*expression);
    if (const auto type = checkOperand(expression); type.isContainer()) {
        error(ErrorCode::WrongUse, expression->position, text + " is " + kindOf(type) + " and needs an index here");
        expression->type = {};
    }
    return expression->type;
}

void Checker::checkAs(ExpressionPtr& expression, const Type& target, const std::string_view where) {
    if (target.isContainer()) {
        checkOperand(expression);
    } else {
        checkValue(expression);
    }
    convertTo(expression, target, where);
}

void Checker::checkCondition(ExpressionPtr& expression) {
    checkAs(expression, kBoolean, "A condition");
}

template<typename Node>
auto Checker::checkNode(Expression& expression, Node& /* node */) -> Type {
    return expression.type; // Made by the checker.
}

auto Checker::checkNode(Expression& /* expression */, LiteralExpression& node) -> Type {
    return node.value.type();
}

auto Checker::checkNode(Expression& expression, NameExpression& node) -> Type {
    const auto name = std::move(node.name);
    auto arguments = std::move(node.arguments);
    if (node.isStatement) {
        return checkStatementCall(expression, name, std::move(arguments));
    }
    return checkName(expression, name, m_names.find(name), std::move(arguments));
}

auto Checker::checkNode(Expression& expression, MemberExpression& node) -> Type {
    const auto name = std::move(node.name);
    const auto position = node.position;
    auto arguments = std::move(node.arguments);
    auto base = std::move(node.base);

    if (const auto path = hasArguments(*base) ? std::nullopt : pathOf(*base)) {
        const auto outer = m_names.find(*path);
        if (const auto* space = std::get_if<Names::Namespace>(&outer)) {
            const auto meaning = m_names.findIn(*space, name);
            if (std::holds_alternative<std::monostate>(meaning)) {
                unknownName(name, position, "Unknown name " + quote(name) + " in " + quote(*path));
                checkAll(arguments);
                return {};
            }
            return checkName(expression, *path + "." + name, meaning, std::move(arguments));
        }
    }

    const auto text = nameOf(*base);
    const auto type = checkOperand(base);
    if (type.isValid() && (type.isContainer() || type.base != BaseType::Record)) {
        error(ErrorCode::WrongUse, position, text + " is " + (type.isContainer() ? kindOf(type) + " and needs an index before " : type.name() + " and has no field ") + quote(name));
    }
    if (type.isContainer() || type.record == nullptr) {
        checkAll(arguments);
        return {};
    }
    const auto& fields = type.record->fields;
    const auto it = std::ranges::find(fields, toLower(name), [](const Field& field) { return toLower(field.name); });
    if (it == fields.end()) {
        unknownName(name, position, type.name() + " has no field " + quote(name));
        checkAll(arguments);
        return {};
    }
    expression.node = FieldExpression { .record = std::move(base), .field = static_cast<std::size_t>(std::distance(fields.begin(), it)) };
    expression.type = it->type;
    return applyIndex(expression, quote(name), std::move(arguments));
}

auto Checker::checkNode(Expression& expression, IndexExpression& node) -> Type {
    const auto text = nameOf(*node.base);
    auto arguments = std::move(node.arguments);
    auto base = std::move(node.base);
    expression.type = checkOperand(base);
    if (expression.type.isValid() && !expression.type.isContainer()) {
        error(ErrorCode::WrongUse, expression.position, text + " gives " + expression.type.name() + " here, not an array");
        expression.type = {};
    }
    expression.node = std::move(base->node);
    return applyIndex(expression, text, std::move(arguments));
}

auto Checker::checkNode(Expression& expression, UnaryExpression& node) -> Type {
    const auto type = checkValue(node.operand);
    if (!type.isValid()) {
        return {};
    }
    const auto types = findTypes(node.op, type);
    if (!types) {
        error(ErrorCode::TypeMismatch, expression.position, "The operator " + quote(operatorText(node.op)) + " can't be used with " + type.name());
        return {};
    }
    convertTo(node.operand, types->operand);
    if (const auto* value = valueOf(*node.operand)) {
        return replace(expression, apply(node.op, *value));
    }
    return { .base = types->result };
}

auto Checker::checkNode(Expression& expression, BinaryExpression& node) -> Type {
    const auto left = checkValue(node.left);
    const auto right = checkValue(node.right);
    if (!left.isValid() || !right.isValid()) {
        return {};
    }
    const auto types = findTypes(node.op, left, right);
    if (!types) {
        wrongOperands(node.op, expression.position, left, right);
        return {};
    }
    convertTo(node.left, types->operand);
    convertTo(node.right, types->operand);

    const auto isShortCircuit = node.op == BinaryOperator::AndAlso || node.op == BinaryOperator::OrElse;
    const auto* leftValue = valueOf(*node.left);
    const auto* rightValue = valueOf(*node.right);
    if (leftValue != nullptr && rightValue != nullptr) {
        auto value = apply(node.op, *leftValue, *rightValue);
        return replace(expression, isShortCircuit ? convert(*value, types->result) : std::move(value));
    }
    if (isShortCircuit && types->result == BaseType::Integer) {
        // Calculated as Boolean.
        auto inner = std::make_unique<Expression>(expression.position, std::move(expression.node), kBoolean);
        expression.node = ConvertExpression { .operand = std::move(inner) };
    }
    return { .base = types->result };
}

auto Checker::checkNode(Expression& expression, IIfExpression& node) -> Type {
    checkCondition(node.condition);
    const auto whenTrue = checkOperand(node.whenTrue);
    const auto whenFalse = checkOperand(node.whenFalse);
    if (!whenTrue.isValid() || !whenFalse.isValid()) {
        return {};
    }
    if (whenTrue != whenFalse) {
        if (!whenTrue.isNumber() || !whenFalse.isNumber()) {
            error(ErrorCode::TypeMismatch, expression.position, "'IIf' needs two values of the same type, not " + whenTrue.name() + " and " + whenFalse.name());
            return {};
        }
        const auto isDouble = whenTrue.base == BaseType::Double || whenFalse.base == BaseType::Double;
        convertTo(node.whenTrue, isDouble ? BaseType::Double : BaseType::Integer);
        convertTo(node.whenFalse, isDouble ? BaseType::Double : BaseType::Integer);
    }
    const auto type = node.whenTrue->type;
    if (const auto* condition = valueOf(*node.condition); condition != nullptr && condition->is<bool>()) {
        if (const auto* value = valueOf(condition->as<bool>() ? *node.whenTrue : *node.whenFalse)) {
            return replace(expression, *value);
        }
    }
    return type;
}

auto Checker::checkNode(Expression& expression, BoundExpression& node) -> Type {
    const auto type = checkOperand(node.array);
    if (type.isValid() && !type.isArray()) {
        error(ErrorCode::TypeMismatch, expression.position, quote(node.isUpper ? "UBound" : "LBound") + " needs an array, not " + type.name());
        return {};
    }
    return kInteger;
}

// ---------------------------------------------------------------------------
// Names in expressions
// ---------------------------------------------------------------------------

auto Checker::applyIndex(Expression& expression, const std::string& text, Arguments arguments) -> Type {
    const auto type = expression.type;
    if (!arguments || !type.isValid()) {
        checkAll(arguments);
        return type;
    }
    if (!type.isContainer()) {
        error(ErrorCode::WrongUse, expression.position, text + " isn't an array or a function");
        checkAll(arguments);
        return {};
    }
    if (arguments->empty()) {
        return type; // `list()` is the same as `list`.
    }
    if (arguments->size() > 1) {
        error(ErrorCode::Unsupported, expression.position, "Arrays have one dimension");
        checkAll(arguments);
        return {};
    }
    auto index = std::move(arguments->front());
    if (index->isAny) {
        error(ErrorCode::SyntaxError, index->position, "'Any' can't be used here");
    }
    checkAs(index, type.index(), "The index of " + text);
    auto array = std::make_unique<Expression>(expression.position, std::move(expression.node), type);
    expression.node = ElementExpression { .array = std::move(array), .index = std::move(index) };
    return type.element();
}

auto Checker::checkName(Expression& expression, const std::string& name, const Names::Meaning& meaning, Arguments arguments) -> Type {
    if (const auto* symbol = std::get_if<const Names::Symbol*>(&meaning)) {
        return checkSymbol(expression, name, **symbol, std::move(arguments));
    }
    if (const auto* entry = std::get_if<const Environment::Entry*>(&meaning)) {
        return checkHostName(expression, name, **entry, std::move(arguments));
    }
    checkAll(arguments);
    const auto unknown = m_names.isHidden(name) ? quote(name) + " belongs to the main program. Declare it with 'Dim Shared' to use it in a procedure" : "Unknown name " + quote(name);
    if (isFound(meaning, name, expression.position, unknown)) {
        const auto* space = std::get_if<Names::Namespace>(&meaning);
        const std::string_view kind = space != nullptr && m_names.isEnum(*space) ? "an Enum" : "a namespace";
        error(ErrorCode::WrongUse, expression.position, quote(name) + " is " + std::string { kind } + ". Write a name in it, as in " + quote(name + ".Name"));
    }
    return {};
}

auto Checker::checkSymbol(Expression& expression, const std::string& name, const Names::Symbol& symbol, Arguments arguments) -> Type {
    if (const auto* procedure = std::get_if<const Procedure*>(&symbol)) {
        return checkCall(expression, **procedure, std::move(arguments));
    }
    if (const auto* constant = std::get_if<Value>(&symbol)) {
        expression.node = LiteralExpression { .value = *constant };
        expression.type = constant->type();
    } else {
        const auto& variable = std::get<Names::Variable>(symbol);
        expression.node = VariableExpression { .slot = variable.slot, .isShared = variable.isShared };
        expression.type = variable.type;
    }
    return applyIndex(expression, quote(name), std::move(arguments));
}

auto Checker::checkHostName(Expression& expression, const std::string& name, const Environment::Entry& entry, Arguments arguments) -> Type {
    if (const auto* overloads = std::get_if<std::vector<HostFunction>>(&entry)) {
        return checkHostCall(expression, name, *overloads, std::move(arguments));
    }
    if (const auto* variable = std::get_if<HostVariable>(&entry)) {
        expression.node = HostVariableExpression { .variable = variable };
        expression.type = variable->type;
    } else {
        const auto& constant = std::get<Value>(entry);
        expression.node = LiteralExpression { .value = constant };
        expression.type = constant.type();
    }
    return applyIndex(expression, quote(name), std::move(arguments));
}

auto Checker::checkCall(Expression& expression, const Procedure& procedure, Arguments arguments) -> Type {
    checkAll(arguments);
    auto list = std::move(arguments).value_or(std::vector<ExpressionPtr> {});
    if (procedure.hasSignature) {
        fitArguments(procedure.name, procedure.signature, list, expression.position);
    }
    expression.node = CallExpression { .procedure = &procedure, .arguments = std::move(list) };
    return procedure.signature.result;
}

auto Checker::checkHostCall(Expression& expression, const std::string& name, const std::vector<HostFunction>& overloads, Arguments arguments) -> Type {
    checkAll(arguments);
    auto list = std::move(arguments).value_or(std::vector<ExpressionPtr> {});
    const auto* function = &overloads.front();

    if (overloads.size() > 1) {
        if (std::ranges::any_of(list, [](const auto& argument) { return !argument->type.isValid(); })) {
            return {};
        }
        const auto costOf = [&](const HostFunction& candidate) -> std::optional<int> {
            const auto signature = withTypes(candidate.signature, list);
            const auto& parameters = signature.parameters;
            if (list.size() > parameters.size()) {
                return std::nullopt;
            }
            int total = 0;
            for (std::size_t index = 0; index < parameters.size(); index++) {
                if (index >= list.size()) {
                    if (!parameters[index].defaultValue) {
                        return std::nullopt;
                    }
                    continue;
                }
                const auto cost = conversionCost(list[index]->type, parameters[index].type);
                if (!cost || list[index]->isAny != parameters[index].isAny || (*cost != 0 && parameters[index].isByRef && list[index]->isVariable())) {
                    return std::nullopt;
                }
                total += *cost;
            }
            return total;
        };
        std::optional<int> best;
        bool isAmbiguous = false;
        for (const auto& candidate : overloads) {
            const auto cost = costOf(candidate);
            if (!cost || (best && *cost > *best)) {
                continue;
            }
            isAmbiguous = best && *cost == *best;
            best = cost;
            function = &candidate;
        }
        // The most likely mistake when nothing fits.
        const auto wrong = std::ranges::find_if(list, [](const auto& argument) { return !argument->type.isSimple(); });
        const auto takesAny = std::ranges::any_of(overloads, [](const HostFunction& candidate) { return std::ranges::any_of(candidate.signature.parameters, [](const Parameter& parameter) { return !parameter.type.isSimple(); }); });
        if (!best && wrong != list.end() && !takesAny) {
            const auto& type = (*wrong)->type;
            if (type.isContainer()) {
                error(ErrorCode::WrongUse, (*wrong)->position, type.isArray() ? "An array needs an index here" : "A dictionary needs an index here");
            } else {
                error(ErrorCode::TypeMismatch, (*wrong)->position, quote(name) + " can't use " + type.name());
            }
            return {};
        }
        if (!best || isAmbiguous) {
            const auto types = typesOf(list);
            if (isAmbiguous) {
                error(ErrorCode::AmbiguousCall, expression.position, "Several forms of " + quote(name) + " fit the arguments (" + types + ")");
            } else {
                error(ErrorCode::TypeMismatch, expression.position, "No form of " + quote(name) + " fits the arguments (" + types + ")");
            }
            return {};
        }
    }

    fitArguments(name, withTypes(function->signature, list), list, expression.position);
    expression.node = HostCallExpression { .function = function, .arguments = std::move(list) };
    return function->signature.result;
}

auto Checker::checkStatementCall(Expression& expression, const std::string& name, Arguments arguments) -> Type {
    const auto* overloads = m_environment.findStatement(name);
    if (overloads == nullptr) {
        checkAll(arguments);
        error(ErrorCode::UnknownName, expression.position, quote(name) + " can't be used in this script");
        return {};
    }
    const auto count = arguments->size();
    const auto type = checkHostCall(expression, name, *overloads, std::move(arguments));
    const auto* call = expression.as<HostCallExpression>();
    for (std::size_t index = 0; call != nullptr && index < std::min(count, call->arguments.size()); index++) {
        const auto& parameter = call->function->signature.parameters[index];
        if (const auto& argument = *call->arguments[index]; parameter.isByRef && argument.type.isValid() && !argument.isVariable()) {
            error(ErrorCode::NotAssignable, argument.position, "Argument " + quote(parameter.name) + " of " + quote(name) + " has to be a variable");
        }
    }
    return type;
}

void Checker::fitArguments(const std::string& name, const Signature& signature, std::vector<ExpressionPtr>& arguments, const Position position) {
    const auto& parameters = signature.parameters;
    const auto required = static_cast<std::size_t>(std::ranges::count_if(parameters, [](const auto& parameter) { return !parameter.defaultValue; }));
    const auto isTooFew = arguments.size() < required;
    if (isTooFew || arguments.size() > parameters.size()) {
        std::string range;
        if (required != parameters.size()) {
            range = isTooFew ? "at least " : "at most ";
        }
        error(ErrorCode::ArgumentCount, position, quote(name) + " needs " + range + countText(isTooFew ? required : parameters.size()) + ", found " + std::to_string(arguments.size()));
        return;
    }
    for (std::size_t index = 0; index < parameters.size(); index++) {
        const auto& parameter = parameters[index];
        if (index >= arguments.size()) {
            arguments.push_back(std::make_unique<Expression>(position, LiteralExpression { .value = *parameter.defaultValue }, parameter.type));
            continue;
        }
        auto& argument = arguments[index];
        const auto where = "Argument " + quote(parameter.name) + " of " + quote(name);
        if (argument->isAny != parameter.isAny) {
            error(ErrorCode::SyntaxError, argument->position, argument->isAny ? "'Any' can't be used here" : where + " needs 'Any' in front");
            continue;
        }
        if (parameter.isByRef && argument->type.isNumber() && parameter.type.isNumber() && argument->type != parameter.type && argument->isVariable()) {
            error(ErrorCode::TypeMismatch, argument->position, where + " is passed by reference and has to be " + parameter.type.name() + ", not " + argument->type.name());
            continue;
        }
        convertTo(argument, parameter.type, where);
    }
}

void Checker::checkAll(Arguments& arguments) {
    if (arguments) {
        for (auto& argument : *arguments) {
            checkOperand(argument);
        }
    }
}

// ---------------------------------------------------------------------------
// Conversions and constants
// ---------------------------------------------------------------------------

void Checker::wrongOperands(const BinaryOperator op, const Position position, const Type& left, const Type& right) {
    auto message = "The operator " + quote(operatorText(op)) + " can't be used with " + left.name() + " and " + right.name();
    if (op == BinaryOperator::Add && left.isSimple() && right.isSimple() && (left.base == BaseType::String || right.base == BaseType::String)) {
        message += ", use '&' to join them as text";
    }
    error(ErrorCode::TypeMismatch, position, std::move(message));
}

void Checker::convertTo(ExpressionPtr& expression, const Type& target, const std::string_view where) {
    if (expression == nullptr || !expression->type.isValid() || !target.isValid() || expression->type == target) {
        return;
    }
    if (!expression->type.isNumber() || !target.isNumber()) {
        error(ErrorCode::TypeMismatch, expression->position, std::string { where } + " has to be " + target.name() + ", not " + expression->type.name());
        return;
    }
    convertTo(expression, target.base);
}

void Checker::convertTo(ExpressionPtr& expression, const BaseType target) {
    if (expression->type.base == target) {
        return;
    }
    if (const auto* literal = expression->as<LiteralExpression>()) {
        expression->type = replace(*expression, convert(literal->value, target));
        return;
    }
    if (auto* inner = expression->as<ConvertExpression>(); inner != nullptr && inner->operand->type.base == BaseType::Boolean && target == BaseType::Boolean) {
        auto operand = std::move(inner->operand);
        expression = std::move(operand); // As in `If a AndAlso b`, which is an Integer.
        return;
    }
    const auto position = expression->position;
    expression = std::make_unique<Expression>(position, ConvertExpression { .operand = std::move(expression) }, Type { .base = target });
}

auto Checker::replace(Expression& expression, std::expected<Value, ErrorCode> value) -> Type {
    if (!value) {
        error(value.error(), expression.position, describe(value.error()));
        return {};
    }
    if (value->is<std::string>()) {
        // A few constants made of each other would be enough to fill the memory.
        constexpr std::size_t kMost = std::size_t { 16 } * 1024 * 1024;
        m_calculatedText += value->as<std::string>().size();
        if (m_calculatedText > kMost) {
            error(ErrorCode::OutOfMemory, expression.position, "The constant texts of the script are too long");
            return {};
        }
    }
    const auto type = value->type();
    expression.node = LiteralExpression { .value = *std::move(value) };
    return type;
}

auto Checker::constantOf(const ExpressionPtr& expression, const std::string_view where) -> std::optional<Value> {
    if (expression == nullptr || !expression->type.isValid()) {
        return std::nullopt;
    }
    if (const auto* literal = expression->as<LiteralExpression>()) {
        return literal->value;
    }
    error(ErrorCode::NotConstant, expression->position, std::string { where } + " has to be a constant");
    return std::nullopt;
}

auto Checker::nameOf(const Expression& expression) -> std::string {
    if (const auto* name = expression.as<NameExpression>()) {
        return quote(name->name);
    }
    if (const auto* member = expression.as<MemberExpression>()) {
        return quote(member->name);
    }
    if (const auto* element = expression.as<IndexExpression>()) {
        return nameOf(*element->base);
    }
    return "This expression";
}
