#pragma once

#include "LatencyTools.h"
#include "MixerTheme.h"
#include "Player.h"
#include "AppSettings.h"
#include "XAirRoutingModel.h"   // resumo da rota ativa (camada pura, sem OSC/GUI)

namespace ar = XAirRouting;

// ============================================================================
// Teste de latência real por loopback físico (cabo XLR).
//
// O diálogo separa claramente:
//  - IO de Saída (Output USB): TODOS os canais de saída ativos do dispositivo
//    aberto no AudioDeviceManager (ex.: Out 1..Out 18, com nome real do
//    driver) — não é limitado a canais de gravação/faixa;
//  - Destino / Referência Física (XLR / Aux / Bus): Main LR, Bus 1-6, Aux 1-6
//    ou Ch Direct — documenta qual saída XLR da mesa alimenta o cabo e é
//    persistido junto ao preset de loopback em AppSettings (settings.xml);
//  - Input (Return): canal USB ativo onde o cabo XLR retorna, com opção de
//    incluir os slots de plugin do canal na medição.
//
// O app envia um sinal PRBS curto (~32 ms) na saída escolhida e captura a
// entrada escolhida, sem alocar, bloquear ou fazer OSC/I/O na thread de áudio
// (ver Player::startLoopbackProbe). A correlação cruzada
// (LatencyTools::Loopback::findDelay) devolve o atraso de ida e volta;
// comparado com a estimativa do driver (getInputLatency + getOutputLatency) e
// com a latência declarada dos plugins, mostra o delta não declarado
// (conversor/USB/mesa) e salva a calibração por dispositivo em AppSettings.
//
// Com "Incluir plugins", o probe é injetado ANTES da cadeia do canal escolhido
// e atravessa os slots de plugin antes de sair na Output USB desse mesmo canal
// (o canal da cadeia é o próprio índice do IO de Saída).
//
// O roteamento físico (canal -> Destino / Aux/Bus/Main LR -> saída XLR) NÃO é
// escrito via OSC: o diálogo mostra a orientação (routingGuide) para configurar
// na mesa antes de iniciar. O único OSC usado aqui é o comando já existente de
// fonte USB/RTN do canal (/ch/NN/preamp/rtnsw), disparado por botão na message
// thread. Tudo neste componente roda na message thread; nada aqui toca a
// callback de áudio.
// ============================================================================
class LoopbackDialogComponent : public juce::Component,
                                private juce::Timer
{
public:
    std::function<void()> onCalibrationChanged;   // Main salva settings.xml
    std::function<bool()> isBusy;                 // reprodução/gravação em andamento?
    // Ativa a fonte USB/RTN do canal (0-based) via OSC existente. Retorna false
    // se a mesa não estiver conectada. Chamado só na message thread.
    std::function<bool (int)> prepareUsbSource;
    // Abre o painel de roteamento In/Out (estilo X AIR Edit). Message thread.
    std::function<void()> openInRouting;

    LoopbackDialogComponent (Player& p, juce::AudioDeviceManager& dm, AppSettings& s)
        : player (p), deviceManager (dm), settings (s)
    {
        addAndMakeVisible (titleLabel);
        titleLabel.setText (juce::String::fromUTF8 ("Medir latência real (loopback)"), juce::dontSendNotification);
        titleLabel.setFont (juce::Font (15.0f, juce::Font::bold));
        titleLabel.setColour (juce::Label::textColourId, MixerTheme::textPrimary);

        addAndMakeVisible (infoLabel);
        infoLabel.setText (juce::String::fromUTF8 (
            "1. Pare a reprodução e a gravação antes de medir.\n"
            "2. IO de Saída e Input (Return) = canais ativos do dispositivo aberto no app.\n"
            "3. Destino físico = saída XLR da mesa que fecha o cabo; só documenta o preset e orienta o roteamento.\n"
            "4. \"Incluir plugins\" mede o TOTAL atravessando a cadeia do canal escolhido.\n"
            "5. O medidor mostra o retorno e o resultado exibe só o TOTAL medido."),
            juce::dontSendNotification);
        infoLabel.setFont (juce::Font (12.0f));
        infoLabel.setJustificationType (juce::Justification::topLeft);
        infoLabel.setMinimumHorizontalScale (0.8f);
        infoLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);

        setupCombo (outBox);
        setupCombo (destBox);
        setupCombo (inBox);

        outBox.setTooltip (juce::String::fromUTF8 (
            "IO de Saída (Output USB): todos os canais de saída ativos do dispositivo aberto no AudioDeviceManager "
            "(com o nome real do driver), não só canais de gravação/faixa."));
        destBox.setTooltip (juce::String::fromUTF8 (
            "Destino / Referência Física (XLR / Aux / Bus): saída da mesa que alimenta o cabo de retorno "
            "(Main LR, Bus 1-6, Aux 1-6 ou Ch Direct). Fica salvo no preset de loopback; "
            "o roteamento é configurado na mesa (não há OSC para isso)."));
        inBox.setTooltip (juce::String::fromUTF8 (
            "Input (Return): canal de entrada ativo do dispositivo (USB Return) onde o cabo XLR retorna."));

        outBox.onChange = [this] { rememberSelection(); refreshGuide(); };
        destBox.onChange = [this] { rememberSelection(); refreshGuide(); };
        inBox.onChange = [this] { rememberSelection(); refreshGuide(); };
        addAndMakeVisible (outBox);
        addAndMakeVisible (destBox);
        addAndMakeVisible (inBox);

        addAndMakeVisible (outLabel);
        addAndMakeVisible (destLabel);
        addAndMakeVisible (inLabel);
        outLabel.setText (juce::String::fromUTF8 ("IO de Saída (Output USB)"), juce::dontSendNotification);
        destLabel.setText (juce::String::fromUTF8 ("Destino físico (XLR / Aux / Bus)"), juce::dontSendNotification);
        inLabel.setText (juce::String::fromUTF8 ("Input (Return) — entrada USB"), juce::dontSendNotification);

        for (auto* l : { &outLabel, &destLabel, &inLabel })
        {
            l->setFont (juce::Font (11.0f));
            l->setColour (juce::Label::textColourId, MixerTheme::textSecondary);
        }

        // Destino / Referência Física (persistido junto ao preset de loopback).
        for (int i = 0; i < LatencyTools::Loopback::kNumPhysicalDestinations; ++i)
            destBox.addItem (LatencyTools::Loopback::physicalDestinationLabel (i), i + 1);

        destBox.setSelectedItemIndex (
            LatencyTools::Loopback::clampPhysicalDestination (settings.loopbackDestination),
            juce::dontSendNotification);

        chainToggle.setButtonText (juce::String::fromUTF8 ("Incluir plugins na cadeia (mede atravessando os plugins do canal do IO de Saída)"));
        chainToggle.setColour (juce::ToggleButton::textColourId, MixerTheme::textSecondary);
        chainToggle.setColour (juce::ToggleButton::tickColourId, MixerTheme::focus);
        chainToggle.onClick = [this] { onChainToggled(); };
        addAndMakeVisible (chainToggle);
        updateChainMode();

        addAndMakeVisible (chainLabel);
        chainLabel.setFont (MixerTheme::monoFont (10.5f, false));
        chainLabel.setJustificationType (juce::Justification::topLeft);
        chainLabel.setMinimumHorizontalScale (0.75f);
        chainLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);

        addAndMakeVisible (guideLabel);
        guideLabel.setFont (MixerTheme::monoFont (10.5f, false));
        guideLabel.setJustificationType (juce::Justification::topLeft);
        guideLabel.setMinimumHorizontalScale (0.72f);
        guideLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);

        // Resumo da rota ativa do painel In/Out (estado persistido em
        // settings.xml). Só leitura: nenhum OSC é escrito aqui — a separação
        // entre IO USB (loopbackOutCh) e referência física
        // (loopbackDestination) permanece intacta.
        addAndMakeVisible (routeLabel);
        routeLabel.setFont (MixerTheme::monoFont (10.5f, false));
        routeLabel.setJustificationType (juce::Justification::topLeft);
        routeLabel.setMinimumHorizontalScale (0.72f);
        routeLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);

        setupButton (startButton, MixerTheme::interactive, MixerTheme::textPrimary, true);
        startButton.setButtonText (juce::String::fromUTF8 ("Iniciar medição"));
        startButton.onClick = [this] { startMeasurement(); };

        setupButton (usbButton, MixerTheme::surface, MixerTheme::textPrimary, false);
        usbButton.setButtonText (juce::String::fromUTF8 ("Fonte USB (OSC)"));
        usbButton.setTooltip (juce::String::fromUTF8 (
            "Usa o comando OSC já existente (/ch/NN/preamp/rtnsw) para colocar o canal escolhido como fonte de retorno USB (RTN) na mesa.\n"
            "Não altera o roteamento Aux/Bus/Main LR/Ch Direct: configure-o na mesa (veja a orientação)."));
        usbButton.onClick = [this] { requestUsbSource(); };

        setupButton (clearButton, MixerTheme::surface, MixerTheme::textSecondary, false);
        clearButton.setButtonText (juce::String::fromUTF8 ("Limpar calibração"));
        clearButton.onClick = [this]
        {
            settings.loopbackDeviceName.clear();
            settings.loopbackOffsetMs = 0.0;
            settings.loopbackMeasuredMs = 0.0;

            if (onCalibrationChanged)
                onCalibrationChanged();

            refreshCalibrationLabel();
            setStatus (juce::String::fromUTF8 ("Calibração removida."), MixerTheme::textSecondary);
        };

        // Ponte com o roteamento In/Out (estilo X AIR Edit): abre o painel para
        // configurar visualmente a origem de cada saída (ex.: Aux 6 <- Ch 11).
        setupButton (routingButton, MixerTheme::surface, MixerTheme::textPrimary, false);
        routingButton.setButtonText (juce::String::fromUTF8 ("Abrir In/Out Routing"));
        routingButton.setTooltip (juce::String::fromUTF8 (
            "Abre o painel de roteamento In/Out (Input, USB Returns, USB Sends, Ultranet, Aux Out, Main Out) "
            "para configurar a origem de cada saída na mesa."));
        routingButton.onClick = [this] { if (openInRouting) openInRouting(); };

        setupButton (closeButton, MixerTheme::surface, MixerTheme::textSecondary, false);
        closeButton.setButtonText (juce::String::fromUTF8 ("Fechar"));
        closeButton.onClick = [this]
        {
            stopTimer();
            player.cancelLoopbackProbe();

            if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
                w->exitModalState (0);
        };

        addAndMakeVisible (startButton);
        addAndMakeVisible (usbButton);
        addAndMakeVisible (clearButton);
        addAndMakeVisible (routingButton);
        addAndMakeVisible (closeButton);

        addAndMakeVisible (signalLabel);
        signalLabel.setFont (MixerTheme::monoFont (11.0f, false));
        signalLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);
        signalLabel.setJustificationType (juce::Justification::centredLeft);
        signalLabel.setText (juce::String::fromUTF8 ("Medidor de retorno: ocioso."),
                             juce::dontSendNotification);

        addAndMakeVisible (resultLabel);
        resultLabel.setFont (MixerTheme::monoFont (11.5f, false));
        resultLabel.setJustificationType (juce::Justification::topLeft);
        resultLabel.setMinimumHorizontalScale (0.7f);
        resultLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);

        addAndMakeVisible (calLabel);
        calLabel.setFont (MixerTheme::monoFont (10.5f, false));
        calLabel.setJustificationType (juce::Justification::centredLeft);
        calLabel.setColour (juce::Label::textColourId, MixerTheme::textTertiary);

        refreshDeviceChoices();
        refreshCalibrationLabel();
        refreshGuide();

        // Poller leve (message thread): se o painel In/Out salvar um novo
        // estado enquanto este diálogo está aberto, o resumo se atualiza.
        lastSeenRoutingState = settings.inOutRoutingState;
        scheduleRoutePoll();

        setStatus (juce::String::fromUTF8 ("Pronto. Escolha IO de Saída, Destino físico e Input (Return); configure a mesa conforme a orientação acima."),
                   MixerTheme::textSecondary);
    }

    ~LoopbackDialogComponent() override
    {
        stopTimer();
        player.cancelLoopbackProbe();
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (18, 14);

        titleLabel.setBounds (r.removeFromTop (24));
        r.removeFromTop (4);
        infoLabel.setBounds (r.removeFromTop (82));
        r.removeFromTop (8);

        auto row = r.removeFromTop (24);
        outLabel.setBounds (row.removeFromLeft (210));
        row.removeFromLeft (8);
        outBox.setBounds (row.removeFromLeft (juce::jmin (320, row.getWidth())));
        r.removeFromTop (4);

        row = r.removeFromTop (24);
        destLabel.setBounds (row.removeFromLeft (210));
        row.removeFromLeft (8);
        destBox.setBounds (row.removeFromLeft (juce::jmin (320, row.getWidth())));
        r.removeFromTop (4);

        row = r.removeFromTop (24);
        inLabel.setBounds (row.removeFromLeft (210));
        row.removeFromLeft (8);
        inBox.setBounds (row.removeFromLeft (juce::jmin (320, row.getWidth())));
        r.removeFromTop (6);

        chainToggle.setBounds (r.removeFromTop (24));
        r.removeFromTop (4);

        chainLabel.setBounds (r.removeFromTop (30));
        r.removeFromTop (4);

        guideRect = r.removeFromTop (152);
        guideLabel.setBounds (guideRect.reduced (8, 6));
        r.removeFromTop (6);

        routeRect = r.removeFromTop (58);
        routeLabel.setBounds (routeRect.reduced (8, 4));
        r.removeFromTop (6);

        auto buttons = r.removeFromTop (30);
        startButton.setBounds (buttons.removeFromLeft (120));
        buttons.removeFromLeft (8);
        usbButton.setBounds (buttons.removeFromLeft (178));
        buttons.removeFromLeft (8);
        clearButton.setBounds (buttons.removeFromLeft (140));
        buttons.removeFromLeft (8);
        routingButton.setBounds (buttons.removeFromLeft (160));
        auto buttonsRight = buttons;
        closeButton.setBounds (buttonsRight.removeFromRight (84));
        r.removeFromTop (8);

        signalLabel.setBounds (r.removeFromTop (18));
        meterRect = r.removeFromTop (10).reduced (0, 3);   // barra do medidor
        r.removeFromTop (6);

        calLabel.setBounds (r.removeFromBottom (22));
        r.removeFromBottom (4);
        resultLabel.setBounds (r);
    }

    void paint (juce::Graphics& g) override
    {
        // Caixa da orientação de roteamento na mesa.
        if (guideRect.getWidth() > 0 && guideRect.getHeight() > 0)
        {
            g.setColour (MixerTheme::well);
            g.fillRoundedRectangle (guideRect.toFloat(), 4.0f);
            g.setColour (MixerTheme::border);
            g.drawRoundedRectangle (guideRect.toFloat().reduced (0.5f), 4.0f, 1.0f);
        }

        // Caixa do resumo da rota ativa (painel In/Out).
        if (routeRect.getWidth() > 0 && routeRect.getHeight() > 0)
        {
            g.setColour (MixerTheme::well);
            g.fillRoundedRectangle (routeRect.toFloat(), 4.0f);
            g.setColour (MixerTheme::border);
            g.drawRoundedRectangle (routeRect.toFloat().reduced (0.5f), 4.0f, 1.0f);
        }

        // Barra do medidor de retorno (preenchida pelo pico capturado na entrada).
        if (meterRect.getWidth() <= 0 || meterRect.getHeight() <= 0)
            return;

        g.setColour (MixerTheme::well);
        g.fillRoundedRectangle (meterRect.toFloat(), 3.0f);
        g.setColour (MixerTheme::border);
        g.drawRoundedRectangle (meterRect.toFloat(), 3.0f, 1.0f);

        if (meterActive && meterLevel > 0.0f)
        {
            // 0..1 -> largura; cor: verde com sinal, âmbar fraco.
            const float w = juce::jlimit (0.0f, 1.0f, meterLevel) * (float) meterRect.getWidth();
            const bool strong = meterLevel >= 0.01f;   // ~ -40 dBFS
            g.setColour (strong ? MixerTheme::ledOn : MixerTheme::amber);
            g.fillRoundedRectangle (juce::Rectangle<float> ((float) meterRect.getX(),
                                                            (float) meterRect.getY(),
                                                            w, (float) meterRect.getHeight()), 3.0f);
        }
    }

private:
    void setupCombo (juce::ComboBox& box)
    {
        box.setColour (juce::ComboBox::backgroundColourId, MixerTheme::well);
        box.setColour (juce::ComboBox::textColourId, MixerTheme::textPrimary);
        box.setColour (juce::ComboBox::outlineColourId, MixerTheme::border);
        box.setColour (juce::ComboBox::focusedOutlineColourId, MixerTheme::focus);
        box.setColour (juce::ComboBox::arrowColourId, MixerTheme::textSecondary);
    }

    void setupButton (juce::TextButton& b, juce::Colour bg, juce::Colour fg, bool strong)
    {
        b.setColour (juce::TextButton::buttonColourId, bg);
        b.setColour (juce::TextButton::buttonOnColourId, MixerTheme::focus);
        b.setColour (juce::TextButton::textColourOffId, fg);
        b.setColour (juce::TextButton::textColourOnId, MixerTheme::bg);
        (void) strong;
    }

    // Persiste a seleção atual (IO de Saída, Destino físico e Input/Return)
    // junto ao preset de loopback em settings.xml. Só message thread.
    void rememberSelection()
    {
        if (outBox.getSelectedItemIndex() >= 0)
            settings.loopbackOutCh = outBox.getSelectedId();

        if (inBox.getSelectedItemIndex() >= 0)
            settings.loopbackInCh = inBox.getSelectedId();

        if (destBox.getSelectedItemIndex() >= 0)
            settings.loopbackDestination = LatencyTools::Loopback::clampPhysicalDestination (destBox.getSelectedItemIndex());

        settings.save();
    }

    void refreshDeviceChoices()
    {
        outBox.clear (juce::dontSendNotification);
        inBox.clear (juce::dontSendNotification);

        if (auto* dev = deviceManager.getCurrentAudioDevice())
        {
            const auto outs = dev->getOutputChannelNames();
            const auto ins  = dev->getInputChannelNames();

            // Lista TODOS os canais ativos do dispositivo (nome real do driver),
            // não apenas canais de gravação/faixa.
            for (int i = 0; i < outs.size(); ++i)
                outBox.addItem (LatencyTools::Loopback::outputIoLabel (i, outs[i]), i + 1);

            for (int i = 0; i < ins.size(); ++i)
                inBox.addItem (LatencyTools::Loopback::inputIoLabel (i, ins[i]), i + 1);

            // Restaura a última seleção (entrada/saída); sem seleção salva ou
            // fora de faixa, cai no último canal.
            const int outIdx = LatencyTools::Loopback::channelIndexForSavedId (settings.loopbackOutCh, outs.size());

            if (outIdx >= 0)
                outBox.setSelectedItemIndex (outIdx, juce::dontSendNotification);

            const int inIdx = LatencyTools::Loopback::channelIndexForSavedId (settings.loopbackInCh, ins.size());

            if (inIdx >= 0)
                inBox.setSelectedItemIndex (inIdx, juce::dontSendNotification);
        }

        const bool ok = outBox.getNumItems() > 0 && inBox.getNumItems() > 0;
        startButton.setEnabled (ok);

        if (! ok)
            setStatus (juce::String::fromUTF8 ("Nenhum dispositivo de áudio aberto."), MixerTheme::amber);

        refreshGuide();
    }

    void refreshCalibrationLabel()
    {
        auto* dev = deviceManager.getCurrentAudioDevice();
        const auto devName = dev != nullptr ? dev->getName() : juce::String();

        if (devName.isNotEmpty() && settings.loopbackDeviceName == devName && settings.loopbackMeasuredMs > 0.0)
        {
            const double off = settings.loopbackOffsetMs;
            calLabel.setText (juce::String::fromUTF8 ("Calibração ativa (") + devName + "): "
                                  + (off >= 0.0 ? "+" : "-") + LatencyTools::formatMs (std::abs (off)) + " ms"
                                  + juce::String::fromUTF8 (" | medido no loopback: ")
                                  + LatencyTools::formatMs (settings.loopbackMeasuredMs) + " ms",
                              juce::dontSendNotification);
        }
        else
        {
            calLabel.setText (juce::String::fromUTF8 ("Sem calibração de loopback para este dispositivo."),
                              juce::dontSendNotification);
        }
    }

    void setStatus (const juce::String& text, juce::Colour colour)
    {
        resultLabel.setColour (juce::Label::textColourId, colour);
        resultLabel.setText (text, juce::dontSendNotification);
    }

    void setControlsEnabled (bool enabled)
    {
        const bool hasChannels = outBox.getNumItems() > 0 && inBox.getNumItems() > 0;
        startButton.setEnabled (enabled && hasChannels);
        outBox.setEnabled (enabled);
        destBox.setEnabled (enabled);
        inBox.setEnabled (enabled);
        chainToggle.setEnabled (enabled);
        usbButton.setEnabled (enabled && hasChannels && outBox.getSelectedItemIndex() >= 0 && prepareUsbSource != nullptr);
        clearButton.setEnabled (enabled);
        routingButton.setEnabled (enabled);
    }

    // Canais (0-based) que têm ao menos um plugin carregado e que existem nos
    // canais do dispositivo (o loop ao vivo usa no máximo kNumInputChannels).
    std::vector<int> channelsWithPlugins() const
    {
        std::vector<int> out;
        const int limit = juce::jmin (outBox.getNumItems(), inBox.getNumItems(), kNumInputChannels);

        for (int ch = 0; ch < limit; ++ch)
            if (player.chainPluginCount (ch) > 0)
                out.push_back (ch);

        return out;
    }

    LatencyTools::Loopback::RoutingConfig currentRouting() const
    {
        LatencyTools::Loopback::RoutingConfig c;
        c.outputChannel = outBox.getSelectedItemIndex();
        c.inputChannel = inBox.getSelectedItemIndex();
        c.physicalDestination = LatencyTools::Loopback::clampPhysicalDestination (
            destBox.getSelectedItemIndex());

        const bool includeChain = chainToggle.getToggleState();
        c.chainChannel = LatencyTools::Loopback::chainChannelForOutput (c.outputChannel, includeChain);

        if (c.chainChannel >= 0)
        {
            c.chainPluginCount = player.chainPluginCount (c.chainChannel);
            c.chainDeclaredMs = player.chainLatencyMs (c.chainChannel);
        }

        c.bypassAll = player.getBypassAll();
        return c;
    }

    // No modo "com plugins" o probe sai na saída USB do próprio canal da
    // cadeia (mapeamento 1:1 do loop ao vivo); o combo continua sendo o IO de
    // Saída e o canal da cadeia é o mesmo índice.
    void updateChainMode()
    {
        const bool chain = chainToggle.getToggleState();

        outLabel.setText (chain ? juce::String::fromUTF8 ("IO de Saída (Output USB) — canal da cadeia")
                                : juce::String::fromUTF8 ("IO de Saída (Output USB)"),
                          juce::dontSendNotification);
    }

    // Atualiza o resumo do modo ("Cadeia:"), a orientação de roteamento na
    // mesa (com o Destino físico escolhido), o resumo da rota ativa (In/Out)
    // e o botão de fonte USB/RTN.
    void refreshGuide()
    {
        const auto cfg = currentRouting();

        chainLabel.setText (LatencyTools::Loopback::chainSummary (cfg), juce::dontSendNotification);
        const bool warn = cfg.chainChannel >= 0 && (cfg.bypassAll || cfg.chainPluginCount <= 0);
        chainLabel.setColour (juce::Label::textColourId, warn ? MixerTheme::amber : MixerTheme::textSecondary);

        guideLabel.setText (LatencyTools::Loopback::routingGuide (cfg), juce::dontSendNotification);
        refreshRouteSummary (cfg);

        usbButton.setButtonText (cfg.outputChannel >= 0
                                     ? juce::String::fromUTF8 ("USB/RTN canal ") + juce::String (cfg.outputChannel + 1)
                                           + juce::String::fromUTF8 (" (OSC)")
                                     : juce::String::fromUTF8 ("Fonte USB (OSC)"));
        usbButton.setEnabled (! isTimerRunning() && cfg.outputChannel >= 0 && prepareUsbSource != nullptr);
    }

    // Resumo da rota ativa do painel In/Out (estado vivo persistido em
    // settings.xml pelo XAirRoutingPanel). Só leitura — não envia OSC nem
    // salva settings.xml; a separação IO USB <-> referência física permanece.
    void refreshRouteSummary (const LatencyTools::Loopback::RoutingConfig& cfg)
    {
        ar::RoutingState st;

        if (! ar::stateFromXml (settings.inOutRoutingState, st))
        {
            routeLabel.setText (juce::String::fromUTF8 (
                "Rota ativa (In/Out): sem estado salvo — use \"Abrir In/Out Routing\" "
                "para configurar a matriz e persistir o preset."),
                juce::dontSendNotification);
            routeLabel.setColour (juce::Label::textColourId, MixerTheme::textTertiary);
            return;
        }

        const auto dest = ar::routeSummaryForDestination (st, cfg.physicalDestination);
        const auto usb  = ar::usbSendSummary (st, cfg.outputChannel);
        const auto warn = ar::routeConsistencyWarning (st, cfg.physicalDestination, cfg.outputChannel);

        juce::String text = juce::String::fromUTF8 ("Rota ativa (In/Out): ") + dest;

        if (usb.isNotEmpty())
            text << "\n" << usb;

        if (warn.isNotEmpty())
        {
            text << "\n" << warn;
            routeLabel.setColour (juce::Label::textColourId, MixerTheme::amber);
        }
        else
        {
            routeLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);
        }

        routeLabel.setText (text, juce::dontSendNotification);
    }

    // Poller do estado In/Out externo: roda só na message thread, compara o
    // String já carregado em memória (sem disco) e reparseia apenas quando
    // mudou. Reagenda-se enquanto o componente viver (SafePointer corta no
    // destrutor). Não interfere no timer de medição (juce::Timer é único).
    void scheduleRoutePoll()
    {
        juce::Component::SafePointer<LoopbackDialogComponent> safe (this);

        juce::Timer::callAfterDelay (400, [safe]
        {
            if (safe == nullptr)
                return;

            if (safe->settings.inOutRoutingState != safe->lastSeenRoutingState)
            {
                safe->lastSeenRoutingState = safe->settings.inOutRoutingState;
                safe->refreshRouteSummary (safe->currentRouting());
            }

            safe->scheduleRoutePoll();
        });
    }

    // Ao marcar "Incluir plugins": acha os canais com plugin, já seleciona o
    // primeiro como canal da cadeia e mostra quais estão disponíveis. Evita o
    // usuário ter que adivinhar qual canal escolher.
    void onChainToggled()
    {
        updateChainMode();

        if (! chainToggle.getToggleState())
        {
            refreshGuide();
            repaint();
            setStatus (juce::String::fromUTF8 ("Modo sem plugins: o TOTAL mede só interface e mesa (plugins fora)."),
                       MixerTheme::textSecondary);
            return;
        }

        const auto withPlugins = channelsWithPlugins();

        if (withPlugins.empty())
        {
            refreshGuide();
            repaint();
            setStatus (juce::String::fromUTF8 ("Nenhum canal disponível tem plugins carregados. "
                                               "Carregue um plugin num canal ou desmarque \"Incluir plugins\"."),
                       MixerTheme::amber);
            return;
        }

        // Só troca o canal da cadeia se o atual NÃO tem plugin — não sobrescreve
        // uma escolha válida do usuário (e não mexe na entrada).
        const int currentIdx = outBox.getSelectedItemIndex();
        const bool currentHas = currentIdx >= 0 && player.chainPluginCount (currentIdx) > 0;

        if (! currentHas)
            outBox.setSelectedId (withPlugins.front() + 1, juce::dontSendNotification);   // id = índice+1

        refreshGuide();
        repaint();

        juce::String names;

        for (int c : withPlugins)
        {
            if (! names.isEmpty())
                names << ", ";

            names << juce::String (c + 1);
        }

        const int sel = outBox.getSelectedItemIndex() + 1;

        setStatus (juce::String::fromUTF8 ("Canal da cadeia: ") + juce::String (sel)
                   + juce::String::fromUTF8 ("  |  com plugin: ") + names
                   + juce::String::fromUTF8 (". O probe atravessa a cadeia e sai na Output USB ")
                   + juce::String (sel) + ".",
                   MixerTheme::focus);
    }

    // Botão opcional: reutiliza o OSC já existente da fonte USB/RTN do canal.
    // Não escreve o roteamento Aux/Bus/Main LR/Ch Direct (não há OSC garantido).
    void requestUsbSource()
    {
        if (isTimerRunning())
            return;

        if ((isBusy && isBusy()) || player.isPlaying())
        {
            setStatus (juce::String::fromUTF8 ("Pare a reprodução e a gravação antes de trocar a fonte do canal."),
                       MixerTheme::amber);
            return;
        }

        const int ch = outBox.getSelectedItemIndex();

        if (ch < 0 || ch >= kNumChannels)
        {
            setStatus (juce::String::fromUTF8 ("Escolha o IO de Saída (Output USB) antes de ativar a fonte USB."),
                       MixerTheme::amber);
            return;
        }

        if (! prepareUsbSource || ! prepareUsbSource (ch))
        {
            setStatus (juce::String::fromUTF8 ("Mesa não conectada via OSC. Ative a conexão ou troque a fonte do canal ")
                           + juce::String (ch + 1)
                           + juce::String::fromUTF8 (" para USB/RTN na mesa (veja a orientação)."),
                       MixerTheme::amber);
            return;
        }

        const auto destName = LatencyTools::Loopback::physicalDestinationLabel (destBox.getSelectedItemIndex());

        setStatus (juce::String::fromUTF8 ("Fonte USB (RTN) ativada no canal ") + juce::String (ch + 1)
                       + juce::String::fromUTF8 (" via OSC (comando existente). O roteamento para o destino físico (")
                       + destName + juce::String::fromUTF8 (") continua manual na mesa."),
                   MixerTheme::focus);
    }

    void startMeasurement()
    {
        if (isTimerRunning())
            return;

        if ((isBusy && isBusy()) || player.isPlaying())
        {
            setStatus (juce::String::fromUTF8 ("Pare a reprodução e a gravação antes de medir a latência."),
                       MixerTheme::amber);
            return;
        }

        auto* dev = deviceManager.getCurrentAudioDevice();

        if (dev == nullptr || player.getSampleRate() <= 0.0)
        {
            setStatus (juce::String::fromUTF8 ("O dispositivo de áudio não está aberto."), MixerTheme::amber);
            return;
        }

        const int outIdx  = outBox.getSelectedItemIndex();
        const int inIdx   = inBox.getSelectedItemIndex();
        const int destIdx = destBox.getSelectedItemIndex();

        if (! LatencyTools::Loopback::isValidChannelIndex (outIdx, outBox.getNumItems())
            || ! LatencyTools::Loopback::isValidChannelIndex (inIdx, inBox.getNumItems()))
        {
            setStatus (juce::String::fromUTF8 ("Escolha IO de Saída (Output USB) e Input (Return) ativos do dispositivo."),
                       MixerTheme::amber);
            return;
        }

        if (! LatencyTools::Loopback::isValidChannelIndex (destIdx,
                                                           LatencyTools::Loopback::kNumPhysicalDestinations))
        {
            setStatus (juce::String::fromUTF8 ("Escolha o Destino físico (Main LR, Bus 1-6, Aux 1-6 ou Ch Direct)."),
                       MixerTheme::amber);
            return;
        }

        const bool chainMode = chainToggle.getToggleState();
        const int chainCh = LatencyTools::Loopback::chainChannelForOutput (outIdx, chainMode);

        if (chainMode)
        {
            if (chainCh >= kNumInputChannels || chainCh >= inBox.getNumItems())
            {
                setStatus (juce::String::fromUTF8 ("Canal da cadeia fora dos canais disponíveis do dispositivo. "
                                                   "Escolha outro canal no IO de Saída (Output USB)."),
                           MixerTheme::amber);
                return;
            }

            if (player.getBypassAll())
            {
                setStatus (juce::String::fromUTF8 ("Bypass geral ligado: desligue o bypass para medir com a cadeia de plugins."),
                           MixerTheme::amber);
                return;
            }

            if (player.chainPluginCount (chainCh) <= 0)
            {
                setStatus (juce::String::fromUTF8 ("O canal da cadeia não tem plugins carregados (ou ainda carregando). "
                                                   "Carregue um plugin nesse canal ou desmarque \"Incluir plugins\"."),
                           MixerTheme::amber);
                return;
            }
        }

        // Lembra a seleção (IO de Saída, Destino físico e Input/Return) junto
        // ao preset de loopback entre aberturas do diálogo.
        rememberSelection();

        if (! player.startLoopbackProbe (outIdx, inIdx, chainCh))
        {
            setStatus (juce::String::fromUTF8 ("Não foi possível iniciar o teste. Tente novamente em instantes."),
                       MixerTheme::amber);
            return;
        }

        probeOutCh = outIdx;
        probeInCh = inIdx;
        probeChainCh = chainCh;

        setControlsEnabled (false);
        meterActive = true;
        meterLevel = 0.0f;
        deadlineMs = juce::Time::getMillisecondCounter() + 8000;

        const auto destName = LatencyTools::Loopback::physicalDestinationLabel (destIdx);

        setStatus (chainMode
                       ? juce::String::fromUTF8 ("Medindo COM plugins na cadeia do canal ")
                             + juce::String (probeOutCh + 1) + juce::String::fromUTF8 (" (Output USB ")
                             + juce::String (probeOutCh + 1) + juce::String::fromUTF8 (" -> ")
                             + destName + juce::String::fromUTF8 (") e captura na Input USB ")
                             + juce::String (probeInCh + 1) + "."
                       : juce::String::fromUTF8 ("Medindo... sinal curto na Output USB ")
                             + juce::String (probeOutCh + 1) + juce::String::fromUTF8 (" -> mesa (")
                             + destName + juce::String::fromUTF8 (") -> XLR -> Input USB ")
                             + juce::String (probeInCh + 1) + ".",
                   MixerTheme::focus);
        startTimerHz (20);
        repaint();
    }

    // Lê o pico de retorno do Player e atualiza o medidor + texto. Chamado a
    // cada tick durante a medição; mostra na hora se o cabo/roteamento funciona.
    void updateSignalMeter()
    {
        meterLevel = player.getLoopbackInputLevel();

        const bool strong = meterLevel >= 0.01f;   // ~ -40 dBFS
        juce::String text;

        if (meterLevel <= 0.0f)
            text = juce::String::fromUTF8 ("Medidor de retorno: AGUARDANDO sinal... (nenhum pico ainda)");
        else
        {
            const double db = 20.0 * std::log10 ((double) meterLevel);
            text = juce::String::fromUTF8 ("Medidor de retorno: pico ")
                   + juce::String (db, 1) + " dB"
                   + (strong ? juce::String::fromUTF8 ("  — sinal OK")
                             : juce::String::fromUTF8 ("  — muito fraco"));
        }

        signalLabel.setText (text, juce::dontSendNotification);
        signalLabel.setColour (juce::Label::textColourId,
                               strong ? MixerTheme::ledOn
                                      : (meterLevel > 0.0f ? MixerTheme::amber : MixerTheme::textSecondary));
        repaint();
    }

    void timerCallback() override
    {
        std::vector<float> capture;

        if (player.pollLoopbackCapture (capture))
        {
            meterActive = false;
            stopTimer();
            finishMeasurement (capture);
            return;
        }

        updateSignalMeter();

        if (juce::Time::getMillisecondCounter() > deadlineMs)
        {
            meterActive = false;
            stopTimer();
            player.cancelLoopbackProbe();
            setControlsEnabled (true);

            const bool sawSignal = meterLevel >= 0.01f;
            setStatus (juce::String::fromUTF8 (
                           sawSignal
                               ? "Tempo esgotado: houve retorno, mas o sinal não foi correlacionado. "
                                 "Reforce o cabo e tente de novo."
                               : "Tempo esgotado: NENHUM sinal de retorno chegou (medidor zerado). "
                                 "Confira o cabo (saída XLR -> entrada), a fonte USB/RTN do canal e o Destino "
                                 "físico (Main LR/Bus/Aux/Ch Direct) na mesa (orientação acima)."),
                       MixerTheme::amber);
            repaint();
        }
    }

    void finishMeasurement (const std::vector<float>& capture)
    {
        auto* dev = deviceManager.getCurrentAudioDevice();
        const double sr = dev != nullptr ? dev->getCurrentSampleRate() : 0.0;

        if (dev == nullptr || sr <= 0.0 || capture.empty())
        {
            setControlsEnabled (true);
            setStatus (juce::String::fromUTF8 ("Dispositivo de áudio fechado durante a medição."), MixerTheme::amber);
            return;
        }

        const auto probe = player.getLoopbackProbeSignal();
        const auto result = LatencyTools::Loopback::findDelay (probe.data(), (int) probe.size(),
                                                               capture.data(), (int) capture.size(),
                                                               player.getLoopbackMaxLagSamples(), sr);

        setControlsEnabled (true);

        if (! result.valid)
        {
            // Diagnóstico: mostra o melhor pico encontrado (confiança + atraso),
            // pois isso diferencia "cabo errado" de "plugin distorceu o sinal".
            const int pct = juce::roundToInt (result.confidence * 100.0);

            setStatus (juce::String::fromUTF8 ("Sinal não confirmado. Melhor pico: ")
                       + juce::String (pct) + juce::String::fromUTF8 ("% no atraso de ")
                       + LatencyTools::formatMs (result.delayMs) + juce::String::fromUTF8 (" ms. ")
                       + juce::String::fromUTF8 ("Confira o cabo e a orientação de roteamento acima; plugins de "
                                                 "dinâmica/lookahead podem distorcer o sinal de teste."),
                       MixerTheme::amber);
            return;
        }

        const int inLat = juce::jmax (0, dev->getInputLatencyInSamples());
        const int outLat = juce::jmax (0, dev->getOutputLatencyInSamples());
        const double measuredMs = result.delayMs;
        const bool withChain = probeChainCh >= 0;
        const double chainMs = withChain ? player.chainLatencyMs (probeChainCh) : 0.0;

        // Calibração = parte NÃO declarada do atraso. No modo "com plugins" o
        // medido inclui a cadeia, então descontamos a latência DECLARADA dela —
        // senão os plugins seriam contados duas vezes no chip do rodapé (que já
        // soma a pior cadeia declarada).
        const double deltaMs = LatencyTools::Loopback::calibrationDeltaMs (measuredMs, inLat, outLat,
                                                                           chainMs, sr);

        settings.loopbackDeviceName = dev->getName();
        settings.loopbackOffsetMs = deltaMs;
        settings.loopbackMeasuredMs = measuredMs;

        if (onCalibrationChanged)
            onCalibrationChanged();

        refreshCalibrationLabel();

        // Tela simplificada: TOTAL em destaque, colorido pelo grau IEM; abaixo,
        // a composição do delta (driver, cadeia declarada e delta salvo).
        const auto grade = LatencyTools::gradeForMs (measuredMs);
        const juce::Colour colour = grade == LatencyTools::Grade::Good ? MixerTheme::ledOn
                                   : grade == LatencyTools::Grade::Caution ? MixerTheme::amber
                                                                           : MixerTheme::danger;

        const juce::String s = LatencyTools::Loopback::totalLabel (measuredMs, withChain)
                               + "\n"
                               + LatencyTools::Loopback::measurementBreakdown (measuredMs, inLat, outLat,
                                                                               chainMs, sr);

        setStatus (s, colour);
    }

    Player& player;
    juce::AudioDeviceManager& deviceManager;
    AppSettings& settings;

    juce::Label titleLabel, infoLabel, outLabel, destLabel, inLabel, resultLabel, calLabel, signalLabel;
    juce::Label chainLabel, guideLabel, routeLabel;
    juce::ComboBox outBox, destBox, inBox;
    juce::TextButton startButton, usbButton, clearButton, routingButton, closeButton;
    juce::ToggleButton chainToggle;   // medir atravessando a cadeia de plugins

    juce::uint32 deadlineMs = 0;
    bool meterActive = false;          // medidor ao vivo durante a medição
    float meterLevel = 0.0f;           // pico de retorno (0..1) lido do Player
    juce::Rectangle<int> meterRect;    // barra pintada em paint()
    juce::Rectangle<int> guideRect;    // caixa da orientação de roteamento
    juce::Rectangle<int> routeRect;    // caixa do resumo da rota ativa (In/Out)
    juce::String lastSeenRoutingState; // detecta mudança do preset In/Out externo
    int probeOutCh = -1;               // seleção usada na medição em andamento
    int probeInCh = -1;
    int probeChainCh = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LoopbackDialogComponent)
};
