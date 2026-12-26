#pragma once

#include "Utf8Trans.h"
#include "AppSettings.h"

// Guia Configurações: padrões do app à esquerda, dispositivo de áudio à direita.
class SettingsPanel : public Component
{
public:
    std::function<void()> onFolderChanged;
    std::function<void (const String&)> onIpChanged;
    std::function<void()> onSimulateUsbLoss;   // 0.3.1: testar a queda da USB
    std::function<void (int outputChannel)> onMetronomeOutputChanged;   // saída padrão do metrônomo
    std::function<void (const String& soundPath)> onMetronomeSoundChanged; // WAV customizado (vazio=padrão)
    std::function<void (bool)> onAlwaysOnTopChanged;   // checkbox "sempre por cima" das Configurações
    std::function<void()> onCheckForUpdates;           // botão "Verificar agora" (updater)

    SettingsPanel (AppSettings& s, AudioDeviceManager& deviceManager) : settings (s)
    {
        generalTitle.setFont (Font (16.0f));
        audioTitle.setFont (Font (16.0f));
        leftContent.addAndMakeVisible (generalTitle);
        addAndMakeVisible (audioTitle);

        generalTitle.setText (TRANS ("Geral"), dontSendNotification);
        audioTitle.setText (TRANS ("Áudio (dispositivo, sample rate e buffer)"), dontSendNotification);

        // Idioma
        langLabel.setText (TRANS ("Idioma"), dontSendNotification);
        langBox.addItem (juce::String::fromUTF8 ("Português (Brasil)"), 1);
        langBox.addItem ("English", 2);
        langBox.setSelectedId (settings.language == "en" ? 2 : 1, dontSendNotification);
        langBox.onChange = [this]
        {
            settings.language = (langBox.getSelectedId() == 2 ? "en" : "pt");
            settings.save();
            restartNote.setVisible (true);
        };

        // Pasta das gravações
        folderLabel.setText (TRANS ("Pasta das gravações"), dontSendNotification);
        folderValue.setText (settings.recordingsFolder.getFullPathName(), dontSendNotification);
        folderValue.setColour (Label::backgroundColourId, Colour (0xff2a343a));
        folderButton.onClick = [this] { chooseFolder(); };

        // Mesa
        ipLabel.setText (TRANS ("IP padrão da MR18"), dontSendNotification);
        ipEditor.setText (settings.mixerIp, dontSendNotification);
        ipEditor.onTextChange = [this]
        {
            settings.mixerIp = ipEditor.getText().trim();
            settings.save();

            if (onIpChanged)
                onIpChanged (settings.mixerIp);
        };

        autoConnect.setToggleState (settings.autoConnect, dontSendNotification);
        autoConnect.onClick = [this]
        {
            settings.autoConnect = autoConnect.getToggleState();
            settings.save();
        };

        autoDiscover.setToggleState (settings.autoDiscover, dontSendNotification);
        autoDiscover.onClick = [this]
        {
            settings.autoDiscover = autoDiscover.getToggleState();
            settings.save();
        };

        usbFailsafe.setToggleState (settings.usbFailsafe, dontSendNotification);
        usbFailsafe.onClick = [this]
        {
            settings.usbFailsafe = usbFailsafe.getToggleState();
            settings.save();
        };

        alwaysOnTopToggle.setToggleState (settings.alwaysOnTop, dontSendNotification);
        alwaysOnTopToggle.onClick = [this]
        {
            settings.alwaysOnTop = alwaysOnTopToggle.getToggleState();
            settings.save();

            if (onAlwaysOnTopChanged)
                onAlwaysOnTopChanged (settings.alwaysOnTop);
        };

        simulateUsbLoss.onClick = [this]
        {
            if (onSimulateUsbLoss)
                onSimulateUsbLoss();
        };

        // Metrônomo
        metronomeLabel.setText (TRANS ("Metrônomo"), dontSendNotification);

        // Saída padrão do metrônomo
        metronomeOutputLabel.setText (TRANS ("Saída USB do metrônomo (1 a 18)"), dontSendNotification);
        rebuildMetronomeOutputBox();
        metronomeOutputBox.setSelectedId (settings.metronomeOutputChannel + 100, dontSendNotification); // mapping id=out+100
        metronomeOutputBox.onChange = [this]
        {
            const int out = metronomeOutputBox.getSelectedId() - 100;
            settings.metronomeOutputChannel = out;
            settings.save();
            if (onMetronomeOutputChanged) onMetronomeOutputChanged (out);
        };

        // Som do metrônomo (WAV customizado; vazio = padrão)
        metronomeSoundLabel.setText (TRANS ("Som do metrônomo (WAV)"), dontSendNotification);
        metronomeSoundValue.setText (settings.metronomeSoundPath.isEmpty() ? TRANS ("(padrão)") : settings.metronomeSoundPath,
                                     dontSendNotification);
        metronomeSoundValue.setColour (Label::backgroundColourId, Colour (0xff2a343a));
        chooseMetronomeSoundButton.onClick = [this] { chooseMetronomeSound(); };
        resetMetronomeSoundButton.onClick = [this]
        {
            settings.metronomeSoundPath.clear();
            settings.save();
            metronomeSoundValue.setText (TRANS ("(padrão)"), dontSendNotification);
            if (onMetronomeSoundChanged) onMetronomeSoundChanged ({});
        };

        // Plugins
        pluginsLabel.setText (TRANS ("Formatos de plugin"), dontSendNotification);
        vst3Toggle.setToggleState (settings.useVst3, dontSendNotification);
        auToggle.setToggleState (settings.useAu, dontSendNotification);

        vst3Toggle.onClick = [this]
        {
            settings.useVst3 = vst3Toggle.getToggleState();
            settings.save();
            restartNote.setVisible (true);
        };

        auToggle.onClick = [this]
        {
            settings.useAu = auToggle.getToggleState();
            settings.save();
            restartNote.setVisible (true);
        };

        restartNote.setText (TRANS ("Reinicie o app para aplicar estas mudanças."), dontSendNotification);
        restartNote.setColour (Label::textColourId, Colour (0xffef9f27));
        restartNote.setVisible (false);

        // Atualizações: verificar/baixar/instalar pelo próprio app.
        updatesTitle.setText (TRANS ("Atualizações"), dontSendNotification);
        updatesTitle.setFont (Font (16.0f));
        updateStatus.setText (TRANS ("Versão atual: ") + String ("0.0.0"), dontSendNotification);
        updateStatus.setFont (Font (13.0f));
        updateStatus.setColour (Label::textColourId, Colour (0xffb8c2c8));
        downloadBar.setPercentageDisplay (true);
        downloadBar.setVisible (false);
        downloadBar.setColour (juce::ProgressBar::backgroundColourId, Colour (0xff181c24));
        downloadBar.setColour (juce::ProgressBar::foregroundColourId, Colour (0xff38BDF8));
        checkUpdatesButton.onClick = [this] { if (onCheckForUpdates) onCheckForUpdates(); };
        autoCheckToggle.setToggleState (settings.autoCheckUpdates, dontSendNotification);
        autoCheckToggle.onClick = [this]
        {
            settings.autoCheckUpdates = autoCheckToggle.getToggleState();
            settings.save();
        };

        for (auto* c : std::initializer_list<Component*> { &langLabel, &langBox, &folderLabel, &folderValue,
                                                            &folderButton, &ipLabel, &ipEditor, &autoConnect,
                                                            &autoDiscover, &usbFailsafe, &alwaysOnTopToggle, &simulateUsbLoss,
                                                            &metronomeLabel, &metronomeOutputLabel, &metronomeOutputBox,
                                                            &metronomeSoundLabel, &metronomeSoundValue, &chooseMetronomeSoundButton, &resetMetronomeSoundButton,
                                                            &pluginsLabel, &vst3Toggle, &auToggle, &restartNote,
                                                            &updatesTitle, &updateStatus, &checkUpdatesButton, &autoCheckToggle,
                                                            &downloadBar })
            leftContent.addAndMakeVisible (c);

        // Coluna esquerda rolável: a lista já é mais alta que a janela e cresce com novas opções.
        addAndMakeVisible (leftViewport);
        leftViewport.setViewedComponent (&leftContent, false);
        leftViewport.setScrollBarsShown (true, false);
        leftViewport.setScrollBarThickness (10);

        selector = std::make_unique<AudioDeviceSelectorComponent> (deviceManager, 0, 18, 0, 18,
                                                                   false, false, false, false);
        addAndMakeVisible (*selector);
    }

    void setFolderText (const File& f) { folderValue.setText (f.getFullPathName(), dontSendNotification); }

    void setVersionText (const String& version)
    {
        updateStatus.setText (TRANS ("Versão atual: ") + version, dontSendNotification);
    }

    void setUpdateStatus (const String& text)
    {
        updateStatus.setText (text, dontSendNotification);
    }

    // Mostra/atualiza a barra de progresso durante o download da atualização (p em 0..1).
    void setDownloadProgress (double p)
    {
        downloadProgressValue = juce::jlimit (0.0, 1.0, p);
        downloadBar.setVisible (true);
        downloadBar.repaint();
    }

    void setChecking (bool checking)
    {
        checkUpdatesButton.setEnabled (! checking);
        checkUpdatesButton.setButtonText (checking ? TRANS ("Aguarde...") : TRANS ("Verificar agora"));

        if (checking)   // nova verificação: esconde a barra de download anterior
        {
            downloadBar.setVisible (false);
            downloadProgressValue = 0.0;
        }
    }

    void paint (Graphics& g) override { g.fillAll (Colour (0xff323e44)); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        auto left = r.removeFromLeft (430);
        r.removeFromLeft (16);

        leftViewport.setBounds (left);

        // Layout da coluna esquerda num conteúdo mais alto que a janela (Viewport rola).
        const int contentW = jmax (200, left.getWidth() - leftViewport.getScrollBarThickness());
        Rectangle<int> content (0, 0, contentW, 4000);

        auto row = [&content] (int h = 30) { auto a = content.removeFromTop (h); content.removeFromTop (8); return a; };

        generalTitle.setBounds (row (28));
        content.removeFromTop (8);

        langLabel.setBounds (row (22));
        langBox.setBounds (row().removeFromLeft (250));

        folderLabel.setBounds (row (22));
        folderValue.setBounds (row());
        folderButton.setBounds (row().removeFromLeft (160));

        ipLabel.setBounds (row (22));
        ipEditor.setBounds (row().removeFromLeft (250));
        autoConnect.setBounds (row());
        autoDiscover.setBounds (row());
        usbFailsafe.setBounds (row());
        alwaysOnTopToggle.setBounds (row());
        simulateUsbLoss.setBounds (row());

        metronomeLabel.setBounds (row (22));
        metronomeOutputLabel.setBounds (row (22));
        metronomeOutputBox.setBounds (row().removeFromLeft (250));
        metronomeSoundLabel.setBounds (row (22));
        metronomeSoundValue.setBounds (row());
        auto metroSoundRow = row();
        chooseMetronomeSoundButton.setBounds (metroSoundRow.removeFromLeft (180));
        resetMetronomeSoundButton.setBounds (metroSoundRow.removeFromLeft (120));

        pluginsLabel.setBounds (row (22));
        vst3Toggle.setBounds (row());
        auToggle.setBounds (row());

        restartNote.setBounds (row (24));

        updatesTitle.setBounds (row (22));
        auto updateRow = row();
        checkUpdatesButton.setBounds (updateRow.removeFromLeft (160));
        updateRow.removeFromLeft (8);
        updateStatus.setBounds (updateRow);
        autoCheckToggle.setBounds (row());
        downloadBar.setBounds (row (20));

        leftContent.setSize (contentW, content.getY() + 8);

        audioTitle.setBounds (r.removeFromTop (28));
        r.removeFromTop (8);
        selector->setBounds (r);
    }

private:
    void rebuildMetronomeOutputBox()
    {
        metronomeOutputBox.clear (dontSendNotification);
        // id = output + 100; -1 -> 99, -2 -> 98
        metronomeOutputBox.addItem (TRANS ("USB 1+2 (saída principal)"), 99);    // kOutputMaster=-1
        metronomeOutputBox.addItem (TRANS ("Sem saída (off)"), 98);             // kOutputOff=-2
        for (int ch = 0; ch < 18; ++ch)
            metronomeOutputBox.addItem (TRANS ("USB ") + String (ch + 1), ch + 100);

        metronomeOutputBox.setTooltip (TRANS ("Canal USB de saída do metrônomo (1 a 18). "
                                              "Use USB 1+2 para tocar na saída principal."));
    }

    void chooseMetronomeSound()
    {
        chooser = std::make_unique<FileChooser> (TRANS ("Escolha o som do metrônomo (WAV)"),
                                                 settings.metronomeSoundPath.isEmpty() ? File() : File (settings.metronomeSoundPath),
                                                 "*.wav");
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                              [this] (const FileChooser& fc)
                              {
                                  auto f = fc.getResult();
                                  if (! f.existsAsFile()) return;

                                  // Copiar o WAV para a pasta de configuração do metrônomo (sempre carregado ao abrir projeto)
                                  auto destDir = AppSettings::metronomeDir();
                                  auto dest = destDir.getChildFile ("custom_" + f.getFileName());
                                  // evitar colisão
                                  int n = 1;
                                  while (dest.existsAsFile())
                                      dest = destDir.getChildFile ("custom_" + String (n++) + "_" + f.getFileName());

                                  if (f.copyFileTo (dest))
                                  {
                                      settings.metronomeSoundPath = dest.getFullPathName();
                                      settings.save();
                                      metronomeSoundValue.setText (settings.metronomeSoundPath, dontSendNotification);
                                      if (onMetronomeSoundChanged) onMetronomeSoundChanged (settings.metronomeSoundPath);
                                  }
                              });
    }

    void chooseFolder()
    {
        chooser = std::make_unique<FileChooser> (TRANS ("Escolha onde salvar as gravações"), settings.recordingsFolder);

        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
                              [this] (const FileChooser& fc)
                              {
                                  auto f = fc.getResult();

                                  if (f.isDirectory())
                                  {
                                      settings.recordingsFolder = f;
                                      settings.save();
                                      setFolderText (f);

                                      if (onFolderChanged)
                                          onFolderChanged();
                                  }
                              });
    }

    AppSettings& settings;

    Label generalTitle, audioTitle, langLabel, folderLabel, folderValue, ipLabel, pluginsLabel, restartNote;
    ComboBox langBox;
    TextButton folderButton { TRANS ("Escolher pasta...") };
    TextEditor ipEditor;
    Label metronomeLabel, metronomeOutputLabel, metronomeSoundLabel, metronomeSoundValue;
    ComboBox metronomeOutputBox;
    TextButton chooseMetronomeSoundButton { TRANS ("Carregar WAV...") },
               resetMetronomeSoundButton { TRANS ("Padrão") };

    ToggleButton autoConnect { TRANS ("Conectar à mesa automaticamente ao abrir") },
                 autoDiscover { TRANS ("Procurar a mesa na rede automaticamente") },
                 usbFailsafe { TRANS ("Se a USB cair, voltar para a entrada física") },
                 vst3Toggle { "VST3" },
                 auToggle { "AU (Audio Units)" },
                 alwaysOnTopToggle { TRANS ("Manter janela sempre por cima") };
    TextButton simulateUsbLoss { TRANS ("Simular queda da USB (teste)") };

    // Atualizações
    Label updatesTitle, updateStatus;
    TextButton checkUpdatesButton { TRANS ("Verificar agora") };
    ToggleButton autoCheckToggle { TRANS ("Verificar atualizações ao abrir") };
    double downloadProgressValue = 0.0;                  // fração 0..1 lida pelo ProgressBar
    juce::ProgressBar downloadBar { downloadProgressValue };

    // Coluna esquerda rolável (o conteúdo é mais alto que a janela).
    Component leftContent;
    Viewport leftViewport;

    std::unique_ptr<AudioDeviceSelectorComponent> selector;
    std::unique_ptr<FileChooser> chooser;
};
