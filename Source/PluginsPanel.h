#pragma once

#include "Utf8Trans.h"
#include "Session.h"
#include "MR18Osc.h"
#include "Player.h"
#include "MixerTheme.h"

// Guia de plugins. Só fica disponível quando a MR18 é reconhecida via USB.
// Ao adicionar o primeiro plugin a um canal, a fonte dele troca sozinha para USB;
// ao remover o último, volta para a entrada física.
// Os plugins processam o áudio durante a reprodução, que sai pela USB para a mesa.
class PluginsPanel : public Component, private ChangeListener
{
public:
    PluginsPanel (Session& s, MR18Osc& o, Player& p, AudioPluginFormatManager& fm,
                  KnownPluginList& kl, const File& deadMansFile)
        : session (s), osc (o), player (p), known (kl), chainModel (*this), chainBox ("cadeia", &chainModel)
    {
        list = std::make_unique<PluginListComponent> (fm, kl, deadMansFile, nullptr);
        addAndMakeVisible (*list);
        list->getTableListBox().addMouseListener (this, true);

        for (int i = 0; i < kNumChannels; ++i)
            channelBox.addItem (String (i + 1), i + 1);

        channelBox.onChange = [this]
        {
            session.selected = channelBox.getSelectedId() - 1;
            session.sendChangeMessage();
        };
        addAndMakeVisible (channelBox);

        noteLabel.setFont (Font (13.0f));
        addAndMakeVisible (noteLabel);

        chainTitle.setFont (Font (14.0f));
        addAndMakeVisible (chainTitle);

        chainBox.setRowHeight (24);
        addAndMakeVisible (chainBox);

        addButton.onClick = [this] { addSelected(); };
        editButton.onClick = [this] { editSelected(); };
        removeButton.onClick = [this] { removeSelected(); };
        savePresetButton.onClick = [this] { savePresetSelected(); };
        loadPresetButton.onClick = [this] { loadPresetSelected(); };
        addAndMakeVisible (addButton);
        addAndMakeVisible (editButton);
        addAndMakeVisible (removeButton);
        addAndMakeVisible (savePresetButton);
        addAndMakeVisible (loadPresetButton);

        bypassButton.setClickingTogglesState (true);
        bypassButton.setTooltip (TRANS ("Bypass do plugin selecionado (mantém instância e estado)"));
        bypassButton.onClick = [this] { toggleBypassSelected(); };
        addAndMakeVisible (bypassButton);

        panicButton.setClickingTogglesState (true);
        panicButton.setTooltip (TRANS ("Desliga o processamento de TODOS os plugins em um clique"));
        panicButton.onClick = [this]
        {
            player.setBypassAll (panicButton.getToggleState());
            noteLabel.setText (panicButton.getToggleState()
                                   ? TRANS ("Bypass geral ligado: processamento de plugins pausado (Pânico).")
                                   : TRANS ("Bypass geral desligado: plugins processando."),
                               dontSendNotification);
        };
        addAndMakeVisible (panicButton);

        copyChainButton.onClick = [this]
        {
            if (onCopyChainRequested)
                onCopyChainRequested (session.selected);
        };
        addAndMakeVisible (copyChainButton);

        pasteChainButton.onClick = [this]
        {
            if (onPasteChainRequested)
                onPasteChainRequested (session.selected);
        };
        addAndMakeVisible (pasteChainButton);

        player.onError = [this] (const String& message) { noteLabel.setText (message, dontSendNotification); };

        session.addChangeListener (this);
        changeListenerCallback (nullptr);
    }

    ~PluginsPanel() override
    {
        player.onError = nullptr;
        session.removeChangeListener (this);
    }

    void paint (Graphics& g) override { g.fillAll (Colour (0xff3d4f63)); }   // popup em cor distinta

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);

        auto top = r.removeFromTop (30);
        channelBox.setBounds (top.removeFromLeft (220));
        top.removeFromLeft (10);
        panicButton.setBounds (top.removeFromRight (190));
        top.removeFromRight (10);
        noteLabel.setBounds (top);
        r.removeFromTop (8);

        auto bottom = r.removeFromBottom (226);   // cadeia + presets + copiar/colar
        list->setBounds (r);                       // busca de plugins maior

        bottom.removeFromTop (8);
        chainTitle.setBounds (bottom.removeFromTop (24));

        auto presetRow = bottom.removeFromBottom (32);
        bottom.removeFromBottom (4);
        auto chainRow = bottom.removeFromBottom (32);
        bottom.removeFromBottom (4);
        auto buttons = bottom.removeFromBottom (32);

        addButton.setBounds (buttons.removeFromLeft (240));
        buttons.removeFromLeft (8);
        editButton.setBounds (buttons.removeFromLeft (150));
        buttons.removeFromLeft (8);
        removeButton.setBounds (buttons.removeFromLeft (150));
        buttons.removeFromLeft (8);
        bypassButton.setBounds (buttons.removeFromLeft (150));

        const int pw = juce::jmax (120, juce::jmin (230, presetRow.getWidth() / 2 - 4));
        savePresetButton.setBounds (presetRow.removeFromLeft (pw));
        presetRow.removeFromLeft (8);
        loadPresetButton.setBounds (presetRow.removeFromLeft (pw));

        copyChainButton.setBounds (chainRow.removeFromLeft (pw));
        chainRow.removeFromLeft (8);
        pasteChainButton.setBounds (chainRow.removeFromLeft (pw));

        chainBox.setBounds (bottom.reduced (0, 4));
    }

private:
    struct ChainModel : public ListBoxModel
    {
        explicit ChainModel (PluginsPanel& o) : owner (o) {}

        int getNumRows() override
        {
            return owner.session[owner.session.selected].chain.size();
        }

        void paintListBoxItem (int row, Graphics& g, int w, int h, bool selected) override
        {
            if (selected)
                g.fillAll (Colour (0xff3d4f58));

            auto& chain = owner.session[owner.session.selected].chain;

            if (row < chain.size())
            {
                const int ch = owner.session.selected;
                const auto st = owner.player.pluginSlotState (ch, row);

                String suffix;

                if (st == Player::PluginSlotState::Loading)       suffix = "  … " + TRANS ("Carregando");
                else if (st == Player::PluginSlotState::Failed)   suffix = "  — " + TRANS ("Erro");
                else if (owner.player.getPluginBypass (ch, row))  suffix = "  (bypass)";

                const double slotMs = st == Player::PluginSlotState::Ready
                                        ? owner.player.pluginLatencyMs (ch, row) : 0.0;
                const bool overTarget = slotMs > LatencyTools::kPluginWarnMs;

                if (slotMs >= 0.005)
                    suffix << "  +" << LatencyTools::formatMs (slotMs)
                           << " ms" << (overTarget ? " (!)" : "");

                g.setFont (14.0f);
                g.setColour (st == Player::PluginSlotState::Failed ? Colour (0xffff9a8a)
                             : overTarget ? MixerTheme::amber
                             : owner.player.getPluginBypass (ch, row) ? Colours::white.withAlpha (0.55f)
                                                                      : Colours::white);
                // nome limitado a 9 caracteres (como canais); formato oculto pra economizar
                g.drawText (String (row + 1) + "   " + chain[row].name.substring (0, 9) + suffix,
                            8, 0, w - 8, h, Justification::centredLeft, true);
            }
        }

        void listBoxItemDoubleClicked (int row, const MouseEvent&) override
        {
            owner.player.openEditor (owner.session.selected, row);
        }

        PluginsPanel& owner;
    };

    // Agilidade: duplo-clique adiciona; botão direito abre menu "Adicionar ao canal".
    void mouseDown (const MouseEvent& e) override
    {
        if (e.eventComponent != &list->getTableListBox())
            return;

        if (e.getNumberOfClicks() >= 2)
        {
            addSelected();
            return;
        }

        if (e.mods.isRightButtonDown())
        {
            juce::PopupMenu m;
            m.addItem (1, TRANS ("Adicionar ao canal"));

            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (e.eventComponent),
                             [this] (int result)
                             {
                                 if (result == 1)
                                     addSelected();
                             });
        }
    }

    void addSelected()
    {
        if (! session.mixerUsbRecognized)
        {
            noteLabel.setText (TRANS ("Conecte a MR18 por USB para usar plugins."), dontSendNotification);
            return;   // não adiciona sem USB, mas lista visível
        }

        const int row = list->getTableListBox().getSelectedRow();
        auto types = known.getTypes();

        if (! isPositiveAndBelow (row, types.size()))
        {
            noteLabel.setText (TRANS ("Selecione um plugin na lista acima."), dontSendNotification);
            return;
        }

        const int ch = session.selected;
        channelBox.setSelectedId (ch + 1, dontSendNotification);   // sync canal
        auto& c = session[ch];
        const auto desc = types.getReference (row);

        if (c.chain.size() >= 5)   // máximo 5 plugins por canal
        {
            noteLabel.setText (TRANS ("Máximo 5 plugins por canal."), dontSendNotification);
            return;
        }


        if (onBeforeChange) onBeforeChange();
        if (! player.addPlugin (ch, desc))
        {
            noteLabel.setText (TRANS ("Não foi possível adicionar (máximo 5 plugins por canal)."), dontSendNotification);
            return;
        }

        c.chain.add (desc);

        if (! c.usb)
        {
            c.usb = true;
            osc.sendUsbSource (ch, true);
            noteLabel.setText (TRANS ("Canal") + " " + String (ch + 1) + ": "
                                 + TRANS ("trocado para USB para receber os plugins."),
                               dontSendNotification);
        }
        else
        {
            noteLabel.setText (TRANS ("Plugin adicionado."), dontSendNotification);
        }

        session.sendChangeMessage();
    }

    void editSelected()
    {
        int row = chainBox.getSelectedRow();
        if (row < 0) row = 0;   // se nada selecionado, abre o 1º

        if (! player.isPluginReady (session.selected, row))
        {
            noteLabel.setText (TRANS ("Plugin ainda carregando ou com erro."), dontSendNotification);
            return;
        }

        player.openEditor (session.selected, row);
    }

    void toggleBypassSelected()
    {
        const int ch = session.selected;
        const int row = selectedPluginRow();

        if (! isPositiveAndBelow (row, session[ch].chain.size()))
            return;

        if (onBeforeChange) onBeforeChange();
        player.setPluginBypass (ch, row, ! player.getPluginBypass (ch, row));
        bypassButton.setToggleState (player.getPluginBypass (ch, row), dontSendNotification);

        if (onChainsChanged)
            onChainsChanged();   // persiste o bypass individual

        session.sendChangeMessage();
    }

    void removeSelected()
    {
        const int ch = session.selected;
        channelBox.setSelectedId (ch + 1, dontSendNotification);   // sync canal
        auto& c = session[ch];
        const int row = chainBox.getSelectedRow();

        if (! isPositiveAndBelow (row, c.chain.size()))
            return;

        if (onBeforeChange) onBeforeChange();
        player.removePlugin (ch, row);
        c.chain.remove (row);

        if (c.chain.isEmpty() && c.usb)
        {
            c.usb = false;
            osc.sendUsbSource (ch, false);
            noteLabel.setText (TRANS ("Canal") + " " + String (ch + 1) + ": "
                                 + TRANS ("sem plugins, voltou para a entrada física."),
                               dontSendNotification);
        }

        session.sendChangeMessage();
    }

    // Linha da cadeia selecionada (ou 1º plugin se nada marcado).
    int selectedPluginRow() const
    {
        int row = chainBox.getSelectedRow();
        if (row < 0 && session[session.selected].chain.size() > 0) row = 0;
        return row;
    }

    static juce::File presetsFolder()
    {
        auto d = File::getSpecialLocation (File::userDocumentsDirectory)
                     .getChildFile ("MR18Daw").getChildFile ("Presets");
        d.createDirectory();
        return d;
    }

    void savePresetSelected()
    {
        const int ch = session.selected;
        const int row = selectedPluginRow();
        auto& chain = session[ch].chain;

        if (! isPositiveAndBelow (row, chain.size()))
        {
            noteLabel.setText (TRANS ("Selecione um plugin da cadeia."), dontSendNotification);
            return;
        }

        const juce::String suggested = chain[row].name + ".mr18preset";

        presetChooser = std::make_unique<FileChooser> (
            TRANS ("Salvar preset do plugin"), presetsFolder().getChildFile (suggested), "*.mr18preset");

        presetChooser->launchAsync (FileBrowserComponent::saveMode
                                        | FileBrowserComponent::canSelectFiles
                                        | FileBrowserComponent::warnAboutOverwriting,
                                    [this, ch, row] (const FileChooser& fc)
                                    {
                                        juce::File f = fc.getResult();
                                        if (f == File()) return;
                                        if (! f.hasFileExtension ("mr18preset"))
                                            f = f.withFileExtension ("mr18preset");

                                        const bool ok = player.savePluginPreset (ch, row, f);
                                        noteLabel.setText (ok ? TRANS ("Preset salvo:") + " " + f.getFileName()
                                                              : TRANS ("Não foi possível salvar o preset."),
                                                           dontSendNotification);

                                        if (ok)
                                            session.sendChangeMessage();
                                    });
    }

    void loadPresetSelected()
    {
        const int ch = session.selected;
        const int row = selectedPluginRow();
        auto& chain = session[ch].chain;

        if (! isPositiveAndBelow (row, chain.size()))
        {
            noteLabel.setText (TRANS ("Selecione um plugin da cadeia."), dontSendNotification);
            return;
        }

        presetChooser = std::make_unique<FileChooser> (
            TRANS ("Carregar preset do plugin"), presetsFolder(), "*.mr18preset");

        presetChooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                                    [this, ch, row] (const FileChooser& fc)
                                    {
                                        juce::File f = fc.getResult();
                                        if (! f.existsAsFile()) return;

                                        if (onBeforeChange) onBeforeChange();
                                        const bool ok = player.loadPluginPreset (ch, row, f);
                                        noteLabel.setText (ok ? TRANS ("Preset carregado:") + " " + f.getFileName()
                                                              : TRANS ("Não foi possível carregar o preset."),
                                                           dontSendNotification);

                                        if (ok)
                                        {
                                            session.sendChangeMessage();
                                            if (onChainsChanged)
                                                onChainsChanged();   // persiste o novo estado na hora
                                        }
                                    });
    }

    void changeListenerCallback (ChangeBroadcaster*) override
    {
        for (int i = 0; i < kNumChannels; ++i)
            channelBox.changeItemText (i + 1, String (i + 1) + juce::String::fromUTF8 (" · ") + session[i].name);

        channelBox.setSelectedId (session.selected + 1, dontSendNotification);

        const double chainMs = player.chainLatencyMs (session.selected);

        String latencyText = "   [Latência: " + String (chainMs, 2)
                           + " ms | buffer: " + String (player.bufferMs(), 2) + " ms";

        if (chainMs > LatencyTools::kPluginWarnMs)
            latencyText << juce::String::fromUTF8 (" | ATENÇÃO: alvo ")
                        << LatencyTools::formatMs (LatencyTools::kPluginWarnMs) << " ms";

        latencyText << "]";

        chainTitle.setText (TRANS ("Plugins do canal") + " " + String (session.selected + 1) + juce::String::fromUTF8 (" · ")
                              + session[session.selected].name
                              + (session[session.selected].usb ? "   (" + TRANS ("fonte: USB") + ")"
                                                               : "   (" + TRANS ("fonte: entrada física") + ")") + latencyText,
                            dontSendNotification);

        chainBox.updateContent();
        chainBox.repaint();

        addButton.setEnabled (session.mixerUsbRecognized);
        editButton.setEnabled (session.mixerUsbRecognized && session[session.selected].chain.size() > 0);
        removeButton.setEnabled (session.mixerUsbRecognized);
        savePresetButton.setEnabled (session.mixerUsbRecognized && session[session.selected].chain.size() > 0);
        loadPresetButton.setEnabled (session.mixerUsbRecognized && session[session.selected].chain.size() > 0);

        bypassButton.setToggleState (false, dontSendNotification);

        if (session[session.selected].chain.size() > 0)
        {
            const int row = selectedPluginRow();

            if (isPositiveAndBelow (row, session[session.selected].chain.size()))
                bypassButton.setToggleState (player.getPluginBypass (session.selected, row), dontSendNotification);
        }

        bypassButton.setEnabled (session.mixerUsbRecognized && session[session.selected].chain.size() > 0);
        panicButton.setToggleState (player.getBypassAll(), dontSendNotification);
        copyChainButton.setEnabled (session.mixerUsbRecognized && session[session.selected].chain.size() > 0);
        pasteChainButton.setEnabled (session.mixerUsbRecognized && canPasteChain && canPasteChain());
    }

public:
    std::function<void()> onChainsChanged;          // Main salva chains.xml imediatamente
    std::function<void()> onBeforeChange;           // one undo snapshot before actual mutation
    std::function<void (int)> onCopyChainRequested; // Main guarda o snapshot da cadeia
    std::function<void (int)> onPasteChainRequested; // Main cola + regra USB + salva
    std::function<bool()> canPasteChain;            // existe snapshot copiado?

private:
    Session& session;
    MR18Osc& osc;
    Player& player;
    KnownPluginList& known;
    std::unique_ptr<PluginListComponent> list;
    ChainModel chainModel;
    ListBox chainBox;
    ComboBox channelBox;
    Label noteLabel, chainTitle;
    TextButton addButton { TRANS ("Adicionar plugin selecionado ao canal") },
               editButton { TRANS ("Abrir editor do plugin") },
               removeButton { TRANS ("Remover da cadeia") },
               savePresetButton { TRANS ("Salvar preset do plugin") },
               loadPresetButton { TRANS ("Carregar preset do plugin") },
               bypassButton { TRANS ("Bypass") },
               panicButton { TRANS ("Bypass Geral (Pânico)") },
               copyChainButton { TRANS ("Copiar cadeia do canal") },
               pasteChainButton { TRANS ("Colar cadeia neste canal") };
    std::unique_ptr<FileChooser> presetChooser;
};
