#pragma once

#include "MR18Osc.h"        // transporte OSC (+ XAirRoutingModel.h)
#include "AppSettings.h"
#include "MixerTheme.h"
#include "XAirRoutingModel.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace ar = XAirRouting;

// ============================================================================
// Painel de roteamento In/Out inspirado na tela In/Out do X AIR Edit
// (Midas MR18 / Behringer XR18 / X18).
//
// Estrutura (idêntica à referência):
//  - Barra de abas: Input · USB Returns · USB Sends · Ultranet · Aux Out ·
//    Main Out, com botões "I/O patching Presets" (Salvar / Carregar) à direita;
//  - Matriz de patch: UMA coluna (destino) ativa por linha; clique troca o
//    roteamento; botão direito troca o Signal Tap daquela célula (abas com
//    escrita OSC de tap);
//  - Legenda de Signal Tap (contorno = tap, cheio = variante + Mute) + seletor
//    "Default Signal Tap";
//  - Paleta escura unificada do MR18 DAW (MixerTheme).
//
// OSC: SOMENTE endereços reais/documentados (ver XAirRoutingModel.h). Abas sem
// escrita OSC de Tap rodam em MODO LOCAL / REFERÊNCIA (aviso discreto; nada é
// enviado). Sem I/O de disco/rede/alocação na thread de áudio: tudo aqui é
// message thread (cliques, presets, osc.send, settings.save).
// ============================================================================

class XAirRoutingPanel;

// Canvas da matriz (desenho + mouse). Métodos definidos fora da classe, após o
// painel estar completo (acessam os métodos públicos do painel).
class RoutingMatrixCanvas : public juce::Component
{
public:
    XAirRoutingPanel* owner = nullptr;

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
};

// Botão de aba com indicador discreto de estado OSC (usa a fila dedicada de
// readback do MR18Osc: requestRoutingState / getRoutingValue):
//  Synced    (verde)  = valores lidos da mesa e sem edição local posterior;
//  Stale     (âmbar)  = editado localmente; a mesa pode divergir;
//  LocalOnly (cinza)  = sem conexão/leitura OSC (alterações ficam no preset).
class TabStatusButton : public juce::TextButton
{
public:
    enum State { LocalOnly, Synced, Stale };

    TabStatusButton() { updateTooltip(); }

    void setStatusState (State s)
    {
        if (state == s)
            return;

        state = s;
        updateTooltip();
        repaint();
    }

    void paintButton (juce::Graphics& g, bool shouldHighlight, bool down) override
    {
        TextButton::paintButton (g, shouldHighlight, down);

        constexpr float d = 7.0f;
        auto dot = juce::Rectangle<float> ((float) getWidth() - d - 5.0f, 4.0f, d, d);

        g.setColour (state == Synced ? MixerTheme::ledOn
                   : state == Stale  ? MixerTheme::amber
                                     : MixerTheme::textTertiary);
        g.fillEllipse (dot);
    }

private:
    void updateTooltip()
    {
        setTooltip (state == Synced ? juce::String::fromUTF8 ("Synced — valores lidos da mesa via OSC.")
                   : state == Stale ? juce::String::fromUTF8 ("Stale — editado localmente; a mesa pode divergir (use \"Ler da mesa\").")
                                    : juce::String::fromUTF8 ("Local-only — sem conexão/leitura OSC; alterações ficam no preset."));
    }

    State state = LocalOnly;
};

class XAirRoutingPanel : public juce::Component,
                         private juce::Timer
{
public:
    XAirRoutingPanel (MR18Osc& o, AppSettings& s)
        : osc (o), settings (s)
    {
        state = ar::makeDefaultState();

        // Restaura o estado vivo persistido (settings.xml): o LoopbackDialog
        // lê o mesmo campo para mostrar o resumo da rota ativa.
        if (settings.inOutRoutingState.isNotEmpty())
            ar::stateFromXml (settings.inOutRoutingState, state);

        book = ar::PresetBook::fromXml (settings.inOutPresets);

        for (int t = 0; t < ar::kNumTabs; ++t)
        {
            tabButtons[(size_t) t].setButtonText (ar::tabTitle (t));
            tabButtons[(size_t) t].setColour (juce::TextButton::buttonColourId, MixerTheme::surface);
            tabButtons[(size_t) t].setColour (juce::TextButton::buttonOnColourId, MixerTheme::focus);
            tabButtons[(size_t) t].setColour (juce::TextButton::textColourOffId, MixerTheme::textSecondary);
            tabButtons[(size_t) t].setColour (juce::TextButton::textColourOnId, MixerTheme::bg);
            tabButtons[(size_t) t].setClickingTogglesState (true);
            tabButtons[(size_t) t].onClick = [this, t] { setActiveTab (t); };
            addAndMakeVisible (tabButtons[(size_t) t]);
        }

        presetsLabel.setText (juce::String::fromUTF8 ("I/O patching Presets"), juce::dontSendNotification);
        presetsLabel.setColour (juce::Label::textColourId, MixerTheme::textTertiary);
        presetsLabel.setFont (MixerTheme::uiFont (10.5f));
        addAndMakeVisible (presetsLabel);

        styleButton (saveButton, "Salvar");
        saveButton.onClick = [this] { onSavePreset(); };
        styleButton (loadButton, "Carregar");
        loadButton.onClick = [this] { onLoadPreset(); };
        styleButton (refreshButton, "Ler da mesa");
        refreshButton.setTooltip (juce::String::fromUTF8 (
            "Lê o roteamento In/Out atual da mesa via OSC (endereços /routing/... e /ch/NN/config/...)."));
        refreshButton.onClick = [this] { requestReadback(); };

        addAndMakeVisible (saveButton);
        addAndMakeVisible (loadButton);
        addAndMakeVisible (refreshButton);

        defaultTapLabel.setText (juce::String::fromUTF8 ("Default Signal Tap"), juce::dontSendNotification);
        defaultTapLabel.setColour (juce::Label::textColourId, MixerTheme::textTertiary);
        defaultTapLabel.setFont (MixerTheme::uiFont (10.5f));
        addAndMakeVisible (defaultTapLabel);

        defaultTapBox.setColour (juce::ComboBox::backgroundColourId, MixerTheme::well);
        defaultTapBox.setColour (juce::ComboBox::textColourId, MixerTheme::textPrimary);
        defaultTapBox.setColour (juce::ComboBox::outlineColourId, MixerTheme::border);
        defaultTapBox.setColour (juce::ComboBox::focusedOutlineColourId, MixerTheme::focus);
        defaultTapBox.setColour (juce::ComboBox::arrowColourId, MixerTheme::textSecondary);
        // IDs estáveis (o JUCE rejeita item ID 0): 1 = keep active tap,
        // 2..7 = taps base. A leitura é sempre por getSelectedId(), nunca por
        // getSelectedItemIndex() (índice desloca se algum item não for aceito).
        defaultTapBox.addItem (juce::String::fromUTF8 ("keep active tap"), ar::kDefaultTapKeepId);

        for (int i = 0; i < ar::kNumBaseTaps; ++i)
            defaultTapBox.addItem (juce::String::fromUTF8 (ar::tapLabel (ar::kBaseTaps[i])),
                                   ar::defaultTapComboId (ar::kBaseTaps[i]));

        defaultTapBox.setSelectedId (ar::defaultTapComboId (state.defaultTap), juce::dontSendNotification);
        defaultTapBox.onChange = [this]
        {
            state.defaultTap = ar::defaultTapFromComboId (defaultTapBox.getSelectedId());
            persistState();   // message thread; não altera pos já existentes
        };
        addAndMakeVisible (defaultTapBox);

        canvas.owner = this;
        viewport.setViewedComponent (&canvas, false);
        viewport.setScrollBarsShown (true, true);
        viewport.setScrollBarThickness (9);
        viewport.getHorizontalScrollBar().setColour (juce::ScrollBar::thumbColourId, MixerTheme::border);
        viewport.getHorizontalScrollBar().setColour (juce::ScrollBar::trackColourId, MixerTheme::panel);
        viewport.getVerticalScrollBar().setColour (juce::ScrollBar::thumbColourId, MixerTheme::border);
        viewport.getVerticalScrollBar().setColour (juce::ScrollBar::trackColourId, MixerTheme::panel);
        addAndMakeVisible (viewport);

        modeLabel.setFont (MixerTheme::monoFont (10.0f, false));
        modeLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);
        modeLabel.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (modeLabel);

        statusLabel.setFont (MixerTheme::monoFont (10.5f, false));
        statusLabel.setColour (juce::Label::textColourId, MixerTheme::textSecondary);
        statusLabel.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (statusLabel);

        setActiveTab (ar::TabAuxOut);   // aba de referência do briefing

        // Timer permanente (2 Hz): indicadores de estado por aba + leitura da
        // mesa quando a janela de readback estiver aberta. Message thread.
        startTimerHz (2);
        lastOscActive = isMixerOnline();

        if (lastOscActive)
        {
            // Descarta leituras antigas de outra sessão do painel antes de pedir
            // o estado atual: só vale o que a mesa responder nesta leitura.
            resetReadbackOverrides();
            osc.clearRoutingValues();
            osc.requestRoutingState();
            startReadbackPoll();
        }

        updateModeLabel();
        updateTabStatus();
        setStatus (juce::String::fromUTF8 ("Pronto. Clique numa célula para rotear; botão direito troca o Tap."),
                   MixerTheme::textSecondary);
    }

    ~XAirRoutingPanel() override
    {
        stopTimer();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (MixerTheme::bg);
        paintLegend (g, legendRect);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12, 10);

        // Linha 1: abas (largura dividida igualmente).
        auto tabs = r.removeFromTop (30);
        const int tw = (tabs.getWidth() - 5 * 4) / ar::kNumTabs;
        int x = 0;
        for (int t = 0; t < ar::kNumTabs; ++t)
        {
            tabButtons[(size_t) t].setBounds (x, 0, tw, 28);
            x += tw + 4;
        }

        r.removeFromTop (6);

        // Linha 2: presets (esq.) + Default Signal Tap (dir.).
        auto row2 = r.removeFromTop (28);
        presetsLabel.setBounds (row2.removeFromLeft (118));
        row2.removeFromLeft (6);
        saveButton.setBounds (row2.removeFromLeft (70));
        row2.removeFromLeft (6);
        loadButton.setBounds (row2.removeFromLeft (82));
        row2.removeFromLeft (6);
        refreshButton.setBounds (row2.removeFromLeft (96));
        row2.removeFromLeft (10);

        auto right = row2;
        defaultTapBox.setBounds (right.removeFromRight (150));
        right.removeFromRight (6);
        defaultTapLabel.setBounds (right.removeFromRight (110).withSizeKeepingCentre (110, 24));

        r.removeFromTop (8);

        // Rodapé: legenda + modo + status.
        statusLabel.setBounds (r.removeFromBottom (20));
        r.removeFromBottom (2);
        modeLabel.setBounds (r.removeFromBottom (16));
        r.removeFromBottom (6);
        legendRect = r.removeFromBottom (46);

        // Viewport preenche o resto.
        viewport.setBounds (r);
        canvas.setBounds (0, 0, matrixContentWidth(), matrixContentHeight());
    }

    // ---------------- API pública usada pelo RoutingMatrixCanvas ----------------
    void paintMatrix (juce::Graphics& g, juce::Rectangle<int> bounds);
    void matrixMouseDown (juce::Point<int> pos, bool rightClick);
    void matrixMouseMove (juce::Point<int> pos);
    void matrixMouseExit();
    int matrixContentWidth() const;
    int matrixContentHeight() const;

    // Métricas da matriz (compartilhadas por desenho e hit-test).
    static constexpr int rowLabelW   = 66;
    static constexpr int groupHeaderH = 16;
    static constexpr int colHeaderH  = 26;
    static constexpr int headerH     = groupHeaderH + colHeaderH;
    static constexpr int colPitch    = 26;
    static constexpr int rowPitch    = 26;

private:
    // Conexão operacional: ativa e sem timeout pendente do MR18Osc.
    bool isMixerOnline() const { return osc.isActive() && ! osc.hasTimedOut(); }

    // Maior número de linhas de uma aba (USB Sends = 18).
    static constexpr int kMaxRowsPerTab = 18;

    // Proteção contra readback antigo: linhas editadas localmente durante uma
    // janela de leitura não são sobrescritas pelo valor devolvido pela mesa
    // (que pode ter sido lido antes do clique). Os overrides são limpos apenas
    // quando uma leitura nova começa ("Ler da mesa" ou reconexão).
    void resetReadbackOverrides()
    {
        for (auto& rows : rowLocalOverride)
            rows.fill (false);

        tabEditedInReadback.fill (false);
    }

    void markRowLocalOverride (int tab, int row)
    {
        if (! ar::isValidTab (tab))
            return;

        if (row >= 0 && row < kMaxRowsPerTab)
            rowLocalOverride[(size_t) tab][(size_t) row] = true;

        tabEditedInReadback[(size_t) tab] = true;
    }

    void markAllRowsLocalOverride()
    {
        for (int tab = 0; tab < ar::kNumTabs; ++tab)
        {
            const int rows = juce::jmin (ar::rowCountForTab (tab), kMaxRowsPerTab);

            for (int row = 0; row < rows; ++row)
                rowLocalOverride[(size_t) tab][(size_t) row] = true;

            tabEditedInReadback[(size_t) tab] = true;
        }
    }

    void styleButton (juce::TextButton& b, const char* text)
    {
        b.setButtonText (juce::String::fromUTF8 (text));
        b.setColour (juce::TextButton::buttonColourId, MixerTheme::interactive);
        b.setColour (juce::TextButton::buttonOnColourId, MixerTheme::focus);
        b.setColour (juce::TextButton::textColourOffId, MixerTheme::textPrimary);
        b.setColour (juce::TextButton::textColourOnId, MixerTheme::bg);
        addAndMakeVisible (b);
    }

    void setActiveTab (int t)
    {
        if (! ar::isValidTab (t))
            return;

        activeTab = t;

        for (int i = 0; i < ar::kNumTabs; ++i)
            tabButtons[(size_t) i].setToggleState (i == t, juce::dontSendNotification);

        hoverRow = hoverCol = -1;
        canvas.setBounds (0, 0, matrixContentWidth(), matrixContentHeight());
        canvas.repaint();
        viewport.setViewPosition (0, 0);   // reinicia a rolagem ao trocar de aba
        updateModeLabel();
    }

    void updateModeLabel()
    {
        const bool connected = isMixerOnline();

        juce::String tapInfo;

        if (ar::tabHasTap (activeTab))
            tapInfo = connected
                ? juce::String::fromUTF8 ("OSC: origem + Tap (escrita confirmada). "
                                          "O clique aplica o Default Signal Tap (src + pos); "
                                          "readback antigo não sobrescreve o tap recém-aplicado.")
                : juce::String::fromUTF8 ("OSC: origem + Tap (escrita confirmada quando conectado).");
        else
            tapInfo = juce::String::fromUTF8 ("Tap sem escrita OSC nesta aba — modo local/referência (nada é enviado).");

        modeLabel.setText ((connected ? juce::String::fromUTF8 ("Mesa conectada. ")
                                      : juce::String::fromUTF8 ("Mesa desconectada (alterações ficam no preset). "))
                           + tapInfo,
                           juce::dontSendNotification);
        modeLabel.setColour (juce::Label::textColourId,
                             connected ? MixerTheme::textSecondary : MixerTheme::amber);
    }

    // ---------------- indicadores de estado por aba ----------------
    void updateTabStatus()
    {
        const bool connected = isMixerOnline();

        for (int t = 0; t < ar::kNumTabs; ++t)
        {
            TabStatusButton::State st;

            if (! connected || ! tabSynced[(size_t) t])
                st = TabStatusButton::State::LocalOnly;
            else if (tabDirty[(size_t) t])
                st = TabStatusButton::State::Stale;
            else
                st = TabStatusButton::State::Synced;

            tabButtons[(size_t) t].setStatusState (st);
        }
    }

    // Persiste o estado vivo (message thread) para o LoopbackDialog ler.
    void persistState()
    {
        settings.inOutRoutingState = ar::stateToXml (state);
        settings.save();
    }

    void setStatus (const juce::String& text, juce::Colour colour)
    {
        statusLabel.setColour (juce::Label::textColourId, colour);
        statusLabel.setText (text, juce::dontSendNotification);
    }

    // ---------------- cor do Tap ----------------
    static juce::Colour tapColour (int baseTap)
    {
        switch (baseTap)
        {
            case ar::TapAnalog:   return juce::Colour (0xffEF4444);   // vermelho
            case ar::TapInput:    return MixerTheme::ledOn;           // verde  #22C55E
            case ar::TapPreEq:    return MixerTheme::amber;           // amarelo #FBBF24
            case ar::TapPostEq:   return juce::Colour (0xff3B82F6);   // azul
            case ar::TapPreFader: return juce::Colour (0xffE879F9);   // magenta
            case ar::TapPostFader:return MixerTheme::focus;           // ciano  #38BDF8
            default:              return MixerTheme::textSecondary;
        }
    }

    // ---------------- envio OSC ----------------
    void sendSourceOsc (int tab, int row, int oscValue)
    {
        if (! isMixerOnline())
            return;

        switch (tab)
        {
            case ar::TabInput:      osc.sendChannelInputSource (row, oscValue); break;
            case ar::TabUsbReturns: osc.sendChannelReturnSource (row, oscValue); break;
            case ar::TabUsbSends:   osc.sendUsbSendSource (row, oscValue); break;
            case ar::TabUltranet:   osc.sendP16Source (row, oscValue); break;
            case ar::TabAuxOut:     osc.sendAuxOutSource (row, oscValue); break;
            case ar::TabMainOut:    osc.sendMainOutSource (row, oscValue); break;
            default: break;
        }
    }

    void sendTapOsc (int tab, int row, int tap)
    {
        if (! isMixerOnline() || ! ar::tabHasTap (tab))
            return;

        switch (tab)
        {
            case ar::TabUsbSends: osc.sendUsbSendTap (row, tap); break;
            case ar::TabUltranet: osc.sendP16Tap (row, tap); break;
            case ar::TabAuxOut:   osc.sendAuxOutTap (row, tap); break;
            default: break;
        }
    }

    // ---------------- interação com a matriz ----------------
    bool hitCell (juce::Point<int> pos, int& row, int& col) const
    {
        col = (pos.getX() - rowLabelW) / colPitch;
        row = (pos.getY() - headerH) / rowPitch;

        const int rows = ar::rowCountForTab (activeTab);
        const int cols = ar::columnCountForTab (activeTab);

        if (pos.getX() < rowLabelW || pos.getY() < headerH)
            return false;

        return row >= 0 && row < rows && col >= 0 && col < cols;
    }

    void onCellLeftClick (int row, int col)
    {
        // Clique esquerdo aplica o Default Signal Tap sempre que a aba tem
        // escrita OSC de pos (Synced, Stale ou Local-only): o tap escolhido no
        // seletor vira o tap da célula, é enviado via /routing/.../pos e é
        // desenhado com a cor da legenda. Abas sem pos continuam com tap = -1.
        const bool online = isMixerOnline();

        ar::assignSource (state, activeTab, row, col, true);
        tabDirty[(size_t) activeTab] = true;
        markRowLocalOverride (activeTab, row);
        persistState();
        updateTabStatus();

        const int v = ar::sourceOscForCell (state, activeTab, row);

        if (online && v >= 0)
            sendSourceOsc (activeTab, row, v);

        const int tapV = ar::tapOscForCell (state, activeTab, row);

        if (online && ar::tabHasTap (activeTab) && tapV >= 0)
            sendTapOsc (activeTab, row, tapV);

        canvas.repaint();

        const auto& cols = ar::columnsForTab (activeTab);
        juce::String msg = ar::rowLabel (activeTab, row) + juce::String::fromUTF8 (" -> ")
                           + cols[(size_t) col].label;

        if (ar::tabHasTap (activeTab) && ar::isValidTap (tapV))
            msg << juce::String::fromUTF8 ("  ·  Tap = ") + ar::tapLabel (tapV);

        msg << (online ? juce::String::fromUTF8 ("  (OSC enviado)")
                       : juce::String::fromUTF8 ("  (local; mesa desconectada)"));

        setStatus (msg, online ? MixerTheme::focus : MixerTheme::amber);
    }

    void onCellRightClick (int row)
    {
        if (! ar::tabHasTap (activeTab))
        {
            setStatus (juce::String::fromUTF8 ("Esta aba não tem escrita OSC de Tap — o Tap fica em modo local/referência."),
                       MixerTheme::amber);
            return;
        }

        const int tab = activeTab;
        const auto& cell = state.tabs[(size_t) tab].rows[(size_t) row];

        juce::PopupMenu m;
        m.addSectionHeader (juce::String::fromUTF8 ("Signal Tap — ") + ar::rowLabel (tab, row));

        for (int t = 0; t < ar::kNumRoutingTaps; ++t)
            m.addItem (t + 1, ar::tapLabel (t), true, cell.tap == t);

        juce::Component::SafePointer<XAirRoutingPanel> safe (this);

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&canvas),
                         [safe, row, tab] (int result)
                         {
                             if (safe == nullptr || result <= 0)
                                 return;

                             auto* self = safe.getComponent();
                             const int tap = result - 1;
                             ar::setCellTap (self->state, tab, row, tap);
                             self->tabDirty[(size_t) tab] = true;
                             self->markRowLocalOverride (tab, row);
                             self->persistState();
                             self->updateTabStatus();

                             const bool online = self->isMixerOnline();

                             if (online)
                                 self->sendTapOsc (tab, row, tap);

                             self->canvas.repaint();
                             self->setStatus (ar::rowLabel (tab, row)
                                              + juce::String::fromUTF8 (": Tap = ")
                                              + ar::tapLabel (tap)
                                              + (online ? juce::String::fromUTF8 ("  (OSC)") : juce::String::fromUTF8 ("  (local)")),
                                              online ? MixerTheme::focus : MixerTheme::amber);
                         });
    }

    // ---------------- presets ----------------
    void onSavePreset()
    {
        auto* aw = new juce::AlertWindow (
            juce::String::fromUTF8 ("Salvar preset de I/O patching"),
            juce::String::fromUTF8 ("Nome do preset (todas as abas + Default Signal Tap):"),
            juce::AlertWindow::NoIcon);

        aw->addTextEditor ("name", juce::String::fromUTF8 ("Preset ") + juce::String (book.size() + 1), "Nome:", false);
        aw->addButton (juce::String::fromUTF8 ("Salvar"), 1);
        aw->addButton (juce::String::fromUTF8 ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));

        aw->enterModalState (true, juce::ModalCallbackFunction::create (
            [this, aw] (int result)
            {
                if (result == 1)
                {
                    const auto name = aw->getTextEditorContents ("name").trim();

                    if (name.isEmpty())
                    {
                        setStatus (juce::String::fromUTF8 ("Nome de preset vazio; nada salvo."), MixerTheme::amber);
                    }
                    else
                    {
                        book.upsert (name, state);
                        settings.inOutPresets = book.toXml();
                        settings.save();   // message thread only
                        setStatus (juce::String::fromUTF8 ("Preset \"") + name + juce::String::fromUTF8 ("\" salvo."),
                                   MixerTheme::focus);
                    }
                }

                delete aw;
            }), false);
    }

    void onLoadPreset()
    {
        if (book.empty())
        {
            setStatus (juce::String::fromUTF8 ("Nenhum preset salvo ainda."), MixerTheme::amber);
            return;
        }

        auto names = book.names();

        juce::PopupMenu m;
        m.addSectionHeader (juce::String::fromUTF8 ("Carregar preset"));

        for (int i = 0; i < (int) names.size(); ++i)
            m.addItem (i + 1, names[(size_t) i]);

        juce::Component::SafePointer<XAirRoutingPanel> safe (this);

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&loadButton),
                         [safe, names] (int result)
                         {
                             if (safe == nullptr || result <= 0 || result > (int) names.size())
                                 return;

                             auto* self = safe.getComponent();
                             const auto name = names[(size_t) (result - 1)];
                             ar::RoutingState loaded;

                             if (self->book.get (name, loaded))
                             {
                                 self->state = loaded;

                                 // Preset é edição local: todas as abas ficam
                                 // Stale até a próxima leitura da mesa.
                                 for (int t = 0; t < ar::kNumTabs; ++t)
                                     self->tabDirty[(size_t) t] = true;

                                 self->markAllRowsLocalOverride();
                                 self->persistState();
                                 self->updateTabStatus();

                                 self->canvas.setBounds (0, 0, self->matrixContentWidth(), self->matrixContentHeight());
                                 self->canvas.repaint();
                                 self->defaultTapBox.setSelectedId (ar::defaultTapComboId (self->state.defaultTap),
                                                                    juce::dontSendNotification);
                                 self->setStatus (juce::String::fromUTF8 ("Preset \"") + name
                                                  + juce::String::fromUTF8 ("\" carregado."),
                                                  MixerTheme::focus);
                             }
                         });
    }

    // ---------------- readback da mesa ----------------
    void requestReadback()
    {
        if (! isMixerOnline())
        {
            setStatus (juce::String::fromUTF8 ("Mesa não conectada via OSC."), MixerTheme::amber);
            return;
        }

        resetReadbackOverrides();
        osc.clearRoutingValues();

        // Sem dado novo ainda: indicadores voltam a Local-only até a leitura
        // confirmar os valores de cada aba.
        for (int t = 0; t < ar::kNumTabs; ++t)
        {
            tabSynced[(size_t) t] = false;
            tabGotData[(size_t) t] = false;
        }

        updateTabStatus();
        osc.requestRoutingState();
        startReadbackPoll();
        setStatus (juce::String::fromUTF8 ("Lendo roteamento da mesa..."), MixerTheme::focus);
    }

    void startReadbackPoll()
    {
        readbackUntilMs = juce::Time::getMillisecondCounter() + 2500;
    }

    void timerCallback() override
    {
        const bool nowActive = isMixerOnline();

        // Transição de conexão: ao conectar pede leitura nova (não reaproveita
        // Synced antigo); ao cair descarta a janela e volta a Local-only.
        if (nowActive != lastOscActive)
        {
            lastOscActive = nowActive;

            if (nowActive)
            {
                resetReadbackOverrides();

                for (int t = 0; t < ar::kNumTabs; ++t)
                {
                    tabSynced[(size_t) t] = false;
                    tabGotData[(size_t) t] = false;
                }

                osc.clearRoutingValues();
                osc.requestRoutingState();
                startReadbackPoll();
                updateModeLabel();
                setStatus (juce::String::fromUTF8 ("Mesa conectada — lendo roteamento..."), MixerTheme::focus);
            }
            else
            {
                readbackUntilMs = 0;

                for (int t = 0; t < ar::kNumTabs; ++t)
                {
                    tabSynced[(size_t) t] = false;
                    tabGotData[(size_t) t] = false;
                }

                updateModeLabel();
                setStatus (juce::String::fromUTF8 ("Mesa desconectada — alterações ficam no preset."),
                           MixerTheme::amber);
            }
        }

        bool changed = false;

        if (nowActive && readbackUntilMs != 0 && juce::Time::getMillisecondCounter() <= readbackUntilMs)
        {
            for (int tab = 0; tab < ar::kNumTabs; ++tab)
            {
                const int rows = ar::rowCountForTab (tab);

                for (int row = 0; row < rows; ++row)
                {
                    // Linha editada localmente durante esta leitura: o valor
                    // antigo da mesa não pode desfazer o clique recente.
                    if (row >= 0 && row < kMaxRowsPerTab
                        && rowLocalOverride[(size_t) tab][(size_t) row])
                        continue;

                    auto& cell = state.tabs[(size_t) tab].rows[(size_t) row];

                    int v = 0;
                    if (osc.getRoutingValue (ar::sourceAddress (tab, row), v))
                    {
                        const int col = ar::columnIndexForOsc (tab, v);

                        if (col >= 0)
                        {
                            if (cell.column != col) { cell.column = col; changed = true; }

                            tabSynced[(size_t) tab] = true;
                            tabGotData[(size_t) tab] = true;
                        }
                    }

                    if (ar::tabHasTap (tab))
                    {
                        int t = 0;
                        if (osc.getRoutingValue (ar::tapAddress (tab, row), t) && ar::isValidTap (t))
                        {
                            if (cell.tap != t) { cell.tap = t; changed = true; }

                            tabSynced[(size_t) tab] = true;
                            tabGotData[(size_t) tab] = true;
                        }
                    }
                }
            }

            if (changed)
                canvas.repaint();
        }
        else if (nowActive && readbackUntilMs != 0)
        {
            // Fim da janela de leitura: abas que receberam dados da mesa ficam
            // Synced (edição local posterior as marca Stale de novo).
            readbackUntilMs = 0;
            bool anyData = false;

            for (int tab = 0; tab < ar::kNumTabs; ++tab)
                if (tabGotData[(size_t) tab])
                {
                    anyData = true;
                    tabGotData[(size_t) tab] = false;

                    // Só vira Synced se não houve edição local durante a leitura.
                    if (! tabEditedInReadback[(size_t) tab])
                        tabDirty[(size_t) tab] = false;
                }

            if (anyData)
            {
                persistState();
                setStatus (juce::String::fromUTF8 ("Roteamento lido da mesa."), MixerTheme::textSecondary);
            }
            else
            {
                setStatus (juce::String::fromUTF8 ("Sem resposta de roteamento da mesa — valores locais/preset mantidos."),
                           MixerTheme::amber);
            }

            updateModeLabel();
        }
        else if (readbackUntilMs != 0)
        {
            // Sem conexão operacional (ex.: timeout do MR18Osc): descarta.
            readbackUntilMs = 0;

            for (int t = 0; t < ar::kNumTabs; ++t)
            {
                tabSynced[(size_t) t] = false;
                tabGotData[(size_t) t] = false;
            }
        }

        updateTabStatus();
    }

    // ---------------- legenda ----------------
    void paintLegend (juce::Graphics& g, juce::Rectangle<int> area)
    {
        if (area.getWidth() <= 0 || area.getHeight() <= 0)
            return;

        g.setColour (MixerTheme::panel);
        g.fillRoundedRectangle (area.toFloat(), 4.0f);
        g.setColour (MixerTheme::border);
        g.drawRoundedRectangle (area.toFloat().reduced (0.5f), 4.0f, 1.0f);

        // 6 colunas (taps base) x 2 linhas (contorno / cheio "+ Mute"); nota à direita.
        const int cols  = ar::kNumBaseTaps;
        const int noteW = 250;
        const int gridW = juce::jmax (cols * 40, area.getWidth() - noteW - 16);
        const int colW  = gridW / cols;
        const int swatch = 12;
        g.setFont (MixerTheme::uiFont (9.0f));

        for (int i = 0; i < cols; ++i)
        {
            const int baseTap = ar::kBaseTaps[i];
            const auto colour = tapColour (baseTap);
            const int cx = area.getX() + 8 + i * colW + colW / 2;

            // Nome do tap (topo).
            g.setColour (MixerTheme::textSecondary);
            g.drawText (ar::tapLabel (baseTap),
                        juce::Rectangle<int> (area.getX() + 8 + i * colW, area.getY() + 3, colW, 12),
                        juce::Justification::centred);

            // Contorno (tap normal).
            const int oy = area.getY() + 17;
            g.setColour (colour);
            g.drawRoundedRectangle (juce::Rectangle<int> (cx - swatch / 2, oy, swatch, swatch).toFloat(), 2.0f, 1.5f);

            // Cheio (variante + Mute) — exceto Post Fader (não tem + Mute).
            if (baseTap != ar::TapPostFader)
            {
                const int fy = area.getY() + 31;
                g.fillRoundedRectangle (juce::Rectangle<int> (cx - swatch / 2, fy, swatch, swatch).toFloat(), 2.0f);
            }
        }

        // Nota à direita.
        g.setColour (MixerTheme::textTertiary);
        g.drawText (juce::String::fromUTF8 ("Contorno = tap ativo   |   Cheio = variante + Mute"),
                    juce::Rectangle<int> (area.getX() + gridW + 16, area.getY(), noteW, area.getHeight()),
                    juce::Justification::centredLeft);
    }

    MR18Osc& osc;
    AppSettings& settings;

    ar::RoutingState state;
    ar::PresetBook book;
    int activeTab = ar::TabAuxOut;

    std::array<TabStatusButton, ar::kNumTabs> tabButtons;
    juce::Label presetsLabel, defaultTapLabel, modeLabel, statusLabel;
    juce::TextButton saveButton, loadButton, refreshButton;
    juce::ComboBox defaultTapBox;
    juce::Viewport viewport;
    RoutingMatrixCanvas canvas;
    juce::Rectangle<int> legendRect;

    // Estado OSC por aba (indicadores Synced/Stale/Local-only).
    std::array<bool, ar::kNumTabs> tabSynced {}, tabDirty {}, tabGotData {};

    // Linhas editadas localmente durante a leitura atual: readback antigo não
    // sobrescreve o clique recente; a aba permanece Stale ao fim da janela.
    std::array<std::array<bool, kMaxRowsPerTab>, ar::kNumTabs> rowLocalOverride {};
    std::array<bool, ar::kNumTabs> tabEditedInReadback {};

    int hoverRow = -1, hoverCol = -1;
    juce::uint32 readbackUntilMs = 0;
    bool lastOscActive = false;   // detecta transições de conexão/timetout para o readback

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (XAirRoutingPanel)
};

// --------------------------------------------------------------------------
// RoutingMatrixCanvas (fora da classe: o painel já está completo).
// --------------------------------------------------------------------------
void RoutingMatrixCanvas::paint (juce::Graphics& g)
{
    if (owner != nullptr)
        owner->paintMatrix (g, getLocalBounds());
}

void RoutingMatrixCanvas::mouseMove (const juce::MouseEvent& e)
{
    if (owner != nullptr)
        owner->matrixMouseMove (e.getPosition());
}

void RoutingMatrixCanvas::mouseDown (const juce::MouseEvent& e)
{
    if (owner != nullptr)
        owner->matrixMouseDown (e.getPosition(), e.mods.isRightButtonDown());
}

void RoutingMatrixCanvas::mouseExit (const juce::MouseEvent&)
{
    if (owner != nullptr)
        owner->matrixMouseExit();
}

// --------------------------------------------------------------------------
// XAirRoutingPanel — desenho da matriz + mouse (implementação).
// --------------------------------------------------------------------------
inline void XAirRoutingPanel::paintMatrix (juce::Graphics& g, juce::Rectangle<int> bounds)
{
    if (bounds.getWidth() <= 0 || bounds.getHeight() <= 0)
        return;

    g.fillAll (MixerTheme::bg);

    const int cols = ar::columnCountForTab (activeTab);
    const int rows = ar::rowCountForTab (activeTab);

    // ---- cabeçalhos de grupo ----
    g.setFont (MixerTheme::uiFont (9.0f, true));
    int c = 0;
    while (c < cols)
    {
        const auto group = ar::columnsForTab (activeTab)[(size_t) c].group;
        int c2 = c;
        while (c2 < cols && ar::columnsForTab (activeTab)[(size_t) c2].group == group)
            ++c2;

        const int gx = rowLabelW + c * colPitch;
        const int gw = (c2 - c) * colPitch;

        g.setColour (MixerTheme::textTertiary);
        g.drawText (group, juce::Rectangle<int> (gx, 0, gw, groupHeaderH), juce::Justification::centred);
        g.setColour (MixerTheme::borderSubtle);
        g.drawHorizontalLine (groupHeaderH - 1, (float) gx, (float) (gx + gw));

        c = c2;
    }

    // ---- rótulos curtos das colunas ----
    g.setFont (MixerTheme::monoFont (8.5f, false));
    for (int col = 0; col < cols; ++col)
    {
        const int cx = rowLabelW + col * colPitch;
        g.setColour (MixerTheme::textSecondary);
        g.drawText (ar::columnShortLabel (activeTab, col),
                    juce::Rectangle<int> (cx, groupHeaderH, colPitch, colHeaderH),
                    juce::Justification::centred);
    }

    g.setColour (MixerTheme::border);
    g.drawVerticalLine (rowLabelW - 1, (float) groupHeaderH, (float) (headerH + rows * rowPitch));
    g.drawHorizontalLine (headerH - 1, (float) rowLabelW, (float) (rowLabelW + cols * colPitch));

    // ---- linhas: rótulo + células ----
    g.setFont (MixerTheme::uiFont (9.0f));

    for (int row = 0; row < rows; ++row)
    {
        const int ry = headerH + row * rowPitch;

        g.setColour (MixerTheme::textSecondary);
        g.drawText (ar::rowLabel (activeTab, row),
                    juce::Rectangle<int> (2, ry, rowLabelW - 8, rowPitch),
                    juce::Justification::centredRight);

        const auto& cell = state.tabs[(size_t) activeTab].rows[(size_t) row];

        for (int col = 0; col < cols; ++col)
        {
            const int cx = rowLabelW + col * colPitch;
            auto cellRect = juce::Rectangle<int> (cx + 1, ry + 1, colPitch - 2, rowPitch - 2);
            const bool active = (cell.column == col);
            const bool hovered = (row == hoverRow && col == hoverCol);

            if (active)
            {
                const int tap = cell.tap >= 0 ? cell.tap : ar::factoryTapForTab (activeTab);
                const auto colour = tapColour (ar::baseTapOf (tap));
                const bool mute = ar::isMuteVariant (tap);

                if (mute)
                {
                    g.setColour (colour);
                    g.fillRoundedRectangle (cellRect.toFloat(), 2.0f);
                }
                else
                {
                    g.setColour (colour.withAlpha (0.18f));
                    g.fillRoundedRectangle (cellRect.toFloat(), 2.0f);
                    g.setColour (colour);
                    g.drawRoundedRectangle (cellRect.toFloat().reduced (0.75f), 2.0f, 1.5f);
                }
            }
            else
            {
                g.setColour (hovered ? MixerTheme::interactive : MixerTheme::well);
                g.fillRoundedRectangle (cellRect.toFloat(), 2.0f);
                g.setColour (MixerTheme::borderSubtle);
                g.drawRoundedRectangle (cellRect.toFloat().reduced (0.5f), 2.0f, 1.0f);
            }
        }
    }
}

inline void XAirRoutingPanel::matrixMouseDown (juce::Point<int> pos, bool rightClick)
{
    int row = 0, col = 0;

    if (! hitCell (pos, row, col))
        return;

    if (rightClick)
        onCellRightClick (row);
    else
        onCellLeftClick (row, col);
}

inline void XAirRoutingPanel::matrixMouseMove (juce::Point<int> pos)
{
    int row = 0, col = 0;
    const bool over = hitCell (pos, row, col);

    const int newRow = over ? row : -1;
    const int newCol = over ? col : -1;

    if (newRow != hoverRow || newCol != hoverCol)
    {
        hoverRow = newRow;
        hoverCol = newCol;
        canvas.repaint();
    }
}

inline void XAirRoutingPanel::matrixMouseExit()
{
    if (hoverRow != -1 || hoverCol != -1)
    {
        hoverRow = hoverCol = -1;
        canvas.repaint();
    }
}

inline int XAirRoutingPanel::matrixContentWidth() const
{
    return rowLabelW + ar::columnCountForTab (activeTab) * colPitch + 10;
}

inline int XAirRoutingPanel::matrixContentHeight() const
{
    return headerH + ar::rowCountForTab (activeTab) * rowPitch + 10;
}