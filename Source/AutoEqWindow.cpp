#include "AutoEqWindow.h"

#include <cmath>
#include <memory>

namespace
{
    // Gráfico do AutoEQ:
    //  - Spectrum (Etapas 2/3): enviado (ruído rosa de referência) x captado
    //    pelo microfone, em dBFS (-90..0), 1/3 de oitava, eixo X log 20..20k;
    //  - Correction (Etapa 4 / resultado): Antes (erro relativo captado x
    //    referência), Correção aplicada e Depois (estimada) em dB (-18..+18).
    //
    // Fluidez: os juce::Path das curvas são recalculados FORA do paint() (em
    // setSpectrum/setCorrection/resized) com double buffering (grava no buffer
    // de trás e troca o front); paint() só desenha grade, eixos e strokes dos
    // paths já prontos — sem alocar paths a cada repaint.
    class AutoEqGraphComponent : public juce::Component
    {
    public:
        enum class Mode { Spectrum, Correction };

        void setSpectrum (const std::array<float, 31>& sent, const std::array<float, 31>& captured)
        {
            mode_ = Mode::Spectrum;
            a_ = sent;
            b_ = captured;
            c_.fill (0.0f);
            hasData_ = true;
            rebuildPaths();
            repaint();
        }

        void setCorrection (const std::array<float, 31>& beforeError,
                            const std::array<float, 31>& correction,
                            const std::array<float, 31>& afterError)
        {
            mode_ = Mode::Correction;
            a_ = beforeError;
            b_ = correction;
            c_ = afterError;
            hasData_ = true;
            rebuildPaths();
            repaint();
        }

        // Destaque imediato do lado A/B ativo na Etapa 4 (A = Original/Antes,
        // B = Corrigido/Depois): desenha um selo no gráfico ao alternar.
        void setAbActive (AutoEqABSide side)
        {
            abActive_ = true;
            abSide_ = side;
            repaint();
        }

        void resized() override { rebuildPaths(); }

        void paint (juce::Graphics& g) override
        {
            auto full = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (juce::Colour (0xff20262c));
            g.fillRoundedRectangle (full, 6.0f);
            g.setColour (juce::Colour (0xff3a444d));
            g.drawRoundedRectangle (full, 6.0f, 1.0f);

            if (! hasData_)
            {
                g.setColour (juce::Colour (0xff94A3B8));
                g.setFont (juce::Font (12.0f));
                g.drawText (juce::String::fromUTF8 ("Aguardando sinal/medição..."),
                            getLocalBounds(), juce::Justification::centred);
                return;
            }

            const float left = 46.0f, right = (float) getWidth() - 12.0f;
            const float top = 30.0f, bottom = (float) getHeight() - 22.0f;
            const float minDb = (mode_ == Mode::Spectrum) ? -90.0f : -18.0f;
            const float maxDb = (mode_ == Mode::Spectrum) ? 0.0f : 18.0f;

            // Grade vertical (frequências) e horizontal (dB).
            g.setColour (juce::Colour (0xff2c343b));
            for (int b : { 0, 5, 10, 15, 20, 25, 30 })
                g.drawVerticalLine ((int) xFor (kGeqFreqs[b], left, right), top, bottom);

            for (int i = 0; i <= 4; ++i)
            {
                const float y = top + (bottom - top) * (float) i / 4.0f;
                g.drawHorizontalLine ((int) y, left, right);
            }

            // Linha de zero em destaque no modo correção.
            if (mode_ == Mode::Correction)
            {
                g.setColour (juce::Colour (0xff64748b));
                g.drawHorizontalLine ((int) yFor (0.0f, top, bottom, minDb, maxDb), left, right);
            }

            // Eixo X (Hz) e eixo Y (dB) legíveis.
            g.setFont (juce::Font (10.0f));
            g.setColour (juce::Colour (0xff94A3B8));
            for (int b : { 0, 10, 17, 27, 30 })
            {
                const float x = xFor (kGeqFreqs[b], left, right);
                g.drawText (autoEqFormatBandLabel (b),
                            juce::Rectangle<int> ((int) x - 20, (int) bottom + 3, 40, 14),
                            juce::Justification::centred);
            }

            for (int i = 0; i <= 4; ++i)
            {
                const float db = maxDb - (maxDb - minDb) * (float) i / 4.0f;
                const float y = top + (bottom - top) * (float) i / 4.0f;
                g.drawText (juce::String ((int) db) + " dB",
                            juce::Rectangle<int> (2, (int) y - 7, 42, 14),
                            juce::Justification::right);
            }

            // Paths pré-calculados (double buffer): paint só faz stroke.
            const auto& paths = buffers_[(size_t) front_];

            if (mode_ == Mode::Spectrum)
            {
                stroke (g, paths.a, juce::Colour (0xff38BDF8), 2.4f);
                stroke (g, paths.b, juce::Colour (0xff4ADE80), 2.4f);
                drawLegend (g, juce::Colour (0xff38BDF8), juce::String::fromUTF8 ("Enviado (ruído rosa)"), 10);
                drawLegend (g, juce::Colour (0xff4ADE80), juce::String::fromUTF8 ("Captado (microfone)"), 190);
            }
            else
            {
                stroke (g, paths.a, juce::Colour (0xffF87171), 2.2f);
                stroke (g, paths.b, juce::Colour (0xff60A5FA), 2.4f);
                stroke (g, paths.c, juce::Colour (0xff4ADE80), 2.2f);
                drawLegend (g, juce::Colour (0xffF87171), juce::String::fromUTF8 ("Antes"), 56);
                drawLegend (g, juce::Colour (0xff60A5FA), juce::String::fromUTF8 ("Correção aplicada"), 130);
                drawLegend (g, juce::Colour (0xff4ADE80), juce::String::fromUTF8 ("Depois (estimada)"), 290);

                // Selo do lado A/B selecionado (atualiza imediatamente ao alternar).
                if (abActive_)
                {
                    const bool originalA = (abSide_ == AutoEqABSide::OriginalA);
                    const auto badge = juce::Rectangle<float> ((float) getWidth() - 218.0f, 5.0f, 206.0f, 17.0f);
                    g.setColour (originalA ? juce::Colour (0xffF59E0B) : juce::Colour (0xff22C55E));
                    g.fillRoundedRectangle (badge, 4.0f);
                    g.setColour (juce::Colour (0xff111318));
                    g.setFont (juce::Font (11.0f, juce::Font::bold));
                    g.drawFittedText (autoEqABSideLabel (abSide_), badge.toNearestInt().reduced (5, 0),
                                      juce::Justification::centred, 1);
                }
            }
        }

    private:
        struct PathBuffers
        {
            juce::Path a, b, c;
        };

        float xFor (double hz, float left, float right) const
        {
            const double lo = std::log10 (20.0), hi = std::log10 (20000.0);
            const double t = (std::log10 (juce::jmax (20.0, hz)) - lo) / (hi - lo);
            return juce::jlimit (left, right, (float) ((double) left + t * (double) (right - left)));
        }

        float yFor (float db, float top, float bottom, float minDb, float maxDb) const
        {
            const float t = (juce::jlimit (minDb, maxDb, db) - minDb) / (maxDb - minDb);
            return bottom - t * (bottom - top);
        }

        juce::Path buildCurvePath (const std::array<float, 31>& values,
                                   float left, float right, float top, float bottom,
                                   float minDb, float maxDb) const
        {
            juce::Path path;
            bool first = true;

            for (int b = 0; b < 31; ++b)
            {
                const float x = xFor (kGeqFreqs[b], left, right);
                const float y = yFor (values[(size_t) b], top, bottom, minDb, maxDb);
                const auto pt = juce::Point<float> (x, y);

                if (first) { path.startNewSubPath (pt); first = false; }
                else       { path.lineTo (pt); }
            }

            return path;
        }

        // Calcula os paths no buffer de trás e troca o front (double buffer).
        void rebuildPaths()
        {
            const int back = 1 - front_;
            auto& dst = buffers_[(size_t) back];
            dst.a.clear();
            dst.b.clear();
            dst.c.clear();

            if (hasData_ && getWidth() > 80 && getHeight() > 70)
            {
                const float left = 46.0f, right = (float) getWidth() - 12.0f;
                const float top = 30.0f, bottom = (float) getHeight() - 22.0f;
                const float minDb = (mode_ == Mode::Spectrum) ? -90.0f : -18.0f;
                const float maxDb = (mode_ == Mode::Spectrum) ? 0.0f : 18.0f;

                dst.a = buildCurvePath (a_, left, right, top, bottom, minDb, maxDb);
                dst.b = buildCurvePath (b_, left, right, top, bottom, minDb, maxDb);

                if (mode_ == Mode::Correction)
                    dst.c = buildCurvePath (c_, left, right, top, bottom, minDb, maxDb);
            }

            front_ = back;
        }

        void stroke (juce::Graphics& g, const juce::Path& path,
                     juce::Colour colour, float thickness) const
        {
            if (path.isEmpty())
                return;

            g.setColour (colour);
            g.strokePath (path, juce::PathStrokeType (thickness, juce::PathStrokeType::curved));
        }

        void drawLegend (juce::Graphics& g, juce::Colour colour,
                         const juce::String& text, int x) const
        {
            g.setColour (colour);
            g.fillRoundedRectangle ((float) x, 8.0f, 12.0f, 4.0f, 2.0f);
            g.setColour (juce::Colour (0xffE2E8F0));
            g.setFont (juce::Font (11.0f));
            g.drawText (text, x + 16, 2, 200, 16, juce::Justification::left);
        }

        Mode mode_ = Mode::Spectrum;
        std::array<float, 31> a_ {}, b_ {}, c_ {};
        bool hasData_ = false;
        bool abActive_ = false;
        AutoEqABSide abSide_ = AutoEqABSide::CorrectedB;
        PathBuffers buffers_[2];
        int front_ = 0;
    };

    // ========================================================================
    // Segmento exclusivo A/B da Etapa 4: preenchimento + borda + rótulo
    // explícito; o selecionado fica em destaque forte (cor de foco + borda
    // grossa + texto em negrito) e o outro apagado — nunca ambos ativos.
    // ========================================================================
    class AutoEqABSegment : public juce::TextButton
    {
    public:
        AutoEqABSegment() = default;

        void setSelected (bool selected)
        {
            if (selected_ == selected)
                return;

            selected_ = selected;
            repaint();
        }

        bool isSelected() const noexcept { return selected_; }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            auto r = getLocalBounds().toFloat().reduced (0.5f);
            const auto base = selected_ ? MixerTheme::focus : juce::Colour (0xff262E38);
            auto fill = base;

            if (down)            fill = fill.darker (0.25f);
            else if (highlighted) fill = fill.brighter (0.12f);

            g.setColour (fill);
            g.fillRoundedRectangle (r, 5.0f);

            g.setColour (selected_ ? juce::Colours::white : MixerTheme::border);
            g.drawRoundedRectangle (r, 5.0f, selected_ ? 2.2f : 1.0f);

            g.setColour (selected_ ? juce::Colours::white : MixerTheme::textSecondary);
            g.setFont (juce::Font (12.0f, selected_ ? juce::Font::bold : juce::Font::plain));
            g.drawFittedText (getButtonText(), getLocalBounds().reduced (6, 0),
                              juce::Justification::centred, 1);
        }

        void enablementChanged() override { repaint(); }

    private:
        bool selected_ = false;
    };

    // ========================================================================
    // VU meter do Input (microfone): barra de pico -60..0 dBFS, marcador de
    // pico/hold e selo CLIP / SATURAÇÃO com aviso de que a sobrecarga afeta e
    // pode invalidar a medição. Alimentado por atomics do engine (fora da
    // audio callback) e atualizado pelo Timer na message thread.
    // ========================================================================
    class AutoEqVuMeterComponent : public juce::Component
    {
    public:
        AutoEqVuMeterComponent()
        {
            setInterceptsMouseClicks (false, false);
            setOpaque (false);
        }

        // nowMs: relógio da message thread (juce::Time). A barra é suavizada
        // com ballística de ataque/queda (autoEqVuBallisticStep) SOMENTE
        // enquanto a janela está aberta (o Timer para ao fechar).
        void setState (float peakDb, float holdDb, bool clip, double nowMs)
        {
            if (firstUpdate_)
            {
                // Primeiro quadro após abrir/reabrir: assume o valor atual em
                // vez de "grudar" no zero (VU nunca fica morto após reabertura).
                displayDb_ = peakDb;
                firstUpdate_ = false;
            }
            else
            {
                const double dtMs = juce::jmin (500.0, juce::jmax (0.0, nowMs - lastMs_));
                displayDb_ = autoEqVuBallisticStep (displayDb_, peakDb, dtMs);
            }

            lastMs_ = nowMs;

            const bool changed = std::abs (displayDb_ - lastPaintDb_) > 0.05f
                                 || std::abs (holdDb_ - holdDb) > 0.05f
                                 || std::abs (peakDb_ - peakDb) > 0.05f
                                 || clip != clip_;

            peakDb_ = peakDb;
            holdDb_ = holdDb;
            clip_ = clip;

            if (changed)
            {
                lastPaintDb_ = displayDb_;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            auto bounds = getLocalBounds();
            const int line2H = 12;
            auto bar = bounds.removeFromTop (juce::jmax (12, bounds.getHeight() - line2H)).reduced (0, 1);
            auto badge = bar.removeFromRight (juce::jmin (64, juce::jmax (40, bar.getWidth() / 4)));
            bar.removeFromRight (4);

            // Poço da barra.
            g.setColour (juce::Colour (0xff0E1116));
            g.fillRoundedRectangle (bar.toFloat(), 3.0f);

            // Faixas coloridas de referência (verde/amarelo/vermelho): a barra
            // usa o valor suavizado (ballística), o marcador de hold o pico.
            const float fillT = dbToUnit (displayDb_);

            if (fillT > 0.0f)
            {
                const auto fill = bar.toFloat().withWidth ((float) bar.getWidth() * fillT);
                juce::ColourGradient grad (MixerTheme::meterGreen, (float) bar.getX(), 0.0f,
                                           MixerTheme::meterRed, (float) bar.getRight(), 0.0f, false);
                grad.addColour (0.55, MixerTheme::meterGreen);
                grad.addColour (0.80, MixerTheme::meterYellow);
                grad.addColour (0.92, MixerTheme::meterOrange);
                g.setGradientFill (grad);
                g.fillRoundedRectangle (fill, 3.0f);
            }

            // Marcador de pico/hold (linha branca) e contorno.
            const float holdX = (float) bar.getX() + (float) bar.getWidth() * dbToUnit (holdDb_);
            g.setColour (MixerTheme::textPrimary);
            g.fillRect (juce::Rectangle<float> (holdX - 1.0f, (float) bar.getY(), 2.0f, (float) bar.getHeight()));

            g.setColour (clip_ ? MixerTheme::danger : MixerTheme::border);
            g.drawRoundedRectangle (bar.toFloat().reduced (0.5f), 3.0f, clip_ ? 1.8f : 1.0f);

            // Selo CLIP / SATURAÇÃO (alerta visual forte).
            g.setColour (clip_ ? MixerTheme::danger : juce::Colour (0xff262E38));
            g.fillRoundedRectangle (badge.toFloat(), 3.0f);
            g.setColour (clip_ ? juce::Colours::white : MixerTheme::textSecondary);
            g.setFont (juce::Font (10.5f, clip_ ? juce::Font::bold : juce::Font::plain));
            g.drawFittedText (clip_ ? juce::String ("CLIP") : juce::String ("VU"), badge.reduced (2, 0),
                              juce::Justification::centred, 1);

            // Linha 2: aviso de saturação ou pico/hold atual.
            auto line2 = getLocalBounds().removeFromBottom (line2H);
            g.setFont (juce::Font (10.0f, clip_ ? juce::Font::bold : juce::Font::plain));
            g.setColour (clip_ ? MixerTheme::danger : MixerTheme::textSecondary);

            if (clip_)
                g.drawFittedText (juce::String::fromUTF8 (
                                      "CLIP / SATURAÇÃO — sobrecarga afeta/invalida a medição; reduza o ganho do Input"),
                                  line2, juce::Justification::centredLeft, 1, 0.55f);
            else
                g.drawFittedText (juce::String::fromUTF8 ("Pico/hold Input: ")
                                      + juce::String (holdDb_, 1) + " dBFS (barra -60..0)",
                                  line2, juce::Justification::centredLeft, 1, 0.55f);
        }

    private:
        static float dbToUnit (float db)
        {
            return juce::jlimit (0.0f, 1.0f, (juce::jlimit (-60.0f, 0.0f, db) + 60.0f) / 60.0f);
        }

        float peakDb_ = -120.0f;
        float holdDb_ = -120.0f;
        float displayDb_ = -120.0f;   // valor suavizado (ballística)
        float lastPaintDb_ = -120.0f;
        double lastMs_ = 0.0;
        bool firstUpdate_ = true;     // reabertura: assume o valor atual (nunca zero morto)
        bool clip_ = false;
    };

    juce::String autoEqModeName (AutoEqMode m)
    {
        switch (m)
        {
            case AutoEqMode::PEQ: return "PEQ";
            case AutoEqMode::TEQ: return "TEQ";
            case AutoEqMode::GEQ:
            default:              return "GEQ";
        }
    }
}

AutoEqWindow* AutoEqWindow::instance_ = nullptr;

AutoEqWindow* AutoEqWindow::getInstance()
{
    if (instance_ == nullptr)
        instance_ = new AutoEqWindow();

    return instance_;
}

void AutoEqWindow::panicStopNoiseInstance()
{
    // requestQuit: silencia já sem criar a janela se ela não existir.
    if (instance_ != nullptr)
        instance_->panicStopPinkNoise();
}

void AutoEqWindow::requestCloseInstance()
{
    if (instance_ != nullptr)
        instance_->closeButtonPressed();
}

void AutoEqWindow::closeInstance()
{
    if (instance_ != nullptr)
    {
        auto* dying = instance_;
        instance_ = nullptr;   // getInstance() nunca devolve a instância morrendo
        dying->safeShutdown();
        delete dying;
    }
}

AutoEqWindow::AutoEqWindow()
    : juce::DocumentWindow (juce::String::fromUTF8 ("AutoEQ"),
                            juce::Colour (0xff181c20),
                            DocumentWindow::closeButton),
      engine_ (model_, lifecycle_.noise())
{
    setUsingNativeTitleBar (false);
    setResizable (true, true);
    setResizeLimits (760, 560, 1400, 900);
    centreWithSize (940, 720);

    // Ciclo de vida: o lifecycle chama de volta os callbacks do MainComponent.
    lifecycle_.onAttach = [this] (PinkNoiseGenerator& noise)
    {
        if (onPinkNoiseAttached)
            onPinkNoiseAttached (noise);
    };
    lifecycle_.onDetach = [this]
    {
        if (onPinkNoiseDetached)
            onPinkNoiseDetached();
    };
    lifecycle_.onRestore = [this]
    {
        if (onShutdownRestore)
            onShutdownRestore();
    };

    // O progresso chega da thread do Auto-Gain: reenvia para a message thread
    // antes de tocar em qualquer estado/UI (nunca acessa o Component de lá).
    engine_.onProgress = [] (int, double, const juce::String& status)
    {
        juce::MessageManager::callAsync ([status]
        {
            if (instance_ != nullptr && instance_->onStatus)
                instance_->onStatus (status);
        });
    };

    lifecycle_.open();   // janela aberta, Etapa 1, ruído desligado
    stage_ = Stage::Stage1;
    showStage1();
    setVisible (true);
}

AutoEqWindow::~AutoEqWindow()
{
    stopTimer();
    safeShutdown();

    if (autoGainThread_.joinable())
        autoGainThread_.join();

    if (instance_ == this)
        instance_ = nullptr;
}

void AutoEqWindow::closeButtonPressed()
{
    // Nunca bloqueia a UI (nada de sleep): para TODOS os timers da janela,
    // cancela o Auto-Gain (join de fatias de 5 ms), executa panicStop atômico
    // INCONDICIONAL no ruído rosa (zera ganho/nível e desanexa o Player sem
    // esperar fade-out), restaura o snapshot (canal de medição EXCLUÍDO da
    // reativação de mix/on, permanece mutado) e agenda a destruição garantida
    // na próxima volta da message loop via MessageManager::callAsync.
    safeShutdown();
    setVisible (false);

    auto* dying = this;

    if (instance_ == this)
        instance_ = nullptr;   // uma nova abertura já cria instância limpa

    juce::MessageManager::callAsync ([dying] { delete dying; });
}

void AutoEqWindow::requestShutdown()
{
    safeShutdown();
}

void AutoEqWindow::reopen()
{
    // Estado limpo: volta à Etapa 1 (Full Range padrão na abertura/reset).
    stopTimer();
    engine_.stop();
    lifecycle_.open();
    autoGainRunning_ = false;
    currentOutputIndex_ = 0;
    stage3ShowingResult_ = false;
    stage3BlockedHint_ = false;
    lastMeasuredOutputIndex_ = -1;
    hasMeasurement_ = false;
    lastAutoGainAppliedDb_ = -999.0;
    autoGainReduced_ = false;
    autoGainStartDb_ = -999.0;
    clipFallbackActive_ = false;
    clipFallbackAtFloor_ = false;
    abSide_ = AutoEqABSide::CorrectedB;
    bypass_ = false;
    deskStatus_ = AutoEqDeskStatus::NotAppliedLocal;
    lastAppliedStatus_ = AutoEqDeskStatus::NotAppliedLocal;
    vuState_.reset();
    vuClipNotified_ = false;
    engine_.resetVu();          // pico/clip do VU zerados na reabertura
    phantomShownValid_ = false; // ressync do +48V na reabertura

    // Slot FX: correções/medição/snapshot/verificação zerados (a seleção de
    // slot/modo é preferência do usuário e é mantida).
    fxCorrL_.fill (0.0f);
    fxCorrR_.fill (0.0f);
    dualMeasuredL_ = false;
    dualMeasuredR_ = false;
    dualGraphSideR_ = false;
    fxSnapshotTaken_ = false;
    fxVerifyPending_ = false;
    fxBadgeDetail_.clear();
    fxCachedSnapshot_ = AutoEqFxSnapshot {};

    // GEQ nativo (destino primário): correção (fxCorrL_, já zerada acima),
    // snapshot, sequência, verificação e badge zerados. A SELEÇÃO de destino é
    // preferência do usuário e é mantida (X32/M32 é bloqueado na Etapa 1).
    nativeFlow_ = NativeFlow::Idle;
    nativeSnapshot_ = AutoEqNativeSnapshot {};
    nativeDeskModified_ = false;
    nativeApplied_ = false;
    nativeInsertAsked_ = false;
    nativeBusAsked_ = -99;
    nativeMeasureAfterReady_ = false;
    nativeApplyInFlight_ = false;
    nativeVerifyPending_ = false;
    nativeResendRoundsLeft_ = 2;
    nativeVerifyBad_.clear();
    nativeVerifyConfirmed_ = 0;
    nativeBadgeDetail_.clear();
    nativeSendQueue_.clear();
    nativeSendBatchIdx_ = 0;

    model_.reset();
    showStage1();

    // Leitura do +48V do canal de medição ao (re)abrir: query OSC, nunca SET.
    // Input em Off (padrão do reset): não há canal que suportar pré — nada é
    // pedido/envidado (o botão 48V fica desabilitado/esmaecido).
    if (model_.rtaChannel() >= 0 && onRequestPhantomState)
        onRequestPhantomState (model_.rtaChannel());

    setVisible (true);
}

// Limpa o painel de conteúdo atual e zera TODOS os ponteiros de widgets
// (incluindo VU, A/B, badge da mesa e foco da Etapa 3).
void AutoEqWindow::destroyContent()
{
    if (content_ != nullptr)
    {
        removeChildComponent (content_);
        delete content_;   // destrói também graph_/labels/VU (filhos do painel)
        content_ = nullptr;
    }

    graph_ = nullptr;
    rmsLabel_ = nullptr;  clipLabel_ = nullptr;
    snrLabel_ = nullptr;  xrunLabel_ = nullptr;
    levelLabel_ = nullptr;
    measureBtn_ = nullptr;
    noiseLevelSlider_ = nullptr;
    inputGainSlider_ = nullptr;
    inputGainLabel_ = nullptr;
    phantomToggle_ = nullptr;
    phantomStatusLabel_ = nullptr;
    vuMeter_ = nullptr;
    pinkNoiseToggle_ = nullptr;
    autoGainBtn_ = nullptr;
    stage2InfoLabel_ = nullptr;
    stage3MeasureBtn_ = nullptr;
    stage3HintLabel_ = nullptr;
    abA_ = nullptr;
    abB_ = nullptr;
    bypassToggle_ = nullptr;
    deskStatusLabel_ = nullptr;
}

// Área útil do painel: começa ABAIXO da barra de título e dentro da borda
// redimensionável, portanto nunca cobre/intercepta o botão X superior.
juce::Rectangle<int> AutoEqWindow::contentBounds()
{
    const auto border = getContentComponentBorder();   // inclui a barra de título
    const auto area = autoEqContentAreaForWindow (getWidth(), getHeight(),
                                                  border.getLeft(), border.getTop(),
                                                  border.getRight(), border.getBottom());
    return { area.x, area.y, area.w, area.h };
}

void AutoEqWindow::cancelAutoGain()
{
    engine_.stop();

    if (autoGainThread_.joinable())
        autoGainThread_.join();

    autoGainRunning_ = false;
    setAutoGainButtonRunning (false);   // botão volta ao repouso (sempre visível)
}

void AutoEqWindow::applyNoiseStoppedUi()
{
    // Reflete o desligamento no slider/label. O slider de nível do ruído
    // CONTINUA habilitado (controle manual livre, sem depender do Auto-Gain);
    // o Timer não religa nada nem sobrescreve o nível enquanto estiver parado.
    if (noiseLevelSlider_ != nullptr)
    {
        // Mostra o setpoint manual (o que será usado ao religar), não 0:
        // o controle de nível do ruído é independente do Auto-Gain.
        noiseLevelSlider_->setValue ((double) manualNoiseLevel_, juce::dontSendNotification);
        noiseLevelSlider_->setEnabled (true);
    }

    if (levelLabel_ != nullptr)
        levelLabel_->setText (juce::String::fromUTF8 ("Nível do ruído: desligado"),
                              juce::dontSendNotification);

    if (measureBtn_ != nullptr)
        measureBtn_->setEnabled (false);
}

void AutoEqWindow::stopPinkNoiseAndUpdateUi (const juce::String& statusText)
{
    // Kill-switch: cancela o Auto-Gain (join da thread) e para o ruído rosa na
    // hora (panicStop atômico + detach): sem fade travado, sem Timer religando.
    panicStopPinkNoise();
    applyNoiseStoppedUi();
    refreshPinkNoiseToggle();   // botão "Pink noise" volta ao repouso

    if (onStatus)
        onStatus (statusText);
}

void AutoEqWindow::panicStopPinkNoise()
{
    // Silêncio atômico primeiro (zera ganho e desliga a injeção na callback de
    // áudio sem esperar fade); depois cancela o Auto-Gain e sincroniza a UI.
    lifecycle_.panicStopPinkNoise();
    cancelAutoGain();
    applyNoiseStoppedUi();
}

void AutoEqWindow::stopPinkNoise()
{
    stopPinkNoiseAndUpdateUi (juce::String::fromUTF8 ("Ruído rosa parado (kill-switch imediato)."));
}

bool AutoEqWindow::phantomStateForChannel (int ch) const
{
    if (ch < 0 || ch >= 16)
        return false;

    if (onGetPhantom)
        return onGetPhantom (ch);

    return phantomOn_[(size_t) ch];
}

void AutoEqWindow::showPhantomStatus (const juce::String& text, bool warn)
{
    phantomStatus_ = text;

    if (phantomStatusLabel_ != nullptr)
    {
        phantomStatusLabel_->setText (phantomStatus_, juce::dontSendNotification);
        phantomStatusLabel_->setColour (juce::Label::textColourId,
                                        warn ? MixerTheme::amber : MixerTheme::textSecondary);
    }
}

void AutoEqWindow::refreshPhantomToggle()
{
    if (phantomToggle_ == nullptr)
        return;

    const int ch = model_.rtaChannel();

    // Estado REAL conhecido (readback confirmado > último enviado/cacheado).
    phantomToggle_->setToggleState (phantomStateForChannel (ch), juce::dontSendNotification);

    // Desabilitado/esmaecido quando não há pré-amplificador: Input em Off (-1)
    // ou canal sem pré (Aux estéreo). O visual ligado/desligado (vermelho
    // nítido x esmaecido) é pintado pelo próprio botão (buttonOnColourId).
    phantomToggle_->setEnabled (ch >= 0 && ch < 16);
}

// Status sincero do +48V do canal atual: distingue confirmação de hardware
// (readback xremote /headamp/NN/phantom) de último valor enviado/cacheado.
void AutoEqWindow::refreshPhantomChannelStatus()
{
    const int ch = model_.rtaChannel();

    // Input em Off: não há canal de microfone — nada a ler/acionar no +48V.
    if (ch < 0)
    {
        phantomShownValid_ = false;
        showPhantomStatus (juce::String::fromUTF8 (
            "Input (microfone) em Off: selecione um canal na Etapa 1 para ler/"
            "acionar o +48V (leitura e medição de microfone ficam bloqueadas)."),
            false);
        return;
    }

    const bool on = phantomStateForChannel (ch);
    bool confirmed = false;

    if (onGetPhantomConfirmed)
        confirmed = onGetPhantomConfirmed (ch);

    phantomShownValid_ = true;
    phantomShownOn_ = on;
    phantomShownConfirmed_ = confirmed;
    showPhantomStatus (autoEqPhantomSyncStatus (ch + 1, on, confirmed), false);
}

// Resync pelo Timer (Etapa 1): quando a mesa responde à leitura do +48V
// (requestPhantomState), o checkbox e o status atualizam sozinhos — sem
// disparar nenhum SET automático.
void AutoEqWindow::refreshPhantomReadbackUi()
{
    if (stage_ != Stage::Stage1)
        return;

    const int ch = model_.rtaChannel();

    // Input em Off: não há canal que suportar pré — nada a ressincronizar.
    if (ch < 0)
        return;

    const bool on = phantomStateForChannel (ch);
    bool confirmed = false;

    if (onGetPhantomConfirmed)
        confirmed = onGetPhantomConfirmed (ch);

    if (phantomShownValid_ && on == phantomShownOn_ && confirmed == phantomShownConfirmed_)
        return;   // sem mudança: não pisca nem reescreve o status

    phantomShownValid_ = true;
    phantomShownOn_ = on;
    phantomShownConfirmed_ = confirmed;
    refreshPhantomToggle();
    showPhantomStatus (autoEqPhantomSyncStatus (ch + 1, on, confirmed), false);
}

void AutoEqWindow::handlePhantomToggle (bool on)
{
    const int ch = model_.rtaChannel();
    const bool prev = phantomStateForChannel (ch);
    const auto plan = autoEqPlanPhantom (ch, on);
    bool applied = false;

    if (plan.sendOsc)
    {
        const bool sent = onSetPhantom ? onSetPhantom (plan.channel, on) : false;

        if (sent)
        {
            if (plan.channel >= 0 && plan.channel < 16)
                phantomOn_[(size_t) plan.channel] = on;

            applied = true;
            showPhantomStatus (plan.message, plan.warning);
        }
        else
        {
            showPhantomStatus (juce::String::fromUTF8 (
                "Não foi possível enviar 48V por OSC (sem conexão ou canal sem pré-amplificador).\n"
                "Ative/desative o 48V manualmente na mesa ou no app oficial."), true);
        }
    }
    else
    {
        // Aux estéreo (sem pré) ou firmware sem suporte: nada é enviado.
        showPhantomStatus (plan.message, true);
    }

    if (phantomToggle_ != nullptr)
        phantomToggle_->setToggleState (applied ? on : prev, juce::dontSendNotification);

    // O SET acabou de sair: a confirmação de hardware (se vier) chega por
    // readback — o Timer da Etapa 1 ressincroniza checkbox + status.
    phantomShownValid_ = false;

    if (onStatus && phantomStatus_.isNotEmpty())
        onStatus (phantomStatus_);
}

//==============================================================================
// Ganho manual do Input (microfone) e nível do ruído rosa (separados).
//==============================================================================
double AutoEqWindow::measurementGainForChannel (int ch) const
{
    if (! autoEqMeasurementGainAvailable (ch))
        return 0.0;

    if (onGetMeasurementGain)
        return autoEqClampMeasurementGainDb (onGetMeasurementGain (ch));

    return autoEqClampMeasurementGainDb (measurementGainDb_);
}

bool AutoEqWindow::applyMeasurementGainDb (double gainDb)
{
    const int ch = model_.rtaChannel();

    if (! autoEqMeasurementGainAvailable (ch))
    {
        if (onStatus)
            onStatus (juce::String::fromUTF8 (
                "Ganho do Input indisponível: Aux estéreo não tem pré-amplificador."));
        return false;
    }

    const double clamped = autoEqClampMeasurementGainDb (gainDb);
    bool ok = true;

    if (onSetMeasurementGain)
        ok = onSetMeasurementGain (ch, clamped);

    if (! ok)
        return false;

    measurementGainDb_ = clamped;

    if (inputGainSlider_ != nullptr && ! inputGainSlider_->isMouseButtonDown()
        && std::abs (inputGainSlider_->getValue() - clamped) > 0.001)
        inputGainSlider_->setValue (clamped, juce::dontSendNotification);

    return true;
}

void AutoEqWindow::refreshMeasurementGainControl()
{
    const int ch = model_.rtaChannel();
    const bool available = autoEqMeasurementGainAvailable (ch);

    if (inputGainLabel_ != nullptr)
    {
        inputGainLabel_->setText (
            available ? juce::String::fromUTF8 ("Ganho do Input (microfone):")
                      : (ch < 0 ? juce::String::fromUTF8 ("Ganho do Input (microfone): — (Input Off)")
                                : juce::String::fromUTF8 ("Ganho do Input (microfone): — (sem pré)")),
            juce::dontSendNotification);
        inputGainLabel_->setColour (juce::Label::textColourId,
                                    available ? MixerTheme::textSecondary : MixerTheme::amber);
    }

    if (inputGainSlider_ != nullptr)
    {
        inputGainSlider_->setEnabled (available);

        if (available)
            inputGainSlider_->setValue (measurementGainForChannel (ch), juce::dontSendNotification);
        else
            inputGainSlider_->setValue (0.0, juce::dontSendNotification);
    }
}

void AutoEqWindow::addMeasurementGainRow (juce::Component* panel, int y)
{
    inputGainLabel_ = new juce::Label();
    inputGainLabel_->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (inputGainLabel_);
    inputGainLabel_->setBounds (20, y, 210, 26);

    auto* slider = new juce::Slider (juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
    slider->setRange (autoEqMeasurementGainMinDb(), autoEqMeasurementGainMaxDb(), 0.5);
    slider->setTextBoxIsEditable (false);
    slider->setNumDecimalPlacesToDisplay (1);
    slider->setTextValueSuffix (" dB");
    slider->setColour (juce::Slider::textBoxTextColourId, MixerTheme::textPrimary);
    slider->setTooltip (juce::String::fromUTF8 (
        "Ganho manual do canal de medição (Input (microfone)) via /headamp/NN/gain "
        "(-12..+60 dB), canal físico 1–16. Separado do nível do ruído rosa."));
    slider->onValueChange = [this, slider]
    {
        if (autoEqMeasurementGainAvailable (model_.rtaChannel()))
            applyMeasurementGainDb (slider->getValue());
    };
    inputGainSlider_ = slider;
    panel->addAndMakeVisible (slider);

    // Reserva à direita o VU meter do Input (pico/hold/CLIP) da mesma linha:
    // o ganho manual ao lado permite reduzir a saturação imediatamente.
    const int vuW = juce::jlimit (190, 300, contentW_ - 470);
    const int sliderW = juce::jmax (150, juce::jmin (260, contentW_ - 235 - vuW - 24));
    slider->setBounds (235, y, sliderW, 26);

    auto* vu = new AutoEqVuMeterComponent();
    vuMeter_ = vu;
    panel->addAndMakeVisible (vu);
    vu->setBounds (235 + sliderW + 10, y - 4, juce::jmax (120, contentW_ - (235 + sliderW + 10) - 20), 34);

    refreshMeasurementGainControl();
}

void AutoEqWindow::addNoiseLevelRow (juce::Component* panel, int y)
{
    auto* label = new juce::Label();
    label->setText (juce::String::fromUTF8 ("Nível do ruído rosa:"), juce::dontSendNotification);
    label->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (label);
    label->setBounds (20, y, 180, 26);

    auto* slider = new juce::Slider (juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
    slider->setRange (0.0, 1.0, 0.001);
    slider->setTextBoxIsEditable (false);
    slider->setNumDecimalPlacesToDisplay (3);
    slider->setValue (lifecycle_.isNoiseActive() ? (double) lifecycle_.noise().level()
                                                 : (double) manualNoiseLevel_,
                      juce::dontSendNotification);
    slider->setEnabled (true);   // SEMPRE manual, sem depender do Auto-Gain
    slider->setColour (juce::Slider::textBoxTextColourId, MixerTheme::textPrimary);
    slider->setTooltip (juce::String::fromUTF8 (
        "Nível do ruído rosa (0..1), independente do ganho do Input e do Auto-Gain."));
    slider->onValueChange = [safe = juce::Component::SafePointer<AutoEqWindow> (this), slider]
    {
        if (safe == nullptr)
            return;

        safe->manualNoiseLevel_ = autoEqClampNoiseLevel (slider->getValue());

        if (safe->lifecycle_.isNoiseActive())
            safe->lifecycle_.noise().setLevel (safe->manualNoiseLevel_);
    };
    noiseLevelSlider_ = slider;
    panel->addAndMakeVisible (slider);
    slider->setBounds (205, y, juce::jmax (180, juce::jmin (360, contentW_ - 230)), 26);
}

void AutoEqWindow::addBackButton (juce::Component* panel, int x, int y, int w, int h,
                                  std::function<void()> onClick)
{
    auto* backBtn = new juce::TextButton (autoEqBackButtonLabel());
    backBtn->setTooltip (juce::String::fromUTF8 ("Voltar à etapa anterior."));
    backBtn->onClick = [onClick] { if (onClick) onClick(); };
    panel->addAndMakeVisible (backBtn);
    backBtn->setBounds (x, y, w, h);
}

void AutoEqWindow::startPinkNoise()
{
    // Gate de saída selecionada: sem Main LR/Bus ativo o ruído NÃO liga (a
    // dica clara vai na linha de status; o botão fica bloqueado no UI).
    if (! pinkNoiseGateOpen())
    {
        if (onStatus)
            onStatus (juce::String::fromUTF8 (
                "Selecione uma saída (Main LR ou Bus) na Etapa 1 para ligar o "
                "ruído rosa."));

        return;
    }

    // Reinício limpo: se havia Auto-Gain rodando, cancela antes.
    if (autoGainRunning_)
        cancelAutoGain();

    // Nova captura: limpa o latch de clip/pico do VU meter.
    vuState_.reset();
    vuClipNotified_ = false;
    engine_.resetVu();

    // Novo setpoint de ruído: o fallback de clip recomeça do zero (o nível já
    // atenuado em manualNoiseLevel_ é respeitado — não volta para 0,25).
    clipFallbackActive_ = false;
    clipFallbackAtFloor_ = false;

    // Nível do ruído rosa: controle manual independente (nunca alterado pelo
    // Auto-Gain; o fallback de clip pode atenuá-lo — ver updateClipFallback).
    // Usa exatamente o setpoint manual (padrão inicial 0.25).
    const float level = manualNoiseLevel_;
    lifecycle_.startNoise (level, AutoEqLifecycle::kDefaultFadeIn);
    refreshPinkNoiseToggle();

    if (noiseLevelSlider_ != nullptr)
    {
        noiseLevelSlider_->setValue (level, juce::dontSendNotification);
        noiseLevelSlider_->setEnabled (true);
    }

    if (levelLabel_ != nullptr)
        levelLabel_->setText (juce::String::fromUTF8 ("Nível do ruído: ligado (fade-in 0,4 s)"),
                              juce::dontSendNotification);

    if (measureBtn_ != nullptr)
        measureBtn_->setEnabled (true);

    if (onStatus)
        onStatus (juce::String::fromUTF8 ("Ruído rosa ligado (fade-in 0,4 s)."));
}

void AutoEqWindow::advanceToStage (int stageNumber)
{
    switch (stageNumber)
    {
        case 1: showStage1(); break;
        case 2: showStage2(); break;
        case 3: stage3ShowingResult_ = false; showStage3(); break;
        // Etapa 4 exige medição válida (bloqueia e abre/foca o fluxo de
        // medição), e showStage4() executa panicStop() incondicional.
        case 4: onAdvanceFromStage3(); break;
        default: break;
    }
}

void AutoEqWindow::safeShutdown()
{
    // Fechamento (X / Aplicar e fechar / Quit / erro): a interação com a
    // janela principal é RESTAURADA IMEDIATAMENTE (remove o overlay do
    // MainComponent) — antes de qualquer outro passo do shutdown.
    if (onMainLockChanged)
        onMainLockChanged (false);

    // Idempotente no restore, mas o panicStop do ruído é SEMPRE executado
    // (incondicional e atômico), mesmo se o shutdown já tiver rodado antes.
    // Silencia primeiro; depois cancela o Auto-Gain e faz detach + restore.
    stopTimer();          // para TODOS os Timers da janela (VU incluso)
    engine_.stop();
    lifecycle_.panicStopPinkNoise();
    cancelAutoGain();

    // GEQ nativo: se a mesa foi alterada (flat p/ medir ou correção aplicada)
    // e a correção NÃO será mantida ao sair, restaura o snapshot ANTES de
    // liberar os recursos (fechar no X / Quit / requestQuit). Idempotente —
    // onApplyAndClose já restaura quando "Manter correção ao sair" está off.
    if (destination_ == AutoEqDestination::NativeGEQ && nativeDeskModified_
        && (! nativeApplied_ || ! keepCorrection_))
        restoreNativeToDesk();

    lifecycle_.close();   // detach + restore seguro UMA vez (canal RTA mutado)

    // Liberação total dos recursos temporários do AutoEQ: nenhuma referência
    // à captura do Player fica pendurada depois de fechar (X / Aplicar e
    // fechar / requestQuit). O destrutor da janela devolve CPU/memória.
    onFetchRtaSamples = nullptr;
    onFetchReferenceSamples = nullptr;
    onPinkNoiseAttached = nullptr;
    onPinkNoiseDetached = nullptr;
}

void AutoEqWindow::resized()
{
    DocumentWindow::resized();   // posiciona os botões da janela (fechar etc.)

    // O painel de conteúdo preenche a janela e os controles são posicionados
    // com bounds absolutos relativos ao tamanho da janela: reconstruir a etapa
    // atual reposiciona tudo (título, botões ancorados à direita/embaixo,
    // faders e gráfico). Sem isto, o painel ficava 0x0 e a janela preta.
    if (content_ == nullptr)
        return;

    switch (stage_)
    {
        case Stage::Stage1: showStage1(); break;
        case Stage::Stage2: showStage2(); break;
        case Stage::Stage3:
            if (stage3ShowingResult_) showStage3Result();
            else                      showStage3();
            break;
        case Stage::Stage4: showStage4(); break;
    }

    // Garante que o X da barra de título fique sempre acima de qualquer filho
    // (mesmo após reconstruir a etapa) e clicável em todas as etapas.
    if (auto* closeBtn = getCloseButton())
        closeBtn->toFront (false);
}

void AutoEqWindow::timerCallback()
{
    // Alimenta o motor com a captura real do canal RTA (microfone) e com a
    // referência do ruído rosa enviado (ring buffers lock-free do Player; a
    // leitura aqui só toca atomics, nada de lock/I/O na thread de áudio).
    // A captura do microfone alimenta o VU meter em TODAS as etapas; a
    // referência (ruído rosa) só nas Etapas 2/3 (RTA ao vivo).
    if (onFetchRtaSamples != nullptr)
    {
        const int n = onFetchRtaSamples (rtaBuffer_.data(), (int) rtaBuffer_.size());

        if (n > 0)
            engine_.analyzeBlock (rtaBuffer_.data(), n, 48000.0);
    }

    if (stage_ == Stage::Stage2 || stage_ == Stage::Stage3)
    {
        if (onFetchReferenceSamples != nullptr)
        {
            const int n = onFetchReferenceSamples (refBuffer_.data(), (int) refBuffer_.size());

            if (n > 0)
                engine_.analyzeReferenceBlock (refBuffer_.data(), n, 48000.0);
        }
    }

    // Etapa 1: reflete readback do +48V quando a mesa responde à leitura.
    if (stage_ == Stage::Stage1)
        refreshPhantomReadbackUi();

    // Slot FX: confirma a aplicação por readback e captura o snapshot de
    // Restore assim que o readback do tipo chegar.
    verifyFxApplyReadback();

    if (! fxSnapshotTaken_ && onGetFxValue)
    {
        float typeV = 0.0f;

        if (onGetFxValue (autoEqFxTypeAddress (fxSlot_), typeV))
        {
            refreshFxReadbackSnapshot();
            fxSnapshotTaken_ = true;
        }
    }

    // ---- GEQ NATIVO (destino primário): dreno de lotes da aplicação,
    // reverificação por readback e máquina de estados da medição. Tudo aqui na
    // message thread (sem sleep/lock); os writes OSC são fire-and-forget. ----
    if (destination_ == AutoEqDestination::NativeGEQ && onSendEqSet)
    {
        const double nowMs = juce::Time::getMillisecondCounterHiRes();

        // 1) Drena a fila de aplicação em lotes pequenos (8/tick, sem sleep).
        if (! nativeSendQueue_.empty())
        {
            int sent = 0;
            while (nativeSendBatchIdx_ < (int) nativeSendQueue_.size() && sent < 8)
            {
                const auto& s = nativeSendQueue_[(size_t) nativeSendBatchIdx_++];
                onSendEqSet (s.address, s.value, s.asInt);
                ++sent;
            }

            if (nativeSendBatchIdx_ >= (int) nativeSendQueue_.size())
            {
                const bool wasApplying = nativeApplyInFlight_;
                nativeSendQueue_.clear();
                nativeSendBatchIdx_ = 0;
                nativeApplyInFlight_ = false;

                // Fila esvaziada: se era aplicação, pede readback e agenda a
                // reverificação (tolerância 0,25 dB + reenvio das divergentes).
                if (wasApplying)
                {
                    if (onRequestOutputEqState)
                        onRequestOutputEqState (nativeBusIndex());

                    nativeVerifyPending_ = true;
                    nativeVerifyDeadlineMs_ = nowMs + 1500.0;
                }
            }
        }

        // 2) Verifica a aplicação quando o readback teve tempo de chegar.
        if (nativeVerifyPending_ && nowMs >= nativeVerifyDeadlineMs_)
            verifyNativeApply();

        // 3) Máquina de estados da medição (snapshot → insert → flat → ruído).
        advanceNativeFlow();
    }

    updateMeters();
}

void AutoEqWindow::updateLiveGraph()
{
    if (graph_ == nullptr || (stage_ != Stage::Stage2 && stage_ != Stage::Stage3)
        || stage3ShowingResult_)
        return;

    // FFT 1/3 de oitava a cada tick do Timer de 30 Hz (curvas fluidas sem
    // tocar na audio thread: os blocos vêm dos ring buffers lock-free).
    if (! engine_.updateLiveSpectrum())
        return;

    if (auto* graph = dynamic_cast<AutoEqGraphComponent*> (graph_))
        graph->setSpectrum (engine_.liveSentDb(), engine_.liveCapturedDb());
}

void AutoEqWindow::updateAutoGainProgress()
{
    if (! autoGainRunning_)
        return;

    const double db = engine_.autoGainGainDb();

    // Auto-Gain atua SOMENTE no ganho do canal de medição (Input (microfone)).
    // O nível do ruído rosa nunca é tocado (controle manual separado).
    if (std::abs (db - lastAutoGainAppliedDb_) > 0.01)
    {
        lastAutoGainAppliedDb_ = db;
        applyMeasurementGainDb (db);
    }

    if (! engine_.isMeasuring())
    {
        autoGainRunning_ = false;
        setAutoGainButtonRunning (false);

        const double finalDb = engine_.autoGainGainDb();
        lastAutoGainAppliedDb_ = finalDb;
        applyMeasurementGainDb (finalDb);

        // "Ganho já reduzido": o Auto-Gain abaixou o ganho do Input nesta
        // sessão (sinal de sobrecarga prévia — alimenta o aviso da Etapa 2).
        autoGainReduced_ = autoGainStartDb_ > -900.0 && finalDb < autoGainStartDb_ - 0.01;

        if (onStatus)
        {
            // Convergência SÓ é declarada sem clip: com clip residual (aborto
            // ou latch ainda ativo) o fallback de atenuação do nível do ruído
            // rosa assume até o clip cessar (updateClipFallback).
            const bool clipResidual = engine_.autoGainClipped() || engine_.clipped();

            if (clipResidual)
                onStatus (juce::String::fromUTF8 ("Auto-Gain concluído COM CLIP RESIDUAL no Input: ganho = ")
                          + juce::String (finalDb, 1) + juce::String::fromUTF8 (
                              " dB. Atenuando o nível do ruído rosa até o clip cessar — "
                              "a medição só é liberada sem clip."));
            else if (autoGainReduced_)
                onStatus (juce::String::fromUTF8 ("Auto-Gain concluído (sem clip): ganho do Input reduzido de ")
                          + juce::String (autoGainStartDb_, 1) + " para "
                          + juce::String (finalDb, 1) + " dB.");
            else
                onStatus (juce::String::fromUTF8 ("Auto-Gain concluído (sem clip): ganho do Input = ")
                          + juce::String (finalDb, 1) + " dB.");
        }
    }
}

// ============================================================================
// Fallback de CLIP → atenuação GRADUAL do NÍVEL DO RUÍDO ROSA (Etapa 2).
//
// Gatilhos (requisito): durante o Auto-Gain e no monitoramento ao vivo —
//   (a) o CLIP persiste/reaparece no Input (microfone), ou
//   (b) o ganho do Input já foi reduzido (Auto-Gain nesta sessão) — sinal de
//       sobrecarga prévia (aviso; a atenuação em si exige clip ativo).
// Ação: aviso claro (label informativo âmbar + linha de status) e atenuação
// gradual do nível do ruído rosa (×0,75 a cada ~250 ms) até o piso seguro
// (0,05). A convergência ("medição pronta") SÓ é declarada quando o clip
// cessa; no piso com clip residual o estado é informado explicitamente.
//
// Segurança: tudo na message thread (Timer 30 Hz); lifecycle_.noise().setLevel
// é atômico (a callback de áudio só lê) — zero I/O, rede, lock ou alocação na
// thread de áudio. O nível atenuado fica em manualNoiseLevel_ (religar usa o
// valor atual; o slider acompanha pelo timer de medidores).
// ============================================================================
void AutoEqWindow::updateClipFallback()
{
    if (stage_ != Stage::Stage2)
    {
        // Fora da Etapa 2 o fallback não age (atenuar no meio da medição da
        // Etapa 3 invalidaria a captura); o nível já atenuado é preservado.
        clipFallbackActive_ = false;
        clipFallbackAtFloor_ = false;
        return;
    }

    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    const bool noiseOn = lifecycle_.isNoiseActive();
    const bool clip = engine_.clipped();   // latch com auto-limpeza (~1,5 s)

    // ---- Modo atenuação: exige clip ativo com ruído ligado ----
    if (noiseOn && clip && ! clipFallbackActive_)
    {
        clipFallbackActive_ = true;
        clipFallbackAtFloor_ = false;
        clipFallbackNextMs_ = nowMs;   // primeiro passo imediato

        if (onStatus)
            onStatus (juce::String::fromUTF8 (
                "CLIP no Input (microfone): atenuando gradualmente o NÍVEL DO "
                "RUÍDO ROSA até o clip cessar — a medição só é liberada sem clip."));
    }

    if (clipFallbackActive_ && (! noiseOn || ! clip))
    {
        const bool converged = noiseOn;   // clip cessou com ruído ligado

        clipFallbackActive_ = false;
        clipFallbackAtFloor_ = false;

        // CONVERGÊNCIA: só declara "pronto" quando o CLIP cessa (com ruído
        // ligado). Ruído desligado encerra sem declarar convergência.
        if (converged && onStatus)
            onStatus (juce::String::fromUTF8 ("Clip cessado — nível do ruído rosa estável em ")
                      + juce::String ((double) manualNoiseLevel_, 3)
                      + juce::String::fromUTF8 (". Sem clip: medição pronta."));
    }

    // ---- Atenuação gradual (só com clip ativo; respeita o piso seguro) ----
    if (clipFallbackActive_ && ! clipFallbackAtFloor_ && nowMs >= clipFallbackNextMs_)
    {
        const float lv = lifecycle_.noise().level();
        const float next = autoEqClipFallbackNextLevel (lv);

        clipFallbackNextMs_ = nowMs + kAutoEqClipFallbackIntervalMs;

        if (next < lv - 0.0005f)
        {
            manualNoiseLevel_ = next;             // religar usa o nível atenuado
            lifecycle_.noise().setLevel (next);   // atômico — message thread segura
        }

        if (next <= kAutoEqClipFallbackFloor + 0.0005f)
        {
            clipFallbackAtFloor_ = true;

            if (onStatus)
                onStatus (juce::String::fromUTF8 (
                    "CLIP RESIDUAL no Input mesmo no piso seguro do ruído rosa "
                    "(0,050): afaste o microfone, reduza o ganho do Input manualmente "
                    "ou desligue o ruído — a medição continua INVÁLIDA com clip."));
        }
    }

    // ---- Aviso permanente (label informativo da Etapa 2, âmbar quando alerta) ----
    if (stage2InfoLabel_ != nullptr)
    {
        const float lv = lifecycle_.noise().level();
        juce::String text;
        bool warn = false;

        if (clip && noiseOn && clipFallbackAtFloor_)
        {
            warn = true;
            text = juce::String::fromUTF8 (
                "CLIP RESIDUAL no Input (microfone) mesmo no piso seguro do ruído "
                "(0,050): afaste o microfone, reduza o ganho do Input manualmente ou "
                "desligue o ruído — medição INVÁLIDA com clip.");
        }
        else if (clip && noiseOn)
        {
            warn = true;
            text = juce::String::fromUTF8 (
                "Sobrecarga/CLIP no Input (microfone): atenuando gradualmente o NÍVEL "
                "DO RUÍDO ROSA — atual: ") + juce::String ((double) lv, 3)
                + juce::String::fromUTF8 (" · piso seguro: 0,050. A medição só é "
                                          "liberada sem clip.");
        }
        else if (autoGainReduced_ && noiseOn)
        {
            warn = true;
            text = juce::String::fromUTF8 (
                "Auto-Gain reduziu o ganho do Input (") + juce::String (autoGainStartDb_, 1)
                + " → " + juce::String (engine_.autoGainGainDb(), 1)
                + juce::String::fromUTF8 (" dB) — sobrecarga detectada; atenção ao "
                                          "CLIP (se persistir/reaparecer, o nível do "
                                          "ruído rosa será atenuado até cessar).");
        }
        else
        {
            text = autoEqStage2InfoText();
        }

        stage2InfoLabel_->setText (text, juce::dontSendNotification);
        stage2InfoLabel_->setColour (juce::Label::textColourId,
                                     warn ? MixerTheme::amber : MixerTheme::textSecondary);
    }
}

void AutoEqWindow::setAutoGainButtonRunning (bool running)
{
    if (autoGainBtn_ == nullptr)
        return;

    // Estado "em andamento" SEMPRE visível (nunca oculta o botão): fundo âmbar
    // com texto escuro + clique cancela o ajuste. Em repouso, volta às cores
    // padrão capturadas na criação. O progresso numérico ("ganho do Input:
    // X dB") vai na linha de status via onProgress.
    // JUCE 7: TextButton usa buttonColourId (fundo, estado off) +
    // textColourOffId (texto, estado off) — o botão não é toggle.
    if (running)
    {
        autoGainBtn_->setColour (juce::TextButton::buttonColourId, MixerTheme::amber);
        autoGainBtn_->setColour (juce::TextButton::textColourOffId, juce::Colour (0xff181c20));
        autoGainBtn_->setTooltip (autoEqAutoGainRunningTooltip());
    }
    else
    {
        autoGainBtn_->setColour (juce::TextButton::buttonColourId, autoGainBtnIdleColour_);
        autoGainBtn_->setColour (juce::TextButton::textColourOffId, autoGainBtnIdleTextColour_);
        autoGainBtn_->setTooltip (autoEqAutoGainTooltip());
    }
}

void AutoEqWindow::refreshPinkNoiseToggle()
{
    if (pinkNoiseToggle_ == nullptr)
        return;

    const bool on = lifecycle_.isNoiseActive();

    if (pinkNoiseToggle_->getToggleState() != on)
        pinkNoiseToggle_->setToggleState (on, juce::dontSendNotification);

    // Indicador de ativo no RÓTULO (além da troca inequívoca de cor: fundo
    // verde + texto escuro via buttonOnColourId/textColourOnId do TextButton).
    const auto want = on ? juce::String::fromUTF8 ("Pink noise ●")
                         : juce::String::fromUTF8 ("Pink noise");

    if (pinkNoiseToggle_->getButtonText() != want)
        pinkNoiseToggle_->setButtonText (want);

    // Gate de saída selecionada: sem Main LR/Bus ativo o botão fica BLOQUEADO
    // com dica clara; com ruído já ligado permanece habilitado (o timer
    // desliga sozinho via panicStop se a seleção for esvaziada).
    const bool gate = pinkNoiseGateOpen();
    const bool wantEnabled = gate || on;

    if (pinkNoiseToggle_->isEnabled() != wantEnabled)
        pinkNoiseToggle_->setEnabled (wantEnabled);

    pinkNoiseToggle_->setTooltip (gate ? autoEqPinkNoiseTooltip()
                                       : juce::String::fromUTF8 (
        "Selecione uma saída (Main LR ou Bus) na Etapa 1 para ligar o ruído rosa."));
}

bool AutoEqWindow::pinkNoiseGateOpen() const
{
    return autoEqPinkNoiseGateOpen (model_, currentOutputIndex_);
}

// Bloqueio/liberação da interação com a janela principal por etapa:
// Etapas 1–3 BLOQUEADAS (a medição não pode ser perturbada); Etapa 4
// LIBERADA (play/pause + comparativo A/B com o AutoEQ aberto). O callback é
// consumido pelo MainComponent (overlay na message thread — sem runModalLoop,
// sem I/O/lock/aloc na audio thread). Ao fechar, safeShutdown dispara
// imediatamente a liberação (junto com o restore do snapshot).
void AutoEqWindow::notifyMainLock()
{
    if (onMainLockChanged)
        onMainLockChanged (stage_ != Stage::Stage4);
}

void AutoEqWindow::updateVuMeter()
{
    // Pico/hold/CLIP do Input (microfone): lê os atomics do engine (escritos
    // na thread de áudio) e atualiza o componente na message thread.
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    const bool clipNow = vuState_.update (engine_.peakDb(), engine_.consumeBlockClip(), nowMs);

    if (clipNow && ! vuClipNotified_)
    {
        vuClipNotified_ = true;

        if (onStatus)
            onStatus (autoEqVuClipWarning());
    }
    else if (! vuState_.clip)
    {
        vuClipNotified_ = false;
    }

    if (auto* vu = dynamic_cast<AutoEqVuMeterComponent*> (vuMeter_))
        vu->setState (vuState_.peakDb, vuState_.heldPeakDb, vuState_.clip, nowMs);
}

void AutoEqWindow::updateMeters()
{
    updateAutoGainProgress();
    updateLiveGraph();
    updateVuMeter();
    updateClipFallback();      // aviso + atenuação gradual do ruído em clip (Etapa 2)

    // Gate de saída selecionada no ruído rosa: se a seleção for esvaziada
    // (sem Main LR/Bus ativo) com o ruído ligado, DESLIGA na hora com
    // panicStopPinkNoise() — o ruído nunca continua sem destino de medição.
    if (lifecycle_.isNoiseActive() && ! pinkNoiseGateOpen())
    {
        panicStopPinkNoise();

        if (onStatus)
            onStatus (juce::String::fromUTF8 (
                "Seleção de saída esvaziada: ruído rosa desligado (panicStop). "
                "Selecione Main LR ou um Bus e ligue novamente."));
    }

    refreshPinkNoiseToggle();  // botão "Pink noise" sempre sincronizado com o lifecycle

    // Sincroniza o slider de ganho do Input com o estado real (se o usuário
    // não estiver arrastando e o Auto-Gain não estiver no comando).
    if (inputGainSlider_ != nullptr && inputGainSlider_->isEnabled()
        && ! inputGainSlider_->isMouseButtonDown() && ! autoGainRunning_)
    {
        const double db = measurementGainForChannel (model_.rtaChannel());

        if (std::abs (db - inputGainSlider_->getValue()) > 0.01)
            inputGainSlider_->setValue (db, juce::dontSendNotification);
    }

    if (stage_ != Stage::Stage2)
        return;

    if (rmsLabel_ != nullptr)
        rmsLabel_->setText (juce::String::fromUTF8 ("RMS: ")
                                + juce::String (engine_.rmsDb(), 1) + juce::String::fromUTF8 (" dBFS"),
                            juce::dontSendNotification);

    if (clipLabel_ != nullptr)
        clipLabel_->setText (juce::String::fromUTF8 ("Clip: ") + (engine_.clipped() ? "SIM" : "não"),
                             juce::dontSendNotification);

    if (snrLabel_ != nullptr)
        snrLabel_->setText (juce::String::fromUTF8 ("SNR: ") + juce::String (engine_.snrDb(), 1) + " dB",
                            juce::dontSendNotification);

    if (xrunLabel_ != nullptr)
        xrunLabel_->setText (juce::String::fromUTF8 ("xrun: ") + (engine_.xrun() ? "SIM" : "não"),
                             juce::dontSendNotification);

    const bool noiseActive = lifecycle_.isNoiseActive();

    // "Medir →" só com ruído ligado, Auto-Gain parado E SEM clip: convergência
    // real — clip no microfone invalida a medição (o latch auto-limpa ~1,5 s
    // após o clip cessar; o fallback atenua o ruído até lá).
    if (measureBtn_ != nullptr)
        measureBtn_->setEnabled (noiseActive && ! autoGainRunning_ && ! engine_.clipped ());

    // Sincroniza o slider do NÍVEL DO RUÍDO com o valor real (inclui a
    // atenuação do fallback de clip), mas NUNCA quando o ruído está desligado
    // (o botão "Pink noise"/Voltar/X manda no nível).
    if (noiseLevelSlider_ != nullptr && noiseActive
        && ! noiseLevelSlider_->isMouseButtonDown())
    {
        const float lv = lifecycle_.noise().level();

        if (std::abs ((double) lv - noiseLevelSlider_->getValue()) > 0.0005)
            noiseLevelSlider_->setValue (lv, juce::dontSendNotification);
    }
}

//==============================================================================
// Etapa 1: seleção da saída física, Tipo, HPF/LPF, modo PEQ|GEQ|TEQ e Input.
//==============================================================================
void AutoEqWindow::showStage1()
{
    stage_ = Stage::Stage1;
    notifyMainLock();   // Etapas 1–3: interação com a janela principal BLOQUEADA
    refreshPhantomChannelStatus();   // status sincero do +48V (Off x canal lido)
    destroyContent();

    const auto contentArea = contentBounds();
    contentW_ = contentArea.getWidth();
    contentH_ = contentArea.getHeight();
    const int W = contentW_;
    const int H = contentH_;

    auto* panel = new juce::Component();

    auto* title = new juce::Label();
    title->setText (juce::String::fromUTF8 ("AutoEQ — Etapa 1: saídas e preparação"),
                    juce::dontSendNotification);
    title->setFont (juce::Font (16.0f, juce::Font::bold));
    title->setColour (juce::Label::textColourId, MixerTheme::textPrimary);
    panel->addAndMakeVisible (title);
    title->setBounds (20, 16, 600, 28);

    auto* outLabel = new juce::Label();
    outLabel->setText (juce::String::fromUTF8 ("Saída física:"), juce::dontSendNotification);
    outLabel->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (outLabel);
    outLabel->setBounds (20, 56, 120, 24);

    auto* outputBox = new juce::ComboBox();
    outputBox->setTooltip (juce::String::fromUTF8 (
        "Apenas saídas físicas reais (Main LR e Bus 1–6). O seletor PEQ|GEQ|TEQ do "
        "painel de EQ da saída fica sincronizado com esta escolha."));

    for (int i = 0; i < model_.numOutputs(); ++i)
        outputBox->addItem (model_.output (i).name, i + 1);

    outputBox->setSelectedItemIndex (juce::jlimit (0, model_.numOutputs() - 1, currentOutputIndex_),
                                     juce::dontSendNotification);
    outputBox->onChange = [this, outputBox] { onSelectOutput (outputBox->getSelectedItemIndex()); };
    panel->addAndMakeVisible (outputBox);
    outputBox->setBounds (150, 56, 200, 26);

    // "Tipo:": Full Range é o padrão na abertura e no reset
    // (AutoEqModel::reset()).
    auto* groupLabel = new juce::Label();
    groupLabel->setText (autoEqTypeLabel(), juce::dontSendNotification);
    groupLabel->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (groupLabel);
    groupLabel->setBounds (365, 56, 55, 24);

    auto& out = model_.outputRef (currentOutputIndex_);

    auto* groupBox = new juce::ComboBox();
    groupBox->addItem (juce::String::fromUTF8 ("Sub"), 1);
    groupBox->addItem (juce::String::fromUTF8 ("Grave"), 2);
    groupBox->addItem (juce::String::fromUTF8 ("Médio"), 3);
    groupBox->addItem (juce::String::fromUTF8 ("Agudo"), 4);
    groupBox->addItem (juce::String::fromUTF8 ("Full Range"), 5);
    groupBox->setSelectedItemIndex (autoEqTypeComboIndex (out.group),
                                    juce::dontSendNotification);
    groupBox->onChange = [this, groupBox]
    {
        model_.outputRef (currentOutputIndex_).group =
            autoEqGroupForTypeComboIndex (groupBox->getSelectedItemIndex());
    };
    panel->addAndMakeVisible (groupBox);
    groupBox->setBounds (425, 56, 170, 26);

    // HPF / LPF (desligados por padrão em Full Range).
    auto* hpfBtn = new juce::ToggleButton (juce::String::fromUTF8 ("HPF"));
    hpfBtn->setClickingTogglesState (true);
    hpfBtn->setToggleState (out.hpfOn, juce::dontSendNotification);
    hpfBtn->onClick = [this, hpfBtn] { model_.outputRef (currentOutputIndex_).hpfOn = hpfBtn->getToggleState(); };
    panel->addAndMakeVisible (hpfBtn);
    hpfBtn->setBounds (20, 96, 70, 26);

    auto* hpfSlider = new juce::Slider (juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
    hpfSlider->setRange (20.0, 400.0, 1.0);
    hpfSlider->setValue (out.hpfFreq);
    hpfSlider->setTextBoxIsEditable (false);
    hpfSlider->setColour (juce::Slider::textBoxTextColourId, MixerTheme::textPrimary);
    hpfSlider->onValueChange = [this, hpfSlider] { model_.outputRef (currentOutputIndex_).hpfFreq = hpfSlider->getValue(); };
    panel->addAndMakeVisible (hpfSlider);
    hpfSlider->setBounds (100, 96, 220, 26);

    auto* lpfBtn = new juce::ToggleButton (juce::String::fromUTF8 ("LPF"));
    lpfBtn->setClickingTogglesState (true);
    lpfBtn->setToggleState (out.lpfOn, juce::dontSendNotification);
    lpfBtn->onClick = [this, lpfBtn] { model_.outputRef (currentOutputIndex_).lpfOn = lpfBtn->getToggleState(); };
    panel->addAndMakeVisible (lpfBtn);
    lpfBtn->setBounds (340, 96, 70, 26);

    auto* lpfSlider = new juce::Slider (juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
    lpfSlider->setRange (2000.0, 20000.0, 10.0);
    lpfSlider->setValue (out.lpfFreq);
    lpfSlider->setTextBoxIsEditable (false);
    lpfSlider->setColour (juce::Slider::textBoxTextColourId, MixerTheme::textPrimary);
    lpfSlider->onValueChange = [this, lpfSlider] { model_.outputRef (currentOutputIndex_).lpfFreq = lpfSlider->getValue(); };
    panel->addAndMakeVisible (lpfSlider);
    lpfSlider->setBounds (420, 96, 250, 26);

    // Aviso de verificação do USB Send do canal RTA (tap + Mute corta o sinal).
    auto* rtaNote = new juce::Label();
    rtaNote->setText (juce::String::fromUTF8 (
        "Input (microfone): verifique se o USB Send está em tap \"+ Mute\" — nesse caso o "
        "sinal de medição não chega ao app e a medição falha."),
        juce::dontSendNotification);
    rtaNote->setColour (juce::Label::textColourId, MixerTheme::amber);
    rtaNote->setMinimumHorizontalScale (0.8f);
    panel->addAndMakeVisible (rtaNote);
    rtaNote->setBounds (20, 134, 690, 36);

    // Modo PEQ | GEQ | TEQ (sincronizado com o seletor do painel de EQ da saída).
    const auto currentMode = autoEqModeStore().modeFor (out.busIndex);
    model_.setMode (currentMode);

    auto* modeLabel = new juce::Label();
    modeLabel->setText (juce::String::fromUTF8 ("Modo de EQ:"), juce::dontSendNotification);
    modeLabel->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (modeLabel);
    modeLabel->setBounds (20, 184, 88, 24);

    auto* modeBox = new juce::ComboBox();
    modeBox->addItem (juce::String::fromUTF8 ("PEQ"), 1);
    modeBox->addItem (juce::String::fromUTF8 ("GEQ"), 2);
    modeBox->addItem (juce::String::fromUTF8 ("TEQ"), 3);
    modeBox->setSelectedId ((int) currentMode + 1, juce::dontSendNotification);
    modeBox->onChange = [this, modeBox]
    {
        const auto m = (AutoEqMode) (modeBox->getSelectedId() - 1);
        model_.setMode (m);
        autoEqModeStore().setModeFor (model_.output (currentOutputIndex_).busIndex, m);
    };
    panel->addAndMakeVisible (modeBox);
    modeBox->setBounds (110, 184, 92, 26);

    // -----------------------------------------------------------------------
    // Destino da correção: "GEQ da saída" (NATIVO — primário/padrão, escreve
    // no GEQ nativo de Main LR / Bus 1–6 via OSC real) ou "Slot FX"
    // (secundário, explícito). Console X32/M32 BLOQUEIA o destino nativo
    // (autoEqNativeAllowedModel). Trocar o destino invalida a medição/sequência.
    // -----------------------------------------------------------------------
    const bool nativeOK = nativeDestinationAllowed();

    auto* destLabel = new juce::Label();
    destLabel->setText (juce::String::fromUTF8 ("Destino:"), juce::dontSendNotification);
    destLabel->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (destLabel);
    destLabel->setBounds (212, 184, 56, 24);

    auto* destBox = new juce::ComboBox();
    destBox->addItem (autoEqDestinationLabel (AutoEqDestination::NativeGEQ), 1);
    destBox->addItem (autoEqDestinationLabel (AutoEqDestination::SlotFX), 2);
    destBox->setSelectedId (destination_ == AutoEqDestination::NativeGEQ ? 1 : 2,
                            juce::dontSendNotification);

    if (! nativeOK)
    {
        // X32/M32: destino nativo indisponível (protocolo OSC diferente).
        destBox->setItemEnabled (1, false);
        if (destination_ == AutoEqDestination::NativeGEQ)
            destBox->setSelectedId (2, juce::dontSendNotification);
    }

    destBox->setTooltip (juce::String::fromUTF8 (
        nativeOK
            ? "GEQ da saída: escreve no GEQ NATIVO de Main LR / Bus 1–6 ({out}/eq/{on,mode}, "
              "{out}/geq/{banda}) — destino primário. Slot FX: caminho secundário via slot de FX."
            : "Console X32/M32 detectado: o GEQ nativo de saída NÃO é suportado (protocolo OSC "
              "diferente). Use Slot FX."));
    destBox->onChange = [this, destBox]
    {
        const auto newDest = destBox->getSelectedId() == 2 ? AutoEqDestination::SlotFX
                                                           : AutoEqDestination::NativeGEQ;

        if (newDest != destination_)
        {
            // Trocar de destino invalida medição/sequência/snapshot (recomeça limpo).
            destination_ = newDest;
            hasMeasurement_ = false;
            lastMeasuredOutputIndex_ = -1;
            dualMeasuredL_ = false;
            dualMeasuredR_ = false;
            fxCorrL_.fill (0.0f);
            fxCorrR_.fill (0.0f);
            fxVerifyPending_ = false;
            nativeFlow_ = NativeFlow::Idle;
            nativeSnapshot_ = AutoEqNativeSnapshot {};
            nativeDeskModified_ = false;
            nativeApplied_ = false;
            nativeInsertAsked_ = false;
            nativeBusAsked_ = -99;
            nativeMeasureAfterReady_ = false;
            nativeApplyInFlight_ = false;
            nativeVerifyPending_ = false;
            nativeSendQueue_.clear();
            nativeSendBatchIdx_ = 0;
            nativeBadgeDetail_.clear();
            fxBadgeDetail_.clear();
            deskStatus_ = AutoEqDeskStatus::NotAppliedLocal;
            lastAppliedStatus_ = AutoEqDeskStatus::NotAppliedLocal;
            stage3BlockedHint_ = false;
            stage3ShowingResult_ = false;
        }

        // Reconstrói a Etapa 1 (mostra/esconde Slot FX + Modo FX + aviso).
        juce::Component::SafePointer<AutoEqWindow> safe (this);
        juce::MessageManager::callAsync ([safe]
        {
            if (safe != nullptr && safe->stage_ == Stage::Stage1)
                safe->showStage1();
        });
    };
    panel->addAndMakeVisible (destBox);
    destBox->setBounds (272, 184, 116, 26);

    if (destination_ == AutoEqDestination::SlotFX)
    {
        // Slot FX (FX 1..FX 4) + modo (Stereo/Dual Graphic EQ) — só no destino
        // Slot FX. A aplicação usa insert automático na saída selecionada.
        auto* fxSlotLabel = new juce::Label();
        fxSlotLabel->setText (juce::String::fromUTF8 ("Slot FX:"), juce::dontSendNotification);
        fxSlotLabel->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
        panel->addAndMakeVisible (fxSlotLabel);
        fxSlotLabel->setBounds (398, 184, 54, 24);

        auto* fxSlotBox = new juce::ComboBox();
        for (int i = 1; i <= kAutoEqFxSlots; ++i)
            fxSlotBox->addItem ("FX " + juce::String (i), i);
        fxSlotBox->setSelectedId (juce::jlimit (1, kAutoEqFxSlots, fxSlot_),
                                  juce::dontSendNotification);
        fxSlotBox->setTooltip (juce::String::fromUTF8 (
            "Slot de FX da MR18 usado na aplicação direta (Stereo/Dual Graphic EQ). "
            "Trocar o slot invalida o snapshot de Restore até novo readback."));
        fxSlotBox->onChange = [this, fxSlotBox]
        {
            fxSlot_ = juce::jlimit (1, kAutoEqFxSlots, fxSlotBox->getSelectedId());
            fxSnapshotTaken_ = false;
            fxCachedSnapshot_ = AutoEqFxSnapshot {};

            if (onRequestFxState)
                onRequestFxState (fxSlot_, fxBandParCount(), fxTargetBusIndex());
        };
        panel->addAndMakeVisible (fxSlotBox);
        fxSlotBox->setBounds (456, 184, 56, 26);

        auto* fxModeLabel = new juce::Label();
        fxModeLabel->setText (juce::String::fromUTF8 ("Modo FX:"), juce::dontSendNotification);
        fxModeLabel->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
        panel->addAndMakeVisible (fxModeLabel);
        fxModeLabel->setBounds (520, 184, 60, 24);

        auto* fxModeBox = new juce::ComboBox();
        fxModeBox->addItem (autoEqFxModeLabel (AutoEqFxMode::Stereo), 1);
        fxModeBox->addItem (autoEqFxModeLabel (AutoEqFxMode::Dual), 2);
        fxModeBox->setSelectedId (fxMode_ == AutoEqFxMode::Stereo ? 1 : 2,
                                  juce::dontSendNotification);
        fxModeBox->setTooltip (juce::String::fromUTF8 (
            "Stereo (L+R): um Graphic EQ de 31 bandas para o par. "
            "Dual (L e R separados): Dual Graphic EQ com curvas/faders independentes "
            "e medição com isolamento L/R (Etapa 3 exige as duas capturas)."));
        fxModeBox->onChange = [this, fxModeBox]
        {
            const auto newMode = fxModeBox->getSelectedId() == 2 ? AutoEqFxMode::Dual
                                                                 : AutoEqFxMode::Stereo;

            if (newMode != fxMode_)
            {
                fxMode_ = newMode;
                dualMeasuredL_ = false;
                dualMeasuredR_ = false;
                hasMeasurement_ = false;
                fxCorrL_.fill (0.0f);
                fxCorrR_.fill (0.0f);
                fxVerifyPending_ = false;
            }

            if (onRequestFxState)
                onRequestFxState (fxSlot_, fxBandParCount(), fxTargetBusIndex());
        };
        panel->addAndMakeVisible (fxModeBox);
        fxModeBox->setBounds (584, 184, 174, 26);
    }
    else
    {
        // Destino nativo: explica claramente por que "Dual (L e R separados)"
        // está indisponível (Main LR = 1 GEQ estéreo; Bus 1–6 = mono).
        auto* nativeNote = new juce::Label();
        nativeNote->setText (juce::String::fromUTF8 (
            "GEQ nativo — Main LR: 1 GEQ estéreo · Bus 1–6: mono. "
            "Dual (L e R separados) indisponível no destino nativo."),
            juce::dontSendNotification);
        nativeNote->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
        nativeNote->setMinimumHorizontalScale (0.7f);
        nativeNote->setJustificationType (juce::Justification::centredLeft);
        panel->addAndMakeVisible (nativeNote);
        nativeNote->setBounds (398, 184, 360, 24);
    }

    // Input (microfone): canal físico do microfone de medição.
    auto* rtaLabel = new juce::Label();
    rtaLabel->setText (autoEqInputLabel() + ":", juce::dontSendNotification);
    rtaLabel->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (rtaLabel);
    rtaLabel->setBounds (20, 224, 140, 24);

    // Input (microfone): OFF por padrão — leitura/medição de microfone ficam
    // bloqueadas até a escolha explícita de um canal (id 0 = Off → canal -1).
    auto* rtaBox = new juce::ComboBox();
    rtaBox->addItem (juce::String::fromUTF8 ("Off"), 0);
    for (int ch = 0; ch < 16; ++ch)
        rtaBox->addItem ("Canal " + juce::String (ch + 1).paddedLeft ('0', 2), ch + 1);
    rtaBox->addItem (juce::String::fromUTF8 ("Aux estéreo"), 17);
    rtaBox->setSelectedId (model_.rtaChannel() >= 16 ? 17 : model_.rtaChannel() + 1,
                           juce::dontSendNotification);
    rtaBox->setTooltip (juce::String::fromUTF8 (
        "Canal do Input (microfone) usado na medição. OFF por padrão: leitura e "
        "medição de microfone ficam bloqueadas até escolher um canal. Aux estéreo "
        "não tem pré-amplificador (sem ganho/48V)."));
    rtaBox->onChange = [this, rtaBox]
    {
        model_.setRtaChannel (rtaBox->getSelectedId() - 1);   // id 0 → -1 (Off)

        // Sincroniza o botão +48V com o estado REAL conhecido/recebido do OSC
        // (readback confirmado > último enviado/cacheado, com aviso) e pede a
        // LEITURA do novo canal (query; nunca SET automático). Com o Input em
        // Off não há canal que suportar pré — nada é pedido/enviado.
        refreshPhantomChannelStatus();

        if (model_.rtaChannel() >= 0 && onRequestPhantomState)
            onRequestPhantomState (model_.rtaChannel());

        refreshMeasurementGainControl();
    };
    panel->addAndMakeVisible (rtaBox);
    rtaBox->setBounds (165, 224, 130, 26);

    // +48V MANUAL ao lado do seletor do Input: botão de ESTADO dedicado (não
    // é caixa de seleção) — desligado esmaecido, ligado vermelho nítido.
    // Nunca é acionado pelo AutoEQ: só envia /headamp/NN/phantom (canal
    // físico 1..16) no clique explícito; desabilitado sem pré ou Input Off.
    auto* phantomBtn = new juce::TextButton ("48V");
    phantomBtn->setClickingTogglesState (true);
    phantomBtn->setColour (juce::TextButton::buttonOnColourId, MixerTheme::danger);
    phantomBtn->setColour (juce::TextButton::textColourOnId, juce::Colour (0xffffffff));
    phantomBtn->setColour (juce::TextButton::textColourOffId, MixerTheme::textTertiary);
    phantomBtn->setTooltip (juce::String::fromUTF8 (
        "Liga/desliga +48V manualmente no Input (microfone) via /headamp/NN/phantom (canal físico 1–16). "
        "O firmware não confirma o estado; se não mudar, acione na mesa ou no app oficial. "
        "Desabilitado com o Input em Off ou num canal sem pré-amplificador."));
    phantomBtn->setToggleState (phantomStateForChannel (model_.rtaChannel()), juce::dontSendNotification);
    phantomBtn->onClick = [this, phantomBtn]
    {
        handlePhantomToggle (phantomBtn->getToggleState());
    };
    phantomToggle_ = phantomBtn;
    panel->addAndMakeVisible (phantomBtn);
    phantomBtn->setBounds (300, 224, 70, 26);
    refreshPhantomToggle();   // estado + habilitação (pré disponível?)

    auto* phantomStatus = new juce::Label();
    phantomStatus->setFont (juce::Font (11.0f));
    phantomStatus->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    phantomStatus->setMinimumHorizontalScale (0.55f);
    phantomStatus->setJustificationType (juce::Justification::topLeft);
    phantomStatus->setText (phantomStatus_, juce::dontSendNotification);
    phantomStatusLabel_ = phantomStatus;
    panel->addAndMakeVisible (phantomStatus);
    phantomStatus->setBounds (20, 254, juce::jmax (200, W - 40), 34);

    // Controles manuais separados (visíveis/ajustáveis em TODAS as etapas):
    // ganho do Input (microfone) e nível do ruído rosa, sem depender do Auto-Gain.
    addMeasurementGainRow (panel, 296);
    addNoiseLevelRow (panel, 330);

    auto* nextBtn = new juce::TextButton (juce::String::fromUTF8 ("Preparar e avançar →"));
    nextBtn->setTooltip (juce::String::fromUTF8 (
        "Snapshot do estado atual (mix/on dos 16 canais, EQ/HPF/Gate/Comp do canal "
        "de medição e EQ por saída) antes de mutar os canais e preparar a medição. "
        "+48V não é alterado automaticamente."));
    nextBtn->onClick = [this]
    {
        // Snapshot + preparação (mute dos canais e EQ/HPF do canal de medição
        // off) — implementado pelo MainComponent via OSC real. +48V só é
        // alterado pelo botão manual 48V (nunca aqui).
        if (onPrepare)
            onPrepare();

        showStage2();
    };
    panel->addAndMakeVisible (nextBtn);
    nextBtn->setBounds (W - 220, H - 56, 200, 36);

    content_ = panel;
    addAndMakeVisible (content_);
    content_->setBounds (contentArea);   // abaixo da barra de título: não cobre o X

    startTimerHz (kUiTimerHz);
}

//==============================================================================
// Etapa 2: ruído rosa, Auto-Gain (só no ganho do Input) e medidores.
//==============================================================================
void AutoEqWindow::showStage2()
{
    stage_ = Stage::Stage2;
    notifyMainLock();   // Etapas 1–3: interação com a janela principal BLOQUEADA
    destroyContent();

    const auto contentArea = contentBounds();
    contentW_ = contentArea.getWidth();
    contentH_ = contentArea.getHeight();
    const int W = contentW_;
    const int H = contentH_;

    auto* panel = new juce::Component();

    auto* title = new juce::Label();
    title->setText (juce::String::fromUTF8 ("AutoEQ — Etapa 2: ruído rosa e Auto-Gain"),
                    juce::dontSendNotification);
    title->setFont (juce::Font (16.0f, juce::Font::bold));
    title->setColour (juce::Label::textColourId, MixerTheme::textPrimary);
    panel->addAndMakeVisible (title);
    title->setBounds (20, 16, 600, 28);

    // Botão ÚNICO toggle "Pink noise" — MESMO estilo/altura/presença do
    // "Auto-Gain" (juce::TextButton com clickingTogglesState, sem caixa de
    // seleção): desligado = tom neutro/discreto; ligado = mudança inequívoca
    // (fundo verde + texto escuro + indicador "●" no rótulo). 1º clique LIGA,
    // 2º clique PARA (kill-switch). O estado é sincronizado com o lifecycle
    // pelo timer e por start/stop (refreshPinkNoiseToggle). Gate de saída: só
    // liga com Main LR/Bus selecionado (autoEqPinkNoiseGateOpen).
    auto* noiseBtn = new juce::TextButton (juce::String::fromUTF8 ("Pink noise"));
    noiseBtn->setClickingTogglesState (true);
    noiseBtn->setColour (juce::TextButton::buttonOnColourId, MixerTheme::meterGreen);
    noiseBtn->setColour (juce::TextButton::textColourOnId, juce::Colour (0xff111318));
    noiseBtn->setColour (juce::TextButton::textColourOffId, MixerTheme::textSecondary);
    noiseBtn->setToggleState (lifecycle_.isNoiseActive(), juce::dontSendNotification);
    noiseBtn->setTooltip (autoEqPinkNoiseTooltip());
    noiseBtn->onClick = [this, noiseBtn]
    {
        // O ruído rosa é injeção LOCAL no Player: liga sempre no primeiro
        // clique (independe de OSC/readback/console). O zerar-para-flat do GEQ
        // nativo (snapshot → insert → flat → readback) roda ao iniciar a
        // medição (Etapa 3) e gateia APENAS a captura, nunca o ruído — assim
        // não há "cliques repetidos" nem ruído travado por readback lento.
        if (noiseBtn->getToggleState())
            startPinkNoise();
        else
            stopPinkNoise();

        refreshPinkNoiseToggle();
    };
    pinkNoiseToggle_ = noiseBtn;
    panel->addAndMakeVisible (noiseBtn);
    noiseBtn->setBounds (20, 60, 150, 34);   // mesma altura/geometria do Auto-Gain

    refreshPinkNoiseToggle();

    // Botão "Auto-Gain" (renomeado — sem o sufixo "~5 s"): PERMANECE visível
    // durante todo o ajuste com estado "em andamento" (fundo âmbar); clique
    // durante o ajuste CANCELA (o antigo botão "Parar / Cancelar" foi removido;
    // Voltar/X seguem com restore seguro).
    auto* agBtn = new juce::TextButton (juce::String::fromUTF8 ("Auto-Gain"));
    agBtn->setTooltip (autoEqAutoGainTooltip());
    agBtn->onClick = [this]
    {
        if (autoGainRunning_)
        {
            // Toggle: em andamento → cancela o ajuste (o ruído rosa continua —
            // para-lo é o botão "Pink noise"; Voltar/X cancelam os dois).
            // cancelAutoGain() já devolve o botão ao repouso.
            cancelAutoGain();

            autoGainReduced_ = autoGainStartDb_ > -900.0
                && engine_.autoGainGainDb() < autoGainStartDb_ - 0.01;

            if (onStatus)
                onStatus (juce::String::fromUTF8 (
                    "Auto-Gain cancelado. O ruído rosa continua — use o botão "
                    "'Pink noise' para pará-lo."));

            return;
        }

        onAutoGain();
    };
    autoGainBtn_ = agBtn;
    panel->addAndMakeVisible (agBtn);
    agBtn->setBounds (182, 60, 130, 34);

    if (autoGainBtnIdleColour_.getAlpha() == 0)
        autoGainBtnIdleColour_ = agBtn->findColour (juce::TextButton::buttonColourId);

    if (autoGainBtnIdleTextColour_.getAlpha() == 0)
        autoGainBtnIdleTextColour_ = agBtn->findColour (juce::TextButton::textColourOffId);

    rmsLabel_  = new juce::Label();
    clipLabel_ = new juce::Label();
    snrLabel_  = new juce::Label();
    xrunLabel_ = new juce::Label();

    for (auto* l : { rmsLabel_, clipLabel_, snrLabel_, xrunLabel_ })
    {
        l->setFont (MixerTheme::monoFont (12.0f, true));
        l->setColour (juce::Label::textColourId, MixerTheme::textPrimary);
        panel->addAndMakeVisible (l);
    }

    rmsLabel_->setText (juce::String::fromUTF8 ("RMS: -- dBFS"), juce::dontSendNotification);
    clipLabel_->setText (juce::String::fromUTF8 ("Clip: não"), juce::dontSendNotification);
    snrLabel_->setText (juce::String::fromUTF8 ("SNR: -- dB"), juce::dontSendNotification);
    xrunLabel_->setText (juce::String::fromUTF8 ("xrun: não"), juce::dontSendNotification);

    rmsLabel_->setBounds (20, 110, 220, 24);
    clipLabel_->setBounds (250, 110, 140, 24);
    snrLabel_->setBounds (400, 110, 160, 24);
    xrunLabel_->setBounds (570, 110, 140, 24);

    // Label informativo da Etapa 2: em repouso mostra o texto padrão; quando o
    // fallback de clip está ativo vira AVISO claro (âmbar) da sobrecarga no
    // microfone + atenuação gradual do nível do ruído rosa (updateClipFallback).
    auto* info = new juce::Label();
    info->setText (autoEqStage2InfoText(), juce::dontSendNotification);
    info->setFont (juce::Font (11.0f));
    info->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    info->setMinimumHorizontalScale (0.7f);
    panel->addAndMakeVisible (info);
    info->setBounds (20, 146, juce::jmax (200, W - 40), 34);
    stage2InfoLabel_ = info;

    // Input (microfone) + botão 48V manual também na Etapa 2.
    auto* rta2Label = new juce::Label();
    rta2Label->setText (autoEqInputLabel() + ":", juce::dontSendNotification);
    rta2Label->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (rta2Label);
    rta2Label->setBounds (20, 186, 140, 24);

    auto* rta2Box = new juce::ComboBox();
    rta2Box->addItem (juce::String::fromUTF8 ("Off"), 0);   // padrão: sem canal escolhido
    for (int ch = 0; ch < 16; ++ch)
        rta2Box->addItem ("Canal " + juce::String (ch + 1).paddedLeft ('0', 2), ch + 1);
    rta2Box->addItem (juce::String::fromUTF8 ("Aux estéreo"), 17);
    rta2Box->setSelectedId (model_.rtaChannel() >= 16 ? 17 : model_.rtaChannel() + 1,
                            juce::dontSendNotification);
    rta2Box->setEnabled (false);   // alterado só na Etapa 1 (antes do snapshot)
    panel->addAndMakeVisible (rta2Box);
    rta2Box->setBounds (165, 186, 130, 26);

    // +48V: botão de ESTADO dedicado (mesmo padrão da Etapa 1) — desligado
    // esmaecido, ligado vermelho nítido; desabilitado sem pré ou Input Off.
    auto* phantomBtn2 = new juce::TextButton ("48V");
    phantomBtn2->setClickingTogglesState (true);
    phantomBtn2->setColour (juce::TextButton::buttonOnColourId, MixerTheme::danger);
    phantomBtn2->setColour (juce::TextButton::textColourOnId, juce::Colour (0xffffffff));
    phantomBtn2->setColour (juce::TextButton::textColourOffId, MixerTheme::textTertiary);
    phantomBtn2->setTooltip (juce::String::fromUTF8 (
        "Liga/desliga +48V manualmente no Input (microfone) via /headamp/NN/phantom (canal físico 1–16). "
        "O firmware não confirma o estado; se não mudar, acione na mesa ou no app oficial. "
        "Desabilitado com o Input em Off ou num canal sem pré-amplificador."));
    phantomBtn2->setToggleState (phantomStateForChannel (model_.rtaChannel()), juce::dontSendNotification);
    phantomBtn2->onClick = [this, phantomBtn2]
    {
        handlePhantomToggle (phantomBtn2->getToggleState());
    };
    phantomToggle_ = phantomBtn2;
    panel->addAndMakeVisible (phantomBtn2);
    phantomBtn2->setBounds (300, 186, 70, 26);
    refreshPhantomToggle();   // estado + habilitação (pré disponível?)

    auto* phantomStatus2 = new juce::Label();
    phantomStatus2->setFont (juce::Font (11.0f));
    phantomStatus2->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    phantomStatus2->setMinimumHorizontalScale (0.55f);
    phantomStatus2->setJustificationType (juce::Justification::topLeft);
    phantomStatus2->setText (phantomStatus_, juce::dontSendNotification);
    phantomStatusLabel_ = phantomStatus2;
    panel->addAndMakeVisible (phantomStatus2);
    phantomStatus2->setBounds (20, 216, juce::jmax (200, W - 40), 30);

    // Ganho manual do Input e nível do ruído rosa: separados e sempre livres.
    addMeasurementGainRow (panel, 250);
    addNoiseLevelRow (panel, 284);

    levelLabel_ = new juce::Label();
    levelLabel_->setText (juce::String::fromUTF8 (
        lifecycle_.isNoiseActive() ? "Nível do ruído: ligado" : "Nível do ruído: desligado"),
        juce::dontSendNotification);
    levelLabel_->setFont (juce::Font (11.0f));
    levelLabel_->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (levelLabel_);
    levelLabel_->setBounds (20, 314, 300, 16);

    // Gráfico ao vivo: enviado (ruído rosa de referência) x captado (microfone),
    // 1/3 de oitava via pocketfft. Atualizado pelo timer a partir dos ring
    // buffers lock-free do Player.
    auto* graphHint = new juce::Label();
    graphHint->setText (juce::String::fromUTF8 (
        "RTA 1/3 de oitava: azul = ruído rosa enviado (referência) · verde = captado pelo microfone."),
        juce::dontSendNotification);
    graphHint->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    graphHint->setMinimumHorizontalScale (0.8f);
    panel->addAndMakeVisible (graphHint);
    graphHint->setBounds (20, 334, 690, 18);

    graph_ = new AutoEqGraphComponent();
    panel->addAndMakeVisible (graph_);
    graph_->setBounds (20, 354, juce::jmax (200, W - 40),
                       juce::jmax (90, H - 420));

    // Voltar SEMPRE no canto inferior esquerdo (mesma posição das Etapas 3/4),
    // alinhado à linha do botão de ação à direita — evita "saltos" entre telas.
    addBackButton (panel, 20, H - 56, 110, 36,
                   [this]
                   {
                       // Voltar à configuração: silencia o ruído e cancela o
                       // Auto-Gain na hora (nada continua soando na Etapa 1).
                       lifecycle_.panicStopPinkNoise();
                       cancelAutoGain();
                       // GEQ nativo: se a mesa foi alterada (flat p/ medir) e
                       // ainda NÃO aplicou, restaura o snapshot ao voltar.
                       maybeRestoreOnNavigate();
                       showStage1();
                   });

    measureBtn_ = new juce::TextButton (juce::String::fromUTF8 ("Medir →"));
    measureBtn_->setEnabled (lifecycle_.isNoiseActive());
    measureBtn_->onClick = [this]
    {
        stage3ShowingResult_ = false;
        showStage3();
    };
    panel->addAndMakeVisible (measureBtn_);
    measureBtn_->setBounds (W - 150, H - 56, 130, 36);

    content_ = panel;
    addAndMakeVisible (content_);
    content_->setBounds (contentArea);   // abaixo da barra de título: não cobre o X

    startTimerHz (kUiTimerHz);
}

//==============================================================================
// Etapa 3: medição da saída selecionada na Etapa 1.
//==============================================================================
void AutoEqWindow::showStage3()
{
    stage_ = Stage::Stage3;
    notifyMainLock();   // Etapas 1–3: interação com a janela principal BLOQUEADA
    stage3ShowingResult_ = false;
    destroyContent();

    const auto contentArea = contentBounds();
    contentW_ = contentArea.getWidth();
    contentH_ = contentArea.getHeight();
    const int W = contentW_;
    const int H = contentH_;

    auto* panel = new juce::Component();

    auto* title = new juce::Label();
    title->setText (juce::String::fromUTF8 ("AutoEQ — Etapa 3: medição da saída selecionada"),
                    juce::dontSendNotification);
    title->setFont (juce::Font (16.0f, juce::Font::bold));
    title->setColour (juce::Label::textColourId, MixerTheme::textPrimary);
    panel->addAndMakeVisible (title);
    title->setBounds (20, 16, 700, 28);

    const int outIdx = juce::jlimit (0, model_.numOutputs() - 1, currentOutputIndex_);
    const auto& out = model_.output (outIdx);

    auto* selectedLabel = new juce::Label();
    selectedLabel->setText (juce::String::fromUTF8 ("Saída selecionada na Etapa 1: ")
                                + out.name
                                + juce::String::fromUTF8 ("  ·  fila: ")
                                + juce::String ((int) model_.queue().size())
                                + juce::String::fromUTF8 (" saída(s)  ·  modo escolhido: ")
                                + autoEqModeName (model_.mode()),
                            juce::dontSendNotification);
    selectedLabel->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    selectedLabel->setMinimumHorizontalScale (0.7f);
    panel->addAndMakeVisible (selectedLabel);
    selectedLabel->setBounds (20, 52, juce::jmax (200, W - 40), 24);

    // Botão explícito: mede SOMENTE a saída já selecionada na Etapa 1. A
    // validação de divergência de EQ ocorre apenas no clique deste botão.
    // Modo Dual: duas capturas (L com R mudo; R com L mudo) via isolamento
    // do par USB de reprodução — a Etapa 4 só libera com L e R medidos.
    const bool dualMeasure = (fxMode_ == AutoEqFxMode::Dual);

    auto* measureBtn = new juce::TextButton (dualMeasure
                                                 ? juce::String::fromUTF8 ("Medir L e R: ") + out.name
                                                 : autoEqMeasureSelectedButtonLabel (out.name));
    measureBtn->setTooltip (juce::String::fromUTF8 (
        dualMeasure
            ? "Modo Dual: mede L e R separadamente (isola o par USB de reprodução "
              "por captura). A verificação do tipo de EQ ocorre somente aqui."
            : "Mede apenas a saída selecionada na Etapa 1. A verificação do tipo de EQ "
              "(PEQ/GEQ/TEQ) ocorre somente aqui, no clique."));
    measureBtn->onClick = [this] { startMeasurementForCurrentMode (currentOutputIndex_); };
    stage3MeasureBtn_ = measureBtn;
    panel->addAndMakeVisible (measureBtn);
    measureBtn->setBounds (20, 84, 320, 34);

    // Aviso de medição obrigatória ao lado do botão de medir (exibido quando
    // "Avançar" é clicado sem medição válida concluída para a saída).
    auto* stage3Hint = new juce::Label();
    stage3Hint->setFont (juce::Font (11.0f, juce::Font::bold));
    stage3Hint->setColour (juce::Label::textColourId, MixerTheme::amber);
    stage3Hint->setMinimumHorizontalScale (0.6f);
    stage3Hint->setJustificationType (juce::Justification::centredLeft);
    stage3Hint->setText (stage3BlockedHint_ ? autoEqStage3BlockedMessage() : juce::String(),
                         juce::dontSendNotification);
    stage3HintLabel_ = stage3Hint;
    panel->addAndMakeVisible (stage3Hint);
    stage3Hint->setBounds (350, 82, juce::jmax (120, W - 370), 38);

    // Controles manuais separados em TODAS as etapas.
    addMeasurementGainRow (panel, 128);
    addNoiseLevelRow (panel, 162);

    auto* graphHint = new juce::Label();
    graphHint->setText (juce::String::fromUTF8 (
        "RTA 1/3 de oitava (pocketfft): azul = ruído rosa enviado (referência) · "
        "verde = captado pelo microfone. Atualiza ao vivo durante a medição."),
        juce::dontSendNotification);
    graphHint->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    graphHint->setMinimumHorizontalScale (0.8f);
    panel->addAndMakeVisible (graphHint);
    graphHint->setBounds (20, 196, 690, 18);

    // Gráfico comparativo (enviado x captado), atualizado ao vivo e a cada medição.
    graph_ = new AutoEqGraphComponent();
    panel->addAndMakeVisible (graph_);
    graph_->setBounds (20, 216, juce::jmax (200, W - 40),
                       juce::jmax (100, H - 286));

    addBackButton (panel, 20, H - 56, 110, 36,
                   [this] { maybeRestoreOnNavigate(); showStage2(); });

    // Avançar exige medição válida da saída selecionada; sem ela, foca/abre o
    // fluxo de medição e NUNCA avança para uma Etapa 4 vazia.
    auto* nextBtn = new juce::TextButton (juce::String::fromUTF8 ("Avançar →"));
    nextBtn->onClick = [this] { onAdvanceFromStage3(); };
    panel->addAndMakeVisible (nextBtn);
    nextBtn->setBounds (W - 150, H - 56, 130, 36);

    content_ = panel;
    addAndMakeVisible (content_);
    content_->setBounds (contentArea);   // abaixo da barra de título: não cobre o X

    startTimerHz (kUiTimerHz);
}

//==============================================================================
// Etapa 3 — sub-estado: resultado da medição (OK / Refazer medição / Voltar).
// Ao confirmar OK, o ruído rosa é parado automaticamente na MESMA ação.
//==============================================================================
void AutoEqWindow::showStage3Result()
{
    stage_ = Stage::Stage3;
    stage3ShowingResult_ = true;
    destroyContent();

    const auto contentArea = contentBounds();
    contentW_ = contentArea.getWidth();
    contentH_ = contentArea.getHeight();
    const int W = contentW_;
    const int H = contentH_;

    auto* panel = new juce::Component();

    auto* title = new juce::Label();
    title->setText (juce::String::fromUTF8 ("AutoEQ — Etapa 3: resultado da medição"),
                    juce::dontSendNotification);
    title->setFont (juce::Font (16.0f, juce::Font::bold));
    title->setColour (juce::Label::textColourId, MixerTheme::textPrimary);
    panel->addAndMakeVisible (title);
    title->setBounds (20, 16, 700, 28);

    const int measuredIdx = lastMeasuredOutputIndex_ >= 0
                                ? lastMeasuredOutputIndex_
                                : juce::jlimit (0, model_.numOutputs() - 1, currentOutputIndex_);

    auto* resultLabel = new juce::Label();
    resultLabel->setText (juce::String::fromUTF8 ("Medição concluída: ")
                              + model_.output (measuredIdx).name
                              + juce::String::fromUTF8 (
                                    " — confirme OK para parar automaticamente o ruído rosa e "
                                    "ir à Etapa 4. Refazer medição mede a mesma saída; "
                                    "Voltar retorna à Etapa 2."),
                          juce::dontSendNotification);
    resultLabel->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    resultLabel->setMinimumHorizontalScale (0.65f);
    panel->addAndMakeVisible (resultLabel);
    resultLabel->setBounds (20, 52, juce::jmax (200, W - 40), 28);

    // Gráfico: Antes / Correção aplicada / Depois (estimada) da medição.
    graph_ = new AutoEqGraphComponent();
    panel->addAndMakeVisible (graph_);
    graph_->setBounds (20, 84, juce::jmax (200, W - 40),
                       juce::jmax (120, H - 214));

    if (hasMeasurement_)
        if (auto* graph = dynamic_cast<AutoEqGraphComponent*> (graph_))
            graph->setCorrection (beforeErrorDb_, correctionDb_, afterErrorDb_);

    // Controles manuais continuam visíveis/ajustáveis no sub-estado.
    addMeasurementGainRow (panel, H - 126);
    addNoiseLevelRow (panel, H - 92);

    const int btnY = H - 56;

    addBackButton (panel, 20, btnY, 110, 36,
                   [this] { maybeRestoreOnNavigate(); showStage2(); });

    auto* reMeasureBtn = new juce::TextButton (autoEqResultReMeasureLabel());
    reMeasureBtn->setTooltip (juce::String::fromUTF8 (
        "Refazer a medição da mesma saída selecionada (o ruído rosa permanece ligado até OK)."));
    reMeasureBtn->onClick = [this] { showStage3(); };
    panel->addAndMakeVisible (reMeasureBtn);
    reMeasureBtn->setBounds (W / 2 - 100, btnY, 200, 36);

    auto* okBtn = new juce::TextButton (autoEqResultOkLabel());
    okBtn->setTooltip (juce::String::fromUTF8 (
        "Confirma a medição: para o ruído rosa automaticamente nesta ação e vai à Etapa 4."));
    okBtn->onClick = [this] { confirmMeasurementResult(); };
    panel->addAndMakeVisible (okBtn);
    okBtn->setBounds (W - 150, btnY, 130, 36);

    content_ = panel;
    addAndMakeVisible (content_);
    content_->setBounds (contentArea);   // abaixo da barra de título: não cobre o X

    startTimerHz (kUiTimerHz);
}

//==============================================================================
// Etapa 4: Antes / Correção aplicada / Depois + 31 faders.
//==============================================================================
void AutoEqWindow::showStage4()
{
    stage_ = Stage::Stage4;
    notifyMainLock();   // Etapa 4: janela principal LIBERADA (play/pause + A/B)
    stage3ShowingResult_ = false;
    stage3BlockedHint_ = false;

    // OBRIGATÓRIO e INCONDICIONAL: toda transição para a Etapa 4 desliga o
    // ruído rosa na hora (kill-switch atômico + detach do Player), inclusive
    // vindo do OK, de advanceToStage(4) ou de um resize.
    lifecycle_.panicStopPinkNoise();
    cancelAutoGain();

    // Prime o readback do slot FX (snapshot de Restore + confirmação após
    // Aplicar). Só requisita uma vez enquanto o snapshot não foi capturado.
    if (onRequestFxState && ! fxSnapshotTaken_)
        onRequestFxState (fxSlot_, fxBandParCount(), fxTargetBusIndex());

    destroyContent();

    const auto contentArea = contentBounds();
    contentW_ = contentArea.getWidth();
    contentH_ = contentArea.getHeight();
    const int W = contentW_;
    const int H = contentH_;

    auto* panel = new juce::Component();

    // Modo Dual: duas colunas de 31 faders (L e R independentes) + seletor de
    // curva no gráfico. Stereo: coluna única (curva vale para L+R).
    const bool dual = (fxMode_ == AutoEqFxMode::Dual);

    auto* title = new juce::Label();
    title->setText (juce::String::fromUTF8 ("AutoEQ — Etapa 4: Antes / Correção aplicada / Depois"),
                    juce::dontSendNotification);
    title->setFont (juce::Font (16.0f, juce::Font::bold));
    title->setColour (juce::Label::textColourId, MixerTheme::textPrimary);
    panel->addAndMakeVisible (title);
    title->setBounds (20, 16, dual ? 470 : 650, 28);

    const int areaX = 20;
    const int areaW = juce::jmax (200, W - 40);

    // Faixa nativa do GEQ da mesa: -15 dB (corte) a +15 dB (reforço) — sem trava
    // artificial. maxBoostDb() é o teto físico (+15 dB) por padrão.
    const double boostMax = (double) model_.maxBoostDb();   // +15 dB (teto físico OSC)

    // Seletor de curva do gráfico (só Dual): L ou R.
    if (dual)
    {
        auto* curveL = new juce::TextButton (juce::String::fromUTF8 ("Curva L"));
        curveL->setTooltip (juce::String::fromUTF8 ("Mostra a curva Antes/Correção/Depois do lado esquerdo."));
        curveL->onClick = [this] { dualGraphSideR_ = false; updateStage4GraphCorrection(); };
        panel->addAndMakeVisible (curveL);
        curveL->setBounds (W - 190, 18, 85, 24);

        auto* curveR = new juce::TextButton (juce::String::fromUTF8 ("Curva R"));
        curveR->setTooltip (juce::String::fromUTF8 ("Mostra a curva Antes/Correção/Depois do lado direito."));
        curveR->onClick = [this] { dualGraphSideR_ = true; updateStage4GraphCorrection(); };
        panel->addAndMakeVisible (curveR);
        curveR->setBounds (W - 100, 18, 80, 24);
    }

    // Gráfico sobreposto Antes (captado) / Correção aplicada / Depois (estimada).
    const int graphY = 50;
    const int graphH = juce::jlimit (140, 240, H - 500);
    graph_ = new AutoEqGraphComponent();
    panel->addAndMakeVisible (graph_);
    graph_->setBounds (areaX, graphY, areaW, graphH);

    if (hasMeasurement_ || dualMeasuredL_ || dualMeasuredR_)
        updateStage4GraphCorrection();

    // Faders editáveis (correção por banda, -15..boostMax dB). Dual: duas colunas.
    const int colGap = dual ? 24 : 0;
    const int colW = dual ? juce::jmax (200, (areaW - colGap) / 2) : areaW;
    const int faderH = 110;
    const int rowY = graphY + graphH + 10;
    const int spacing = colW / 31;
    const int faderW = juce::jmax (6, juce::jmin (16, spacing - 4));

    // Rótulos das 31 bandas em DUAS fileiras alternadas (zero sobreposição de
    // largura mesmo na largura mínima de 760 px): a célula de cada fileira tem
    // o dobro do espaçamento entre bandas.
    const int labelsY = rowY + faderH + 4;
    const int labelRowH = 14;

    for (int side = 0; side < (dual ? 2 : 1); ++side)
    {
        const int colX = areaX + side * (colW + colGap);

        if (dual)
        {
            auto* sideLabel = new juce::Label();
            sideLabel->setText (side == 0 ? juce::String::fromUTF8 ("L (esquerdo)")
                                          : juce::String::fromUTF8 ("R (direito)"),
                                juce::dontSendNotification);
            sideLabel->setFont (juce::Font (12.0f, juce::Font::bold));
            sideLabel->setJustificationType (juce::Justification::centred);
            sideLabel->setColour (juce::Label::textColourId,
                                  side == 0 ? MixerTheme::focus : MixerTheme::meterGreen);
            panel->addAndMakeVisible (sideLabel);
            sideLabel->setBounds (colX, rowY - 18, colW, 16);
        }

        for (int b = 0; b < 31; ++b)
        {
            auto* slider = new juce::Slider (juce::Slider::LinearVertical, juce::Slider::NoTextBox);
            slider->setRange (-15.0, boostMax, 0.5);   // faixa nativa -15..+15 dB (sem trava +3)
            slider->setValue (side == 0 ? (double) fxCorrL_[(size_t) b]
                                        : (double) fxCorrR_[(size_t) b]);
            slider->setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            slider->setColour (juce::Slider::trackColourId, MixerTheme::focus);
            slider->setColour (juce::Slider::thumbColourId, MixerTheme::textPrimary);
            slider->onValueChange = [this, side, b, slider]
            {
                if (side == 0)
                {
                    fxCorrL_[(size_t) b] = (float) slider->getValue();
                    model_.setGeqGain (b, slider->getValue());   // compat. com o store GEQ
                }
                else
                {
                    fxCorrR_[(size_t) b] = (float) slider->getValue();
                }

                updateStage4GraphCorrection();
            };
            slider->setTooltip (juce::String (side == 0 ? "L · " : "R · ")
                                    + autoEqFormatBandLabel (b)
                                    + juce::String::fromUTF8 (" Hz — ")
                                    + juce::String (slider->getValue(), 1) + " dB");
            panel->addAndMakeVisible (slider);

            const int centerX = colX + (int) std::lround ((double) spacing * ((double) b + 0.5));
            slider->setBounds (centerX - faderW / 2, rowY, faderW, faderH);
        }

        const auto labelRects = autoEqLayoutBandLabels (colX, labelsY, colW, labelRowH, 2);

        for (const auto& r : labelRects)
        {
            auto* freqLabel = new juce::Label();
            freqLabel->setText (r.text, juce::dontSendNotification);
            freqLabel->setFont (MixerTheme::monoFont (9.0f, false));
            freqLabel->setJustificationType (juce::Justification::centred);
            freqLabel->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
            freqLabel->setInterceptsMouseClicks (false, false);
            panel->addAndMakeVisible (freqLabel);
            freqLabel->setBounds (r.x, r.y, r.w, r.h);
        }
    }

    // Rótulos claros das três curvas + estado do ruído.
    auto* legend = new juce::Label();
    legend->setText (juce::String::fromUTF8 (
        "Antes = resposta captada relativa à referência · Correção aplicada = 31 faders "
        "(faixa nativa -15 dB a +") + juce::String (boostMax, 0) + juce::String::fromUTF8 (
        " dB) · Depois = antes + correção (estimada)."),
        juce::dontSendNotification);
    legend->setFont (juce::Font (10.5f));
    legend->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    legend->setMinimumHorizontalScale (0.7f);
    panel->addAndMakeVisible (legend);
    legend->setBounds (areaX, labelsY + 2 * (labelRowH + 2) + 2, areaW, 18);

    // Controles manuais separados em TODAS as etapas.
    const int gainY = labelsY + 2 * (labelRowH + 2) + 24;
    addMeasurementGainRow (panel, gainY);
    addNoiseLevelRow (panel, gainY + 32);

    // Faixa persistente de status da mesa + duas linhas de controles/ações +
    // Voltar NO canto inferior esquerdo (mesma posição das Etapas 2/3/3-result).
    // Rodapé em 3 linhas: badge → A/B + auxiliares → Voltar + ações.
    const int badgeY = H - 110;
    const int abRowY = H - 88;
    const int actionsY = H - 44;

    // Badge/faixa persistente: "Mesa: ..." (atualizado em Aplicar, Aplicar e
    // fechar, Zerar, Bypass, A/B e Manter correção ao sair).
    auto* deskBadge = new juce::Label();
    deskBadge->setFont (juce::Font (11.5f, juce::Font::bold));
    deskBadge->setJustificationType (juce::Justification::centredLeft);
    deskBadge->setMinimumHorizontalScale (0.65f);
    deskBadge->setOpaque (true);
    deskBadge->setInterceptsMouseClicks (false, false);
    panel->addAndMakeVisible (deskBadge);
    deskBadge->setBounds (areaX, badgeY, areaW, 16);
    deskStatusLabel_ = deskBadge;

    // Seletor A/B EXCLUSIVO em dois segmentos (substitui o checkbox "A/B"):
    //  A (Original / Antes) · B (Corrigido / Depois) — destaque imediato.
    auto* abA = new AutoEqABSegment();
    abA->setButtonText (autoEqABSideLabel (AutoEqABSide::OriginalA));
    abA->setTooltip (juce::String::fromUTF8 (
        "A = Original / Antes: estado anterior à correção (sem a correção aplicada)."));
    abA->onClick = [this] { setAbSide (AutoEqABSide::OriginalA); };
    panel->addAndMakeVisible (abA);
    abA->setBounds (20, abRowY, 172, 30);
    abA_ = abA;

    auto* abB = new AutoEqABSegment();
    abB->setButtonText (autoEqABSideLabel (AutoEqABSide::CorrectedB));
    abB->setTooltip (juce::String::fromUTF8 (
        "B = Corrigido / Depois: estado com a correção aplicada (31 bandas)."));
    abB->onClick = [this] { setAbSide (AutoEqABSide::CorrectedB); };
    panel->addAndMakeVisible (abB);
    abB->setBounds (198, abRowY, 196, 30);
    abB_ = abB;

    auto* bypassBtn = new juce::ToggleButton (juce::String::fromUTF8 ("Bypass"));
    bypassBtn->setClickingTogglesState (true);
    bypassBtn->setToggleState (bypass_, juce::dontSendNotification);
    bypassBtn->onClick = [this, bypassBtn]
    {
        // Mantém o seletor A/B exclusivo sincronizado (Bypass = lado A).
        setAbSide (bypassBtn->getToggleState() ? AutoEqABSide::OriginalA
                                               : AutoEqABSide::CorrectedB);
    };
    bypassToggle_ = bypassBtn;
    panel->addAndMakeVisible (bypassBtn);
    bypassBtn->setBounds (402, abRowY, 72, 30);

    auto* zeroBtn = new juce::TextButton (juce::String::fromUTF8 ("Zerar"));
    zeroBtn->onClick = [this] { onReset(); };
    panel->addAndMakeVisible (zeroBtn);
    zeroBtn->setBounds (482, abRowY, 62, 30);

    auto* reBtn = new juce::TextButton (juce::String::fromUTF8 ("Re-medir"));
    reBtn->onClick = [this] { onReMeasure(); };
    panel->addAndMakeVisible (reBtn);
    reBtn->setBounds (552, abRowY, 84, 30);

    // Voltar à Etapa 3 (medição), preservando a última medição/curvas.
    // POSIÇÃO FIXA (20, H-56) — idêntica às Etapas 2/3/3-result (sem saltos
    // entre telas); a linha de ações à direita continua em actionsY.
    addBackButton (panel, 20, H - 56, 110, 36,
                   [this] { maybeRestoreOnNavigate(); showStage3(); });

    // Manter correção ao sair (se desmarcado, Aplicar e fechar restaura).
    auto* keepBtn = new juce::ToggleButton (juce::String::fromUTF8 ("Manter correção ao sair"));
    keepBtn->setClickingTogglesState (true);
    keepBtn->setToggleState (keepCorrection_, juce::dontSendNotification);
    keepBtn->onClick = [this, keepBtn]
    {
        keepCorrection_ = keepBtn->getToggleState();
        deskStatus_ = autoEqDeskStatusCurrent (lastAppliedStatus_, bypass_, keepCorrection_);
        updateDeskStatusUi();

        if (onStatus)
            onStatus (autoEqDeskStatusLabel (deskStatus_));
    };
    panel->addAndMakeVisible (keepBtn);
    // Deslocado à direita: o canto inferior esquerdo (20, H-56) é do Voltar,
    // em posição fixa em todas as etapas.
    keepBtn->setBounds (140, actionsY, 190, 30);

    // Aplicar (aplica/envia sem fechar, permitindo comparar em A/B) e
    // Aplicar e fechar (substitui o antigo botão de parar ruído no canto
    // inferior direito; respeita Manter correção ao sair e fecha com segurança).
    auto* applyBtn = new juce::TextButton (autoEqApplyLabel());
    applyBtn->setTooltip (juce::String::fromUTF8 (
        "Para o ruído rosa, aplica/envia a correção à mesa e mantém a janela aberta "
        "para comparar A/B."));
    applyBtn->onClick = [this] { applyCorrectionNow(); };
    panel->addAndMakeVisible (applyBtn);
    applyBtn->setBounds (W - 20 - 150 - 8 - 110, actionsY, 110, 32);

    auto* applyCloseBtn = new juce::TextButton (autoEqApplyAndCloseLabel());
    applyCloseBtn->setTooltip (juce::String::fromUTF8 (
        "Para o ruído rosa, aplica/envia a correção e fecha a janela com segurança. "
        "Se \"Manter correção ao sair\" estiver desmarcado, restaura antes de sair."));
    applyCloseBtn->onClick = [this] { onApplyAndClose(); };
    panel->addAndMakeVisible (applyCloseBtn);
    applyCloseBtn->setBounds (W - 20 - 150, actionsY, 150, 32);

    content_ = panel;
    addAndMakeVisible (content_);
    content_->setBounds (contentArea);   // abaixo da barra de título: não cobre o X

    refreshAbUi();
    updateDeskStatusUi();
    startTimerHz (kUiTimerHz);
}

//==============================================================================
// Callbacks.
//==============================================================================
void AutoEqWindow::onSelectOutput (int outputIndex)
{
    // Trocar de saída no meio: restaura o GEQ nativo da saída ANTERIOR antes
    // de trocar (snapshot lido; religa o insert se foi desligado para medir).
    // Após aplicar, respeita "Manter correção ao sair". Reseta a sequência
    // nativa para a nova saída.
    if (destination_ == AutoEqDestination::NativeGEQ && nativeDeskModified_
        && (! nativeApplied_ || ! keepCorrection_))
        restoreNativeToDesk();

    nativeFlow_ = NativeFlow::Idle;
    nativeSnapshot_ = AutoEqNativeSnapshot {};
    nativeInsertAsked_ = false;
    nativeBusAsked_ = -99;
    nativeMeasureAfterReady_ = false;
    nativeApplyInFlight_ = false;
    nativeVerifyPending_ = false;
    nativeSendQueue_.clear();
    nativeSendBatchIdx_ = 0;

    currentOutputIndex_ = juce::jlimit (0, model_.numOutputs() - 1, outputIndex);
    model_.setMode (autoEqModeStore().modeFor (model_.output (currentOutputIndex_).busIndex));

    if (onStatus)
        onStatus (juce::String::fromUTF8 ("Saída selecionada: ") + model_.output (currentOutputIndex_).name);

    // Reconstrói a Etapa 1 fora do callback do ComboBox para refletir Tipo,
    // HPF/LPF e modo do novo output selecionado sem destruir o emissor.
    juce::Component::SafePointer<AutoEqWindow> safe (this);
    juce::MessageManager::callAsync ([safe]
    {
        if (safe != nullptr && safe->stage_ == Stage::Stage1)
            safe->showStage1();
    });
}

void AutoEqWindow::onAutoGain()
{
    if (autoGainRunning_)
        return;

    const int ch = model_.rtaChannel();

    if (! autoEqMeasurementGainAvailable (ch))
    {
        const auto msg = juce::String::fromUTF8 (
            ch < 0
                ? "Auto-Gain indisponível: o Input (microfone) está em Off. Selecione um "
                  "canal físico 1–16 na Etapa 1 ou ajuste o ganho manualmente."
                : "Auto-Gain indisponível: o Input selecionado é o Aux estéreo (sem pré-amplificador). "
                  "Selecione um canal físico 1–16 ou ajuste o ganho manualmente.");
        showPhantomStatus (msg, true);

        if (onStatus)
            onStatus (msg);

        return;
    }

    // Junta uma thread anterior já finalizada, se houver.
    if (autoGainThread_.joinable())
        autoGainThread_.join();

    autoGainRunning_ = true;
    lastAutoGainAppliedDb_ = measurementGainForChannel (ch);
    autoGainStartDb_ = lastAutoGainAppliedDb_;   // referência p/ "ganho já reduzido"
    autoGainReduced_ = false;
    clipFallbackActive_ = false;                 // nova sessão de ajuste
    clipFallbackAtFloor_ = false;

    if (measureBtn_ != nullptr)
        measureBtn_->setEnabled (false);

    // Prepara o estado ANTES de lançar a thread (alvo = ganho do Input;
    // um Cancelar logo em seguida não é sobrescrito pelo início do runAutoGain).
    engine_.beginAutoGain (lastAutoGainAppliedDb_);

    // Roda em thread separada para não travar a UI (o Auto-Gain dorme em
    // fatias de 5 ms e o cancelamento faz join quase imediato).
    autoGainThread_ = std::thread ([this]
    {
        engine_.runAutoGain (48000.0, 5.0);
    });

    // Botão PERMANECE visível durante todo o ajuste (estado "em andamento":
    // fundo âmbar; clique cancela). O progresso numérico vai na linha de status.
    setAutoGainButtonRunning (true);

    if (onStatus)
        onStatus (juce::String::fromUTF8 (
            "Auto-Gain iniciado: ajustando apenas o ganho do Input (microfone) — "
            "sobe e desce até a captação convergir. Em clip, o nível do ruído "
            "rosa será atenuado gradualmente até o clip cessar."));
}

void AutoEqWindow::startMeasurementForCurrentMode (int outputIndex)
{
    // A medição usa sempre a saída selecionada na Etapa 1 (currentOutputIndex_);
    // o parâmetro mantém o dispatcher explícito para o fallback manual.
    (void) outputIndex;

    // Input (microfone) em Off: leitura E medição de microfone ficam
    // bloqueadas até a escolha explícita de um canal na Etapa 1.
    if (model_.rtaChannel() < 0)
    {
        if (onStatus)
            onStatus (juce::String::fromUTF8 (
                "Input (microfone) em Off: volte à Etapa 1 e escolha o canal do "
                "microfone antes de medir (leitura/medição bloqueadas)."));

        return;
    }

    // Destino nativo: snapshot → insert → flat → ruído → medir (assíncrono,
    // timeout 3 s; sem escrever se a leitura falhar). Sem diálogo "Já mudei —
    // Medir": o eq/mode é setado via OSC a partir do snapshot lido.
    if (destination_ == AutoEqDestination::NativeGEQ)
    {
        if (nativeFlow_ == NativeFlow::Ready)
        {
            if (! lifecycle_.isNoiseActive())
                startPinkNoise();

            performMeasurement (currentOutputIndex_);
        }
        else
        {
            nativeMeasureAfterReady_ = true;
            startNativeMeasureFlow();
        }
        return;
    }

    if (fxMode_ == AutoEqFxMode::Dual)
        onMeasureDual();
    else
        onMeasureSelectedOutput();
}

void AutoEqWindow::onMeasureDual()
{
    const int outIdx = currentOutputIndex_;

    if (outIdx < 0 || outIdx >= model_.numOutputs())
    {
        if (onStatus)
            onStatus (juce::String::fromUTF8 ("Saída inválida para medição."));
        return;
    }

    const auto& out = model_.output (outIdx);
    const auto chosen = model_.mode();
    const auto actual = autoEqModeStore().modeFor (out.busIndex);

    // Validação de divergência de EQ: SOMENTE aqui, no clique (mesma regra do
    // modo Stereo). Divergente → fallback manual; correto → sequências Dual.
    switch (autoEqEvaluateMeasureGate (outIdx, model_.numOutputs(), chosen, actual))
    {
        case AutoEqMeasureGate::InvalidOutput:
            if (onStatus)
                onStatus (juce::String::fromUTF8 ("Saída inválida para medição."));
            return;

        case AutoEqMeasureGate::ModeDiverged:
            onShowManualFallback (out.name, outIdx, chosen, actual);
            return;

        case AutoEqMeasureGate::Ready:
        default:
            startDualMeasurement();
            return;
    }
}

// Sequência Dual: captura L (USB R mudo) → captura R (USB L mudo) → repõe o
// par USB. Esperas curtas via Timer::callAfterDelay (message thread; nada de
// sleep) para o paridade de nível se estabilizar antes de cada captura.
void AutoEqWindow::startDualMeasurement()
{
    // Captura L: muta o lado direito do par USB de reprodução (canal físico 18,
    // índice 17). O par USB estéreo são os canais físicos 17/18 (índices
    // 16/17) — fonte do ruído rosa do AutoEQ.
    muteUsbSides (false, true);

    juce::Timer::callAfterDelay (450, [safe = juce::Component::SafePointer<AutoEqWindow> (this)]
    {
        if (safe == nullptr)
            return;

        safe->measureDualSide (false);

        // Captura R: repõe o lado direito e muta o esquerdo (canal físico 17).
        safe->muteUsbSides (true, false);

        juce::Timer::callAfterDelay (450, [safe2 = safe]
        {
            if (safe2 == nullptr)
                return;

            safe2->measureDualSide (true);
            safe2->muteUsbSides (false, false);   // repõe ambos os lados
            safe2->showStage3Result();
        });
    });
}

void AutoEqWindow::measureDualSide (bool rightSide)
{
    const int outIdx = currentOutputIndex_;

    if (outIdx < 0 || outIdx >= model_.numOutputs())
        return;

    auto m = engine_.measureOutput (outIdx, 8.0);

    if (! m.ok)
    {
        if (onStatus)
            onStatus (juce::String::fromUTF8 ("Falha ao medir a saída selecionada."));
        return;
    }

    lastMeasuredOutputIndex_ = outIdx;
    stage3BlockedHint_ = false;

    if (rightSide)
    {
        fxCorrR_ = m.correctionDb;
        dualBeforeR_ = m.beforeErrorDb;
        dualAfterR_ = m.afterErrorDb;
        dualMeasuredR_ = true;
    }
    else
    {
        fxCorrL_ = m.correctionDb;
        dualBeforeL_ = m.beforeErrorDb;
        dualAfterL_ = m.afterErrorDb;
        dualMeasuredL_ = true;
    }

    // Tela de resultado mostra a última captura; a curva única (gráfico de
    // resultado) reflete o lado medido por último.
    beforeErrorDb_ = rightSide ? dualBeforeR_ : dualBeforeL_;
    correctionDb_  = rightSide ? fxCorrR_     : fxCorrL_;
    afterErrorDb_  = rightSide ? dualAfterR_  : dualAfterL_;

    // Gate da Etapa 3 em Dual: só libera com L E R medidos da saída atual.
    hasMeasurement_ = autoEqDualMeasurementComplete (dualMeasuredL_, dualMeasuredR_)
                      && lastMeasuredOutputIndex_ == currentOutputIndex_;

    if (onStatus)
        onStatus (juce::String::fromUTF8 ("Medição Dual ")
                  + (rightSide ? "R" : "L")
                  + juce::String::fromUTF8 (hasMeasurement_
                                                ? " concluída (L e R prontos)."
                                                : " concluída — falta o outro lado."));
}

void AutoEqWindow::muteUsbSides (bool muteLeft, bool muteRight)
{
    // Par USB estéreo de reprodução: canais físicos 17/18 (índices 16/17).
    if (onSetChannelMute)
    {
        onSetChannelMute (16, muteLeft);
        onSetChannelMute (17, muteRight);
    }
}

void AutoEqWindow::onMeasureSelectedOutput()
{
    const int outIdx = currentOutputIndex_;

    if (outIdx < 0 || outIdx >= model_.numOutputs())
    {
        if (onStatus)
            onStatus (juce::String::fromUTF8 ("Saída inválida para medição."));
        return;
    }

    const auto& out = model_.output (outIdx);
    const auto chosen = model_.mode();
    const auto actual = autoEqModeStore().modeFor (out.busIndex);

    // Validação de divergência de EQ: SOMENTE aqui, no clique do botão de
    // medir a saída selecionada. Se já estiver correta, mede direto sem diálogo.
    switch (autoEqEvaluateMeasureGate (outIdx, model_.numOutputs(), chosen, actual))
    {
        case AutoEqMeasureGate::InvalidOutput:
            if (onStatus)
                onStatus (juce::String::fromUTF8 ("Saída inválida para medição."));
            return;

        case AutoEqMeasureGate::ModeDiverged:
            onShowManualFallback (out.name, outIdx, chosen, actual);
            return;

        case AutoEqMeasureGate::Ready:
        default:
            performMeasurement (outIdx);
            return;
    }
}

void AutoEqWindow::performMeasurement (int outputIndex)
{
    if (outputIndex < 0 || outputIndex >= model_.numOutputs())
        return;

    // Input (microfone) em Off: medição bloqueada até escolha explícita de
    // canal (cobre também a medição automática pós-flat e o botão da Etapa 3).
    if (model_.rtaChannel() < 0)
    {
        if (onStatus)
            onStatus (juce::String::fromUTF8 (
                "Input (microfone) em Off: volte à Etapa 1 e escolha o canal do "
                "microfone antes de medir (leitura/medição bloqueadas)."));

        return;
    }

    auto m = engine_.measureOutput (outputIndex, 8.0);

    if (! m.ok)
    {
        if (onStatus)
            onStatus (juce::String::fromUTF8 ("Falha ao medir a saída selecionada."));
        return;
    }

    lastMeasuredOutputIndex_ = outputIndex;
    stage3BlockedHint_ = false;
    applyMeasurement (m, outputIndex);
    showStage3Result();   // tela de conclusão: OK / Refazer medição / Voltar
}


// Aplica os ganhos GEQ calculados ao modelo e guarda as curvas da Etapa 4.
void AutoEqWindow::applyMeasurement (const AutoEqEngine::Measurement& m, int outputIndex)
{
    for (int b = 0; b < 31; ++b)
        model_.setGeqGain (b, m.correctionDb[(size_t) b]);

    // Guarda as curvas da Etapa 4 (Antes / Correção aplicada / Depois).
    hasMeasurement_ = true;
    sentDb_ = m.sentDb;
    capturedDb_ = m.capturedDb;
    beforeErrorDb_ = m.beforeErrorDb;
    correctionDb_ = m.correctionDb;
    afterErrorDb_ = m.afterErrorDb;

    // Correção do slot FX (Stereo: curva única vale para L e R).
    fxCorrL_ = m.correctionDb;
    fxCorrR_ = m.correctionDb;
    dualBeforeL_ = m.beforeErrorDb;
    dualAfterL_ = m.afterErrorDb;
    dualBeforeR_ = m.beforeErrorDb;
    dualAfterR_ = m.afterErrorDb;
    dualMeasuredL_ = true;
    dualMeasuredR_ = true;

    if (graph_ != nullptr && ! stage3ShowingResult_)
        if (auto* graph = dynamic_cast<AutoEqGraphComponent*> (graph_))
            graph->setSpectrum (m.sentDb, m.capturedDb);

    if (onStatus)
        onStatus (juce::String::fromUTF8 ("Medição concluída: ") + m.outputName);

    (void) outputIndex;
}

// Fallback manual: o firmware MR18 não expõe comutação PEQ|GEQ|TEQ nem EQ de
// saída por OSC confirmado — no clique de medir, se o EQ da saída estiver
// divergente do modo escolhido na Etapa 1, o app pede a troca manual.
void AutoEqWindow::onShowManualFallback (const juce::String& outputName, int outputIndex,
                                         AutoEqMode chosenMode, AutoEqMode outputMode)
{
    auto opts = juce::MessageBoxOptions()
                    .withTitle (juce::String::fromUTF8 ("AutoEQ — divergência no tipo de EQ"))
                    .withMessage (juce::String::fromUTF8 ("A saída ")
                                  + outputName
                                  + juce::String::fromUTF8 (" está com o EQ em ")
                                  + autoEqModeName (outputMode)
                                  + juce::String::fromUTF8 (", diferente do modo escolhido na Etapa 1 (")
                                  + autoEqModeName (chosenMode)
                                  + juce::String::fromUTF8 (
                                      ").\n\n"
                                      "A comutação PEQ | GEQ | TEQ da saída não é suportada via OSC "
                                      "nesta versão do app. Altere manualmente no app/mesa oficial e "
                                      "prossiga, ou use o PEQ nativo de 4 bandas do canal."))
                    .withButton (juce::String::fromUTF8 ("Já mudei — Medir"))
                    .withButton (juce::String::fromUTF8 ("Usar PEQ nativo"))
                    .withButton (autoEqBackButtonLabel());

    juce::AlertWindow::showAsync (opts, [safe = juce::Component::SafePointer<AutoEqWindow> (this),
                                         outputIndex, chosenMode] (int result)
    {
        if (safe == nullptr || outputIndex < 0 || outputIndex >= safe->model_.numOutputs())
            return;

        switch (autoEqFallbackAction (result))
        {
            case AutoEqFallbackAction::Proceed:      // "Já mudei — Medir"
                // Usuário confirmou a troca manual: sincroniza a saída alvo com
                // o modo escolhido na Etapa 1 e mede a saída selecionada
                // (Stereo: curva única; Dual: sequências L e R).
                if (autoEqModeStore().modeFor (safe->model_.output (outputIndex).busIndex) != chosenMode)
                    autoEqModeStore().setModeFor (safe->model_.output (outputIndex).busIndex, chosenMode);

                safe->startMeasurementForCurrentMode (outputIndex);
                break;

            case AutoEqFallbackAction::UseNativePeq: // "Usar PEQ nativo"
                safe->model_.setMode (AutoEqMode::PEQ);
                autoEqModeStore().setModeFor (safe->model_.output (outputIndex).busIndex,
                                              AutoEqMode::PEQ);

                if (safe->onStatus)
                    safe->onStatus (juce::String::fromUTF8 ("Modo PEQ nativo selecionado."));

                safe->startMeasurementForCurrentMode (outputIndex);
                break;

            case AutoEqFallbackAction::Cancel:       // "Voltar" — volta à Etapa 2 sem medir.
            default:
                safe->showStage2();
                break;
        }
    });
}

void AutoEqWindow::confirmMeasurementResult()
{
    // OK: para o ruído rosa AUTOMATICAMENTE na mesma ação (kill-switch atômico),
    // sem esperar fade-out, e segue para a Etapa 4 (showStage4() também
    // executa panicStop incondicional ao entrar na etapa).
    const bool silent = lifecycle_.confirmMeasurementOk();
    cancelAutoGain();
    applyNoiseStoppedUi();

    if (onStatus)
        onStatus (silent
            ? juce::String::fromUTF8 ("Medição confirmada (OK): ruído rosa parado automaticamente.")
            : juce::String::fromUTF8 ("Medição confirmada (OK)."));

    stage3ShowingResult_ = false;
    stage3BlockedHint_ = false;
    showStage4();
}

void AutoEqWindow::onReset()
{
    // Reset padrão: 31 bandas zeradas + todas as saídas de volta a Full Range
    // (HPF/LPF desligados), mantendo o canal de Input e o modo.
    model_.reset();

    fxCorrL_.fill (0.0f);
    fxCorrR_.fill (0.0f);
    dualMeasuredL_ = false;
    dualMeasuredR_ = false;

    // GEQ NATIVO (destino primário): Zerar também RESTAURA a mesa ao snapshot
    // lido (eq/mode + eq/on + 31 bandas; religa o insert se foi desligado para
    // medir) — restore seguro, honesto, sem estado inventado.
    if (destination_ == AutoEqDestination::NativeGEQ)
    {
        if (nativeDeskModified_)
            restoreNativeToDesk();   // define RestoredPending + badge + limpa persistência
        else
        {
            deskStatus_ = AutoEqDeskStatus::NotAppliedLocal;
            lastAppliedStatus_ = AutoEqDeskStatus::NotAppliedLocal;
            updateDeskStatusUi();
        }

        if (onStatus)
            onStatus (juce::String::fromUTF8 ("Correção zerada (31 bandas); Tipo = Full Range. ")
                      + autoEqDeskStatusLabel (deskStatus_));

        juce::Component::SafePointer<AutoEqWindow> safe (this);
        juce::MessageManager::callAsync ([safe]
        {
            if (safe != nullptr && safe->stage_ == Stage::Stage4)
                safe->showStage4();
        });
        return;
    }

    // Slot FX (secundário): Zerar zera as correções e restaura a mesa (snapshot
    // do slot ou GEQ flat + insert desligado).
    if (onSendFxStep && fxSnapshotTaken_)
        applyFxToDesk (true);

    // Badge persistente: se havia correção aplicada/enviada, o Zerar deixa a
    // mesa pendente de restauração; caso contrário segue apenas local.
    const auto next = autoEqDeskStatusOnReset (lastAppliedStatus_);
    lastAppliedStatus_ = (next == AutoEqDeskStatus::RestoredPending)
                             ? AutoEqDeskStatus::RestoredPending
                             : AutoEqDeskStatus::NotAppliedLocal;
    deskStatus_ = autoEqDeskStatusCurrent (lastAppliedStatus_, bypass_, keepCorrection_);

    if (onStatus)
        onStatus (juce::String::fromUTF8 ("Correção zerada (31 bandas); Tipo = Full Range. ")
                  + autoEqDeskStatusLabel (deskStatus_));

    // Reflete os faders zerados na Etapa 4 fora do callback do próprio botão
    // (nunca destrói o emissor dentro do onClick).
    juce::Component::SafePointer<AutoEqWindow> safe (this);
    juce::MessageManager::callAsync ([safe]
    {
        if (safe != nullptr && safe->stage_ == Stage::Stage4)
            safe->showStage4();
    });
}

void AutoEqWindow::onReMeasure()
{
    // Re-medir é uma nova medição: se o ruído foi parado automaticamente no OK,
    // religa o ruído rosa no setpoint manual antes de voltar à Etapa 3.
    stage3ShowingResult_ = false;
    stage3BlockedHint_ = false;

    if (! lifecycle_.isNoiseActive())
        startPinkNoise();

    showStage3();
}

//==============================================================================
// Etapa 3 → Etapa 4: medição obrigatória + panicStop incondicional.
//==============================================================================
void AutoEqWindow::onAdvanceFromStage3()
{
    if (stage_ != Stage::Stage3)
    {
        // Chamado de fora da Etapa 3 (ex.: advanceToStage(4)): mostra a
        // Etapa 3 antes de avaliar o gate.
        stage3ShowingResult_ = false;
        showStage3();
    }

    switch (autoEqEvaluateStage3Advance (hasMeasurement_, lastMeasuredOutputIndex_, currentOutputIndex_))
    {
        case AutoEqStage3Advance::BlockedNoMeasurement:
        {
            // NÃO avança com tela vazia: abre/foca o fluxo de medição da saída
            // selecionada (aviso claro + foco no botão de medir + disparo do
            // fluxo de medição na próxima volta da message loop).
            stage3BlockedHint_ = true;

            if (stage3HintLabel_ != nullptr)
            {
                stage3HintLabel_->setText (autoEqStage3BlockedMessage(), juce::dontSendNotification);
                stage3HintLabel_->setColour (juce::Label::textColourId, MixerTheme::amber);
            }

            if (onStatus)
                onStatus (autoEqStage3BlockedMessage());

            if (stage3MeasureBtn_ != nullptr)
                stage3MeasureBtn_->grabKeyboardFocus();

            juce::Component::SafePointer<AutoEqWindow> safe (this);
            juce::MessageManager::callAsync ([safe]
            {
                if (safe != nullptr && safe->stage_ == Stage::Stage3
                    && ! safe->stage3ShowingResult_)
                    safe->onMeasureSelectedOutput();
            });
            return;
        }

        case AutoEqStage3Advance::Allowed:
        default:
            stage3BlockedHint_ = false;
            showStage4();   // showStage4 sempre executa o panicStop incondicional
            return;
    }
}

//==============================================================================
// Etapa 4: seletor exclusivo A/B sincronizado com Bypass + badge da mesa.
//==============================================================================
void AutoEqWindow::setAbSide (AutoEqABSide side)
{
    abSide_ = side;
    bypass_ = (side == AutoEqABSide::OriginalA);

    // GEQ nativo: com a correção APLICADA, alternar A/B escreve no GEQ da
    // saída o snapshot (A = Original/Antes) ou a correção (B = Corrigido/
    // Depois). GEQ e TEQ compartilham os mesmos valores de banda ({out}/geq/...).
    if (destination_ == AutoEqDestination::NativeGEQ && nativeApplied_ && onSendEqSet)
    {
        const int bus = nativeSnapshot_.busIndex;

        for (int b = 0; b < 31; ++b)
        {
            const float osc01 = (side == AutoEqABSide::OriginalA)
                ? juce::jlimit (0.0f, 1.0f, nativeSnapshot_.gains[(size_t) b])
                : autoEqNativeGeqDbToOsc01 (fxCorrL_[(size_t) b]);

            onSendEqSet (autoEqNativeGeqAddress (bus, b), osc01, false);
        }

        onSendEqSet (autoEqNativeEqOnAddress (bus), 1.0f, true);   // GEQ ativo
    }

    // Atualiza imediatamente o estado ativo e o status da mesa (Bypass/A).
    deskStatus_ = autoEqDeskStatusCurrent (lastAppliedStatus_, bypass_, keepCorrection_);
    refreshAbUi();

    if (onStatus)
        onStatus (juce::String::fromUTF8 (bypass_ ? "A/B: A — Original / Antes (correção em bypass)."
                                                  : "A/B: B — Corrigido / Depois (correção ativa)."));
}

void AutoEqWindow::refreshAbUi()
{
    const bool originalA = (abSide_ == AutoEqABSide::OriginalA);

    if (auto* segA = dynamic_cast<AutoEqABSegment*> (abA_))
    {
        segA->setToggleState (originalA, juce::dontSendNotification);
        segA->setSelected (originalA);
    }

    if (auto* segB = dynamic_cast<AutoEqABSegment*> (abB_))
    {
        segB->setToggleState (! originalA, juce::dontSendNotification);
        segB->setSelected (! originalA);
    }

    if (bypassToggle_ != nullptr)
        bypassToggle_->setToggleState (bypass_, juce::dontSendNotification);

    if (auto* graph = dynamic_cast<AutoEqGraphComponent*> (graph_))
        graph->setAbActive (abSide_);

    updateDeskStatusUi();
}

//==============================================================================
// Etapa 4: Aplicar / Aplicar e fechar + badge persistente do status da mesa.
//==============================================================================
int AutoEqWindow::fxTargetBusIndex() const
{
    const int idx = juce::jlimit (0, model_.numOutputs() - 1, currentOutputIndex_);
    return model_.output (idx).busIndex;   // -1 = Main LR; 0..5 = Bus 1..6
}

int AutoEqWindow::fxBandParCount() const
{
    return fxMode_ == AutoEqFxMode::Dual ? 64 : 32;
}

void AutoEqWindow::updateStage4GraphCorrection()
{
    if (graph_ == nullptr)
        return;

    auto* graph = dynamic_cast<AutoEqGraphComponent*> (graph_);

    if (graph == nullptr)
        return;

    // Dual: curva do lado selecionado (toggle Curva L/R); Stereo: curva única.
    const bool showR = (fxMode_ == AutoEqFxMode::Dual) && dualGraphSideR_;

    graph->setCorrection (showR ? dualBeforeR_ : dualBeforeL_,
                          showR ? fxCorrR_     : fxCorrL_,
                          showR ? dualAfterR_  : dualAfterL_);
}

std::vector<juce::String> AutoEqWindow::sendFxSteps (const std::vector<AutoEqFxApplyStep>& steps,
                                                     int& sentCount)
{
    sentCount = 0;
    std::vector<juce::String> failed;

    for (const auto& s : steps)
    {
        const bool ok = onSendFxStep && onSendFxStep (s.address, s.value, s.asInt);

        if (ok)
            ++sentCount;
        else
            failed.push_back (s.address);   // endereço EXATO que falhou (OSC inativo/rejeitado)
    }

    return failed;
}

// Snapshot de Restore a partir do readback em cache do slot FX (tipo, bandas
// e insert). Sem readback da mesa, o snapshot fica vazio e o restore cai em
// GEQ flat + insert desligado (honesto — nunca inventa estado anterior).
void AutoEqWindow::refreshFxReadbackSnapshot()
{
    if (! onGetFxValue)
        return;

    AutoEqFxSnapshot snap;
    snap.slot = fxSlot_;
    snap.mode = fxMode_;

    float v = 0.0f;

    if (onGetFxValue (autoEqFxTypeAddress (fxSlot_), v))
    {
        snap.hasType = true;
        snap.typeValue = (int) std::lround (v);
    }

    const int bus = fxTargetBusIndex();
    const auto selAddr = bus < 0 ? autoEqLrInsertSelAddress() : autoEqBusInsertSelAddress (bus + 1);
    const auto onAddr  = bus < 0 ? autoEqLrInsertOnAddress()  : autoEqBusInsertOnAddress (bus + 1);
    float sel = 0.0f, on = 0.0f;
    const bool hasSel = onGetFxValue (selAddr, sel);
    const bool hasOn = onGetFxValue (onAddr, on);

    if (hasSel || hasOn)
    {
        snap.hasInsert = true;
        snap.insertSel = (int) std::lround (sel);
        snap.insertOn = on > 0.5f;
    }

    bool anyBand = false;

    for (int b = 0; b < 31; ++b)
    {
        if (onGetFxValue (autoEqFxParAddress (fxSlot_, autoEqFxBandParIndex (fxMode_, b, false)), v))
        {
            snap.gainsL[(size_t) b] = autoEqGeqOsc01ToDb (v);
            anyBand = true;
        }

        if (fxMode_ == AutoEqFxMode::Dual
            && onGetFxValue (autoEqFxParAddress (fxSlot_, autoEqFxBandParIndex (fxMode_, b, true)), v))
        {
            snap.gainsR[(size_t) b] = autoEqGeqOsc01ToDb (v);
            anyBand = true;
        }
    }

    snap.hasSnapshot = snap.hasType || snap.hasInsert || anyBand;
    fxCachedSnapshot_ = snap;
}

// Sequência completa de aplicação direta no slot FX: tipo do engine → bandas
// (clamp -15/+15 dB) → masters flat → insert sel → insert on na saída
// selecionada. Badge honesto: contagem de comandos enviados ou endereço EXATO
// falho; confirmação por readback (tipo + insert on) dentro de 3 s.
void AutoEqWindow::applyFxToDesk (bool restoring)
{
    const int bus = fxTargetBusIndex();
    const int parCount = fxBandParCount();

    // Snapshot para Restore ANTES de alterar (readback da mesa, se houver).
    if (! restoring && ! fxSnapshotTaken_)
    {
        refreshFxReadbackSnapshot();
        fxSnapshotTaken_ = true;
    }

    const auto steps = restoring
        ? autoEqBuildFxRestoreSteps (fxCachedSnapshot_, fxSlot_, bus)
        : autoEqBuildFxApplySteps (fxSlot_, fxMode_, fxCorrL_, fxCorrR_, bus,
                                   (float) model_.maxBoostDb());

    int sentCount = 0;
    const auto failed = sendFxSteps (steps, sentCount);

    fxBadgeDetail_ = autoEqDeskStatusFxDetail (sentCount, (int) steps.size(), failed);

    if (sentCount == 0)
    {
        // OSC inativo/rejeitado: badge honesto com os endereços exatos falhos
        // (nunca fingir sucesso).
        deskStatus_ = AutoEqDeskStatus::NotAppliedLocal;
        fxVerifyPending_ = false;
    }
    else if (restoring)
    {
        deskStatus_ = AutoEqDeskStatus::RestoredPending;
        lastAppliedStatus_ = AutoEqDeskStatus::RestoredPending;
        fxVerifyPending_ = false;
    }
    else
    {
        deskStatus_ = AutoEqDeskStatus::SentUnconfirmed;
        lastAppliedStatus_ = AutoEqDeskStatus::SentUnconfirmed;

        // Confirmação por readback: tipo esperado + insert on em até 3 s.
        fxVerifyPending_ = true;
        fxVerifyDeadlineMs_ = juce::Time::getMillisecondCounterHiRes() + 3000.0;

        if (onRequestFxState)
            onRequestFxState (fxSlot_, parCount, bus);
    }

    updateDeskStatusUi();

    if (onStatus)
        onStatus (juce::String::fromUTF8 (restoring ? "Restore FX slot: " : "Aplicar FX slot: ")
                  + autoEqDeskStatusLabel (deskStatus_)
                  + juce::String::fromUTF8 (" · ") + fxBadgeDetail_);
}

// Confirmação assíncrona via readback (/fx/N/type + insert on): upgrade para
// "Mesa: aplicado" quando a mesa confirma; senão, permanece "enviado sem
// confirmação" (honesto) após o prazo de 3 s.
void AutoEqWindow::verifyFxApplyReadback()
{
    if (! fxVerifyPending_ || ! onGetFxValue)
        return;

    const int bus = fxTargetBusIndex();
    const auto onAddr = bus < 0 ? autoEqLrInsertOnAddress() : autoEqBusInsertOnAddress (bus + 1);

    float typeV = 0.0f, onV = 0.0f;
    const bool hasType = onGetFxValue (autoEqFxTypeAddress (fxSlot_), typeV);
    const bool hasOn = onGetFxValue (onAddr, onV);

    if (hasType && hasOn
        && (int) std::lround (typeV) == autoEqFxTypeForMode (fxMode_)
        && onV > 0.5f)
    {
        fxVerifyPending_ = false;
        deskStatus_ = AutoEqDeskStatus::Applied;
        lastAppliedStatus_ = AutoEqDeskStatus::Applied;
        fxBadgeDetail_ += juce::String::fromUTF8 (" · tipo+insert confirmados via readback");
        updateDeskStatusUi();

        if (onStatus)
            onStatus (juce::String::fromUTF8 (
                "AutoEQ: correção CONFIRMADA na mesa (readback /fx/type + insert on)."));
        return;
    }

    if (juce::Time::getMillisecondCounterHiRes() > fxVerifyDeadlineMs_)
    {
        fxVerifyPending_ = false;   // permanece SentUnconfirmed (sem confirmação)
        fxBadgeDetail_ += juce::String::fromUTF8 (" · sem confirmação de readback");
        updateDeskStatusUi();
    }
}

//==============================================================================
// GEQ NATIVO da saída (Main LR / Bus 1–6) — destino PRIMÁRIO do AutoEQ.
// Sequência obrigatória: snapshot assíncrono (33 leituras, timeout 3 s, sem
// escrever) → aviso de insert → zerar flat + readback → ruído rosa. Aplicar:
// lotes via timer + reverificação (tolerância 0,25 dB) + reenvio das
// divergentes (≤2x). Restore seguro em Cancelar/Voltar/Zerar/erro/fechar/Quit.
// Tudo na message thread (Timer 30 Hz), sem sleep/lock/I/O na audio thread.
//==============================================================================
int AutoEqWindow::nativeBusIndex() const
{
    const int idx = juce::jlimit (0, model_.numOutputs() - 1, currentOutputIndex_);
    return model_.output (idx).busIndex;   // -1 = Main LR; 0..5 = Bus 1..6
}

bool AutoEqWindow::nativeDestinationAllowed() const
{
    // Console X32/M32 BLOQUEIA o destino nativo (protocolo OSC diferente).
    if (onGetConsoleModel)
        return autoEqNativeAllowedModel (onGetConsoleModel ());
    return true;   // modelo desconhecido: permite (a janela trata com cautela)
}

// Lê as 33 posições (eq/on, eq/mode, 31 bandas) do cache de readback; o insert
// é lido à parte. Devolve true quando TODAS as 33 chegaram (snapshot completo).
bool AutoEqWindow::readNativeSnapshot()
{
    if (! onGetOutputEqValue)
        return false;

    const int bus = nativeSnapshot_.busIndex;
    float v = 0.0f;
    int count = 0;

    if (onGetOutputEqValue (autoEqNativeEqOnAddress (bus), v))
    {
        nativeSnapshot_.eqOn = (int) std::lround (v);
        ++count;
    }

    if (onGetOutputEqValue (autoEqNativeEqModeAddress (bus), v))
    {
        nativeSnapshot_.eqMode = (int) std::lround (v);
        ++count;
    }

    for (int b = 0; b < 31; ++b)
        if (onGetOutputEqValue (autoEqNativeGeqAddress (bus, b), v))
        {
            nativeSnapshot_.gains[(size_t) b] = v;
            ++count;
        }

    if (onGetOutputEqValue (autoEqNativeInsertOnAddress (bus), v))
    {
        nativeSnapshot_.hasInsert = true;
        nativeSnapshot_.insertOn = ((int) std::lround (v)) != 0;
    }

    nativeSnapshot_.readCount = count;
    nativeSnapshot_.complete = (count >= 33);
    return nativeSnapshot_.complete;
}

// Persiste o snapshot em AppSettings (recuperação pós-queda) ANTES de zerar.
void AutoEqWindow::persistNativeSnapshot()
{
    if (onPersistNativeSnapshot && nativeSnapshot_.isComplete())
        onPersistNativeSnapshot (autoEqNativeSnapshotToString (nativeSnapshot_));
}

void AutoEqWindow::abortNativeFlow (const juce::String& msg)
{
    nativeFlow_ = NativeFlow::Idle;
    nativeSendQueue_.clear();
    nativeSendBatchIdx_ = 0;
    nativeApplyInFlight_ = false;
    nativeVerifyPending_ = false;
    nativeMeasureAfterReady_ = false;

    // Restore seguro em ERRO: se a mesa PODE ter sido alterada (já enviámos
    // passos de flat — nativeDeskModified_), devolve o snapshot lido antes de
    // abortar (eq/mode + eq/on + 31 bandas; religa o insert se foi desligado
    // para medir). Idempotente: com nativeDeskModified_ falso nada é feito
    // (ex.: timeout de snapshot — nesse caso nada foi escrito na mesa).
    if (destination_ == AutoEqDestination::NativeGEQ && nativeDeskModified_ && ! nativeApplied_)
        restoreNativeToDesk();

    if (onStatus)
        onStatus (msg);
}

// Dispara a sequência de preparação nativa (snapshot → insert → flat → ruído).
void AutoEqWindow::startNativeMeasureFlow()
{
    if (nativeFlow_ != NativeFlow::Idle && nativeFlow_ != NativeFlow::Ready)
        return;   // já em andamento

    // Nunca fotografa uma mesa que SABEMOS que alterámos: se uma tentativa
    // anterior deixou o GEQ flat sem aplicar (nativeDeskModified_), restaura o
    // snapshot primeiro — caso contrário o novo snapshot capturaria o flat e o
    // EQ original da saída se perderia. restoreNativeToDesk() já devolve o
    // fluxo a Idle; a sequência recomeça limpa logo abaixo.
    if (destination_ == AutoEqDestination::NativeGEQ && nativeDeskModified_ && ! nativeApplied_)
        restoreNativeToDesk();

    const int bus = nativeBusIndex();
    nativeSnapshot_ = AutoEqNativeSnapshot {};
    nativeSnapshot_.busIndex = bus;
    nativeInsertAsked_ = (nativeBusAsked_ == bus);   // já perguntado nesta saída?
    nativeFlow_ = NativeFlow::Snapshot;
    nativeDeadlineMs_ = juce::Time::getMillisecondCounterHiRes() + 3000.0;

    if (onRequestOutputEqState)
        onRequestOutputEqState (bus);

    if (onStatus)
        onStatus (juce::String::fromUTF8 (
            "AutoEQ: lendo o EQ nativo da saída (snapshot de 33 posições)..."));
}

// Máquina de estados da sequência nativa (chamada pelo timerCallback).
void AutoEqWindow::advanceNativeFlow()
{
    if (destination_ != AutoEqDestination::NativeGEQ || ! onSendEqSet)
        return;

    const double now = juce::Time::getMillisecondCounterHiRes();

    switch (nativeFlow_)
    {
        case NativeFlow::Idle:
        case NativeFlow::Ready:
            return;

        case NativeFlow::Snapshot:
            if (readNativeSnapshot())
            {
                persistNativeSnapshot();
                // autoEqModeStore + combo refletem o eq/mode LIDO da mesa.
                const auto deskMode = nativeSnapshot_.eqMode == kAutoEqNativeModeTeq
                                          ? AutoEqMode::TEQ
                                          : (nativeSnapshot_.eqMode == kAutoEqNativeModePeq
                                                 ? AutoEqMode::PEQ : AutoEqMode::GEQ);
                autoEqModeStore().setModeFor (nativeSnapshot_.busIndex, deskMode);
                model_.setMode (deskMode);
                nativeFlow_ = NativeFlow::InsertWarn;
            }
            else if (now >= nativeDeadlineMs_)
            {
                abortNativeFlow (juce::String::fromUTF8 (
                    "AutoEQ: não foi possível ler o EQ nativo da saída em 3 s (snapshot "
                    "incompleto). Nada foi alterado na mesa — verifique a conexão OSC."));
            }
            return;

        case NativeFlow::InsertWarn:
        {
            // Insert ativo? Avisa antes de medir; NÃO desliga sem confirmação.
            if (nativeSnapshot_.hasInsert && nativeSnapshot_.insertOn && ! nativeInsertAsked_)
            {
                nativeInsertAsked_ = true;
                nativeBusAsked_ = nativeSnapshot_.busIndex;

                auto opts = juce::MessageBoxOptions()
                    .withTitle (juce::String::fromUTF8 ("AutoEQ — insert ativo na saída"))
                    .withMessage (juce::String::fromUTF8 (
                        "O insert de FX desta saída está LIGADO e pode colorir a medição.\n\n"
                        "Desligar o insert antes de medir? (Não desligamos sem a sua confirmação.)"))
                    .withButton (juce::String::fromUTF8 ("Desligar insert e medir"))
                    .withButton (juce::String::fromUTF8 ("Medir com insert ligado"))
                    .withButton (juce::String::fromUTF8 ("Cancelar"));

                nativeFlow_ = NativeFlow::Idle;   // pausa até o usuário responder
                juce::Component::SafePointer<AutoEqWindow> safe (this);

                juce::AlertWindow::showAsync (opts, [safe] (int result)
                {
                    if (safe == nullptr)
                        return;

                    if (result == 2)   // Cancelar
                    {
                        safe->abortNativeFlow (juce::String::fromUTF8 (
                            "AutoEQ: medição cancelada (insert ativo na saída)."));
                        return;
                    }

                    if (result == 0)   // Desligar insert e medir
                        safe->onSendEqSet (autoEqNativeInsertOnAddress (safe->nativeSnapshot_.busIndex),
                                           0.0f, true);

                    // Zerar para flat + readback (confirmar antes do ruído).
                    // A mesa é marcada como MODIFICADA já no ENVIO do flat (não
                    // só na confirmação): se o readback falhar/estourar o timeout,
                    // abortNativeFlow restaura o snapshot — a mesa nunca fica
                    // flat sem restauração garantida.
                    safe->nativeFlow_ = NativeFlow::FlatZero;
                    safe->nativeDeskModified_ = true;
                    safe->nativeDeadlineMs_ = juce::Time::getMillisecondCounterHiRes() + 3000.0;

                    for (const auto& s : autoEqBuildNativeFlatSteps (safe->nativeSnapshot_.busIndex))
                        safe->onSendEqSet (s.address, s.value, s.asInt);

                    if (safe->onRequestOutputEqState)
                        safe->onRequestOutputEqState (safe->nativeSnapshot_.busIndex);
                });
                return;
            }

            // Sem insert (ou já perguntado nesta saída): zerar para flat.
            // Marcada como MODIFICADA já no ENVIO (ver comentário no caminho
            // assíncrono do diálogo de insert): timeout → abort restaura.
            nativeFlow_ = NativeFlow::FlatZero;
            nativeDeskModified_ = true;
            nativeDeadlineMs_ = now + 3000.0;

            for (const auto& s : autoEqBuildNativeFlatSteps (nativeSnapshot_.busIndex))
                onSendEqSet (s.address, s.value, s.asInt);

            if (onRequestOutputEqState)
                onRequestOutputEqState (nativeSnapshot_.busIndex);
            return;
        }

        case NativeFlow::FlatZero:
            // Confirma por readback que o GEQ está flat; só então liga o ruído.
            if (nativeFlatConfirmed())
            {
                nativeDeskModified_ = true;
                nativeApplied_ = false;
                nativeFlow_ = NativeFlow::Ready;

                if (onStatus)
                    onStatus (juce::String::fromUTF8 (
                        "AutoEQ: GEQ da saída zerado (flat) e confirmado por readback. "
                        "Ligando o ruído rosa..."));

                startPinkNoise();

                // Medir automaticamente (se pedido na Etapa 3) após o buffer encher.
                if (nativeMeasureAfterReady_)
                {
                    nativeMeasureAfterReady_ = false;
                    juce::Component::SafePointer<AutoEqWindow> safe (this);
                    juce::Timer::callAfterDelay (700, [safe]
                    {
                        if (safe != nullptr && safe->stage_ == Stage::Stage3)
                            safe->performMeasurement (safe->currentOutputIndex_);
                    });
                }
            }
            else if (now >= nativeDeadlineMs_)
            {
                abortNativeFlow (juce::String::fromUTF8 (
                    "AutoEQ: o GEQ da saída não foi confirmado flat por readback em 3 s. "
                    "Nada foi medido — verifique a conexão OSC."));
            }
            return;
    }
}

// Readback: GEQ flat confirmado (31 bandas ≈ 0 dB, mode GEQ, on 1).
bool AutoEqWindow::nativeFlatConfirmed()
{
    if (! onGetOutputEqValue)
        return false;

    const int bus = nativeSnapshot_.busIndex;
    float v = 0.0f;
    int flat = 0;

    for (int b = 0; b < 31; ++b)
        if (onGetOutputEqValue (autoEqNativeGeqAddress (bus, b), v)
            && std::abs (autoEqNativeGeqOsc01ToDb (v)) <= 0.25f)
            ++flat;

    float onV = 0.0f, modeV = 0.0f;
    const bool onOk = onGetOutputEqValue (autoEqNativeEqOnAddress (bus), onV)
                      && (int) std::lround (onV) == 1;
    const bool modeOk = onGetOutputEqValue (autoEqNativeEqModeAddress (bus), modeV)
                        && (int) std::lround (modeV) == kAutoEqNativeModeGeq;

    return flat == 31 && onOk && modeOk;
}

// Enfileira passos de APLICAÇÃO (drenados em lotes pelo timerCallback, sem
// sleep). Usado só pelo applyNativeToDesk (a fila de medição é síncrona).
void AutoEqWindow::sendNativeSteps (const std::vector<AutoEqNativeStep>& steps)
{
    nativeSendQueue_ = steps;
    nativeSendBatchIdx_ = 0;
}

// APLICAR no GEQ nativo: enfileira o plano (31 bandas + mode + on); o timer
// drena em lotes, pede readback e reverifica (verifyNativeApply).
void AutoEqWindow::applyNativeToDesk()
{
    if (! onSendEqSet)
        return;

    const int bus = nativeBusIndex();
    sendNativeSteps (autoEqBuildNativeApplySteps (bus, model_.mode(), fxCorrL_, (float) model_.maxBoostDb()));
    nativeApplyInFlight_ = true;
    nativeVerifyPending_ = false;
    nativeResendRoundsLeft_ = 2;
    nativeVerifyBad_.clear();
    nativeDeskModified_ = true;
    nativeApplied_ = false;
    nativeFlow_ = NativeFlow::Idle;

    if (onStatus)
        onStatus (juce::String::fromUTF8 ("AutoEQ: aplicando a correção no GEQ nativo (")
                  + model_.output (juce::jlimit (0, model_.numOutputs() - 1, currentOutputIndex_)).name
                  + ")...");
}

// Reverificação da aplicação: lê as 33 posições, compara (tolerância 0,25 dB)
// e reenvia SOMENTE as divergentes (até 2x). Status honesto no fim.
void AutoEqWindow::verifyNativeApply()
{
    if (! onGetOutputEqValue)
        return;

    const int bus = nativeBusIndex();
    const auto expected = autoEqBuildNativeApplySteps (bus, model_.mode(), fxCorrL_, (float) model_.maxBoostDb());
    std::vector<juce::String> divergent;
    int confirmed = 0;
    float v = 0.0f;

    for (const auto& s : expected)
    {
        if (! onGetOutputEqValue (s.address, v))
        {
            divergent.push_back (s.address);
            continue;
        }

        const bool ok = s.asInt
            ? ((int) std::lround (v) == (int) std::lround (s.value))
            : (std::abs (autoEqNativeGeqOsc01ToDb (v) - autoEqNativeGeqOsc01ToDb (s.value)) <= 0.25f);

        if (ok)
            ++confirmed;
        else
            divergent.push_back (s.address);
    }

    nativeVerifyConfirmed_ = confirmed;
    nativeVerifyBad_ = divergent;

    if (divergent.empty())
    {
        // Todas as 33 confirmadas → APLICADO.
        nativeVerifyPending_ = false;
        nativeApplied_ = true;
        deskStatus_ = AutoEqDeskStatus::Applied;
        lastAppliedStatus_ = AutoEqDeskStatus::Applied;
        nativeBadgeDetail_ = autoEqNativeVerifyDetail (confirmed, (int) expected.size(), {});
        updateDeskStatusUi();

        if (onClearNativeSnapshot)
            onClearNativeSnapshot();   // correção confirmada → limpa pendência pós-queda

        if (onStatus)
            onStatus (juce::String::fromUTF8 ("AutoEQ: correção CONFIRMADA na mesa. ")
                      + nativeBadgeDetail_);
        return;
    }

    // Há divergentes: reenvia SOMENTE elas, até 2 vezes.
    if (nativeResendRoundsLeft_ > 0)
    {
        --nativeResendRoundsLeft_;

        std::vector<AutoEqNativeStep> resend;
        for (const auto& addr : divergent)
            for (const auto& s : expected)
                if (s.address == addr) { resend.push_back (s); break; }

        sendNativeSteps (resend);
        nativeApplyInFlight_ = true;
        nativeVerifyPending_ = false;   // o timer drena e reagenda a verificação
        if (onRequestOutputEqState)
            onRequestOutputEqState (bus);
        return;
    }

    // Esgotados os reenvios: status honesto com os endereços EXATOS.
    nativeVerifyPending_ = false;
    nativeApplied_ = false;
    deskStatus_ = AutoEqDeskStatus::SentUnconfirmed;
    lastAppliedStatus_ = AutoEqDeskStatus::SentUnconfirmed;
    nativeBadgeDetail_ = autoEqNativeVerifyDetail (confirmed, (int) expected.size(), divergent);
    updateDeskStatusUi();

    if (onStatus)
        onStatus (juce::String::fromUTF8 ("AutoEQ: ") + autoEqDeskStatusLabel (deskStatus_)
                  + " — " + nativeBadgeDetail_);
}

// RESTAURAR o snapshot (seguro): devolve eq/mode, eq/on e as 31 bandas ao
// estado lido; religa o insert se foi desligado para medir. Idempotente.
void AutoEqWindow::restoreNativeToDesk()
{
    // Aborta QUALQUER estado da sequência de medição: após restaurar, a mesa
    // NÃO está mais flat — uma nova medição precisa recomeçar pelo snapshot
    // (nunca medir sobre um desk restaurado com o fluxo antigo em "Ready").
    nativeFlow_ = NativeFlow::Idle;

    if (! nativeDeskModified_)
    {
        nativeApplied_ = false;
        return;   // nada a restaurar
    }

    nativeDeskModified_ = false;

    if (nativeSnapshot_.isComplete() && onSendEqSet)
    {
        for (const auto& s : autoEqBuildNativeRestoreSteps (nativeSnapshot_))
            onSendEqSet (s.address, s.value, s.asInt);

        // Insert: religa se o snapshot trazia insert ligado (foi desligado p/ medir).
        if (nativeSnapshot_.hasInsert && nativeSnapshot_.insertOn)
            onSendEqSet (autoEqNativeInsertOnAddress (nativeSnapshot_.busIndex), 1.0f, true);
    }

    nativeApplied_ = false;
    nativeVerifyPending_ = false;
    nativeApplyInFlight_ = false;
    nativeSendQueue_.clear();
    nativeSendBatchIdx_ = 0;

    deskStatus_ = AutoEqDeskStatus::RestoredPending;
    lastAppliedStatus_ = AutoEqDeskStatus::RestoredPending;
    nativeBadgeDetail_ = juce::String::fromUTF8 ("snapshot restaurado");
    updateDeskStatusUi();

    if (onClearNativeSnapshot)
        onClearNativeSnapshot();   // restaurado → limpa pendência pós-queda

    if (onStatus)
        onStatus (juce::String::fromUTF8 ("AutoEQ: GEQ nativo restaurado ao snapshot anterior."));
}

void AutoEqWindow::updateNativeBadge()
{
    updateDeskStatusUi();
}

// Restore seguro em Cancelar/Voltar/troca de saída ANTES de aplicar.
void AutoEqWindow::maybeRestoreOnNavigate()
{
    if (destination_ == AutoEqDestination::NativeGEQ && nativeDeskModified_ && ! nativeApplied_)
        restoreNativeToDesk();
}

void AutoEqWindow::applyCorrectionNow()
{
    // Aplicar executa SEMPRE o kill-switch incondicional antes de concluir
    // (ruído rosa nunca fica soando ao aplicar).
    panicStopPinkNoise();

    // Destino PRIMÁRIO: GEQ NATIVO da saída (Main LR / Bus 1–6) via OSC real
    // ({out}/eq/{on,mode}, {out}/geq/{banda}). Destino SECUNDÁRIO: Slot FX.
    if (destination_ == AutoEqDestination::NativeGEQ && onSendEqSet)
    {
        applyNativeToDesk();
        return;
    }

    if (onSendFxStep)
    {
        applyFxToDesk (false);
        return;
    }

    // Sem caminho de escrita ligado (OSC inativo/desconectado): badge honesto,
    // nunca fingir sucesso.
    deskStatus_ = AutoEqDeskStatus::NotAppliedLocal;
    lastAppliedStatus_ = AutoEqDeskStatus::NotAppliedLocal;
    nativeBadgeDetail_ = juce::String::fromUTF8 ("OSC inativo — nada enviado à mesa");
    updateDeskStatusUi();

    if (onStatus)
        onStatus (autoEqDeskStatusLabel (deskStatus_));
}

void AutoEqWindow::onApplyAndClose()
{
    // "Aplicar e fechar": mata o ruído (panicStop incondicional) e aplica /
    // restaura de forma SÍNCRONA — a janela vai fechar, então não há tempo
    // para a verificação assíncrona por readback (o botão "Aplicar" simples
    // mantém a janela aberta e verifica). Respeita "Manter correção ao sair".
    panicStopPinkNoise();

    const auto action = autoEqApplyAndCloseAction (keepCorrection_);

    if (destination_ == AutoEqDestination::NativeGEQ && onSendEqSet)
    {
        const int bus = nativeBusIndex();

        if (action == AutoEqApplyCloseAction::KeepAndClose)
        {
            // Mantém a correção: envia o plano de forma síncrona (melhor
            // esforço; sem verificação por readback antes de fechar — o badge
            // é honesto quanto a isso).
            for (const auto& s : autoEqBuildNativeApplySteps (bus, model_.mode(), fxCorrL_, (float) model_.maxBoostDb()))
                onSendEqSet (s.address, s.value, s.asInt);

            nativeDeskModified_ = true;
            nativeApplied_ = true;
            deskStatus_ = AutoEqDeskStatus::SentUnconfirmed;
            lastAppliedStatus_ = AutoEqDeskStatus::SentUnconfirmed;
            nativeBadgeDetail_ = juce::String::fromUTF8 ("enviado ao fechar (sem verificação)");
        }
        else   // RestoreAndClose: "Manter correção ao sair" desmarcado
        {
            for (int b = 0; b < 31; ++b)
                model_.setGeqGain (b, 0.0);

            fxCorrL_.fill (0.0f);
            fxCorrR_.fill (0.0f);

            if (nativeDeskModified_)
                restoreNativeToDesk();   // síncrono: snapshot + limpa persistência
            else
            {
                deskStatus_ = AutoEqDeskStatus::RestoredPending;
                updateDeskStatusUi();
            }
        }

        updateDeskStatusUi();

        if (onStatus)
            onStatus (autoEqDeskStatusLabel (deskStatus_));
    }
    else if (onSendFxStep)
    {
        // Slot FX (secundário): caminho assíncrono + restore se necessário.
        applyCorrectionNow();

        if (action == AutoEqApplyCloseAction::RestoreAndClose)
        {
            for (int b = 0; b < 31; ++b)
                model_.setGeqGain (b, 0.0);

            fxCorrL_.fill (0.0f);
            fxCorrR_.fill (0.0f);

            if (fxSnapshotTaken_)
                applyFxToDesk (true);
            else
            {
                deskStatus_ = AutoEqDeskStatus::RestoredPending;
                updateDeskStatusUi();
            }

            if (onStatus)
                onStatus (autoEqDeskStatusLabel (deskStatus_));
        }
    }

    // Fechamento seguro: safeShutdown (stopTimer + panicStop + restore com o
    // canal de medição mutado) + destruição assíncrona via callAsync.
    closeButtonPressed();
}

void AutoEqWindow::updateDeskStatusUi()
{
    if (deskStatusLabel_ == nullptr)
        return;

    // Badge persistente + detalhe honesto da sequência (GEQ nativo: posições
    // confirmadas ou endereços EXATOS divergentes/sem resposta; Slot FX:
    // contagem de comandos enviados ou endereço falho).
    const auto& detail = (destination_ == AutoEqDestination::NativeGEQ)
                             ? nativeBadgeDetail_
                             : fxBadgeDetail_;

    deskStatusLabel_->setText (autoEqDeskStatusLabel (deskStatus_)
                                   + (detail.isEmpty()
                                          ? juce::String ()
                                          : juce::String::fromUTF8 (" · ") + detail),
                               juce::dontSendNotification);

    juce::Colour bg = juce::Colour (0xff26303C);
    juce::Colour fg = MixerTheme::textPrimary;

    switch (deskStatus_)
    {
        case AutoEqDeskStatus::SentUnconfirmed:
            bg = juce::Colour (0xff5A4312);   // âmbar escuro
            fg = MixerTheme::amber;
            break;
        case AutoEqDeskStatus::Applied:
            bg = juce::Colour (0xff14532D);   // verde escuro
            fg = juce::Colour (0xff86EFAC);
            break;
        case AutoEqDeskStatus::RestoredPending:
            bg = juce::Colour (0xff5A1F1F);   // vermelho escuro
            fg = juce::Colour (0xffFCA5A5);
            break;
        case AutoEqDeskStatus::NotAppliedLocal:
        default:
            bg = juce::Colour (0xff26303C);
            fg = MixerTheme::textSecondary;
            break;
    }

    deskStatusLabel_->setColour (juce::Label::backgroundColourId, bg);
    deskStatusLabel_->setColour (juce::Label::textColourId, fg);
    deskStatusLabel_->repaint();
}
