#pragma once

#include "Utf8Trans.h"
#include "Session.h"
#include "MR18Osc.h"
#include "Player.h"
#include "EqPresets.h"
#include "CompPresets.h"
#include "GatePresets.h"
#include "XAirParams.h"
#include "ChannelPanel.h"
#include <juce_gui_basics/juce_gui_basics.h>

using namespace juce;

// Forward declaration
class ChannelEditorComponent;

inline void showChannelEditor (Session& session, MR18Osc& osc, Player& player, int channel);

// ============================================================================
// CURVE COMPONENTS
// ============================================================================
class CurveComponent : public Component, private Timer
{
public:
    CurveComponent() { startTimerHz (30); }
    ~CurveComponent() override { stopTimer(); }
    void timerCallback() override { repaint(); }
    void setChannel (int ch) { channel = ch; repaint(); }
    void setSession (Session* s) { session = s; }
    void setPlayer (Player* p) { player = p; }

protected:
    int channel = -1;
    Session* session = nullptr;
    Player* player = nullptr;

    void drawBackground (Graphics& g, Rectangle<int> area, const String& label)
    {
        g.setColour (Colour (0xff1a1f26));
        g.fillRoundedRectangle (area.toFloat(), 6.0f);
        g.setColour (Colour (0xff2c353f));
        g.drawRoundedRectangle (area.toFloat(), 6.0f, 1.0f);
        g.setColour (Colour (0xff8fa0ad));
        g.setFont (Font (11.0f, Font::bold));
        g.drawText (label, area.reduced (8, 4).removeFromTop (20), Justification::centredLeft);
    }
    void drawGrid (Graphics& g, Rectangle<int> area, int xDiv, int yDiv, Colour color = Colour (0xff2c353f))
    {
        g.setColour (color);
        for (int i = 1; i < xDiv; ++i)
            g.drawVerticalLine (roundToInt (area.getX() + area.getWidth() * i / (float) xDiv), area.getY(), area.getBottom());
        for (int i = 1; i < yDiv; ++i)
            g.drawHorizontalLine (roundToInt (area.getY() + area.getHeight() * i / (float) yDiv), area.getX(), area.getRight());
    }
    float mapX (float val, float minVal, float maxVal, Rectangle<int> area)
    { return area.getX() + area.getWidth() * (val - minVal) / (maxVal - minVal); }
    float mapY (float val, float minVal, float maxVal, Rectangle<int> area)
    { return area.getBottom() - area.getHeight() * (val - minVal) / (maxVal - minVal); }
};

// COMP CURVE
class CompCurveComponent : public CurveComponent
{
public:
    void paint (Graphics& g) override
    {
        auto area = getLocalBounds().reduced (10);
        drawBackground (g, area, "Compressor I/O Curve + GR");
        drawGrid (g, area, 8, 8);
        if (channel < 0 || ! session) return;
        auto& c = (*session)[channel];
        if (c.p[(size_t) pDynOn] < 0.5) { displayGR = 0.0f; g.setColour (Colours::white.withAlpha (0.3f)); g.setFont (Font (14.0f)); g.drawText ("COMP OFF", area, Justification::centred); return; }
        double threshold = (*session)[channel].p[(size_t) pDynThr];
        int ratioIdx = (int) std::round ((*session)[channel].p[(size_t) pDynRatio]);
        double knee = (*session)[channel].p[(size_t) pDynKnee];
        double makeup = (*session)[channel].p[(size_t) pDynMgain];
        bool autoTime = (*session)[channel].p[(size_t) pDynAuto] >= 0.5;
        const double ratios[] = { 1.0, 1.1, 1.3, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0, 6.0, 8.0, 10.0 };
        double ratio = ratios[juce::jlimit (0, 11, ratioIdx)];
        drawIOCurve (g, getLocalBounds().reduced (10), threshold, ratio, knee, makeup);
        drawSignalMarker (g, getLocalBounds().reduced (10), threshold, ratio, knee, makeup);
        drawGRMeter (g, getLocalBounds().reduced (10), threshold, ratio, knee);
        drawLabels (g, getLocalBounds().reduced (10), threshold, ratio, knee, makeup, autoTime);
    }
private:
    float displayGR = 0.0f;

    void drawIOCurve (Graphics& g, Rectangle<int> area, double thresh, double ratio, double knee, double makeup)
    {
        Path curve; bool started = false; g.setColour (Colour (0xffe030e0).withAlpha (0.8f));
        for (int i = 0; i <= 200; ++i)
        {
            double x = (double) i / 200; double inputDb = -60.0 + x * 60.0; double outputDb = inputDb;
            if (inputDb > thresh) { double over = inputDb - thresh; double comp = over / ratio; if (knee > 0 && over < knee) { double kf = over / knee; comp = over * (1.0 - kf) + (over / ratio) * kf; } outputDb = thresh + comp; }
            outputDb += makeup;
            float px = mapX ((float) x, 0.0f, 1.0f, area); float py = mapY ((float) juce::jlimit (-60.0, 24.0, outputDb), -60.0f, 24.0f, area);
            if (! started) { curve.startNewSubPath (px, py); started = true; } else curve.lineTo (px, py);
        }
        g.strokePath (curve, PathStrokeType (2.0f));
        g.setColour (Colour (0xff8fa0ad).withAlpha (0.3f)); Path u; u.startNewSubPath (area.getX(), area.getBottom()); u.lineTo (area.getRight(), area.getY()); g.strokePath (u, PathStrokeType (1.0f));
        double tx = (thresh + 60.0) / 60.0; float tpx = mapX ((float) tx, 0.0f, 1.0f, area); g.setColour (Colour (0xffffc540)); g.drawVerticalLine (roundToInt (tpx), area.getY(), area.getBottom());
    }
    void drawSignalMarker (Graphics& g, Rectangle<int> area, double thresh, double ratio, double knee, double makeup)
    {
        if (! player) return;

        float levelDb = player->getInputLevelDb (channel);
        if (! std::isfinite (levelDb)) levelDb = -60.0f;
        levelDb = juce::jlimit (-60.0f, 6.0f, levelDb);

        double outDb = (double) levelDb;
        if (outDb > thresh)
        {
            const double over = outDb - thresh;
            double comp = over / ratio;
            if (knee > 0.0 && over < knee)
            {
                const double kf = over / knee;
                comp = over * (1.0 - kf) + (over / ratio) * kf;
            }
            outDb = thresh + comp;
        }
        outDb += makeup;

        const float px = mapX ((float) ((levelDb + 60.0) / 60.0), 0.0f, 1.0f, area);
        const float py = mapY ((float) juce::jlimit (-60.0, 24.0, outDb), -60.0f, 24.0f, area);

        g.setColour (Colour (0xff5fd8f5).withAlpha (0.45f));
        g.drawLine (px, (float) area.getBottom(), px, py, 1.0f);
        g.setColour (Colour (0xff35c4e8).withAlpha (0.22f));
        g.fillEllipse (px - 10.0f, py - 10.0f, 20.0f, 20.0f);
        g.setColour (Colour (0xff8be9ff));
        g.fillEllipse (px - 4.5f, py - 4.5f, 9.0f, 9.0f);

        g.setColour (Colour (0xffbfefff));
        g.setFont (Font (9.0f, Font::bold));
        g.drawText ("IN " + String (levelDb, 1) + " dB", area.getX() + 6, area.getBottom() - 18, 130, 14,
                    Justification::centredLeft);
    }

    void drawGRMeter (Graphics& g, Rectangle<int> area, double thresh, double ratio, double knee)
    {
        if (! player) return;

        // GR estimado a partir do nivel real de entrada x threshold/ratio/knee
        // (a mesa nao expoe o medidor de GR por OSC de forma confiavel).
        const float levelDb = player->getInputLevelDb (channel);
        float target = 0.0f;

        if (std::isfinite (levelDb) && (double) levelDb > thresh)
        {
            const double over = (double) levelDb - thresh;
            double comp = over / ratio;
            if (knee > 0.0 && over < knee)
            {
                const double kf = over / knee;
                comp = over * (1.0 - kf) + (over / ratio) * kf;
            }
            target = (float) juce::jmax (0.0, over - comp);
        }

        // ataque imediato, release suave
        displayGR = target > displayGR ? target : displayGR + (target - displayGR) * 0.15f;
        if (displayGR < 0.05f) displayGR = 0.0f;

        const float gr = juce::jlimit (0.0f, 30.0f, displayGR);

        Rectangle<int> grArea (area.getRight() - 64, area.getY() + 22, 58, area.getHeight() - 44);

        g.setColour (Colour (0xff10151a));
        g.fillRoundedRectangle (grArea.toFloat(), 4.0f);
        g.setColour (Colour (0xff34414c));
        g.drawRoundedRectangle (grArea.toFloat(), 4.0f, 1.0f);

        g.setColour (Colour (0xff8fa0ad));
        g.setFont (Font (9.0f, Font::bold));
        g.drawText ("GR", grArea.getX(), grArea.getY() + 2, grArea.getWidth(), 12, Justification::centred);

        Rectangle<int> barArea (grArea.getX() + 6, grArea.getY() + 16, grArea.getWidth() - 12, grArea.getHeight() - 34);

        const float grH = barArea.getHeight() * gr / 30.0f;
        Rectangle<int> fill (barArea.getX(), barArea.getBottom() - roundToInt (grH), barArea.getWidth(), roundToInt (grH));

        const Colour c = gr > 20.0f ? Colour (0xffe03030)
                       : gr > 10.0f ? Colour (0xffe0e030)
                                    : Colour (0xff30e030);
        g.setColour (c);
        g.fillRoundedRectangle (fill.toFloat(), 3.0f);

        // marcas de escala
        g.setColour (Colour (0xff8fa0ad));
        g.setFont (Font (8.0f));
        for (int i = 0; i <= 6; ++i)
        {
            const float y = barArea.getBottom() - barArea.getHeight() * i / 6.0f;
            g.drawHorizontalLine (roundToInt (y), barArea.getX() - 3.0f, barArea.getX());
            g.drawText (String (i * 5), grArea.getX() - 2, roundToInt (y) - 6, 26, 12, Justification::centredRight);
        }

        g.setColour (gr > 0.05f ? Colours::white : Colour (0xff8fa0ad));
        g.setFont (Font (9.0f, Font::bold));
        g.drawText (String (gr, 1) + " dB", grArea.getX(), grArea.getBottom() - 16, grArea.getWidth(), 14,
                    Justification::centred);
    }

    void drawLabels (Graphics& g, Rectangle<int> area, double thresh, double ratio, double knee, double makeup, bool autoTime)
    {
        g.setColour (Colours::white); g.setFont (Font (10.0f, Font::bold)); g.drawText ("Input (dB)", area.getCentreX() - 30, area.getBottom() + 4, 80, 20, Justification::centred);
        g.setColour (Colour (0xff8fa0ad)); g.setFont (Font (9.0f));
        String p = "Thr: " + String (thresh, 1) + "dB  Ratio: " + String (ratio, 1) + ":1  Knee: " + String (knee, 1) + "dB  Makeup: " + String (makeup, 1) + "dB"; if (autoTime) p += "  [AUTO]";
        g.drawText (p, area.getX(), area.getY() + 2, area.getWidth(), 18, Justification::centredLeft);
    }
};

// GATE CURVE
class GateCurveComponent : public CurveComponent
{
public:
    void paint (Graphics& g) override
    {
        auto area = getLocalBounds().reduced (10);
        drawBackground (g, area, "Gate I/O Curve + Envelope");
        drawGrid (g, area, 8, 8);
        if (channel < 0 || ! session) return;
        auto& c = (*session)[channel];
        if (c.p[(size_t) pGateOn] < 0.5) { g.setColour (Colours::white.withAlpha (0.3f)); g.setFont (Font (14.0f)); g.drawText ("GATE OFF", area, Justification::centred); return; }
        double thresh = (*session)[channel].p[(size_t) pGateThr];
        double range = (*session)[channel].p[(size_t) pGateRange];
        double atk = (*session)[channel].p[(size_t) pGateAtk];
        double hold = (*session)[channel].p[(size_t) pGateHold];
        double rel = (*session)[channel].p[(size_t) pGateRel];
        drawIOCurve (g, getLocalBounds().reduced (10), thresh, range);
        drawSignalMarker (g, getLocalBounds().reduced (10), thresh, range);
        drawEnvelope (g, getLocalBounds().reduced (10), atk, hold, rel);
        drawLabels (g, getLocalBounds().reduced (10), thresh, range, atk, hold, rel);
    }
private:
    void drawIOCurve (Graphics& g, Rectangle<int> area, double thresh, double range)
    {
        Path curve; bool started = false; g.setColour (Colour (0xff30e030).withAlpha (0.8f));
        for (int i = 0; i <= 200; ++i)
        {
            double x = (double) i / 200; double in = -80.0 + x * 80.0; double out = in;
            if (in < thresh) out = thresh - range;
            float px = mapX ((float) x, 0.0f, 1.0f, area); float py = mapY ((float) juce::jlimit (-80.0, 0.0, out), -80.0f, 0.0f, area);
            if (! started) { curve.startNewSubPath (px, py); started = true; } else curve.lineTo (px, py);
        }
        g.strokePath (curve, PathStrokeType (2.0f));
        double tx = (thresh + 80.0) / 80.0; float tpx = mapX ((float) tx, 0.0f, 1.0f, area); g.setColour (Colour (0xffffc540)); g.drawVerticalLine (roundToInt (tpx), area.getY(), area.getBottom());
        float ry = mapY ((float) (thresh - range), -80.0f, 0.0f, area); g.setColour (Colour (0xff30e030).withAlpha (0.5f)); g.drawHorizontalLine (roundToInt (ry), tpx, area.getRight());
    }
    void drawSignalMarker (Graphics& g, Rectangle<int> area, double thresh, double range)
    {
        if (! player) return;

        float levelDb = player->getInputLevelDb (channel);
        if (! std::isfinite (levelDb)) levelDb = -80.0f;
        levelDb = juce::jlimit (-80.0f, 6.0f, levelDb);

        const double inDb = (double) levelDb;
        const double outDb = inDb < thresh ? thresh - range : inDb;

        const float px = mapX ((float) ((levelDb + 80.0) / 80.0), 0.0f, 1.0f, area);
        const float py = mapY ((float) juce::jlimit (-80.0, 0.0, outDb), -80.0f, 0.0f, area);

        const bool open = inDb >= thresh;
        const Colour c = open ? Colour (0xff30e030) : Colour (0xffe05030);

        g.setColour (c.withAlpha (0.45f));
        g.drawLine (px, (float) area.getBottom(), px, py, 1.0f);
        g.setColour (c.withAlpha (0.22f));
        g.fillEllipse (px - 10.0f, py - 10.0f, 20.0f, 20.0f);
        g.setColour (c.brighter (0.35f));
        g.fillEllipse (px - 4.5f, py - 4.5f, 9.0f, 9.0f);

        g.setColour (c.brighter (0.45f));
        g.setFont (Font (9.0f, Font::bold));
        g.drawText (String (open ? "ABERTO" : "FECHADO") + "   " + String (levelDb, 1) + " dB",
                    area.getX() + 6, area.getBottom() - 18, 190, 14, Justification::centredLeft);
    }

    void drawEnvelope (Graphics& g, Rectangle<int> area, double atk, double hold, double rel)
    {
        Rectangle<int> ea (area.getX(), area.getBottom() - 80, area.getWidth(), 70);
        g.setColour (Colour (0xff1a1f26)); g.fillRoundedRectangle (ea.toFloat(), 4.0f);
        g.setColour (Colour (0xff2c353f)); g.drawRoundedRectangle (ea.toFloat(), 4.0f, 1.0f);
        Path env; float tot = (float) (atk + hold + rel); if (tot <= 0) tot = 1.0f;
        float aw = ea.getWidth() * (float) atk / tot, hw = ea.getWidth() * (float) hold / tot, rw = ea.getWidth() * (float) rel / tot;
        env.startNewSubPath (ea.getX(), ea.getBottom()); env.lineTo (ea.getX(), ea.getY()); env.lineTo (ea.getX() + aw, ea.getY()); env.lineTo (ea.getX() + aw + hw, ea.getY()); env.lineTo (ea.getX() + aw + hw + rw, ea.getBottom());
        g.setColour (Colour (0xff30e030).withAlpha (0.8f)); g.strokePath (env, PathStrokeType (2.0f));
        g.setColour (Colour (0xff8fa0ad)); g.setFont (Font (8.0f));
        g.drawText ("A:" + String (atk, 1) + "ms", ea.getX() + 4, ea.getY() + 4, 80, 14, Justification::centredLeft);
        g.drawText ("H:" + String (hold, 1) + "ms", ea.getX() + 4, ea.getY() + 20, 80, 14, Justification::centredLeft);
        g.drawText ("R:" + String (rel, 1) + "ms", ea.getX() + 4, ea.getY() + 36, 80, 14, Justification::centredLeft);
    }
    void drawLabels (Graphics& g, Rectangle<int> area, double thresh, double range, double atk, double hold, double rel)
    {
        g.setColour (Colours::white); g.setFont (Font (10.0f, Font::bold)); g.drawText ("Input (dB)", area.getCentreX() - 30, area.getBottom() + 4, 80, 20, Justification::centred);
        g.setColour (Colour (0xff8fa0ad)); g.setFont (Font (9.0f));
        String p = "Thr: " + String (thresh, 1) + "dB  Range: " + String (range, 1) + "dB  Atk: " + String (atk, 1) + "ms  Hld: " + String (hold, 1) + "ms  Rel: " + String (rel, 1) + "ms";
        g.drawText (p, area.getX(), area.getY() + 2, area.getWidth(), 18, Justification::centredLeft);
    }
};

// ============================================================================
// SECTION COMPONENTS
// ============================================================================
class SectionComponent : public Component
{
public:
    SectionComponent (const String& name, Colour accentColor) : sectionName (name), color (accentColor) {}
    void paint (Graphics& g) override
    {
        auto a = getLocalBounds().reduced (4);
        g.setColour (Colour (0xff1a1f26)); g.fillRoundedRectangle (a.toFloat(), 6.0f);
        g.setColour (color.withAlpha (0.3f)); g.drawRoundedRectangle (a.toFloat(), 6.0f, 1.0f);
        g.setColour (color); g.fillRoundedRectangle (a.removeFromTop (28).toFloat(), 6.0f);
        g.setColour (Colours::white); g.setFont (Font (12.0f, Font::bold)); g.drawText (sectionName, a.removeFromTop (28), Justification::centred);
    }
protected:
    String sectionName; Colour color;
};

// INPUT SECTION
class InputSection : public SectionComponent
{
public:
    InputSection() : SectionComponent ("INPUT", Colour (0xff3080e0)) {}
    void setup (Session* s, int ch, MR18Osc* o) { session = s; channel = ch; osc = o; createControls(); updateFromSession(); }
    void resized() override
    {
        auto a = getLocalBounds().reduced (8); a.removeFromTop (36);
        gainSlider.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        auto row = a.removeFromTop (32);
        phantomBtn.setBounds (row.removeFromLeft (80)); row.removeFromLeft (8);
        polarityBtn.setBounds (row.removeFromLeft (80)); row.removeFromLeft (8);
        lowCutBtn.setBounds (row.removeFromLeft (80)); row.removeFromLeft (8);
        lowCutFreq.setBounds (row); a.removeFromTop (8);
        gainLabel.setBounds (a.removeFromTop (20));
    }
    void updateFromSession()
    {
        if (! session) return;
        gainSlider.setValue ((*session)[channel].p[(size_t) pGain], dontSendNotification);
        phantomBtn.setToggleState ((*session)[channel].p[(size_t) pPhantom] >= 0.5, dontSendNotification);
        polarityBtn.setToggleState ((*session)[channel].p[(size_t) pInvert] >= 0.5, dontSendNotification);
        lowCutBtn.setToggleState ((*session)[channel].p[(size_t) pLcOn] >= 0.5, dontSendNotification);
        lowCutFreq.setValue ((*session)[channel].p[(size_t) pLcFreq], dontSendNotification);
    }
private:
    Session* session = nullptr; MR18Osc* osc = nullptr; int channel = -1;
    Slider gainSlider; ToggleButton phantomBtn { "Phantom 48V" }, polarityBtn { "Polarity" }, lowCutBtn { "Low Cut" }; Slider lowCutFreq; Label gainLabel;
    void createControls()
    {
        gainSlider.setSliderStyle (Slider::LinearHorizontal); gainSlider.setTextBoxStyle (Slider::TextBoxRight, false, 50, 20);
        gainSlider.setRange (-12, 60, 0.5); gainSlider.setValue ((*session)[channel].p[(size_t) pGain], dontSendNotification);
        gainSlider.onValueChange = [this] { osc->sendParam (channel, pGain, gainSlider.getValue()); }; addAndMakeVisible (gainSlider);
        phantomBtn.setToggleState ((*session)[channel].p[(size_t) pPhantom] >= 0.5, dontSendNotification);
        phantomBtn.onClick = [this] { osc->sendParam (channel, pPhantom, phantomBtn.getToggleState() ? 1.0 : 0.0); }; addAndMakeVisible (phantomBtn);
        polarityBtn.setToggleState ((*session)[channel].p[(size_t) pInvert] >= 0.5, dontSendNotification);
        polarityBtn.onClick = [this] { osc->sendParam (channel, pInvert, polarityBtn.getToggleState() ? 1.0 : 0.0); }; addAndMakeVisible (polarityBtn);
        lowCutBtn.setToggleState ((*session)[channel].p[(size_t) pLcOn] >= 0.5, dontSendNotification);
        lowCutBtn.onClick = [this] { osc->sendParam (channel, pLcOn, lowCutBtn.getToggleState() ? 1.0 : 0.0); }; addAndMakeVisible (lowCutBtn);
        lowCutFreq.setSliderStyle (Slider::LinearHorizontal); lowCutFreq.setTextBoxStyle (Slider::TextBoxRight, false, 50, 20);
        lowCutFreq.setRange (20, 400, 1); lowCutFreq.setValue ((*session)[channel].p[(size_t) pLcFreq], dontSendNotification);
        lowCutFreq.onValueChange = [this] { osc->sendParam (channel, pLcFreq, lowCutFreq.getValue()); }; addAndMakeVisible (lowCutFreq);
        gainLabel.setColour (Label::textColourId, Colour (0xff8fa0ad)); gainLabel.setFont (Font (9.0f)); addAndMakeVisible (gainLabel);
    }
};

// GATE SECTION
class GateSection : public SectionComponent
{
public:
    GateSection() : SectionComponent ("GATE", Colour (0xff30e030)) {}
    void setup (Session* s, int ch, MR18Osc* o) { session = s; channel = ch; osc = o; createControls(); updateFromSession(); }
    void resized() override
    {
        auto a = getLocalBounds().reduced (8); a.removeFromTop (36);
        onBtn.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        thrSlider.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        rangeSlider.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        atkSlider.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        holdSlider.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        relSlider.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        a.removeFromTop (8); presetLabel.setBounds (a.removeFromTop (24)); presetBox.setBounds (a.removeFromTop (28));
    }
    void updateFromSession()
    {
        if (! session) return;
        onBtn.setToggleState ((*session)[channel].p[(size_t) pGateOn] >= 0.5, dontSendNotification);
        thrSlider.setValue ((*session)[channel].p[(size_t) pGateThr], dontSendNotification);
        rangeSlider.setValue ((*session)[channel].p[(size_t) pGateRange], dontSendNotification);
        atkSlider.setValue ((*session)[channel].p[(size_t) pGateAtk], dontSendNotification);
        holdSlider.setValue ((*session)[channel].p[(size_t) pGateHold], dontSendNotification);
        relSlider.setValue ((*session)[channel].p[(size_t) pGateRel], dontSendNotification);
    }
private:
    Session* session = nullptr; MR18Osc* osc = nullptr; int channel = -1;
    ToggleButton onBtn { "Gate On" };
    Slider thrSlider, rangeSlider, atkSlider, holdSlider, relSlider;
    ComboBox presetBox; Label presetLabel;
    void createControls()
    {
        onBtn.setToggleState ((*session)[channel].p[(size_t) pGateOn] >= 0.5, dontSendNotification);
        onBtn.onClick = [this] { osc->sendParam (channel, pGateOn, onBtn.getToggleState() ? 1.0 : 0.0); updateFromSession(); }; addAndMakeVisible (onBtn);
        auto mk = [&] (Slider& s, int pid, double mn, double mx, double st, const String& suf)
        {
            s.setSliderStyle (Slider::LinearHorizontal); s.setTextBoxStyle (Slider::TextBoxRight, false, 60, 20);
            s.setRange (mn, mx, st); s.setValue ((*session)[channel].p[(size_t) pid], dontSendNotification);
            s.onValueChange = [this, pid, &s] { osc->sendParam (channel, pid, s.getValue()); }; s.setTextValueSuffix (" " + suf); addAndMakeVisible (s);
        };
        mk (thrSlider, pGateThr, -80, 0, 1, "dB"); mk (rangeSlider, pGateRange, 3, 60, 1, "dB");
        mk (atkSlider, pGateAtk, 0, 120, 0.5, "ms"); mk (holdSlider, pGateHold, 0.02, 2000, 1, "ms");
        mk (relSlider, pGateRel, 5, 4000, 1, "ms");
        presetLabel.setText ("Preset:", dontSendNotification); presetLabel.setColour (Label::textColourId, Colour (0xff8fa0ad)); presetLabel.setFont (Font (10.0f, Font::bold)); addAndMakeVisible (presetLabel);
        presetBox.addItem ("(Selecione um preset)", 0);
        for (const auto& cat : GatePresets::getCategories())
            for (const auto& name : GatePresets::getNamesForCategory (cat))
                presetBox.addItem (cat + " - " + name, presetBox.getNumItems() + 1);
        presetBox.onChange = [this] { applyGatePreset(); }; addAndMakeVisible (presetBox);
    }
    void applyGatePreset()
    {
        int idx = presetBox.getSelectedId() - 1; if (idx < 0 || ! session || ! osc) return;
        int count = 0;
        for (const auto& cat : GatePresets::getCategories())
            for (const auto& name : GatePresets::getNamesForCategory (cat))
            {
                if (count == idx) { const auto& p = *GatePresets::findByName (name);
                    const std::pair<int, double> params[] = { { pGateOn, p.gateOn }, { pGateThr, p.gateThr }, { pGateRange, p.gateRange }, { pGateAtk, p.gateAtk }, { pGateHold, p.gateHold }, { pGateRel, p.gateRel } };
                    for (auto [pid, val] : params) { osc->sendParam (channel, pid, val); (*session)[channel].p[(size_t) pid] = val; }
                    session->sendChangeMessage(); updateFromSession(); return; }
                count++;
            }
    }
};

// COMP SECTION
class CompSection : public SectionComponent
{
public:
    CompSection() : SectionComponent ("COMP", Colour (0xffe030e0)) {}
    void setup (Session* s, int ch, MR18Osc* o) { session = s; channel = ch; osc = o; createControls(); updateFromSession(); }
    void resized() override
    {
        auto a = getLocalBounds().reduced (8); a.removeFromTop (36);
        onBtn.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        thrSlider.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        ratioBox.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        kneeSlider.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        makeupSlider.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        atkSlider.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        relSlider.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        mixSlider.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        autoBtn.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        a.removeFromTop (8); presetLabel.setBounds (a.removeFromTop (24)); presetBox.setBounds (a.removeFromTop (28));
    }
    void updateFromSession()
    {
        if (! session) return;
        onBtn.setToggleState ((*session)[channel].p[(size_t) pDynOn] >= 0.5, dontSendNotification);
        thrSlider.setValue ((*session)[channel].p[(size_t) pDynThr], dontSendNotification);
        ratioBox.setSelectedId ((int) std::round ((*session)[channel].p[(size_t) pDynRatio]) + 1, dontSendNotification);
        kneeSlider.setValue ((*session)[channel].p[(size_t) pDynKnee], dontSendNotification);
        makeupSlider.setValue ((*session)[channel].p[(size_t) pDynMgain], dontSendNotification);
        atkSlider.setValue ((*session)[channel].p[(size_t) pDynAtk], dontSendNotification);
        relSlider.setValue ((*session)[channel].p[(size_t) pDynRel], dontSendNotification);
        mixSlider.setValue ((*session)[channel].p[(size_t) pDynMix], dontSendNotification);
        autoBtn.setToggleState ((*session)[channel].p[(size_t) pDynAuto] >= 0.5, dontSendNotification);
    }
private:
    Session* session = nullptr; MR18Osc* osc = nullptr; int channel = -1;
    ToggleButton onBtn { "Comp On" }, autoBtn { "Auto Time" };
    Slider thrSlider, kneeSlider, makeupSlider, atkSlider, relSlider, mixSlider;
    ComboBox ratioBox, presetBox; Label presetLabel;
    void createControls()
    {
        onBtn.setToggleState ((*session)[channel].p[(size_t) pDynOn] >= 0.5, dontSendNotification);
        onBtn.onClick = [this] { osc->sendParam (channel, pDynOn, onBtn.getToggleState() ? 1.0 : 0.0); updateFromSession(); }; addAndMakeVisible (onBtn);
        auto mk = [&] (Slider& s, int pid, double mn, double mx, double st, const String& suf)
        {
            s.setSliderStyle (Slider::LinearHorizontal); s.setTextBoxStyle (Slider::TextBoxRight, false, 60, 20);
            s.setRange (mn, mx, st); s.setValue ((*session)[channel].p[(size_t) pid], dontSendNotification);
            s.onValueChange = [this, pid, &s] { osc->sendParam (channel, pid, s.getValue()); }; s.setTextValueSuffix (" " + suf); addAndMakeVisible (s);
        };
        mk (thrSlider, pDynThr, -60, 0, 1, "dB"); mk (kneeSlider, pDynKnee, 0, 5, 0.1, "dB");
        mk (makeupSlider, pDynMgain, 0, 24, 0.5, "dB"); mk (atkSlider, pDynAtk, 0, 120, 0.5, "ms");
        mk (relSlider, pDynRel, 5, 4000, 1, "ms"); mk (mixSlider, pDynMix, 0, 100, 1, "%");
        ratioBox.addItemList ({ "1:1", "1.1:1", "1.3:1", "1.5:1", "2:1", "2.5:1", "3:1", "4:1", "5:1", "6:1", "8:1", "10:1" }, 1);
        ratioBox.setSelectedId ((int) std::round ((*session)[channel].p[(size_t) pDynRatio]) + 1);
        ratioBox.onChange = [this] { osc->sendParam (channel, pDynRatio, ratioBox.getSelectedId() - 1); }; addAndMakeVisible (ratioBox);
        autoBtn.setToggleState ((*session)[channel].p[(size_t) pDynAuto] >= 0.5, dontSendNotification);
        autoBtn.onClick = [this] { osc->sendParam (channel, pDynAuto, autoBtn.getToggleState() ? 1.0 : 0.0); updateFromSession(); }; addAndMakeVisible (autoBtn);
        presetLabel.setText ("Preset:", dontSendNotification); presetLabel.setColour (Label::textColourId, Colour (0xff8fa0ad)); presetLabel.setFont (Font (10.0f, Font::bold)); addAndMakeVisible (presetLabel);
        presetBox.addItem ("(Selecione um preset)", 0);
        for (const auto& cat : CompPresets::getCategories())
            for (const auto& name : CompPresets::getNamesForCategory (cat))
                presetBox.addItem (cat + " - " + name, presetBox.getNumItems() + 1);
        presetBox.onChange = [this] { applyCompPreset(); }; addAndMakeVisible (presetBox);
    }
    void applyCompPreset()
    {
        int idx = presetBox.getSelectedId() - 1; if (idx < 0 || ! session || ! osc) return;
        int count = 0;
        for (const auto& cat : CompPresets::getCategories())
            for (const auto& name : CompPresets::getNamesForCategory (cat))
            {
                if (count == idx) { const auto& p = *CompPresets::findByName (name);
                    const std::pair<int, double> params[] = { { pDynOn, p.dynOn }, { pDynThr, p.dynThr }, { pDynRatio, p.dynRatio }, { pDynKnee, p.dynKnee }, { pDynMgain, p.dynMgain }, { pDynAtk, p.dynAtk }, { pDynRel, p.dynRel }, { pDynMix, p.dynMix }, { pDynAuto, p.dynAuto } };
                    for (auto [pid, val] : params) { osc->sendParam (channel, pid, val); (*session)[channel].p[(size_t) pid] = val; }
                    session->sendChangeMessage(); updateFromSession(); return; }
                count++;
            }
    }
};

// EQ SECTION
class EQSection : public SectionComponent
{
public:
    EQSection() : SectionComponent ("EQ", Colour (0xff30e0e0)) {}
    void setup (Session* s, int ch, MR18Osc* o) { session = s; channel = ch; osc = o; createControls(); updateFromSession(); }
    void resized() override
    {
        auto a = getLocalBounds().reduced (8); a.removeFromTop (36);
        onBtn.setBounds (a.removeFromTop (32)); a.removeFromTop (8);
        for (int i = 0; i < 4; ++i)
        {
            auto row = a.removeFromTop (32);
            typeBox[i].setBounds (row.removeFromLeft (80)); row.removeFromLeft (8);
            freqSlider[i].setBounds (row.removeFromLeft (120)); row.removeFromLeft (8);
            gainSlider[i].setBounds (row.removeFromLeft (120)); row.removeFromLeft (8);
            qSlider[i].setBounds (row); a.removeFromTop (8);
        }
        a.removeFromTop (8); presetLabel.setBounds (a.removeFromTop (24)); presetBox.setBounds (a.removeFromTop (28));
    }
    void updateFromSession()
    {
        if (! session) return;
        onBtn.setToggleState ((*session)[channel].p[(size_t) pEqOn] >= 0.5, dontSendNotification);
        for (int b = 0; b < 4; ++b)
        {
            typeBox[b].setSelectedId ((int) std::round ((*session)[channel].p[(size_t) eqParam (b, eqType)]) + 1, dontSendNotification);
            freqSlider[b].setValue ((*session)[channel].p[(size_t) eqParam (b, eqFreq)], dontSendNotification);
            gainSlider[b].setValue ((*session)[channel].p[(size_t) eqParam (b, eqGain)], dontSendNotification);
            qSlider[b].setValue ((*session)[channel].p[(size_t) eqParam (b, eqQ)], dontSendNotification);
        }
    }
private:
    Session* session = nullptr; MR18Osc* osc = nullptr; int channel = -1;
    ToggleButton onBtn { "EQ On" };
    ComboBox typeBox[4]; Slider freqSlider[4], gainSlider[4], qSlider[4];
    ComboBox presetBox; Label presetLabel;
    void createControls()
    {
        onBtn.setToggleState ((*session)[channel].p[(size_t) pEqOn] >= 0.5, dontSendNotification);
        onBtn.onClick = [this] { osc->sendParam (channel, pEqOn, onBtn.getToggleState() ? 1.0 : 0.0); updateFromSession(); }; addAndMakeVisible (onBtn);
        for (int band = 0; band < 4; ++band)
        {
            typeBox[band].addItemList ({ "Peak", "Low Shelf", "High Shelf", "Low Pass", "High Pass" }, 1);
            typeBox[band].setSelectedId ((int) std::round ((*session)[channel].p[(size_t) eqParam (band, eqType)]) + 1);
            typeBox[band].onChange = [this, band] { osc->sendParam (channel, eqParam (band, eqType), typeBox[band].getSelectedId() - 1); }; addAndMakeVisible (typeBox[band]);
            freqSlider[band].setSliderStyle (Slider::LinearHorizontal); freqSlider[band].setTextBoxStyle (Slider::TextBoxRight, false, 60, 20);
            freqSlider[band].setRange (20, 20000, 1); freqSlider[band].setValue ((*session)[channel].p[(size_t) eqParam (band, eqFreq)], dontSendNotification);
            freqSlider[band].onValueChange = [this, band] { osc->sendParam (channel, eqParam (band, eqFreq), freqSlider[band].getValue()); }; freqSlider[band].setTextValueSuffix (" Hz"); addAndMakeVisible (freqSlider[band]);
            gainSlider[band].setSliderStyle (Slider::LinearHorizontal); gainSlider[band].setTextBoxStyle (Slider::TextBoxRight, false, 60, 20);
            gainSlider[band].setRange (-15, 15, 0.5); gainSlider[band].setValue ((*session)[channel].p[(size_t) eqParam (band, eqGain)], dontSendNotification);
            gainSlider[band].onValueChange = [this, band] { osc->sendParam (channel, eqParam (band, eqGain), gainSlider[band].getValue()); }; gainSlider[band].setTextValueSuffix (" dB"); addAndMakeVisible (gainSlider[band]);
            qSlider[band].setSliderStyle (Slider::LinearHorizontal); qSlider[band].setTextBoxStyle (Slider::TextBoxRight, false, 60, 20);
            qSlider[band].setRange (0.3, 10, 0.01); qSlider[band].setValue ((*session)[channel].p[(size_t) eqParam (band, eqQ)], dontSendNotification);
            qSlider[band].onValueChange = [this, band] { osc->sendParam (channel, eqParam (band, eqQ), qSlider[band].getValue()); }; addAndMakeVisible (qSlider[band]);
        }
        presetLabel.setText ("Preset:", dontSendNotification); presetLabel.setColour (Label::textColourId, Colour (0xff8fa0ad)); presetLabel.setFont (Font (10.0f, Font::bold)); addAndMakeVisible (presetLabel);
        presetBox.addItem ("(Selecione um preset)", 0);
        for (const auto& cat : EqPresets::getCategories())
            for (const auto& name : EqPresets::getNamesForCategory (cat))
                presetBox.addItem (cat + " - " + name, presetBox.getNumItems() + 1);
        presetBox.onChange = [this] { applyEqPreset(); }; addAndMakeVisible (presetBox);
    }
    void applyEqPreset()
    {
        int idx = presetBox.getSelectedId() - 1; if (idx < 0 || ! session || ! osc) return;
        int count = 0;
        for (const auto& cat : EqPresets::getCategories())
            for (const auto& name : EqPresets::getNamesForCategory (cat))
            {
                if (count == idx) { const auto& p = *EqPresets::findByName (name);
                    for (int band = 0; band < 4; ++band) {
                        osc->sendParam (channel, eqParam (band, eqType), p.bands[band].type);
                        osc->sendParam (channel, eqParam (band, eqFreq), p.bands[band].freq);
                        osc->sendParam (channel, eqParam (band, eqGain), p.bands[band].gain);
                        osc->sendParam (channel, eqParam (band, eqQ), p.bands[band].q);
                        (*session)[channel].p[(size_t) eqParam (band, eqType)] = p.bands[band].type;
                        (*session)[channel].p[(size_t) eqParam (band, eqFreq)] = p.bands[band].freq;
                        (*session)[channel].p[(size_t) eqParam (band, eqGain)] = p.bands[band].gain;
                        (*session)[channel].p[(size_t) eqParam (band, eqQ)] = p.bands[band].q;
                    }
                    session->sendChangeMessage(); updateFromSession(); return; }
                count++;
            }
    }
};

// ============================================================================
// CHANNEL EDITOR PRINCIPAL
// ============================================================================
class ChannelEditorComponent : public Component, private ChangeListener
{
public:
    ChannelEditorComponent (Session& s, MR18Osc& o, Player& p)
        : session (s), osc (o), player (p), eqCurve (s, o), inputCurve (s, o)
    {
        setSize (900, 700);
        session.addChangeListener (this);

        inputSection.setup (&session, 0, &osc);
        gateSection.setup (&session, 0, &osc);
        compSection.setup (&session, 0, &osc);
        eqSection.setup (&session, 0, &osc);

        eqCurve.setChannel (0);
        compCurve.setSession (&session); compCurve.setPlayer (&player);
        gateCurve.setSession (&session); gateCurve.setPlayer (&player);

        tabInput.setRadioGroupId (1001); tabGate.setRadioGroupId (1001);
        tabComp.setRadioGroupId (1001); tabEq.setRadioGroupId (1001);
        tabInput.setClickingTogglesState (true); tabGate.setClickingTogglesState (true);
        tabComp.setClickingTogglesState (true); tabEq.setClickingTogglesState (true);
        tabInput.setToggleState (true, dontSendNotification);
        tabInput.onClick = [this] { currentTab = 1; refreshSections(); resized(); };
        tabGate.onClick = [this] { currentTab = 2; refreshSections(); resized(); };
        tabComp.onClick = [this] { currentTab = 3; refreshSections(); resized(); };
        tabEq.onClick = [this] { currentTab = 4; refreshSections(); resized(); };
        addAndMakeVisible (tabInput); addAndMakeVisible (tabGate);
        addAndMakeVisible (tabComp); addAndMakeVisible (tabEq);

        updateVisibility();  // Ensure sections/curves visibility is set initially

        channelBox.addItemList ({ "Canal 1", "Canal 2", "Canal 3", "Canal 4", "Canal 5", "Canal 6",
                                   "Canal 7", "Canal 8", "Canal 9", "Canal 10", "Canal 11", "Canal 12",
                                   "Canal 13", "Canal 14", "Canal 15", "Canal 16" }, 1);
        channelBox.setSelectedId (1);
        channelBox.onChange = [this]
        {
            currentChannel = juce::jlimit (0, 15, channelBox.getSelectedId() - 1); updateChannel();
        };
        addAndMakeVisible (channelBox);

        
        compCurve.setSession (&session); compCurve.setPlayer (&player);
        gateCurve.setSession (&session); gateCurve.setPlayer (&player);
        addAndMakeVisible (eqCurve); addAndMakeVisible (compCurve); addAndMakeVisible (gateCurve);
        addAndMakeVisible (inputSection); addAndMakeVisible (gateSection);
        addAndMakeVisible (compSection); addAndMakeVisible (eqSection);

        closeButton.setButtonText (TRANS ("Fechar"));
        closeButton.onClick = [this] { if (auto* dw = findParentComponentOfClass<DialogWindow>()) dw->exitModalState (0); };
        addAndMakeVisible (closeButton);

        // RTA / espectro PRE-EQ vem do buffer de entrada do Player.
        eqCurve.setRtaSource ([this] (int ch, float* dest, int n)
        {
            player.copyRtaSamples (ch, dest, n);
        });
        eqCurve.setSampleRateSource ([this] { return player.getSampleRate(); });

        updateChannel();
    }

    ~ChannelEditorComponent() override
    {
        session.removeChangeListener (this);
    }

    void setChannel (int ch)
    {
        currentChannel = juce::jlimit (0, 15, ch); channelBox.setSelectedId (currentChannel + 1); updateChannel();
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);

        auto top = r.removeFromTop (40);
        channelBox.setBounds (top.removeFromLeft (200));
        top.removeFromLeft (10);
        int tbW = 80;
        tabInput.setBounds (top.removeFromLeft (tbW));
        tabGate.setBounds (top.removeFromLeft (tbW));
        tabComp.setBounds (top.removeFromLeft (tbW));
        tabEq.setBounds (top.removeFromLeft (tbW));
        top.removeFromLeft (10);
        closeButton.setBounds (top.removeFromRight (100));

        r.removeFromTop (8);

        auto mainArea = r;
        auto curveArea = mainArea.removeFromLeft (mainArea.getWidth() / 2);
        mainArea.removeFromLeft (8);
        auto controlsArea = mainArea;

        updateVisibility();

        if (currentTab == 1) inputCurve.setBounds (curveArea);
        else if (currentTab == 2) gateCurve.setBounds (curveArea);
        else if (currentTab == 3) compCurve.setBounds (curveArea);
        else if (currentTab == 4) eqCurve.setBounds (curveArea);

        controlsArea.removeFromTop (8);
        if (currentTab == 1) inputSection.setBounds (controlsArea);
        else if (currentTab == 2) gateSection.setBounds (controlsArea);
        else if (currentTab == 3) compSection.setBounds (controlsArea);
        else if (currentTab == 4) eqSection.setBounds (controlsArea);
    }

private:
    Session& session; MR18Osc& osc; Player& player;

    InputSection inputSection; GateSection gateSection; CompSection compSection; EQSection eqSection;
    EqGraph eqCurve; CompCurveComponent compCurve; GateCurveComponent gateCurve; EqGraph inputCurve;

    TextButton tabInput { "INPUT" }, tabGate { "GATE" }, tabComp { "COMP" }, tabEq { "EQ" };
    ComboBox channelBox;
    TextButton closeButton;
    int currentTab = 1;
    int currentChannel = 0;

    void refreshSections()
    {
        inputSection.updateFromSession();
        gateSection.updateFromSession();
        compSection.updateFromSession();
        eqSection.updateFromSession();
    }

    void updateVisibility()
    {
        inputSection.setVisible (currentTab == 1);
        gateSection.setVisible (currentTab == 2);
        compSection.setVisible (currentTab == 3);
        eqSection.setVisible (currentTab == 4);
        inputCurve.setVisible (currentTab == 1);
        gateCurve.setVisible (currentTab == 2);
        compCurve.setVisible (currentTab == 3);
        eqCurve.setVisible (currentTab == 4);
        repaint();
    }

    void updateChannel()
    {
        inputSection.setup (&session, currentChannel, &osc);
        gateSection.setup (&session, currentChannel, &osc);
        compSection.setup (&session, currentChannel, &osc);
        eqSection.setup (&session, currentChannel, &osc);

        eqCurve.setChannel (currentChannel);
        compCurve.setChannel (currentChannel); compCurve.setSession (&session); compCurve.setPlayer (&player);
        gateCurve.setChannel (currentChannel); gateCurve.setSession (&session); gateCurve.setPlayer (&player);
        eqCurve.setChannel (currentChannel); 

        // Update channelBox with actual channel names from session
        channelBox.clear (dontSendNotification);
        for (int i = 0; i < 16; ++i)
        {
            String name = session[i].name;
            if (name.isEmpty()) name = "Canal " + String (i + 1);
            channelBox.addItem (name, i + 1);
        }
        channelBox.setSelectedId (currentChannel + 1, dontSendNotification);

        // Request full channel parameters from desk (including EQ)
        // NÃO forçar EQ on: abrir/trocar de canal não pode alterar a mixagem.
        osc.requestChannel (currentChannel);

        resized();
    }

    void changeListenerCallback (ChangeBroadcaster* source) override
    {
        if (source == &session)
        {
            // Session data changed (OSC response arrived), refresh all sections
            inputSection.updateFromSession();
            gateSection.updateFromSession();
            compSection.updateFromSession();
            eqSection.updateFromSession();
            repaint();
        }
    }
};

// ============================================================================
inline void showChannelEditor (Session& session, MR18Osc& osc, Player& player, int channel)
{
    auto* editor = new ChannelEditorComponent (session, osc, player);
    editor->setChannel (channel);

    DialogWindow::LaunchOptions opts;
    opts.content = OptionalScopedPointer<Component> (editor, true);
    opts.dialogTitle = TRANS ("Channel Editor - Canal ") + String (channel + 1);
    opts.dialogBackgroundColour = Colour (0xff191e23);
    opts.escapeKeyTriggersCloseButton = true;
    opts.useNativeTitleBar = true;
    opts.resizable = true;
   #if JUCE_MODAL_LOOPS_PERMITTED
    opts.runModal();
   #else
    opts.launchAsync();
   #endif
}