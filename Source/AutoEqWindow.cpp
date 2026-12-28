#include "AutoEqWindow.h"

#include <cmath>

namespace
{
    // Gráfico comparativo da Etapa 3: curva alvo (ruído rosa, translúcida) vs.
    // captação do microfone (medida, translúcida). Eixo X log (20 Hz..20 kHz),
    // eixo Y em dBFS (-90..0). Sem alocação no paint além do path.
    class AutoEqGraphComponent : public juce::Component
    {
    public:
        void setCurves (const std::array<float, 31>& target, const std::array<float, 31>& measured)
        {
            target_ = target;
            measured_ = measured;
            hasData_ = true;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            auto b = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (juce::Colour (0xff20262c));
            g.fillRoundedRectangle (b, 6.0f);
            g.setColour (juce::Colour (0xff3a444d));
            g.drawRoundedRectangle (b, 6.0f, 1.0f);

            if (! hasData_)
            {
                g.setColour (juce::Colour (0xff94A3B8));
                g.setFont (juce::Font (11.0f));
                g.drawText (juce::String::fromUTF8 ("Aguardando medição..."),
                            getLocalBounds(), juce::Justification::centred);
                return;
            }

            // Grade de frequências (marcas de 1/3 de oitava).
            g.setColour (juce::Colour (0xff2c343b));
            for (int b2 = 0; b2 < 31; b2 += 3)
            {
                const float x = xFor (kGeqFreqs[b2]);
                g.drawVerticalLine ((int) x, b.getY() + 4, b.getBottom() - 4);
            }

            // Curva alvo (ruído rosa): translúcida, azul.
            drawCurve (g, target_, juce::Colour (0xff38BDF8).withAlpha (0.45f), 2.0f);
            // Captação do microfone (medida): translúcida, verde.
            drawCurve (g, measured_, juce::Colour (0xff4ADE80).withAlpha (0.45f), 2.0f);

            // Legenda.
            g.setFont (juce::Font (10.0f));
            g.setColour (juce::Colour (0xff38BDF8).withAlpha (0.8f));
            g.drawText (juce::String::fromUTF8 ("Alvo (ruído rosa)"), 10, 6, 160, 14, juce::Justification::topLeft);
            g.setColour (juce::Colour (0xff4ADE80).withAlpha (0.8f));
            g.drawText (juce::String::fromUTF8 ("Captação (medida)"), 10, 20, 160, 14, juce::Justification::topLeft);
        }

    private:
        float xFor (double hz) const
        {
            const float w = getWidth();
            const double lo = std::log10 (20.0), hi = std::log10 (20000.0);
            const double t = (std::log10 (juce::jmax (20.0, hz)) - lo) / (hi - lo);
            return juce::jlimit (0.0f, w, (float) (t * (w - 20.0f) + 10.0f));
        }

        float yFor (float db) const
        {
            const float h = getHeight();
            const float t = (juce::jlimit (-90.0f, 0.0f, db) + 90.0f) / 90.0f;
            return h - 10.0f - t * (h - 20.0f);
        }

        void drawCurve (juce::Graphics& g, const std::array<float, 31>& values,
                        juce::Colour colour, float thickness) const
        {
            juce::Path path;
            bool first = true;

            for (int b = 0; b < 31; ++b)
            {
                const auto pt = juce::Point<float> (xFor (kGeqFreqs[b]), yFor (values[(size_t) b]));

                if (first) { path.startNewSubPath (pt); first = false; }
                else       { path.lineTo (pt); }
            }

            g.setColour (colour);
            g.strokePath (path, juce::PathStrokeType (thickness));
        }

        std::array<float, 31> target_ {}, measured_ {};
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
      engine_ (model_, pinkNoise_)
{
    setUsingNativeTitleBar (false);
    setResizable (true, true);
    setResizeLimits (760, 560, 1400, 900);
    centreWithSize (940, 720);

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
    // panic mute no ruído rosa, solta o Player, restaura o snapshot (canal
    // RTA excluído da reativação de mix/on, permanece mutado) e destrói a
    // janela na próxima volta da message loop.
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
    shutdownDone_ = false;
    pinkNoiseActive_ = false;
    autoGainRunning_ = false;
    currentOutputIndex_ = 0;
    fallbackConfirmed_ = false;
    stage_ = Stage::Stage1;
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

void AutoEqWindow::stopPinkNoiseAndUpdateUi (const juce::String& statusText)
{
    // Para o Auto-Gain (se ativo), já juntando a thread, e desliga o ruído
    // rosa de verdade: fade-out curto de 30 ms, determinístico por amostra.
    cancelAutoGain();
    pinkNoise_.stop (0.03);
    pinkNoiseActive_ = false;

    // Reflete o desligamento no slider/label. O Timer não religa nem
    // sobrescreve esses controles (updateMeters só sincroniza com ruído ativo).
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

    if (onStatus)
        onStatus (statusText);
}

void AutoEqWindow::safeShutdown()
{
    if (shutdownDone_)
        return;

    shutdownDone_ = true;
    stopTimer();
    cancelAutoGain();   // engine_.stop() + join da thread (loop responsivo)

    // 1) Silencia o ruído rosa imediatamente (panic mute, sem sleep na UI) e
    //    solta o ponteiro do Player antes de qualquer destruição.
    autoEqCloseButtonSilence (pinkNoise_);
    pinkNoiseActive_ = false;

    if (noiseAttached_)
    {
        noiseAttached_ = false;

        if (onPinkNoiseDetached)
            onPinkNoiseDetached();
    }

    // 2) Restauração do snapshot (mix/on dos canais físicos EXCLUINDO o canal
    //    RTA, que permanece mutado; EQ/HPF/+48V do RTA) é feita pelo
    //    MainComponent, que conhece o estado OSC real da mesa.
    if (onShutdownRestore)
        onShutdownRestore();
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
    // Alimenta o motor RTA com a captura do canal RTA (fora da thread de
    // áudio: copyRtaSamples lê só atomics do Player). Só com ruído rosa ou
    // medição ativa — não gasta CPU ocioso.
    if ((pinkNoiseActive_ || engine_.isMeasuring()) && onFetchRtaSamples != nullptr)
    {
        const int n = onFetchRtaSamples (rtaBuffer_.data(), (int) rtaBuffer_.size());

        if (n > 0)
            engine_.analyzeBlock (rtaBuffer_.data(), n, 48000.0);
    }

    updateMeters();
}

void AutoEqWindow::updateMeters()
{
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

    // Auto-Gain terminou: libera o ajuste manual do nível e o botão "Medir".
    // Só vale se o ruído ainda estiver ligado — Desligar/Cancelar zera
    // autoGainRunning_ e pinkNoiseActive_, então o Timer não religa nada.
    if (autoGainRunning_ && ! engine_.isMeasuring())
    {
        autoGainRunning_ = false;

        if (pinkNoiseActive_)
        {
            if (measureBtn_ != nullptr)
                measureBtn_->setEnabled (true);

            if (noiseLevelSlider_ != nullptr)
            {
                noiseLevelSlider_->setEnabled (true);
                noiseLevelSlider_->setValue (pinkNoise_.level(), juce::dontSendNotification);
            }
        }
    }

    // Sincroniza o slider com o nível corrente (Auto-Gain muda o nível), mas
    // NUNCA quando o ruído está desligado: Desligar/Cancelar manda no ganho e
    // o Timer não pode sobrescrever o 0 nem reabilitar o controle.
    if (noiseLevelSlider_ != nullptr && pinkNoiseActive_ && ! autoGainRunning_
        && noiseLevelSlider_->isEnabled()
        && ! noiseLevelSlider_->isMouseButtonDown())
    {
        noiseLevelSlider_->setValue (pinkNoise_.level(), juce::dontSendNotification);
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
    };
    panel->addAndMakeVisible (rtaBox);
    rtaBox->setBounds (190, 230, 140, 26);

    auto* nextBtn = new juce::TextButton (juce::String::fromUTF8 ("Preparar e avançar →"));
    nextBtn->setTooltip (juce::String::fromUTF8 (
        "Snapshot do estado atual (mix/on dos 16 canais, EQ/HPF/+48V/Gate/Comp do canal "
        "RTA e EQ por saída) antes de mutar os canais e preparar a medição."));
    nextBtn->onClick = [this]
    {
        // Snapshot + preparação (mute dos canais, EQ/HPF do RTA off, +48V com
        // aviso) — implementado pelo MainComponent via OSC real.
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
    noiseBtn->onClick = [this] { onStartPinkNoise(); };
    panel->addAndMakeVisible (noiseBtn);
    noiseBtn->setBounds (20, 60, 170, 34);

    auto* stopBtn = new juce::TextButton (juce::String::fromUTF8 ("Desligar"));
    stopBtn->onClick = [this] { onStopPinkNoise(); };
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
    info->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    info->setMinimumHorizontalScale (0.8f);
    panel->addAndMakeVisible (info);
    info->setBounds (20, 150, 690, 36);

    // Ajuste manual do nível do ruído rosa: liberado após o Auto-Gain.
    levelLabel_ = new juce::Label();
    levelLabel_->setText (juce::String::fromUTF8 ("Nível do ruído (ajuste manual):"),
                          juce::dontSendNotification);
    levelLabel_->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (levelLabel_);
    levelLabel_->setBounds (20, 196, 220, 24);

    noiseLevelSlider_ = new juce::Slider (juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
    noiseLevelSlider_->setRange (0.0, 1.0, 0.001);
    noiseLevelSlider_->setValue (pinkNoise_.level());
    noiseLevelSlider_->setTextBoxIsEditable (false);
    noiseLevelSlider_->setEnabled (false);   // liberado após o Auto-Gain
    noiseLevelSlider_->setColour (juce::Slider::textBoxTextColourId, MixerTheme::textPrimary);
    noiseLevelSlider_->onValueChange = [safeLevel = juce::Component::SafePointer<AutoEqWindow> (this)]
    {
        if (safeLevel != nullptr && safeLevel->noiseLevelSlider_ != nullptr)
            safeLevel->pinkNoise_.setLevel ((float) safeLevel->noiseLevelSlider_->getValue());
    };
    panel->addAndMakeVisible (noiseLevelSlider_);
    noiseLevelSlider_->setBounds (250, 196, 300, 26);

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
        "Gráfico comparativo (ruído rosa vs. captação do microfone, translúcido): "
        "azul = alvo, verde = medido."),
        juce::dontSendNotification);
    graphHint->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    graphHint->setMinimumHorizontalScale (0.8f);
    panel->addAndMakeVisible (graphHint);
    graphHint->setBounds (20, 146, 690, 20);

    // Gráfico comparativo translúcido (alvo vs. captação), atualizado a cada medição.
    graph_ = new AutoEqGraphComponent();
    panel->addAndMakeVisible (graph_);
    graph_->setBounds (20, 176, juce::jmin (700, getWidth() - 40), juce::jmin (300, getHeight() - 280));

    auto* nextBtn = new juce::TextButton (juce::String::fromUTF8 ("Avançar →"));
    nextBtn->onClick = [this] { showStage4(); };
    panel->addAndMakeVisible (nextBtn);
    nextBtn->setBounds (getWidth() - 140, getHeight() - 56, 120, 36);

    content_ = panel;
    addAndMakeVisible (content_);
    content_->setBounds (getLocalBounds());   // painel preenche a janela (senão 0x0 e tudo é clipado)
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
    }

    auto* panel = new juce::Component();

    auto* title = new juce::Label();
    title->setText (juce::String::fromUTF8 ("AutoEQ — Etapa 4: Antes / Correção aplicada / Depois"),
                    juce::dontSendNotification);
    title->setFont (juce::Font (16.0f, juce::Font::bold));
    title->setColour (juce::Label::textColourId, MixerTheme::textPrimary);
    panel->addAndMakeVisible (title);
    title->setBounds (20, 16, 650, 28);

    // 31 faders editáveis (correção por banda, ±15 dB).
    const int faderH = 130;
    const int rowY = 60;

    for (int b = 0; b < 31; ++b)
    {
        auto* freqLabel = new juce::Label();
        freqLabel->setText (juce::String (kGeqFreqs[b], 0) + " Hz", juce::dontSendNotification);
        freqLabel->setFont (MixerTheme::monoFont (9.0f, false));
        freqLabel->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
        panel->addAndMakeVisible (freqLabel);
        freqLabel->setBounds (20 + b * 22, rowY + faderH + 4, 40, 16);

        auto* slider = new juce::Slider (juce::Slider::LinearVertical, juce::Slider::NoTextBox);
        slider->setRange (-15.0, 15.0, 0.5);
        slider->setValue (model_.geqGain (b));
        slider->setColour (juce::Slider::trackColourId, MixerTheme::focus);
        slider->onValueChange = [this, b, slider] { model_.setGeqGain (b, slider->getValue()); };
        panel->addAndMakeVisible (slider);
        slider->setBounds (20 + b * 22, rowY, 16, faderH);
    }

    // Rótulos claros das três curvas.
    auto* legend = new juce::Label();
    legend->setText (juce::String::fromUTF8 (
        "Antes (curva medida) · Correção aplicada (31 faders abaixo) · Depois (alvo plano)"),
        juce::dontSendNotification);
    legend->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
    panel->addAndMakeVisible (legend);
    legend->setBounds (20, rowY + faderH + 26, 690, 22);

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
    keepBtn->setBounds (380, getHeight() - 60, 200, 28);

    content_ = panel;
    addAndMakeVisible (content_);
    content_->setBounds (getLocalBounds());   // painel preenche a janela (senão 0x0 e tudo é clipado)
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

void AutoEqWindow::onStartPinkNoise()
{
    // Reinício limpo: se havia Auto-Gain rodando, cancela antes.
    if (autoGainRunning_)
        cancelAutoGain();

    pinkNoise_.setLevel (0.25f);
    pinkNoise_.start (0.4);   // habilita + fade-in de 0,4 s
    pinkNoiseActive_ = true;

    if (onPinkNoiseAttached)
    {
        onPinkNoiseAttached (pinkNoise_);
        noiseAttached_ = true;
    }

    if (noiseLevelSlider_ != nullptr)
        noiseLevelSlider_->setValue (0.25, juce::dontSendNotification);

    if (levelLabel_ != nullptr)
        levelLabel_->setText (juce::String::fromUTF8 ("Nível do ruído: ligado (fade-in 0,4 s)"),
                              juce::dontSendNotification);

    if (onStatus)
        onStatus (juce::String::fromUTF8 ("Ruído rosa ligado (fade-in 0,4 s)."));
}

void AutoEqWindow::onStopPinkNoise()
{
    // Para o Auto-Gain (se ativo), desliga o PinkNoise com fade-out de 30 ms
    // (determinístico por amostra) e atualiza slider/label. O Timer continua
    // rodando para os medidores, mas não religa nem sobrescreve o ganho.
    stopPinkNoiseAndUpdateUi (juce::String::fromUTF8 ("Ruído rosa desligado (fade-out 30 ms)."));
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

    // Atualiza o gráfico comparativo (alvo translúcido vs. captação translúcida).
    if (graph_ != nullptr)
        if (auto* graph = dynamic_cast<AutoEqGraphComponent*> (graph_))
            graph->setCurves (m.targetDb, m.measuredDb);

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
