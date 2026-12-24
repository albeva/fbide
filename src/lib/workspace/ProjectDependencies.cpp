//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ProjectDependencies.hpp"
#include "config/Value.hpp"
#include "document/DocumentPath.hpp"
using namespace fbide;
namespace fs = std::filesystem;

auto fbide::describeProblem(const DependencyProblem& problem, const Value& locale) -> wxString {
    const auto& texts = locale.at("project.build.dependencies");
    if (!problem.error) {
        auto text = texts.get_or("loop", "") + "\n";
        for (const auto& file : problem.files) {
            text += "\n" + toWxString(file);
        }
        return text;
    }
    auto text = texts.get_or("unreadable", "");
    text.Replace("{file}", toWxString(problem.files.back()));
    text.Replace("{project}", toWxString(problem.files[problem.files.size() - 2]));
    return text + "\n\n" + describeLoadError(*problem.error, locale);
}

/// Goes through the projects depth first.
class ProjectDependencies::Loader final {
public:
    Loader(const Project& user, ProjectDependencies& result)
    : m_user(user)
    , m_result(result)
    , m_files { user.getProjectFile() }
    , m_keys { pathKey(user.getProjectFile()) } {}

    /// Load the `dependencies` of the project in the folder `root`, which is the last of `m_files`.
    /// Returns the ones without a problem.
    auto load(const fs::path& root, const std::vector<BuildDependency>& dependencies) -> std::vector<const Project*> {
        std::vector<const Project*> direct;
        for (const auto& dependency : dependencies) {
            if (isNetworkPath(dependency.path)) {
                m_files.push_back(toFsPath(dependency.path));
                m_result.problems.push_back({ .files = m_files, .error = ProjectFile::Error { ProjectFile::Error::Kind::NetworkPath } });
                m_files.pop_back();
                continue;
            }
            const auto file = canonicalizePath(root / toFsPath(dependency.path));
            const auto key = pathKey(file);
            m_files.push_back(file);
            if (const auto first = std::ranges::find(m_keys, key); first != m_keys.end()) {
                m_result.problems.push_back({ .files = { m_files.begin() + (first - m_keys.begin()), m_files.end() } });
            } else if (const auto it = m_loaded.find(key); it != m_loaded.end()) {
                if (it->second != nullptr) {
                    direct.push_back(it->second);
                }
            } else {
                m_keys.push_back(key);
                const auto* project = load(file);
                m_keys.pop_back();
                m_loaded.emplace(key, project);
                if (project != nullptr) {
                    direct.push_back(project);
                }
            }
            m_files.pop_back();
        }
        return direct;
    }

private:
    auto load(const fs::path& file) -> const Project* {
        const auto state = FileState::of(file);
        auto loaded = Project::read(file, m_user.m_catalog, m_user.m_config);
        if (!loaded) {
            m_result.problems.push_back({ .files = m_files, .error = loaded.error() });
            return nullptr;
        }
        auto project = std::move(*loaded);
        if (const auto* target = m_user.getTarget()) {
            const auto& targets = project->m_buildSettings.targets;
            const auto same = std::ranges::find_if(targets, [&](const BuildTarget& other) { return other.name.IsSameAs(target->name, false); });
            project->m_options.target = same != targets.end() ? same->id : BuildTarget::Id {};
        }
        project->m_options.setConfiguration({}, m_user.getConfigurationSlug(nullptr).value_or(wxString {}));
        project->m_used = load(project->getRoot()->path, project->m_buildSettings.dependencies);
        m_result.states.push_back(state);
        return m_result.projects.emplace_back(std::move(project)).get();
    }

    const Project& m_user;
    ProjectDependencies& m_result;
    std::vector<fs::path> m_files;                         ///< From the user to the project that is loaded now.
    std::vector<wxString> m_keys;                          ///< Their `pathKey`.
    std::unordered_map<wxString, const Project*> m_loaded; ///< By `pathKey`. Null when it could not be loaded.
};

auto ProjectDependencies::isCurrent() const -> bool {
    return problems.empty() && std::ranges::equal(projects, states, [](const auto& project, const FileState& state) {
        return FileState::of(project->getProjectFile()) == state;
    });
}

auto ProjectDependencies::load(const Project& user, const std::vector<BuildDependency>& dependencies) -> ProjectDependencies {
    const wxLogNull quiet; // who shows the problems says it
    ProjectDependencies result;
    result.used = Loader(user, result).load(user.getRoot()->path, dependencies);
    return result;
}
