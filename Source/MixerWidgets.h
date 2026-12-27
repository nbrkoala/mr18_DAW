#pragma once

#include "MixerTheme.h"
#include "Session.h"
#include "MR18Osc.h"
#include "Player.h"
#include "PluginScenes.h"

// ============================================================================
// Componentes reutilizáveis da aba MIXER.
// Toda a comunicação com o áudio passa por atomics do Player (medidores) e
// pelo Session/MR18Osc na thread de mensagens (S/M/ARM/faders/sends).
// ============================================================================

// ============================================================================
// Fader Flip / Sends-on-Faders: mapeamento PURO alvo -> OSC (testável sem GUI).
//
// Alvos: 0 = Main LR (faders normais do canal + /lr/mix/fader),
//        1..6 = Bus 1..6,  7..10 = FX 1..4.
//
// Endereços (confirmados no catálogo X-Air / xr18):
//  - envio do canal:  /ch/NN/mix/0S/level  com S = alvo
//                     (Bus N -> 01..06; FX N -> 07..10, "Sends 07-10 are the FX buses");
//  - fader do destino: Bus N -> /bus/N/mix/fader;  FX N -> /fxsend/N/mix/fader;
//  - mute do destino: Bus N -> /bus/N/mix/on;      FX N -> /fxsend/N/mix/on;
//  - apelidos:        /bus/N/config/name, /fxsend/N/config/name.
// ============================================================================
namespace FaderFlip
{
    constexpr int kMainLr     = 0;
    constexpr int kFirstBus   = 1;
    constexpr int kLastBus    = 6;
    constexpr int kFirstFx    = 7;
    constexpr int kLastFx     = 10;
    constexpr int kNumTargets = 11;   // Main LR + 6 Bus + 4 FX

    inline bool isValidTarget (int t) { return t >= kMainLr && t <= kLastFx; }
    inline bool isBus (int t) { return t >= kFirstBus && t <= kLastBus; }
    inline bool isFx  (int t) { return t >= kFirstFx && t <= kLastFx; }

    // Índice do send OSC (1..10) para o alvo; 0 = Main LR (fader do canal).
    // Coincide com MR18Osc::kMonitorTargets (targets 1..6 = Bus, 7..10 = FX).
    inline int oscSendIndex (int t)
    {
        return isValidTarget (t) ? t : 0;
    }

    // Rótulo base (sem apelido customizado da mesa).
    inline juce::String baseLabel (int t)
    {
        if (t == kMainLr) return juce::String::fromUTF8 ("Main LR");
        if (isBus (t))    return juce::String ("Bus ") + juce::String (t);
        if (isFx  (t))    return juce::String ("FX ") + juce::String (t - kFirstFx + 1);
        return {};
    }

    // Rótulo com apelido customizado (ex.: "Higor") quando existir; o Main LR
    // nunca usa apelido.
    inline juce::String labelWithAlias (int t, const juce::String& alias)
    {
        if (! isBus (t) && ! isFx (t))
            return baseLabel (t);

        const auto trimmed = alias.trim();
        return trimmed.isNotEmpty() ? trimmed : baseLabel (t);
    }

    // Escrita OSC confirmada por alvo (catálogo X-Air / MR18):
    //  - Main LR: /lr/mix/fader + /lr/mix/on;
    //  - Bus 1..6: /ch/NN/mix/01..06/level + /bus/N/mix/fader + /bus/N/mix/on;
    //  - FX 1..4:  /ch/NN/mix/07..10/level + /fxsend/N/mix/fader + /fxsend/N/mix/on.
    // Alvo sem escrita confirmada fica em modo local/referência: a UI mostra o
    // estado local e NENHUM OSC é enviado (nada de endereço inventado).
    inline bool hasConfirmedOscWrite (int t)
    {
        if (t == kMainLr)
            return true;

        return isBus (t) || isFx (t);
    }

    inline bool isLocalReference (int t)
    {
        return isValidTarget (t) && ! hasConfirmedOscWrite (t);
    }
}

// Botão com a paleta do briefing (4 px de raio, sem texto truncado).
class MixerButton : public juce::Button
{
public:
    explicit MixerButton (const juce::String& text = {}) : Button (text) {}

    std::function<void()> onRightClick;   // botão direito / ctrl+clique (sem disparar onClick)

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            if (onRightClick)
                onRightClick();

            return;
        }

        juce::Button::mouseDown (e);
    }

    void setStyle (juce::Colour offBgIn, juce::Colour onBgIn,
                   juce::Colour offTextIn, juce::Colour onTextIn,
                   juce::Colour offBorderIn = MixerTheme::border,
                   juce::Colour onBorderIn = MixerTheme::focus)
    {
        offBg = offBgIn; onBg = onBgIn; offText = offTextIn; onText = onTextIn;
        offBorder = offBorderIn; onBorder = onBorderIn;
        repaint();
    }

    void setFontHeight (float h, bool bold = true) { fontHeight = h; fontBold = bold; repaint(); }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        auto bgc = getToggleState() ? onBg : offBg;

        if (down)              bgc = bgc.darker (0.12f);
        else if (highlighted)  bgc = bgc.brighter (0.07f);

        g.setColour (bgc);
        g.fillRoundedRectangle (r, 4.0f);

        g.setColour (getToggleState() ? onBorder : offBorder);
        g.drawRoundedRectangle (r, 4.0f, 1.0f);

        g.setColour (getToggleState() ? onText : offText);
        g.setFont (MixerTheme::uiFont (fontHeight, fontBold));
        g.drawText (getButtonText(), getLocalBounds().reduced (2, 0),
                    juce::Justification::centred, false);   // nunca elide com "..."

        if (! isEnabled())
        {
            // aba/controle indisponível: escurece sem mudar o texto
            g.setColour (MixerTheme::bg.withAlpha (0.55f));
            g.fillRoundedRectangle (r, 4.0f);
        }
    }

private:
    juce::Colour offBg { MixerTheme::interactive }, onBg { MixerTheme::focus };
    juce::Colour offText { MixerTheme::textPrimary }, onText { MixerTheme::bg };
    juce::Colour offBorder { MixerTheme::border }, onBorder { MixerTheme::focus };
    float fontHeight = 12.0f;
    bool fontBold = true;
};

// ============================================================================
// Nome editável: clique simples seleciona; duplo clique renomeia.
// ============================================================================
class EditableNameField : public juce::Component,
                          public juce::SettableTooltipClient
{
public:
    std::function<void()> onSelect;
    std::function<void (const juce::String&)> onCommit;

    EditableNameField()
    {
        editor.setMultiLine (false);
        editor.setReturnKeyStartsNewLine (false);
        editor.setInputRestrictions (12);   // a mesa aceita nomes de até 12 caracteres
        editor.setJustification (juce::Justification::centred);
        editor.setFont (MixerTheme::uiFont (12.0f, true));
        editor.setColour (juce::TextEditor::backgroundColourId, MixerTheme::well);
        editor.setColour (juce::TextEditor::textColourId, MixerTheme::textPrimary);
        editor.setColour (juce::TextEditor::outlineColourId, MixerTheme::focus);
        editor.setColour (juce::TextEditor::focusedOutlineColourId, MixerTheme::focus);
        editor.setColour (juce::TextEditor::highlightColourId, MixerTheme::focus.withAlpha (0.35f));
        editor.setColour (juce::TextEditor::highlightedTextColourId, MixerTheme::textPrimary);
        editor.onReturnKey = [this] { commitEdit(); };
        editor.onFocusLost = [this] { commitEdit(); };
        editor.setVisible (false);
        addChildComponent (editor);
    }

    void setText (const juce::String& t)
    {
        if (editing || t == text)
            return;

        text = t;
        setTooltip (t);
        repaint();
    }

    juce::String getText() const { return text; }

    void setEditable (bool shouldBeEditable) { editable = shouldBeEditable; }

    void paint (juce::Graphics& g) override
    {
        if (editing)
            return;

        g.setColour (MixerTheme::textPrimary);
        g.setFont (MixerTheme::uiFont (12.0f, true));
        g.drawFittedText (text, getLocalBounds(), juce::Justification::centred, 1, 0.75f);
    }

    void resized() override { editor.setBounds (getLocalBounds()); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (editable && e.getNumberOfClicks() >= 2)
            startEdit();
        else if (onSelect)
            onSelect();
    }

private:
    void startEdit()
    {
        if (editing)
            return;

        editing = true;
        editor.setText (text, false);
        editor.setVisible (true);
        editor.grabKeyboardFocus();
        editor.selectAll();
        repaint();
    }

    void commitEdit()
    {
        if (! editing)
            return;

        editing = false;
        const auto newText = editor.getText().trim();
        editor.setVisible (false);

        if (newText.isNotEmpty() && newText != text)
        {
            text = newText;
            setTooltip (text);

            if (onCommit)
                onCommit (text);
        }

        repaint();
    }

    juce::String text;
    juce::TextEditor editor;
    bool editing = false;
    bool editable = true;
};

// ============================================================================
// Escala de dB (coluna de 22 px, fonte 9 px tabular).
// ============================================================================
class MeterScale : public juce::Component
{
public:
    void paint (juce::Graphics& g) override
    {
        static const float marks[] = { 6.0f, 0.0f, -6.0f, -18.0f, -24.0f, -36.0f, -48.0f };

        // O medidor reserva 10 px para o indicador de clip + 2 de folga no topo.
        const float top = 12.0f;
        const float h = juce::jmax (1.0f, (float) getHeight() - top);

        g.setFont (MixerTheme::monoFont (9.0f));
        g.setColour (MixerTheme::textTertiary);

        for (float db : marks)
        {
            const float y = top + h * (1.0f - MixerTheme::meterPosition (db));
            const auto label = db > 0.0f ? "+" + juce::String ((int) db) : juce::String ((int) db);

            g.drawText (label, juce::Rectangle<float> (0.0f, y - 5.0f, (float) getWidth() - 4.0f, 10.0f),
                        juce::Justification::centredRight, false);
            g.drawHorizontalLine (juce::roundToInt (y), (float) getWidth() - 3.0f, (float) getWidth());
        }
    }
};

// ============================================================================
// Medidor vertical (1 barra mono ou 2 barras L/R) com clip latch.
// ============================================================================
class LevelMeter : public juce::Component
{
public:
    explicit LevelMeter (int bars = 1)
    {
        setNumBars (bars);
        levelDb.fill (-90.0f);
        peakDb.fill (-90.0f);
    }

    int getNumBars() const { return numBars; }

    void setNumBars (int bars)
    {
        numBars = juce::jlimit (1, maxBars, bars);
        repaint();
    }

    void setLevels (const float* levelsDb, const float* peaksDb, int n)
    {
        bool needsRepaint = false;

        for (int i = 0; i < juce::jmin (n, numBars); ++i)
        {
            if (std::abs (levelsDb[i] - levelDb[(size_t) i]) > 0.15f
                || std::abs (peaksDb[i] - peakDb[(size_t) i]) > 0.25f)
                needsRepaint = true;

            levelDb[(size_t) i] = levelsDb[i];
            peakDb[(size_t) i] = peaksDb[i];

            if (peaksDb[i] >= 0.0f && ! clip[(size_t) i])
            {
                clip[(size_t) i] = true;
                needsRepaint = true;
            }
        }

        if (needsRepaint)
            repaint();
    }

    void clearClips()
    {
        for (auto& c : clip)
            c = false;

        repaint();
    }

    void mouseDown (const juce::MouseEvent&) override { clearClips(); }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();

        if (r.isEmpty())
            return;

        constexpr float gap = 2.0f;
        constexpr float clipH = 10.0f;
        const float barW = (r.getWidth() - gap * (float) (numBars - 1)) / (float) numBars;
        const float top = r.getY() + clipH + 2.0f;
        const float bottom = r.getBottom();
        const float h = bottom - top;

        if (h <= 1.0f)
            return;

        for (int b = 0; b < numBars; ++b)
        {
            juce::Rectangle<float> bar (r.getX() + (float) b * (barW + gap), top, barW, h);

            g.setColour (MixerTheme::well);
            g.fillRoundedRectangle (bar, 2.0f);

            juce::ColourGradient grad (MixerTheme::meterLow, bar.getCentreX(), bottom,
                                       MixerTheme::meterRed, bar.getCentreX(), top, false);
            grad.addColour (MixerTheme::meterPosition (-18.0f), MixerTheme::meterGreen);
            grad.addColour (MixerTheme::meterPosition (-6.0f), MixerTheme::meterYellow);
            grad.addColour (MixerTheme::meterPosition (0.0f), MixerTheme::meterOrange);

            const float levelY = bottom - MixerTheme::meterPosition (levelDb[(size_t) b]) * h;

            if (levelY < bottom - 1.0f)
            {
                juce::Graphics::ScopedSaveState saved (g);
                g.reduceClipRegion (bar.withTop (levelY).toNearestInt());
                g.setGradientFill (grad);
                g.fillRect (bar);
            }

            // marcador de pico
            if (peakDb[(size_t) b] > MixerTheme::meterFloorDb)
            {
                const float peakY = bottom - MixerTheme::meterPosition (peakDb[(size_t) b]) * h;
                g.setColour (MixerTheme::textPrimary.withAlpha (0.9f));
                g.drawHorizontalLine (juce::roundToInt (peakY), bar.getX(), bar.getRight());
            }

            g.setColour (MixerTheme::borderSubtle);
            g.drawRoundedRectangle (bar.reduced (0.5f), 2.0f, 1.0f);

            // indicador de clip (topo)
            juce::Rectangle<float> clipR (bar.getX(), r.getY(), barW, clipH - 2.0f);
            g.setColour (clip[(size_t) b] ? MixerTheme::danger : MixerTheme::well);
            g.fillRoundedRectangle (clipR, 2.0f);
            g.setColour (clip[(size_t) b] ? MixerTheme::danger.brighter (0.4f) : MixerTheme::borderSubtle);
            g.drawRoundedRectangle (clipR.reduced (0.5f), 2.0f, 1.0f);
        }
    }

private:
    static constexpr int maxBars = 2;
    int numBars = 1;
    std::array<float, maxBars> levelDb {};
    std::array<float, maxBars> peakDb {};
    std::array<bool, maxBars>  clip {};
};

// ============================================================================
// Fader vertical: trilha 4 px, thumb 22x12, duplo clique = 0.0 dB (0.75).
// A posição do thumb segue a escala em dB (mesma curva da mesa).
// ============================================================================
class FaderControl : public juce::Component
{
public:
    std::function<void (float)> onValueChange;

    void setValue (float v, bool notify = false)
    {
        v = juce::jlimit (0.0f, 1.0f, v);

        if (std::abs (v - value) < 0.0005f)
            return;

        value = v;
        repaint();

        if (notify && onValueChange)
            onValueChange (value);
    }

    float getValue() const { return value; }

    void setTrackColour (juce::Colour c) { accent = c; repaint(); }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();

        if (r.isEmpty())
            return;

        const float top = r.getY() + 6.0f;
        const float bottom = r.getBottom() - 6.0f;

        if (bottom <= top)
            return;

        const float trackX = r.getCentreX() - 2.0f;

        g.setColour (MixerTheme::well);
        g.fillRoundedRectangle (trackX, top, 4.0f, bottom - top, 2.0f);

        const float thumbY = yForValue (value, top, bottom);

        if (bottom - thumbY > 1.0f)
        {
            g.setColour (accent.withAlpha (0.85f));
            g.fillRoundedRectangle (trackX, thumbY, 4.0f, bottom - thumbY, 2.0f);
        }

        // marca de 0 dB
        const float unityY = yForValue (0.75f, top, bottom);
        g.setColour (MixerTheme::textTertiary);
        g.drawHorizontalLine (juce::roundToInt (unityY), trackX - 7.0f, trackX + 11.0f);

        // thumb 22x12
        juce::Rectangle<float> thumb (r.getCentreX() - 11.0f, thumbY - 6.0f, 22.0f, 12.0f);
        g.setColour (accent);
        g.fillRoundedRectangle (thumb, 2.5f);
        g.setColour (MixerTheme::textPrimary);
        g.drawRoundedRectangle (thumb.reduced (0.5f), 2.5f, 1.0f);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        setValue (valueForY (e.position.y), true);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        setValue (valueForY (e.position.y), true);
    }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        setValue (0.75f, true);   // 0.0 dB na escala X Air
    }

    // Reafirma o valor final ao soltar (cobre um último evento de arrasto perdido).
    void mouseUp (const juce::MouseEvent&) override
    {
        if (onValueChange)
            onValueChange (value);
    }

private:
    float yForValue (float v, float top, float bottom) const
    {
        const float db = MixerTheme::xairFaderToDb (v);
        return bottom - MixerTheme::meterPosition (db) * (bottom - top);
    }

    float valueForY (float y) const
    {
        auto r = getLocalBounds().toFloat();
        const float top = r.getY() + 6.0f;
        const float bottom = r.getBottom() - 6.0f;

        if (bottom <= top)
            return value;

        const float pos = juce::jlimit (0.0f, 1.0f, (bottom - y) / (bottom - top));
        return MixerTheme::dbToXairFader (MixerTheme::meterPosToDb (pos));
    }

    float value = 0.75f;
    juce::Colour accent { MixerTheme::focus };
};

// ============================================================================
// Pan / balanço horizontal compacto (0..1, 0.5 = centro).
// ============================================================================
class PanSlider : public juce::Component
{
public:
    std::function<void (float)> onValueChange;

    void setValue (float v, bool notify = false)
    {
        v = juce::jlimit (0.0f, 1.0f, v);

        if (std::abs (v - value) < 0.001f)
            return;

        value = v;
        repaint();

        if (notify && onValueChange)
            onValueChange (value);
    }

    float getValue() const { return value; }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        const float ty = r.getCentreY() - 1.0f;

        g.setColour (MixerTheme::well);
        g.fillRoundedRectangle (r.getX(), ty, r.getWidth(), 2.0f, 1.0f);

        g.setColour (MixerTheme::border);
        g.drawVerticalLine (juce::roundToInt (r.getCentreX()), r.getY() + 2.0f, r.getBottom() - 2.0f);

        const float x = r.getX() + value * r.getWidth();
        g.setColour (MixerTheme::focus);
        g.fillRoundedRectangle (x - 3.0f, r.getCentreY() - 4.0f, 6.0f, 8.0f, 2.0f);
    }

    void mouseDown (const juce::MouseEvent& e) override { setValue (valueForX (e.position.x), true); }
    void mouseDrag (const juce::MouseEvent& e) override { setValue (valueForX (e.position.x), true); }
    void mouseDoubleClick (const juce::MouseEvent&) override { setValue (0.5f, true); }

private:
    float valueForX (float x) const
    {
        return juce::jlimit (0.0f, 1.0f, x / juce::jmax (1.0f, (float) getWidth()));
    }

    float value = 0.5f;
};

// ============================================================================
// Linha de envio (SENDS / IEM): rótulo curto + slider + valor.
// ============================================================================
class SendRow : public juce::Component
{
public:
    std::function<void (float)> onValueChange;

    void setInfo (const juce::String& n, float v)
    {
        bool needs = false;

        if (n != name) { name = n; needs = true; }

        if (! dragging && std::abs (v - value) > 0.002f) { value = v; needs = true; }

        if (needs)
            repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        const auto labelW = juce::jmin (16.0f, r.getWidth() * 0.25f);
        const auto valueW = juce::jmin (18.0f, r.getWidth() * 0.26f);

        g.setFont (MixerTheme::uiFont (8.0f, true));
        g.setColour (MixerTheme::textSecondary);
        g.drawText (name.substring (0, 3), juce::Rectangle<float> (r.getX(), r.getY(), labelW, r.getHeight()),
                    juce::Justification::centredLeft, false);

        auto slider = juce::Rectangle<float> (r.getX() + labelW + 2.0f, r.getCentreY() - 2.0f,
                                             r.getWidth() - labelW - valueW - 4.0f, 4.0f);
        sliderArea = slider.expanded (0.0f, 4.0f);

        g.setColour (MixerTheme::well);
        g.fillRoundedRectangle (slider, 2.0f);
        g.setColour (MixerTheme::focus.withAlpha (0.85f));
        g.fillRoundedRectangle (slider.withWidth (slider.getWidth() * value), 2.0f);

        const float thumbX = slider.getX() + slider.getWidth() * value;
        g.setColour (MixerTheme::textPrimary);
        g.fillRoundedRectangle (thumbX - 1.5f, slider.getCentreY() - 5.0f, 3.0f, 10.0f, 1.5f);

        g.setFont (MixerTheme::monoFont (8.0f));
        g.setColour (MixerTheme::textTertiary);
        g.drawText (MixerTheme::formatDb (MixerTheme::xairFaderToDb (value)),
                    juce::Rectangle<float> (r.getRight() - valueW, r.getY(), valueW, r.getHeight()),
                    juce::Justification::centredRight, false);
    }

    void mouseDown (const juce::MouseEvent& e) override { dragging = true; setFromX (e.position.x); }
    void mouseDrag (const juce::MouseEvent& e) override { setFromX (e.position.x); }
    void mouseUp (const juce::MouseEvent&) override { dragging = false; }

private:
    void setFromX (float x)
    {
        if (sliderArea.getWidth() <= 0.0f)
            return;

        const float v = juce::jlimit (0.0f, 1.0f, (x - sliderArea.getX()) / sliderArea.getWidth());
        value = v;
        repaint();

        if (onValueChange)
            onValueChange (value);
    }

    juce::String name;
    float value = 0.0f;
    bool dragging = false;
    juce::Rectangle<float> sliderArea;
};

// ============================================================================
// Slot de plugin (21 px): indicador 8 px + nome + botão B.
// ============================================================================
class PluginSlotRow : public juce::Component,
                      public juce::SettableTooltipClient
{
public:
    std::function<void()> onClick, onRightClick, onBypassClick;

    void setSlotInfo (const juce::String& pluginName, bool occupied, bool bypassed,
                      int loadState /*0=Loading 1=Ready 2=Failed*/, bool enabled = true)
    {
        name = pluginName;
        has = occupied;
        bypass = bypassed;
        state = loadState;
        active = enabled;

        updateTooltip();
        repaint();
    }

    // Latência declarada do plugin neste slot (ms). 0 = sem badge.
    void setSlotLatency (double latencyMsIn)
    {
        if (std::abs (latencyMsIn - latencyMs) < 0.005)
            return;

        latencyMs = juce::jmax (0.0, latencyMsIn);
        updateTooltip();
        repaint();
    }

    void updateTooltip()
    {
        if (! has)
        {
            setTooltip ({});
            return;
        }

        juce::String tip = name;

        if (state == 1 && bypass)
            tip << juce::String::fromUTF8 (" (bypass)");

        if (latencyMs >= 0.005)
        {
            tip << " | +" << LatencyTools::formatMs (latencyMs) << " ms";

            if (latencyMs > LatencyTools::kPluginWarnMs)
                tip << juce::String::fromUTF8 (" — acima do alvo (")
                    << LatencyTools::formatMs (LatencyTools::kPluginWarnMs) << " ms)";
        }

        setTooltip (tip);
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.0f, 1.0f);

        g.setColour (isMouseOver() && active ? MixerTheme::interactive : MixerTheme::surface);
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (MixerTheme::borderSubtle);
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);

        auto dot = juce::Rectangle<float> (r.getX() + 4.0f, r.getCentreY() - 4.0f, 8.0f, 8.0f);
        juce::Colour dotColour = MixerTheme::ledOff;

        if (has && state == 1)      dotColour = bypass ? MixerTheme::ledOff : MixerTheme::ledOn;
        else if (has && state == 0) dotColour = MixerTheme::amber;
        else if (has && state == 2) dotColour = MixerTheme::danger;

        g.setColour (dotColour);
        g.fillEllipse (dot);

        auto textArea = r.withTrimmedLeft (16.0f).withTrimmedRight (18.0f);

        // Badge de latência do plugin (só quando o slot está pronto e declara latência).
        if (has && state == 1 && latencyMs >= 0.005 && textArea.getWidth() > 34.0f)
        {
            const bool over = latencyMs > LatencyTools::kPluginWarnMs;
            const juce::Font bf = MixerTheme::monoFont (8.0f, true);
            const juce::String badge = "+" + LatencyTools::formatMs (latencyMs) + "ms";
            const float bw = juce::jmin (textArea.getWidth() * 0.62f,
                                         juce::roundToInt (bf.getStringWidthFloat (badge)) + 3.0f);
            auto badgeArea = textArea.removeFromRight (bw);
            textArea.removeFromRight (2.0f);
            g.setColour (over ? MixerTheme::amber : MixerTheme::textTertiary);
            g.setFont (bf);
            g.drawFittedText (badge, badgeArea.toNearestInt(), juce::Justification::centredRight, 1, 0.7f);
        }

        g.setFont (MixerTheme::uiFont (10.0f));
        g.setColour (! active ? MixerTheme::textTertiary
                              : (has ? MixerTheme::textSecondary : MixerTheme::textTertiary));
        g.drawFittedText (has ? name : juce::String ("Empty"), textArea.toNearestInt(),
                          juce::Justification::centredLeft, 1, 0.7f);

        bArea = r.removeFromRight (15.0f).reduced (1.5f, 3.0f);
        g.setColour (has && bypass ? MixerTheme::interactive : MixerTheme::well);
        g.fillRoundedRectangle (bArea, 3.0f);
        g.setColour (! active ? MixerTheme::textTertiary
                              : (has && bypass ? MixerTheme::amber : MixerTheme::textTertiary));
        g.setFont (MixerTheme::uiFont (9.0f, true));
        g.drawText ("B", bArea.toNearestInt(), juce::Justification::centred, false);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! active)
            return;

        if (e.mods.isPopupMenu())
        {
            if (onRightClick) onRightClick();
            return;
        }

        if (bArea.contains (e.position) && has)
        {
            if (onBypassClick) onBypassClick();
            return;
        }

        if (onClick) onClick();
    }

private:
    juce::String name;
    bool has = false, bypass = false, active = true;
    int state = 1;
    double latencyMs = 0.0;
    juce::Rectangle<float> bArea;
};

// ============================================================================
// Bloco de 4 slots (96 px = 4 x 21 + 3 x 4).
// ============================================================================
class PluginSlotsBlock : public juce::Component
{
public:
    std::function<void (int slot)> onSlotClicked, onSlotRightClicked, onSlotBypass;

    PluginSlotsBlock()
    {
        for (int i = 0; i < 4; ++i)
        {
            rows[(size_t) i].onClick = [this, i] { if (onSlotClicked) onSlotClicked (i); };
            rows[(size_t) i].onRightClick = [this, i] { if (onSlotRightClicked) onSlotRightClicked (i); };
            rows[(size_t) i].onBypassClick = [this, i] { if (onSlotBypass) onSlotBypass (i); };
            addAndMakeVisible (rows[(size_t) i]);
        }
    }

    void setSlot (int i, const juce::String& name, bool occupied, bool bypass, int state, bool enabled = true)
    {
        if (juce::isPositiveAndBelow (i, 4))
            rows[(size_t) i].setSlotInfo (name, occupied, bypass, state, enabled);
    }

    void setSlotLatency (int i, double latencyMs)
    {
        if (juce::isPositiveAndBelow (i, 4))
            rows[(size_t) i].setSlotLatency (latencyMs);
    }

    void resized() override
    {
        auto r = getLocalBounds();

        for (int i = 0; i < 4; ++i)
        {
            rows[(size_t) i].setBounds (r.removeFromTop (MixerTheme::slotHeight));
            r.removeFromTop (MixerTheme::slotGap);
        }
    }

private:
    std::array<PluginSlotRow, 4> rows;
};

// ============================================================================
// Bloco SENDS / IEM (3 linhas de 18 px).
// ============================================================================
class SendsBlock : public juce::Component
{
public:
    std::function<void (int target, float value)> onSendChanged;

    SendsBlock()
    {
        for (int i = 0; i < MixerTheme::sendRowCount; ++i)
        {
            rows[(size_t) i].onValueChange = [this, i] (float v)
            {
                if (onSendChanged) onSendChanged (i + 1, v);
            };
            addAndMakeVisible (rows[(size_t) i]);
        }
    }

    void setSend (int i, const juce::String& name, float value)
    {
        if (juce::isPositiveAndBelow (i, MixerTheme::sendRowCount))
            rows[(size_t) i].setInfo (name, value);
    }

    void resized() override
    {
        auto r = getLocalBounds();

        for (int i = 0; i < MixerTheme::sendRowCount; ++i)
        {
            rows[(size_t) i].setBounds (r.removeFromTop (MixerTheme::sendRowHeight));

            if (i + 1 < MixerTheme::sendRowCount)
                r.removeFromTop (MixerTheme::sendRowGap);
        }
    }

private:
    std::array<SendRow, MixerTheme::sendRowCount> rows;
};

// ============================================================================
// Strip do mixer: Mono (82), Aux estéreo (104) ou Master (116).
// ============================================================================
class MixerStripView : public juce::Component
{
public:
    enum class Kind { Mono, Aux, Master };

    MixerStripView (Kind k, Session& s, MR18Osc& o, Player& p)
        : kind (k), session (s), osc (o), player (p)
    {
        meter.setNumBars (k == Kind::Mono ? 1 : 2);
        addAndMakeVisible (nameField);
        nameField.onSelect = [this] { if (onSelect) onSelect(); };
        nameField.onCommit = [this] (const juce::String& t) { if (onNameChanged) onNameChanged (t); };

        configureToggle (soloButton, MixerTheme::soloBg, MixerTheme::soloText, MixerTheme::soloBorder);
        configureToggle (muteButton, MixerTheme::muteBg, MixerTheme::muteText, MixerTheme::muteBorder);
        configureToggle (armButton,  MixerTheme::recBg,  MixerTheme::recText,  MixerTheme::recBorder);

        soloButton.onClick = [this] { if (onSoloChanged) onSoloChanged (soloButton.getToggleState()); };
        muteButton.onClick = [this] { if (onMuteChanged) onMuteChanged (muteButton.getToggleState()); };
        armButton.onClick  = [this] { if (onArmChanged)  onArmChanged (armButton.getToggleState()); };

        addAndMakeVisible (soloButton);
        addAndMakeVisible (muteButton);
        addAndMakeVisible (armButton);

        slots.onSlotClicked = [this] (int slot) { if (onSlotClicked) onSlotClicked (slot); };
        slots.onSlotRightClicked = [this] (int slot) { if (onSlotRightClicked) onSlotRightClicked (slot); };
        slots.onSlotBypass = [this] (int slot)
        {
            const int ch = channelIndex;
            if (ch < 0) return;
            const bool now = ! player.getPluginBypass (ch, slot);
            player.setPluginBypass (ch, slot, now);
            session.sendChangeMessage();
        };
        addAndMakeVisible (slots);

        if (kind != Kind::Master)
        {
            sends.onSendChanged = [this] (int target, float v)
            {
                if (kind == Kind::Aux)
                {
                    osc.setChannelMonitorSendLevel (16, target, v);
                    return;
                }

                osc.setChannelMonitorSendLevel (channelIndex, target, v);
            };
            addAndMakeVisible (sends);
        }

        addAndMakeVisible (scale);
        addAndMakeVisible (meter);
        addAndMakeVisible (fader);

        fader.onValueChange = [this] (float v)
        {
            if (kind == Kind::Master)
            {
                lastFaderChangeMs = juce::Time::getMillisecondCounter();

                // Fader Flip: o fader mestre controla o destino selecionado
                // (Bus N -> /bus/N/mix/fader; FX N -> /fxsend/N/mix/fader).
                // Alvo sem escrita OSC confirmada fica em local/referência.
                if (flipTarget > FaderFlip::kMainLr)
                {
                    if (FaderFlip::hasConfirmedOscWrite (flipTarget))
                        osc.setMonitorBusVolume (flipTarget, v);
                }
                else
                {
                    osc.sendMainFader (v);
                    osc.setMainFader (v);
                }

                updateFaderText();
                return;
            }

            const int ch = (kind == Kind::Aux) ? 16 : channelIndex;

            if (ch < 0) return;

            lastFaderChangeMs = juce::Time::getMillisecondCounter();

            // Fader Flip: os faders dos canais controlam os envios para o
            // destino selecionado (/ch/NN/mix/0S/level), não o fader do canal.
            // Alvo sem escrita OSC confirmada fica em local/referência.
            if (flipTarget > FaderFlip::kMainLr)
            {
                if (FaderFlip::hasConfirmedOscWrite (flipTarget))
                    osc.setChannelMonitorSendLevel (ch, flipTarget, v);

                updateFaderText();
                return;
            }

            session[ch].fader = v;
            osc.sendFader (ch, v);
            session.sendChangeMessage();
        };

        if (kind == Kind::Aux)
        {
            pan.onValueChange = [this] (float v)
            {
                session[16].pan = v;
                osc.sendPan (16, v);
                session.sendChangeMessage();
            };
            addAndMakeVisible (pan);
        }

        armButton.setVisible (kind != Kind::Master);

        if (kind == Kind::Master)
        {
            nameField.setEditable (false);
            nameField.setText ("MASTER");
            soloButton.setVisible (false);

            muteButton.onClick = [this]
            {
                const bool muted = muteButton.getToggleState();

                // Fader Flip: o M do mestre silencia o destino selecionado
                // (Bus N -> /bus/N/mix/on; FX N -> /fxsend/N/mix/on).
                if (flipTarget > FaderFlip::kMainLr)
                {
                    if (FaderFlip::hasConfirmedOscWrite (flipTarget))
                        osc.setMonitorTargetMuted (flipTarget, muted);

                    session.sendChangeMessage();
                }
                else
                {
                    osc.sendMainMute (muted);
                    osc.setMainMuted (muted);
                }
            };

            for (int i = 0; i < 4; ++i)
                slots.setSlot (i, {}, false, false, 1, false);
        }

        addMouseListener (this, true);   // clique em qualquer parte da faixa seleciona o canal
    }

    void setChannelIndex (int ch) { channelIndex = ch; }

    void setHeaderInfo (const juce::String& number, const juce::String& badge)
    {
        numberText = number;
        normalBadge = badge;
        badgeText = flipBadgeFor (badge);
        repaint();
    }

    // Fader Flip: 0 = Main LR (comportamento normal); 1..10 = os faders dos
    // canais mostram/controlam os envios para Bus 1..6 / FX 1..4.
    // alias = nome customizado da mesa (ex.: "Higor"); o mestre mostra o
    // apelido no campo de nome e o rótulo base no badge ("Bus 1").
    void setFaderFlipTarget (int t, const juce::String& alias = {})
    {
        if (! FaderFlip::isValidTarget (t))
            return;

        const auto label = FaderFlip::labelWithAlias (t, alias);

        if (flipTarget == t && flipLabel == label)
            return;

        flipTarget = t;
        flipLabel = label;
        badgeText = flipBadgeFor (normalBadge);

        if (kind == Kind::Master)
            nameField.setText (t == FaderFlip::kMainLr ? juce::String ("MASTER")
                                                       : label);

        repaint();
    }

    int getFaderFlipTarget() const { return flipTarget; }

    // Badge conforme o modo: no flip, canais mostram "SEND" e o mestre mostra
    // o alvo (ex.: "Bus 3", "FX 2") — destaque inequívoco do modo ativo.
    juce::String flipBadgeFor (const juce::String& normal) const
    {
        if (flipTarget == FaderFlip::kMainLr)
            return normal;

        return kind == Kind::Master ? FaderFlip::baseLabel (flipTarget)
                                    : juce::String::fromUTF8 ("SEND");
    }

    void setSelected (bool sel)
    {
        if (selected == sel) return;
        selected = sel;
        repaint();
    }

    void refresh()
    {
        if (kind == Kind::Master) refreshMaster();
        else if (kind == Kind::Aux) refreshChannel (16);
        else refreshChannel (channelIndex);
    }

    // Badge de latência por plugin (chamado no timer do Mixer; leitura de
    // getLatencySamples na message thread, sem tocar em fader/nome).
    void refreshSlotLatencies()
    {
        if (kind == Kind::Master)
            return;

        const int ch = kind == Kind::Aux ? 16 : channelIndex;

        if (! juce::isPositiveAndBelow (ch, kNumChannels))
            return;

        auto& c = session[ch];

        for (int i = 0; i < 4; ++i)
            slots.setSlotLatency (i, i < c.chain.size() ? player.pluginLatencyMs (ch, i) : 0.0);
    }

    // Valores em dB (nível e pico).
    void setMeterValues (float levelL, float peakL, float levelR, float peakR)
    {
        const float levels[] = { levelL, levelR };
        const float peaks[]  = { peakL, peakR };
        meter.setLevels (levels, peaks, meter.getNumBars());

        const auto pk = MixerTheme::formatPeakDbfs (juce::jmax (peakL, peakR));

        if (pk != pkText)
        {
            pkText = pk;
            repaint (pkArea);
        }
    }

    void setLufsValue (float lufs)
    {
        const auto text = MixerTheme::formatLufs (lufs);

        if (text == lufsText)
            return;

        lufsText = text;
        repaint (lufsArea);
    }

    std::function<void()> onSelect;
    std::function<void (int slot)> onSlotClicked, onSlotRightClicked;
    std::function<void (bool)> onSoloChanged, onMuteChanged, onArmChanged;
    std::function<void (float)> onFaderChanged;
    std::function<void (const juce::String&)> onNameChanged;

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (1.0f, 0.0f);
        g.setColour (selected ? MixerTheme::interactive : MixerTheme::surface);
        g.fillRoundedRectangle (b, 6.0f);
        g.setColour (selected ? MixerTheme::focus : MixerTheme::borderSubtle);
        g.drawRoundedRectangle (b.reduced (0.5f), 6.0f, 1.0f);

        // cabeçalho: número/título + badge
        g.setFont (MixerTheme::monoFont (10.0f, true));
        g.setColour (MixerTheme::textSecondary);
        g.drawText (numberText, numberArea, juce::Justification::centredLeft, false);

        g.setFont (MixerTheme::uiFont (9.0f, true));
        g.setColour (kind == Kind::Aux ? MixerTheme::focus : MixerTheme::textTertiary);
        g.drawText (badgeText, numberArea, juce::Justification::centredRight, false);

        // barra de cor do canal
        g.setColour (channelColour.withAlpha (0.85f));
        g.fillRoundedRectangle (colourBarArea.toFloat(), 2.0f);

        // rodapé numérico
        g.setFont (MixerTheme::monoFont (11.0f));
        g.setColour (MixerTheme::textNumeric);
        g.drawFittedText (dbText, dbArea, juce::Justification::centred, 1, 0.8f);

        g.setFont (MixerTheme::monoFont (10.0f));
        g.setColour (MixerTheme::textSecondary);
        g.drawFittedText (pkText, pkArea, juce::Justification::centred, 1, 0.75f);

        if (kind == Kind::Master)
        {
            g.setFont (MixerTheme::monoFont (10.0f));
            g.setColour (MixerTheme::focus);
            g.drawFittedText (lufsText, lufsArea, juce::Justification::centred, 1, 0.8f);
        }
        else if (kind == Kind::Mono)
        {
            auto badge = groupArea.toFloat().reduced (2.0f, 1.0f);
            g.setColour (MixerTheme::well);
            g.fillRoundedRectangle (badge, 3.0f);

            auto chip = badge.removeFromLeft (8.0f).reduced (1.0f, 2.0f);
            g.setColour (channelColour);
            g.fillRoundedRectangle (chip, 2.0f);

            g.setColour (MixerTheme::textTertiary);
            g.setFont (MixerTheme::uiFont (8.0f, true));
            g.drawText (srcText, badge, juce::Justification::centred, false);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (6);

        numberArea = r.removeFromTop (16);
        nameField.setBounds (r.removeFromTop (22));
        colourBarArea = r.removeFromTop (4);

        auto sm = r.removeFromTop (MixerTheme::stripSmHeight);
        auto smTop = sm.removeFromTop (20);
        sm.removeFromTop (4);
        auto smBottom = sm.removeFromTop (20);

        const int half = juce::jmax (1, (smTop.getWidth() - 4) / 2);
        soloButton.setBounds (smTop.removeFromLeft (half));
        smTop.removeFromLeft (4);
        muteButton.setBounds (smTop.removeFromLeft (half));
        armButton.setBounds (smBottom);

        r.removeFromTop (4);
        slots.setBounds (r.removeFromTop (MixerTheme::stripSlotsHeight));
        r.removeFromTop (4);

        if (kind != Kind::Master)
            sends.setBounds (r.removeFromTop (MixerTheme::stripSendsHeight));

        r.removeFromTop (4);

        auto footer = r.removeFromBottom (MixerTheme::stripFooterHeight);
        dbArea = footer.removeFromTop (13);
        pkArea = footer.removeFromTop (12);

        if (kind == Kind::Master)
        {
            lufsArea = footer.removeFromTop (12);
        }
        else if (kind == Kind::Aux)
        {
            auto panArea = footer.removeFromTop (12);
            pan.setBounds (panArea.reduced (2, 1));
        }
        else
        {
            groupArea = footer.removeFromTop (12);
        }

        auto meterArea = r;
        scale.setBounds (meterArea.removeFromLeft (MixerTheme::meterScaleWidth));
        meterArea.removeFromLeft (2);

        const int meterW = kind == Kind::Mono ? MixerTheme::monoMeterWidth
                           : kind == Kind::Aux ? MixerTheme::auxMeterWidth * 2 + 2
                                               : MixerTheme::masterMeterWidth * 2 + 2;
        meter.setBounds (meterArea.removeFromLeft (meterW));
        meterArea.removeFromLeft (2);
        fader.setBounds (meterArea);
    }

    void mouseDown (const juce::MouseEvent&) override
    {
        if (onSelect)
            onSelect();
    }

private:
    void configureToggle (MixerButton& b, juce::Colour onBg, juce::Colour onText, juce::Colour onBorder)
    {
        b.setClickingTogglesState (true);
        b.setStyle (MixerTheme::interactive, onBg, MixerTheme::textSecondary, onText,
                    MixerTheme::borderSubtle, onBorder);
        b.setFontHeight (10.0f, true);
    }

    void refreshChannel (int ch)
    {
        auto& c = session[ch];

        channelColour = xairColor (c.color);
        srcText = c.usb ? "USB" : "ANL";

        nameField.setText (c.name);
        soloButton.setToggleState (c.solo, juce::dontSendNotification);
        muteButton.setToggleState (c.muted, juce::dontSendNotification);

        bool armed = false;
        for (const auto& t : session.trackDefs)
            if (! t.isMetronome && ! t.isFolder && t.inputChannel == ch)
                armed = armed || t.armed;

        armButton.setToggleState (armed, juce::dontSendNotification);

        // Fader Flip: no modo de envios, o fader mostra/controla o nível de
        // envio para o destino selecionado (readback via fila do MR18Osc).
        const float shownFader = flipTarget > FaderFlip::kMainLr
                                   ? osc.getChannelMonitorSendLevel (ch, flipTarget)
                                   : c.fader;

        // Não sobrescreve o fader durante/logo após o gesto do usuário: o readback
        // da mesa pode chegar atrasado e fazia o controle voltar sozinho.
        if (! fader.isMouseButtonDown()
             && juce::Time::getMillisecondCounter() - lastFaderChangeMs > 500)
            fader.setValue (shownFader, false);

        fader.setTrackColour (flipTarget > FaderFlip::kMainLr ? MixerTheme::focus : channelColour);
        updateFaderText();

        for (int i = 0; i < 4; ++i)
        {
            const bool has = i < c.chain.size();
            slots.setSlot (i, has ? c.chain[i].name : juce::String(), has,
                           has ? player.getPluginBypass (ch, i) : false,
                           has ? (int) player.pluginSlotState (ch, i) : 1);
            slots.setSlotLatency (i, has ? player.pluginLatencyMs (ch, i) : 0.0);
        }

        for (int i = 0; i < MixerTheme::sendRowCount; ++i)
        {
            const auto name = osc.getMonitorBusName (i + 1);
            sends.setSend (i, name.isNotEmpty() ? name : ("B" + juce::String (i + 1)),
                           osc.getChannelMonitorSendLevel (ch, i + 1));
        }

        if (kind == Kind::Aux)
            pan.setValue (c.pan, false);

        repaint();
    }

    void refreshMaster()
    {
        // Fader Flip: o fader mestre reflete o destino selecionado (Bus/FX);
        // no Main LR, o fader principal (/lr/mix/fader).
        const float shownMaster = flipTarget > FaderFlip::kMainLr
                                    ? osc.getMonitorBusVolume (flipTarget)
                                    : osc.getMainFader();

        if (! fader.isMouseButtonDown()
             && juce::Time::getMillisecondCounter() - lastFaderChangeMs > 500)
            fader.setValue (shownMaster, false);

        fader.setTrackColour (MixerTheme::focus);

        muteButton.setToggleState (flipTarget > FaderFlip::kMainLr
                                     ? osc.getMonitorTargetMuted (flipTarget)
                                     : osc.isMainMuted(),
                                   juce::dontSendNotification);
        updateFaderText();
        repaint();
    }

    void updateFaderText()
    {
        dbText = MixerTheme::formatDb (MixerTheme::xairFaderToDb (fader.getValue())) + " dB";
        repaint (dbArea);
    }

public:
    static juce::Colour xairColor (int idx)
    {
        static const juce::uint32 cols[16] = {
            0xff888888, 0xffe03030, 0xff30e030, 0xffe0e030,
            0xff3080e0, 0xffe030e0, 0xff30e0e0, 0xffe0e0e0,
            0xffb02020, 0xff20b020, 0xffb0b020, 0xff2050b0,
            0xffb020b0, 0xff20b0b0, 0xffb0b0b0, 0xff404040
        };

        return idx >= 0 && idx < 16 ? juce::Colour (cols[idx]) : juce::Colour (0xff2C3442);
    }

    Kind getKind() const { return kind; }
    int getChannelIndex() const { return channelIndex; }

private:
    Kind kind;
    Session& session;
    MR18Osc& osc;
    Player& player;

    int channelIndex = -1;
    bool selected = false;
    juce::uint32 lastFaderChangeMs = 0;
    int flipTarget = FaderFlip::kMainLr;   // Fader Flip: 0 = Main LR; 1..10 = Bus/FX
    juce::String flipLabel;                // rótulo exibido no mestre (apelido ou base)

    EditableNameField nameField;
    MixerButton soloButton { "S" }, muteButton { "M" }, armButton { "REC ARM" };
    PluginSlotsBlock slots;
    SendsBlock sends;
    MeterScale scale;
    LevelMeter meter;
    FaderControl fader;
    PanSlider pan;

    juce::String numberText, badgeText = "MONO", normalBadge = "MONO", srcText = "ANL";
    juce::String dbText { "0.0 dB" }, pkText { "PK -inf dBFS" }, lufsText { "-inf LUFS" };
    juce::Colour channelColour { MixerTheme::border };

    juce::Rectangle<int> numberArea, colourBarArea, dbArea, pkArea, groupArea, lufsArea;
};

// ============================================================================
// Barra superior (48 px): abas, transporte, controles globais e cenas de plugins.
// (Exportar stems/Cakewalk/RPP segue no menu Arquivo → Exportação.)
// ============================================================================
class MixerTopBar : public juce::Component
{
public:
    std::function<void (int tab)> onTabSelected;
    std::function<void()> onPlay, onStop, onClearSolo, onMuteAll;
    std::function<void (bool)> onMonoChanged;
    std::function<void (int)> onSceneClicked, onSceneMenu;

    MixerTopBar()
    {
        setupButton (recTab, MixerTheme::panel, MixerTheme::interactive, MixerTheme::textSecondary,
                     MixerTheme::focus, MixerTheme::border, MixerTheme::focus);
        setupButton (mixerTab, MixerTheme::panel, MixerTheme::interactive, MixerTheme::textSecondary,
                     MixerTheme::focus, MixerTheme::border, MixerTheme::focus);

        recTab.onClick = [this] { if (onTabSelected) onTabSelected (0); };
        mixerTab.onClick = [this] { if (onTabSelected) onTabSelected (1); };

        for (auto* b : { &playButton, &stopButton, &clearSolo, &muteAll, &monoButton })
            setupButton (*b, MixerTheme::interactive, MixerTheme::focus, MixerTheme::textPrimary,
                         MixerTheme::bg, MixerTheme::border, MixerTheme::focus);

        for (int i = 0; i < kNumPluginScenes; ++i)
        {
            auto& b = sceneButtons[i];
            b.setFontHeight (11.0f, true);
            b.setClickingTogglesState (false);
            b.onClick = [this, i] { if (onSceneClicked) onSceneClicked (i); };
            b.onRightClick = [this, i] { if (onSceneMenu) onSceneMenu (i); };
            b.setTooltip (TRANS ("Cenas de plugins: clique direito para capturar, renomear ou aprender MIDI"));
        }

        playButton.setClickingTogglesState (false);
        stopButton.setClickingTogglesState (false);
        playButton.onClick = [this] { if (onPlay) onPlay(); };
        stopButton.onClick = [this] { if (onStop) onStop(); };
        clearSolo.onClick = [this] { if (onClearSolo) onClearSolo(); };
        muteAll.onClick = [this] { if (onMuteAll) onMuteAll(); };

        monoButton.setClickingTogglesState (true);
        monoButton.onClick = [this] { if (onMonoChanged) onMonoChanged (monoButton.getToggleState()); };

        playButton.setStyle (MixerTheme::interactive, MixerTheme::ledOn, MixerTheme::textPrimary,
                             MixerTheme::bg, MixerTheme::border, MixerTheme::ledOn);

        for (auto* b : { &recTab, &mixerTab, &playButton, &stopButton, &clearSolo, &muteAll, &monoButton })
            addAndMakeVisible (*b);

        for (auto& b : sceneButtons)
            addAndMakeVisible (b);
    }

    // Rótulo/tooltip/estado por botão (o MainComponent decide o texto conforme a cena).
    void setScene (int i, const juce::String& label, const juce::String& tooltip, bool filled)
    {
        if (! juce::isPositiveAndBelow (i, kNumPluginScenes))
            return;

        auto& b = sceneButtons[i];
        b.setButtonText (label);
        b.setTooltip (tooltip);
        b.setStyle (MixerTheme::interactive, MixerTheme::focus,
                    filled ? MixerTheme::textPrimary : MixerTheme::textSecondary,
                    MixerTheme::bg, MixerTheme::border, MixerTheme::focus);
    }

    // Piscada curta ao aplicar (clique ou gatilho MIDI): o estado "ligado" usa o acento.
    void flashScene (int i)
    {
        if (! juce::isPositiveAndBelow (i, kNumPluginScenes))
            return;

        sceneButtons[i].setToggleState (true, juce::dontSendNotification);

        juce::Component::SafePointer<MixerTopBar> safe (this);
        juce::Timer::callAfterDelay (180, [safe, i]
        {
            if (safe != nullptr)
                safe->sceneButtons[i].setToggleState (false, juce::dontSendNotification);
        });
    }

    void setActiveTab (int t)
    {
        recTab.setToggleState (t == 0, juce::dontSendNotification);
        mixerTab.setToggleState (t == 1, juce::dontSendNotification);
    }

    void setPlaying (bool playing)
    {
        if (playButton.getToggleState() != playing)
            playButton.setToggleState (playing, juce::dontSendNotification);
    }

    void setClock (double positionSec, double bpm)
    {
        const auto clock = MixerTheme::formatClock (positionSec);

        if (clock != clockText) { clockText = clock; repaint (clockArea); }

        const auto bpmStr = juce::String (bpm, 1) + " BPM";

        if (bpmStr != bpmText) { bpmText = bpmStr; repaint (bpmArea); }
    }

    void setConnectionStatus (bool online, const juce::String& name)
    {
        if (connectionOnline == online && connectionName == name)
            return;

        connectionOnline = online;
        connectionName = name;
        repaint (ledArea);
    }

    void setMonoState (bool on) { monoButton.setToggleState (on, juce::dontSendNotification); }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        g.setColour (MixerTheme::panel);
        g.fillRect (r);
        g.setColour (MixerTheme::border);
        g.drawHorizontalLine (r.getBottom() - 1, 0.0f, (float) r.getWidth());

        // caixas numéricas do transporte
        auto drawBox = [&] (juce::Rectangle<int> area, const juce::String& text)
        {
            g.setColour (MixerTheme::well);
            g.fillRoundedRectangle (area.toFloat(), 4.0f);
            g.setColour (MixerTheme::border);
            g.drawRoundedRectangle (area.toFloat().reduced (0.5f), 4.0f, 1.0f);
            g.setColour (MixerTheme::textNumeric);
            g.setFont (MixerTheme::monoFont (13.0f, true));
            g.drawText (text, area, juce::Justification::centred, false);
        };

        drawBox (bpmArea, bpmText);
        drawBox (clockArea, clockText);

        // LED de conexão + texto curto
        auto led = ledArea.toFloat();
        auto dot = juce::Rectangle<float> (led.getX(), led.getCentreY() - 4.0f, 8.0f, 8.0f);
        g.setColour (connectionOnline ? MixerTheme::ledOn : MixerTheme::danger);
        g.fillEllipse (dot);
        g.setColour (MixerTheme::textSecondary);
        g.setFont (MixerTheme::uiFont (10.0f));
        g.drawText (connectionOnline ? (connectionName.isNotEmpty() ? connectionName : juce::String ("MR18"))
                                     : juce::String ("Offline"),
                    led.withTrimmedLeft (12.0f), juce::Justification::centredLeft, false);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12, 0);
        auto row = r.withSizeKeepingCentre (r.getWidth(), MixerTheme::controlHeight);

        {
            // As abas têm altura própria (30 px) e não são comprimidas pelos controles vizinhos.
            auto tabRow = r.withSizeKeepingCentre (r.getWidth(), 30);
            recTab.setBounds (tabRow.removeFromLeft (85));
            tabRow.removeFromLeft (4);
            mixerTab.setBounds (tabRow.removeFromLeft (85));
            row.removeFromLeft (85 + 4 + 85);
        }
        row.removeFromLeft (12);

        playButton.setBounds (row.removeFromLeft (28));
        row.removeFromLeft (4);
        stopButton.setBounds (row.removeFromLeft (28));
        row.removeFromLeft (8);
        bpmArea = row.removeFromLeft (84);
        row.removeFromLeft (6);
        clockArea = row.removeFromLeft (82);
        row.removeFromLeft (12);

        clearSolo.setBounds (row.removeFromLeft (78));
        row.removeFromLeft (6);
        muteAll.setBounds (row.removeFromLeft (70));
        row.removeFromLeft (6);
        monoButton.setBounds (row.removeFromLeft (48));
        row.removeFromLeft (6);
        ledArea = row.removeFromLeft (90);

        // cenas de plugins à direita (antes: botões de exportação)
        auto right = getLocalBounds().reduced (12, 0).withSizeKeepingCentre (getWidth() - 24, MixerTheme::controlHeight);

        for (int i = kNumPluginScenes - 1; i >= 0; --i)
        {
            sceneButtons[i].setBounds (right.removeFromRight (96));
            right.removeFromRight (6);
        }
    }

private:
    static void setupButton (MixerButton& b, juce::Colour offBg, juce::Colour onBg,
                             juce::Colour offText, juce::Colour onText,
                             juce::Colour offBorder, juce::Colour onBorder)
    {
        b.setStyle (offBg, onBg, offText, onText, offBorder, onBorder);
        b.setFontHeight (11.0f, true);
    }

    MixerButton recTab { TRANS ("Gravação") }, mixerTab { TRANS ("Mixer") };
    MixerButton playButton { "PLAY" }, stopButton { "STOP" };
    MixerButton clearSolo { "Clear Solo" }, muteAll { "Mute All" }, monoButton { "MONO" };
    MixerButton sceneButtons[kNumPluginScenes];

    juce::String bpmText { "120.0 BPM" }, clockText { "00:00.00" }, connectionName;
    bool connectionOnline = false;
    juce::Rectangle<int> bpmArea, clockArea, ledArea;
};

// ============================================================================
// Fader Flip / Sends-on-Faders: seletor de alvo (Main LR, Bus 1..6, FX 1..4)
// com destaque inequívoco do modo ativo e retorno rápido para Main LR.
//
// - Apelidos customizados da mesa (ex.: "Higor", "Buda") entram via
//   setAliasProvider (MR18Osc::getMonitorBusName, targets 1..10);
// - Ao trocar o alvo, o MixerPanel pede readback na fila dedicada do
//   MR18Osc (requestFaderFlipReadback) — message thread, nunca a de áudio;
// - FX 1..4 têm escrita OSC confirmada no catálogo X-Air (/ch/NN/mix/07..10
//   e /fxsend/1..4); qualquer alvo sem escrita confirmada ficaria em modo
//   local/referência (aviso no rótulo de estado) — hoje não há esse caso.
// ============================================================================
class FaderFlipBar : public juce::Component
{
public:
    std::function<void (int)> onTargetSelected;   // 0 = Main LR; 1..10 = Bus/FX
    std::function<juce::String (int)> aliasFor;   // target 1..10 -> apelido da mesa

    FaderFlipBar()
    {
        for (int i = 0; i < FaderFlip::kNumTargets; ++i)
        {
            auto& b = buttons[(size_t) i];
            b.setClickingTogglesState (true);
            applyGroupStyle (b, i);
            b.setFontHeight (9.5f, true);
            b.setButtonText (FaderFlip::baseLabel (i));
            b.setTooltip (flipTooltip (i));
            b.onClick = [this, i] { if (onTargetSelected) onTargetSelected (i); };
            addAndMakeVisible (b);
        }

        buttons[(size_t) FaderFlip::kMainLr].setToggleState (true, juce::dontSendNotification);

        statusLabel.setFont (MixerTheme::monoFont (10.0f, false));
        statusLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);
        statusLabel.setJustificationType (juce::Justification::centredRight);
        statusLabel.setText (statusText (FaderFlip::kMainLr), juce::dontSendNotification);
        addAndMakeVisible (statusLabel);
    }

    // Sincroniza os toggles com o alvo ativo (chamado pelo MixerPanel). Os
    // botões são toggles independentes: o clique inverte o do alvo, então
    // ressincronizamos SEMPRE (comportamento de rádio — só o alvo ativo fica
    // aceso), inclusive ao reclicar o alvo já ativo.
    void setTarget (int t)
    {
        if (! FaderFlip::isValidTarget (t))
            return;

        activeTarget = t;

        for (int i = 0; i < FaderFlip::kNumTargets; ++i)
            buttons[(size_t) i].setToggleState (i == t, juce::dontSendNotification);

        statusLabel.setText (statusText (t), juce::dontSendNotification);
        statusLabel.setColour (juce::Label::textColourId,
                               t == FaderFlip::kMainLr ? MixerTheme::textSecondary : groupColour (t));
        repaint();
    }

    int getTarget() const { return activeTarget; }

    // Reposiciona os rótulos com os apelidos da mesa (chamado quando o
    // Session muda — nomes/faders chegam via OSC na message thread).
    void refreshLabels()
    {
        bool changed = false;

        for (int i = 0; i < FaderFlip::kNumTargets; ++i)
        {
            const auto label = displayLabel (i);

            if (label != buttons[(size_t) i].getButtonText())
            {
                buttons[(size_t) i].setButtonText (label);
                changed = true;
            }
        }

        // O texto de status à direita também acompanha o apelido do alvo ativo.
        statusLabel.setText (statusText (activeTarget), juce::dontSendNotification);

        if (changed)
        {
            resized();
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (MixerTheme::panel);
        g.setColour (MixerTheme::borderSubtle);
        g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12, 3);

        // Larguras base por grupo (Main LR 62, Bus 56, FX 48) e alargamento
        // pontual para apelidos longos (ex.: "Neuber", "Danilo") sem clipar.
        for (int i = 0; i < FaderFlip::kNumTargets; ++i)
        {
            const int w = widthForButton (i);
            buttons[(size_t) i].setBounds (r.removeFromLeft (w).withSizeKeepingCentre
                                           (w, getHeight() - 6));
            r.removeFromLeft (3);
        }

        r.removeFromLeft (8);
        statusArea = r;
        statusLabel.setBounds (statusArea);
    }

private:
    // Cores de grupo acompanham a mesa: Bus 1–6 = amarelo, FX 1–4 = azul,
    // Main LR = neutro (acento ciano quando ativo).
    static juce::Colour groupColour (int t)
    {
        return FaderFlip::isBus (t) ? juce::Colour (0xffFBBF24)   // amarelo (amber)
             : FaderFlip::isFx  (t) ? juce::Colour (0xff3B82F6)   // azul
                                    : MixerTheme::focus;          // Main LR (ciano)
    }

    // Aplica o estilo do grupo ao botão: inativo = fundo escuro tingido + borda/
    // texto na cor do grupo; ativo = preenchido na cor do grupo + texto de contraste.
    static void applyGroupStyle (MixerButton& b, int t)
    {
        if (FaderFlip::isBus (t))
        {
            const juce::Colour base { 0xffFBBF24 };   // amarelo
            b.setStyle (juce::Colour (0xff2C2510), base,        // offBg, onBg
                        base, MixerTheme::bg,                   // offText, onText
                        base, base);                            // offBorder, onBorder
        }
        else if (FaderFlip::isFx (t))
        {
            const juce::Colour base { 0xff3B82F6 };   // azul
            b.setStyle (juce::Colour (0xff10233D), base,        // offBg, onBg
                        juce::Colour (0xff93C5FD), MixerTheme::textPrimary,  // offText, onText
                        base, base);                            // offBorder, onBorder
        }
        else
        {
            b.setStyle (MixerTheme::interactive, MixerTheme::focus,
                        MixerTheme::textSecondary, MixerTheme::bg,
                        MixerTheme::borderSubtle, MixerTheme::focus);
        }
    }

    // Rótulo exibido no botão/status: apelido da mesa quando existir.
    juce::String displayLabel (int t) const
    {
        return aliasFor ? FaderFlip::labelWithAlias (t, aliasFor (t))
                        : FaderFlip::baseLabel (t);
    }

    // Largura do botão: base do grupo, alargada para caber o apelido (máx. 84).
    int widthForButton (int i) const
    {
        const int base = i == FaderFlip::kMainLr ? 62
                         : FaderFlip::isBus (i) ? 56
                                                : 48;
        const auto text = buttons[(size_t) i].getButtonText();
        const int needed = juce::roundToInt (MixerTheme::uiFont (9.5f, true).getStringWidthFloat (text)) + 14;
        return juce::jlimit (base, 84, juce::jmax (base, needed));
    }

    juce::String statusText (int t) const
    {
        if (t == FaderFlip::kMainLr)
            return juce::String::fromUTF8 ("Faders = mix principal (Main LR)");

        return juce::String::fromUTF8 ("Faders = envios para ") + displayLabel (t)
               + (FaderFlip::isLocalReference (t)
                      ? juce::String::fromUTF8 (" (local/referência — sem escrita OSC)")
                      : juce::String());
    }

    static juce::String flipTooltip (int i)
    {
        using namespace FaderFlip;

        if (i == kMainLr)
            return juce::String::fromUTF8 ("Faders dos canais = nível do canal (mix principal).");

        if (isBus (i))
            return juce::String::fromUTF8 ("Sends-on-faders: os faders dos canais controlam os envios para o Bus ")
                   + juce::String (i) + juce::String::fromUTF8 (" (/ch/NN/mix/0") + juce::String (i) + "/level).";

        return juce::String::fromUTF8 ("Sends-on-faders: os faders dos canais controlam os envios para o FX ")
               + juce::String (i - kFirstFx + 1) + juce::String::fromUTF8 (" (/ch/NN/mix/0")
               + juce::String (i) + "/level).";
    }

    std::array<MixerButton, FaderFlip::kNumTargets> buttons;
    juce::Label statusLabel;
    juce::Rectangle<int> statusArea;
    int activeTarget = FaderFlip::kMainLr;
};
