//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ProjectOptions.hpp"
#include <wx/ffile.h>
#include <wx/sstream.h>
#include "utils/PathConversions.hpp"

using namespace fbide;
namespace fs = std::filesystem;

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
    options.configuration = cfg.Read("/configuration", wxEmptyString);
    options.parameters = cfg.Read("/parameters", wxEmptyString);
    if (cfg.Read("/profile", wxEmptyString) == kBuildProfileNames[std::to_underlying(BuildProfile::Release)]) {
        options.profile = BuildProfile::Release;
    }
    return options;
}

auto ProjectOptions::save(const fs::path& path) const -> bool {
    wxFileConfig cfg(wxEmptyString, wxEmptyString, wxEmptyString, wxEmptyString, 0);
    cfg.Write("/configuration", configuration);
    cfg.Write("/profile", wxString(kBuildProfileNames[std::to_underlying(profile)]));
    cfg.Write("/parameters", parameters);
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
    const bool isNew = top.has_relative_path() && !fs::exists(top, ec);
    fs::create_directories(dir, ec);
    if (isNew && !ec) {
        std::ofstream(top / ".gitignore", std::ios::binary) << "*\n";
    }
}
