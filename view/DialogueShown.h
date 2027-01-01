#pragma once

#include <atomic>

// Notices a game that runs conversations but never draws them: the module is in the project and a flow row starts a conversation, yet no
// code shows a dialogue::Box. Whoever fills a view model says so here (fill() in DialogueView.h); DialogueShown.cpp listens to the simulation.
namespace dialogue {

// Counted up by every fill(). One per program: the simulation never reads it
inline std::atomic<unsigned> gFills{0};

} // namespace dialogue
