#pragma once

// Plays conversations in the editor on the module's real functions: the box, the flags and where the conversation is. Used by the
// Demo and Scripts windows.
#include "dialogue/view/DialogueView.h"

#include "mealkit/asset/Deform.h"
#include "mealkit/editor/ModuleDemo.h"

#include <map>
#include <string>

namespace dialogue::editor {

class Player {
public:
    // Conversations of one or more parsed files; errors found while parsing are shown with the ones build() finds
    void load(const Sources& sources, std::vector<std::string> errors) {
        const std::vector<std::string> before = m_script.flags;
        const Flags old = m_flags;
        m_errors = std::move(errors);
        build(m_script, sources, &m_errors);
        m_flags = {}; // flags keep their value by name
        for (size_t i = 0; i < before.size(); ++i)
            if (test(old, static_cast<u8>(i + 1))) put(m_flags, m_script.flag(before[i]), true);
        close(m_talk);
        m_reveal = {};
        m_log.clear();
        m_skip = {};
    }
    void start(u32 node) {
        ++m_tick;
        m_event = dialogue::start(m_talk, m_script, m_flags, node, m_tick).event;
    }
    void startAt(u32 node) { m_first = node, start(node); } // and [Talk again] starts there too
    void stop() { close(m_talk); }
    u32 line() const { return m_talk.line; } // kEnd: nothing is being said
    void setWords(std::map<std::string, std::string> words) { m_words = std::move(words); } // key -> text
    void clearFlags() { m_flags = {}; }
    const Script& script() const { return m_script; }
    const std::vector<std::string>& errors() const { return m_errors; }

    template <class OnEvent>
    void drawBox(mealkit::f64 dt, OnEvent&& onEvent) {
        struct Strings { // text as written where nobody gave the words of a key: the project's strings are the game's to load
            const std::map<std::string, std::string>& words;
            bool has(const std::string& key) const { return words.count(key) != 0; }
            std::string_view get(const std::string& key) const { return words.at(key); }
        };
        fill(m_vm, m_reveal, m_talk, m_script, m_flags, Strings{m_words}, static_cast<float>(dt), m_speed);
        m_log.update(m_talk, m_script);
        if (m_skip.update(m_talk, m_script, m_flags, m_reveal, static_cast<float>(dt))) take(advance(m_talk, m_script, m_flags, ++m_tick));
        if (m_event) onEvent(m_script.events[m_event - 1u].c_str()), m_event = 0;

        if (ImGui::BeginChild("##box", ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() * 9.0f), ImGuiChildFlags_Borders)) {
            if (!m_vm.open) {
                ImGui::TextDisabled(m_script.nodes.empty() ? "Nothing to play" : "The conversation is over");
                if (!m_script.nodes.empty() && mealkit::editor::ModuleDemo::button("Talk again")) start(m_first);
            } else {
                if (m_vm.hasSpeaker) {
                    drawFace(m_reveal.done() ? mealkit::asset::MouthShape{} : mealkit::asset::talkShape(ImGui::GetTime(), m_talk.line));
                    ImGui::SameLine();
                    ImGui::TextColored(mkkit::accentHover(), "%s", m_vm.speaker.c_str());
                }
                drawLook();
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextUnformatted(m_vm.text.c_str());
                ImGui::PopTextWrapPos();
                ImGui::Spacing();
                for (u32 i = 0; i < m_vm.choicesCount; ++i) {
                    ImGui::PushID(static_cast<int>(i));
                    if (mealkit::editor::ModuleDemo::button(m_vm.choices[i].text.c_str())) take(choose(m_talk, m_script, m_flags, i, ++m_tick));
                    ImGui::PopID();
                }
                if (!m_vm.hasChoices && mealkit::editor::ModuleDemo::button(m_vm.canContinue ? "Next" : "Show it all"))
                    if (press(m_reveal, m_talk, m_script, m_flags) == Press::Advance) take(advance(m_talk, m_script, m_flags, ++m_tick));
                if (!m_vm.hasChoices) {
                    ImGui::SameLine();
                    if (mealkit::editor::ModuleDemo::button(m_skip.on ? "Stop skipping" : "Skip")) {
                        if (m_skip.on) m_skip.on = false;
                        else m_skip.start();
                    }
                }
            }
        }
        ImGui::EndChild();
        ImGui::PushTextWrapPos(0.0f);
        for (const std::string& e : m_errors) ImGui::TextColored(mkkit::danger(), "%s", e.c_str());
        ImGui::PopTextWrapPos();
    }

    void drawFlags() {
        ImGui::SeparatorText("Flags");
        if (m_script.flags.empty()) ImGui::TextDisabled("The script uses none");
        for (size_t i = 0; i < m_script.flags.size(); ++i) {
            const u8 bit = static_cast<u8>(i + 1);
            bool on = test(m_flags, bit);
            if (mkkit::checkbox(m_script.flags[i].c_str(), &on)) put(m_flags, bit, on);
        }
    }

    void drawState() {
        using Demo = mealkit::editor::ModuleDemo;
        ImGui::SeparatorText("What the game keeps");
        if (isOpen(m_talk)) ImGui::Text("line %u (%s)", m_talk.line, m_script.ids[m_talk.line].c_str());
        else ImGui::TextDisabled("closed");
        if (ImGui::CollapsingHeader("Log")) {
            if (m_log.entries().empty()) ImGui::TextDisabled("Nothing said yet");
            ImGui::PushTextWrapPos(0.0f);
            for (const Log::Entry& e : m_log.entries())
                if (e.choice) ImGui::TextDisabled("> %s", e.text.c_str());
                else ImGui::Text("%s%s%s", e.speaker.c_str(), e.speaker.empty() ? "" : ": ", e.text.c_str());
            ImGui::PopTextWrapPos();
        }
        drawFlags();
        ImGui::SeparatorText("Conversations");
        for (u32 i = 0; i < m_script.ids.size(); ++i) {
            if (i && m_script.ids[i].rfind(conversationOf(i - 1) + "-", 0) == 0) continue; // a later line of the same one
            ImGui::PushID(static_cast<int>(i));
            if (Demo::button(m_script.ids[i].c_str())) m_first = i, start(i);
            ImGui::PopID();
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderFloat("##speed", &m_speed, 0.0f, 120.0f, m_speed > 0.0f ? "%.0f letters a second" : "all at once");
    }

private:
    // What the game would show of the speaker: the <<face>> and <<pose>> of the line and the picture they pick
    void drawLook() const {
        if (m_talk.line >= m_script.nodes.size()) return;
        const Node& node = m_script.nodes[m_talk.line];
        if (!node.face.empty() || !node.pose.empty())
            ImGui::TextDisabled("%s%s%s%s%s", node.face.empty() ? "" : "face ", node.face.c_str(), node.face.empty() || node.pose.empty() ? "" : ", ",
                                node.pose.empty() ? "" : "pose ", node.pose.c_str());
        if (const src::Portrait* p = m_script.portrait(node.speaker, node.pose, node.face))
            ImGui::TextDisabled("picture %s (%s)", p->path.c_str(), m_script.onRight(node.speaker) ? "right" : "left");
    }
    // The speaker's mouth, as dialogue::Speech gives it to a model's shape keys
    static void drawFace(const mealkit::asset::MouthShape& m) {
        const float size = ImGui::GetTextLineHeight() * 2.5f;
        const ImVec2 at = ImGui::GetCursorScreenPos(), middle(at.x + size * 0.5f, at.y + size * 0.5f);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImU32 skin = ImGui::GetColorU32(ImGuiCol_FrameBgActive), ink = ImGui::GetColorU32(ImGuiCol_Text);
        draw->AddCircleFilled(middle, size * 0.5f, skin, 32);
        for (const float side : {-0.17f, 0.17f}) draw->AddCircleFilled(ImVec2(middle.x + side * size, middle.y - size * 0.1f), size * 0.045f, ink, 12);
        const float wide = 0.14f + 0.08f * m.i + 0.05f * m.e - 0.07f * m.u - 0.04f * m.o; // spread for ee, round for oo
        const float tall = 0.012f + 0.13f * m.a + 0.05f * m.i + 0.06f * m.u + 0.08f * m.e + 0.11f * m.o;
        draw->AddEllipseFilled(ImVec2(middle.x, middle.y + size * 0.2f), ImVec2(wide * size, tall * size), ink, 0.0f, 24);
        ImGui::Dummy(ImVec2(size, size));
    }
    void take(const Step& s) { m_event = s.event; }
    std::string conversationOf(u32 node) const { // "guard.ask-3" -> "guard.ask"
        while (node > 0 && m_script.ids[node].find_last_of('-') != std::string::npos && m_script.ids[node - 1].rfind(base(node), 0) == 0) --node;
        return m_script.ids[node];
    }
    std::string base(u32 node) const { return m_script.ids[node].substr(0, m_script.ids[node].find_last_of('-')); }

    std::map<std::string, std::string> m_words;
    Script m_script;
    std::vector<std::string> m_errors;
    Flags m_flags;
    Dialogue m_talk;
    Reveal m_reveal;
    DialogueVm m_vm;
    Log m_log;
    Skip m_skip;
    float m_speed = 40.0f;
    u32 m_tick = 0, m_first = 0;
    u16 m_event = 0;
};

} // namespace dialogue::editor
