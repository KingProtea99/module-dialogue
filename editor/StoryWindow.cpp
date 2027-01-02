// The Story window: conversations, quests and the flow rows between them as one graph. The text files stay what the game reads: an edit here
// changes only the lines it is about and is written at once (StoryText.h); undo writes the lines back. Flow rows are changed through the editor's
// own table, so they wait there to be saved like any other edit of it.
#include "dialogue/editor/Player.h"
#include "dialogue/editor/StoryGraph.h"
#include "dialogue/editor/StoryWords.h"
#include "dialogue/sim/DialogueSystem.h"
#if __has_include("quest/sim/QuestSystem.h")
#include "quest/sim/QuestSystem.h"
#define STORY_HAS_QUEST 1
#endif

#include "mealkit/editor/ImGuiLayer.h"
#include "mealkit/game/GameInstance.h"
#include "mealkit/platform/Paths.h"

#include <mkkit/Form.h>
#include <mkkit/GraphView.h>
#include <mkkit/UndoStack.h>

#include <cfloat>
#include <functional>

namespace dialogue::story {
namespace {

namespace icon = mealkit::editor::icon;
namespace form = mktool::form;
namespace reflect = mealkit::reflect;
using Window = mealkit::game::ModuleWindowContext;
using mealkit::f64;

constexpr const char* kModuleFile = "A module's own file isn't changed here: copy it to the project's assets first";
constexpr const char* kKeys = "(keys)";
constexpr const char* kPlaces = "/build/editor/dialogue/story.places";

bool sameRow(const FlowRow& a, const FlowRow& b) {
    return a.when == b.when && a.also == b.also && a.from == b.from && a.run == b.run && a.with == b.with && a.target == b.target && a.to == b.to && a.amount == b.amount && a.duration.value == b.duration.value;
}
bool sameFlows(const std::vector<Flow>& a, const std::vector<Flow>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Flow& x, const Flow& y) { return x.id == y.id && sameRow(x.row, y.row); });
}

// The first value of type T inside the game's state, wherever the game keeps it
const void* findValue(const reflect::TypeInfo& wanted, const reflect::ValueInfo& value, const void* data, int depth);
const void* findValue(const reflect::TypeInfo& wanted, const reflect::TypeInfo& type, const void* data, int depth) {
    if (&type == &wanted) return data;
    if (depth > 6) return nullptr;
    for (const reflect::FieldInfo& f : type.fields)
        if (const void* found = findValue(wanted, *f.value, static_cast<const char*>(data) + f.offset, depth + 1)) return found;
    return nullptr;
}
const void* findValue(const reflect::TypeInfo& wanted, const reflect::ValueInfo& value, const void* data, int depth) {
    if (value.kind == reflect::Kind::Struct && value.type) return findValue(wanted, *value.type, data, depth);
    if (value.kind == reflect::Kind::Container && value.ops) {
        const u32 capacity = value.ops->capacity(data);
        for (u32 i = 0; i < capacity; ++i) {
            if (!value.ops->live(data, i)) continue;
            const reflect::ValueInfo* element = value.ops->element ? value.ops->element(data, i) : value.element;
            if (!element) continue;
            if (const void* found = findValue(wanted, *element, value.ops->item(data, i), depth + 1)) return found;
            if (!value.ops->element) break; // all of one type: the first says enough
        }
    }
    return nullptr;
}
template <class T>
const T* findValue(const reflect::View& state) {
    return state.type && state.data ? static_cast<const T*>(findValue(reflect::typeOf<T>(), *state.type, state.data, 0)) : nullptr;
}

class StoryWindow {
public:
    void draw(Window& w) {
        m_window = &w;
        m_time += w.dt;
        poll();
        readFlows();
        if (!w.focus.empty()) focus(w.focus);

        drawBar();
        if (m_files.files.empty()) {
            mkkit::emptyState("There are no conversations yet. Here they are boxes and lines; the files are text in assets/dialogue.", [&] {
                if (mkkit::actionButton(icon::kAdd, "New conversation", {.primary = true})) newConversation({}, ImVec2(0, 0));
            });
            return;
        }
        follow();
        const float side = std::min(ImGui::GetFontSize() * 22.0f, ImGui::GetContentRegionAvail().x * 0.45f), gap = ImGui::GetStyle().ItemSpacing.x;
        const ImVec2 room = ImGui::GetContentRegionAvail();
        const Picked before = picked(); // a field that is still being typed in belongs to what was picked until this frame
        drawGraph(ImVec2(std::max(room.x - side - gap, 50.0f), std::max(room.y, 50.0f)));
        ImGui::SameLine();
        if (ImGui::BeginChild("##side")) {
            drawPicked(before);
            drawTry();
        }
        ImGui::EndChild();
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput) {
            if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z)) step(true);
            else if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Y) || ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z)) step(false);
        }
        m_window = nullptr;
    }

private:
    // ---------------------------------------------------------------- Files and flow rows
    struct State {
        Files files;
        std::map<std::string, std::optional<FlowRow>> rows; // those a step changed, as they were (nothing: it wasn't there)
        std::map<std::pair<std::string, std::string>, std::optional<std::string>> words; // the same for texts: language and key
        bool operator==(const State&) const = delete;
    };

    // Files come, go and change while the window is open
    void poll() {
        m_wait -= m_window->dt;
        if (m_loaded && m_wait > 0.0) return;
        m_wait = 0.5;
        readWords();
        struct Found {
            mealkit::AssetFile file;
            bool quest;
            unsigned long long time;
        };
        std::vector<Found> found;
        for (const bool quest : {false, true})
            for (const mealkit::AssetFile& f : mealkit::listAssetFiles(quest ? "quest" : "dialogue", quest ? ".quest" : ".dialogue")) found.push_back({f, quest, mealkit::fileWriteTime(f.path)});
        bool same = m_loaded && found.size() == m_files.files.size();
        for (size_t i = 0; same && i < found.size(); ++i) same = found[i].file.asset == m_files.files[i].asset && found[i].time == m_times[i];
        if (same) return;
        std::vector<File> now;
        std::vector<unsigned long long> times;
        bool other = !m_loaded || found.size() != m_files.files.size();
        for (const Found& f : found) {
            File file;
            for (const File& old : m_files.files)
                if (old.asset == f.file.asset) file = old;
            std::string text;
            if (!mealkit::readTextFile(f.file.path, text)) m_note = "Can't read " + f.file.asset;
            file.asset = f.file.asset, file.path = f.file.path, file.quest = f.quest, file.readOnly = f.file.asset.rfind("modules/", 0) == 0;
            const std::vector<TextLine> was = file.lines;
            setText(m_files, file, text);
            other = other || was != file.lines;
            now.push_back(std::move(file)), times.push_back(f.time);
        }
        m_files.files = std::move(now), m_times = std::move(times);
        if (!other) return; // only touched
        m_history.clear(); // undo would take back what somebody else wrote
        const bool first = !m_loaded;
        m_loaded = true;
        rebuild();
        if (first) {
            std::string places;
            mealkit::readTextFile(m_window->projectFolder + std::string(kPlaces), places);
            m_view.setPlaces(places);
        }
    }
    void readWords() {
        std::vector<std::pair<mealkit::AssetFile, unsigned long long>> found;
        for (const mealkit::AssetFile& f : mealkit::listAssetFiles("strings", ".txt"))
            if (f.asset.rfind("strings/", 0) == 0 && f.asset.rfind("strings/editor.", 0) != 0) found.emplace_back(f, mealkit::fileWriteTime(f.path));
        bool same = found.size() == m_words.size();
        for (size_t i = 0; same && i < found.size(); ++i) same = m_words[i].path == found[i].first.path && m_wordTimes[i] == found[i].second;
        if (same) return;
        m_words.clear(), m_wordTimes.clear();
        for (const auto& [file, time] : found) {
            Words w;
            std::string text;
            mealkit::readTextFile(file.path, text);
            w.language = file.asset.substr(8, file.asset.size() - 12), w.path = file.path;
            w.read(text);
            m_words.push_back(std::move(w)), m_wordTimes.push_back(time);
        }
        if (m_language.empty()) { // the project's own first
            std::string project;
            mealkit::readTextFile(m_window->projectFolder + std::string("/mealkit.project"), project);
            const size_t at = project.find("\nlanguage ");
            if (at != std::string::npos) m_language = project.substr(at + 10, project.find_first_of("\r\n", at + 1) - at - 10);
            if (!words(m_language) && !m_words.empty()) m_language = m_words.front().language;
            m_mainLanguage = m_language;
        }
        if (m_loaded) rebuild();
    }
    Words* words(const std::string& language) {
        for (Words& w : m_words)
            if (w.language == language) return &w;
        return nullptr;
    }
    // What the player reads: a key's text in the shown language, else the project's own, else what is written
    std::string shown(const std::string& text) const {
        for (const std::string& language : {m_language, m_mainLanguage})
            for (const Words& w : m_words)
                if (w.language == language && m_language != kKeys)
                    if (const std::optional<std::string> found = w.get(text)) return *found;
        return text;
    }
    bool isKey(const std::string& text) const {
        return std::any_of(m_words.begin(), m_words.end(), [&](const Words& w) { return w.at.count(text) != 0; });
    }
    std::optional<std::string> putWord(const std::string& language, const std::string& key, const std::optional<std::string>& value) { // what it was
        Words* w = words(language);
        if (!w) return std::nullopt;
        const std::optional<std::string> was = w->get(key);
        w->set(key, value);
        if (!mealkit::writeTextFile(w->path, w->write())) m_note = "Can't write strings/" + language + ".txt";
        m_wordTimes[static_cast<size_t>(w - m_words.data())] = mealkit::fileWriteTime(w->path);
        return was;
    }
    void changeWord(const std::string& key, const std::string& value) {
        const std::string language = m_language == kKeys ? m_mainLanguage : m_language;
        State before{m_files, {}, {}};
        before.words[{language, key}] = putWord(language, key, value);
        m_history.push(std::move(before), "Change text (" + language + ")");
        rebuild();
    }
    void readFlows() {
        if (!m_window->flowRows) return;
        std::vector<Flow> now;
        for (auto& [id, row] : m_window->flowRows()) now.push_back({id, row});
        if (sameFlows(now, m_flows)) return;
        m_flows = std::move(now);
        rebuild();
    }

    bool write(const Files& was) {
        bool ok = true;
        for (size_t i = 0; i < m_files.files.size(); ++i) {
            const File& f = m_files.files[i];
            if (i < was.files.size() && was.files[i].asset == f.asset && was.files[i].lines == f.lines) continue;
            if (!mealkit::writeTextFile(f.path, textOf(f))) m_note = "Can't write " + f.asset, ok = false;
            if (i < m_times.size()) m_times[i] = mealkit::fileWriteTime(f.path);
        }
        return ok;
    }
    std::optional<FlowRow> rowNow(const std::string& id) const {
        for (const Flow& f : m_flows)
            if (f.id == id) return f.row;
        return std::nullopt;
    }
    bool putRow(const std::string& id, const std::optional<FlowRow>& row) {
        std::string why;
        if (!m_window->setFlowRow || !m_window->removeFlowRow) {
            m_note = "The flow table can't be changed from here";
            return false;
        }
        if (row ? m_window->setFlowRow(id, *row, why) : m_window->removeFlowRow(id, why)) return true;
        m_note = why;
        return false;
    }

    // One step: `change` works on m_files, and says what to do with flow rows. Nothing is kept when it says why not
    void edit(const std::string& name, const std::function<Change()>& change) {
        State before{m_files, {}, {}};
        Change done = change();
        if (!done) {
            m_files = std::move(before.files);
            m_note = done.why;
            return;
        }
        std::vector<std::pair<std::string, std::optional<FlowRow>>> rows = std::move(m_rows);
        m_rows.clear();
        if (done.add) rows.emplace_back(done.add->id, done.add->row);
        if (!done.remove.empty()) rows.emplace_back(done.remove, std::nullopt);
        for (const auto& [id, row] : rows) before.rows.emplace(id, rowNow(id));
        for (size_t i = 0; i < rows.size(); ++i) {
            if (putRow(rows[i].first, rows[i].second)) continue;
            for (size_t k = i; k-- > 0;) putRow(rows[k].first, before.rows[rows[k].first]); // all or nothing
            m_files = std::move(before.files);
            return;
        }
        if (m_files == before.files && rows.empty()) return;
        write(before.files);
        const bool table = !rows.empty();
        m_history.push(std::move(before), name.empty() ? done.name : name);
        m_note = table ? "Changed the flow table too: save it in the editor for the game to use it" : "";
        readFlowsAgain();
    }
    void text(const std::string& name, const std::function<void()>& change) {
        edit(name, [&] {
            change();
            return Change{};
        });
    }
    void step(bool back) {
        const State* next = m_history.peek(back);
        if (!next) return;
        State now{m_files, {}, {}};
        for (const auto& [id, row] : next->rows) now.rows.emplace(id, rowNow(id));
        for (const auto& [key, _] : next->words) {
            const Words* w = words(key.first);
            now.words.emplace(key, w ? w->get(key.second) : std::nullopt);
        }
        m_history.step(back, now);
        const Files was = std::move(m_files);
        const u32 lastId = was.lastId;
        m_files = std::move(now.files);
        m_files.lastId = std::max(m_files.lastId, lastId);
        write(was);
        for (const auto& [id, row] : now.rows) { // the table's own undo may have done it already
            const std::optional<FlowRow> is = rowNow(id);
            if (is.has_value() != row.has_value() || (row && !sameRow(*is, *row))) putRow(id, row);
        }
        for (const auto& [key, value] : now.words) putWord(key.first, key.second, value);
        readFlowsAgain();
    }
    void readFlowsAgain() {
        if (m_window->flowRows) {
            m_flows.clear();
            for (auto& [id, row] : m_window->flowRows()) m_flows.push_back({id, row});
        }
        rebuild();
    }

    // ---------------------------------------------------------------- The graph
    void rebuild() {
        const Graph old = std::move(m_graph);
        if (std::none_of(m_files.files.begin(), m_files.files.end(), [&](const File& f) { return f.asset == m_shown.file; })) m_shown.file.clear();
        m_parsed = parseAll(m_files);
        if (!m_flagsPicked) m_shown.flags = flagNames(m_parsed, m_flows).size() <= 12; // the lines of many would hide the story
        m_graph = buildGraph(m_files, m_parsed, m_flows, m_shown);
        keepPlaces(old);
        const u32 saying = m_player.line() < old.reading.size() ? old.reading[m_player.line()] : 0;
        m_player.load(m_parsed.sources, {});
        std::map<std::string, std::string> said;
        const auto say = [&](const std::string& text) {
            if (!text.empty()) said.emplace(text, shown(text));
        };
        for (const auto& node : m_player.script().nodes) {
            say(node.speaker), say(node.text);
            for (const auto& choice : node.choices) say(choice.text);
        }
        m_player.setWords(std::move(said));
        if (m_trying && saying) play(saying);
        m_boxes.clear(), m_links.clear();
        for (const Node& n : m_graph.nodes) m_boxes.push_back(boxOf(n));
        for (const Edge& e : m_graph.edges) m_links.push_back(linkOf(e));
    }

    // A box is called after its conversation and its number in it, and those change with edits. The lines in it say which box was which
    void keepPlaces(const Graph& old) {
        std::map<u32, const Node*> boxOfLine;
        for (const Node& n : old.nodes)
            for (const Row& r : n.rows)
                if (r.kind == RowKind::Say || r.kind == RowKind::Pick) boxOfLine.emplace(r.id, &n);
        std::map<std::string, std::string> was; // now -> before
        std::set<std::string> used;
        for (const Node& n : m_graph.nodes)
            for (const Row& r : n.rows) {
                if (r.kind != RowKind::Say && r.kind != RowKind::Pick) continue;
                const auto it = boxOfLine.find(r.id);
                if (it == boxOfLine.end() || !used.insert(it->second->key).second) continue;
                was[n.key] = it->second->key;
                break;
            }
        for (const auto& [now, before] : m_renamed) was[now] = before;
        m_renamed.clear();
        const std::map<std::string, ImVec2> placed = m_view.placed();
        if (!placed.empty()) {
            std::map<std::string, ImVec2> next = placed; // boxes that aren't shown now keep theirs
            for (const auto& [now, before] : was)
                if (now != before) next.erase(now);
            for (const auto& [now, before] : was)
                if (const auto it = placed.find(before); it != placed.end()) next[now] = it->second;
            if (next.size() != placed.size() || !std::equal(next.begin(), next.end(), placed.begin(), [](const auto& a, const auto& b) { return a.first == b.first && a.second.x == b.second.x && a.second.y == b.second.y; })) {
                m_view.setPlaced(std::move(next));
                m_savePlaces = true;
            }
        }
        // The selection goes with its line too
        const std::string box = m_view.selectedBox();
        if (m_select) {
            std::string node;
            int row = -1;
            if (m_graph.where(m_select, node, row)) m_view.select(node, row), m_view.show(node);
            m_select = 0;
        } else if (!m_selectBox.empty()) {
            if (m_graph.find(m_selectBox)) m_view.select(m_selectBox), m_view.show(m_selectBox);
            m_selectBox.clear();
        } else if (!box.empty()) {
            const Node* n = old.find(box);
            const int row = m_view.selectedRow();
            std::string node;
            int at = -1;
            if (n && row >= 0 && row < static_cast<int>(n->rows.size()) && (n->rows[static_cast<size_t>(row)].kind == RowKind::Say || n->rows[static_cast<size_t>(row)].kind == RowKind::Pick)) {
                if (m_graph.where(n->rows[static_cast<size_t>(row)].id, node, at)) m_view.select(node, at);
                else m_view.clearSelection();
            } else {
                for (const auto& [now, before] : was)
                    if (before == box && now != box) {
                        m_view.select(now, row);
                        break;
                    }
            }
        }
        if (m_placeNew.first && !m_view.placed().empty()) { // where the menu was opened
            std::string node;
            int row = -1;
            if (m_graph.where(m_placeNew.first, node, row)) m_view.place(node, m_placeNew.second);
        }
        m_placeNew = {};
    }

    static ImVec4 colorOf(NodeKind kind) {
        switch (kind) {
        case NodeKind::Talk:
        case NodeKind::Passage: return mkkit::graph::talk();
        case NodeKind::Quest: return mkkit::graph::quest();
        case NodeKind::Event: return mkkit::graph::event();
        case NodeKind::Action: return mkkit::graph::action();
        case NodeKind::Flag: return mkkit::graph::condition();
        case NodeKind::Missing: break;
        }
        return mkkit::graph::problem();
    }
    mkkit::GraphBox boxOf(const Node& n) const {
        mkkit::GraphBox b;
        b.key = n.key, b.title = n.kind == NodeKind::Quest || n.kind == NodeKind::Passage ? shown(n.title) : n.title, b.badge = n.badge, b.problem = n.problem, b.tooltip = n.tooltip;
        b.color = colorOf(n.kind), b.in = n.in, b.out = n.out;
        b.dashed = n.elsewhere || n.kind == NodeKind::Missing;
        if (n.kind == NodeKind::Talk || n.kind == NodeKind::Passage) b.width = n.elsewhere ? 0.0f : 19.0f; // one width reads like a page
        if (n.kind == NodeKind::Passage) b.color.w = 0.55f;
        for (const Row& r : n.rows) {
            mkkit::GraphRow row;
            row.lead = shown(r.lead), row.text = shown(r.text), row.note = r.note, row.in = r.in, row.out = r.out;
            if (r.kind == RowKind::Pick) row.color = r.need.empty() ? mkkit::graph::talk() : mkkit::graph::condition();
            if (r.kind == RowKind::About) row.dim = true;
            if (r.kind == RowKind::Started || r.kind == RowKind::Completed || r.kind == RowKind::Failed) row.dim = true, row.color = ImVec4(0, 0, 0, 0);
            b.rows.push_back(std::move(row));
        }
        return b;
    }
    static mkkit::GraphLink linkOf(const Edge& e) {
        mkkit::GraphLink l;
        l.from = {e.from.node, e.from.row}, l.to = {e.to.node, e.to.row};
        l.label = e.label;
        l.key = std::to_string(static_cast<int>(e.kind)) + "\n" + e.from.node + "\n" + std::to_string(e.from.row) + "\n" + e.to.node + "\n" + std::to_string(e.to.row) + "\n" + e.flow;
        l.fixed = !canDelete(e);
        switch (e.kind) {
        case EdgeKind::Next:
        case EdgeKind::Answer: l.color = mkkit::gray(9); break;
        case EdgeKind::Otherwise: l.color = mkkit::gray(9), l.dashed = true; break;
        case EdgeKind::Jump: l.color = mkkit::graph::talk(); break;
        case EdgeKind::Flow: l.color = mkkit::graph::event(); break;
        case EdgeKind::After: l.color = mkkit::graph::quest(); break;
        case EdgeKind::Sets:
        case EdgeKind::Needs: l.color = mkkit::graph::condition(), l.dashed = e.kind == EdgeKind::Needs; break;
        }
        return l;
    }

    void drawGraph(ImVec2 size) {
        glow();
        const mkkit::GraphView::Options options{.menu = [this](const mkkit::GraphView::Where& where) { menu(where); }, .allowed = {}, .readOnly = false, .miniMap = true};
        const mkkit::GraphView::Result r = m_view.draw("##story", m_boxes, m_links, size, options);
        if (r.moved || m_savePlaces) {
            m_savePlaces = false;
            mealkit::createDirectories(m_window->projectFolder + std::string("/build/editor/dialogue"));
            mealkit::writeTextFile(m_window->projectFolder + std::string(kPlaces), m_view.places());
        }
        if (r.opened) opened(r.openedAt);
        if (m_later) { // from the menu: the boxes it was drawn over are still in use there
            const auto todo = std::move(m_later);
            m_later = nullptr;
            todo();
        } else if (r.linked) {
            const End from{r.from.box, r.from.row}, to{r.to.box, r.to.row};
            edit({}, [&] { return connect(m_files, m_parsed, m_graph, m_flows, from, to); });
        } else if (r.removedLink >= 0) {
            const Edge e = m_graph.edges[static_cast<size_t>(r.removedLink)];
            edit({}, [&] { return disconnect(m_files, m_parsed, m_graph, e); });
        } else if (r.removedRow >= 0) {
            removeRow(m_view.selectedBox(), r.removedRow);
        } else if (!r.removed.empty()) {
            removeBoxes(r.removed);
        }
    }

    // ---------------------------------------------------------------- What runs glows
    static constexpr f64 kFade = 1.0;
    void glow() {
        const auto fade = [&](const std::map<std::string, f64>& at, const std::string& key) {
            const auto it = at.find(key);
            return it == at.end() ? 0.0f : std::clamp(static_cast<float>(1.0 - (m_time - it->second) / kFade), 0.0f, 1.0f);
        };
        for (size_t i = 0; i < m_boxes.size(); ++i) {
            const Node& n = m_graph.nodes[i];
            mkkit::GraphBox& b = m_boxes[i];
            b.glow = std::max(fade(m_boxAt, n.key), n.key == m_hereBox ? 0.8f : 0.0f);
            for (size_t r = 0; r < b.rows.size(); ++r) b.rows[r].glow = n.key == m_hereBox && static_cast<int>(r) == m_hereRow ? 1.0f : 0.0f;
            b.dim = m_find[0] && !matches(n, b);
        }
        for (size_t i = 0; i < m_links.size(); ++i) m_links[i].glow = m_graph.edges[i].flow.empty() ? 0.0f : fade(m_flowAt, m_graph.edges[i].flow);
#ifdef STORY_HAS_QUEST
        for (size_t i = 0; i < m_boxes.size(); ++i) {
            const Node& n = m_graph.nodes[i];
            if (n.kind != NodeKind::Quest || n.elsewhere) continue;
            mkkit::GraphBox& b = m_boxes[i];
            size_t q = 0;
            while (q < m_parsed.quests.size() && m_parsed.quests[q].second.name != n.name) ++q;
            const quest::Entry* entry = m_quests && q < quest::kMaxQuests && q < m_parsed.quests.size() ? &m_quests->log.quests[q] : nullptr;
            const bool active = entry && entry->status == quest::Status::Active, done = entry && entry->status == quest::Status::Completed;
            const char* state = !entry ? "" : active ? "running" : done ? "completed" : entry->status == quest::Status::Failed ? "failed" : entry->status == quest::Status::Locked ? "waits for another quest" : "not started";
            b.badge = entry ? std::string(state) + "  (" + n.badge + ")" : n.badge;
            if (active) b.glow = std::max(b.glow, 0.5f);
            for (size_t r = 0; r < n.rows.size(); ++r) {
                if (n.rows[r].kind != RowKind::Objective || n.rows[r].id >= quest::kMaxObjectives) continue;
                const std::string& count = m_parsed.quests[q].second.get(QuestText::objective(n.rows[r].id, "count"));
                b.rows[r].note = entry && (active || done) ? std::to_string(entry->progress[n.rows[r].id]) + " of " + count : n.rows[r].note;
            }
        }
#endif
    }
    // Where the running game is, or the conversation being tried
    void follow() {
        m_hereBox.clear(), m_hereRow = -1;
        u32 line = m_player.line();
        m_live = false;
#ifdef STORY_HAS_QUEST
        m_quests = nullptr;
#endif
        if (m_window->game && m_window->game->started()) {
            const reflect::View state = m_window->game->stateView();
            if (const Dialogue* talk = findValue<Dialogue>(state)) {
                m_live = true;
                line = talk->line;
            }
#ifdef STORY_HAS_QUEST
            m_quests = findValue<quest::Quests>(state);
#endif
            const auto& trace = mealkit::systems::flowTrace();
            size_t from = trace.size();
            while (from > 0 && !(trace[from - 1].tick == m_traceTick && trace[from - 1].text == m_traceText)) --from;
            for (size_t i = from; i < trace.size(); ++i) {
                if (trace[i].tick + 60 < trace.back().tick) continue; // long before the window was looked at
                const std::string id = trace[i].text.substr(0, trace[i].text.find(": "));
                m_flowAt[id] = m_time;
                for (const Edge& e : m_graph.edges)
                    if (e.flow == id) m_boxAt[e.from.node] = m_boxAt[e.to.node] = m_time;
            }
            if (!trace.empty()) m_traceTick = trace.back().tick, m_traceText = trace.back().text;
        }
        if (line < m_graph.reading.size() && m_graph.where(m_graph.reading[line], m_hereBox, m_hereRow) && m_hereBox != m_shownBox) m_view.show(m_hereBox);
        m_shownBox = m_hereBox;
    }

    // ---------------------------------------------------------------- Bar
    bool matches(const Node& n, const mkkit::GraphBox& b) const {
        const auto has = [&](const std::string& text) {
            const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
            const std::string_view find = m_find;
            return std::search(text.begin(), text.end(), find.begin(), find.end(), [&](char a, char b) { return lower(a) == lower(b); }) != text.end();
        };
        if (has(b.title) || has(n.name) || has(n.badge)) return true;
        return std::any_of(b.rows.begin(), b.rows.end(), [&](const mkkit::GraphRow& r) { return has(r.text) || has(r.lead) || has(r.note); });
    }
    void drawBar() {
        const float font = ImGui::GetFontSize();
        ImGui::SetNextItemWidth(font * 14.0f);
        if (ImGui::BeginCombo("##file", m_shown.file.empty() ? "All files" : m_shown.file.c_str())) {
            const auto pick = [&](const std::string& file, const char* label) {
                if (!ImGui::Selectable(label, m_shown.file == file) || m_shown.file == file) return;
                m_shown.file = file;
                rebuild();
                m_view.fit();
            };
            pick({}, "All files");
            std::vector<std::string> names; // pick() rebuilds
            for (const File& f : m_files.files) names.push_back(f.asset);
            for (const std::string& name : names) pick(name, name.c_str());
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (mkkit::iconButton(icon::kAdd, "Add", {.detail = "A conversation or a quest. Right-click the graph for the same where you click"})) ImGui::OpenPopup("##add");
        bool talk = false, quest = false;
        if (ImGui::BeginPopup("##add")) {
            talk = ImGui::MenuItem("New conversation");
            quest = ImGui::MenuItem("New quest", nullptr, false, hasQuests());
            ImGui::EndPopup();
        }
        for (const bool back : {true, false}) {
            ImGui::SameLine();
            ImGui::BeginDisabled(!m_history.canStep(back));
            if (mkkit::iconButton(back ? icon::kUndo : icon::kRedo, back ? "Undo" : "Redo")) step(back);
            ImGui::EndDisabled();
        }
        ImGui::SameLine();
        if (mkkit::iconButton(icon::kFocus, "Show all")) m_view.fit();
        ImGui::SameLine();
        if (mkkit::iconButton(icon::kGrid, "Arrange", {.detail = "Puts every box back where the window places it"})) m_view.arrange(), m_savePlaces = true;
        ImGui::SameLine();
        if (mkkit::iconButton(icon::kFlag, "Story flags", {.detail = "Shows the flags that answers wait for as boxes", .active = m_shown.flags})) {
            m_shown.flags = !m_shown.flags, m_flagsPicked = true;
            rebuild();
        }
        if (!m_words.empty()) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(font * 6.0f);
            if (ImGui::BeginCombo("##language", m_language.c_str())) {
                std::string to = m_language;
                for (const Words& w : m_words)
                    if (ImGui::Selectable(w.language.c_str(), w.language == m_language)) to = w.language;
                if (ImGui::Selectable(kKeys, m_language == kKeys)) to = kKeys;
                ImGui::EndCombo();
                if (to != m_language) m_language = to, rebuild();
            }
            ImGui::SetItemTooltip("The language of the texts, from assets/strings");
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(font * 11.0f);
        ImGui::InputTextWithHint("##find", "Find", m_find, sizeof(m_find));
        if (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter) && m_find[0]) { // the next one that matches
            std::vector<std::string> hits;
            for (size_t i = 0; i < m_boxes.size(); ++i)
                if (matches(m_graph.nodes[i], m_boxes[i])) hits.push_back(m_boxes[i].key);
            if (!hits.empty()) {
                const auto at = std::find(hits.begin(), hits.end(), m_view.selectedBox());
                const std::string next = at == hits.end() || at + 1 == hits.end() ? hits.front() : *(at + 1);
                m_view.select(next), m_view.zoomTo(next);
            }
        }
        if (!m_graph.mistakes.empty()) {
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text, mkkit::danger());
            if (ImGui::Button((std::to_string(m_graph.mistakes.size()) + (m_graph.mistakes.size() == 1 ? " problem" : " problems")).c_str())) ImGui::OpenPopup("##problems");
            ImGui::PopStyleColor();
            if (ImGui::BeginPopup("##problems")) {
                for (size_t i = 0; i < m_graph.mistakes.size(); ++i) {
                    const Mistake& m = m_graph.mistakes[i];
                    ImGui::PushID(static_cast<int>(i));
                    if (ImGui::Selectable(m.text.c_str()) && !m.node.empty()) m_view.select(m.node, m.row), m_view.zoomTo(m.node);
                    ImGui::PopID();
                }
                ImGui::EndPopup();
            }
        }
        if (!m_note.empty()) {
            m_window->status = m_note;
            m_note.clear();
        }
        if (talk) newConversation({}, {});
        if (quest) newQuest({}, {});
    }
    bool hasQuests() const { return mealkit::fileExists(m_window->projectFolder + std::string("/modules/quest/module.txt")); }

    // ---------------------------------------------------------------- Opening
    void focus(const std::string& what) { // "dialogue guide.offer", "quest first.2"
        const size_t space = what.find(' ');
        const std::string system = what.substr(0, space), name = space == std::string::npos ? std::string() : what.substr(space + 1);
        const std::string quest = name.substr(0, name.find('.'));
        std::string key = system == "quest" ? questKey(quest) : talkKey(name);
        for (int tries = 0; tries < 2; ++tries) {
            const Node* n = m_graph.find(key);
            if (!n && system != "quest") n = m_graph.find(key = flagKey(name));
            if (n && !n->elsewhere) {
                int row = -1;
                if (system == "quest" && quest.size() + 2 == name.size())
                    for (size_t r = 0; r < n->rows.size(); ++r)
                        if (n->rows[r].kind == RowKind::Objective && n->rows[r].id + 1 == static_cast<u32>(name.back() - '0')) row = static_cast<int>(r);
                m_view.select(key, row), m_view.zoomTo(key);
                return;
            }
            if (m_shown.file.empty()) break;
            m_shown.file.clear();
            rebuild();
            key = system == "quest" ? questKey(quest) : talkKey(name);
        }
        m_note = "There is no " + what;
    }
    void opened(const mkkit::GraphView::Where& at) {
        if (at.box.empty()) return;
        const Node* n = m_graph.find(at.box);
        if (!n) return;
        if (n->elsewhere) { // its own file
            const std::string key = n->key, file = m_files.files[n->file].asset;
            m_shown.file = file;
            rebuild();
            m_view.select(key), m_view.zoomTo(key);
        } else if (n->kind == NodeKind::Event || n->kind == NodeKind::Action) {
            for (const Edge& e : m_graph.edges)
                if (e.from.node == n->key || e.to.node == n->key) {
                    m_window->openFlowRow = e.flow;
                    break;
                }
        } else if (n->kind == NodeKind::Missing && !n->name.empty()) {
            newConversation({}, at.at, n->name);
        } else {
            m_view.zoomTo(at.box);
        }
    }

    // ---------------------------------------------------------------- Adding
    size_t fileFor(bool quest) { // the shown one, else the first of the project's, else a new one. size(): it can't be written
        for (const bool shown : {true, false})
            for (size_t i = 0; i < m_files.files.size(); ++i) {
                const File& f = m_files.files[i];
                if (f.quest == quest && !f.readOnly && (!shown || f.asset == m_shown.file)) return i;
            }
        File f;
        f.quest = quest;
        f.asset = quest ? "quest/story.quest" : "dialogue/story.dialogue";
        f.path = m_window->projectFolder + std::string("/assets/") + f.asset;
        setText(m_files, f, quest ? "@format quest 1\n" : "@format dialogue 1\n");
        mealkit::createDirectories(m_window->projectFolder + std::string(quest ? "/assets/quest" : "/assets/dialogue"));
        if (!mealkit::writeTextFile(f.path, textOf(f))) {
            m_note = "Can't write " + f.asset;
            return m_files.files.size();
        }
        // Where the list has it, so the next look at the folder finds nothing new
        size_t at = 0;
        while (at < m_files.files.size() && (m_files.files[at].quest == quest ? !m_files.files[at].readOnly && m_files.files[at].asset < f.asset : !m_files.files[at].quest)) ++at;
        m_times.insert(m_times.begin() + static_cast<std::ptrdiff_t>(at), mealkit::fileWriteTime(f.path));
        m_files.files.insert(m_files.files.begin() + static_cast<std::ptrdiff_t>(at), std::move(f));
        m_history.clear();
        rebuild();
        return at;
    }
    // from: pulled from there, and connected with it
    void newConversation(const End& from, ImVec2 at, const std::string& wanted = {}) {
        const size_t file = fileFor(false);
        if (file >= m_files.files.size()) return;
        edit("New conversation", [&] {
            const std::string name = freeName(wanted.empty() ? "conversation" : wanted, conversationNames(m_parsed));
            const u32 head = addConversation(m_files, file, name, speakers().empty() ? "Speaker" : speakers().front(), "...");
            const File& f = m_files.files[file];
            m_select = idOf(f, rowOf(f, head) + 1);
            m_placeNew = {m_select, at};
            return from.node.empty() ? Change{} : connectNew(from, {talkKey(name), -1});
        });
    }
    void newQuest(const End& from, ImVec2 at) {
        const size_t file = fileFor(true);
        if (file >= m_files.files.size()) return;
        edit("New quest", [&] {
            std::vector<std::string> taken;
            for (const auto& [_, q] : m_parsed.quests) taken.push_back(q.name);
            const std::string name = freeName("quest", taken);
            addQuest(m_files, file, name, "New quest");
            m_selectBox = questKey(name);
            if (!m_view.placed().empty()) m_view.place(m_selectBox, at);
            return from.node.empty() ? Change{} : connectNew(from, {questKey(name), -1});
        });
    }
    Change connectNew(const End& from, const End& to) {
        const Parsed parsed = parseAll(m_files);
        const Graph graph = buildGraph(m_files, parsed, m_flows, m_shown);
        return connect(m_files, parsed, graph, m_flows, from, to);
    }
    std::vector<std::string> speakers() const { // the one who spoke last in the picked box first
        std::vector<std::string> out;
        const Node* n = m_graph.find(m_view.selectedBox());
        if (n)
            for (size_t i = n->rows.size(); i-- > 0;)
                if (n->rows[i].kind == RowKind::Say) dialogue::detail::addName(out, n->rows[i].lead);
        const std::function<void(const std::vector<src::Line>&)> walk = [&](const std::vector<src::Line>& lines) {
            for (const src::Line& l : lines) {
                dialogue::detail::addName(out, l.speaker);
                for (const src::Choice& c : l.choices) walk(c.body);
            }
        };
        for (const src::Conversation& c : m_parsed.sources.conversations) walk(c.lines);
        for (const src::Portrait& p : m_parsed.sources.portraits) dialogue::detail::addName(out, p.speaker);
        return out;
    }

    // An edit of the picked line or answer
    void onPlace(u32 id, const char* name, const std::function<Change(File&, const Place&)>& change) {
        edit(name, [&] {
            Change c;
            Place at;
            if (!find(m_files, m_parsed, id, at)) c.why = "It is gone";
            else if (m_files.files[at.file].readOnly) c.why = kModuleFile;
            else c = change(m_files.files[at.file], at);
            return c;
        });
    }
    void addLine(u32 id, bool before) {
        const std::vector<std::string> who = speakers();
        onPlace(id, "New line", [&](File&, const Place& at) {
            const std::string speaker = at.line->speaker.empty() && !who.empty() ? who.front() : at.line->speaker;
            if (at.choice) m_select = at.choice->body.empty() ? addBody(m_files, at, speaker, "...") : 0;
            else m_select = before ? addSayBefore(m_files, at, speaker, "...") : addSayAfter(m_files, at, speaker, "...");
            return Change{};
        });
    }
    void addAnswer(u32 id) {
        onPlace(id, "New answer", [&](File&, const Place& at) {
            Change c;
            m_select = addChoice(m_files, at, "...");
            if (!m_select) c.why = "A line has up to four answers";
            return c;
        });
    }

    // ---------------------------------------------------------------- Deleting
    void removeRow(const std::string& box, int row) {
        const Node* n = m_graph.find(box);
        if (!n || row < 0 || row >= static_cast<int>(n->rows.size())) return;
        const Row r = n->rows[static_cast<size_t>(row)];
        if (r.kind == RowKind::Say || r.kind == RowKind::Pick)
            onPlace(r.id, r.kind == RowKind::Say ? "Delete line" : "Delete answer", [&](File&, const Place& at) {
                Change c;
                if (const char* why = remove(m_files, at)) c.why = why;
                return c;
            });
        else if (r.kind == RowKind::Objective) removeObjectiveOf(n->name, r.id);
    }
    void removeObjectiveOf(const std::string& quest, u32 objective) {
        edit("Delete objective", [&] {
            Change c;
            for (const auto& [file, q] : m_parsed.quests) {
                if (q.name != quest) continue;
                if (m_files.files[file].readOnly) c.why = kModuleFile;
                else if (!removeObjective(m_files.files[file], q, objective)) c.why = "A quest needs an objective";
                else {
                    std::vector<Flow> changed;
                    std::vector<std::string> gone;
                    withoutObjective(m_flows, quest, objective, changed, gone);
                    for (const Flow& f : changed) m_rows.emplace_back(f.id, f.row);
                    for (const std::string& id : gone) m_rows.emplace_back(id, std::nullopt);
                }
                break;
            }
            return c;
        });
    }
    void removeBoxes(const std::vector<std::string>& keys) {
        std::vector<Node> nodes;
        for (const std::string& key : keys)
            if (const Node* n = m_graph.find(key)) nodes.push_back(*n);
        edit(nodes.size() == 1 ? "Delete " + nodes.front().title : "Delete boxes", [&] {
            Change c;
            std::set<std::string> rows;
            for (const Node& n : nodes) {
                const Parsed now = parseAll(m_files); // the one before moved the lines
                if (n.kind == NodeKind::Event || n.kind == NodeKind::Action) {
                    for (const Edge& e : m_graph.edges)
                        if (e.from.node == n.key || e.to.node == n.key) rows.insert(e.flow);
                } else if (n.kind == NodeKind::Talk || n.kind == NodeKind::Quest || n.kind == NodeKind::Passage) {
                    if (n.elsewhere || m_files.files[n.file].readOnly) {
                        c.why = n.elsewhere ? "It is in another file: open that one to delete it" : kModuleFile;
                        return c;
                    }
                    if (n.kind == NodeKind::Talk) {
                        for (size_t i = 0; i < now.sources.conversations.size(); ++i)
                            if (now.sources.conversations[i].name == n.name) {
                                removeConversation(m_files, now, i);
                                break;
                            }
                    } else if (n.kind == NodeKind::Quest) {
                        for (const auto& [file, q] : now.quests)
                            if (q.name == n.name) {
                                removeQuest(m_files, file, q);
                                break;
                            }
                    } else {
                        for (const Row& r : n.rows) {
                            const Parsed again = parseAll(m_files);
                            Place at;
                            if (r.kind == RowKind::Say && find(m_files, again, r.id, at)) remove(m_files, at);
                        }
                    }
                } else if (nodes.size() == 1) {
                    c.why = n.kind == NodeKind::Flag ? "A flag is there as long as lines, answers or rows name it" : "Take away what leads here, or double-click to write it";
                }
            }
            for (const std::string& id : rows) m_rows.emplace_back(id, std::nullopt);
            if (!c) m_rows.clear();
            return c;
        });
    }

    // ---------------------------------------------------------------- Right-click
    void later(std::function<void()> what) { m_later = std::move(what); }
    void menu(const mkkit::GraphView::Where& where) {
        const ImVec2 at = where.at;
        if (where.pulled) {
            const End from{where.from.box, where.from.row};
            if (!where.fromOut) {
                ImGui::TextDisabled("Pull from the right side of a box");
                return;
            }
            const Node* n = m_graph.find(from.node);
            const Row* r = n && from.row >= 0 && from.row < static_cast<int>(n->rows.size()) ? &n->rows[static_cast<size_t>(from.row)] : nullptr;
            if (r && r->kind == RowKind::Pick && ImGui::MenuItem("A line said after this answer")) later([=, this, id = r->id] { addLine(id, false); });
            if (ImGui::MenuItem("New conversation")) later([=, this] { newConversation(from, at); });
            if (ImGui::MenuItem("New quest", nullptr, false, hasQuests() && !(r && r->kind == RowKind::Pick))) later([=, this] { newQuest(from, at); });
            if (ImGui::BeginMenu("A conversation")) {
                for (const src::Conversation& c : m_parsed.sources.conversations)
                    if (ImGui::MenuItem(c.name.c_str())) later([=, this, to = talkKey(c.name)] { edit({}, [&] { return connect(m_files, m_parsed, m_graph, m_flows, from, {to, -1}); }); });
                ImGui::EndMenu();
            }
            return;
        }
        if (where.link >= 0) {
            const Edge e = m_graph.edges[static_cast<size_t>(where.link)];
            if (!e.flow.empty() && ImGui::MenuItem("Show in the Event Graph")) m_window->openFlowRow = e.flow;
            if (ImGui::MenuItem("Delete", "Del", false, canDelete(e))) later([=, this] { edit({}, [&] { return disconnect(m_files, m_parsed, m_graph, e); }); });
            return;
        }
        const Node* n = m_graph.find(where.box);
        if (!n) {
            if (ImGui::MenuItem("New conversation")) later([=, this] { newConversation({}, at); });
            if (ImGui::MenuItem("New quest", nullptr, false, hasQuests())) later([=, this] { newQuest({}, at); });
            return;
        }
        const std::string key = n->key;
        const Row* r = where.row >= 0 && where.row < static_cast<int>(n->rows.size()) ? &n->rows[static_cast<size_t>(where.row)] : nullptr;
        if (r && (r->kind == RowKind::Say || r->kind == RowKind::Pick)) {
            const u32 id = r->id;
            const bool say = r->kind == RowKind::Say;
            if (say && ImGui::MenuItem("New line above")) later([=, this] { addLine(id, true); });
            if (ImGui::MenuItem(say ? "New line below" : "New line after this answer")) later([=, this] { addLine(id, false); });
            if (say && ImGui::MenuItem("New answer")) later([=, this] { addAnswer(id); });
            if (ImGui::MenuItem("Play from here", nullptr, false, say)) later([=, this] { play(id); });
            if (ImGui::MenuItem(say ? "Delete line" : "Delete answer", "Del")) later([=, this, row = where.row] { removeRow(key, row); });
            ImGui::Separator();
        } else if (r && r->kind == RowKind::Objective) {
            if (ImGui::MenuItem("Delete objective", "Del")) later([=, this, row = where.row] { removeRow(key, row); });
            ImGui::Separator();
        }
        if (n->kind == NodeKind::Passage && ImGui::MenuItem("Make it a conversation of its own")) {
            later([=, this, base = n->name] {
                edit({}, [&] {
                    const std::string name = freeName(base + ".part", conversationNames(m_parsed));
                    const Node* now = m_graph.find(key);
                    if (now && !now->rows.empty()) m_select = now->rows.front().id;
                    return split(m_files, m_parsed, m_graph, key, name);
                });
            });
        }
        if ((n->kind == NodeKind::Event || n->kind == NodeKind::Action) && ImGui::MenuItem("Show in the Event Graph")) {
            mkkit::GraphView::Where on;
            on.box = key;
            opened(on);
        }
        const char* what = n->kind == NodeKind::Talk ? "Delete conversation" : n->kind == NodeKind::Quest ? "Delete quest" : n->kind == NodeKind::Passage ? "Delete these lines" : n->kind == NodeKind::Event ? "Delete its rows" : n->kind == NodeKind::Action ? "Delete its row" : nullptr;
        if (what && ImGui::MenuItem(what)) later([=, this] { removeBoxes({key}); });
    }

    // ---------------------------------------------------------------- The side: what is picked
    struct Picked {
        std::string box, link;
        int row = -1;
    };
    Picked picked() const { return {m_view.selectedBox(), m_view.selectedLink(), m_view.selectedRow()}; }

    // A text field that says so once, when it was changed and left
    static bool typed(const char* id, const std::string& now, std::string& out, const char* hint = "", bool lines = false) {
        static char buffer[4096];
        std::snprintf(buffer, sizeof(buffer), "%s", now.c_str());
        if (lines) ImGui::InputTextMultiline(id, buffer, sizeof(buffer), ImVec2(-FLT_MIN, ImGui::GetTextLineHeight() * 5.0f), ImGuiInputTextFlags_WordWrap | ImGuiInputTextFlags_CtrlEnterForNewLine);
        else ImGui::InputTextWithHint(id, hint, buffer, sizeof(buffer));
        if (!ImGui::IsItemDeactivatedAfterEdit()) return false;
        out = buffer;
        return out != now;
    }
    // The same with the names there are in a list beside it
    static bool typedOrPicked(const char* id, const std::string& now, const std::vector<std::string>& names, std::string& out, const char* hint = "", const std::function<std::string(const std::string&)>& label = {}) {
        const float width = ImGui::CalcItemWidth();
        ImGui::PushID(id);
        ImGui::SetNextItemWidth(std::max(width - ImGui::GetFrameHeight(), 1.0f));
        bool done = typed("##text", now, out, hint);
        ImGui::SameLine(0.0f, 0.0f);
        if (ImGui::BeginCombo("##names", "", ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft)) {
            if (!now.empty() && ImGui::Selectable("(none)")) out.clear(), done = true;
            for (const std::string& name : names)
                if (ImGui::Selectable((label ? label(name) : name).c_str(), name == now) && name != now) out = name, done = true;
            ImGui::EndCombo();
        }
        ImGui::PopID();
        return done;
    }
    // The words of a text: those of its key when it is one, and then the key below. True: changed; out is the new text unless m_wordsChanged
    bool typedWords(const char* id, const std::string& now, std::string& out, bool lines) {
        ImGui::PushID(id);
        bool done = false;
        if (isKey(now) && m_language != kKeys) {
            if (typed("##words", shown(now), out, "", lines)) changeWord(now, out), out.clear(), done = true;
            form::label("Its key", "The line of assets/strings that holds the text, in each language");
        }
        const bool script = !done && typed("##text", now, out, "", lines && !(isKey(now) && m_language != kKeys));
        ImGui::PopID();
        m_wordsChanged = done;
        return done || script;
    }
    bool nameOk(const std::string& name) {
        if (dialogue::detail::validName(name)) return true;
        m_note = "A name has letters, digits, _ - and .";
        return false;
    }
    std::vector<std::string> looksOf(const std::string& speaker) const {
        std::vector<std::string> out;
        for (const src::Portrait& p : m_parsed.sources.portraits) {
            if (p.speaker != speaker) continue;
            std::string_view second;
            const std::string_view first = mealkit::text::firstWord(p.look, second);
            dialogue::detail::addName(out, first), dialogue::detail::addName(out, second);
        }
        return out;
    }

    void drawPicked(const Picked& p) {
        if (!p.link.empty()) {
            for (size_t i = 0; i < m_links.size(); ++i)
                if (mkkit::GraphView::linkKey(m_links[i]) == p.link) {
                    drawLink(m_graph.edges[i]);
                    return;
                }
        }
        const Node* found = m_graph.find(p.box);
        if (!found) {
            drawNothing();
            return;
        }
        const Node n = *found; // an edit below builds the graph again
        const Row* r = p.row >= 0 && p.row < static_cast<int>(n.rows.size()) ? &n.rows[static_cast<size_t>(p.row)] : nullptr;
        ImGui::PushID(r && r->id && r->kind != RowKind::Objective ? static_cast<int>(r->id) : 0);
        ImGui::PushID(n.key.c_str());
        if (n.elsewhere) {
            form::section(n.title.c_str());
            ImGui::TextDisabled("It is in %s.", n.badge.c_str());
            if (mkkit::actionButton(nullptr, "Open it")) {
                mkkit::GraphView::Where on;
                on.box = n.key;
                opened(on);
            }
        } else if (r && (r->kind == RowKind::Say || r->kind == RowKind::Pick)) {
            drawLine(*r);
        } else if (n.kind == NodeKind::Talk) {
            drawConversation(n);
        } else if (n.kind == NodeKind::Passage) {
            form::section("Part of a conversation");
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("Of %s. Click one of its lines to change it.", n.name.c_str());
            ImGui::PopTextWrapPos();
        } else if (n.kind == NodeKind::Quest) {
            drawQuest(n);
        } else if (n.kind == NodeKind::Flag) {
            drawFlag(n);
        } else if (n.kind == NodeKind::Event || n.kind == NodeKind::Action) {
            form::section(n.kind == NodeKind::Event ? "When this happens" : "This is done");
            ImGui::TextUnformatted(n.title.c_str());
            if (!n.badge.empty()) ImGui::TextDisabled("%s", n.badge.c_str());
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("From the flow table. The Event Graph has all of its fields.");
            ImGui::PopTextWrapPos();
            if (mkkit::actionButton(nullptr, "Show in the Event Graph")) {
                mkkit::GraphView::Where on;
                on.box = n.key;
                opened(on);
            }
        } else {
            form::section(n.title.c_str());
            if (!n.name.empty() && mkkit::actionButton(icon::kAdd, "Write this conversation")) newConversation({}, {}, n.name);
        }
        if (!n.problem.empty()) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(mkkit::danger(), "%s", n.problem.c_str());
            ImGui::PopTextWrapPos();
        }
        ImGui::PopID();
        ImGui::PopID();
    }

    void drawNothing() {
        form::section("Story");
        ImGui::TextDisabled("Conversations: %zu, quests: %zu", m_parsed.sources.conversations.size(), m_parsed.quests.size());
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Click a line to change it. Pull from a dot at the right edge to a conversation, quest or flag, or onto the empty canvas for a new one. Right-click for more.");
        ImGui::PopTextWrapPos();
    }

    void drawLine(const Row& row) {
        Place at;
        if (!find(m_files, m_parsed, row.id, at)) return;
        const File& file = m_files.files[at.file];
        const u32 id = row.id;
        const bool say = !at.choice;
        form::section(say ? "Line" : "Answer");
        ImGui::BeginDisabled(file.readOnly);
        std::string out;
        // A change builds everything again, so what `at` points to is gone: one change, then out
        const auto set = [&](const char* name, const char* command, const std::string& value) {
            onPlace(id, name, [&](File& f, const Place& p) {
                setCommand(f, p.choice ? p.choice->row : p.line->row, p.choice ? p.choice->commands : p.line->commands, command, value);
                return Change{};
            });
        };
        const bool changed = [&] {
            if (say) {
                const std::string speaker = at.line->speaker, words = at.line->text;
                form::label("Speaker", "Empty: a narrator");
                if (typedOrPicked("##speaker", speaker, speakers(), out, "narrator", [this](const std::string& name) { return isKey(name) && shown(name) != name ? shown(name) + "  (" + name + ")" : name; })) {
                    onPlace(id, "Change speaker", [&](File& f, const Place& p) { return setSay(f, p.line->row, out, words), Change{}; });
                    return true;
                }
                if (typedWords("##words", words, out, true)) {
                    if (m_wordsChanged) return true;
                    onPlace(id, "Change text", [&](File& f, const Place& p) { return setSay(f, p.line->row, speaker, out), Change{}; });
                    return true;
                }
            } else {
                if (typedWords("##words", at.choice->text, out, true)) {
                    if (m_wordsChanged) return true;
                    onPlace(id, "Change text", [&](File& f, const Place& p) { return setChoice(f, p.choice->row, out), Change{}; });
                    return true;
                }
                std::string need = at.choice->need;
                bool without = !need.empty() && need[0] == '!';
                if (without) need.erase(0, 1);
                form::label("Only with", "The story flag this answer waits for");
                if (typedOrPicked("##need", need, flagNames(m_parsed, m_flows), out, "always there")) {
                    if (out.empty() || nameOk(out)) set("Change condition", "if", out.empty() ? out : (without ? "!" : "") + out);
                    return true;
                }
                if (!need.empty()) {
                    form::label("");
                    if (mkkit::checkbox("Only without it", &without)) {
                        set("Change condition", "if", (without ? "!" : "") + need);
                        return true;
                    }
                }
            }
            // Where it goes
            const std::string jump = say ? at.line->jump : at.choice->jump;
            const bool inside = say ? !at.line->choices.empty() || at.at + 1 < at.block->size() : !at.choice->body.empty();
            if (!inside || !jump.empty()) {
                form::label("Then");
                const bool last = at.block == &m_parsed.sources.conversations[at.conversation].lines && at.at + 1 == at.block->size(); // nothing comes after
                const char* on = last ? "The conversation is over" : "Goes on";
                if (ImGui::BeginCombo("##then", jump.empty() ? on : jump == "end" ? "The conversation ends" : jump.c_str())) {
                    std::string to = jump;
                    if (ImGui::Selectable(on, jump.empty())) to.clear();
                    if ((!last || jump == "end") && ImGui::Selectable("The conversation ends", jump == "end")) to = "end";
                    ImGui::Separator();
                    for (const src::Conversation& c : m_parsed.sources.conversations)
                        if (ImGui::Selectable(c.name.c_str(), jump == c.name)) to = c.name;
                    ImGui::EndCombo();
                    if (to != jump) {
                        set("Change where it goes", "jump", to);
                        return true;
                    }
                }
            }
            std::string flag = say ? at.line->set : at.choice->set;
            bool clears = !flag.empty() && flag[0] == '!';
            if (clears) flag.erase(0, 1);
            form::label("Sets flag", "A story flag that answers can wait for");
            if (typedOrPicked("##set", flag, flagNames(m_parsed, m_flows), out)) {
                if (out.empty() || nameOk(out)) set("Change flag", "set", out.empty() ? out : (clears ? "!" : "") + out);
                return true;
            }
            if (!flag.empty()) {
                form::label("");
                if (mkkit::checkbox("Clears it instead", &clears)) {
                    set("Change flag", "set", (clears ? "!" : "") + flag);
                    return true;
                }
            }
            if (say) {
                const auto name = [&](const char* label, const char* about, const char* command, const std::string& now, const std::vector<std::string>& names) {
                    form::label(label, about);
                    if (!typedOrPicked(command, now, names, out)) return false;
                    if (out.empty() || nameOk(out)) set(label, command, out);
                    return true;
                };
                if (name("Event", "Flow rows and the game's code can wait for it", "event", at.line->event, eventNames(m_parsed))) return true;
                if (name("Voice", "The sound event with its recording", "voice", at.line->voice, {})) return true;
                if (name("Face", "How the speaker looks", "face", at.line->face, looksOf(at.line->speaker))) return true;
                if (name("Pose", "How the speaker stands", "pose", at.line->pose, looksOf(at.line->speaker))) return true;
            }
            return false;
        }();
        if (!changed) {
            ImGui::Spacing();
            std::function<void()> todo;
            const auto button = [&](const char* glyph, const char* name, const char* detail, std::function<void()> what, bool can = true) {
                ImGui::BeginDisabled(!can);
                if (mkkit::iconButton(glyph, name, {.detail = detail})) todo = std::move(what);
                ImGui::EndDisabled();
                ImGui::SameLine();
            };
            const auto moved = [&](bool up) {
                return [this, id, up] {
                    onPlace(id, up ? "Move up" : "Move down", [&](File&, const Place& p) { return story::move(m_files, p, up), Change{}; });
                };
            };
            if (mkkit::actionButton(icon::kAdd, "Line", {.tooltip = say ? "A new line after this one" : "A line said after this answer"})) todo = [this, id] { addLine(id, false); };
            ImGui::SameLine();
            if (say) {
                if (mkkit::actionButton(icon::kAdd, "Answer", {.tooltip = "A new answer to this line"})) todo = [this, id] { addAnswer(id); };
                ImGui::SameLine();
            }
            button(icon::kUp, "Move up", nullptr, moved(true), say ? at.at > 0 : at.choiceAt > 0);
            button(icon::kDown, "Move down", nullptr, moved(false), say ? at.at + 1 < at.block->size() : at.choiceAt + 1 < at.line->choices.size());
            button(icon::kTrash, say ? "Delete line" : "Delete answer", say ? "With its answers and what is said after them" : "With what is said after it", [this, id] {
                std::string node;
                int where = -1;
                if (m_graph.where(id, node, where)) removeRow(node, where);
            });
            if (say) button(icon::kPlay, "Play from here", nullptr, [this, id] { play(id); });
            ImGui::NewLine();
            ImGui::TextDisabled("%s, line %u", file.asset.c_str(), say ? at.line->row : at.choice->row);
            if (file.readOnly) ImGui::TextDisabled("A module's own file: read only");
            ImGui::EndDisabled();
            if (todo) todo();
            return;
        }
        ImGui::EndDisabled();
    }

    size_t conversationAt(const std::string& name) const {
        size_t i = 0;
        while (i < m_parsed.sources.conversations.size() && m_parsed.sources.conversations[i].name != name) ++i;
        return i;
    }
    void drawConversation(const Node& n) {
        const size_t at = conversationAt(n.name);
        if (at >= m_parsed.sources.conversations.size()) return;
        const File& file = m_files.files[m_parsed.fileOf[at]];
        const std::string asset = file.asset;
        form::section("Conversation");
        ImGui::BeginDisabled(file.readOnly);
        std::string out;
        form::label("Name", "What jumps and flow rows call it");
        const bool renamed = typed("##name", n.name, out);
        ImGui::EndDisabled();
        if (renamed && nameOk(out)) {
            edit("Rename " + n.name, [&] {
                Change c;
                const std::vector<std::string> names = conversationNames(m_parsed);
                if (out == "end") c.why = "\"end\" ends a conversation: pick another name";
                else if (std::find(names.begin(), names.end(), out) != names.end()) c.why = "There is a conversation " + out + " already";
                else {
                    renameConversation(m_files, m_parsed, at, out);
                    for (const Flow& f : renameInFlows(m_flows, Named::Conversation, n.name, out)) m_rows.emplace_back(f.id, f.row);
                }
                return c;
            });
            return;
        }
        form::label("File");
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", asset.c_str());
        const u32 first = m_parsed.sources.conversations[at].lines.empty() ? 0 : idOf(file, m_parsed.sources.conversations[at].lines.front().row);
        ImGui::Spacing();
        ImGui::TextDisabled("Starts from");
        bool any = false;
        for (const Edge& e : m_graph.edges) {
            if (e.to.node != n.key) continue;
            any = true;
            const Node* from = m_graph.find(e.from.node);
            ImGui::PushID(&e);
            const bool go = ImGui::Selectable(!from ? "?" : from->kind == NodeKind::Event ? (from->title + (from->badge.empty() ? "" : " (" + from->badge + ")")).c_str() : from->kind == NodeKind::Passage ? from->name.c_str() : shown(from->title).c_str());
            ImGui::PopID();
            if (go) m_view.select(e.from.node, e.from.row), m_view.show(e.from.node);
        }
        if (!any) ImGui::TextDisabled("  nothing here. The game's code may start it");
        ImGui::Spacing();
        if (first && mkkit::actionButton(icon::kPlay, "Play")) play(first);
    }

    void drawQuest(const Node& n) {
        size_t at = 0;
        while (at < m_parsed.quests.size() && m_parsed.quests[at].second.name != n.name) ++at;
        if (at >= m_parsed.quests.size()) return;
        const size_t file = m_parsed.quests[at].first;
        const QuestText q = m_parsed.quests[at].second;
        const bool readOnly = m_files.files[file].readOnly;
        form::section("Quest");
        ImGui::BeginDisabled(readOnly);
        std::string out;
        const auto set = [&](const char* name, const std::string& key, const std::string& value) {
            text(name, [&] { setQuestField(m_files, m_files.files[file], q, key, value); });
            return true;
        };
        const auto fields = [&] {
            form::label("Name", "What flow rows call it");
            if (typed("##name", q.name, out)) {
                if (!nameOk(out)) return true;
                edit("Rename " + q.name, [&] {
                    Change c;
                    for (const auto& [_, other] : m_parsed.quests)
                        if (other.name == out) c.why = "There is a quest " + out + " already";
                    if (out.find('.') != std::string::npos) c.why = "A quest's name has no dots";
                    if (!c) return c;
                    renameQuest(m_files, m_parsed, at, out);
                    m_renamed[questKey(out)] = questKey(q.name);
                    for (const Flow& f : renameInFlows(m_flows, Named::Quest, q.name, out)) m_rows.emplace_back(f.id, f.row);
                    return c;
                });
                return true;
            }
            form::label("Title");
            if (typedWords("##title", q.get("title"), out, false)) return m_wordsChanged || set("Change title", "title", out);
            form::label("About");
            if (typedWords("##about", q.get("about"), out, false)) return m_wordsChanged || set("Change description", "about", out);
            form::label("After", "It can start once this quest is completed");
            if (ImGui::BeginCombo("##after", q.get("after").empty() ? "No other quest" : q.get("after").c_str())) {
                std::string to = q.get("after");
                if (ImGui::Selectable("No other quest", to.empty())) to.clear();
                for (const auto& [_, other] : m_parsed.quests)
                    if (other.name != q.name && ImGui::Selectable(other.name.c_str(), other.name == q.get("after"))) to = other.name;
                ImGui::EndCombo();
                if (to != q.get("after")) return set("Change order of quests", "after", to);
            }
            for (const auto& [key, label, about] : {std::tuple{"autoStart", "Starts by itself", "As soon as it can"}, std::tuple{"inOrder", "Objectives in order", "One counts only once the ones above it are done"}}) {
                bool on = q.get(key) == "true";
                form::label("");
                if (mkkit::checkbox(label, &on)) return set(label, key, on ? "true" : "");
                ImGui::SetItemTooltip("%s", about);
            }
            form::label("Time limit", "Seconds until it fails. Empty: none");
            if (typed("##limit", q.get("timeLimit"), out, "none")) {
                float seconds = 0.0f;
                if (!out.empty() && (!mealkit::text::parseNumber(out, seconds) || seconds < 0.0f)) m_note = "A time limit is a number of seconds";
                else return set("Change time limit", "timeLimit", seconds > 0.0f ? out : "");
                return true;
            }
            const u32 count = q.objectives();
            for (u32 o = 0; o < count; ++o) {
                ImGui::PushID(static_cast<int>(o));
                form::section(("Objective " + std::to_string(o + 1)).c_str());
                const std::string key = QuestText::objective(o, "text"), number = QuestText::objective(o, "count"), optional = QuestText::objective(o, "optional");
                bool done = false;
                form::label("Text");
                if (typedWords("##text", q.get(key), out, false)) done = m_wordsChanged || set("Change objective", key, out);
                form::label("How many");
                if (!done && typed("##count", q.get(number), out)) {
                    float n = 0.0f;
                    if (!mealkit::text::parseNumber(out, n) || n < 1.0f || n > 1e9f) m_note = "An objective counts to 1 or more";
                    else set("Change count", number, std::to_string(static_cast<u32>(n)));
                    done = true;
                }
                form::label("");
                bool can = q.get(optional) == "true";
                if (!done && mkkit::checkbox("Optional", &can)) done = set("Optional objective", optional, can ? "true" : "");
                ImGui::SameLine();
                ImGui::BeginDisabled(count < 2);
                if (!done && mkkit::iconButton(icon::kTrash, "Delete objective")) removeObjectiveOf(q.name, o), done = true;
                ImGui::EndDisabled();
                ImGui::PopID();
                if (done) return true;
            }
            ImGui::Spacing();
            if (count < 4 && mkkit::actionButton(icon::kAdd, "Objective")) {
                text("New objective", [&] { addObjective(m_files, file, q); });
                return true;
            }
            return false;
        };
        fields();
        ImGui::EndDisabled();
        if (readOnly) ImGui::TextDisabled("A module's own file: read only");
    }

    void drawFlag(const Node& n) {
        form::section("Story flag");
        std::string out;
        form::label("Name");
        if (typed("##name", n.name, out) && nameOk(out)) {
            edit("Rename " + n.name, [&] {
                Change c;
                const std::vector<std::string> names = flagNames(m_parsed, m_flows);
                if (std::find(names.begin(), names.end(), out) != names.end()) c.why = "There is a flag " + out + " already";
                else {
                    renameInCommands(m_files, n.name, out, false);
                    m_renamed[flagKey(out)] = flagKey(n.name);
                    for (const Flow& f : renameInFlows(m_flows, Named::Flag, n.name, out)) m_rows.emplace_back(f.id, f.row);
                }
                return c;
            });
            return;
        }
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Lines, answers and flow rows set it; answers can wait for it. Pull from it to an answer.");
        ImGui::PopTextWrapPos();
    }

    void drawLink(const Edge& edge) {
        const Edge e = edge;
        const char* title = e.kind == EdgeKind::Flow ? "Flow row" : e.kind == EdgeKind::Jump ? "Goes to another conversation" : e.kind == EdgeKind::After ? "One quest after the other" : e.kind == EdgeKind::Sets ? "Sets a flag" : "Waits for a flag";
        form::section(title);
        if (e.kind == EdgeKind::Flow) {
            if (const std::optional<FlowRow> r = rowNow(e.flow)) {
                form::labelText("Row", e.flow.c_str());
                form::labelText("When", (r->when + (r->from.empty() ? "" : " from " + r->from)).c_str());
                if (!r->also.empty()) form::labelText("And", r->also.c_str());
                form::labelText("Do", (r->run + (r->with.empty() ? "" : " " + r->with)).c_str());
            }
            if (mkkit::actionButton(nullptr, "Show in the Event Graph")) m_window->openFlowRow = e.flow;
            ImGui::SameLine();
        }
        if (mkkit::iconButton(icon::kTrash, "Delete", {.detail = "The line, not what it connects"})) edit({}, [&] { return disconnect(m_files, m_parsed, m_graph, e); });
    }

    // ---------------------------------------------------------------- Trying it
    void play(u32 id) {
        for (u32 i = 0; i < m_graph.reading.size(); ++i)
            if (m_graph.reading[i] == id) {
                m_player.startAt(i);
                m_trying = true;
            }
    }
    void drawTry() {
        if (m_live) {
            form::section("Running game");
            ImGui::TextDisabled(m_hereBox.empty() ? "Nobody is talking" : "The line on screen is lit");
            return;
        }
        if (!m_trying) return;
        form::section("Try it");
        m_player.drawBox(m_window->dt, [&](const char* event) { m_lastEvent = event; });
        if (!m_lastEvent.empty()) ImGui::TextDisabled("Last event: %s", m_lastEvent.c_str());
        if (mkkit::actionButton(nullptr, "Close")) m_player.stop(), m_trying = false, m_lastEvent.clear();
        m_player.drawFlags();
    }

    Window* m_window = nullptr;
    f64 m_time = 0.0, m_wait = 0.0;
    bool m_loaded = false;
    Files m_files;
    std::vector<unsigned long long> m_times;
    std::vector<Words> m_words;
    std::vector<unsigned long long> m_wordTimes;
    std::string m_language, m_mainLanguage;
    bool m_wordsChanged = false;
    std::vector<Flow> m_flows;
    Parsed m_parsed;
    Graph m_graph;
    Shown m_shown;
    bool m_flagsPicked = false; // by hand
    mkkit::History<State> m_history;
    std::vector<std::pair<std::string, std::optional<FlowRow>>> m_rows; // what the edit going on wants done to flow rows
    std::string m_note; // for the status bar
    char m_find[96] = {};

    mkkit::GraphView m_view;
    std::vector<mkkit::GraphBox> m_boxes;
    std::vector<mkkit::GraphLink> m_links;
    bool m_savePlaces = false;
    std::function<void()> m_later;
    // for the next rebuild
    u32 m_select = 0;
    std::string m_selectBox;
    std::pair<u32, ImVec2> m_placeNew{0, ImVec2()};
    std::map<std::string, std::string> m_renamed; // box now -> before

    dialogue::editor::Player m_player;
    bool m_trying = false, m_live = false;
    std::string m_lastEvent;
    std::string m_hereBox, m_shownBox;
    int m_hereRow = -1;
#ifdef STORY_HAS_QUEST
    const quest::Quests* m_quests = nullptr;
#endif
    std::map<std::string, f64> m_boxAt, m_flowAt;
    u32 m_traceTick = 0;
    std::string m_traceText;
};

} // namespace
} // namespace dialogue::story

MEALKIT_MODULE_WINDOW_FOR(dialogue_story, "dialogue", "Story", "Conversations, quests and what connects them as a graph", "dialogue quest") {
    static dialogue::story::StoryWindow story;
    story.draw(window);
}
