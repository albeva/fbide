//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ProjectOptions.hpp"
#include <wx/ffile.h>
#include <wx/sstream.h>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif
#include "utils/PathConversions.hpp"

using namespace fbide;
namespace fs = std::filesystem;

namespace {
constexpr auto kConfigurations = "/configurations/";
} // namespace

auto ProjectOptions::getConfiguration(const BuildTarget::Id id) const -> wxString {
    const auto it = configurations.find(id);
    return it != configurations.end() ? it->second : wxString {};
}

void ProjectOptions::setConfiguration(const BuildTarget::Id id, const wxString& slug) {
    if (slug.empty()) {
        configurations.erase(id);
    } else {
        configurations[id] = slug;
    }
}

auto ProjectOptions::load(const fs::path& path) -> ProjectOptions {
    ProjectOptions options;
    if (std::error_code ec; !fs::exists(path, ec)) {
        return options;
    }
    wxFFileInputStream in(toWxString(path));
    if (!in.IsOk()) {
        return options;
    }
    wxFileConfig cfg(in, wxConvUTF8);
    cfg.SetExpandEnvVars(false); // '$' and '%' are for the program
    options.project = BuildDependency::Id::parse(cfg.Read("/project", wxEmptyString)).value_or(BuildDependency::Id {});
    options.target = BuildTarget::Id::parse(cfg.Read("/target", wxEmptyString)).value_or(BuildTarget::Id {});
    options.parameters = cfg.Read("/parameters", wxEmptyString);

    cfg.SetPath(kConfigurations);
    wxString key;
    long cookie = 0;
    for (bool more = cfg.GetFirstEntry(key, cookie); more; more = cfg.GetNextEntry(key, cookie)) {
        const bool isDefault = key.IsSameAs(kDefaultTargetKey, false);
        if (const auto id = isDefault ? BuildTarget::Id {} : BuildTarget::Id::parse(key); isDefault || id) {
            options.setConfiguration(isDefault ? BuildTarget::Id {} : *id, cfg.Read(key, wxEmptyString));
        }
    }
    return options;
}

auto ProjectOptions::save(const fs::path& path) const -> bool {
    wxFileConfig cfg(wxEmptyString, wxEmptyString, wxEmptyString, wxEmptyString, 0);
    if (project) {
        cfg.Write("/project", project.string());
    }
    if (target) {
        cfg.Write("/target", target.string());
    }
    if (!parameters.empty()) {
        cfg.Write("/parameters", parameters);
    }
    for (const auto& [id, slug] : configurations) {
        cfg.Write(kConfigurations + (id ? id.string() : wxString(kDefaultTargetKey)), slug);
    }
    wxString text;
    wxStringOutputStream buffer(&text, wxConvUTF8);
    cfg.Save(buffer, wxConvUTF8);

    createStateFolder(path.parent_path());
    wxFFile out;
    return out.Open(toWxString(path), "wb") && out.Write(text, wxConvUTF8) && out.Close();
}

void fbide::createStateFolder(const fs::path& dir) {
    auto top = dir;
    while (top.has_relative_path() && top.filename() != ".fbide") {
        top = top.parent_path();
    }
    std::error_code ec;
    if (top.has_relative_path() && !fs::exists(top, ec) && fs::create_directories(top, ec)) {
#ifdef __WXMSW__
        // Elsewhere the dot is enough for both. All that is created in there is not indexed either.
        SetFileAttributesW(top.c_str(), FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_NOT_CONTENT_INDEXED);
#endif
        std::ofstream(top / ".gitignore", std::ios::binary) << "*\n";
    }
    fs::create_directories(dir, ec);
}
