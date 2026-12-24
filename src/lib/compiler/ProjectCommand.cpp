//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ProjectCommand.hpp"
#include "CompilerManager.hpp"
#include "ConsoleBuildView.hpp"
#include "analyses/lexer/StyleLexer.hpp"
#include "app/Context.hpp"
#include "config/ConfigManager.hpp"
#include "document/DocumentPath.hpp"
#include "ui/UIManager.hpp"
#include "utils/ConsoleOutput.hpp"
#include "utils/PathConversions.hpp"
#include "workspace/WorkspaceManager.hpp"
using namespace fbide;

auto ProjectCommand::parseAction(const wxString& name) -> std::optional<Action> {
    if (name == "build") {
        return Action::Build;
    }
    if (name == "run") {
        return Action::Run;
    }
    if (name == "clean") {
        return Action::Clean;
    }
    return std::nullopt;
}

ProjectCommand::ProjectCommand(Context& ctx, Options options, std::function<void(int)> onEnd)
: m_ctx(ctx)
, m_options(std::move(options))
, m_onEnd(std::move(onEnd)) {
    // Later, as the next step may begin right after a pause.
    auto view = std::make_unique<ConsoleBuildView>(m_options.isVerbose, [this] {
        m_ctx.getUIManager().CallAfter([this] { checkEnd(); });
    });
    m_view = view.get();
    m_ctx.getCompilerManager().setView(std::move(view));
}

void ProjectCommand::start() {
    if (open()) {
        auto& compiler = m_ctx.getCompilerManager();
        switch (m_options.action) {
        case Action::Build:
            compiler.compile();
            break;
        case Action::Run:
            compiler.compileAndRun();
            break;
        case Action::Clean:
            compiler.clean();
            break;
        }
    }
    checkEnd(); // it may not even have begun
}

auto ProjectCommand::open() const -> bool {
    auto& compiler = m_ctx.getCompilerManager();
    auto& config = m_ctx.getConfigManager();
    lexer::setFbKeywords(config.keywords().at("groups")); // to find the includes
    const auto fail = [&](const wxString& message) {
        ConsoleOutput::writeError("fbide: " + message);
        return false;
    };

    auto loaded = Project::loadFrom(canonicalizePath(toFsPath(m_options.file)), compiler.catalog(), config);
    if (!loaded) {
        return fail(m_options.file + ": " + describeLoadError(loaded.error(), config.locale()));
    }
    auto& project = **loaded;
    if (!m_options.target.empty()) {
        const auto& settings = project.getBuildSettings();
        const auto target = settings.findTargetId(m_options.target);
        if (!target) {
            wxString names;
            for (const auto& other : settings.targets) {
                names += (names.empty() ? "" : ", ") + other.name;
            }
            return fail(wxString::Format("unknown target '%s'; expected one of: %s", m_options.target, names));
        }
        project.useTarget(target);
    }
    if (m_options.action == Action::Run && (project.getCapabilities() & +ProjectBase::Capability::CompileAndRun) == 0) {
        return fail(m_options.file + ": a library can't be run");
    }
    m_ctx.getWorkspaceManager().setProject(std::move(*loaded));
    return true;
}

void ProjectCommand::interrupt() const {
    if (const auto* project = m_ctx.getWorkspaceManager().getProject()) {
        m_ctx.getCompilerManager().stopBuild(*project);
    }
}

void ProjectCommand::checkEnd() {
    if (m_onEnd && !m_ctx.getCompilerManager().isBusy()) {
        std::exchange(m_onEnd, nullptr)(getExitCode());
    }
}

auto ProjectCommand::getExitCode() const -> int {
    if (m_options.action == Action::Run) {
        return m_view->getExitCode().value_or(EXIT_FAILURE);
    }
    return m_ctx.getCompilerManager().hasSucceeded() ? EXIT_SUCCESS : EXIT_FAILURE;
}
