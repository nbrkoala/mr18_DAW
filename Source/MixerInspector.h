#pragma once

#include "MixerTheme.h"
#include "MixerWidgets.h"
#include "Session.h"
#include "MR18Osc.h"
#include "Player.h"
#include "GatePresets.h"
#include "CompPresets.h"
#include "EqPresets.h"
#include "AutoEqModel.h"   // autoEqModeStore(): seletor PEQ|GEQ|TEQ sincronizado com o AutoEQ

#include <array>
#include <cmath>
#include <complex>
#include <functional>
#include <vector>

// ============================================================================
// CHANNEL INSPECTOR do MIXER: abas PREAMP / GATE / COMP / EQ / BUSES.
//
// Thread-safety: tudo roda na thread de mensagens. Os controles alteram a
// Session/MR18Osc (que envia OSC) e os readbacks da rede chegam por
// sendChangeMessage() -> refresh(). Nenhum controle é sobrescrito enquanto o
// usuário o arrasta (debounce curto ao soltar); gráficos leem apenas atomics do
// Player (nível/RTA) por um timer de 20 Hz.
// ============================================================================
namespace InspectorMath
{
    constexpr double twoPi = 6.283185307179586476925286766559;

    inline juce::String formatHz (double v)
    {
        if (v >= 1000.0)
            return juce::String (v / 1000.0, 2) + " kHz";

        return juce::String (v, v < 100.0 ? 1 : 0) + " Hz";
    }

    inline juce::String formatMs (double v) { return juce::String (v, v < 10.0 ? 2 : 0) + " ms"; }
    inline juce::String formatDb1 (double v) { return juce::String (v, 1) + " dB"; }

    // ---------------- resposta em frequência (RBJ cookbook) ----------------
    struct BiquadCoeffs
    {
        double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;

        std::complex<double> responseAt (double freq, double sr) const
        {
            const double w = twoPi * juce::jlimit (1.0, sr * 0.499, freq) / sr;
            const std::complex<double> z1 = std::polar (1.0, -w);
            const std::complex<double> z2 = z1 * z1;
            const auto num = b0 + b1 * z1 + b2 * z2;
            const auto den = a0 + a1 * z1 + a2 * z2;
            return num / den;
        }

        double magnitudeDbAt (double freq, double sr) const
        {
            const double mag = std::abs (responseAt (freq, sr));
            return juce::Decibels::gainToDecibels (mag, -120.0);
        }
    };

    inline BiquadCoeffs makePeak (double sr, double f, double gainDb, double q)
    {
        const double A = std::pow (10.0, gainDb / 40.0);
        const double w = twoPi * f / sr;
        const double cs = std::cos (w);
        const double alpha = std::sin (w) / (2.0 * juce::jmax (0.1, q));
        return { 1 + alpha * A, -2 * cs, 1 - alpha * A,
                 1 + alpha / A, -2 * cs, 1 - alpha / A };
    }

    inline BiquadCoeffs makeLowShelf (double sr, double f, double gainDb)
    {
        const double A = std::pow (10.0, gainDb / 40.0);
        const double w = twoPi * f / sr;
        const double cs = std::cos (w);
        const double alpha = std::sin (w) * 0.5 * juce::MathConstants<double>::sqrt2;
        const double sq = 2.0 * std::sqrt (A) * alpha;
        return { A * ((A + 1) - (A - 1) * cs + sq),
                 2 * A * ((A - 1) - (A + 1) * cs),
                 A * ((A + 1) - (A - 1) * cs - sq),
                 (A + 1) + (A - 1) * cs + sq,
                 -2 * ((A - 1) + (A + 1) * cs),
                 (A + 1) + (A - 1) * cs - sq };
    }

    inline BiquadCoeffs makeHighShelf (double sr, double f, double gainDb)
    {
        const double A = std::pow (10.0, gainDb / 40.0);
        const double w = twoPi * f / sr;
        const double cs = std::cos (w);
        const double alpha = std::sin (w) * 0.5 * juce::MathConstants<double>::sqrt2;
        const double sq = 2.0 * std::sqrt (A) * alpha;
        return { A * ((A + 1) + (A - 1) * cs + sq),
                 -2 * A * ((A - 1) + (A + 1) * cs),
                 A * ((A + 1) + (A - 1) * cs - sq),
                 (A + 1) - (A - 1) * cs + sq,
                 2 * ((A - 1) - (A + 1) * cs),
                 (A + 1) - (A - 1) * cs - sq };
    }

    inline BiquadCoeffs makePass (double sr, double f, double q, bool highPass)
    {
        const double w = twoPi * f / sr;
        const double cs = std::cos (w);
        const double alpha = std::sin (w) / (2.0 * juce::jmax (0.1, q));

        if (highPass)
            return { (1 + cs) / 2, -(1 + cs), (1 + cs) / 2, 1 + alpha, -2 * cs, 1 - alpha };

        return { (1 - cs) / 2, 1 - cs, (1 - cs) / 2, 1 + alpha, -2 * cs, 1 - alpha };
    }

    inline BiquadCoeffs makeBand (double sr, int type, double f, double gainDb, double q)
    {
        switch (type)
        {
            case 1:  return makeLowShelf (sr, f, gainDb);
            case 2:  return makeHighShelf (sr, f, gainDb);
            case 3:  return makePass (sr, f, q, false);
            case 4:  return makePass (sr, f, q, true);
            case 0:
            default: return makePeak (sr, f, gainDb, q);
        }
    }
}

// ============================================================================
// Knob rotativo com legenda e valor formatado.
// ============================================================================
class InspectorKnob : public juce::Component
{
public:
    std::function<void (double)> onValueChange;

    InspectorKnob()
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setColour (juce::Slider::rotarySliderFillColourId, MixerTheme::focus);
        slider.setColour (juce::Slider::rotarySliderOutlineColourId, MixerTheme::well);
        slider.setColour (juce::Slider::thumbColourId, MixerTheme::textPrimary);
        slider.onValueChange = [this]
        {
            lastChangeMs = juce::Time::getMillisecondCounter();
            repaint();

            if (onValueChange)
                onValueChange (slider.getValue());
        };
        addAndMakeVisible (slider);
    }

    void setCaption (const juce::String& c) { caption = c; repaint(); }
    void setRange (double lo, double hi, double step) { slider.setRange (lo, hi, step); }
    void setFormatter (std::function<juce::String (double)> f) { formatter = std::move (f); repaint(); }

    void setFromMixer (double v)
    {
        if (slider.isMouseButtonDown()
             || juce::Time::getMillisecondCounter() - lastChangeMs < 150)
            return;

        if (std::abs (slider.getValue() - v) < 1.0e-4)
            return;

        slider.setValue (v, juce::dontSendNotification);
        repaint();
    }

    double getValue() const { return slider.getValue(); }

    void paint (juce::Graphics& g) override
    {
        g.setFont (MixerTheme::uiFont (9.0f, true));
        g.setColour (MixerTheme::textSecondary);
        g.drawText (caption, getLocalBounds().removeFromTop (11), juce::Justification::centred, false);

        g.setFont (MixerTheme::monoFont (10.0f));
        g.setColour (MixerTheme::textNumeric);
        g.drawFittedText (formatter ? formatter (slider.getValue()) : juce::String (slider.getValue(), 1),
                          getLocalBounds().removeFromBottom (11), juce::Justification::centred, 1, 0.75f);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        r.removeFromTop (11);
        r.removeFromBottom (11);
        slider.setBounds (r.reduced (2));
    }

private:
    juce::Slider slider;
    juce::String caption;
    std::function<juce::String (double)> formatter;
    juce::uint32 lastChangeMs = 0;
};

// ============================================================================
// Botão ON/OFF com legenda.
// ============================================================================
class InspectorToggle : public juce::Component
{
public:
    std::function<void (bool)> onToggle;

    InspectorToggle() : button ("OFF")
    {
        button.setClickingTogglesState (true);
        button.setStyle (MixerTheme::interactive, MixerTheme::focus, MixerTheme::textSecondary,
                         MixerTheme::bg, MixerTheme::borderSubtle, MixerTheme::focus);
        button.setFontHeight (9.0f, true);
        button.onClick = [this]
        {
            lastChangeMs = juce::Time::getMillisecondCounter();
            button.setButtonText (button.getToggleState() ? onText : offText);

            if (onToggle)
                onToggle (button.getToggleState());
        };
        addAndMakeVisible (button);
    }

    void setup (const juce::String& captionText, juce::Colour onColour,
                const juce::String& textOn = "ON", const juce::String& textOff = "OFF")
    {
        caption = captionText;
        onText = textOn;
        offText = textOff;
        button.setStyle (MixerTheme::interactive, onColour, MixerTheme::textSecondary,
                         MixerTheme::bg, MixerTheme::borderSubtle, onColour.darker (0.25f));
        button.setButtonText (button.getToggleState() ? onText : offText);
        repaint();
    }

    void setFromMixer (bool on)
    {
        if (button.isMouseButtonDown()
             || juce::Time::getMillisecondCounter() - lastChangeMs < 150)
            return;

        if (button.getToggleState() == on)
            return;

        button.setToggleState (on, juce::dontSendNotification);
        button.setButtonText (on ? onText : offText);
    }

    bool getState() const { return button.getToggleState(); }
    void setControlEnabled (bool e) { button.setEnabled (e); }

    void paint (juce::Graphics& g) override
    {
        g.setFont (MixerTheme::uiFont (9.0f, true));
        g.setColour (MixerTheme::textSecondary);
        g.drawText (caption, getLocalBounds().removeFromTop (11), juce::Justification::centred, false);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        r.removeFromTop (11);
        button.setBounds (r.removeFromTop (20).reduced (4, 0));
    }

private:
    juce::String caption;
    juce::String onText { "ON" }, offText { "OFF" };
    MixerButton button;
    juce::uint32 lastChangeMs = 0;
};

// ============================================================================
// Slider horizontal compacto (legenda | trilha | valor).
// ============================================================================
class InspectorMiniSlider : public juce::Component
{
public:
    std::function<void (double)> onValueChange;

    void setCaption (const juce::String& c) { caption = c; repaint(); }
    void setRange (double lo, double hi, double step) { minV = lo; maxV = hi; stepV = step; }
    void setFormatter (std::function<juce::String (double)> f) { formatter = std::move (f); repaint(); }
    void setValueColour (juce::Colour c) { valueColour = c; repaint(); }

    double getValue() const { return value; }

    void setFromMixer (double v)
    {
        if (dragging || juce::Time::getMillisecondCounter() - lastChangeMs < 150)
            return;

        if (std::abs (v - value) < 1.0e-4)
            return;

        value = v;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        const float labelW = juce::jmin (28.0f, r.getWidth() * 0.30f);
        const float valueW = juce::jmin (44.0f, r.getWidth() * 0.40f);

        g.setFont (MixerTheme::uiFont (9.0f, true));
        g.setColour (MixerTheme::textSecondary);
        g.drawText (caption, r.removeFromLeft (labelW), juce::Justification::centredLeft, false);

        auto valueArea = r.removeFromRight (valueW);
        auto track = r.withSizeKeepingCentre (juce::jmax (4.0f, r.getWidth() - 4.0f), 4.0f);

        g.setColour (MixerTheme::well);
        g.fillRoundedRectangle (track, 2.0f);

        const float norm = (float) juce::jlimit (0.0, 1.0, (value - minV) / juce::jmax (1.0e-9, maxV - minV));
        g.setColour (MixerTheme::focus.withAlpha (0.85f));
        g.fillRoundedRectangle (track.withWidth (track.getWidth() * norm), 2.0f);

        const float thumbX = track.getX() + track.getWidth() * norm;
        g.setColour (MixerTheme::textPrimary);
        g.fillRoundedRectangle (thumbX - 1.5f, track.getCentreY() - 5.0f, 3.0f, 10.0f, 1.5f);

        g.setFont (MixerTheme::monoFont (9.0f));
        g.setColour (valueColour);
        g.drawFittedText (formatter ? formatter (value) : juce::String (value, 1), valueArea.toNearestInt(),
                          juce::Justification::centredRight, 1, 0.75f);
    }

    void mouseDown (const juce::MouseEvent& e) override { dragging = true; setFromX (e.position.x); }
    void mouseDrag (const juce::MouseEvent& e) override { setFromX (e.position.x); }
    void mouseUp (const juce::MouseEvent&) override { dragging = false; }

private:
    juce::Rectangle<float> trackArea() const
    {
        auto r = getLocalBounds().toFloat();
        r.removeFromLeft (juce::jmin (28.0f, r.getWidth() * 0.30f));
        r.removeFromRight (juce::jmin (44.0f, r.getWidth() * 0.40f));
        return r.withSizeKeepingCentre (juce::jmax (4.0f, r.getWidth() - 4.0f), 4.0f);
    }

    void setFromX (float x)
    {
        auto track = trackArea();

        if (track.getWidth() <= 0.0f)
            return;

        const double norm = juce::jlimit (0.0, 1.0, (double) ((x - track.getX()) / track.getWidth()));
        double v = minV + norm * (maxV - minV);

        if (stepV > 0.0)
            v = std::round (v / stepV) * stepV;

        value = juce::jlimit (minV, maxV, v);
        lastChangeMs = juce::Time::getMillisecondCounter();
        repaint();

        if (onValueChange)
            onValueChange (value);
    }

    juce::String caption;
    std::function<juce::String (double)> formatter;
    juce::Colour valueColour { MixerTheme::textTertiary };
    double minV = 0.0, maxV = 1.0, stepV = 0.0, value = 0.0;
    bool dragging = false;
    juce::uint32 lastChangeMs = 0;
};

// ============================================================================
// Gráfico de transferência (gate / compressor) com marcador do nível atual.
// ============================================================================
class TransferGraph : public juce::Component
{
public:
    enum class Kind { Gate, Comp, GainReduction };

    void setKind (Kind k) { kind = k; repaint(); }
    void setTitle (const juce::String& t) { title = t; repaint(); }
    void setParams (double thr, double rr, double kneeDb)
    {
        threshold = thr;
        rangeOrRatio = rr;
        knee = kneeDb;
        repaint();
    }

    void setInputLevel (float db)
    {
        if (std::abs (db - inputDb) < 0.25f)
            return;

        inputDb = db;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        r = r.withTrimmedTop (12.0f);

        g.setFont (MixerTheme::uiFont (9.0f, true));
        g.setColour (MixerTheme::textSecondary);
        g.drawText (title, getLocalBounds().removeFromTop (11), juce::Justification::centredLeft, false);

        g.setColour (MixerTheme::well);
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (MixerTheme::borderSubtle);
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);

        const auto plot = r.reduced (4.0f);
        const double minDb = -60.0, maxDb = 0.0;

        auto xFor = [&] (double inDb) { return plot.getX() + (float) ((juce::jlimit (minDb, maxDb, inDb) - minDb) / (maxDb - minDb)) * plot.getWidth(); };
        auto yFor = [&] (double outDb) { return plot.getBottom() - (float) ((juce::jlimit(minDb, maxDb, outDb) - minDb) / (maxDb - minDb)) * plot.getHeight(); };

        // grade
        g.setColour (MixerTheme::borderSubtle.withAlpha (0.5f));

        for (double db = minDb; db <= maxDb; db += 12.0)
        {
            g.drawHorizontalLine (juce::roundToInt (yFor (db)), plot.getX(), plot.getRight());
            g.drawVerticalLine (juce::roundToInt (xFor (db)), plot.getY(), plot.getBottom());
        }

        g.setFont (MixerTheme::monoFont (8.0f));
        g.setColour (MixerTheme::textTertiary);
        g.drawText ("-60", juce::Rectangle<float> (plot.getX(), plot.getBottom() - 9.0f, 20.0f, 9.0f), juce::Justification::centredLeft, false);
        g.drawText ("0", juce::Rectangle<float> (plot.getRight() - 14.0f, plot.getBottom() - 9.0f, 14.0f, 9.0f), juce::Justification::centredRight, false);

        // referência 1:1
        g.setColour (MixerTheme::textTertiary.withAlpha (0.4f));
        g.drawLine ((float) plot.getX(), (float) plot.getBottom(), (float) plot.getRight(), (float) plot.getY(), 1.0f);

        // curva
        juce::Path curve;

        for (int i = 0; i <= 200; ++i)
        {
            const double inDb = minDb + (maxDb - minDb) * i / 200.0;
            double outDb = inDb;

            if (kind == Kind::Gate)
            {
                const double half = 1.5;   // joelho suave
                const double t = juce::jlimit (-1.0, 1.0, (inDb - threshold) / half);
                const double open = 0.5 * (1.0 + t);
                outDb = inDb - rangeOrRatio * (1.0 - open);
            }
            else if (kind == Kind::Comp)
            {
                const double k = juce::jmax (0.0001, knee);
                const double ratio = juce::jmax (1.0, rangeOrRatio);
                const double over = inDb - threshold;

                if (over <= -k * 0.5)       outDb = inDb;
                else if (over >= k * 0.5)   outDb = threshold + over / ratio;
                else
                {
                    const double t = over + k * 0.5;
                    outDb = inDb + (1.0 / ratio - 1.0) * t * t / (2.0 * k);
                }
            }
            else // GainReduction
            {
                const double ratio = juce::jmax (1.0, rangeOrRatio);
                const double over = juce::jmax (0.0, inDb - threshold);
                outDb = -(over - over / ratio);   // GR em dB (negativo)
            }

            const float px = xFor (inDb);
            const float py = yFor (outDb);

            if (i == 0) curve.startNewSubPath (px, py);
            else curve.lineTo (px, py);
        }

        g.setColour (MixerTheme::focus);
        g.strokePath (curve, juce::PathStrokeType (1.5f));

        // marcador do nível de entrada
        if (inputDb > minDb)
        {
            const float x = xFor (inputDb);
            g.setColour (MixerTheme::ledOn.withAlpha (0.7f));
            g.drawVerticalLine (juce::roundToInt (x), plot.getY(), plot.getBottom());
        }
    }

private:
    Kind kind = Kind::Comp;
    juce::String title;
    double threshold = -20.0, rangeOrRatio = 4.0, knee = 2.0;
    float inputDb = -90.0f;
};

// ============================================================================
// Envelope de entrada (histórico rolante) com a linha do threshold.
// ============================================================================
class EnvelopeGraph : public juce::Component
{
public:
    EnvelopeGraph()
    {
        history.fill (-60.0f);
    }

    void setTitle (const juce::String& t) { title = t; repaint(); }
    void setThreshold (double db) { thresholdDb = db; repaint(); }

    void push (float levelDb)
    {
        history[(size_t) writeIndex] = levelDb;
        writeIndex = (writeIndex + 1) % (int) history.size();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        r = r.withTrimmedTop (12.0f);

        g.setFont (MixerTheme::uiFont (9.0f, true));
        g.setColour (MixerTheme::textSecondary);
        g.drawText (title, getLocalBounds().removeFromTop (11), juce::Justification::centredLeft, false);

        g.setColour (MixerTheme::well);
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (MixerTheme::borderSubtle);
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);

        auto plot = r.reduced (4.0f);
        const double minDb = -60.0, maxDb = 0.0;
        auto yFor = [&] (double db) { return plot.getBottom() - (float) ((juce::jlimit (minDb, maxDb, db) - minDb) / (maxDb - minDb)) * plot.getHeight(); };

        g.setColour (MixerTheme::borderSubtle.withAlpha (0.5f));
        g.drawHorizontalLine (juce::roundToInt (yFor (thresholdDb)), plot.getX(), plot.getRight());

        g.setFont (MixerTheme::monoFont (8.0f));
        g.setColour (MixerTheme::textTertiary);
        g.drawText ("thr " + juce::String (thresholdDb, 0) + " dB",
                    juce::Rectangle<float> (plot.getX() + 2.0f, yFor (thresholdDb) - 9.0f, 80.0f, 9.0f),
                    juce::Justification::centredLeft, false);

        juce::Path p;
        const int n = (int) history.size();

        for (int i = 0; i < n; ++i)
        {
            const float db = history[(size_t) ((writeIndex + i) % n)];
            const float x = plot.getX() + (float) i / (float) (n - 1) * plot.getWidth();
            const float y = yFor (db);

            if (i == 0) p.startNewSubPath (x, y);
            else p.lineTo (x, y);
        }

        g.setColour (MixerTheme::meterGreen);
        g.strokePath (p, juce::PathStrokeType (1.3f));
    }

private:
    juce::String title;
    std::array<float, 240> history {};
    int writeIndex = 0;
    double thresholdDb = -40.0;
};

// ============================================================================
// Resposta de EQ com pontos arrastáveis + RTA.
// ============================================================================
class EqResponseGraph : public juce::Component
{
public:
    struct Band
    {
        int type = 0;
        double freq = 1000.0, gain = 0.0, q = 1.0;
    };

    static constexpr int numBands = 4;
    static constexpr int numRtaBins = 96;
    static constexpr double fMin = 20.0, fMax = 20000.0, dbMin = -24.0, dbMax = 24.0;

    EqResponseGraph()
    {
        rta.fill (-120.0f);
    }

    // ---------------- estado ----------------
    std::array<Band, numBands> bands {};
    bool lcOn = true, eqEnabled = true;
    double lcFreq = 80.0;
    bool rtaOn = false;
    double sampleRate = 48000.0;

    std::function<void (int band, double freq, double gain)> onBandDragged;

    static juce::Colour bandColour (int b)
    {
        static const juce::Colour colours[numBands] = {
            juce::Colour (0xff38BDF8), juce::Colour (0xffFBBF24),
            juce::Colour (0xff22C55E), juce::Colour (0xffF472B6)
        };

        return colours[(size_t) juce::jlimit (0, numBands - 1, b)];
    }

    // Atualização vinda da rede/OSC: ignora a banda em uso (arrasto + debounce).
    void setBandFromMixer (int b, int type, double freq, double gain, double q)
    {
        if (b < 0 || b >= numBands || b == dragBand)
            return;

        if (juce::Time::getMillisecondCounter() - lastChangeMs[(size_t) b] < 150)
            return;

        bands[(size_t) b] = { type, freq, gain, q };
        repaint();
    }

    void setLcFromMixer (bool on, double freq)
    {
        lcOn = on;
        lcFreq = freq;
        repaint();
    }

    void setRtaSpectrum (const std::array<float, numRtaBins>& bins)
    {
        rta = bins;
        repaint();
    }

    void clearRta()
    {
        rta.fill (-120.0f);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();

        g.setColour (MixerTheme::well);
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (MixerTheme::borderSubtle);
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);

        auto plot = r.reduced (6.0f);

        auto xFor = [&] (double f)
        {
            return plot.getX() + (float) (std::log (juce::jlimit (fMin, fMax, f) / fMin) / std::log (fMax / fMin)) * plot.getWidth();
        };

        auto yFor = [&] (double db)
        {
            return plot.getY() + (float) ((dbMax - juce::jlimit (dbMin, dbMax, db)) / (dbMax - dbMin)) * plot.getHeight();
        };

        // ---------------- grade logarítmica (20 Hz .. 20 kHz) ----------------
        static const double tickFreqs[] = { 20, 30, 40, 50, 60, 70, 80, 90, 100, 200, 300, 400, 500, 600, 700, 800, 900,
                                           1000, 2000, 3000, 4000, 5000, 6000, 7000, 8000, 9000, 10000, 20000 };

        g.setFont (MixerTheme::monoFont (8.0f));

        for (double f : tickFreqs)
        {
            const float x = xFor (f);
            const bool labelled = (f == 100.0 || f == 1000.0 || f == 10000.0);

            g.setColour (MixerTheme::borderSubtle.withAlpha (labelled ? 0.8f : 0.28f));
            g.drawVerticalLine (juce::roundToInt (x), plot.getY(), plot.getBottom());

            if (labelled)
            {
                g.setColour (MixerTheme::textTertiary);
                g.drawText (f >= 1000.0 ? juce::String (f / 1000.0, 0) + "k" : juce::String (f, 0),
                            juce::Rectangle<float> (x + 2.0f, plot.getBottom() - 9.0f, 26.0f, 9.0f),
                            juce::Justification::centredLeft, false);
            }
        }

        for (double db : { -24.0, -12.0, 0.0, 12.0 })
        {
            g.setColour (db == 0.0 ? MixerTheme::border : MixerTheme::borderSubtle.withAlpha (0.4f));
            g.drawHorizontalLine (juce::roundToInt (yFor (db)), plot.getX(), plot.getRight());
        }

        // ---------------- RTA (pré-EQ do canal) ----------------
        if (rtaOn)
        {
            juce::Path rtaPath;
            rtaPath.startNewSubPath (plot.getX(), plot.getBottom());

            for (int i = 0; i < numRtaBins; ++i)
            {
                const double f = fMin * std::pow (fMax / fMin, (double) i / (double) (numRtaBins - 1));
                const float db = juce::jlimit ((float) dbMin, (float) dbMax, rta[(size_t) i]);
                rtaPath.lineTo (xFor (f), yFor (db));
            }

            rtaPath.lineTo (plot.getRight(), plot.getBottom());
            rtaPath.closeSubPath ();

            g.setColour (MixerTheme::meterGreen.withAlpha (0.25f));
            g.fillPath (rtaPath);
            g.setColour (MixerTheme::meterGreen.withAlpha (0.65f));
            g.strokePath (rtaPath, juce::PathStrokeType (1.0f));
        }

        // ---------------- resposta por banda (cor da banda) ----------------
        for (int b = 0; b < numBands; ++b)
        {
            const auto& band = bands[(size_t) b];
            juce::Path path;

            for (int i = 0; i <= 160; ++i)
            {
                const double f = fMin * std::pow (fMax / fMin, (double) i / 160.0);
                const double db = InspectorMath::makeBand (sampleRate, band.type, band.freq, band.gain, band.q)
                                      .magnitudeDbAt (f, sampleRate);
                const float x = xFor (f), y = yFor (db);

                if (i == 0) path.startNewSubPath (x, y);
                else path.lineTo (x, y);
            }

            g.setColour (bandColour (b).withAlpha (eqEnabled ? 0.5f : 0.22f));
            g.strokePath (path, juce::PathStrokeType (1.0f));
        }

        // ---------------- resposta somada (produto complexo dos filtros) ----------------
        juce::Path sum;

        for (int i = 0; i <= 240; ++i)
        {
            const double f = fMin * std::pow (fMax / fMin, (double) i / 240.0);
            std::complex<double> h { 1.0, 0.0 };

            if (lcOn)
                h *= InspectorMath::makePass (sampleRate, lcFreq, 0.707, true).responseAt (f, sampleRate);

            for (int b = 0; b < numBands; ++b)
            {
                const auto& band = bands[(size_t) b];
                h *= InspectorMath::makeBand (sampleRate, band.type, band.freq, band.gain, band.q)
                         .responseAt (f, sampleRate);
            }

            const float x = xFor (f);
            const float y = yFor (juce::Decibels::gainToDecibels (std::abs (h), -120.0));

            if (i == 0) sum.startNewSubPath (x, y);
            else sum.lineTo (x, y);
        }

        g.setColour (eqEnabled ? MixerTheme::textPrimary : MixerTheme::textTertiary.withAlpha (0.6f));
        g.strokePath (sum, juce::PathStrokeType (1.6f));

        // ---------------- marcadores 1..4 (na curva real da banda) ----------------
        g.setFont (MixerTheme::monoFont (8.0f, true));

        for (int b = 0; b < numBands; ++b)
        {
            const auto& band = bands[(size_t) b];
            const double resp = InspectorMath::makeBand (sampleRate, band.type, band.freq, band.gain, band.q)
                                    .magnitudeDbAt (band.freq, sampleRate);
            const float px = xFor (band.freq), py = yFor (resp);

            g.setColour (bandColour (b));
            g.fillEllipse (px - 5.5f, py - 5.5f, 11.0f, 11.0f);
            g.setColour (MixerTheme::bg);
            g.drawEllipse (px - 5.5f, py - 5.5f, 11.0f, 11.0f, 1.2f);
            g.drawText (juce::String (b + 1),
                        juce::Rectangle<float> (px - 5.5f, py - 5.5f, 11.0f, 11.0f),
                        juce::Justification::centred, false);
        }

        // ---------------- Low Cut ----------------
        if (lcOn)
        {
            const float x = xFor (lcFreq);
            g.setColour (MixerTheme::danger.withAlpha (0.8f));
            g.drawVerticalLine (juce::roundToInt (x), plot.getY(), plot.getBottom());
            g.setFont (MixerTheme::monoFont (8.0f, true));
            g.setColour (MixerTheme::danger);
            g.drawText ("LC", juce::Rectangle<float> (x + 2.0f, plot.getY() + 1.0f, 18.0f, 9.0f),
                        juce::Justification::centredLeft, false);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragBand = findBand (e.position);

        if (dragBand >= 0)
        {
            dragStartGain = bands[(size_t) dragBand].gain;
            dragStartY = e.position.y;
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragBand < 0 || ! onBandDragged)
            return;

        auto plot = getLocalBounds().toFloat().reduced (6.0f);
        const double f = fMin * std::pow (fMax / fMin,
                                         juce::jlimit (0.0, 1.0, (double) ((e.position.x - plot.getX()) / juce::jmax (1.0f, plot.getWidth()))));
        const double dbPerPx = (dbMax - dbMin) / juce::jmax (1.0, (double) plot.getHeight());
        const double gain = juce::jlimit (dbMin, dbMax, dragStartGain + (double) (dragStartY - e.position.y) * dbPerPx);

        auto& band = bands[(size_t) dragBand];
        band.freq = f;
        band.gain = gain;
        lastChangeMs[(size_t) dragBand] = juce::Time::getMillisecondCounter();

        onBandDragged (dragBand, f, gain);
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragBand >= 0)
            lastChangeMs[(size_t) dragBand] = juce::Time::getMillisecondCounter();

        dragBand = -1;
    }

private:
    int findBand (juce::Point<float> pos) const
    {
        auto plot = getLocalBounds().toFloat().reduced (6.0f);

        auto xFor = [&] (double f) { return plot.getX() + (float) (std::log (juce::jlimit (fMin, fMax, f) / fMin) / std::log (fMax / fMin)) * plot.getWidth(); };
        auto yFor = [&] (double db) { return plot.getY() + (float) ((dbMax - juce::jlimit (dbMin, dbMax, db)) / (dbMax - dbMin)) * plot.getHeight(); };

        int best = -1;
        float bestDist = 16.0f;

        for (int b = 0; b < numBands; ++b)
        {
            const auto& band = bands[(size_t) b];
            const double resp = InspectorMath::makeBand (sampleRate, band.type, band.freq, band.gain, band.q)
                                    .magnitudeDbAt (band.freq, sampleRate);
            const auto d = pos.getDistanceFrom ({ xFor (band.freq), yFor (resp) });

            if (d < bestDist)
            {
                bestDist = d;
                best = b;
            }
        }

        return best;
    }

    std::array<float, numRtaBins> rta {};
    std::array<juce::uint32, numBands> lastChangeMs {};
    int dragBand = -1;
    double dragStartGain = 0.0;
    float dragStartY = 0.0f;
};

// ============================================================================
// Controle não exposto pela MR18 via OSC: visível, desabilitado, com tooltip.
// ============================================================================
class UnavailableItem : public juce::Component,
                        public juce::SettableTooltipClient
{
public:
    void setCaption (const juce::String& c) { caption = c; repaint(); }
    void setText (const juce::String& t) { text = t; repaint(); }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        g.setFont (MixerTheme::uiFont (9.0f, true));
        g.setColour (MixerTheme::textTertiary);
        g.drawText (caption, r.removeFromTop (11), juce::Justification::centred, false);

        auto pill = r.removeFromTop (18).reduced (4, 0).toFloat();
        g.setColour (MixerTheme::well);
        g.fillRoundedRectangle (pill, 4.0f);
        g.setColour (MixerTheme::borderSubtle);
        g.drawRoundedRectangle (pill.reduced (0.5f), 4.0f, 1.0f);
        g.setColour (MixerTheme::textTertiary.withAlpha (0.7f));
        g.setFont (MixerTheme::uiFont (9.0f));
        g.drawFittedText (text, pill.toNearestInt(), juce::Justification::centred, 1, 0.7f);
    }

private:
    juce::String caption, text;
};

// ============================================================================
// Coluna de envio: nome, ON, fader vertical e valor em dB.
// ============================================================================
class SendColumn : public juce::Component,
                   public juce::SettableTooltipClient
{
public:
    std::function<void (float)> onLevelChange;
    std::function<void (bool)> onToggle;

    SendColumn()
    {
        onButton.setClickingTogglesState (true);
        onButton.setStyle (MixerTheme::interactive, MixerTheme::ledOn, MixerTheme::textSecondary,
                           MixerTheme::bg, MixerTheme::borderSubtle, MixerTheme::ledOn);
        onButton.setFontHeight (9.0f, true);
        onButton.onClick = [this]
        {
            if (onToggle)
                onToggle (onButton.getToggleState());
        };
        addAndMakeVisible (onButton);

        fader.onValueChange = [this] (float v)
        {
            lastChangeMs = juce::Time::getMillisecondCounter();

            if (onLevelChange)
                onLevelChange (v);
        };
        addAndMakeVisible (fader);

        addMouseListener (this, true);
    }

    void setCaption (const juce::String& main, const juce::String& sub)
    {
        caption = main;
        subCaption = sub;
        setTooltip (main + (sub.isNotEmpty() ? " - " + sub : ""));
        repaint();
    }

    void setInfo (float level, bool on)
    {
        if (! fader.isMouseButtonDown()
             && juce::Time::getMillisecondCounter() - lastChangeMs > 150)
            fader.setValue (level, false);

        if (! onButton.isMouseButtonDown())
            onButton.setToggleState (on, juce::dontSendNotification);

        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.setFont (MixerTheme::uiFont (9.0f, true));
        g.setColour (MixerTheme::textSecondary);
        g.drawFittedText (caption, getLocalBounds().removeFromTop (12), juce::Justification::centred, 1, 0.7f);

        g.setFont (MixerTheme::monoFont (9.0f));
        g.setColour (MixerTheme::textNumeric);
        g.drawFittedText (MixerTheme::formatDb (MixerTheme::xairFaderToDb (fader.getValue())),
                          getLocalBounds().removeFromBottom (11), juce::Justification::centred, 1, 0.75f);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        r.removeFromTop (12);
        onButton.setBounds (r.removeFromTop (16).reduced (10, 0));
        r.removeFromTop (2);
        r.removeFromBottom (11);
        fader.setBounds (r);
    }

private:
    juce::String caption, subCaption;
    MixerButton onButton { "ON" };
    FaderControl fader;
    juce::uint32 lastChangeMs = 0;
};

// ============================================================================
// CHANNEL INSPECTOR
// ============================================================================
class ChannelInspectorView : public juce::Component,
                             private juce::Timer
{
public:
    ChannelInspectorView (Session& s, MR18Osc& o, Player& p)
        : session (s), osc (o), player (p)
    {
        setupPreamp();
        setupGate();
        setupComp();
        setupEq();
        setupBuses();
        setupUnavailable();

        selectTab (tabPreamp);
        startTimerHz (20);
    }

    ~ChannelInspectorView() override { stopTimer(); }

    void setTargetChannel (int ch)
    {
        target = juce::jlimit (0, kNumChannels - 1, ch);
        masterTarget = false;

        const int t = (target >= 16 && activeTab == tabPreamp) ? tabGate : activeTab;
        selectTab (t);
        repaint();
    }

    void setTargetMaster()
    {
        masterTarget = true;
        selectTab(tabBuses);
        repaint();
    }

    void refresh()
    {
        updateTabAvailability();

        if (masterTarget)
        {
            refreshMaster();
            return;
        }

        const int ch = targetChannel();
        auto& c = session[ch];

        // PREAMP
        srcToggle.setFromMixer (c.usb);
        gainKnob.setFromMixer (c.p[(size_t) pGain]);
        trimKnob.setFromMixer (c.trimDb);
        phantomToggle.setFromMixer (c.p[(size_t) pPhantom] > 0.5);
        invertToggle.setFromMixer (c.p[(size_t) pInvert] > 0.5);
        lcToggle.setFromMixer (c.p[(size_t) pLcOn] > 0.5);
        lcFreqKnob.setFromMixer (c.p[(size_t) pLcFreq]);

        // GATE
        gateOnToggle.setFromMixer (c.p[(size_t) pGateOn] > 0.5);
        gateThrKnob.setFromMixer (c.p[(size_t) pGateThr]);
        gateRangeKnob.setFromMixer (c.p[(size_t) pGateRange]);
        gateAtkKnob.setFromMixer (c.p[(size_t) pGateAtk]);
        gateHoldKnob.setFromMixer (c.p[(size_t) pGateHold]);
        gateRelKnob.setFromMixer (c.p[(size_t) pGateRel]);
        gateGraph.setParams (c.p[(size_t) pGateThr], c.p[(size_t) pGateRange], 0.0);
        gateEnvelope.setThreshold (c.p[(size_t) pGateThr]);

        // COMP
        compOnToggle.setFromMixer (c.p[(size_t) pDynOn] > 0.5);
        compThrKnob.setFromMixer (c.p[(size_t) pDynThr]);
        compRatioKnob.setFromMixer (c.p[(size_t) pDynRatio]);
        compKneeKnob.setFromMixer (c.p[(size_t) pDynKnee]);
        compMixKnob.setFromMixer (c.p[(size_t) pDynMix]);
        compMakeupKnob.setFromMixer (c.p[(size_t) pDynMgain]);
        compAtkKnob.setFromMixer (c.p[(size_t) pDynAtk]);
        compHoldKnob.setFromMixer (c.dynHoldMs);
        compRelKnob.setFromMixer (c.p[(size_t) pDynRel]);
        compAutoToggle.setFromMixer (c.p[(size_t) pDynAuto] > 0.5);
        compGraph.setParams (c.p[(size_t) pDynThr], c.p[(size_t) pDynRatio], c.p[(size_t) pDynKnee]);
        compGrGraph.setParams (c.p[(size_t) pDynThr], c.p[(size_t) pDynRatio], c.p[(size_t) pDynKnee]);
        compEnvelope.setThreshold (c.p[(size_t) pDynThr]);

        // EQ
        eqOnToggle.setFromMixer (c.p[(size_t) pEqOn] > 0.5);
        lcSlider.setFromMixer (c.p[(size_t) pLcFreq]);

        eqGraph.eqEnabled = c.p[(size_t) pEqOn] > 0.5;
        eqGraph.setLcFromMixer (c.p[(size_t) pLcOn] > 0.5, c.p[(size_t) pLcFreq]);
        eqGraph.sampleRate = player.getSampleRate() > 0.0 ? player.getSampleRate() : 48000.0;

        for (int b = 0; b < 4; ++b)
        {
            eqGraph.setBandFromMixer (b,
                                      (int) std::round (c.p[(size_t) eqParam (b, eqType)]),
                                      c.p[(size_t) eqParam (b, eqFreq)],
                                      c.p[(size_t) eqParam (b, eqGain)],
                                      c.p[(size_t) eqParam (b, eqQ)]);

            eqTypeBox[(size_t) b].setSelectedId (juce::jlimit (1, 5, (int) std::round (c.p[(size_t) eqParam (b, eqType)]) + 1),
                                                juce::dontSendNotification);
            eqFreqSlider[(size_t) b].setFromMixer (c.p[(size_t) eqParam (b, eqFreq)]);
            eqGainSlider[(size_t) b].setFromMixer (c.p[(size_t) eqParam (b, eqGain)]);
            eqQSlider[(size_t) b].setFromMixer (c.p[(size_t) eqParam (b, eqQ)]);
        }

        // BUSES
        for (int i = 0; i < numSendColumns; ++i)
        {
            auto& col = sendColumns[(size_t) i];
            const int busIdx = i;   // 0..5 = Bus 1..6; 6..9 = FX 1..4
            const auto name = osc.getMonitorBusName (busIdx + 1);
            const juce::String main = busIdx < 6 ? ("Bus " + juce::String (busIdx + 1)) : ("FX" + juce::String (busIdx - 5));
            col.setCaption (main, name);
            col.setInfo (osc.getChannelMonitorSendLevel (ch, busIdx + 1), osc.getChannelSendOn (ch, busIdx + 1));
        }

        refreshBusRows();
    }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (MixerTheme::panel);
        g.fillRoundedRectangle (b, 6.0f);
        g.setColour (MixerTheme::border);
        g.drawRoundedRectangle (b, 6.0f, 1.0f);

        // abas (desenhadas: sem resíduos de botão)
        g.setFont (MixerTheme::uiFont (9.5f, true));

        for (int i = 0; i < numTabs; ++i)
        {
            const auto r = tabRects[(size_t) i];
            const bool on = (i == activeTab);
            const bool enabled = tabEnabled[(size_t) i];

            g.setColour (! enabled ? MixerTheme::textTertiary.withAlpha (0.5f)
                                   : (on ? MixerTheme::textPrimary : MixerTheme::textSecondary));
            g.drawText (tabNames[i], r, juce::Justification::centred, false);

            if (on)
            {
                g.setColour (MixerTheme::focus);
                g.fillRect (r.withHeight (2).withY (r.getBottom() - 2).reduced (6, 0));
            }
        }

        g.setFont (MixerTheme::monoFont (10.0f, true));
        g.setColour (MixerTheme::focus);
        g.drawText (channelLabel(), headerRight, juce::Justification::centredRight, false);

        // rótulos/cores das bandas do EQ (mesmas cores dos marcadores do gráfico);
        // no alvo MASTER (saída física) não há bandas de entrada para rotular.
        if (activeTab == tabEq && ! masterTarget)
        {
            static const char* bandLabels[4] = { "LOW", "LOMID", "HIMID", "HIGH" };

            for (int bandIdx = 0; bandIdx < 4; ++bandIdx)
            {
                auto row = eqRowAreas[(size_t) bandIdx];

                if (row.isEmpty())
                    continue;

                g.setColour (EqResponseGraph::bandColour (bandIdx));
                g.fillRoundedRectangle (row.removeFromLeft (5).reduced (0, 4).toFloat(), 2.0f);
                row.removeFromLeft (4);
                g.setColour (MixerTheme::textSecondary);
                g.setFont (MixerTheme::uiFont (9.0f, true));
                g.drawText (bandLabels[bandIdx], row, juce::Justification::centredLeft, false);
            }
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10);
        auto header = r.removeFromTop (20);
        headerRight = header;

        int x = header.getX();

        for (int i = 0; i < numTabs; ++i)
        {
            const int w = (i == 0 ? 64 : 56);
            tabRects[(size_t) i] = { x, header.getY(), w, header.getHeight() };
            x += w + 6;
        }

        r.removeFromTop (8);
        contentArea = r;

        layoutPreamp (r);
        layoutGate (r);
        layoutComp (r);
        layoutEq (r);
        layoutBuses (r);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        for (int i = 0; i < numTabs; ++i)
            if (tabRects[(size_t) i].contains (e.getPosition()) && tabEnabled[(size_t) i])
            {
                selectTab (i);
                return;
            }
    }

private:
    enum Tab { tabPreamp = 0, tabGate, tabComp, tabEq, tabBuses, numTabs };

    // Bus 1..6 + FX 1..4 = todos os alvos do Fader Flip (MR18Osc::kMonitorTargets).
    static constexpr int numSendColumns = MR18Osc::kMonitorTargets;

    int targetChannel() const { return target >= 16 ? 16 : target; }

    juce::String channelLabel() const
    {
        if (masterTarget) return juce::String::fromUTF8 ("MASTER \xC2\xB7 L-R");
        if (target >= 16) return juce::String::fromUTF8 ("AUX \xC2\xB7 STEREO");
        return "CH " + juce::String (target + 1).paddedLeft ('0', 2) + juce::String::fromUTF8 (" \xC2\xB7 MONO");
    }

    void selectTab (int t)
    {
        activeTab = t;
        setTabControlsVisible();
        resized();
        refresh();
        repaint();
    }

    void updateTabAvailability()
    {
        tabEnabled[(size_t) tabPreamp] = ! masterTarget && target < 16;
        tabEnabled[(size_t) tabGate] = ! masterTarget;
        tabEnabled[(size_t) tabComp] = ! masterTarget;
        // EQ disponível para saída física (MASTER): seletor PEQ|GEQ|TEQ + nota.
        tabEnabled[(size_t) tabEq] = true;
        tabEnabled[(size_t) tabBuses] = true;

        if (! tabEnabled[(size_t) activeTab])
        {
            activeTab = masterTarget ? tabBuses : tabGate;
            setTabControlsVisible();
            resized();
        }
    }

    // ---------------- PREAMP ----------------
    void setupPreamp()
    {
        srcToggle.setup ("FONTE", MixerTheme::focus, "USB", "ANL");
        srcToggle.onToggle = [this] (bool usb)
        {
            const int ch = targetChannel();
            session[ch].usb = usb;
            osc.sendUsbSource (ch, usb);
            session.sendChangeMessage();
        };

        phantomToggle.setup ("48V", MixerTheme::recBg);
        phantomToggle.onToggle = [this] (bool on) { applyParam (pPhantom, on ? 1.0 : 0.0); };

        invertToggle.setup ("POLARIDADE", MixerTheme::amber);
        invertToggle.onToggle = [this] (bool on) { applyParam (pInvert, on ? 1.0 : 0.0); };

        lcToggle.setup ("LOW CUT", MixerTheme::focus);
        lcToggle.onToggle = [this] (bool on) { applyParam (pLcOn, on ? 1.0 : 0.0); };

        gainKnob.setCaption ("MIC GAIN");
        gainKnob.setRange (paramDef (pGain).lo, paramDef (pGain).hi, 0.1);
        gainKnob.setFormatter ([] (double v) { return InspectorMath::formatDb1 (v); });
        gainKnob.onValueChange = [this] (double v) { applyParam (pGain, v); };

        trimKnob.setCaption ("USB TRIM");
        trimKnob.setRange (-18.0, 18.0, 0.1);
        trimKnob.setFormatter ([] (double v) { return InspectorMath::formatDb1 (v); });
        trimKnob.onValueChange = [this] (double v) { applyRaw ("preamp/trim", v); };

        lcFreqKnob.setCaption ("LOW CUT FREQ");
        lcFreqKnob.setRange (paramDef (pLcFreq).lo, paramDef (pLcFreq).hi, 1.0);
        lcFreqKnob.setFormatter ([] (double v) { return InspectorMath::formatHz (v); });
        lcFreqKnob.onValueChange = [this] (double v) { applyParam (pLcFreq, v); };

        preampControls = { &srcToggle, &phantomToggle, &invertToggle, &lcToggle,
                           &gainKnob, &trimKnob, &lcFreqKnob };

        for (auto* c : preampControls)
            addChildComponent (c);
    }

    void layoutPreamp (juce::Rectangle<int> area)
    {
        const int n = (int) preampControls.size();
        const int gap = 8;
        const int w = juce::jmax (1, (area.getWidth() - gap * (n - 1)) / n);

        for (int i = 0; i < n; ++i)
            preampControls[(size_t) i]->setBounds (area.getX() + i * (w + gap), area.getY(), w,
                                                  juce::jmin (96, area.getHeight()));
    }

    // ---------------- GATE ----------------
    void setupGate()
    {
        gateOnToggle.setup ("NOISE GATE", MixerTheme::focus);
        gateOnToggle.onToggle = [this] (bool on) { applyParam (pGateOn, on ? 1.0 : 0.0); };

        gatePresetButton.setStyle (MixerTheme::interactive, MixerTheme::focus, MixerTheme::textPrimary,
                                   MixerTheme::bg, MixerTheme::border, MixerTheme::focus);
        gatePresetButton.setFontHeight (9.0f, true);
        gatePresetButton.setButtonText ("PRESETS");
        gatePresetButton.onClick = [this] { showGatePresets(); };
        addChildComponent (gatePresetButton);

        auto ms = [this] (InspectorKnob& k, int id, const juce::String& cap)
        {
            const auto& d = paramDef (id);
            k.setCaption (cap);
            k.setRange (d.lo, d.hi, juce::jmax (0.01, (d.hi - d.lo) / 200.0));
            k.setFormatter ([] (double v) { return InspectorMath::formatMs (v); });
            k.onValueChange = [this, id] (double v) { applyParam (id, v); };
        };

        gateThrKnob.setCaption ("THRESHOLD");
        gateThrKnob.setRange (paramDef (pGateThr).lo, paramDef (pGateThr).hi, 0.5);
        gateThrKnob.setFormatter ([] (double v) { return InspectorMath::formatDb1 (v); });
        gateThrKnob.onValueChange = [this] (double v) { applyParam (pGateThr, v); };

        gateRangeKnob.setCaption ("RANGE");
        gateRangeKnob.setRange (paramDef (pGateRange).lo, paramDef (pGateRange).hi, 0.5);
        gateRangeKnob.setFormatter ([] (double v) { return InspectorMath::formatDb1 (v); });
        gateRangeKnob.onValueChange = [this] (double v) { applyParam (pGateRange, v); };

        ms (gateAtkKnob, pGateAtk, "ATTACK");
        ms (gateHoldKnob, pGateHold, "HOLD");
        ms (gateRelKnob, pGateRel, "RELEASE");

        gateGraph.setKind (TransferGraph::Kind::Gate);
        gateGraph.setTitle ("CURVA DO GATE");
        gateEnvelope.setTitle ("ENVELOPE (entrada)");

        gateControls = { &gateOnToggle, &gatePresetButton, &gateThrKnob, &gateRangeKnob,
                         &gateAtkKnob, &gateHoldKnob, &gateRelKnob, &gateGraph, &gateEnvelope };

        for (auto* c : gateControls)
            addChildComponent (c);
    }

    void layoutGate (juce::Rectangle<int> area)
    {
        auto r = area;
        auto unavailableRow = r.removeFromBottom (30);
        r.removeFromBottom (4);

        auto top = r.removeFromTop (80);
        const int n = 7;
        const int gap = 8;
        const int w = juce::jmax (1, (top.getWidth() - gap * (n - 1)) / n);
        juce::Component* cells[] = { &gateOnToggle, &gatePresetButton, &gateThrKnob, &gateRangeKnob,
                                     &gateAtkKnob, &gateHoldKnob, &gateRelKnob };

        for (int i = 0; i < n; ++i)
            cells[i]->setBounds (top.getX() + i * (w + gap), top.getY(), w, 80);

        r.removeFromTop (4);
        auto graphs = r;
        const int gw = (graphs.getWidth() - 8) / 2;
        gateGraph.setBounds (graphs.removeFromLeft (gw));
        graphs.removeFromLeft (8);
        gateEnvelope.setBounds (graphs);

        layoutUnavailable (gateUnavailable, unavailableRow);
    }

    // ---------------- COMP ----------------
    void setupComp()
    {
        compOnToggle.setup ("COMPRESSOR", MixerTheme::focus);
        compOnToggle.onToggle = [this] (bool on) { applyParam (pDynOn, on ? 1.0 : 0.0); };

        compAutoToggle.setup ("AUTO TIME", MixerTheme::amber);
        compAutoToggle.onToggle = [this] (bool on) { applyParam (pDynAuto, on ? 1.0 : 0.0); };

        compPresetButton.setStyle (MixerTheme::interactive, MixerTheme::focus, MixerTheme::textPrimary,
                                   MixerTheme::bg, MixerTheme::border, MixerTheme::focus);
        compPresetButton.setFontHeight (9.0f, true);
        compPresetButton.setButtonText ("PRESETS");
        compPresetButton.onClick = [this] { showCompPresets(); };
        addChildComponent (compPresetButton);

        auto db = [this] (InspectorKnob& k, int id, const juce::String& cap)
        {
            const auto& d = paramDef (id);
            k.setCaption (cap);
            k.setRange (d.lo, d.hi, juce::jmax (0.01, (d.hi - d.lo) / 200.0));
            k.setFormatter ([] (double v) { return InspectorMath::formatDb1 (v); });
            k.onValueChange = [this, id] (double v) { applyParam (id, v); };
        };

        db (compThrKnob, pDynThr, "THRESHOLD");

        compRatioKnob.setCaption ("RATIO");
        compRatioKnob.setRange (0.0, 11.0, 1.0);
        compRatioKnob.setFormatter ([] (double v)
        {
            static const char* ratios[] = { "1:1", "1.1:1", "1.3:1", "1.5:1", "2:1", "2.5:1",
                                            "3:1", "4:1", "5:1", "6:1", "8:1", "10:1" };
            return juce::String (ratios[juce::jlimit (0, 11, (int) std::round (v))]);
        });
        compRatioKnob.onValueChange = [this] (double v) { applyParam (pDynRatio, v); };

        compKneeKnob.setCaption ("KNEE");
        compKneeKnob.setRange (paramDef (pDynKnee).lo, paramDef (pDynKnee).hi, 0.1);
        compKneeKnob.setFormatter ([] (double v) { return juce::String (v, 1) + " dB"; });
        compKneeKnob.onValueChange = [this] (double v) { applyParam (pDynKnee, v); };

        compMixKnob.setCaption ("MIX");
        compMixKnob.setRange (paramDef (pDynMix).lo, paramDef (pDynMix).hi, 1.0);
        compMixKnob.setFormatter ([] (double v) { return juce::String (v, 0) + "%"; });
        compMixKnob.onValueChange = [this] (double v) { applyParam (pDynMix, v); };

        db (compMakeupKnob, pDynMgain, "MAKEUP");

        auto ms = [this] (InspectorKnob& k, int id, const juce::String& cap)
        {
            const auto& d = paramDef (id);
            k.setCaption (cap);
            k.setRange (d.lo, d.hi, juce::jmax (0.01, (d.hi - d.lo) / 200.0));
            k.setFormatter ([] (double v) { return InspectorMath::formatMs (v); });
            k.onValueChange = [this, id] (double v) { applyParam (id, v); };
        };

        ms (compAtkKnob, pDynAtk, "ATTACK");
        ms (compRelKnob, pDynRel, "RELEASE");

        compHoldKnob.setCaption ("HOLD");
        compHoldKnob.setRange (0.0, 2000.0, 1.0);
        compHoldKnob.setFormatter ([] (double v) { return InspectorMath::formatMs (v); });
        compHoldKnob.onValueChange = [this] (double v) { applyRaw ("dyn/hold", v); };

        compGraph.setKind (TransferGraph::Kind::Comp);
        compGraph.setTitle ("CURVA DE COMPRESSÃO");
        compGrGraph.setKind (TransferGraph::Kind::GainReduction);
        compGrGraph.setTitle ("GAIN ENVELOPE (GR estimado)");
        compEnvelope.setTitle ("ENVELOPE (entrada)");

        compControls = { &compOnToggle, &compPresetButton, &compAutoToggle, &compThrKnob, &compRatioKnob,
                         &compKneeKnob, &compMixKnob, &compMakeupKnob, &compAtkKnob, &compHoldKnob, &compRelKnob,
                         &compGraph, &compGrGraph, &compEnvelope };

        for (auto* c : compControls)
            addChildComponent (c);
    }

    void layoutComp (juce::Rectangle<int> area)
    {
        auto r = area;
        auto unavailableRow = r.removeFromBottom (30);
        r.removeFromBottom (4);

        auto top = r.removeFromTop (80);
        const int n = 8;
        const int gap = 6;
        const int w = juce::jmax (1, (top.getWidth() - gap * (n - 1)) / n);
        juce::Component* cells[] = { &compOnToggle, &compPresetButton, &compAutoToggle, &compThrKnob,
                                     &compRatioKnob, &compKneeKnob, &compMixKnob, &compMakeupKnob };

        for (int i = 0; i < n; ++i)
            cells[i]->setBounds (top.getX() + i * (w + gap), top.getY(), w, 80);

        r.removeFromTop (4);
        auto graphs = r;
        const int knobsW = juce::jmin (270, graphs.getWidth() / 4);
        const int gw = juce::jmax (80, (graphs.getWidth() - knobsW - 16) / 3);
        compGraph.setBounds (graphs.removeFromLeft (gw));
        graphs.removeFromLeft (8);
        compGrGraph.setBounds (graphs.removeFromLeft (gw));
        graphs.removeFromLeft (8);
        compEnvelope.setBounds (graphs.removeFromLeft (gw));
        graphs.removeFromLeft (8);
        auto knobArea = graphs;
        const int kw = juce::jmax (50, knobArea.getWidth() / 3);
        compAtkKnob.setBounds (knobArea.removeFromLeft (kw));
        compHoldKnob.setBounds (knobArea.removeFromLeft (kw));
        compRelKnob.setBounds (knobArea);

        layoutUnavailable (compUnavailable, unavailableRow);
    }

    // ---------------- EQ ----------------
    void setupEq()
    {
        eqOnToggle.setup ("EQ", MixerTheme::focus);
        eqOnToggle.onToggle = [this] (bool on) { applyParam (pEqOn, on ? 1.0 : 0.0); };
        addChildComponent (eqOnToggle);

        eqResetButton.setStyle (MixerTheme::interactive, MixerTheme::focus, MixerTheme::textPrimary,
                                MixerTheme::bg, MixerTheme::border, MixerTheme::focus);
        eqResetButton.setFontHeight (9.0f, true);
        eqResetButton.setButtonText ("RESET");
        eqResetButton.onClick = [this] { resetEq(); };
        addChildComponent (eqResetButton);

        eqRtaButton.setStyle (MixerTheme::interactive, MixerTheme::meterGreen, MixerTheme::textPrimary,
                              MixerTheme::bg, MixerTheme::border, MixerTheme::meterGreen);
        eqRtaButton.setFontHeight (9.0f, true);
        eqRtaButton.setButtonText ("RTA");
        eqRtaButton.setClickingTogglesState (true);
        eqRtaButton.onClick = [this]
        {
            rtaOn = eqRtaButton.getToggleState();

            if (! rtaOn)
                eqGraph.clearRta ();
        };
        addChildComponent (eqRtaButton);

        eqPresetButton.setStyle (MixerTheme::interactive, MixerTheme::focus, MixerTheme::textPrimary,
                                 MixerTheme::bg, MixerTheme::border, MixerTheme::focus);
        eqPresetButton.setFontHeight (9.0f, true);
        eqPresetButton.setButtonText ("PRESETS");
        eqPresetButton.onClick = [this] { showEqPresets(); };
        addChildComponent (eqPresetButton);

        // Seletor compacto PEQ | GEQ | TEQ do painel de EQ das SAÍDAS FÍSICAS
        // (alvo MASTER = Main LR; os Bus 1–6 são cobertos pela Etapa 1 do
        // AutoEQ). Sincronizado com autoEqModeStore(). A MR18 não expõe EQ de
        // saída por OSC confirmado — este seletor registra a escolha e o
        // AutoEQ usa fallback manual para aplicá-la (nenhum endereço inventado).
        outEqModeBox.addItemList ({ "PEQ", "GEQ", "TEQ" }, 1);
        outEqModeBox.setColour (juce::ComboBox::backgroundColourId, MixerTheme::well);
        outEqModeBox.setColour (juce::ComboBox::textColourId, MixerTheme::textPrimary);
        outEqModeBox.setColour (juce::ComboBox::outlineColourId, MixerTheme::borderSubtle);
        outEqModeBox.setColour (juce::ComboBox::arrowColourId, MixerTheme::textSecondary);
        outEqModeBox.setColour (juce::PopupMenu::backgroundColourId, MixerTheme::panel);
        outEqModeBox.setColour (juce::PopupMenu::textColourId, MixerTheme::textPrimary);
        outEqModeBox.setColour (juce::PopupMenu::highlightedBackgroundColourId, MixerTheme::focus.withAlpha (0.35f));
        outEqModeBox.setTooltip (juce::String::fromUTF8 (
            "Tipo de EQ da saída física (Main LR). Sincronizado com a Etapa 1 do AutoEQ "
            "(menu do app). A comutação não é exposta pela MR18 via OSC: use o fallback "
            "manual do AutoEQ para aplicar na mesa."));
        outEqModeBox.onChange = [this]
        {
            autoEqModeStore().setModeFor (-1, (AutoEqMode) (outEqModeBox.getSelectedId() - 1));
        };
        addChildComponent (outEqModeBox);

        outEqNoteLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);
        outEqNoteLabel.setFont (MixerTheme::monoFont (9.5f, false));
        outEqNoteLabel.setText (juce::String::fromUTF8 (
            "EQ de saída não exposto via OSC — correção via AutoEQ (fallback manual)"),
            juce::dontSendNotification);
        outEqNoteLabel.setJustificationType (juce::Justification::centredLeft);
        addChildComponent (outEqNoteLabel);

        eqGraph.onBandDragged = [this] (int band, double freq, double gain)
        {
            applyParam (eqParam (band, eqFreq), freq);
            applyParam (eqParam (band, eqGain), gain);
        };
        addChildComponent (eqGraph);

        lcSlider.setCaption ("LOW CUT");
        lcSlider.setRange (paramDef (pLcFreq).lo, paramDef (pLcFreq).hi, 1.0);
        lcSlider.setFormatter ([] (double v) { return InspectorMath::formatHz (v); });
        lcSlider.onValueChange = [this] (double v) { applyParam (pLcFreq, v); };
        addChildComponent (lcSlider);

        for (int b = 0; b < 4; ++b)
        {
            auto& box = eqTypeBox[(size_t) b];
            box.addItemList ({ "PEQ", "LShv", "HShv", "LPF", "HPF" }, 1);
            box.setColour (juce::ComboBox::backgroundColourId, MixerTheme::well);
            box.setColour (juce::ComboBox::textColourId, MixerTheme::textPrimary);
            box.setColour (juce::ComboBox::outlineColourId, MixerTheme::borderSubtle);
            box.setColour (juce::ComboBox::arrowColourId, MixerTheme::textSecondary);
            box.setColour (juce::PopupMenu::backgroundColourId, MixerTheme::panel);
            box.setColour (juce::PopupMenu::textColourId, MixerTheme::textPrimary);
            box.setColour (juce::PopupMenu::highlightedBackgroundColourId, MixerTheme::focus.withAlpha (0.35f));
            box.onChange = [this, b] { applyParam (eqParam (b, eqType), eqTypeBox[(size_t) b].getSelectedId() - 1.0); };
            addChildComponent (box);

            auto band = [this, b] (InspectorMiniSlider& s, int field, const juce::String& caption,
                                  std::function<juce::String (double)> fmt)
            {
                const auto& d = paramDef (eqParam (b, field));
                s.setCaption (caption);
                s.setRange (d.lo, d.hi, (d.hi - d.lo) / 200.0);
                s.setFormatter (std::move (fmt));
                s.onValueChange = [this, b, field] (double v) { applyParam (eqParam (b, field), v); };
                addChildComponent (s);
            };

            band (eqFreqSlider[(size_t) b], eqFreq, "FREQ", [] (double v) { return InspectorMath::formatHz (v); });
            band (eqGainSlider[(size_t) b], eqGain, "GAIN", [] (double v) { return InspectorMath::formatDb1 (v); });
            band (eqQSlider[(size_t) b], eqQ, "Q", [] (double v) { return juce::String (v, 2); });
        }
    }

    void layoutEq (juce::Rectangle<int> area)
    {
        auto r = area;
        auto unavailableRow = r.removeFromBottom (30);
        r.removeFromBottom (4);

        auto top = r.removeFromTop (22);
        const auto eqTopRow = top;   // linha original: recebe o seletor de saída (MASTER)

        // Seletor compacto PEQ | GEQ | TEQ da saída física (alvo MASTER = Main LR):
        // fica na mesma linha dos botões EQ/RESET, à esquerda.
        outEqModeBox.setBounds (eqTopRow.getX (), eqTopRow.getY (), 110, eqTopRow.getHeight ());
        outEqNoteLabel.setBounds (r.getX (), r.getY () + 2, juce::jmin (560, r.getWidth ()), 18);

        eqOnToggle.setBounds (top.removeFromLeft (60).reduced (0, 1));
        top.removeFromLeft (4);
        eqResetButton.setBounds (top.removeFromLeft (56).reduced (0, 1));
        top.removeFromLeft (4);
        eqRtaButton.setBounds (top.removeFromLeft (48).reduced (0, 1));
        top.removeFromLeft (4);
        eqPresetButton.setBounds (top.removeFromLeft (64).reduced (0, 1));
        top.removeFromLeft (8);
        lcSlider.setBounds (top.removeFromLeft (juce::jmin (260, top.getWidth())));

        r.removeFromTop (4);

        const int graphW = juce::jmax (200, r.getWidth() * 45 / 100);
        eqGraph.setBounds (r.removeFromLeft (graphW));
        r.removeFromLeft (8);

        const int rowH = juce::jmax (26, juce::jmin (38, r.getHeight() / 4));
        const int typeW = 70;
        const int gap = 6;
        const int bandLabelW = 44;
        const int sliderW = juce::jmax (1, (r.getWidth() - bandLabelW - typeW - gap * 3) / 3);

        for (int b = 0; b < 4; ++b)
        {
            auto row = r.removeFromTop (rowH);
            eqRowAreas[(size_t) b] = row.removeFromLeft (bandLabelW);
            eqTypeBox[(size_t) b].setBounds (row.removeFromLeft (typeW).reduced (0, 4));
            row.removeFromLeft (gap);
            eqFreqSlider[(size_t) b].setBounds (row.removeFromLeft (sliderW));
            row.removeFromLeft (gap);
            eqGainSlider[(size_t) b].setBounds (row.removeFromLeft (sliderW));
            row.removeFromLeft (gap);
            eqQSlider[(size_t) b].setBounds (row.removeFromLeft (sliderW));
        }

        layoutUnavailable (eqUnavailable, unavailableRow);
    }

    // ---------------- BUSES ----------------
    void setupBuses()
    {
        for (int i = 0; i < numSendColumns; ++i)
        {
            auto& col = sendColumns[(size_t) i];
            col.onLevelChange = [this, i] (float v) { osc.setChannelMonitorSendLevel (targetChannel(), i + 1, v); };
            col.onToggle = [this, i] (bool on) { osc.setChannelSendOn (targetChannel(), i + 1, on); };
            addChildComponent (col);
        }

        masterColumn.onLevelChange = [this] (float v) { osc.sendMainFader (v); osc.setMainFader (v); };
        masterColumn.onToggle = [this] (bool on) { osc.sendMainMute (! on); osc.setMainMuted (! on); };
        addChildComponent (masterColumn);

        for (int i = 0; i < 6; ++i)
        {
            auto& mute = busMuteButtons[(size_t) i];
            mute.setButtonText ("M");
            mute.setClickingTogglesState (true);
            mute.setStyle (MixerTheme::interactive, MixerTheme::danger, MixerTheme::textSecondary,
                           MixerTheme::bg, MixerTheme::borderSubtle, MixerTheme::danger);
            mute.setFontHeight (9.0f, true);
            mute.onClick = [this, i] { osc.setBusMuted (i, busMuteButtons[(size_t) i].getToggleState()); };
            addChildComponent (mute);

            auto& level = busLevels[(size_t) i];
            level.setCaption ("B" + juce::String (i + 1));
            level.setRange (0.0, 1.0, 0.001);
            level.setFormatter ([] (double v) { return MixerTheme::formatDb (MixerTheme::xairFaderToDb ((float) v)); });
            level.onValueChange = [this, i] (double v) { osc.setMonitorBusVolume (i + 1, (float) v); };
            addChildComponent (level);
        }
    }

    void layoutBuses (juce::Rectangle<int> area)
    {
        auto r = area;
        auto unavailableRow = r.removeFromBottom (30);
        r.removeFromBottom (4);
        layoutUnavailable (busUnavailable, unavailableRow);

        auto left = r.removeFromLeft (r.getWidth() * 6 / 10);
        r.removeFromLeft (8);
        auto right = r;

        if (masterTarget)
        {
            masterColumn.setBounds (left.removeFromLeft (juce::jmin (120, left.getWidth())));
        }
        else
        {
            const int gap = 8;
            const int w = juce::jmax (40, (left.getWidth() - gap * (numSendColumns - 1)) / numSendColumns);

            for (int i = 0; i < numSendColumns; ++i)
                sendColumns[(size_t) i].setBounds (left.getX() + i * (w + gap), left.getY(), w, left.getHeight());
        }

        const int rowH = juce::jmax (16, juce::jmin (26, right.getHeight() / 6));

        for (int i = 0; i < 6; ++i)
        {
            auto row = right.removeFromTop (rowH);
            busMuteButtons[(size_t) i].setBounds (row.removeFromRight (28).reduced (2, 1));
            busLevels[(size_t) i].setBounds (row);
        }
    }

    // ---------------- controles indisponíveis ----------------
    UnavailableItem* addUnavailable (std::vector<UnavailableItem*>& list, const juce::String& caption,
                                     const juce::String& text, const juce::String& tooltip = {})
    {
        auto* item = unavailableItems.add (new UnavailableItem());
        item->setCaption (caption);
        item->setText (text);
        item->setTooltip (tooltip.isNotEmpty() ? tooltip
                                              : juce::String::fromUTF8 ("Não exposto pela MR18 via OSC."));
        addChildComponent (item);
        list.push_back (item);
        return item;
    }

    void setupUnavailable()
    {
        const auto notExposed = juce::String::fromUTF8 ("Não exposto pela MR18 via OSC.");
        const auto noGr = juce::String::fromUTF8 ("A MR18 não envia redução de ganho por OSC.");

        addUnavailable (gateUnavailable, "MODE", "Gate", notExposed);
        addUnavailable (gateUnavailable, "KEY SRC", "Off", notExposed);
        addUnavailable (gateUnavailable, "SC FILTER", "Off", notExposed);
        addUnavailable (gateUnavailable, "SC TYPE", "Q", notExposed);
        addUnavailable (gateUnavailable, "SC FREQ", "-- Hz", notExposed);
        addUnavailable (gateUnavailable, "GR", "-- dB", noGr);

        addUnavailable (compUnavailable, "MODE", "Comp", notExposed);
        addUnavailable (compUnavailable, "DETECT", "Peak", notExposed);
        addUnavailable (compUnavailable, "SC FILTER", "Off", notExposed);
        addUnavailable (compUnavailable, "SC TYPE", "Q", notExposed);
        addUnavailable (compUnavailable, "SC FREQ", "-- Hz", notExposed);
        addUnavailable (compUnavailable, "GR", "-- dB", noGr);

        addUnavailable (eqUnavailable, "RTA SRC", "Pre", notExposed);
        addUnavailable (eqUnavailable, "SPEC", "Eq", notExposed);

        for (int b = 0; b < 4; ++b)
            addUnavailable (eqUnavailable, "BAND " + juce::String (b + 1), "ON", notExposed);

        addUnavailable (busUnavailable, "TAP DO ENVIO", "Pos-Fader", notExposed);
        addUnavailable (busUnavailable, "PRE-FADER", "Pre", notExposed);
        addUnavailable (busUnavailable, "PAN DO ENVIO", "--", notExposed);
    }

    void layoutUnavailable (const std::vector<UnavailableItem*>& items, juce::Rectangle<int> area)
    {
        if (items.empty())
            return;

        const int n = (int) items.size();
        const int gap = 6;
        const int w = juce::jmax (40, (area.getWidth() - gap * (n - 1)) / n);

        for (int i = 0; i < n; ++i)
            items[(size_t) i]->setBounds (area.getX() + i * (w + gap), area.getY(), w, area.getHeight());
    }

    // ---------------- visibilidade ----------------
    void setTabControlsVisible()
    {
        for (auto* c : preampControls) c->setVisible (activeTab == tabPreamp);
        for (auto* c : gateControls) c->setVisible (activeTab == tabGate);
        for (auto* c : compControls) c->setVisible (activeTab == tabComp);

        for (auto* c : gateUnavailable) c->setVisible (activeTab == tabGate);
        for (auto* c : compUnavailable) c->setVisible (activeTab == tabComp);
        for (auto* c : busUnavailable) c->setVisible (activeTab == tabBuses);

        // Alvo MASTER (saída física): só o seletor PEQ|GEQ|TEQ + nota; os
        // controles de 4 bandas valem apenas para canais de entrada.
        const bool eqForMaster = (activeTab == tabEq && masterTarget);
        const bool eqForChannel = (activeTab == tabEq && ! masterTarget);

        eqOnToggle.setVisible (eqForChannel);
        eqResetButton.setVisible (eqForChannel);
        eqRtaButton.setVisible (eqForChannel);
        eqPresetButton.setVisible (eqForChannel);
        eqGraph.setVisible (eqForChannel);
        lcSlider.setVisible (eqForChannel);
        outEqModeBox.setVisible (eqForMaster);
        outEqNoteLabel.setVisible (eqForMaster);

        for (auto* c : eqUnavailable) c->setVisible (eqForChannel);

        for (int b = 0; b < 4; ++b)
        {
            eqTypeBox[(size_t) b].setVisible (eqForChannel);
            eqFreqSlider[(size_t) b].setVisible (eqForChannel);
            eqGainSlider[(size_t) b].setVisible (eqForChannel);
            eqQSlider[(size_t) b].setVisible (eqForChannel);
        }

        for (int i = 0; i < numSendColumns; ++i)
            sendColumns[(size_t) i].setVisible (activeTab == tabBuses && ! masterTarget);

        masterColumn.setVisible (activeTab == tabBuses && masterTarget);

        for (int i = 0; i < 6; ++i)
        {
            busMuteButtons[(size_t) i].setVisible (activeTab == tabBuses);
            busLevels[(size_t) i].setVisible (activeTab == tabBuses);
        }
    }

    // ---------------- aplicação ----------------
    void applyParam (int id, double value)
    {
        if (masterTarget)
            return;

        const int ch = targetChannel();
        session[ch].p[(size_t) id] = value;
        osc.sendParam (ch, id, value);
        session.sendChangeMessage();
    }

    void applyRaw (const juce::String& tail, double value)
    {
        if (masterTarget)
            return;

        const int ch = targetChannel();

        if (tail == "preamp/trim")   session[ch].trimDb = (float) value;
        else if (tail == "dyn/hold") session[ch].dynHoldMs = (float) value;

        osc.sendRawChannelParam (ch, tail, (float) value);
        session.sendChangeMessage();
    }

    void refreshMaster()
    {
        masterColumn.setCaption ("MASTER", "L-R");
        masterColumn.setInfo (osc.getMainFader(), ! osc.isMainMuted());

        // Sincroniza o seletor PEQ|GEQ|TEQ com o store do AutoEQ (Main LR).
        outEqModeBox.setSelectedId ((int) autoEqModeStore().modeFor (-1) + 1,
                                    juce::dontSendNotification);

        refreshBusRows();
    }

    void refreshBusRows()
    {
        for (int i = 0; i < 6; ++i)
        {
            const auto name = osc.getMonitorBusName (i + 1);
            busLevels[(size_t) i].setCaption (name.isNotEmpty() ? name.substring (0, 3)
                                                                : ("B" + juce::String (i + 1)));
            busLevels[(size_t) i].setFromMixer (osc.getMonitorBusVolume (i + 1));

            if (! busMuteButtons[(size_t) i].isMouseButtonDown())
                busMuteButtons[(size_t) i].setToggleState (osc.getBusMuted (i), juce::dontSendNotification);
        }
    }

    // ---------------- presets ----------------
    void showGatePresets()
    {
        juce::PopupMenu menu;
        std::vector<juce::String> names;

        for (const auto& cat : GatePresets::getCategories())
        {
            juce::PopupMenu sub;
            for (const auto& n : GatePresets::getNamesForCategory (cat))
            {
                names.push_back (n);
                sub.addItem ((int) names.size(), n);
            }
            menu.addSubMenu (cat, sub);
        }

        showPresetMenu (menu, names, gatePresetButton, [this] (const juce::String& n) { applyGatePreset (n); });
    }

    void applyGatePreset (const juce::String& name)
    {
        const auto* preset = GatePresets::findByName (name);

        if (preset == nullptr || masterTarget)
            return;

        const int ch = targetChannel();
        const std::pair<int, double> values[] = {
            { pGateOn, preset->gateOn }, { pGateThr, preset->gateThr }, { pGateRange, preset->gateRange },
            { pGateAtk, preset->gateAtk }, { pGateHold, preset->gateHold }, { pGateRel, preset->gateRel } };

        for (auto& [id, v] : values)
        {
            session[ch].p[(size_t) id] = v;
            osc.sendParam (ch, id, v);
        }

        session.sendChangeMessage();
    }

    void showCompPresets()
    {
        juce::PopupMenu menu;
        std::vector<juce::String> names;

        for (const auto& cat : CompPresets::getCategories())
        {
            juce::PopupMenu sub;
            for (const auto& n : CompPresets::getNamesForCategory (cat))
            {
                names.push_back (n);
                sub.addItem ((int) names.size(), n);
            }
            menu.addSubMenu (cat, sub);
        }

        showPresetMenu (menu, names, compPresetButton, [this] (const juce::String& n) { applyCompPreset (n); });
    }

    void applyCompPreset (const juce::String& name)
    {
        const auto* preset = CompPresets::findByName (name);

        if (preset == nullptr || masterTarget)
            return;

        const int ch = targetChannel();
        const std::pair<int, double> values[] = {
            { pDynOn, preset->dynOn }, { pDynThr, preset->dynThr }, { pDynRatio, preset->dynRatio },
            { pDynKnee, preset->dynKnee }, { pDynMgain, preset->dynMgain }, { pDynAtk, preset->dynAtk },
            { pDynRel, preset->dynRel }, { pDynMix, preset->dynMix }, { pDynAuto, preset->dynAuto } };

        for (auto& [id, v] : values)
        {
            session[ch].p[(size_t) id] = v;
            osc.sendParam (ch, id, v);
        }

        session.sendChangeMessage();
    }

    void showEqPresets()
    {
        juce::PopupMenu menu;
        std::vector<juce::String> names;

        for (const auto& cat : EqPresets::getCategories())
        {
            juce::PopupMenu sub;
            for (const auto& n : EqPresets::getNamesForCategory (cat))
            {
                names.push_back (n);
                sub.addItem ((int) names.size(), n);
            }
            menu.addSubMenu (cat, sub);
        }

        showPresetMenu (menu, names, eqPresetButton, [this] (const juce::String& n) { applyEqPreset (n); });
    }

    void applyEqPreset (const juce::String& name)
    {
        const auto* preset = EqPresets::findByName (name);

        if (preset == nullptr || masterTarget)
            return;

        const int ch = targetChannel();

        for (int b = 0; b < 4; ++b)
        {
            const auto& band = preset->bands[b];
            const std::pair<int, double> values[] = {
                { eqParam (b, eqType), (double) band.type }, { eqParam (b, eqFreq), band.freq },
                { eqParam (b, eqGain), band.gain }, { eqParam (b, eqQ), band.q } };

            for (auto& [id, v] : values)
            {
                session[ch].p[(size_t) id] = v;
                osc.sendParam (ch, id, v);
            }
        }

        session.sendChangeMessage();
    }

    void resetEq()
    {
        if (masterTarget)
            return;

        static const double freqs[4] = { 100.0, 400.0, 2000.0, 8000.0 };
        const int ch = targetChannel();

        for (int b = 0; b < 4; ++b)
        {
            const std::pair<int, double> values[] = {
                { eqParam (b, eqType), 0.0 }, { eqParam (b, eqFreq), freqs[b] },
                { eqParam (b, eqGain), 0.0 }, { eqParam (b, eqQ), 2.0 } };

            for (auto& [id, v] : values)
            {
                session[ch].p[(size_t) id] = v;
                osc.sendParam (ch, id, v);
            }
        }

        session.sendChangeMessage();
    }

    // menu genérico de presets
    void showPresetMenu (juce::PopupMenu& menu, std::vector<juce::String> names,
                         juce::Component& targetComponent, std::function<void (const juce::String&)> apply)
    {
        juce::Component::SafePointer<ChannelInspectorView> safe (this);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&targetComponent),
                            [safe, names = std::move (names), apply = std::move (apply)] (int result)
                            {
                                if (safe == nullptr || result <= 0 || result > (int) names.size())
                                    return;

                                apply (names[(size_t) result - 1]);
                            });
    }

    // ---------------- timer / RTA ----------------
    void timerCallback() override
    {
        if (! isShowing())
            return;

        const int ch = targetChannel();
        const float levelDb = player.getInputLevelDb (ch);

        if (activeTab == tabGate)
        {
            gateGraph.setInputLevel (levelDb);
            gateEnvelope.push (levelDb);
        }
        else if (activeTab == tabComp)
        {
            compGraph.setInputLevel (levelDb);
            compGrGraph.setInputLevel (levelDb);
            compEnvelope.push (levelDb);
        }
        else if (activeTab == tabEq && rtaOn)
        {
            updateRta (ch);
        }
    }

    void updateRta (int ch)
    {
        constexpr int fftSize = 1024;
        std::array<float, fftSize> samples;
        player.copyRtaSamples (ch, samples.data(), fftSize);

        const double sr = player.getSampleRate() > 0.0 ? player.getSampleRate() : 48000.0;
        std::array<float, EqResponseGraph::numRtaBins> bins;

        for (int i = 0; i < EqResponseGraph::numRtaBins; ++i)
        {
            const double f = 20.0 * std::pow (1000.0, (double) i / (double) (EqResponseGraph::numRtaBins - 1));
            const double w = InspectorMath::twoPi * f / sr;
            const double coeff = 2.0 * std::cos (w);
            double s1 = 0.0, s2 = 0.0;
            double windowSum = 0.0;

            for (int n = 0; n < fftSize; ++n)
            {
                const double win = 0.5 - 0.5 * std::cos( InspectorMath::twoPi * n / (fftSize - 1));
                windowSum += win;
                const double s0 = samples[(size_t) n] * win + coeff * s1 - s2;
                s2 = s1;
                s1 = s0;
            }

            const double power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
            const double norm = juce::jmax (1.0, windowSum * windowSum * 0.25);
            const float db = (float) (10.0 * std::log10 (juce::jmax (1.0e-12, power / norm)));

            // suavização assimétrica (ataque rápido, release lento)
            const float prev = rtaSmooth[(size_t) i];
            const float coeffSmooth = db > prev ? 0.5f : 0.12f;
            rtaSmooth[(size_t) i] = prev + (db - prev) * coeffSmooth;
            bins[(size_t) i] = rtaSmooth[(size_t) i];
        }

        eqGraph.setRtaSpectrum (bins);
    }

private:
    Session& session;
    MR18Osc& osc;
    Player& player;

    int target = 0;
    bool masterTarget = false;
    int activeTab = tabPreamp;
    bool rtaOn = false;

    std::array<bool, numTabs> tabEnabled { true, true, true, true, true };
    std::array<juce::Rectangle<int>, numTabs> tabRects {};
    static constexpr const char* tabNames[numTabs] = { "PREAMP", "GATE", "COMP", "EQ", "BUSES" };
    juce::Rectangle<int> headerRight, contentArea;

    // PREAMP
    InspectorToggle srcToggle, phantomToggle, invertToggle, lcToggle;
    InspectorKnob gainKnob, trimKnob, lcFreqKnob;
    std::vector<juce::Component*> preampControls;

    // GATE
    InspectorToggle gateOnToggle;
    MixerButton gatePresetButton { "PRESETS" };
    InspectorKnob gateThrKnob, gateRangeKnob, gateAtkKnob, gateHoldKnob, gateRelKnob;
    TransferGraph gateGraph;
    EnvelopeGraph gateEnvelope;
    std::vector<juce::Component*> gateControls;

    // COMP
    InspectorToggle compOnToggle, compAutoToggle;
    MixerButton compPresetButton { "PRESETS" };
    InspectorKnob compThrKnob, compRatioKnob, compKneeKnob, compMixKnob, compMakeupKnob,
                  compAtkKnob, compHoldKnob, compRelKnob;
    TransferGraph compGraph, compGrGraph;
    EnvelopeGraph compEnvelope;
    std::vector<juce::Component*> compControls;

    // EQ
    InspectorToggle eqOnToggle;
    MixerButton eqResetButton { "RESET" }, eqRtaButton { "RTA" }, eqPresetButton { "PRESETS" };
    juce::ComboBox outEqModeBox;      // PEQ | GEQ | TEQ da saída física (MASTER)
    juce::Label outEqNoteLabel;       // nota: EQ de saída não exposto via OSC
    InspectorMiniSlider lcSlider;
    EqResponseGraph eqGraph;
    std::array<juce::ComboBox, 4> eqTypeBox;
    std::array<InspectorMiniSlider, 4> eqFreqSlider, eqGainSlider, eqQSlider;
    std::array<juce::Rectangle<int>, 4> eqRowAreas;
    std::array<float, EqResponseGraph::numRtaBins> rtaSmooth {};

    // BUSES
    std::array<SendColumn, numSendColumns> sendColumns;
    SendColumn masterColumn;
    std::array<MixerButton, 6> busMuteButtons;
    std::array<InspectorMiniSlider, 6> busLevels;

    // controles indisponíveis (visíveis, desabilitados, com tooltip)
    juce::OwnedArray<UnavailableItem> unavailableItems;
    std::vector<UnavailableItem*> gateUnavailable, compUnavailable, eqUnavailable, busUnavailable;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChannelInspectorView)
};
