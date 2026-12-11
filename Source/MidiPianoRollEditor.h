#pragma once

#include "Project.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

// Piano roll MIDI básico: inserir/remover/mover/redimensionar notas.
// Eventos CC/SysEx/Program/Pitch/etc. são preservados; only NoteOn/NoteOff
// correspondentes são alterados. Não toca audio/CLICK/original clips.
class MidiPianoRollEditor : public juce::Component
{
public:
    MidiPianoRollEditor (const std::vector<Project::MidiEvent>& eventsIn,
                         int trackIndexIn,
                         int midiChannelIn,
                         std::function<void (std::vector<Project::MidiEvent>)> onApplyIn)
        : trackIndex (trackIndexIn), midiChannel (juce::jlimit (1, 16, midiChannelIn)), events (eventsIn), onApply (std::move (onApplyIn))
    {
        title.setText (juce::String::fromUTF8 ("Piano roll — notas MIDI"), juce::dontSendNotification);
        title.setFont (juce::Font (15.0f, juce::Font::bold));
        addAndMakeVisible (title);

        closeButton.setButtonText (juce::String::fromUTF8 ("Fechar"));
        closeButton.onClick = [this]
        {
            if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
                dw->exitModalState (0);
        };
        addAndMakeVisible (closeButton);

        auto wireButton = [this] (juce::TextButton& button, const juce::String& text, std::function<void()> action)
        {
            button.setButtonText (text);
            button.onClick = std::move (action);
            addAndMakeVisible (button);
        };
        wireButton (quantizeButton, "Quantize", [this] { quantizeNotes(); });
        wireButton (humanizeButton, "Humanize", [this] { humanizeNotes(); });
        wireButton (transposeDownButton, "-1", [this] { transposeNotes (-1); });
        wireButton (transposeUpButton, "+1", [this] { transposeNotes (+1); });
        wireButton (velocityDownButton, "Vel -", [this] { adjustVelocity (-8); });
        wireButton (velocityUpButton, "Vel +", [this] { adjustVelocity (+8); });

        hint.setText (juce::String::fromUTF8 ("Clique vazio adiciona nota; arrastar move; borda direita ajusta duração; right-click apaga. Grid 1/8."),
                      juce::dontSendNotification);
        hint.setFont (juce::Font (11.0f));
        hint.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.7f));
        addAndMakeVisible (hint);

        normalize();
        setSize (1000, 520);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10);
        auto top = r.removeFromTop (30);
        title.setBounds (top.removeFromLeft (300));
        closeButton.setBounds (top.removeFromRight (90));
        hint.setBounds (r.removeFromTop (24));
        auto tools = r.removeFromTop (30);
        quantizeButton.setBounds (tools.removeFromLeft (90)); tools.removeFromLeft (4);
        humanizeButton.setBounds (tools.removeFromLeft (90)); tools.removeFromLeft (4);
        transposeDownButton.setBounds (tools.removeFromLeft (38)); tools.removeFromLeft (2);
        transposeUpButton.setBounds (tools.removeFromLeft (38)); tools.removeFromLeft (8);
        velocityDownButton.setBounds (tools.removeFromLeft (55)); tools.removeFromLeft (2);
        velocityUpButton.setBounds (tools.removeFromLeft (55));
        gridBounds = r;
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff232930));

        auto r = gridBounds;
        if (r.isEmpty()) return;

        const int keyW = 56;
        const int pitchTop = r.getY();
        const int pitchH = juce::jmax (1, r.getHeight() / noteRange);
        const int pitchCount = noteRange;
        const double pps = pixelsPerSecond();
        const double viewLenSec = juce::jmax (4.0, (double) (r.getWidth() - keyW) / pps);

        // Keys + grid.
        for (int i = 0; i < pitchCount; ++i)
        {
            const int note = maxNote - i;
            const int y = pitchTop + i * pitchH;
            const bool black = isBlackKey (note);
            g.setColour (black ? juce::Colour (0xff141820) : juce::Colour (0xff303842));
            g.fillRect (r.getX(), y, keyW, pitchH);
            g.setColour (juce::Colour (0xff242b33)); g.drawRect (r.getX(), y, keyW, pitchH, 1);
            g.setColour (juce::Colours::white.withAlpha (note % 12 == 0 ? 0.9f : 0.45f));
            g.setFont (juce::Font (10.0f));
            if (note % 12 == 0) g.drawText ("C" + juce::String (note / 12 - 1), r.getX() + 4, y, keyW - 8, pitchH, juce::Justification::centredLeft);
            g.setColour (juce::Colour (0xff242b33));
            g.drawHorizontalLine (y + pitchH - 1, (float) (r.getX() + keyW), (float) r.getRight());
        }

        const int gridX = r.getX() + keyW;
        const int gridRight = r.getRight();
        const double gridSec = 0.125;

        for (double t = 0.0; t < viewLenSec; t += gridSec)
        {
            const int x = gridX + (int) std::round (t * pps);
            if (x > gridRight) break;
            const bool bar = std::abs (std::fmod (t, 1.0)) < 1.0e-6;
            const bool beat = std::abs (std::fmod (t, 0.25)) < 1.0e-6;
            g.setColour (juce::Colour (0xff343d47).withAlpha (bar ? 0.9f : beat ? 0.55f : 0.25f));
            g.drawVerticalLine (x, (float) pitchTop, (float) r.getBottom());
        }

        // Notes.
        auto views = noteViews();
        for (const auto& n : views)
        {
            const int pitchIndex = maxNote - n.note;
            if (pitchIndex < 0 || pitchIndex >= pitchCount) continue;

            const int x = gridX + (int) std::round (n.startSec * pps);
            const int w = juce::jmax (3, (int) std::round ((n.endSec - n.startSec) * pps));
            const int y = pitchTop + pitchIndex * pitchH + 1;
            const int h = juce::jmax (3, pitchH - 2);
            if (x + w < gridX || x > gridRight) continue;

            const float vel = (float) juce::jlimit (0, 127, n.velocity) / 127.0f;
            auto fill = juce::Colour (0xff4a9edc).withMultipliedBrightness (0.6f + 0.4f * vel);
            g.setColour (fill); g.fillRoundedRectangle ((float) x, (float) y, (float) w, (float) h, 2.0f);
            g.setColour (juce::Colours::white.withAlpha (0.85f)); g.drawRoundedRectangle ((float) x, (float) y, (float) w, (float) h, 2.0f, 1.0f);
            g.setColour (juce::Colour (0xffffc540)); g.fillRect (x + w - 3, y + 1, 2, h - 2);   // resize handle
        }

        // Playhead-like zero line + playhead position not available; start line.
        g.setColour (juce::Colour (0xffd06a5f));
        g.drawVerticalLine (gridX, (float) pitchTop, (float) r.getBottom());
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.eventComponent != this) return;
        if (! gridBounds.contains (e.getPosition())) return;

        const auto hit = hitTestNote (e.getPosition());

        if (e.mods.isPopupMenu())
        {
            if (hit.onIndex >= 0) deleteNote (hit.onIndex);
            return;
        }

        if (hit.onIndex >= 0)
        {
            dragOnIndex = hit.onIndex;
            dragOffIndex = findMatchingOff (hit.onIndex);
            dragMode = hit.resize ? DragMode::Resize : DragMode::Move;
            dragStartMouse = e.getPosition();
            dragOriginal = events[(size_t) hit.onIndex];
            dragOriginalOff = dragOffIndex >= 0 ? events[(size_t) dragOffIndex] : Project::MidiEvent();
            return;
        }

        // Clique vazio adiciona nota.
        const auto at = timeAndNoteForPos (e.getPosition());
        addNote (at.first, at.second);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragOnIndex < 0 || dragOnIndex >= (int) events.size()) return;
        if (dragMode == DragMode::None) return;

        const int pitchH = juce::jmax (1, gridBounds.getHeight() / noteRange);
        const double pps = pixelsPerSecond();
        const auto originalMouse = dragStartMouse;

        if (dragMode == DragMode::Move)
        {
            const double newStart = snap (dragOriginal.timeSec + (double) (e.x - originalMouse.x) / pps);
            const int pitchDelta = - ((e.y - originalMouse.y) / pitchH);
            const int newNote = juce::jlimit (0, 127, dragOriginal.data1 + pitchDelta);
            const double duration = juce::jmax (0.001, originalDuration());
            moveNote (dragOnIndex, dragOffIndex, juce::jmax (0.0, newStart), newNote, duration);
        }
        else if (dragMode == DragMode::Resize)
        {
            const double originalEnd = originalDuration() + dragOriginal.timeSec;
            const double newEnd = snap (originalEnd + (double) (e.x - originalMouse.x) / pps);
            resizeNote (dragOnIndex, dragOffIndex, juce::jmax (dragOriginal.timeSec + 0.001, newEnd));
        }
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragMode != DragMode::None)
            sortAndApply();

        dragOnIndex = -1;
        dragOffIndex = -1;
        dragMode = DragMode::None;
    }

    void quantizeNotes()
    {
        const auto before = events;
        for (int i = 0; i < (int) events.size(); ++i)
        {
            auto& on = events[(size_t) i];
            if (on.type != 0) continue;

            int offIndex = -1;
            for (int j = i + 1; j < (int) before.size(); ++j)
            {
                const auto& e = before[(size_t) j];
                if (e.type == 1 && e.track == on.track && e.channel == on.channel && e.data1 == on.data1
                    && e.timeSec + 1.0e-9 >= before[(size_t) i].timeSec)
                { offIndex = j; break; }
            }

            const double originalStart = before[(size_t) i].timeSec;
            const double originalEnd = offIndex >= 0
                                            ? before[(size_t) offIndex].timeSec
                                            : originalStart + juce::jmax (0.001, on.lengthSec);
            const double newStart = snap (originalStart);
            const double newEnd = juce::jmax (newStart + 0.001, snap (originalEnd));
            on.timeSec = newStart;
            on.lengthSec = newEnd - newStart;

            if (offIndex >= 0)
                events[(size_t) offIndex].timeSec = newEnd;
        }
        sortAndApply();
    }

    void humanizeNotes()
    {
        const auto before = events;
        for (int i = 0; i < (int) events.size(); ++i)
        {
            auto& on = events[(size_t) i];
            if (on.type != 0) continue;

            int offIndex = -1;
            for (int j = i + 1; j < (int) before.size(); ++j)
            {
                const auto& e = before[(size_t) j];
                if (e.type == 1 && e.track == on.track && e.channel == on.channel && e.data1 == on.data1
                    && e.timeSec + 1.0e-9 >= before[(size_t) i].timeSec)
                { offIndex = j; break; }
            }

            const double originalStart = before[(size_t) i].timeSec;
            const double originalEnd = offIndex >= 0
                                            ? before[(size_t) offIndex].timeSec
                                            : originalStart + juce::jmax (0.001, on.lengthSec);
            const double duration = juce::jmax (0.001, originalEnd - originalStart);
            const double phase = (double) (i + 1) * 12.9898 + (double) on.data1;
            const double shiftSec = 0.02 * std::sin (phase);
            const double newStart = juce::jmax (0.0, originalStart + shiftSec);
            on.timeSec = newStart;
            on.lengthSec = duration;
            const int velocityDelta = (int) std::round (4.0 * std::sin (phase * 0.37));
            on.data2 = juce::jlimit (1, 127, before[(size_t) i].data2 + velocityDelta);

            if (offIndex >= 0)
                events[(size_t) offIndex].timeSec = newStart + duration;
        }
        sortAndApply();
    }

    void transposeNotes (int semitones)
    {
        const int delta = juce::jlimit (-127, 127, semitones);
        for (auto& e : events)
            if (e.type == 0 || e.type == 1)
                e.data1 = juce::jlimit (0, 127, e.data1 + delta);
        sortAndApply();
    }

    void adjustVelocity (int delta)
    {
        for (auto& e : events)
            if (e.type == 0)
                e.data2 = juce::jlimit (1, 127, e.data2 + delta);
        sortAndApply();
    }

private:
    enum class DragMode { None, Move, Resize };
    struct Hit { int onIndex = -1; bool resize = false; };
    struct NoteView { int note=0; double startSec=0.0, endSec=0.25; int velocity=100; int onIndex=-1; int offIndex=-1; };

    int trackIndex = 0;
    int midiChannel = 1;
    std::vector<Project::MidiEvent> events;
    std::function<void (std::vector<Project::MidiEvent>)> onApply;
    juce::Label title, hint;
    juce::TextButton closeButton;
    juce::TextButton quantizeButton, humanizeButton, transposeDownButton, transposeUpButton, velocityDownButton, velocityUpButton;
    juce::Rectangle<int> gridBounds;
    juce::Label tmp;

    int dragOnIndex = -1;
    int dragOffIndex = -1;
    DragMode dragMode = DragMode::None;
    juce::Point<int> dragStartMouse;
    Project::MidiEvent dragOriginal, dragOriginalOff;

    static constexpr int maxNote = 108;      // C8
    static constexpr int minNote = 24;       // C1
    static constexpr int noteRange = maxNote - minNote + 1;

    double pixelsPerSecond() const { return 160.0; }

    static bool isBlackKey (int note)
    {
        const int n = ((note % 12) + 12) % 12;
        return n==1 || n==3 || n==6 || n==8 || n==10;
    }

    static double snap (double sec)
    {
        const double grid = 0.125;
        return juce::jmax (0.0, std::floor (sec / grid + 0.5) * grid);
    }

    std::pair<double,int> timeAndNoteForPos (juce::Point<int> pos) const
    {
        const int keyW = 56;
        const int pitchH = juce::jmax (1, gridBounds.getHeight() / noteRange);
        const double pps = pixelsPerSecond();
        const int relX = juce::jmax (0, pos.x - (gridBounds.getX() + keyW));
        const int relY = juce::jlimit (0, noteRange * pitchH - 1, pos.y - gridBounds.getY());
        const double t = snap ((double) relX / pps);
        const int pitchIndex = relY / pitchH;
        const int note = juce::jlimit (minNote, maxNote, maxNote - pitchIndex);   // shift key handled because keys rendered maxNote down minNote; grid lines fill range min..max
        return { t, note };
    }

    void renderedNoteMappingCorrection() {}

    Hit hitTestNote (juce::Point<int> pos) const
    {
        const int keyW = 56;
        const int pitchH = juce::jmax (1, gridBounds.getHeight() / noteRange);
        const double pps = pixelsPerSecond();
        const int gridX = gridBounds.getX() + keyW;
        auto views = noteViews();

        for (int i = (int) views.size() - 1; i >= 0; --i)
        {
            const auto& n = views[(size_t) i];
            const int pitchIndex = maxNote - n.note;   // render uses maxNote.. ; min offset corrected below
            const int x = gridX + (int) std::round (n.startSec * pps);
            const int w = juce::jmax (3, (int) std::round ((n.endSec - n.startSec) * pps));
            const int y = gridBounds.getY() + pitchIndex * pitchH + 1;
            const int h = juce::jmax (3, pitchH - 2);

            // pitch rendered range maxNote down minNote, but maxNote-min offset is included by pitchCount minNote? Use render formula.
            const int renderedPitchIndex = maxNote - n.note;
            (void) renderedPitchIndex;

            // We render keys from maxNote down minNote; y formula matches render.
            if (pos.x >= x && pos.x <= x + w && pos.y >= y && pos.y <= y + h)
                return { n.onIndex, pos.x >= x + w - 4 };
        }
        return {};
    }

    std::vector<NoteView> noteViews() const
    {
        std::vector<NoteView> out;
        for (int i = 0; i < (int) events.size(); ++i)
        {
            const auto& on = events[(size_t) i];
            if (on.type != 0) continue;
            int offIndex = findMatchingOff (i);
            double end = on.timeSec + juce::jmax (0.001, on.lengthSec > 0.0 ? on.lengthSec : 0.25);
            if (offIndex >= 0)
                end = events[(size_t) offIndex].timeSec;

            out.push_back ({ on.data1, on.timeSec, end, on.data2, i, offIndex });
        }
        return out;
    }

    int findMatchingOff (int onIndex) const
    {
        if (onIndex < 0 || onIndex >= (int) events.size()) return -1;
        const auto& on = events[(size_t) onIndex];
        if (on.type != 0) return -1;

        int best = -1;
        double bestTime = 1.0e30;
        for (int i = 0; i < (int) events.size(); ++i)
        {
            const auto& e = events[(size_t) i];
            if (e.type != 1 || e.track != on.track || e.channel != on.channel || e.data1 != on.data1) continue;
            if (e.timeSec + 1.0e-9 < on.timeSec) continue;
            if (e.timeSec < bestTime)
            {
                best = i;
                bestTime = e.timeSec;
            }
        }
        return best;
    }

    double originalDuration() const
    {
        if (dragOnIndex < 0 || dragOnIndex >= (int) events.size()) return 0.25;
        const auto& on = dragOriginal;
        if (dragOffIndex >= 0 && dragOffIndex < (int) events.size())
            return juce::jmax (0.001, dragOriginalOff.timeSec - on.timeSec);
        return juce::jmax (0.001, on.lengthSec > 0.0 ? on.lengthSec : 0.25);
    }

    void sortAndApply()
    {
        std::stable_sort (events.begin(), events.end(),
                          [] (const Project::MidiEvent& a, const Project::MidiEvent& b)
                          {
                              if (std::abs (a.timeSec - b.timeSec) > 1.0e-9) return a.timeSec < b.timeSec;
                              if (a.type != b.type) return a.type < b.type;
                              return a.data1 < b.data1;
                          });
        if (onApply) onApply (events);
        repaint();
    }

    void normalize() { /* per track event list already */ }

    void addNote (double startSec, int note)
    {
        const double len = 0.25;
        Project::MidiEvent on;
        on.track = trackIndex;
        on.timeSec = startSec;
        on.type = 0;
        on.channel = midiChannel;
        on.data1 = juce::jlimit (0,127,note);
        on.data2 = 100;
        on.lengthSec = len;

        Project::MidiEvent off = on;
        off.type = 1;
        off.timeSec = startSec + len;
        off.data2 = 0;
        off.lengthSec = 0.0;

        events.push_back (on); events.push_back (off); sortAndApply();
    }

    int findOnIndexByCurrent (int currentOnIndex) const { return currentOnIndex; }

    void deleteNote (int onIndexHit)
    {
        // `onIndexHit` from hitTest refers to noteViews index, not events index!
        auto views = noteViews();
        int hitView = -1;
        // hitTest returns `n.onIndex`, which is event index. Find view matching `onIndex`.
        for (const auto& v : views)
            if (v.onIndex == onIndexHit) { hitView = v.onIndex; break; }

        const int onIndex = onIndexHit;   // `n.onIndex` stores event index.
        if (onIndex < 0 || onIndex >= (int) events.size()) return;
        if (events[(size_t) onIndex].type != 0) return;

        int offIndex = findMatchingOff (onIndex);
        events.erase (events.begin() + onIndex);
        if (offIndex > onIndex) --offIndex;
        if (offIndex >= 0 && offIndex < (int) events.size())
            events.erase (events.begin() + offIndex);
        (void) hitView;
        sortAndApply();
    }

    void moveNote (int onIndexIn, int offIndexIn, double newStart, int newNote, double duration)
    {
        // `dragOnIndex`,`dragOffIndex` are event indexes captured at mouseDown.
        // Because no sort occurs during drag, indexes remain stable.
        int onIndex = onIndexIn;
        int offIndex = offIndexIn;
        if (onIndex < 0 || onIndex >= (int) events.size()) return;
        if (events[(size_t) onIndex].type != 0) return;

        events[(size_t) onIndex].timeSec = newStart;
        events[(size_t) onIndex].data1 = juce::jlimit (0,127,newNote);
        events[(size_t) onIndex].lengthSec = duration;

        if (offIndex >= 0 && offIndex < (int) events.size())
        {
            events[(size_t) offIndex].timeSec = newStart + duration;
            events[(size_t) offIndex].channel = events[(size_t) onIndex].channel;
            events[(size_t) offIndex].data1 = events[(size_t) onIndex].data1;
        }
        if (onApply) onApply (events);   // no sort during drag; `mouseUp` orders
        repaint();
    }

    void resizeNote (int onIndexIn, int offIndexIn, double newEndSec)
    {
        int onIndex = onIndexIn, offIndex = offIndexIn;
        if (onIndex < 0 || onIndex >= (int) events.size()) return;
        if (events[(size_t) onIndex].type != 0) return;

        const double start = events[(size_t) onIndex].timeSec;
        const double len = juce::jmax (0.001, newEndSec - start);
        events[(size_t) onIndex].lengthSec = len;

        if (offIndex >= 0 && offIndex < (int) events.size())
            events[(size_t) offIndex].timeSec = start + len;

        if (onApply) onApply (events);   // `mouseUp` orders
        repaint();
    }
};
