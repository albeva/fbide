//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "EphemeralProject.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "document/Document.hpp"
#include "document/DocumentType.hpp"

using namespace fbide;

EphemeralProject::EphemeralProject(CompilerConfigCatalog& catalog)
: ProjectBase(catalog) {}

EphemeralProject::~EphemeralProject() = default;

auto EphemeralProject::adopt(std::unique_ptr<Document> doc) -> Document* {
    auto* ptr = doc.get();
    m_entries.push_back({ .doc = std::move(doc), .configuration = std::nullopt, .artefact = {} });
    ptr->bindToProject(this);
    return ptr;
}

void EphemeralProject::remove(Document* doc) {
    release(doc).reset();
}

auto EphemeralProject::release(const Document* doc) -> std::unique_ptr<Document> {
    if (m_active == doc) {
        m_active = nullptr;
    }
    const auto it = find(doc);
    if (it == m_entries.end()) {
        return nullptr;
    }
    auto released = std::move(it->doc);
    m_entries.erase(it);
    return released;
}

auto EphemeralProject::find(const Document* doc) const -> std::vector<Entry>::const_iterator {
    return std::ranges::find_if(m_entries, [doc](const Entry& entry) { return entry.doc.get() == doc; });
}

auto EphemeralProject::find(const Document* doc) -> std::vector<Entry>::iterator {
    return std::ranges::find_if(m_entries, [doc](const Entry& entry) { return entry.doc.get() == doc; });
}

void EphemeralProject::setActive(Document* doc) {
    m_active = doc;
}

auto EphemeralProject::getDocuments() const -> std::vector<Document*> {
    std::vector<Document*> result;
    result.reserve(m_entries.size());
    for (const auto& entry : m_entries) {
        result.push_back(entry.doc.get());
    }
    return result;
}

auto EphemeralProject::getArtefact(const Document& doc) const -> std::filesystem::path {
    const auto it = find(&doc);
    return it != m_entries.end() ? it->artefact : std::filesystem::path {};
}

void EphemeralProject::setArtefact(const Document& doc, const std::filesystem::path& path) {
    if (const auto it = find(&doc); it != m_entries.end()) {
        it->artefact = path;
    }
}

auto EphemeralProject::getConfigurationSlug(const Document& doc) const -> std::optional<wxString> {
    const auto it = find(&doc);
    return it != m_entries.end() ? it->configuration : std::nullopt;
}

void EphemeralProject::setConfigurationSlug(const Document& doc, std::optional<wxString> slug) {
    if (const auto it = find(&doc); it != m_entries.end()) {
        it->configuration = std::move(slug);
    }
}

auto EphemeralProject::getSources() const -> std::vector<Document*> {
    // Build targets the focused standalone file — and only when it is
    // FreeBASIC (other types aren't compilable).
    if (m_active != nullptr && m_active->getType() == DocumentType::FreeBASIC) {
        return { m_active };
    }
    return {};
}

auto EphemeralProject::getMenuConfigurations(const wxString& alwaysInclude) const
    -> std::vector<const ResolvedCompilerConfig*> {
    if (m_active != nullptr && m_active->getType() == DocumentType::FreeBASIC) {
        return catalog().menuConfigs(alwaysInclude);
    }
    return {};
}

auto EphemeralProject::getCapabilities() const -> std::uint8_t {
    if (m_active != nullptr && m_active->getType() == DocumentType::FreeBASIC) {
        return +Capability::Compile | +Capability::CompileAndRun | +Capability::Run | +Capability::QuickRun;
    }
    return 0;
}
