#pragma once

#include "Project.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

// Editor de curva CC por controller. Eventos outros tipos preservados.
// Clique vazio insere ponto; arrasta ponto; right-click apaga. Grid.
class MidiCcCurveEditor : public juce::Component
{
public:
    MidiCcCurveEditor (const std::vector<Project::MidiEvent>& eventsIn,
                       int trackIndexIn,
                       int midiChannelIn,
                       int controllerIn,
                       std::function<void (std::vector<Project::MidiEvent>)> onApplyIn)
        : trackIndex (trackIndexIn), midiChannel (juce::jlimit (1,16,midiChannelIn)), controller (juce::jlimit (0,127,controllerIn)),
          events (eventsIn), onApply (std::move (onApplyIn))
    {
        title.setText (juce::String::fromUTF8 ("Curva MIDI CC"), juce::dontSendNotification);
        title.setFont (juce::Font (15.0f, juce::Font::bold));
        addAndMakeVisible (title);

        for (int cc = 0; cc <= 127; ++cc)
            controllerBox.addItem ("CC" + juce::String (cc), cc + 1);   // `CC7`, `CC64`, ... todos controllers
        controllerBox.setSelectedId (controller + 1, juce::dontSendNotification);
        controllerBox.onChange = [this]
        {
            const int id = controllerBox.getSelectedId();
            if (id > 0)
            {
                controller = juce::jlimit (0, 127, id - 1);
                repaint();
            }
        };
        addAndMakeVisible (controllerBox);

        closeButton.setButtonText (juce::String::fromUTF8 ("Fechar"));
        closeButton.onClick = [this]
        {
            if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
                dw->exitModalState (0);
        };
        addAndMakeVisible (closeButton);

        hint.setText (juce::String::fromUTF8 ("Clique vazio adiciona; arrasta ponto; right-click apaga. CC 0..127."), juce::dontSendNotification);
        hint.setFont (juce::Font (11.0f));
        hint.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.7f));
        addAndMakeVisible (hint);

        setSize (1000, 420);
    }

    static juce::StringArray controllerChoices()
    {
        return {
            "0 Bank Select", "1 Mod Wheel", "2 Breath", "4 Foot",
            "5 Portamento", "6 Data Entry", "7 Volume", "8 Balance",
            "10 Pan", "11 Expression", "32 Bank LSB", "38 Data LSB",
            "64 Sustain", "65 Portamento On", "66 Sostenuto", "67 Soft Pedal",
            "68 Legato", "71 Resonance", "74 Brightness", "91 Reverb", "93 Chorus",
            "98 NRPN LSB", "99 NRPN MSB", "100 RPN LSB", "101 RPN MSB",
            "120 All Sound Off", "121 Reset Controllers", "123 All Notes Off"
        };
    }

    static int findControllerChoice (int controllerNumber)
    {
        auto choices = controllerChoices();
        for (int i = 0; i < choices.size(); ++i)
            if (choices[i].getIntValue() == controllerNumber)
                return i;
        return 0;
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10);
        auto top = r.removeFromTop (30);
        title.setBounds (top.removeFromLeft (300));
        controllerBox.setBounds (top.removeFromLeft (220));
        closeButton.setBounds (top.removeFromRight (90));
        hint.setBounds (r.removeFromTop (24));
        gridBounds = r.reduced (0, 8);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff232930));
        if (gridBounds.isEmpty()) return;

        // Grid + value labels.
        const auto r = gridBounds;
        g.setColour (juce::Colour (0xff303842));
        g.drawRect (r, 1);

        for (int v = 0; v <= 4; ++v)
        {
            const int y = r.getY() + (int) std::round ((double) v * r.getHeight() / 4.0);
            g.setColour (juce::Colour (0xff343d47)); g.drawHorizontalLine (y, (float) r.getX(), (float) r.getRight());
            g.setColour (juce::Colours::white.withAlpha (0.65f)); g.setFont (juce::Font (10.0f));
            g.drawText (juce::String (127 - v * 32).substring (0,4), 4, y - 6, 30, 12, juce::Justification::centredRight);
        }

        // Controller title.
        g.setColour (juce::Colours::white); g.setFont (juce::Font (12.0f));
        g.drawText ("CC" + juce::String (controller), r.getX() + 4, r.getY() + 4, 120, 18, juce::Justification::centredLeft);

        auto pts = points();
        juce::Path curve;
        bool first = true;
        int prevValue = 0;

        // Steps between events + initial/final. Show connected curve.
        for (const auto& p : pts)
        {
            const auto pos = posFor (p.timeSec, p.value);
            if (first) { curve.startNewSubPath (pos); first=false; }
            else curve.lineTo (pos);
            prevValue = p.value;
        }
        (void) prevValue;
        g.setColour (juce::Colour (0xff4a9edc)); g.strokePath (curve, juce::PathStrokeType (1.5f));

        for (const auto& p : pts)
        {
            const auto pos = posFor (p.timeSec, p.value);
            g.setColour (juce::Colour (0xff4a9edc)); g.fillEllipse (pos.x - 4.0f, pos.y - 4.0f, 8.0f, 8.0f);
            g.setColour (juce::Colours::white); g.drawEllipse (pos.x - 4.0f, pos.y - 4.0f, 8.0f, 8.0f, 1.0f);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.eventComponent != this || ! gridBounds.contains (e.getPosition())) return;

        int hit = hitPoint (e.getPosition());

        if (e.mods.isPopupMenu())
        {
            if (hit >= 0) erasePoint (hit);
            return;
        }

        if (hit >= 0)
        {
            dragEventIndex = hit;
            return;
        }

        addPoint (e.getPosition());
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragEventIndex < 0 || dragEventIndex >= (int) events.size()) return;

        const auto timeValue = timeValueFor (e.getPosition());
        events[(size_t) dragEventIndex].timeSec = timeValue.first;
        events[(size_t) dragEventIndex].data2 = timeValue.second;
        propagate();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragEventIndex >= 0) { sortAndApply(); }
        dragEventIndex = -1;
    }

private:
    struct Point { double timeSec=0.0; int value=0; int eventIndex=-1; };

    int trackIndex = 0;
    int midiChannel = 1;
    int controller = 7;
    std::vector<Project::MidiEvent> events;
    std::function<void (std::vector<Project::MidiEvent>)> onApply;
    juce::Label title, hint;
    juce::ComboBox controllerBox;
    juce::TextButton closeButton;
    juce::Rectangle<int> gridBounds;
    int dragEventIndex = -1;

    double viewLenSec() const
    {
        double last = 4.0;
        for (const auto& e : events)
            if (e.type == 2 && e.data1 == controller)
                last = juce::jmax (last, e.timeSec + 0.25);
        return last;
    }

    std::vector<Point> points() const
    {
        std::vector<Point> out;
        for (int i = 0; i < (int) events.size(); ++i)
        {
            const auto& e = events[(size_t) i];
            if (e.type != 2 || e.data1 != controller) continue;
            out.push_back ({ e.timeSec, juce::jlimit (0,127,e.data2), i });
        }
        std::sort (out.begin(), out.end(), [] (const Point& a, const Point& b) { return a.timeSec < b.timeSec; });
        return out;
    }

    juce::Point<float> posFor (double timeSec, int value) const
    {
        const double len = viewLenSec();
        const float x = (float) gridBounds.getX() + (float) ((timeSec / len) * gridBounds.getWidth());
        const float y = (float) gridBounds.getY() + (float) ((1.0 - (double) juce::jlimit (0,127,value) / 127.0) * gridBounds.getHeight());
        return { x, y };
    }

    std::pair<double,int> timeValueFor (juce::Point<int> pos) const
    {
        const double len = viewLenSec();
        const double t = juce::jmax (0.0, (double) (pos.x - gridBounds.getX()) / juce::jmax (1, gridBounds.getWidth()) * len);
        const double snapped = std::floor (t * 16.0 + 0.5) / 16.0;   // 1/16 s
        const double v01 = 1.0 - (double) (pos.y - gridBounds.getY()) / juce::jmax (1, gridBounds.getHeight());
        const int value = juce::jlimit (0,127, (int) std::round (v01 * 127.0));
        return { snapped, value };
    }

    int hitPoint (juce::Point<int> pos) const
    {
        for (const auto& p : points())
        {
            const auto pp = posFor (p.timeSec, p.value);
            if (pp.getDistanceFrom (juce::Point<float> ((float) pos.x, (float) pos.y)) <= 8.0f)
                return p.eventIndex;
        }
        return -1;
    }

    void addPoint (juce::Point<int> pos)
    {
        const auto tv = timeValueFor (pos);
        Project::MidiEvent ev;
        ev.track = trackIndex;
        ev.timeSec = tv.first;
        ev.type = 2;
        ev.channel = midiChannel;
        ev.data1 = controller;
        ev.data2 = tv.second;
        events.push_back (ev);
        sortAndApply();
    }

    void erasePoint (int eventIndex)
    {
        if (eventIndex < 0 || eventIndex >= (int) events.size()) return;
        if (events[(size_t) eventIndex].type != 2 || events[(size_t) eventIndex].data1 != controller) return;
        events.erase (events.begin() + eventIndex);
        sortAndApply();
    }

    void propagate()
    {
        if (onApply) onApply (events);
        repaint();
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
        propagate();
    }
};
