//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "SymbolBrowser.hpp"
#include "analyses/symbols/SymbolTable.hpp"
#include "app/Context.hpp"
#include "document/Document.hpp"
#include "document/DocumentManager.hpp"
#include "editor/Editor.hpp"
#include "ui/ArtiProvider.hpp"
#include "ui/UIManager.hpp"
#include "utils/PathConversions.hpp"
#include "workspace/WorkspaceManager.hpp"
using namespace fbide;

namespace {
using ApiGetter = const std::vector<Symbol>& (SymbolTable::*)() const;

/// One symbol bucket an included file contributes, in display order. `freeOnly`
/// skips method-qualified symbols — those stay nested under their owning type.
struct ApiBucket {
    SymbolKind kind;
    ApiGetter getter;
    bool freeOnly;
};
constexpr ApiBucket kApiBuckets[] = {
    { SymbolKind::Type, &SymbolTable::getTypes, false },
    { SymbolKind::TypeAlias, &SymbolTable::getTypeAliases, false },
    { SymbolKind::Union, &SymbolTable::getUnions, false },
    { SymbolKind::Enum, &SymbolTable::getEnums, false },
    { SymbolKind::Sub, &SymbolTable::getSubs, true },
    { SymbolKind::Function, &SymbolTable::getFunctions, true },
    { SymbolKind::Operator, &SymbolTable::getOperators, true },
    { SymbolKind::Property, &SymbolTable::getProperties, true },
    { SymbolKind::Macro, &SymbolTable::getMacros, false },
};
} // namespace

auto fbide::parseSymbolFilter(const wxString& query) -> std::vector<wxString> {
    std::vector<wxString> words;
    wxStringTokenizer tokenizer(query, " \t\r\n", wxTOKEN_STRTOK);
    while (tokenizer.HasMoreTokens()) {
        words.push_back(tokenizer.GetNextToken().Lower());
    }
    return words;
}

auto fbide::symbolFilterMatches(const std::vector<wxString>& words, const wxString& haystack) -> bool {
    return std::ranges::all_of(words, [&](const wxString& word) { return haystack.Contains(word); });
}

auto fbide::definedSymbolNames(const std::vector<Symbol>& bucket) -> std::unordered_set<std::string> {
    std::unordered_set<std::string> names;
    for (const auto& sym : bucket) {
        if (!sym.declaration) {
            names.insert(sym.name.Lower().utf8_string());
        }
    }
    return names;
}

auto fbide::isRedundantDeclaration(const Symbol& sym, const std::unordered_set<std::string>& defined) -> bool {
    // FreeBASIC names are case-insensitive: `Declare Sub FOO` declares `Sub foo`.
    return sym.declaration && defined.contains(sym.name.Lower().utf8_string());
}

wxBEGIN_EVENT_TABLE(SymbolBrowser, wxTreeCtrl)
    EVT_TREE_ITEM_ACTIVATED(wxID_ANY, SymbolBrowser::onItemActivated)
    EVT_TREE_ITEM_EXPANDING(wxID_ANY, SymbolBrowser::onItemExpanding)
wxEND_EVENT_TABLE()

auto SymbolBrowser::kindKeywords(const SymbolKind kind) -> wxString {
    switch (kind) {
    case SymbolKind::Sub:
        return "sub";
    case SymbolKind::Function:
        return "function";
    case SymbolKind::Constructor:
        return "constructor";
    case SymbolKind::Destructor:
        return "destructor";
    case SymbolKind::Operator:
        return "operator";
    case SymbolKind::Property:
        return "property properties";
    case SymbolKind::Type:
        return "type udt";
    case SymbolKind::Union:
        return "union";
    case SymbolKind::Enum:
        return "enum";
    case SymbolKind::Macro:
        return "macro";
    case SymbolKind::Include:
        return "include";
    case SymbolKind::TypeAlias:
        return "alias typedef";
    }
    return {};
}

auto SymbolBrowser::kindLocaleLabel(const SymbolKind kind) const -> const wxString& {
    // Memoized at construction — `passesFilter` calls this per symbol per
    // keystroke, and a live `tr()` lookup each time is wasteful. The locale
    // never changes mid-session (a language change restarts the IDE).
    return m_kindLabels[static_cast<std::size_t>(kind)];
}

auto SymbolBrowser::localeLabelFor(const SymbolKind kind) const -> wxString {
    switch (kind) {
    case SymbolKind::Sub:
        return m_ctx.tr("sidebar.symbols.subs");
    case SymbolKind::Function:
        return m_ctx.tr("sidebar.symbols.functions");
    case SymbolKind::Constructor:
        return m_ctx.tr("sidebar.symbols.constructors");
    case SymbolKind::Destructor:
        return m_ctx.tr("sidebar.symbols.destructors");
    case SymbolKind::Operator:
        return m_ctx.tr("sidebar.symbols.operators");
    case SymbolKind::Property:
        return m_ctx.tr("sidebar.symbols.properties");
    case SymbolKind::Type:
        return m_ctx.tr("sidebar.symbols.types");
    case SymbolKind::Union:
        return m_ctx.tr("sidebar.symbols.unions");
    case SymbolKind::Enum:
        return m_ctx.tr("sidebar.symbols.enums");
    case SymbolKind::Macro:
        return m_ctx.tr("sidebar.symbols.macros");
    case SymbolKind::Include:
        return m_ctx.tr("sidebar.symbols.includes");
    case SymbolKind::TypeAlias:
        return m_ctx.tr("sidebar.symbols.aliases");
    }
    return {};
}

auto SymbolBrowser::filterHaystack(const wxString& name, SymbolKind kind) const -> wxString {
    // Owner-qualified names (`Owner.member`) carry the owning UDT, so a
    // member also matches when its type name is searched for.
    wxString haystack = name;
    haystack << ' ' << kindKeywords(kind) << ' ' << kindLocaleLabel(kind);
    return haystack.Lower();
}

auto SymbolBrowser::passesFilter(const wxString& name, SymbolKind kind) const -> bool {
    if (m_filterWords.empty()) {
        return true;
    }
    return symbolFilterMatches(m_filterWords, filterHaystack(name, kind));
}

auto SymbolBrowser::sourceTables() const -> std::vector<const SymbolTable*> {
    std::vector<const SymbolTable*> tables;
    if (m_currentTable != nullptr) {
        tables.push_back(m_currentTable.get());
        for (const auto& imported : m_currentImported) {
            if (imported != nullptr) {
                tables.push_back(imported.get());
            }
        }
    }
    return tables;
}

void SymbolBrowser::appendBucket(
    SymbolKind kind,
    const wxString& label,
    BucketGetter getter
) {
    // Only the current document's symbols appear at top level; imported symbols
    // are nested under their include in the Includes group. Method-qualified
    // symbols are nested under their owning type instead.
    const auto isFreeStanding = [](const Symbol& sym) { return symbolOwner(sym).empty(); };
    const auto& bucket = (m_currentTable.get()->*getter)();

    // A `Declare` and its definition are one procedure: list it once, as the
    // definition, so activating it navigates to the body.
    const auto defined = definedSymbolNames(bucket);
    std::vector<std::size_t> kept;
    for (std::size_t idx = 0; idx < bucket.size(); idx++) {
        if (isFreeStanding(bucket[idx]) && !isRedundantDeclaration(bucket[idx], defined)
            && passesFilter(bucket[idx].name, kind)) {
            kept.push_back(idx);
        }
    }
    if (kept.empty()) {
        return;
    }

    const auto image = static_cast<int>(kind);
    const auto folder = AppendItem(GetRootItem(), label, image, image);
    SetItemBold(folder, true);
    for (const auto idx : kept) {
        const auto id = AppendItem(folder, bucket[idx].name, image, image, nullptr);
        m_entries[id.GetID()] = { .tableIndex = 0, .kind = kind, .index = idx };
    }
    Expand(folder);
}

auto SymbolBrowser::memberLabel(const Symbol& sym) const -> wxString {
    switch (sym.kind) {
    case SymbolKind::Constructor:
        return m_ctx.tr("sidebar.symbols.constructor");
    case SymbolKind::Destructor:
        return m_ctx.tr("sidebar.symbols.destructor");
    default:
        // `Owner.member` → bare member name.
        return sym.name.AfterLast('.');
    }
}

void SymbolBrowser::appendTypeTree(const wxString& label) {
    const auto& types = m_currentTable->getTypes();
    if (types.empty()) {
        return;
    }

    constexpr auto typeImage = static_cast<int>(SymbolKind::Type);

    // One nested member, paired with the flat-vector slot it navigates to.
    struct Member {
        SymbolKind kind;
        std::size_t index;
        int line;
        wxString label;
    };
    // A type that survived the filter, paired with its surviving members.
    struct TypeNode {
        std::size_t typeIdx;
        std::vector<Member> members;
    };

    std::vector<TypeNode> kept;
    for (std::size_t typeIdx = 0; typeIdx < types.size(); typeIdx++) {
        const auto& type = types[typeIdx];
        // A matching UDT pulls in all of its members; otherwise each member must
        // match the filter on its own.
        const bool typePasses = passesFilter(type.name, SymbolKind::Type);

        std::vector<Member> members;
        const auto gather = [&](SymbolKind kind, const std::vector<Symbol>& bucket) {
            for (std::size_t idx = 0; idx < bucket.size(); idx++) {
                const auto& sym = bucket[idx];
                if (symbolOwner(sym) != type.name) {
                    continue;
                }
                if (!typePasses && !passesFilter(sym.name, kind)) {
                    continue;
                }
                members.push_back({ .kind = kind,
                    .index = idx,
                    .line = sym.line,
                    .label = memberLabel(sym) });
            }
        };
        gather(SymbolKind::Sub, m_currentTable->getSubs());
        gather(SymbolKind::Function, m_currentTable->getFunctions());
        gather(SymbolKind::Constructor, m_currentTable->getConstructors());
        gather(SymbolKind::Destructor, m_currentTable->getDestructors());
        gather(SymbolKind::Operator, m_currentTable->getOperators());
        gather(SymbolKind::Property, m_currentTable->getProperties());

        if (!typePasses && members.empty()) {
            continue;
        }
        // Source order — members come from per-kind vectors, so sort by line.
        std::ranges::sort(members, {}, &Member::line);
        kept.push_back({ .typeIdx = typeIdx, .members = std::move(members) });
    }
    if (kept.empty()) {
        return;
    }

    // A synthetic owner (negative line) is a type whose methods are defined
    // here but which is declared elsewhere — typically in an included `.bi`.
    // Resolve it against the include closure so it still navigates to its
    // declaration; only a type declared nowhere stays a group header.
    const auto tables = sourceTables();
    const auto findDeclaration = [&tables](const wxString& name) -> std::optional<Entry> {
        for (std::size_t ti = 1; ti < tables.size(); ti++) { // [0] is this document
            const auto& imported = tables[ti]->getTypes();
            for (std::size_t idx = 0; idx < imported.size(); idx++) {
                if (imported[idx].line >= 0 && imported[idx].name.IsSameAs(name, false)) {
                    return Entry { .tableIndex = ti, .kind = SymbolKind::Type, .index = idx };
                }
            }
        }
        return std::nullopt;
    };

    const auto folder = AppendItem(GetRootItem(), label, typeImage, typeImage);
    SetItemBold(folder, true);
    for (const auto& typeNode : kept) {
        const auto& type = types[typeNode.typeIdx];
        const auto node = AppendItem(folder, type.name, typeImage, typeImage);
        if (type.line >= 0) {
            m_entries[node.GetID()] = { .tableIndex = 0, .kind = SymbolKind::Type, .index = typeNode.typeIdx };
        } else if (const auto declared = findDeclaration(type.name)) {
            m_entries[node.GetID()] = *declared;
        }
        for (const auto& member : typeNode.members) {
            const auto image = static_cast<int>(member.kind);
            const auto leaf = AppendItem(node, member.label, image, image, nullptr);
            m_entries[leaf.GetID()] = { .tableIndex = 0, .kind = member.kind, .index = member.index };
        }
        Expand(node);
    }
    Expand(folder);
}

auto SymbolBrowser::collectIncludeApi(const SymbolTable& table, const bool all) const -> std::vector<ApiSym> {
    std::vector<ApiSym> out;
    for (const auto& bucket : kApiBuckets) {
        const auto& vec = (table.*bucket.getter)();
        const auto defined = definedSymbolNames(vec);
        for (std::size_t idx = 0; idx < vec.size(); idx++) {
            if (bucket.freeOnly && !symbolOwner(vec[idx]).empty()) {
                continue;
            }
            if (isRedundantDeclaration(vec[idx], defined)) {
                continue;
            }
            if (!all && !passesFilter(vec[idx].name, bucket.kind)) {
                continue;
            }
            out.push_back({ .kind = bucket.kind, .index = idx, .name = vec[idx].name });
        }
    }
    return out;
}

auto SymbolBrowser::includeHasApi(const SymbolTable& table, const bool all) const -> bool {
    for (const auto& bucket : kApiBuckets) {
        const auto& vec = (table.*bucket.getter)();
        for (const auto& sym : vec) {
            if (bucket.freeOnly && !symbolOwner(sym).empty()) {
                continue;
            }
            if (!all && !passesFilter(sym.name, bucket.kind)) {
                continue;
            }
            return true;
        }
    }
    return false;
}

void SymbolBrowser::appendIncludes(
    const wxString& label,
    const std::vector<Include>& includes
) {
    if (m_currentTable == nullptr) {
        return;
    }
    // Same index space dispatch() resolves against, so a leaf's tableIndex maps
    // back to the right table (sourceTables() filters nulls; [0] is the document).
    const auto tables = sourceTables();

    constexpr auto image = static_cast<int>(SymbolKind::Include);
    wxTreeItemId folder; // created lazily, once an include survives the filter

    // Resolved imported tables keyed by file name (first match wins, mirroring
    // the original ascending scan) so each directive matches in O(1) rather than
    // re-scanning every table per include.
    std::unordered_map<std::string, std::pair<std::size_t, const SymbolTable*>> tableByName;
    tableByName.reserve(tables.size());
    for (std::size_t ti = 1; ti < tables.size(); ti++) { // skip [0] = the document
        tableByName.try_emplace(toUtf8(tables[ti]->getSourcePath().filename()), ti, tables[ti]);
    }

    for (std::size_t idx = 0; idx < includes.size(); idx++) {
        const bool pathMatches = passesFilter(includes[idx].path, SymbolKind::Include);

        // Match this directive to its resolved imported table by file name.
        const auto wantedName = toUtf8(toFsPath(includes[idx].path).filename());
        const SymbolTable* importedTable = nullptr;
        std::size_t tableIndex = 0;
        if (const auto it = tableByName.find(wantedName); it != tableByName.end()) {
            tableIndex = it->second.first;
            importedTable = it->second.second;
        }

        // An include's symbols can be numerous; only check whether any are
        // visible here and build the leaves lazily on first expand.
        const bool hasApi = importedTable != nullptr && includeHasApi(*importedTable, pathMatches);
        if (!pathMatches && !hasApi) {
            continue; // neither the include nor any of its symbols match the filter
        }

        if (!folder.IsOk()) {
            folder = AppendItem(GetRootItem(), label, image, image);
            SetItemBold(folder, true);
        }
        const auto node = AppendItem(folder, includes[idx].path, image, image);
        m_entries[node.GetID()] = {
            .tableIndex = 0,
            .kind = SymbolKind::Include,
            .index = idx,
            .importedTableIndex = tableIndex,
        };
        // Advertise an expander when there is something to show; the leaves are
        // populated by onItemExpanding. The node stays collapsed.
        SetItemHasChildren(node, hasApi);
    }
    if (folder.IsOk()) {
        Expand(folder);
    }
}

void SymbolBrowser::onItemExpanding(wxTreeEvent& event) {
    event.Skip();
    const auto node = event.GetItem();
    if (!node.IsOk() || m_currentTable == nullptr) {
        return;
    }
    const auto iter = m_entries.find(node.GetID());
    if (iter == m_entries.end() || iter->second.kind != SymbolKind::Include) {
        return; // groups, types and leaves are populated eagerly
    }
    if (GetChildrenCount(node, false) > 0) {
        return; // populated on a prior expand
    }
    const Entry& entry = iter->second;
    const auto tables = sourceTables();
    if (entry.importedTableIndex == 0 || entry.importedTableIndex >= tables.size()) {
        return;
    }

    // Recompute the filter state appendIncludes used so the leaves agree with
    // the expander it advertised (a filter change rebuilds the whole tree, so
    // m_filterWords is unchanged since the node was created).
    const auto& includes = m_currentTable->getIncludes();
    const bool pathMatches = entry.index < includes.size()
                          && passesFilter(includes[entry.index].path, SymbolKind::Include);

    for (const auto& sym : collectIncludeApi(*tables[entry.importedTableIndex], pathMatches)) {
        const auto symImage = static_cast<int>(sym.kind);
        const auto leaf = AppendItem(node, sym.name, symImage, symImage, nullptr);
        m_entries[leaf.GetID()] = { .tableIndex = entry.importedTableIndex, .kind = sym.kind, .index = sym.index };
    }
}

SymbolBrowser::SymbolBrowser(Context& ctx, wxWindow* parent)
: wxTreeCtrl(
      parent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
      wxTR_HAS_BUTTONS | wxTR_HIDE_ROOT | wxTR_SINGLE | wxTR_LINES_AT_ROOT
  )
, m_ctx(ctx) {
    wxTreeCtrl::AddRoot(wxEmptyString);

    // Image list — one bitmap per SymbolKind. Indices match the enum so
    // appendBucket can use static_cast<int>(kind) directly. AssignImageList
    // transfers ownership to the tree.
    constexpr std::array kIconKinds = {
        SymbolKind::Sub,
        SymbolKind::Function,
        SymbolKind::Constructor,
        SymbolKind::Destructor,
        SymbolKind::Operator,
        SymbolKind::Property,
        SymbolKind::Type,
        SymbolKind::Union,
        SymbolKind::Enum,
        SymbolKind::Macro,
        SymbolKind::Include,
        SymbolKind::TypeAlias,
    };
    const auto& art = m_ctx.getUIManager().getArtProvider();
    const auto sample = art.getBitmap(SymbolKind::Sub);
    const int iconW = sample.IsOk() ? sample.GetWidth() : 16;
    const int iconH = sample.IsOk() ? sample.GetHeight() : 16;
    const auto images = make_unowned<wxImageList>(iconW, iconH, true, static_cast<int>(kIconKinds.size()));
    for (const auto kind : kIconKinds) {
        images->Add(art.getBitmap(kind));
    }
    AssignImageList(images);

    // Memoize the localized kind labels once — passesFilter reads them per
    // symbol per keystroke (see kindLocaleLabel).
    for (std::size_t i = 0; i < m_kindLabels.size(); i++) {
        m_kindLabels[i] = localeLabelFor(static_cast<SymbolKind>(i));
    }
}

void SymbolBrowser::setSymbols(const Document* doc) {
    auto table = doc != nullptr ? doc->getSymbolTable() : nullptr;
    auto imported = doc != nullptr ? doc->getImportedTables()
                                   : std::vector<std::shared_ptr<const SymbolTable>> {};
    // The tree renders the document plus its #include closure, so rebuild when
    // either changes — hash the own symbols combined with each import's.
    const auto closureHash = [](const SymbolTable* tbl,
                                 const std::vector<std::shared_ptr<const SymbolTable>>& imp) -> std::size_t {
        if (tbl == nullptr) {
            return 0;
        }
        constexpr std::size_t kMix = sizeof(std::size_t) >= 8 ? 0x9e3779b97f4a7c15ULL : 0x9e3779b9UL;
        std::size_t hash = tbl->getHash();
        for (const auto& imp_table : imp) {
            if (imp_table != nullptr) {
                hash ^= imp_table->getHash() + kMix + (hash << 6) + (hash >> 2);
            }
        }
        return hash;
    };
    const bool changed = m_currentTable == nullptr
                      || closureHash(m_currentTable.get(), m_currentImported) != closureHash(table.get(), imported);
    m_currentTable = std::move(table);
    m_currentImported = std::move(imported);

    if (m_currentTable == nullptr) {
        clearTree();
    } else if (changed) {
        rebuild();
    }
}

void SymbolBrowser::setFilter(const wxString& query) {
    auto words = parseSymbolFilter(query);
    if (words == m_filterWords) {
        return;
    }
    m_filterWords = std::move(words);
    if (m_currentTable != nullptr) {
        rebuild();
    }
}

void SymbolBrowser::clearTree() {
    m_entries.clear();
    DeleteAllItems();
    AddRoot(wxEmptyString);
}

void SymbolBrowser::rebuild() {
    // Repopulating a native wxTreeCtrl (DeleteAllItems + AppendItem + Expand)
    // pulls keyboard focus onto the control on MSW. A rebuild runs on a
    // background intellisense result while the user is typing in the editor,
    // so the browser must never steal focus — capture whatever window holds
    // it and restore it if the rebuild moved it.
    wxWindow* const priorFocus = wxWindow::FindFocus();

    {
        const auto thaw = FreezeLock(this);

        clearTree();
        appendIncludes(m_ctx.tr("sidebar.symbols.includes"), m_currentTable->getIncludes());
        appendTypeTree(m_ctx.tr("sidebar.symbols.types"));
        appendBucket(SymbolKind::TypeAlias, m_ctx.tr("sidebar.symbols.aliases"), &SymbolTable::getTypeAliases);
        appendBucket(SymbolKind::Sub, m_ctx.tr("sidebar.symbols.subs"), &SymbolTable::getSubs);
        appendBucket(SymbolKind::Function, m_ctx.tr("sidebar.symbols.functions"), &SymbolTable::getFunctions);
        appendBucket(SymbolKind::Operator, m_ctx.tr("sidebar.symbols.operators"), &SymbolTable::getOperators);
        appendBucket(SymbolKind::Union, m_ctx.tr("sidebar.symbols.unions"), &SymbolTable::getUnions);
        appendBucket(SymbolKind::Enum, m_ctx.tr("sidebar.symbols.enums"), &SymbolTable::getEnums);
        appendBucket(SymbolKind::Macro, m_ctx.tr("sidebar.symbols.macros"), &SymbolTable::getMacros);
    }

    if (priorFocus != nullptr && wxWindow::FindFocus() != priorFocus) {
        priorFocus->SetFocus();
    }
}

void SymbolBrowser::onItemActivated(wxTreeEvent& event) {
    const auto item = event.GetItem();
    if (!item.IsOk() || m_currentTable == nullptr) {
        return;
    }

    const auto iter = m_entries.find(item.GetID());
    if (iter == m_entries.end()) {
        return;
    }

    dispatch(iter->second);
}

void SymbolBrowser::dispatch(const Entry& entry) {
    // Resolve the table live (never store a raw pointer in the entry — the table
    // can be replaced without a rebuild on a hash-equal swap). Bounds-checked
    // against the rare case the structure shifted under a skipped rebuild.
    const auto tables = sourceTables();
    if (entry.tableIndex >= tables.size()) {
        return;
    }
    const SymbolTable* const table = tables[entry.tableIndex];
    const bool isCurrent = entry.tableIndex == 0;

    // Navigate to a symbol's line. Own-document symbols use the active editor;
    // imported ones open their source file first.
    const auto gotoSymbol = [this, table, isCurrent](const std::vector<Symbol>& vec, const std::size_t idx) {
        if (idx >= vec.size()) {
            return;
        }
        const int line = vec[idx].line;
        const auto path = table->getSourcePath();
        CallAfter([this, line, isCurrent, path]() {
            auto& docMgr = m_ctx.getDocumentManager();
            auto* doc = (isCurrent || path.empty()) ? docMgr.getActive() : m_ctx.getWorkspaceManager().openFile(path);
            if (doc == nullptr) {
                return;
            }
            auto* editor = doc->getEditor();
            if (editor == nullptr) {
                return;
            }
            editor->EnsureVisible(line);
            editor->GotoLine(line);
            editor->SetFirstVisibleLine(editor->VisibleFromDocLine(line));
            editor->SetFocus();
        });
    };

    switch (entry.kind) {
    case SymbolKind::Include: {
        if (entry.index >= table->getIncludes().size()) {
            return;
        }
        const wxString path = table->getIncludes()[entry.index].path;
        CallAfter([this, path]() {
            auto& docMgr = m_ctx.getDocumentManager();
            const auto* origin = docMgr.getActive();
            if (origin == nullptr) {
                return;
            }
            docMgr.openInclude(*origin, path);
        });
        return;
    }
    case SymbolKind::Sub:
        gotoSymbol(table->getSubs(), entry.index);
        break;
    case SymbolKind::Function:
        gotoSymbol(table->getFunctions(), entry.index);
        break;
    case SymbolKind::Constructor:
        gotoSymbol(table->getConstructors(), entry.index);
        break;
    case SymbolKind::Destructor:
        gotoSymbol(table->getDestructors(), entry.index);
        break;
    case SymbolKind::Operator:
        gotoSymbol(table->getOperators(), entry.index);
        break;
    case SymbolKind::Property:
        gotoSymbol(table->getProperties(), entry.index);
        break;
    case SymbolKind::Type:
        gotoSymbol(table->getTypes(), entry.index);
        break;
    case SymbolKind::TypeAlias:
        gotoSymbol(table->getTypeAliases(), entry.index);
        break;
    case SymbolKind::Union:
        gotoSymbol(table->getUnions(), entry.index);
        break;
    case SymbolKind::Enum:
        gotoSymbol(table->getEnums(), entry.index);
        break;
    case SymbolKind::Macro:
        gotoSymbol(table->getMacros(), entry.index);
        break;
    }
}
