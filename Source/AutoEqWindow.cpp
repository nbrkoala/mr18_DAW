#include "AutoEqWindow.h"

#include <cmath>

namespace
{
    // Gráfico do AutoEQ:
    //  - Spectrum (Etapas 2/3): enviado (ruído rosa de referência) x captado
    //    pelo microfone, em dBFS (-90..0), 1/3 de oitava, eixo X log 20..20k;
    //  - Correction (Etapa 4): Antes (erro relativo captado x referência),
    //    Correção aplicada e Depois (estimada) em dB (-18..+18, zero no centro).
    // Cores opacas e traços grossos para legibilidade; sem alocação no paint
    // além dos paths.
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
            repaint();
        }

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

            if (mode_ == Mode::Spectrum)
            {
                drawCurve (g, a_, juce::Colour (0xff38BDF8), 2.4f, left, right, top, bottom, minDb, maxDb);
                drawCurve (g, b_, juce::Colour (0xff4ADE80), 2.4f, left, right, top, bottom, minDb, maxDb);
                drawLegend (g, juce::Colour (0xff38BDF8), juce::String::fromUTF8 ("Enviado (ruído rosa)"));
                drawLegend (g, juce::Colour (0xff4ADE80), juce::String::fromUTF8 ("Captado (microfone)"), 190);
            }
            else
            {
                drawCurve (g, a_, juce::Colour (0xffF87171), 2.2f, left, right, top, bottom, minDb, maxDb);
                drawCurve (g, b_, juce::Colour (0xff60A5FA), 2.4f, left, right, top, bottom, minDb, maxDb);
                drawCurve (g, c_, juce::Colour (0xff4ADE80), 2.2f, left, right, top, bottom, minDb, maxDb);
                drawLegend (g, juce::Colour (0xffF87171), juce::String::fromUTF8 ("Antes"), 56);
                drawLegend (g, juce::Colour (0xff60A5FA), juce::String::fromUTF8 ("Correção aplicada"), 130);
                drawLegend (g, juce::Colour (0xff4ADE80), juce::String::fromUTF8 ("Depois (estimada)"), 290);
            }
        }

    private:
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

        void drawCurve (juce::Graphics& g, const std::array<float, 31>& values,
                        juce::Colour colour, float thickness,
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

            g.setColour (colour);
            g.strokePath (path, juce::PathStrokeType (thickness, juce::PathStrokeType::curved));
        }

        void drawLegend (juce::Graphics& g, juce::Colour colour, const juce::String& text, int x = 10) const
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
    };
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
    // Nunca bloqueia a UI (nada de sleep): para o timer e o Auto-Gain, faz
    // panicStop atômico no ruído rosa, solta o Player, restaura o snapshot
    // (canal RTA excluído da reativação de mix/on, permanece mutado) e agenda
    // a destruição garantida na próxima volta da message loop.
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
    // Estado limpo: volta à Etapa 1 (o modelo preserva saídas/modo escolhidos).
    stopTimer();
    engine_.stop();
    lifecycle_.open();
    autoGainRunning_ = false;
    currentOutputIndex_ = 0;
    fallbackConfirmed_ = false;
    hasMeasurement_ = false;
    showStage1();
    setVisible (true);
}

void AutoEqWindow::cancelAutoGain()
{
    engine_.stop();

    if (autoGainThread_.joinable())
        autoGainThread_.join();

    autoGainRunning_ = false;
}

void AutoEqWindow::applyNoiseStoppedUi()
{
    // Reflete o desligamento no slider/label e não deixa o Timer religar nem
    // sobrescrever o ganho (updateMeters só sincroniza com ruído ativo).
    if (noiseLevelSlider_ != nullptr)
    {
        noiseLevelSlider_->setValue (0.0, juce::dontSendNotification);
        noiseLevelSlider_->setEnabled (false);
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

    if (onStatus)
        onStatus (statusText);
}

void AutoEqWindow::panicStopPinkNoise()
{
    cancelAutoGain();
    lifecycle_.panicStopPinkNoise();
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
    if (phantomToggle_ != nullptr)
        phantomToggle_->setToggleState (phantomStateForChannel (model_.rtaChannel()),
                                        juce::dontSendNotification);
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

    if (onStatus && phantomStatus_.isNotEmpty())
        onStatus (phantomStatus_);
}

void AutoEqWindow::startPinkNoise()
{
    // Reinício limpo: se havia Auto-Gain rodando, cancela antes.
    if (autoGainRunning_)
        cancelAutoGain();

    lifecycle_.startNoise (0.25f, AutoEqLifecycle::kDefaultFadeIn);

    if (noiseLevelSlider_ != nullptr)
    {
        noiseLevelSlider_->setValue (0.25, juce::dontSendNotification);
        noiseLevelSlider_->setEnabled (false);   // liberado após o Auto-Gain
    }

    if (levelLabel_ != nullptr)
        levelLabel_->setText (juce::String::fromUTF8 ("Nível do ruído: ligado (fade-in 0,4 s)"),
                              juce::dontSendNotification);

    if (measureBtn_ != nullptr)
        measureBtn_->setEnabled (false);

    if (onStatus)
        onStatus (juce::String::fromUTF8 ("Ruído rosa ligado (fade-in 0,4 s)."));
}

void AutoEqWindow::advanceToStage (int stageNumber)
{
    switch (stageNumber)
    {
        case 1: showStage1(); break;
        case 2: showStage2(); break;
        case 3: showStage3(); break;
        case 4: showStage4(); break;
        default: break;
    }
}

void AutoEqWindow::safeShutdown()
{
    // Idempotente: o lifecycle garante panicStop + detach + restore UMA vez
    // (canal RTA excluído da reativação de mix/on pelo MainComponent).
    stopTimer();
    cancelAutoGain();
    lifecycle_.close();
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
        case Stage::Stage3: showStage3(); break;
        case Stage::Stage4: showStage4(); break;
    }
}

void AutoEqWindow::timerCallback()
{
    // Alimenta o motor com a captura real do canal RTA (microfone) e com a
    // referência do ruído rosa enviado (ring buffers lock-free do Player; a
    // leitura aqui só toca atomics, nada de lock/I/O na thread de áudio).
    if (onFetchRtaSamples != nullptr)
    {
        const int n = onFetchRtaSamples (rtaBuffer_.data(), (int) rtaBuffer_.size());

        if (n > 0)
            engine_.analyzeBlock (rtaBuffer_.data(), n, 48000.0);
    }

    if (onFetchReferenceSamples != nullptr)
    {
        const int n = onFetchReferenceSamples (refBuffer_.data(), (int) refBuffer_.size());

        if (n > 0)
            engine_.analyzeReferenceBlock (refBuffer_.data(), n, 48000.0);
    }

    updateMeters();
}

void AutoEqWindow::updateLiveGraph()
{
    if (graph_ == nullptr || (stage_ != Stage::Stage2 && stage_ != Stage::Stage3))
        return;

    // FFT 1/3 de oitava a ~7 Hz (a cada 3 ticks de 20 Hz), não a cada tick.
    ++liveGraphTick_;

    if ((liveGraphTick_ % 3) != 0)
        return;

    if (! engine_.updateLiveSpectrum())
        return;

    if (auto* graph = dynamic_cast<AutoEqGraphComponent*> (graph_))
        graph->setSpectrum (engine_.liveSentDb(), engine_.liveCapturedDb());
}

void AutoEqWindow::updateMeters()
{
    updateLiveGraph();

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

    // Auto-Gain terminou: libera o ajuste manual do nível e o botão "Medir".
    // Só vale se o ruído ainda estiver ligado — Desligar/Cancelar/Parar ruído
    // deixam isNoiseActive()==false, então o Timer não religa nada.
    if (autoGainRunning_ && ! engine_.isMeasuring())
    {
        autoGainRunning_ = false;

        if (noiseActive)
        {
            if (measureBtn_ != nullptr)
                measureBtn_->setEnabled (true);

            if (noiseLevelSlider_ != nullptr)
            {
                noiseLevelSlider_->setEnabled (true);
                noiseLevelSlider_->setValue (lifecycle_.noise().level(), juce::dontSendNotification);
            }
        }
    }

    // Sincroniza o slider com o nível corrente (Auto-Gain muda o nível), mas
    // NUNCA quando o ruído está desligado: Parar ruído/Desligar/Cancelar manda
    // no ganho e o Timer não pode sobrescrever o 0 nem reabilitar o controle.
    if (noiseLevelSlider_ != nullptr && noiseActive && ! autoGainRunning_
        && noiseLevelSlider_->isEnabled()
        && ! noiseLevelSlider_->isMouseButtonDown())
    {
        noiseLevelSlider_->setValue (lifecycle_.noise().level(), juce::dontSendNotification);
    }
}

//==============================================================================
// Etapa 1: seleção da saída física, grupo, HPF/LPF e modo PEQ|GEQ|TEQ.
//==============================================================================
void AutoEqWindow::showStage1()
{
    stage_ = Stage::Stage1;

    if (content_ != nullptr)
    {
        removeChildComponent (content_);
        delete content_;   // destrói também graph_/labels (filhos do painel)
        content_ = nullptr;
        graph_ = nullptr;
        rmsLabel_ = nullptr;  clipLabel_ = nullptr;
        snrLabel_ = nullptr;  xrunLabel_ = nullptr;
        levelLabel_ = nullptr;
        measureBtn_ = nullptr;
        noiseLevelSlider_ = nullptr;
        phantomToggle_ = nullptr;
        phantomStatusLabel_ = nullptr;
    }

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

    auto* groupLabel = new juce::Label();
    groupLabel->setText (juce::String::fromUTF8 ("Papel do grupo:"), juce::dontSendNotification);
    groupLabel->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (groupLabel);
    groupLabel->setBounds (380, 56, 130, 24);

    auto* groupBox = new juce::ComboBox();
    groupBox->addItem (juce::String::fromUTF8 ("Sub"), 1);
    groupBox->addItem (juce::String::fromUTF8 ("Grave"), 2);
    groupBox->addItem (juce::String::fromUTF8 ("Médio"), 3);
    groupBox->addItem (juce::String::fromUTF8 ("Agudo"), 4);
    groupBox->addItem (juce::String::fromUTF8 ("Full Range"), 5);
    groupBox->setSelectedItemIndex ((int) model_.output (currentOutputIndex_).group + 1,
                                    juce::dontSendNotification);
    groupBox->onChange = [this, groupBox]
    {
        model_.outputRef (currentOutputIndex_).group =
            (AutoEqOutput::Group) (groupBox->getSelectedItemIndex() - 1);
    };
    panel->addAndMakeVisible (groupBox);
    groupBox->setBounds (520, 56, 150, 26);

    // HPF / LPF (desligados por padrão em Full Range).
    auto& out = model_.outputRef (currentOutputIndex_);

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
        "Canal RTA: verifique se o USB Send está em tap \"+ Mute\" — nesse caso o "
        "sinal de medição não chega ao app e a medição falha."),
        juce::dontSendNotification);
    rtaNote->setColour (juce::Label::textColourId, MixerTheme::amber);
    rtaNote->setMinimumHorizontalScale (0.8f);
    panel->addAndMakeVisible (rtaNote);
    rtaNote->setBounds (20, 140, 650, 36);

    // Modo PEQ | GEQ | TEQ (sincronizado com o seletor do painel de EQ da saída).
    auto* modeLabel = new juce::Label();
    modeLabel->setText (juce::String::fromUTF8 ("Modo de EQ:"), juce::dontSendNotification);
    modeLabel->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (modeLabel);
    modeLabel->setBounds (20, 190, 120, 24);

    // Sincronizado com o seletor PEQ | GEQ | TEQ do painel de EQ da saída
    // física (autoEqModeStore): a mesma escolha vale nos dois lugares.
    auto* modeBox = new juce::ComboBox();
    modeBox->addItem (juce::String::fromUTF8 ("PEQ"), 1);
    modeBox->addItem (juce::String::fromUTF8 ("GEQ"), 2);
    modeBox->addItem (juce::String::fromUTF8 ("TEQ"), 3);
    modeBox->setSelectedId ((int) autoEqModeStore().modeFor (model_.output (currentOutputIndex_).busIndex) + 1,
                            juce::dontSendNotification);
    modeBox->onChange = [this, modeBox]
    {
        const auto m = (AutoEqMode) (modeBox->getSelectedId() - 1);
        model_.setMode (m);
        autoEqModeStore().setModeFor (model_.output (currentOutputIndex_).busIndex, m);
    };
    panel->addAndMakeVisible (modeBox);
    modeBox->setBounds (150, 190, 120, 26);

    // Canal RTA (entrada de medição): canal físico com microfone de medição.
    auto* rtaLabel = new juce::Label();
    rtaLabel->setText (juce::String::fromUTF8 ("Canal RTA (medição):"), juce::dontSendNotification);
    rtaLabel->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (rtaLabel);
    rtaLabel->setBounds (20, 230, 160, 24);

    auto* rtaBox = new juce::ComboBox();
    for (int ch = 0; ch < 16; ++ch)
        rtaBox->addItem ("Canal " + juce::String (ch + 1).paddedLeft ('0', 2), ch + 1);
    rtaBox->addItem (juce::String::fromUTF8 ("Aux estéreo"), 17);
    rtaBox->setSelectedId (model_.rtaChannel() >= 16 ? 17 : model_.rtaChannel() + 1,
                           juce::dontSendNotification);
    rtaBox->onChange = [this, rtaBox]
    {
        model_.setRtaChannel (rtaBox->getSelectedId() - 1);
        phantomStatus_.clear();
        refreshPhantomToggle();
        showPhantomStatus (juce::String(), false);
    };
    panel->addAndMakeVisible (rtaBox);
    rtaBox->setBounds (190, 230, 140, 26);

    // +48V MANUAL ao lado do seletor de canal RTA (Etapa 1): nunca é acionado
    // pelo AutoEQ. Só envia /headamp/NN/phantom (canal físico 1..16) no clique.
    auto* phantomBtn = new juce::ToggleButton ("48V");
    phantomBtn->setTooltip (juce::String::fromUTF8 (
        "Liga/desliga +48V manualmente no canal RTA via /headamp/NN/phantom (canal físico 1–16). "
        "O firmware não confirma o estado; se não mudar, acione na mesa ou no app oficial."));
    phantomBtn->setToggleState (phantomStateForChannel (model_.rtaChannel()), juce::dontSendNotification);
    phantomBtn->onClick = [this, phantomBtn]
    {
        handlePhantomToggle (phantomBtn->getToggleState());
    };
    phantomToggle_ = phantomBtn;
    panel->addAndMakeVisible (phantomBtn);
    phantomBtn->setBounds (340, 230, 80, 26);

    auto* phantomStatus = new juce::Label();
    phantomStatus->setFont (juce::Font (11.0f));
    phantomStatus->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    phantomStatus->setMinimumHorizontalScale (0.55f);
    phantomStatus->setJustificationType (juce::Justification::topLeft);
    phantomStatus->setText (phantomStatus_, juce::dontSendNotification);
    phantomStatusLabel_ = phantomStatus;
    panel->addAndMakeVisible (phantomStatus);
    phantomStatus->setBounds (20, 262, juce::jmax (200, getWidth() - 40), 36);

    auto* nextBtn = new juce::TextButton (juce::String::fromUTF8 ("Preparar e avançar →"));
    nextBtn->setTooltip (juce::String::fromUTF8 (
        "Snapshot do estado atual (mix/on dos 16 canais, EQ/HPF/Gate/Comp do canal "
        "RTA e EQ por saída) antes de mutar os canais e preparar a medição. "
        "+48V não é alterado automaticamente."));
    nextBtn->onClick = [this]
    {
        // Snapshot + preparação (mute dos canais e EQ/HPF do RTA off) —
        // implementado pelo MainComponent via OSC real. +48V só é alterado
        // pelo botão manual 48V (nunca aqui).
        if (onPrepare)
            onPrepare();

        showStage2();
    };
    panel->addAndMakeVisible (nextBtn);
    nextBtn->setBounds (getWidth() - 220, getHeight() - 56, 200, 36);

    content_ = panel;
    addAndMakeVisible (content_);
    content_->setBounds (getLocalBounds());   // painel preenche a janela (senão 0x0 e tudo é clipado)
}

//==============================================================================
// Etapa 2: ruído rosa, Auto-Gain e medidores.
//==============================================================================
void AutoEqWindow::showStage2()
{
    stage_ = Stage::Stage2;

    if (content_ != nullptr)
    {
        removeChildComponent (content_);
        delete content_;   // destrói também graph_/labels (filhos do painel)
        content_ = nullptr;
        graph_ = nullptr;
        rmsLabel_ = nullptr;  clipLabel_ = nullptr;
        snrLabel_ = nullptr;  xrunLabel_ = nullptr;
        levelLabel_ = nullptr;
        measureBtn_ = nullptr;
        noiseLevelSlider_ = nullptr;
        phantomToggle_ = nullptr;
        phantomStatusLabel_ = nullptr;
    }

    auto* panel = new juce::Component();

    auto* title = new juce::Label();
    title->setText (juce::String::fromUTF8 ("AutoEQ — Etapa 2: ruído rosa e Auto-Gain"),
                    juce::dontSendNotification);
    title->setFont (juce::Font (16.0f, juce::Font::bold));
    title->setColour (juce::Label::textColourId, MixerTheme::textPrimary);
    panel->addAndMakeVisible (title);
    title->setBounds (20, 16, 600, 28);

    auto* noiseBtn = new juce::TextButton (juce::String::fromUTF8 ("Ligar ruído rosa"));
    noiseBtn->onClick = [this] { startPinkNoise(); };
    panel->addAndMakeVisible (noiseBtn);
    noiseBtn->setBounds (20, 60, 170, 34);

    auto* stopBtn = new juce::TextButton (juce::String::fromUTF8 ("Parar ruído"));
    stopBtn->setTooltip (juce::String::fromUTF8 ("Kill-switch: zera o ruído rosa e cancela o Auto-Gain na hora."));
    stopBtn->onClick = [this] { stopPinkNoise(); };
    panel->addAndMakeVisible (stopBtn);
    stopBtn->setBounds (200, 60, 120, 34);

    auto* agBtn = new juce::TextButton (juce::String::fromUTF8 ("Auto-Gain (~5 s)"));
    agBtn->onClick = [this] { onAutoGain(); };
    panel->addAndMakeVisible (agBtn);
    agBtn->setBounds (330, 60, 170, 34);

    auto* cancelBtn = new juce::TextButton (juce::String::fromUTF8 ("Parar / Cancelar"));
    cancelBtn->onClick = [this] { onCancelAutoGain(); };
    panel->addAndMakeVisible (cancelBtn);
    cancelBtn->setBounds (510, 60, 160, 34);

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

    auto* info = new juce::Label();
    info->setText (juce::String::fromUTF8 (
        "O Auto-Gain sobe o nível em passos curtos e aborta em clip. Após o Auto-Gain, "
        "o ajuste manual fica liberado e o botão \"Medir\" é exibido."),
        juce::dontSendNotification);
    info->setFont (juce::Font (11.0f));
    info->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    info->setMinimumHorizontalScale (0.7f);
    panel->addAndMakeVisible (info);
    info->setBounds (20, 148, juce::jmax (200, getWidth() - 40), 30);

    // Canal RTA + botão 48V MANUAL também na Etapa 2. O canal é definido na
    // Etapa 1 (snapshot/preparação usam o mesmo canal); aqui fica só visível.
    auto* rta2Label = new juce::Label();
    rta2Label->setText (juce::String::fromUTF8 ("Canal RTA:"), juce::dontSendNotification);
    rta2Label->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (rta2Label);
    rta2Label->setBounds (20, 186, 90, 24);

    auto* rta2Box = new juce::ComboBox();
    for (int ch = 0; ch < 16; ++ch)
        rta2Box->addItem ("Canal " + juce::String (ch + 1).paddedLeft ('0', 2), ch + 1);
    rta2Box->addItem (juce::String::fromUTF8 ("Aux estéreo"), 17);
    rta2Box->setSelectedId (model_.rtaChannel() >= 16 ? 17 : model_.rtaChannel() + 1,
                            juce::dontSendNotification);
    rta2Box->setEnabled (false);   // alterado só na Etapa 1 (antes do snapshot)
    panel->addAndMakeVisible (rta2Box);
    rta2Box->setBounds (115, 186, 150, 26);

    auto* phantomBtn2 = new juce::ToggleButton ("48V");
    phantomBtn2->setTooltip (juce::String::fromUTF8 (
        "Liga/desliga +48V manualmente no canal RTA via /headamp/NN/phantom (canal físico 1–16). "
        "O firmware não confirma o estado; se não mudar, acione na mesa ou no app oficial."));
    phantomBtn2->setToggleState (phantomStateForChannel (model_.rtaChannel()), juce::dontSendNotification);
    phantomBtn2->onClick = [this, phantomBtn2]
    {
        handlePhantomToggle (phantomBtn2->getToggleState());
    };
    phantomToggle_ = phantomBtn2;
    panel->addAndMakeVisible (phantomBtn2);
    phantomBtn2->setBounds (280, 186, 80, 26);

    auto* phantomStatus2 = new juce::Label();
    phantomStatus2->setFont (juce::Font (11.0f));
    phantomStatus2->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    phantomStatus2->setMinimumHorizontalScale (0.55f);
    phantomStatus2->setJustificationType (juce::Justification::topLeft);
    phantomStatus2->setText (phantomStatus_, juce::dontSendNotification);
    phantomStatusLabel_ = phantomStatus2;
    panel->addAndMakeVisible (phantomStatus2);
    phantomStatus2->setBounds (20, 216, juce::jmax (200, getWidth() - 40), 34);

    // Ajuste manual do nível do ruído rosa: liberado após o Auto-Gain.
    levelLabel_ = new juce::Label();
    levelLabel_->setText (juce::String::fromUTF8 ("Nível do ruído (ajuste manual):"),
                          juce::dontSendNotification);
    levelLabel_->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (levelLabel_);
    levelLabel_->setBounds (20, 254, 220, 24);

    noiseLevelSlider_ = new juce::Slider (juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
    noiseLevelSlider_->setRange (0.0, 1.0, 0.001);
    noiseLevelSlider_->setValue (lifecycle_.noise().level());
    noiseLevelSlider_->setTextBoxIsEditable (false);
    noiseLevelSlider_->setEnabled (false);   // liberado após o Auto-Gain
    noiseLevelSlider_->setColour (juce::Slider::textBoxTextColourId, MixerTheme::textPrimary);
    noiseLevelSlider_->onValueChange = [safeLevel = juce::Component::SafePointer<AutoEqWindow> (this)]
    {
        if (safeLevel != nullptr && safeLevel->noiseLevelSlider_ != nullptr)
            safeLevel->lifecycle_.noise().setLevel ((float) safeLevel->noiseLevelSlider_->getValue());
    };
    panel->addAndMakeVisible (noiseLevelSlider_);
    noiseLevelSlider_->setBounds (250, 254, 300, 26);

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
    graphHint->setBounds (20, 288, 690, 18);

    graph_ = new AutoEqGraphComponent();
    panel->addAndMakeVisible (graph_);
    graph_->setBounds (20, 308, juce::jmax (200, getWidth() - 40),
                       juce::jmax (120, getHeight() - 372));

    measureBtn_ = new juce::TextButton (juce::String::fromUTF8 ("Medir →"));
    measureBtn_->setEnabled (false);
    measureBtn_->onClick = [this] { showStage3(); };
    panel->addAndMakeVisible (measureBtn_);
    measureBtn_->setBounds (getWidth() - 140, getHeight() - 56, 120, 36);

    content_ = panel;
    addAndMakeVisible (content_);
    content_->setBounds (getLocalBounds());   // painel preenche a janela (senão 0x0 e tudo é clipado)

    startTimerHz (20);
}

//==============================================================================
// Etapa 3: medição sequencial por saída (fila multi-saída).
//==============================================================================
void AutoEqWindow::showStage3()
{
    stage_ = Stage::Stage3;

    if (content_ != nullptr)
    {
        removeChildComponent (content_);
        delete content_;   // destrói também graph_/labels (filhos do painel)
        content_ = nullptr;
        graph_ = nullptr;
        rmsLabel_ = nullptr;  clipLabel_ = nullptr;
        snrLabel_ = nullptr;  xrunLabel_ = nullptr;
        levelLabel_ = nullptr;
        measureBtn_ = nullptr;
        noiseLevelSlider_ = nullptr;
        phantomToggle_ = nullptr;
        phantomStatusLabel_ = nullptr;
    }

    auto* panel = new juce::Component();

    auto* title = new juce::Label();
    title->setText (juce::String::fromUTF8 ("AutoEQ — Etapa 3: medição sequencial"),
                    juce::dontSendNotification);
    title->setFont (juce::Font (16.0f, juce::Font::bold));
    title->setColour (juce::Label::textColourId, MixerTheme::textPrimary);
    panel->addAndMakeVisible (title);
    title->setBounds (20, 16, 600, 28);

    auto* queueLabel = new juce::Label();
    const auto& queue = model_.queue();
    queueLabel->setText (juce::String::fromUTF8 ("Fila: ") + juce::String ((int) queue.size())
                             + juce::String::fromUTF8 (" saída(s) — medida ")
                             + juce::String (currentOutputIndex_ + 1),
                         juce::dontSendNotification);
    queueLabel->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (queueLabel);
    queueLabel->setBounds (20, 56, 600, 24);

    auto* measureBtn = new juce::TextButton (juce::String::fromUTF8 ("Medir próxima saída"));
    measureBtn->onClick = [this] { onMeasureNext(); };
    panel->addAndMakeVisible (measureBtn);
    measureBtn->setBounds (20, 96, 200, 34);

    auto* graphHint = new juce::Label();
    graphHint->setText (juce::String::fromUTF8 (
        "RTA 1/3 de oitava (pocketfft): azul = ruído rosa enviado (referência) · "
        "verde = captado pelo microfone. Atualiza ao vivo durante a medição."),
        juce::dontSendNotification);
    graphHint->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    graphHint->setMinimumHorizontalScale (0.8f);
    panel->addAndMakeVisible (graphHint);
    graphHint->setBounds (20, 146, 690, 20);

    // Gráfico comparativo (enviado x captado), atualizado ao vivo e a cada medição.
    graph_ = new AutoEqGraphComponent();
    panel->addAndMakeVisible (graph_);
    graph_->setBounds (20, 174, juce::jmax (200, getWidth() - 40),
                       juce::jmax (150, getHeight() - 290));

    auto* nextBtn = new juce::TextButton (juce::String::fromUTF8 ("Avançar →"));
    nextBtn->onClick = [this] { showStage4(); };
    panel->addAndMakeVisible (nextBtn);
    nextBtn->setBounds (getWidth() - 140, getHeight() - 56, 120, 36);

    content_ = panel;
    addAndMakeVisible (content_);
    content_->setBounds (getLocalBounds());   // painel preenche a janela (senão 0x0 e tudo é clipado)

    startTimerHz (20);
}

//==============================================================================
// Etapa 4: Antes / Correção aplicada / Depois + 31 faders.
//==============================================================================
void AutoEqWindow::showStage4()
{
    stage_ = Stage::Stage4;

    if (content_ != nullptr)
    {
        removeChildComponent (content_);
        delete content_;   // destrói também graph_/labels (filhos do painel)
        content_ = nullptr;
        graph_ = nullptr;
        rmsLabel_ = nullptr;  clipLabel_ = nullptr;
        snrLabel_ = nullptr;  xrunLabel_ = nullptr;
        levelLabel_ = nullptr;
        measureBtn_ = nullptr;
        noiseLevelSlider_ = nullptr;
        phantomToggle_ = nullptr;
        phantomStatusLabel_ = nullptr;
    }

    auto* panel = new juce::Component();

    auto* title = new juce::Label();
    title->setText (juce::String::fromUTF8 ("AutoEQ — Etapa 4: Antes / Correção aplicada / Depois"),
                    juce::dontSendNotification);
    title->setFont (juce::Font (16.0f, juce::Font::bold));
    title->setColour (juce::Label::textColourId, MixerTheme::textPrimary);
    panel->addAndMakeVisible (title);
    title->setBounds (20, 16, 650, 28);

    const int areaX = 20;
    const int areaW = juce::jmax (200, getWidth() - 40);

    // Gráfico sobreposto Antes (captado) / Correção aplicada / Depois (estimada).
    const int graphY = 52;
    const int graphH = juce::jlimit (150, 250, getHeight() - 430);
    graph_ = new AutoEqGraphComponent();
    panel->addAndMakeVisible (graph_);
    graph_->setBounds (areaX, graphY, areaW, graphH);

    if (hasMeasurement_)
        if (auto* graph = dynamic_cast<AutoEqGraphComponent*> (graph_))
            graph->setCorrection (beforeErrorDb_, correctionDb_, afterErrorDb_);

    // 31 faders editáveis (correção por banda, -15..+15 dB).
    const int faderH = 120;
    const int rowY = graphY + graphH + 12;
    const int spacing = areaW / 31;
    const int faderW = juce::jmax (10, juce::jmin (16, spacing - 6));

    for (int b = 0; b < 31; ++b)
    {
        auto* slider = new juce::Slider (juce::Slider::LinearVertical, juce::Slider::NoTextBox);
        slider->setRange (-15.0, 3.0, 0.5);   // corte até -15 dB; reforço máx. +3 dB
        slider->setValue (model_.geqGain (b));
        slider->setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider->setColour (juce::Slider::trackColourId, MixerTheme::focus);
        slider->setColour (juce::Slider::thumbColourId, MixerTheme::textPrimary);
        slider->onValueChange = [this, b, slider] { model_.setGeqGain (b, slider->getValue()); };
        slider->setTooltip (autoEqFormatBandLabel (b)
                                + juce::String::fromUTF8 (" Hz — ")
                                + juce::String (model_.geqGain (b), 1) + " dB");
        panel->addAndMakeVisible (slider);

        const int centerX = areaX + (int) std::lround ((double) spacing * ((double) b + 0.5));
        slider->setBounds (centerX - faderW / 2, rowY, faderW, faderH);
    }

    // Rótulos das 31 bandas em DUAS fileiras alternadas (zero sobreposição de
    // largura mesmo na largura mínima de 760 px): a célula de cada fileira tem
    // o dobro do espaçamento entre bandas.
    const int labelsY = rowY + faderH + 4;
    const int labelRowH = 14;
    const auto labelRects = autoEqLayoutBandLabels (areaX, labelsY, areaW, labelRowH, 2);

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

    // Rótulos claros das três curvas + estado do ruído.
    auto* legend = new juce::Label();
    legend->setText (juce::String::fromUTF8 (
        "Antes = resposta captada relativa à referência · Correção aplicada = 31 faders "
        "(reforço máx. +3 dB / corte até -15 dB) · Depois = antes + correção (estimada)."),
        juce::dontSendNotification);
    legend->setFont (juce::Font (10.5f));
    legend->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    legend->setMinimumHorizontalScale (0.7f);
    panel->addAndMakeVisible (legend);
    legend->setBounds (areaX, labelsY + 2 * (labelRowH + 2) + 2, areaW, 18);

    auto* abBtn = new juce::ToggleButton (juce::String::fromUTF8 ("A/B"));
    abBtn->setClickingTogglesState (true);
    panel->addAndMakeVisible (abBtn);
    abBtn->setBounds (20, getHeight() - 60, 60, 28);

    auto* bypassBtn = new juce::ToggleButton (juce::String::fromUTF8 ("Bypass"));
    bypassBtn->setClickingTogglesState (true);
    bypassBtn->setToggleState (bypass_, juce::dontSendNotification);
    bypassBtn->onClick = [this, bypassBtn]
    {
        bypass_ = bypassBtn->getToggleState();

        if (onStatus)
            onStatus (juce::String::fromUTF8 (bypass_ ? "Correção em bypass."
                                                      : "Correção reativada."));
    };
    panel->addAndMakeVisible (bypassBtn);
    bypassBtn->setBounds (90, getHeight() - 60, 80, 28);

    auto* zeroBtn = new juce::TextButton (juce::String::fromUTF8 ("Zerar"));
    zeroBtn->onClick = [this] { onReset(); };
    panel->addAndMakeVisible (zeroBtn);
    zeroBtn->setBounds (180, getHeight() - 60, 80, 28);

    auto* reBtn = new juce::TextButton (juce::String::fromUTF8 ("Re-medir"));
    reBtn->onClick = [this] { onReMeasure(); };
    panel->addAndMakeVisible (reBtn);
    reBtn->setBounds (270, getHeight() - 60, 100, 28);

    auto* keepBtn = new juce::ToggleButton (juce::String::fromUTF8 ("Manter correção ao sair"));
    keepBtn->setClickingTogglesState (true);
    keepBtn->setToggleState (keepCorrection_, juce::dontSendNotification);
    keepBtn->onClick = [this, keepBtn] { keepCorrection_ = keepBtn->getToggleState(); };
    panel->addAndMakeVisible (keepBtn);
    keepBtn->setBounds (380, getHeight() - 60, 175, 28);

    // Voltar à Etapa 3 (medição), preservando a última medição/curvas.
    auto* backBtn = new juce::TextButton (juce::String::fromUTF8 ("Voltar"));
    backBtn->setTooltip (juce::String::fromUTF8 ("Voltar à Etapa 3 (medição sequencial)."));
    backBtn->onClick = [this] { showStage3(); };
    panel->addAndMakeVisible (backBtn);
    backBtn->setBounds (565, getHeight() - 60, 70, 28);

    // Kill-switch visível também na Etapa 4: para o ruído rosa na hora.
    auto* stopNoiseBtn = new juce::TextButton (juce::String::fromUTF8 ("Parar ruído"));
    stopNoiseBtn->setTooltip (juce::String::fromUTF8 (
        "Kill-switch: zera o ruído rosa e cancela o Auto-Gain imediatamente."));
    stopNoiseBtn->onClick = [this] { stopPinkNoise(); };
    panel->addAndMakeVisible (stopNoiseBtn);
    stopNoiseBtn->setBounds (getWidth() - 120, getHeight() - 60, 120, 28);

    content_ = panel;
    addAndMakeVisible (content_);
    content_->setBounds (getLocalBounds());   // painel preenche a janela (senão 0x0 e tudo é clipado)

    startTimerHz (20);
}

//==============================================================================
// Callbacks.
//==============================================================================
void AutoEqWindow::onSelectOutput (int outputIndex)
{
    currentOutputIndex_ = juce::jlimit (0, model_.numOutputs() - 1, outputIndex);

    if (onStatus)
        onStatus (juce::String::fromUTF8 ("Saída selecionada: ") + model_.output (currentOutputIndex_).name);
}

void AutoEqWindow::onAutoGain()
{
    if (autoGainRunning_)
        return;

    // Junta uma thread anterior já finalizada, se houver.
    if (autoGainThread_.joinable())
        autoGainThread_.join();

    autoGainRunning_ = true;

    if (measureBtn_ != nullptr)
        measureBtn_->setEnabled (false);

    // Prepara o estado ANTES de lançar a thread: um Cancelar logo em seguida
    // não é sobrescrito pelo início do runAutoGain().
    engine_.beginAutoGain();

    // Roda em thread separada para não travar a UI (o Auto-Gain dorme em
    // fatias de 5 ms e o cancelamento faz join quase imediato).
    autoGainThread_ = std::thread ([this]
    {
        engine_.runAutoGain (48000.0, 5.0);
    });
}

void AutoEqWindow::onCancelAutoGain()
{
    // Cancela o Auto-Gain e desliga o ruído rosa DE VERDADE (fade-out 30 ms),
    // atualizando slider/label sem o Timer religar nada.
    stopPinkNoiseAndUpdateUi (juce::String::fromUTF8 ("Auto-Gain cancelado; ruído rosa desligado."));
}

void AutoEqWindow::onMeasureNext()
{
    const auto& queue = model_.queue();

    if (queue.isEmpty())
        return;

    const int outIdx = queue.getReference (juce::jlimit (0, (int) queue.size() - 1, currentOutputIndex_));
    auto m = engine_.measureOutput (outIdx, 8.0);

    if (! m.ok)
    {
        // Saída inválida/sem correção: fallback manual com 3 botões.
        onShowManualFallback (model_.output (outIdx).name, m, outIdx);
        return;
    }

    // A MR18 não expõe EQ de saída (Main LR / Bus 1–6) nem a comutação
    // PEQ|GEQ|TEQ por OSC confirmado: fora do PEQ nativo, o app pede a troca
    // manual (fallback de 3 botões) antes de aplicar a correção. "Já mudei —
    // Prosseguir" aplica a medição medida; a confirmação vale só para a
    // saída atual (fallbackConfirmed_).
    const auto mode = autoEqModeStore().modeFor (model_.output (outIdx).busIndex);

    if (mode != AutoEqMode::PEQ && ! fallbackConfirmed_)
    {
        onShowManualFallback (m.outputName, m, outIdx);
        return;
    }

    applyMeasurement (m, outIdx);
}

// Aplica os ganhos GEQ calculados ao modelo e atualiza o gráfico/fila.
void AutoEqWindow::applyMeasurement (const AutoEqEngine::Measurement& m, int outputIndex)
{
    for (int b = 0; b < 31; ++b)
        model_.setGeqGain (b, m.correctionDb[(size_t) b]);

    // Guarda as curvas da Etapa 4 (Antes / Correção aplicada / Depois) e
    // atualiza o gráfico ao vivo (enviado x captado) da Etapa 3, se visível.
    hasMeasurement_ = true;
    sentDb_ = m.sentDb;
    capturedDb_ = m.capturedDb;
    beforeErrorDb_ = m.beforeErrorDb;
    correctionDb_ = m.correctionDb;
    afterErrorDb_ = m.afterErrorDb;

    if (graph_ != nullptr)
        if (auto* graph = dynamic_cast<AutoEqGraphComponent*> (graph_))
            graph->setSpectrum (m.sentDb, m.capturedDb);

    fallbackConfirmed_ = false;
    ++currentOutputIndex_;

    if (onStatus)
        onStatus (juce::String::fromUTF8 ("Medição concluída: ") + m.outputName);

    (void) outputIndex;
}

// Fallback manual: o firmware MR18 não expõe comutação PEQ|GEQ|TEQ nem EQ de
// saída por OSC confirmado — o app pede a troca manual (identificando a
// saída) e oferece 3 opções.
void AutoEqWindow::onShowManualFallback (const juce::String& outputName,
                                         AutoEqEngine::Measurement m, int outputIndex)
{
    auto opts = juce::MessageBoxOptions()
                    .withTitle (juce::String::fromUTF8 ("AutoEQ — troca manual necessária"))
                    .withMessage (juce::String::fromUTF8 (
                        "A comutação PEQ | GEQ | TEQ da saída ")
                                    + outputName
                                    + juce::String::fromUTF8 (
                        " não é suportada via OSC nesta versão do app.\n\n"
                        "Troque o tipo de EQ manualmente no app/mesa oficial (ou use o PEQ "
                        "nativo de 4 bandas do canal) e prossiga."))
                    .withButton (juce::String::fromUTF8 ("Já mudei — Prosseguir"))
                    .withButton (juce::String::fromUTF8 ("Usar PEQ nativo"))
                    .withButton (juce::String::fromUTF8 ("Cancelar"));

    juce::AlertWindow::showAsync (opts, [safe = juce::Component::SafePointer<AutoEqWindow> (this),
                                         m, outputIndex] (int result)
    {
        if (safe == nullptr)
            return;

        switch (autoEqFallbackAction (result))
        {
            case AutoEqFallbackAction::Proceed:      // "Já mudei — Prosseguir"
                safe->fallbackConfirmed_ = true;
                safe->applyMeasurement (m, outputIndex);
                break;

            case AutoEqFallbackAction::UseNativePeq: // "Usar PEQ nativo"
                safe->model_.setMode (AutoEqMode::PEQ);
                autoEqModeStore().setModeFor (safe->model_.output (outputIndex).busIndex,
                                              AutoEqMode::PEQ);

                if (safe->onStatus)
                    safe->onStatus (juce::String::fromUTF8 ("Modo PEQ nativo selecionado."));
                break;

            case AutoEqFallbackAction::Cancel:       // "Cancelar" — nada a fazer.
            default:
                break;
        }
    });
}

void AutoEqWindow::onReset()
{
    for (int b = 0; b < 31; ++b)
        model_.setGeqGain (b, 0.0);

    if (onStatus)
        onStatus (juce::String::fromUTF8 ("Correção zerada (31 bandas)."));
}

void AutoEqWindow::onReMeasure()
{
    currentOutputIndex_ = 0;
    fallbackConfirmed_ = false;
    showStage3();
}
