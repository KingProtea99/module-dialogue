// Says in the log when a conversation is open and nothing draws it (DialogueShown.h). In the game and the editor only: a headless run has no
// view/ code, so nobody listens there.
#include "dialogue/view/DialogueShown.h"

#include "dialogue/sim/DialogueSystem.h"

#include "mealkit/core/Log.h"
#include "mealkit/core/Services.h"

#include <chrono>

namespace dialogue {
namespace {

class NotShown {
public:
    explicit NotShown(void (*open)()) : m_watcher{open} { mealkit::services::provide(m_watcher); }
    ~NotShown() { mealkit::services::withdraw(m_watcher); }

    void conversationOpen() {
        if (m_said) return;
        const auto now = std::chrono::steady_clock::now();
        const unsigned fills = gFills.load(std::memory_order_relaxed);
        // Real seconds and several ticks: a slow first frame, or a player catching up after joining, is not a missing box
        if (m_ticks == 0 || fills != m_fills || now - m_last > std::chrono::seconds(1)) {
            m_fills = fills;
            m_since = now;
            m_ticks = 0;
        }
        m_last = now;
        if (++m_ticks < 30 || now - m_since < std::chrono::seconds(2)) return;
        m_said = true;
        MEALKIT_WARN("dialogue: a conversation is open, but this game doesn't draw it. GameSession::update has to call dialogue::Box::update "
                     "(modules/dialogue/docs/index.md \"Designer surface\")");
    }

private:
    Watcher m_watcher;
    unsigned m_fills = 0, m_ticks = 0;
    std::chrono::steady_clock::time_point m_since, m_last;
    bool m_said = false; // once per run
};

extern NotShown gNotShown;
NotShown gNotShown{[] { gNotShown.conversationOpen(); }};

} // namespace
} // namespace dialogue
