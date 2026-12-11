#pragma once

#include "Utf8Trans.h"
#include "Project.h"
#include <vector>
#include <algorithm>

// Timeline da guia Gravação: régua (compassos/tempo), faixas, clipes,
// fades, regiões, marcadores e playhead. Fase 1 = visualização + navegação.
class TimelinePanel : public juce::Component
{
public:
    Project::Data data;
    double pixelsPerSecond = 14.0;
    double scrollXSec = 0.0;
    double scrollY = 0.0;
    double playheadSec = 0.0;

    std::function<void (double)> onSeek;

    static constexpr int rulerH = 28;
    static constexpr int headerW = 150;
    static constexpr int minTrackH = 24;

    TimelinePanel() { setOpaque (true); }

    void setData (const Project::Data& d)
    {
        data = d;
        rebuildBars();
        scrollXSec = 0.0;
        scrollY = 0.0;
        repaint();
    }

    void setPlayhead (double sec) { playheadSec = sec; repaint(); }
    void setScrollSec (double sec) { scrollXSec = juce::jmax (0.0, sec); repaint(); }
    void setZoom (double pps) { pixelsPerSecond = juce::jlimit (2.0, 400.0, pps); repaint(); }

    double totalSeconds() const { return juce::jmax (1.0, data.lengthSeconds()); }

    //==========================================================================
    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff1e252a));

        const int w = getWidth();
        const int h = getHeight();
        const double t0 = scrollXSec;
        const double viewSec = juce::jmax (0.001, (double) (w - headerW) / pixelsPerSecond);
        const double t1 = t0 + viewSec;

        auto xFor = [&] (double sec) { return (float) (headerW + (sec - t0) * pixelsPerSecond); };

        // ---- fundo das faixas ----
        int y = rulerH - (int) scrollY;
        for (size_t i = 0; i < data.tracks.size(); ++i)
        {
            const int th = trackHeight (i);
            if (y + th >= rulerH && y < h)
            {
                g.setColour ((i % 2 == 0) ? juce::Colour (0xff232b31) : juce::Colour (0xff1f262b));
                g.fillRect (headerW, juce::jmax (rulerH, y), w - headerW, th);
            }

            y += th;
        }

        // ---- regiões ----
        for (auto& r : data.regions)
        {
            const float x0 = xFor (r.startSec);
            const float x1 = xFor (r.endSec);

            if (x1 < headerW || x0 > w)
                continue;

            g.setColour (juce::Colour (0x332f6f9f));
            g.fillRect (juce::jmax ((float) headerW, x0), (float) rulerH,
                        juce::jmax (0.0f, x1 - juce::jmax ((float) headerW, x0)), (float) (h - rulerH));

            g.setColour (juce::Colour (0xff7fa8c4));
            g.setFont (juce::Font (11.0f));
            g.drawText (r.name, (int) juce::jmax ((float) headerW, x0) + 3, 2,
                        160, rulerH - 2, juce::Justification::centredLeft);
        }

        // ---- linhas de compasso ----
        for (auto& b : bars)
        {
            const float x = xFor (b.time);

            if (x < headerW || x > w)
                continue;

            g.setColour (juce::Colour (0x22ffffff));
            g.drawVerticalLine ((int) x, (float) rulerH, (float) h);

            if (pixelsPerSecond * barSecondsAt (b.time) > 34.0f)
            {
                g.setColour (juce::Colour (0xff9fb0b8));
                g.setFont (juce::Font (10.0f));
                g.drawText (juce::String (b.number), (int) x + 2, 2, 40, rulerH - 2,
                            juce::Justification::centredLeft);
            }
        }

        // ---- marcadores ----
        for (auto& m : data.markers)
        {
            const float x = xFor (m.timeSec);

            if (x < headerW || x > w)
                continue;

            g.setColour (juce::Colour (0xffffc857));
            g.drawVerticalLine ((int) x, (float) rulerH, (float) h);
            g.setFont (juce::Font (10.0f));
            g.drawText (m.name, (int) x + 3, rulerH - 13, 120, 12, juce::Justification::centredLeft);
        }

        // ---- cabeçalhos das faixas ----
        g.setColour (juce::Colour (0xff2a343a));
        g.fillRect (0, rulerH, headerW, h - rulerH);

        y = rulerH - (int) scrollY;
        for (size_t i = 0; i < data.tracks.size(); ++i)
        {
            const int th = trackHeight (i);
            auto& tr = data.tracks[i];

            if (y + th >= rulerH && y < h)
            {
                g.setColour (juce::Colour (tr.colour));
                g.fillRect (0, juce::jmax (rulerH, y), 5, th);

                g.setColour (juce::Colour (0xffd6e0e5));
                g.setFont (juce::Font (12.0f));
                g.drawText (tr.name, 10, juce::jmax (rulerH, y), headerW - 14, th,
                            juce::Justification::centredLeft);

                g.setColour (juce::Colour (0xff2b363b));
                g.drawHorizontalLine (y + th - 1, 0.0f, (float) w);
            }

            y += th;
        }

        // ---- clipes ----
        for (auto& c : data.clips)
        {
            if (c.track < 0 || c.track >= (int) data.tracks.size())
                continue;

            const int cy = trackY (c.track);
            const int th = trackHeight ((size_t) c.track);
            const float x = xFor (c.positionSec);
            const float cw = (float) juce::jmax (1.0, c.lengthSec * pixelsPerSecond);

            if (x + cw < headerW || x > w || cy + th < rulerH || cy > h)
                continue;

            juce::Colour base (data.tracks[(size_t) c.track].colour);
            base = base.withMultipliedBrightness (c.muted ? 0.45f : 1.0f);

            juce::Rectangle<float> r (x, (float) cy + 2.0f, cw, (float) th - 4.0f);
            g.setColour (base.withAlpha (0.85f));
            g.fillRoundedRectangle (r, 3.0f);

            // fades
            g.setColour (juce::Colour (0x66000000));

            if (c.fadeInSec > 0.0)
            {
                const float fw = (float) (c.fadeInSec * pixelsPerSecond);
                juce::Path p;
                p.addTriangle (x, r.getBottom(), x + juce::jmin (fw, cw), r.getBottom(), x, r.getY());
                g.fillPath (p);
            }

            if (c.fadeOutSec > 0.0)
            {
                const float fw = (float) (c.fadeOutSec * pixelsPerSecond);
                juce::Path p;
                p.addTriangle (x + cw, r.getBottom(), x + cw - juce::jmin (fw, cw), r.getBottom(), x + cw, r.getY());
                g.fillPath (p);
            }

            if (c.missing)
            {
                g.setColour (juce::Colour (0xffff5555));
                g.drawRoundedRectangle (r, 3.0f, 1.5f);
            }

            g.setColour (juce::Colours::white.withAlpha (0.9f));
            g.setFont (juce::Font (10.0f));
            g.drawText (c.name, (int) x + 3, cy, (int) cw - 6, th, juce::Justification::centredLeft);
        }

        // ---- régua por cima ----
        g.setColour (juce::Colour (0xff2a343a));
        g.fillRect (0, 0, w, rulerH);
        g.setColour (juce::Colour (0xff3d4f58));
        g.drawHorizontalLine (rulerH - 1, 0.0f, (float) w);

        // ticks de tempo
        const double step = chooseTimeStep();
        for (double s = std::floor (t0 / step) * step; s <= t1; s += step)
        {
            const float x = xFor (s);

            if (x < headerW)
                continue;

            g.setColour (juce::Colour (0xff5a6a72));
            g.drawVerticalLine ((int) x, (float) (rulerH - 8), (float) rulerH);
            g.setColour (juce::Colour (0xff9fb0b8));
            g.setFont (juce::Font (10.0f));
            g.drawText (formatTime (s), (int) x + 2, 1, 60, rulerH - 8, juce::Justification::centredLeft);
        }

        // nome do projeto
        g.setColour (juce::Colour (0xffd6e0e5));
        g.setFont (juce::Font (12.0f, juce::Font::bold));
        g.drawText (data.name, 6, 1, headerW - 10, rulerH - 2, juce::Justification::centredLeft);

        // ---- playhead ----
        const float px = xFor (playheadSec);

        if (px >= headerW && px <= w)
        {
            g.setColour (juce::Colour (0xffe0453c));
            g.drawVerticalLine ((int) px, (float) rulerH, (float) h);
            juce::Path p;
            p.addTriangle (px - 5.0f, (float) rulerH - 9.0f, px + 5.0f, (float) rulerH - 9.0f, px, (float) rulerH);
            g.fillPath (p);
        }
    }

    //==========================================================================
    void mouseDown (const juce::MouseEvent& e) override { seekToMouse (e); }
    void mouseDrag (const juce::MouseEvent& e) override { seekToMouse (e); }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (e.mods.isCommandDown() || e.mods.isCtrlDown())
        {
            const double factor = wheel.deltaY > 0 ? 1.15 : (wheel.deltaY < 0 ? 1.0 / 1.15 : 1.0);
            const double before = scrollXSec + (double) (e.position.x - headerW) / pixelsPerSecond;
            pixelsPerSecond = juce::jlimit (2.0, 400.0, pixelsPerSecond * factor);
            scrollXSec = juce::jmax (0.0, before - (double) (e.position.x - headerW) / pixelsPerSecond);
        }
        else if (wheel.deltaX != 0.0f)
        {
            scrollXSec = juce::jmax (0.0, scrollXSec - (double) wheel.deltaX * 80.0 / pixelsPerSecond);
        }
        else
        {
            scrollY = juce::jmax (0.0, scrollY - (double) wheel.deltaY * 60.0);
        }

        repaint();
    }

private:
    struct BarMark { double time = 0.0; int number = 1; };
    std::vector<BarMark> bars;

    int trackHeight (size_t i) const
    {
        if (i >= data.tracks.size())
            return minTrackH;

        return (int) juce::jlimit ((double) minTrackH, 90.0, data.tracks[i].height);
    }

    int trackY (int index) const
    {
        int y = rulerH - (int) scrollY;

        for (int i = 0; i < index && i < (int) data.tracks.size(); ++i)
            y += trackHeight ((size_t) i);

        return y;
    }

    double barSecondsAt (double sec) const
    {
        const double bpm = data.bpmAt (sec);
        return (double) juce::jmax (1, data.numeratorAt (sec)) * 60.0 / juce::jmax (1.0, bpm);
    }

    double chooseTimeStep() const
    {
        const double steps[] = { 0.1, 0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0 };

        for (double s : steps)
            if (s * pixelsPerSecond >= 60.0)
                return s;

        return 600.0;
    }

    static juce::String formatTime (double sec)
    {
        const int total = (int) std::floor (sec);
        const int m = total / 60;
        const int s = total % 60;

        if (sec < 60.0)
            return juce::String (sec, sec < 10.0 ? 2 : 1) + "s";

        return juce::String (m) + ":" + juce::String (s).paddedLeft ('0', 2);
    }

    void seekToMouse (const juce::MouseEvent& e)
    {
        if (e.position.x < headerW)
            return;

        const double sec = scrollXSec + (double) (e.position.x - headerW) / pixelsPerSecond;
        playheadSec = juce::jmax (0.0, sec);

        if (onSeek)
            onSeek (playheadSec);

        repaint();
    }

    void rebuildBars()
    {
        bars.clear();

        const double end = totalSeconds() + 60.0;
        std::vector<Project::TempoPoint> map = data.tempoMap;

        if (map.empty())
            map.push_back ({ 0.0, data.bpm, data.numerator, data.denominator });

        int number = 1;

        for (size_t i = 0; i < map.size(); ++i)
        {
            const double segStart = map[i].timeSec;
            const double segEnd = (i + 1 < map.size()) ? map[i + 1].timeSec : end;
            const double bpm = juce::jmax (1.0, map[i].bpm);
            const int beats = juce::jmax (1, map[i].numerator);
            const double barDur = (double) beats * 60.0 / bpm;

            if (segStart > end)
                break;

            for (double t = segStart; t < segEnd && t < end; t += barDur)
                bars.push_back ({ t, number++ });
        }
    }
};
