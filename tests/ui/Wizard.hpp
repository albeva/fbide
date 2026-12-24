//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include <wx/listctrl.h>
#include <wx/modalhook.h>
#include <gtest/gtest.h>
#include "utils/PathConversions.hpp"
#include "workspace/templates/NewProjectDialog.hpp"

namespace fbide {

/// Works with `NewProjectDialog` the way a user does, whoever opens it.
class Wizard final : public wxModalDialogHook {
public:
    /// The entries of the first page.
    enum Template : int {
        Console,
        Graphics,
        StaticLibrary,
        DynamicLibrary,
        Empty,
    };
    using Steps = std::function<void(Wizard&)>;

    /// `steps` are what to do each time it is shown. It is cancelled when they don't close it, and when there
    /// are no more.
    explicit Wizard(std::vector<Steps> steps)
    : m_steps(std::move(steps)) {
        Register();
    }
    explicit Wizard(Steps steps)
    : Wizard(std::vector { std::move(steps) }) {}

    /// Choose a template and enter these on the second page.
    static auto fill(const Template source, const wxString& name, const std::filesystem::path& location) -> Steps {
        return [=](Wizard& wizard) {
            wizard.select(source);
            wizard.press(wxID_OK);
            wizard.enter("name", name);
            wizard.enter("location", toWxString(location));
        };
    }
    /// The same, and create it.
    static auto make(const Template source, const wxString& name, const std::filesystem::path& location) -> Steps {
        return [=](Wizard& wizard) {
            fill(source, name, location)(wizard);
            wizard.press(wxID_OK);
        };
    }

    template<typename Control>
    [[nodiscard]] auto find(const wxString& name) const -> Control* {
        return dynamic_cast<Control*>(wxWindow::FindWindowByName("newProject." + name, m_dialog));
    }
    [[nodiscard]] auto list() const -> wxListView* { return find<wxListView>("templates"); }
    /// The selected template, or `wxNOT_FOUND`.
    [[nodiscard]] auto selected() const -> int { return static_cast<int>(list()->GetFirstSelected()); }
    void select(const Template source) const { list()->Select(source); }
    [[nodiscard]] auto button(const int id) const -> wxWindow* { return m_dialog->FindWindow(id); }
    [[nodiscard]] auto dialog() const -> wxDialog* { return m_dialog; }

    void press(const int id) const {
        ASSERT_TRUE(button(id)->IsEnabled());
        wxCommandEvent event(wxEVT_BUTTON, id);
        event.SetEventObject(button(id));
        button(id)->ProcessWindowEvent(event);
    }
    void enter(const wxString& name, const wxString& text) const { find<wxTextCtrl>(name)->SetValue(text); }
    void tick(const wxString& name, const bool on = true) const {
        auto* box = find<wxCheckBox>(name);
        box->SetValue(on);
        send(*box, wxEVT_CHECKBOX, on ? 1 : 0);
    }
    void choose(const wxString& name, const int entry) const {
        auto* choice = find<wxChoice>(name);
        choice->SetSelection(entry);
        send(*choice, wxEVT_CHOICE, entry, choice->GetStringSelection());
    }
    int shown = 0;                ///< How often the dialog was opened.
    int answer = wxID_YES;        ///< To questions.
    wxString messages;            ///< Of the message boxes, each with a line end.
    std::filesystem::path folder; ///< To choose in a dialog for that.

private:
    static void send(wxWindow& control, const wxEventType type, const int value, const wxString& text = {}) {
        wxCommandEvent event(type, control.GetId());
        event.SetEventObject(&control);
        event.SetInt(value);
        event.SetString(text);
        control.ProcessWindowEvent(event);
    }

    auto Enter(wxDialog* dialog) -> int override {
        if (dynamic_cast<NewProjectDialog*>(dialog) != nullptr) {
            const auto index = static_cast<std::size_t>(shown++);
            if (index >= m_steps.size()) {
                return wxID_CANCEL;
            }
            m_dialog = dialog;
            dialog->CallAfter([this, dialog, index] {
                m_steps.at(index)(*this);
                if (dialog->IsShown()) {
                    press(wxID_CANCEL);
                }
            });
            return wxID_NONE;
        }
        if (const auto* message = dynamic_cast<wxMessageDialogBase*>(dialog)) {
            messages += message->GetMessage() + "\n";
            return (message->GetMessageDialogStyle() & (wxYES_NO | wxCANCEL)) != 0 ? answer : wxID_OK;
        }
        if (auto* chooser = dynamic_cast<wxDirDialog*>(dialog)) {
            chooser->SetPath(toWxString(folder));
            return wxID_OK;
        }
        return wxID_NONE;
    }

    std::vector<Steps> m_steps;
    wxDialog* m_dialog = nullptr;
};

} // namespace fbide
