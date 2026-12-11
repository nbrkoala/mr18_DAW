#pragma once
#include <map>
#include <array>
#include <complex>
#include <functional>
#include <vector>

#include "Utf8Trans.h"
#include "Session.h"
#include "MR18Osc.h"

enum class Unit { Plain, dB, Hz, Ms, Ratio, Percent, Q };

inline String formatValue (Unit u, double v)
{
    switch (u)
    {
        case Unit::Plain:   return String (v, 1);
        case Unit::dB:      return String (v > 0.0 ? "+" : "") + String (v, 1) + " dB";
        case Unit::Hz:      return v >= 1000.0 ? String (v / 1000.0, 2) + " kHz" : String (roundToInt (v)) + " Hz";
        case Unit::Ms:      return v >= 1000.0 ? String (v / 1000.0, 2) + " s"
                                               : String (v, v < 10.0 ? 1 : 0) + " ms";
        case Unit::Ratio:
        {
            static const char* r[12] = { "1.1", "1.3", "1.5", "2", "2.5", "3", "4", "5", "7", "10", "20", "100" };
            return String (r[jlimit (0, 11, roundToInt (v))]) + ":1";
        }
        case Unit::Percent: return String (roundToInt (v)) + " %";
        case Unit::Q:       return String (v, 1);
        default:            return String (v, 1);
    }
}

//==============================================================================
// Botão giratório ligado a um parâmetro do canal selecionado.
class ParamKnob : public Component
{
public:
    ParamKnob (Session& s, MR18Osc& o, int id, const String& label, Unit u)
        : session (s), osc (&o), paramId (id)
    {
        const auto& d = paramDef (id);

        slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (Slider::TextBoxBelow, false, 66, 16);
        slider.setTextBoxIsEditable (false);
        slider.setRange (d.lo, d.hi, d.conv == Conv::Int ? 1.0 : 0.0);

        if (d.conv == Conv::Log || d.conv == Conv::QLog)
            slider.setSkewFactorFromMidPoint (std::sqrt (d.lo * d.hi));

        slider.setDoubleClickReturnValue (true, d.def);
        slider.textFromValueFunction = [u] (double v) { return formatValue (u, v); };
        slider.setValue (d.def, dontSendNotification);

        slider.onValueChange = [this]
        {
            const int ch = session.selected;
            session[ch].p[(size_t) paramId] = slider.getValue();
            osc->sendParam (ch, paramId, slider.getValue());
            session.sendChangeMessage();
        };

        title.setText (label, dontSendNotification);
        title.setJustificationType (Justification::centred);
        title.setFont (Font (12.0f));
        title.setColour (Label::textColourId, Colour (0xffd6e0e5));

        addAndMakeVisible (slider);
        addAndMakeVisible (title);
    }

    void refresh()
    {
        if (! slider.isMouseButtonDown())
            slider.setValue (session[session.selected].p[(size_t) paramId], dontSendNotification);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        title.setBounds (r.removeFromTop (16));
        slider.setBounds (r);
    }

private:
    Session& session;
    MR18Osc* osc;
    int paramId;
    Slider slider;
    Label title;
};

//==============================================================================
// Botão liga/desliga ligado a um parâmetro (0 ou 1).
class ParamToggle : public TextButton
{
public:
    std::function<void (bool)> onUserToggle;   // se definido, substitui o comportamento padrão

    ParamToggle (Session& s, MR18Osc& o, int id, const String& text, Colour onColour)
        : TextButton (text), session (s), osc (&o), paramId (id)
    {
        setClickingTogglesState (true);
        setColour (TextButton::buttonOnColourId, onColour);
        setColour (TextButton::buttonColourId, Colour (0xff252b31));
        setColour (TextButton::textColourOnId, Colours::white);
        setColour (TextButton::textColourOffId, Colour (0xffc8d2d8));

        onClick = [this]
        {
            const bool on = getToggleState();

            if (onUserToggle)
                onUserToggle (on);
            else
                apply (on);
        };
    }

    void apply (bool on)
    {
        const int ch = session.selected;
        session[ch].p[(size_t) paramId] = on ? 1.0 : 0.0;
        osc->sendParam (ch, paramId, on ? 1.0 : 0.0);
        session.sendChangeMessage();
    }

    void refresh()
    {
        setToggleState (session[session.selected].p[(size_t) paramId] > 0.5, dontSendNotification);
    }

private:
    Session& session;
    MR18Osc* osc;
    int paramId;
};

//==============================================================================
// Curva de transferência do gate: abaixo do threshold, o som cai pelo valor do range.
class GateGraph : public Component
{
public:
    explicit GateGraph (Session& s) : session (s) {}

    void paint (Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        g.setColour (Colour (0xff14181c));
        g.fillRoundedRectangle (b, 4.0f);

        const auto& p = session[session.selected].p;
        const bool on = p[pGateOn] > 0.5;
        const double thr = p[pGateThr], range = p[pGateRange];

        g.setColour (Colour (0xff3d4a51));
        for (int d = -60; d <= -20; d += 20)
        {
            const float x = b.getX() + (float) ((d + 80.0) / 80.0) * b.getWidth();
            g.drawVerticalLine (roundToInt (x), b.getY(), b.getBottom());
        }

        Path diagonal;
        diagonal.startNewSubPath (b.getX(), b.getBottom());
        diagonal.lineTo (b.getRight(), b.getY());
        g.setColour (Colour (0xff55646c));
        g.strokePath (diagonal, PathStrokeType (1.0f));

        Path curve;
        for (int i = 0; i <= 80; ++i)
        {
            const double in = -80.0 + i;
            double out = (on && in < thr) ? in - range : in;
            out = jmax (out, -80.0);
            const float x = b.getX() + (float) (i / 80.0) * b.getWidth();
            const float y = b.getBottom() - (float) ((out + 80.0) / 80.0) * b.getHeight();

            if (i == 0) curve.startNewSubPath (x, y);
            else        curve.lineTo (x, y);
        }

        g.setColour (on ? Colour (0xff1d9e75) : Colour (0xff55646c));
        g.strokePath (curve, PathStrokeType (2.5f));

        const float tx = b.getX() + (float) ((thr + 80.0) / 80.0) * b.getWidth();
        g.setColour (Colour (0xffef9f27));
        g.drawVerticalLine (roundToInt (tx), b.getY(), b.getBottom());
    }

private:
    Session& session;
};

//==============================================================================
// Curva de transferência do compressor: acima do threshold, o ratio segura o som.
class CompGraph : public Component
{
public:
    explicit CompGraph (Session& s) : session (s) {}

    void paint (Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        g.setColour (Colour (0xff14181c));
        g.fillRoundedRectangle (b, 4.0f);

        static const double ratios[12] = { 1.1, 1.3, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0, 7.0, 10.0, 20.0, 100.0 };

        const auto& p = session[session.selected].p;
        const bool on = p[pDynOn] > 0.5;
        const double thr = p[pDynThr];
        const double ratio = ratios[jlimit (0, 11, (int) std::lround (p[pDynRatio]))];

        const float tx = b.getX() + (float) ((thr + 60.0) / 60.0) * b.getWidth();

        if (on)
        {
            g.setColour (Colour (0x1fba7517));
            g.fillRect (tx, b.getY(), b.getRight() - tx, b.getHeight());
        }

        Path diagonal;
        diagonal.startNewSubPath (b.getX(), b.getBottom());
        diagonal.lineTo (b.getRight(), b.getY());
        g.setColour (Colour (0xff55646c));
        g.strokePath (diagonal, PathStrokeType (1.0f));

        Path curve;
        for (int i = 0; i <= 60; ++i)
        {
            const double in = -60.0 + i;
            double out = (on && in > thr) ? thr + (in - thr) / ratio : in;
            out = jmax (out, -60.0);
            const float x = b.getX() + (float) (i / 60.0) * b.getWidth();
            const float y = b.getBottom() - (float) ((out + 60.0) / 60.0) * b.getHeight();

            if (i == 0) curve.startNewSubPath (x, y);
            else        curve.lineTo (x, y);
        }

        g.setColour (on ? Colour (0xffba7517) : Colour (0xff55646c));
        g.strokePath (curve, PathStrokeType (2.5f));

        g.setColour (Colour (0xffef9f27));
        g.drawVerticalLine (roundToInt (tx), b.getY(), b.getBottom());
    }

private:
    Session& session;
};

//==============================================================================
// Resposta do equalizador. Arraste os pontos: horizontal = frequencia, vertical = ganho.
// Tambem desenha RTA (ao vivo) e espectro com pico (SPEC), em modo PRE ou POST EQ.
class EqGraph : public Component, private Timer
{
public:
    EqGraph (Session& s, MR18Osc& o) : session (s), osc (&o), channel (-1)
    {
        for (auto* b : { &rtaBtn, &specBtn, &preBtn })
        {
            b->setClickingTogglesState (true);
            b->setToggleState (true, dontSendNotification);
            b->setColour (TextButton::buttonOnColourId, Colour (0xff2e6f8e));
            b->setColour (TextButton::buttonColourId, Colour (0xff232b33));
            b->setColour (TextButton::textColourOffId, Colour (0xff9fb3c0));
            b->setColour (TextButton::textColourOnId, Colours::white);
            addAndMakeVisible (b);
        }

        rtaBtn.setButtonText (TRANS ("RTA"));
        specBtn.setButtonText (TRANS ("SPEC"));
        preBtn.setButtonText (TRANS ("PRE"));
        rtaBtn.onClick  = [this] { repaint(); };
        specBtn.onClick = [this] { repaint(); };
        preBtn.onClick  = [this] { peakDb.fill (-90.0f); repaint(); };

        rtaDb.fill (-90.0f);
        peakDb.fill (-90.0f);

        startTimerHz (30);
    }

    ~EqGraph() override { stopTimer(); }

    // Fonte de amostras PRE-EQ (ex.: buffer do Player). Sem fonte, so desenha o EQ.
    void setRtaSource (std::function<void (int, float*, int)> fn) { rtaSource = std::move (fn); }
    void setSampleRateSource (std::function<double()> fn) { sampleRateSource = std::move (fn); }

    void paint (Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        g.setColour (Colour (0xff14181c));
        g.fillRoundedRectangle (b, 4.0f);

        const int ch = effectiveChannel();
        if (ch < 0)
            return;

        const auto& p = session[ch].p;
        const bool on = p[pEqOn] > 0.5;

        g.setColour (Colour (0xff3d4a51));
        for (double f : { 100.0, 1000.0, 10000.0 })
            g.drawVerticalLine (roundToInt (xForFreq (f)), 0.0f, b.getHeight());

        g.drawHorizontalLine (roundToInt (yForGain (0.0)), 0.0f, b.getWidth());

        // RTA / espectro atras da curva de EQ.
        drawSpectrum (g, ! preBtn.getToggleState() && on);   // POST so com EQ ligado

        // Curva de EQ.
        Path curve;
        for (int x = 0; x <= getWidth(); x += 2)
        {
            double db = 0.0;

            if (on)
                for (int band = 0; band < 4; ++band)
                    db += bandGainDb (p, band, freqForX ((float) x));

            const float y = yForGain (jlimit (-18.0, 18.0, db));

            if (x == 0) curve.startNewSubPath ((float) x, y);
            else        curve.lineTo ((float) x, y);
        }

        g.setColour (on ? Colour (0xff4aa3d8) : Colour (0xff55646c));
        g.strokePath (curve, PathStrokeType (2.5f));

        if (on)
        {
            static const uint32 cols[4] = { 0xffd85a30, 0xffba7517, 0xff1d9e75, 0xff7f77dd };

            for (int band = 0; band < 4; ++band)
            {
                const float cx = xForFreq (p[(size_t) eqParam (band, eqFreq)]);
                const float cy = yForGain (p[(size_t) eqParam (band, eqGain)]);
                const bool hot = (dragging == band);
                g.setColour (Colour (cols[band]));
                g.fillEllipse (cx - (hot ? 10.0f : 8.0f), cy - (hot ? 10.0f : 8.0f),
                               hot ? 20.0f : 16.0f, hot ? 20.0f : 16.0f);
                g.setColour (hot ? Colours::white : Colours::black);
                g.setFont (Font (11.0f, Font::bold));
                g.drawText (String (band + 1), Rectangle<float> (cx - 8.0f, cy - 8.0f, 16.0f, 16.0f),
                            Justification::centred);
            }
        }
        else
        {
            g.setColour (Colours::white.withAlpha (0.35f));
            g.setFont (Font (13.0f));
            g.drawText ("EQ OFF", getLocalBounds(), Justification::centred);
        }
    }

    void resized() override
    {
        const int bw = 46, bh = 18, gap = 4;
        int x = getWidth() - 8 - (bw * 3 + gap * 2);
        int y = 6;
        rtaBtn.setBounds (x, y, bw, bh); x += bw + gap;
        specBtn.setBounds (x, y, bw, bh); x += bw + gap;
        preBtn.setBounds (x, y, bw, bh);
    }

    void mouseDown (const MouseEvent& e) override
    {
        dragging = -1;

        const int ch = effectiveChannel();
        if (ch < 0)
            return;

        const auto& p = session[ch].p;
        if (p[pEqOn] <= 0.5)   // pontos só existem quando o EQ está ligado
            return;

        double best = 26.0;

        for (int band = 0; band < 4; ++band)
        {
            const float dx = e.position.x - xForFreq (p[(size_t) eqParam (band, eqFreq)]);
            const float dy = e.position.y - yForGain (p[(size_t) eqParam (band, eqGain)]);
            const double dist = std::sqrt (dx * dx + dy * dy);

            if (dist < best)
            {
                best = dist;
                dragging = band;
            }
        }

        repaint();
    }

    void mouseDrag (const MouseEvent& e) override
    {
        const int ch = effectiveChannel();
        if (dragging < 0 || ch < 0)
            return;

        auto& p = session[ch].p;
        const double f = jlimit (20.0, 20000.0, freqForX (e.position.x));
        const double gainDb = jlimit (-15.0, 15.0, std::round (gainForY (e.position.y) * 2.0) / 2.0);

        p[(size_t) eqParam (dragging, eqFreq)] = f;
        p[(size_t) eqParam (dragging, eqGain)] = gainDb;
        osc->sendParam (ch, eqParam (dragging, eqFreq), f);
        osc->sendParam (ch, eqParam (dragging, eqGain), gainDb);
        session.sendChangeMessage();
        repaint();
    }

    void mouseUp (const MouseEvent&) override
    {
        dragging = -1;
        repaint();
    }

    void setChannel (int ch) { channel = ch; repaint(); }
    void setOsc (MR18Osc* o) { osc = o; }

private:
    static constexpr int kFftN = 2048;

    int effectiveChannel() const { return channel >= 0 ? channel : session.selected; }

    // Tipos: 0 = low cut, 1 = low shelf, 2 = PEQ, 3 = VEQ, 4 = high shelf, 5 = high cut
    static double bandGainDb (const std::array<double, kNumParams>& p, int band, double f)
    {
        const int type = (int) std::lround (p[(size_t) eqParam (band, eqType)]);
        const double f0 = p[(size_t) eqParam (band, eqFreq)];
        const double gainDb = p[(size_t) eqParam (band, eqGain)];
        const double q = p[(size_t) eqParam (band, eqQ)];
        const double decades = std::log10 (f / f0);

        switch (type)
        {
            case 0:  return f < f0 ? -12.0 * std::log2 (f0 / f) : 0.0;
            case 1:  return gainDb * 0.5 * (1.0 - std::tanh (decades * 3.0));
            case 4:  return gainDb * 0.5 * (1.0 + std::tanh (decades * 3.0));
            case 5:  return f > f0 ? -12.0 * std::log2 (f / f0) : 0.0;
            default:
            {
                const double s = 0.22 / std::sqrt (q);
                return gainDb * std::exp (-(decades * decades) / (2.0 * s * s));
            }
        }
    }

    float xForFreq (double f) const   { return (float) (std::log10 (f / 20.0) / 3.0) * (float) getWidth(); }
    double freqForX (float x) const   { return 20.0 * std::pow (10.0, 3.0 * (double) x / jmax (1, getWidth())); }
    float yForGain (double db) const  { return (float) getHeight() * 0.5f - (float) (db / 18.0) * ((float) getHeight() * 0.5f - 6.0f); }
    double gainForY (float y) const   { return ((double) getHeight() * 0.5 - (double) y) / ((double) getHeight() * 0.5 - 6.0) * 18.0; }

    static void fftInPlace (std::vector<std::complex<float>>& a)
    {
        const int n = (int) a.size();

        for (int i = 1, j = 0; i < n; ++i)
        {
            int bit = n >> 1;
            for (; j & bit; bit >>= 1)
                j ^= bit;
            j ^= bit;

            if (i < j)
                std::swap (a[(size_t) i], a[(size_t) j]);
        }

        for (int len = 2; len <= n; len <<= 1)
        {
            const float ang = -2.0f * MathConstants<float>::pi / (float) len;
            const std::complex<float> wlen (std::cos (ang), std::sin (ang));

            for (int i = 0; i < n; i += len)
            {
                std::complex<float> w (1.0f, 0.0f);

                for (int k = 0; k < len / 2; ++k)
                {
                    const std::complex<float> u = a[(size_t) (i + k)];
                    const std::complex<float> v = a[(size_t) (i + k + len / 2)] * w;
                    a[(size_t) (i + k)] = u + v;
                    a[(size_t) (i + k + len / 2)] = u - v;
                    w *= wlen;
                }
            }
        }
    }

    void computeSpectrum()
    {
        const double sr = sampleRateSource ? sampleRateSource() : 48000.0;
        const double safeSr = sr > 8000.0 ? sr : 48000.0;

        std::vector<std::complex<float>> buf ((size_t) kFftN);

        for (int i = 0; i < kFftN; ++i)
        {
            const float win = 0.5f * (1.0f - std::cos (2.0f * MathConstants<float>::pi * (float) i / (float) (kFftN - 1)));
            buf[(size_t) i] = std::complex<float> (fftInput[(size_t) i] * win, 0.0f);
        }

        fftInPlace (buf);

        // dB por bin
        std::array<float, kFftN / 2> rawDb {};
        for (int k = 0; k < kFftN / 2; ++k)
        {
            const float mag = std::abs (buf[(size_t) k]) * 4.0f / (float) kFftN;
            rawDb[(size_t) k] = 20.0f * std::log10 (jmax (1.0e-6f, mag));
        }

        // suavizacao em frequencia (media movel) + ataque/release temporal,
        // para o RTA nao ficar "quadrado" (escada de bins).
        for (int k = 0; k < kFftN / 2; ++k)
        {
            const int a = jmax (0, k - 2);
            const int b = jmin (kFftN / 2 - 1, k + 2);
            float avg = 0.0f;
            for (int j = a; j <= b; ++j)
                avg += rawDb[(size_t) j];
            avg /= (float) (b - a + 1);

            const float prev = rtaDb[(size_t) k];
            const float coeff = avg > prev ? 0.60f : 0.30f;
            const float sm = prev + (avg - prev) * coeff;
            rtaDb[(size_t) k] = sm;

            const float peakPrev = jmax (-90.0f, peakDb[(size_t) k] - 0.5f);
            peakDb[(size_t) k] = jmax (sm, peakPrev);
        }

        (void) safeSr;
    }

    void timerCallback() override
    {
        if (! rtaSource || ! isShowing())
            return;

        const int ch = effectiveChannel();
        if (ch < 0 || getWidth() < 8 || getHeight() < 8)
            return;

        rtaSource (ch, fftInput.data(), kFftN);
        computeSpectrum();
        repaint();
    }

    void drawSpectrum (Graphics& g, bool applyEq)
    {
        if ((! rtaBtn.getToggleState() && ! specBtn.getToggleState()) || ! rtaSource)
            return;

        const int w = getWidth(), h = getHeight();
        if (w < 8 || h < 8)
            return;

        const double sr = sampleRateSource ? sampleRateSource() : 48000.0;
        const double safeSr = sr > 8000.0 ? sr : 48000.0;
        const int ch = effectiveChannel();
        const auto* params = ch >= 0 ? &session[ch].p : nullptr;

        auto dbToY = [h] (float db)
        {
            const float t = (juce::jlimit (-72.0f, 6.0f, db) + 72.0f) / 78.0f;
            return (float) h * (1.0f - t);
        };

        auto buildPath = [&] (const std::array<float, kFftN / 2>& src)
        {
            Path path;
            bool started = false;

            for (int x = 0; x < w; ++x)
            {
                const double f = freqForX ((float) x);
                const double pos = f / (safeSr * 0.5) * (double) (kFftN / 2 - 1);
                const int b0 = jlimit (0, kFftN / 2 - 1, (int) std::floor (pos));
                const int b1 = jlimit (0, kFftN / 2 - 1, b0 + 1);
                const float frac = (float) (pos - (double) b0);

                // interpolacao linear entre bins: curva lisa em vez de degraus
                float db = src[(size_t) b0] + (src[(size_t) b1] - src[(size_t) b0]) * frac;

                if (applyEq && params != nullptr)
                    for (int band = 0; band < 4; ++band)
                        db += (float) bandGainDb (*params, band, f);

                const float y = dbToY (db);

                if (! started) { path.startNewSubPath ((float) x, y); started = true; }
                else           path.lineTo ((float) x, y);
            }

            return path;
        };

        if (specBtn.getToggleState())
        {
            const Path peak = buildPath (peakDb);
            Path filled (peak);
            filled.lineTo ((float) w, (float) h);
            filled.lineTo (0.0f, (float) h);
            filled.closeSubPath();
            g.setColour (Colour (0xffef9f27).withAlpha (0.10f));
            g.fillPath (filled);
            g.setColour (Colour (0xffef9f27).withAlpha (0.75f));
            g.strokePath (peak, PathStrokeType (1.4f, PathStrokeType::curved, PathStrokeType::rounded));
        }

        if (rtaBtn.getToggleState())
        {
            const Path live = buildPath (rtaDb);
            g.setColour (Colour (0xff35c4e8).withAlpha (0.18f));
            Path filled (live);
            filled.lineTo ((float) w, (float) h);
            filled.lineTo (0.0f, (float) h);
            filled.closeSubPath();
            g.fillPath (filled);
            g.setColour (Colour (0xff5fd8f5).withAlpha (0.9f));
            g.strokePath (live, PathStrokeType (1.8f, PathStrokeType::curved, PathStrokeType::rounded));
        }
    }

    Session& session;
    MR18Osc* osc;
    int channel = -1;
    int dragging = -1;

    std::function<void (int, float*, int)> rtaSource;
    std::function<double()> sampleRateSource;

    std::array<float, kFftN> fftInput {};
    std::array<float, kFftN / 2> rtaDb {};
    std::array<float, kFftN / 2> peakDb {};

    TextButton rtaBtn, specBtn, preBtn;
};

//==============================================================================
// Painel do canal selecionado, organizado como na tela de canal da MR18:
// pré-amplificador | gate | compressor | equalizador.
class ChannelPanel : public Component, private ChangeListener
{
public:
    std::function<void (int, int)> onPluginSlot;        // clique em slot vazio (adicionar)
    std::function<void (int, int)> onOpenPluginSlot;    // clique em slot ocupado (editor)
    std::function<bool (int, int)> onDeletePluginSlot;  // botão direito -> apagar
    std::function<bool (int, int, int, int)> onMovePluginSlot;   // drag-and-drop
    std::function<bool (int, int)> onTogglePluginBypass;  // bypass individual -> retorna novo estado
    std::function<bool (int, int)> getPluginBypass;       // bypass atual (menu/slots)
    std::function<int (int, int)> pluginSlotState;        // 0=Carregando 1=Pronto 2=Erro
    std::function<void (int)> onCopyChain;                // copiar cadeia do canal
    std::function<bool (int)> onPasteChain;               // colar cadeia neste canal
    std::function<bool()> canPasteChain;                  // há snapshot copiado?
    std::function<void (bool)> onBypassAllChanged;        // Bypass Geral (Pânico)

    ChannelPanel (Session& s, MR18Osc& o)
        : session (s), osc (&o), gateGraph (s), compGraph (s), eqGraph (s, o)
    {
        // Seleção do canal
        for (int i = 0; i < kNumChannels; ++i)
        {
            auto* b = chBtns.add (new TextButton (String (i + 1)));   // placeholder; substituído por nome
            b->setRadioGroupId (77);
            b->setClickingTogglesState (true);
            b->onClick = [this, i]
            {
                session.selected = i;
                session.sendChangeMessage();
            };
            addAndMakeVisible (b);
        }

        title.setFont (Font (16.0f));
        addAndMakeVisible (title);

        for (auto* l : { &hdrIn, &hdrGate, &hdrComp, &hdrEq, &hdrPlugins })
        {
            l->setFont (Font (15.0f, Font::bold));
            l->setColour (Label::textColourId, Colour (0xffffc540));
            addAndMakeVisible (l);
        }

        hdrIn.setText (juce::String::fromUTF8 ("Input / Preamp"), dontSendNotification);
        hdrGate.setText (TRANS ("Gate"), dontSendNotification);
        hdrComp.setText (TRANS ("Compressor"), dontSendNotification);
        hdrEq.setText (juce::String::fromUTF8 ("EQ"), dontSendNotification);
        hdrPlugins.setText (juce::String::fromUTF8 ("Plugins"), dontSendNotification);

        panicButton.setClickingTogglesState (true);
        panicButton.setTooltip (TRANS ("Desliga o processamento de TODOS os plugins em um clique"));
        panicButton.onClick = [this]
        {
            bypassAllOn = panicButton.getToggleState();

            if (onBypassAllChanged)
                onBypassAllChanged (bypassAllOn);
        };
        addAndMakeVisible (panicButton);

        const Colour green (0xff1f6b4f), red (0xffa33a2f);

        // Entrada
        kGain = makeKnob (pGain, TRANS ("Ganho"), Unit::dB);
        kLcF  = makeKnob (pLcFreq, TRANS ("Corte"), Unit::Hz);
        tPhantom = makeToggle (pPhantom, "+48 V", red);
        tInv = makeToggle (pInvert, TRANS ("Ø Inverter fase"), green);
        tLc  = makeToggle (pLcOn, TRANS ("Low cut"), green);

        // Gate
        tGate = makeToggle (pGateOn, TRANS ("Ligado"), green);
        kGThr   = makeKnob (pGateThr, "Threshold", Unit::dB);
        kGRange = makeKnob (pGateRange, "Range", Unit::dB);
        kGAtk   = makeKnob (pGateAtk, "Attack", Unit::Ms);
        kGHold  = makeKnob (pGateHold, "Hold", Unit::Ms);
        kGRel   = makeKnob (pGateRel, "Release", Unit::Ms);

        // Compressor
        tComp = makeToggle (pDynOn, TRANS ("Ligado"), green);
        kCThr   = makeKnob (pDynThr, "Threshold", Unit::dB);
        kCRatio = makeKnob (pDynRatio, "Ratio", Unit::Ratio);
        kCKnee  = makeKnob (pDynKnee, "Knee", Unit::Plain);
        kCMake  = makeKnob (pDynMgain, "Makeup", Unit::dB);
        kCAtk   = makeKnob (pDynAtk, "Attack", Unit::Ms);
        kCRel   = makeKnob (pDynRel, "Release", Unit::Ms);
        kCMix   = makeKnob (pDynMix, "Mix", Unit::Percent);

        // Equalizador
        tEq = makeToggle (pEqOn, TRANS ("Ligado"), green);

        static const char* typeNames[6] = { "LCut", "LShv", "PEQ", "VEQ", "HShv", "HCut" };

        for (int b = 0; b < 4; ++b)
        {
            for (int t = 0; t < 6; ++t)
                typeBox[b].addItem (typeNames[t], t + 1);

            typeBox[b].onChange = [this, b]
            {
                const int ch = session.selected;
                const int t = typeBox[b].getSelectedItemIndex();
                session[ch].p[(size_t) eqParam (b, eqType)] = t;
                osc->sendParam (ch, eqParam (b, eqType), t);
                session.sendChangeMessage();
            };
            addAndMakeVisible (typeBox[b]);

            kEq[b][0] = makeKnob (eqParam (b, eqFreq), "Freq", Unit::Hz);
            kEq[b][1] = makeKnob (eqParam (b, eqGain), TRANS ("Ganho"), Unit::dB);
            kEq[b][2] = makeKnob (eqParam (b, eqQ), "Q", Unit::Q);
        }

        addAndMakeVisible (gateGraph);
        addAndMakeVisible (compGraph);
        addAndMakeVisible (eqGraph);

        // Phantom só liga depois de uma confirmação
        tPhantom->onUserToggle = [this] (bool wantOn)
        {
            if (wantOn)
            {
                tPhantom->setToggleState (false, dontSendNotification);
                setConfirmVisible (true);
            }
            else
            {
                tPhantom->apply (false);
            }
        };

        confirmText.setText (TRANS ("Ligar +48 V neste canal? Pode danificar microfones de fita e outros equipamentos. Deixe o canal mudo ao ligar."),
                             dontSendNotification);
        confirmText.setFont (Font (12.0f));
        confirmText.setMinimumHorizontalScale (1.0f);
        addChildComponent (confirmText);

        confirmNo.onClick  = [this] { setConfirmVisible (false); };
        confirmYes.onClick = [this]
        {
            setConfirmVisible (false);
            tPhantom->setToggleState (true, dontSendNotification);
            tPhantom->apply (true);
        };
        addChildComponent (confirmNo);
        addChildComponent (confirmYes);

        lineNote.setFont (Font (11.0f));
        lineNote.setColour (Label::textColourId, Colours::grey);
        addChildComponent (lineNote);

        session.addChangeListener (this);
        refresh();
    }

    ~ChannelPanel() override { session.removeChangeListener (this); }

    void paint (Graphics& g) override
    {
        g.fillAll (Colour (0xff191e23));

        for (auto* sec : { &secPlugins, &secIn, &secGate, &secComp, &secEq })
        {
            if (sec->isEmpty())
                continue;

            g.setColour (Colour (0xff20262e));
            g.fillRoundedRectangle (sec->toFloat(), 6.0f);
            g.setColour (Colour (0xff2c353f));
            g.drawRoundedRectangle (sec->toFloat(), 6.0f, 1.0f);
        }

        if (pluginSlotDragging && dragTargetChannel >= 0 && dragTargetSlot >= 0)
        {
            auto it = pluginSlots.find (dragTargetChannel);

            if (it != pluginSlots.end())
            {
                g.setColour (Colour (0xffffc540));
                g.drawRect (it->second[(size_t) dragTargetSlot].getBounds().expanded (2), 2.0f);
            }
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);

        const int colW = 78;   // mesmo tamanho do bloco de nome
        auto head = r.removeFromTop (30);
        for (int i = 0; i < kNumChannels; ++i)
        {
            chBtns[i]->setBounds (head.removeFromLeft (colW).reduced (1));   // nome até 9 caracteres
            head.removeFromLeft (1);   // mesmo espaçamento dos slots
        }
        head.removeFromLeft (10);
        title.setBounds (head);

        // 5 espaços de plugin por canal, alinhados sob cada canal; +5 linhas; 
        // entrada/gate/compressor/EQ abaixo.
        auto slotArea = r.removeFromTop (24 + 5 * 22);   // título + 5 linhas
        secPlugins = slotArea;

        {
            auto hdrRow = slotArea.removeFromTop (24);
            panicButton.setBounds (hdrRow.removeFromRight (170).reduced (2, 2));
            hdrPlugins.setBounds (hdrRow.reduced (8, 0));
        }

        for (int i = 0; i < kNumChannels; ++i)
        {
            auto col = slotArea.removeFromLeft (colW);
            auto& arr = pluginSlots[i];
            for (size_t slot = 0; slot < 5; ++slot)
            {
                arr[slot].setOwnerAndSlot (this, i, (int) slot);
                arr[slot].setBounds (col.removeFromTop (22).reduced (1));   // 5 slots
                addAndMakeVisible (arr[slot]);
            }
            slotArea.removeFromLeft (1);   // alinhado com chBtns
        }
        r.removeFromTop (8);

        secIn   = r.removeFromLeft (200);  r.removeFromLeft (8);
        secGate = r.removeFromLeft (270);  r.removeFromLeft (8);
        secComp = r.removeFromLeft (300);  r.removeFromLeft (8);
        secEq   = r;

        // Entrada
        {
            auto c = secIn.reduced (8);
            hdrIn.setBounds (c.removeFromTop (24));
            kGain->setBounds (c.removeFromTop (100).removeFromLeft (100));
            c.removeFromTop (6);
            tPhantom->setBounds (c.removeFromTop (28));
            c.removeFromTop (4);
            confirmText.setBounds (c.removeFromTop (64));
            auto cf = c.removeFromTop (26);
            confirmNo.setBounds (cf.removeFromLeft (80));
            cf.removeFromLeft (6);
            confirmYes.setBounds (cf.removeFromLeft (100));
            c.removeFromTop (6);
            tInv->setBounds (c.removeFromTop (28));
            c.removeFromTop (6);
            tLc->setBounds (c.removeFromTop (28));
            c.removeFromTop (4);
            kLcF->setBounds (c.removeFromTop (100).removeFromLeft (100));
            lineNote.setBounds (secIn.reduced (8).removeFromBottom (30));
        }

        // Gate
        {
            auto c = secGate.reduced (8);
            auto h = c.removeFromTop (24);
            tGate->setBounds (h.removeFromRight (80));
            hdrGate.setBounds (h);
            gateGraph.setBounds (c.removeFromTop (150));
            c.removeFromTop (8);
            placeKnobs (c.removeFromTop (100), { kGThr, kGRange, kGAtk });
            placeKnobs (c.removeFromTop (100), { kGHold, kGRel });
        }

        // Compressor
        {
            auto c = secComp.reduced (8);
            auto h = c.removeFromTop (24);
            tComp->setBounds (h.removeFromRight (80));
            hdrComp.setBounds (h);
            compGraph.setBounds (c.removeFromTop (150));
            c.removeFromTop (8);
            placeKnobs (c.removeFromTop (100), { kCThr, kCRatio, kCKnee, kCMake });
            placeKnobs (c.removeFromTop (100), { kCAtk, kCRel, kCMix });
        }

        // Equalizador
        {
            auto c = secEq.reduced (8);
            auto h = c.removeFromTop (24);
            tEq->setBounds (h.removeFromRight (80));
            hdrEq.setBounds (h);
            eqGraph.setBounds (c.removeFromTop (150));
            c.removeFromTop (8);

            const int w = c.getWidth() / 4;

            for (int b = 0; b < 4; ++b)
            {
                auto col = c.removeFromLeft (w);
                typeBox[b].setBounds (col.removeFromTop (24).reduced (3, 0));
                col.removeFromTop (4);

                for (int k = 0; k < 3; ++k)
                    kEq[b][k]->setBounds (col.removeFromTop (88));
            }
        }
    }

private:
    ParamKnob* makeKnob (int id, const String& label, Unit u)
    {
        auto* k = knobs.add (new ParamKnob (session, *osc, id, label, u));
        addAndMakeVisible (k);
        return k;
    }

    ParamToggle* makeToggle (int id, const String& text, Colour onColour)
    {
        auto* t = toggles.add (new ParamToggle (session, *osc, id, text, onColour));
        addAndMakeVisible (t);
        return t;
    }

    static void placeKnobs (Rectangle<int> area, std::initializer_list<ParamKnob*> items)
    {
        const int w = jmin (96, area.getWidth() / (int) items.size());

        for (auto* k : items)
            k->setBounds (area.removeFromLeft (w));
    }

    void setConfirmVisible (bool v)
    {
        confirmText.setVisible (v);
        confirmYes.setVisible (v);
        confirmNo.setVisible (v);
    }

    bool pluginSlotAtPosition (Point<float> position, int& channel, int& slot) const
    {
        const Point<int> ip (roundToInt (position.x), roundToInt (position.y));

        for (const auto& entry : pluginSlots)
        {
            for (int s = 0; s < 5; ++s)
            {
                if (entry.second[(size_t) s].getBounds().expanded (1).contains (ip))
                {
                    channel = entry.first;
                    slot = s;
                    return true;
                }
            }
        }

        return false;
    }

    bool pluginSlotOccupied (int channel, int slot) const
    {
        return channel >= 0 && channel < kNumChannels && slot >= 0
            && slot < session[channel].chain.size();
    }

    void clearPluginSlotDrag()
    {
        dragSourceChannel = -1;
        dragSourceSlot = -1;
        dragTargetChannel = -1;
        dragTargetSlot = -1;
        pluginSlotDragging = false;
    }

    void showPluginSlotMenu (int channel, int slot, const MouseEvent& e)
    {
        juce::PopupMenu menu;

        const bool ready = pluginSlotState && pluginSlotState (channel, slot) == 1;
        const bool bypassed = getPluginBypass && getPluginBypass (channel, slot);

        menu.addItem (1, TRANS ("Abrir editor do plugin"), ready);
        menu.addSeparator();
        menu.addItem (3, TRANS ("Bypass do plugin"), true, bypassed);
        menu.addItem (2, TRANS ("Apagar plugin"));
        menu.addSeparator();
        menu.addItem (5, TRANS ("Copiar cadeia do canal"));
        menu.addItem (6, TRANS ("Colar cadeia neste canal"), canPasteChain && canPasteChain());

        juce::Component::SafePointer<ChannelPanel> safe (this);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (e.eventComponent),
                            [safe, channel, slot] (int result)
                            {
                                if (safe == nullptr)
                                    return;

                                if (result == 1)
                                {
                                    if (safe->onOpenPluginSlot)
                                        safe->onOpenPluginSlot (channel, slot);
                                    else if (safe->onPluginSlot)
                                        safe->onPluginSlot (channel, slot);
                                }
                                else if (result == 3)
                                {
                                    if (safe->onTogglePluginBypass)
                                        safe->onTogglePluginBypass (channel, slot);
                                }
                                else if (result == 2)
                                {
                                    if (safe->onDeletePluginSlot)
                                        safe->onDeletePluginSlot (channel, slot);

                                    safe->refresh();
                                }
                                else if (result == 5)
                                {
                                    if (safe->onCopyChain)
                                        safe->onCopyChain (channel);
                                }
                                else if (result == 6)
                                {
                                    if (safe->onPasteChain)
                                        safe->onPasteChain (channel);

                                    safe->refresh();
                                }

                                safe->repaint();
                            });
    }

    bool handlePluginSlotMouseDown (int channel, int slot, const MouseEvent& e, Point<float> localPosition)
    {
        clearPluginSlotDrag();
        pluginSlotPressConsumed = false;

        // Botão direito (ou Ctrl+clique no macOS): menu do slot.
        if (e.mods.isPopupMenu())
        {
            pluginSlotPressConsumed = true;

            if (pluginSlotOccupied (channel, slot))
            {
                session.selected = channel;
                session.sendChangeMessage();
                showPluginSlotMenu (channel, slot, e);
            }

            return true;
        }

        if (e.mods.isLeftButtonDown() && pluginSlotOccupied (channel, slot))
        {
            dragSourceChannel = channel;
            dragSourceSlot = slot;
            dragTargetChannel = channel;
            dragTargetSlot = slot;
            dragStartPosition = localPosition;
            pluginSlotDragging = false;
        }

        return false;
    }

    bool handlePluginSlotMouseDrag (int channel, int slot, Point<float> localPosition)
    {
        if (dragSourceChannel != channel || dragSourceSlot != slot)
            return false;

        if (! pluginSlotDragging)
        {
            if (dragStartPosition.getDistanceFrom (localPosition) <= 4.0f)
                return false;

            pluginSlotDragging = true;
        }

        pluginSlotAtPosition (localPosition, dragTargetChannel, dragTargetSlot);
        repaint();
        return true;
    }

    bool handlePluginSlotMouseUp (int channel, int slot, Point<float> localPosition)
    {
        if (pluginSlotPressConsumed)
        {
            pluginSlotPressConsumed = false;
            clearPluginSlotDrag();
            repaint();
            return true;
        }

        if (dragSourceChannel != channel || dragSourceSlot != slot)
            return false;

        if (! pluginSlotDragging)
        {
            clearPluginSlotDrag();
            return false;   // clique normal: o botão executa onClick
        }

        const int fromChannel = dragSourceChannel;
        const int fromSlot = dragSourceSlot;
        int toChannel = -1, toSlot = -1;
        const bool validTarget = pluginSlotAtPosition (localPosition, toChannel, toSlot);

        clearPluginSlotDrag();
        repaint();

        if (validTarget && (toChannel != fromChannel || toSlot != fromSlot) && onMovePluginSlot)
            onMovePluginSlot (fromChannel, fromSlot, toChannel, toSlot);

        refresh();
        return true;
    }

    void changeListenerCallback (ChangeBroadcaster*) override { refresh(); }

    void refresh()
    {
        auto& c = session[session.selected];

        title.setText (TRANS ("Canal") + " " + String (session.selected + 1) + " · " + c.name, dontSendNotification);
        panicButton.setToggleState (bypassAllOn, dontSendNotification);
        for (int i = 0; i < kNumChannels; ++i)
        {
            // na guia canal: nome (máx 9), não número
            const String nm = session[i].name.isNotEmpty() ? session[i].name.substring (0, 9) : (TRANS ("Canal") + " " + String (i + 1)).substring (0, 9);
            chBtns[i]->setButtonText (nm);
        }
        // 5 espaços de plugin por canal (todos os canais), nomes até 9, slot vazio "—". NÃO testado.
        for (int i = 0; i < kNumChannels; ++i)
        {
            if (pluginSlots.count (i) == 0) continue;   // layout populado em resized
            auto& chain = session[i].chain;
            for (int slot = 0; slot < 5; ++slot)
            {
                String pname = slot < chain.size() ? chain[slot].name.substring (0, 9) : juce::String::fromUTF8 ("—");
                String tip;

                if (slot < chain.size())
                {
                    const int st = pluginSlotState ? pluginSlotState (i, slot) : 1;
                    const bool bypassed = getPluginBypass && getPluginBypass (i, slot);
                    tip = chain[slot].name;

                    if (st == 0)
                    {
                        pname = chain[slot].name.substring (0, 6) + juce::String::fromUTF8 (" …");
                        tip += " — " + TRANS ("Carregando...");
                        pluginSlots[i][static_cast<size_t> (slot)].setColour (TextButton::buttonColourId, Colour (0xff6b5a2a));
                    }
                    else if (st == 2)
                    {
                        pname += " !";
                        tip += " — " + TRANS ("Erro ao carregar");
                        pluginSlots[i][static_cast<size_t> (slot)].setColour (TextButton::buttonColourId, Colour (0xff7a3128));
                    }
                    else
                    {
                        pluginSlots[i][static_cast<size_t> (slot)].setColour (TextButton::buttonColourId, Colour (0xff2c353f));
                    }

                    if (bypassed)
                    {
                        pname += " (bypass)";
                        tip += " — " + TRANS ("bypass");
                    }
                }
                else
                {
                    pluginSlots[i][static_cast<size_t> (slot)].setColour (TextButton::buttonColourId, Colour (0xff2c353f));
                }

                pluginSlots[i][static_cast<size_t> (slot)].setButtonText (pname);
                pluginSlots[i][static_cast<size_t> (slot)].setTooltip (tip);
                pluginSlots[i][static_cast<size_t> (slot)].setToggleState (slot < (int) chain.size(), dontSendNotification);
                pluginSlots[i][static_cast<size_t> (slot)].onClick = [this, i, slot]
                {
                    session.selected = i;
                    session.sendChangeMessage();

                    const bool occupied = slot < session[i].chain.size();

                    if (occupied && onOpenPluginSlot)
                        onOpenPluginSlot (i, slot);
                    else if (onPluginSlot)
                        onPluginSlot (i, slot);
                };
            }
        }
        chBtns[session.selected]->setToggleState (true, dontSendNotification);

        for (auto* k : knobs)   k->refresh();
        for (auto* t : toggles) t->refresh();

        for (int b = 0; b < 4; ++b)
            typeBox[b].setSelectedItemIndex (jlimit (0, 5, (int) std::lround (c.p[(size_t) eqParam (b, eqType)])),
                                             dontSendNotification);

        // Canais 17 e 18 são Aux; ÚNICO canal estéreo da mesa; sem ganho de mic +48 V
        const bool line = session.selected >= 16;
        kGain->setEnabled (! line);
        tPhantom->setEnabled (! line);
        lineNote.setVisible (line);
        lineNote.setText (TRANS ("Line 17/18 (Aux estéreo, um canal): sem ganho de microfone nem +48 V."), dontSendNotification);   // fisicamente marcado Line 17/18

        if (line)
            setConfirmVisible (false);

        gateGraph.repaint();
        compGraph.repaint();
        eqGraph.repaint();
    }

    // Botão de slot com drag-and-drop interno (reordena sem recarregar o plugin).
    class PluginSlotButton final : public TextButton
    {
    public:
        PluginSlotButton() = default;

        void setOwnerAndSlot (ChannelPanel* newOwner, int newChannel, int newSlot)
        {
            owner = newOwner;
            channel = newChannel;
            pluginSlot = newSlot;
        }

        void mouseDown (const MouseEvent& e) override
        {
            if (owner == nullptr || ! owner->handlePluginSlotMouseDown (channel, pluginSlot, e, localPosition (e)))
                TextButton::mouseDown (e);
        }

        void mouseDrag (const MouseEvent& e) override
        {
            if (owner == nullptr || ! owner->handlePluginSlotMouseDrag (channel, pluginSlot, localPosition (e)))
                TextButton::mouseDrag (e);
        }

        void mouseUp (const MouseEvent& e) override
        {
            if (owner != nullptr && owner->handlePluginSlotMouseUp (channel, pluginSlot, localPosition (e)))
            {
                setState (buttonNormal);
                return;
            }

            TextButton::mouseUp (e);
        }

    private:
        Point<float> localPosition (const MouseEvent& e) const
        {
            return e.position + getBounds().getPosition().toFloat();
        }

        ChannelPanel* owner = nullptr;
        int channel = -1;
        int pluginSlot = -1;
    };

    Session& session;
    MR18Osc* osc;

    OwnedArray<TextButton> chBtns;
    TextButton panicButton { TRANS ("Bypass Geral") };
    bool bypassAllOn = false;   // espelha Player::bypassAll (botão é a única porta)
    std::map<int, std::array<PluginSlotButton, 5>> pluginSlots;   // 5 slots/canal
    int dragSourceChannel = -1, dragSourceSlot = -1;
    int dragTargetChannel = -1, dragTargetSlot = -1;
    Point<float> dragStartPosition;
    bool pluginSlotDragging = false;
    bool pluginSlotPressConsumed = false;
    OwnedArray<ParamKnob> knobs;
    OwnedArray<ParamToggle> toggles;

    Label title, hdrIn, hdrGate, hdrComp, hdrEq, hdrPlugins, confirmText, lineNote;
    TextButton confirmYes { TRANS ("Ligar +48 V") }, confirmNo { TRANS ("Cancelar") };

    ParamKnob *kGain = nullptr, *kLcF = nullptr,
              *kGThr = nullptr, *kGRange = nullptr, *kGAtk = nullptr, *kGHold = nullptr, *kGRel = nullptr,
              *kCThr = nullptr, *kCRatio = nullptr, *kCKnee = nullptr, *kCMake = nullptr,
              *kCAtk = nullptr, *kCRel = nullptr, *kCMix = nullptr;
    ParamKnob* kEq[4][3] = {};
    ParamToggle *tPhantom = nullptr, *tInv = nullptr, *tLc = nullptr,
                *tGate = nullptr, *tComp = nullptr, *tEq = nullptr;
    ComboBox typeBox[4];

    GateGraph gateGraph;
    CompGraph compGraph;
    EqGraph eqGraph;

    Rectangle<int> secPlugins, secIn, secGate, secComp, secEq;
};
