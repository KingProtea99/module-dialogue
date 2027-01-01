#pragma once

#include "dialogue/view/DialogueView.h"

#if MEALKIT_HAS_AUDIO // a game without the audio engine module has no voices and no Speech
#include "mealkit/asset/Deform.h"
#include "mealkit/audio/Audio.h"

// The voice and the face of whoever speaks. A line with <<voice sound>> plays that sound event, and its recording moves the lips (the event needs
// `mouth true`). A line without one moves them while its letters appear. View only, so everyone's screen does it by itself:
//   speech.update(ctx.audio, state.talk, script, reveal, viewTime, &guardPosition);       // every frame, after fill()
//   if (speech.speaks("Guard")) asset::setMouth(model.morphs, weights, speech.mouth());   // on the speaker's model (asset/Deform.h)
namespace dialogue {

class Speech {
public:
    // seconds: view time. at: where the speaker stands, for a sound with a place (nullptr: heard everywhere the same)
    void update(mealkit::audio::Engine& audio, const Dialogue& d, const Script& s, const Reveal& r, mealkit::f64 seconds, const mealkit::Vec3* at = nullptr) {
        m_mouth = {};
        if (!isOpen(d) || d.line >= s.nodes.size()) {
            stop(audio);
            return;
        }
        const Node& node = s.nodes[d.line];
        if (d.line != m_line || d.shownAt != m_shownAt) {
            stop(audio);
            m_line = d.line;
            m_shownAt = d.shownAt;
            m_speaker = node.speaker;
            if (!node.voice.empty()) {
                m_voice = at ? audio.play(node.voice, *at) : audio.play2D(node.voice);
                const mealkit::audio::EventDef* def = audio.event(node.voice);
                m_measured = def && def->mouth;
            }
        }
        m_with = d.with;
        m_face = node.face;
        m_pose = node.pose;
        if (m_speaker.empty()) return; // a narrator has no face
        const bool voice = audio.playing(m_voice);
        if (voice && m_measured) {
            const mealkit::audio::MouthShape m = audio.mouthShape(m_voice);
            m_mouth = {m.open, m.a, m.i, m.u, m.e, m.o};
        } else if (voice || (node.voice.empty() && r.line == d.line && !r.done())) {
            m_mouth = mealkit::asset::talkShape(seconds, d.line);
        }
    }
    // The conversation closed, or the match ended: a voice that still talks fades out
    void stop(mealkit::audio::Engine& audio) {
        if (audio.playing(m_voice)) audio.stop(m_voice, 0.1f);
        m_voice = {};
        m_measured = false;
        m_line = kEnd;
        m_speaker.clear();
        m_face.clear();
        m_pose.clear();
        m_mouth = {};
    }

    bool speaks(std::string_view speaker) const { return !m_speaker.empty() && m_speaker == speaker; } // as written in the script
    const std::string& speaker() const { return m_speaker; } // "" = nobody
    u32 with() const { return m_with; }                      // Dialogue::with, to find the character in a game that has one per conversation
    const mealkit::asset::MouthShape& mouth() const { return m_mouth; }
    const std::string& face() const { return m_face; } // <<face>> of the line, "" = as usual: a shape key or picture of the game's model
    const std::string& pose() const { return m_pose; } // <<pose>> of the line: a clip or animation parameter of the game's

private:
    mealkit::audio::Handle m_voice;
    bool m_measured = false;
    u32 m_line = kEnd, m_shownAt = 0, m_with = 0;
    std::string m_speaker, m_face, m_pose;
    mealkit::asset::MouthShape m_mouth;
};

} // namespace dialogue
#endif // MEALKIT_HAS_AUDIO
