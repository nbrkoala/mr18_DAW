// MR18 DAW
//  - Exportação > Importar áudio...: diálogo (só importar / dividir em faixas), BPM
//    e fase/downbeat/variações Beat This! (offline), região com 2+2 compassos e nós de tempo;
//    separação local neste Mac (HT-Demucs 6s offline) + andamento Beat This! offline;
//    (ONNX HT-Demucs 6s embutido, offline) ou pasta/WAV multicanal local;
//    passo a passo e limitações visíveis no diálogo + guia "Como usar"
//  - Tudo da 0.3 (gravação, reprodução com plugins, canal, plugins, configurações)
//  - Busca automática da mesa na rede: conecta e sincroniza sozinho, e volta a procurar se a conexão cair
//  - Queda da USB tratada na hora: os canais voltam para a entrada física (a cadeia de plugins é mantida)
//    e religam sozinhos depois de 5 s de USB estável
//  - Plugins salvos: as cadeias e os ajustes de cada plugin voltam ao abrir o app

#include "Utf8Trans.h"
#include "Session.h"
#include "AppSettings.h"
#include "Translations.h"
#include "DryRecorder.h"
#include "MR18Osc.h"
#include "ConsoleDiscovery.h"
#include <map>
#include <set>
#include <iostream>
#include <atomic>
#include <thread>
#include <cmath>
#include <algorithm>
#include "MuteGroup.h"
#include "TimelinePanel.h"
#include "Project.h"
#include "ReaperImport.h"
#include "RppConverter.h"
#include "RppExport.h"
#include "StemExport.h"
#include "CakewalkExport.h"
#include "LocalStems.h"
#include "BeatThisTempo.h"
#include "AudioImport.h"
#include "RhythmPickerComponent.h"

#include "MidiEventEditor.h"
#include "MixRender.h"
#include "AtomicFile.h"
#include "MidiRecorder.h"
#include "Player.h"
#include "ArrangeView.h"
#include "TrackList.h"
#include "MixerPanel.h"
#include "MixerWebPanel.h"
#include "ChannelPanel.h"
#include "PluginsPanel.h"
#include "LatencyBar.h"
#include "LoopbackDialog.h"
#include "XAirRoutingPanel.h"
#include "UpdateDialog.h"
#include "SettingsPanel.h"
#include "UpdateChecker.h"
#include "RemoteShowServer.h"
#include "MacStatusItem.h"
#include "WindowWiring.h"
#include "ShortcutsWindow.h"
#include "RemoteConnectWindow.h"
#include "CleanFolderWindow.h"
#include "AutoEqWindow.h"

#if JUCE_MAC
 #include <mach/mach_init.h>
 #include <mach/task.h>
 #include <mach/task_info.h>
 #include <mach/mach_host.h>
 #include <sys/sysctl.h>
#endif

//==============================================================================
// Atalhos: definição, captura de tecla e lista personalizável.
enum ShortcutId
{
    scSaveProject = 1,
    scSaveProjectAs,
    scRecord,
    scPlayStop,
    scSplit,
    scCut,
    scCopy,
    scPaste,
    scUndo,
    scRedo,
    scGoStart,
    scPrevRegion,
    scNextRegion,
    scMinimizeTracks,
    scDelete,
    scNewTrack,        // nova faixa
    scDuplicate,       // duplicar seleção
    scFocusMixer,      // aba Mixer (F5)
    scFocusArrange,    // aba Gravação/arranjo (F6)
    scImportAudio,     // importar áudio
    scProjectInfo      // informações do projeto
};

//==============================================================================
// MouseListener recursivo p/ arrastar linhas da lista do Modo Show (modo Organizar).
// A ListBox entrega os eventos aos componentes internos das linhas; o listener
// registrado na própria lista (recursivo) recebe down/drag/up de toda a subárvore.
class ModoShowOrganizeListener : public juce::MouseListener
{
public:
    std::function<void (const juce::MouseEvent&)> onDown, onDrag, onUp;

    void mouseDown (const juce::MouseEvent& e) override { if (onDown) onDown (e); }
    void mouseDrag (const juce::MouseEvent& e) override { if (onDrag) onDrag (e); }
    void mouseUp (const juce::MouseEvent& e) override { if (onUp) onUp (e); }
};

// Seleção múltipla de Buses com acesso ao Modo Show; estilo `TrackIoDialogComponent` (lista IO + scroll).
class RemoteBusAccessDialogComponent final : public juce::Component
{
public:
    using Option = std::pair<int, juce::String>;

    class AccessListModel final : public juce::ListBoxModel
    {
    public:
        std::vector<Option> options;
        std::set<int> checked;
        juce::ListBox* owner = nullptr;

        int getNumRows() override { return (int) options.size(); }

        void paintListBoxItem (int row, juce::Graphics& g, int width, int height,
                               bool rowIsSelected) override
        {
            if (row < 0 || row >= (int) options.size()) return;

            if (rowIsSelected)
            {
                g.setColour (juce::Colour (0xff2d4150));
                g.fillRect (0, 0, width, height);
            }
            else if (row % 2 == 1)
            {
                g.setColour (juce::Colours::white.withAlpha (0.05f));
                g.fillRect (0, 0, width, height);
            }

            const bool marked = checked.find (options[(size_t) row].first) != checked.end();
            const int boxSize = 12;
            const int boxX = 8;
            const int boxY = (height - boxSize) / 2;

            g.setColour (juce::Colours::white.withAlpha (0.85f));
            g.drawRect (boxX, boxY, boxSize, boxSize, 1);

            if (marked)
            {
                g.setColour (juce::Colour (0xffffc540));
                g.fillRect (boxX + 2, boxY + 2, boxSize - 4, boxSize - 4);
            }

            g.setColour (juce::Colours::white);
            g.setFont (juce::Font (12.0f));
            g.drawText (options[(size_t) row].second,
                        boxX + boxSize + 8, 0, width - boxX - boxSize - 12, height,
                        juce::Justification::centredLeft, false);
        }

        void listBoxItemClicked (int row, const juce::MouseEvent&) override
        {
            if (row < 0 || row >= (int) options.size()) return;

            const int id = options[(size_t) row].first;
            if (checked.find (id) != checked.end()) checked.erase (id);
            else checked.insert (id);   // seleção ilimitada

            if (owner != nullptr) owner->repaint();
        }
    };

    AccessListModel model;
    juce::ListBox list;
    juce::TextButton selectAllButton, clearButton, okButton, cancelButton;
    std::function<void (const std::set<int>&)> onConfirmed;

    RemoteBusAccessDialogComponent (const std::set<int>& allowed,
                                    const std::vector<Option>& options)
    {
        model.options = options;
        model.checked = allowed;
        model.owner = &list;

        list.setModel (&model);
        list.setRowHeight (22);
        list.setMultipleSelectionEnabled (true);   // seleção múltipla sem limite
        list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        list.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
        list.setColour (juce::ListBox::textColourId, juce::Colours::white);
        list.setOutlineThickness (0);
        addAndMakeVisible (list);

        selectAllButton.setButtonText (juce::String::fromUTF8 ("Selecionar todos"));
        clearButton.setButtonText (juce::String::fromUTF8 ("Limpar"));
        okButton.setButtonText ("OK");
        cancelButton.setButtonText (juce::String::fromUTF8 ("Cancelar"));

        addAndMakeVisible (selectAllButton); addAndMakeVisible (clearButton);
        addAndMakeVisible (okButton);        addAndMakeVisible (cancelButton);

        selectAllButton.onClick = [this]
        {
            for (const auto& option : model.options) model.checked.insert (option.first);
            list.repaint();
        };
        clearButton.onClick = [this] { model.checked.clear(); list.repaint(); };
        okButton.onClick = [this]
        {
            if (onConfirmed) onConfirmed (model.checked);
            closeDialog();
        };
        cancelButton.onClick = [this] { closeDialog(); };

        // Janela só com lista + ações; altura calculada pelo número de Buses, sem área vazia.
        const int rowHeight = 22;
        const int numRows = juce::jmax (1, (int) options.size());
        const int contentHeight = 8 + numRows * rowHeight + 4 + 34 + 8;
        setSize (420, juce::jmax (120, contentHeight));
    }

    void closeDialog()
    {
        if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
        {
            window->setVisible (false);
            window->exitModalState (0);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        auto buttons = r.removeFromBottom (34);
        r.removeFromBottom (4);
        list.setBounds (r);

        const int w = juce::jmax (1, (buttons.getWidth() - 3 * 6) / 4);
        selectAllButton.setBounds (buttons.removeFromLeft (w)); buttons.removeFromLeft (6);
        clearButton.setBounds (buttons.removeFromLeft (w));     buttons.removeFromLeft (6);
        okButton.setBounds (buttons.removeFromLeft (w));        buttons.removeFromLeft (6);
        cancelButton.setBounds (buttons);
    }
};

// Modo Show: playlist de regiões (ordem ajustável), tocar ou gravar cada região.
class ModoShowComponent : public juce::Component, public juce::ListBoxModel
{
public:
    ~ModoShowComponent() override
    {
        if (onClose)
            onClose();
    }

    ModoShowComponent (ArrangeView& a,
                       std::function<void (double, double)> play,
                       std::function<void (double, double)> rec)
        : arrange (a), onPlay (std::move (play)), onRecord (std::move (rec))
    {
        addAndMakeVisible (list);
        list.setModel (this);
        list.setRowHeight (kRowHeight);
        list.setTooltip (TRANS ("Barra de espaço: tocar/parar a região selecionada"));
        list.addMouseListener (&organizeListener, true);
        organizeListener.onDown = [this] (const juce::MouseEvent& e) { organizeMouseDown (e); };
        organizeListener.onDrag = [this] (const juce::MouseEvent& e) { organizeMouseDrag (e); };
        organizeListener.onUp   = [this] (const juce::MouseEvent& e) { organizeMouseUp (e); };

        // Organizar (como no acesso remoto): liga o arrastar-e-soltar das linhas.
        addAndMakeVisible (organizeButton);
        organizeButton.setButtonText (TRANS ("Organizar"));
        organizeButton.setTooltip (TRANS ("Arraste as músicas para reordenar a lista"));
        organizeButton.setClickingTogglesState (true);
        organizeButton.onClick = [this] { setOrganizing (organizeButton.getToggleState()); };

        addAndMakeVisible (playButton); playButton.setButtonText (TRANS ("Tocar")); playButton.onClick = [this] { playSelected (false); };
        addAndMakeVisible (recButton); recButton.setButtonText (TRANS ("Gravar")); recButton.onClick = [this] { playSelected (true); };
        addAndMakeVisible (refreshButton); refreshButton.setButtonText (TRANS ("Atualizar")); refreshButton.onClick = [this] { rebuild (false); };   // Atualizar: relê sem gravar undo/dirty
        addAndMakeVisible (remoteButton); remoteButton.setButtonText ("QR Code"); remoteButton.onClick = [this] { if (onToggleRemote) onToggleRemote(); };

        // Botões NÃO pegam foco: assim a barra de espaço continua sendo
        // tocar/parar (e não "clica" no botão focado, ex.: Organizar).
        for (auto* b : { &organizeButton, &playButton, &recButton, &refreshButton, &remoteButton })
            b->setWantsKeyboardFocus (false);

        // Bloco /show + QR Code na paleta do app.
        for (auto* b : { &remoteButton, &remoteOnlyAllowedButton })
        {
            b->setColour (juce::TextButton::buttonColourId, juce::Colour (0xff1F242E));
            b->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff272E3B));
            b->setColour (juce::TextButton::textColourOffId, juce::Colour (0xffE6EDF3));
            b->setColour (juce::TextButton::textColourOnId, juce::Colour (0xff38BDF8));
        }
        addAndMakeVisible (remoteLabel); remoteLabel.setFont (juce::Font (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain)); remoteLabel.setColour (juce::Label::textColourId, juce::Colour (0xff38BDF8)); remoteLabel.setJustificationType (juce::Justification::centredLeft); remoteLabel.setMinimumHorizontalScale (0.6f);
        addAndMakeVisible (pauseAfterLabel); pauseAfterLabel.setText (juce::String::fromUTF8 ("Pausa após (s)"), juce::dontSendNotification); pauseAfterLabel.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.9f));
        addAndMakeVisible (pauseAfterEditor); pauseAfterEditor.setMultiLine (false); ; pauseAfterEditor.setJustification (juce::Justification::centred); pauseAfterEditor.setFont (juce::Font (14.0f));
        pauseAfterEditor.onTextChange = [this]
        {
            juce::String digits;
            for (int i = 0; i < pauseAfterEditor.getText().length() && digits.length() < 3; ++i)
                if (juce::CharacterFunctions::isDigit (pauseAfterEditor.getText()[i]))
                    digits += pauseAfterEditor.getText()[i];
            if (digits != pauseAfterEditor.getText()) pauseAfterEditor.setText (digits, false);
        };
        pauseAfterEditor.onReturnKey = [this] { applyPauseAfterEditor(); };
        pauseAfterEditor.onFocusLost = [this] { applyPauseAfterEditor(); };
        addAndMakeVisible (showTotalLabel); showTotalLabel.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.9f));

        // Próxima música e relógio do show (Restante / Show decorrido).
        nextSongLabel.setFont (juce::Font (15.0f, juce::Font::bold));
        nextSongLabel.setColour (juce::Label::textColourId, juce::Colour (0xff38BDF8));
        nextSongLabel.setJustificationType (juce::Justification::centredLeft);
        nextSongLabel.setMinimumHorizontalScale (0.7f);
        addAndMakeVisible (nextSongLabel);

        for (auto* l : { &clockRemainingLabel, &clockShowLabel })
        {
            l->setFont (juce::Font (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain));
            l->setColour (juce::Label::textColourId, juce::Colour (0xffFBBF24));
            l->setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (l);
        }

        clockRemainingLabel.setText (juce::String::fromUTF8 ("Restante --:--"), juce::dontSendNotification);
        clockShowLabel.setText (juce::String::fromUTF8 ("Show 00:00:00"), juce::dontSendNotification);

        resetClockButton.setButtonText (juce::String::fromUTF8 ("Zerar"));
        resetClockButton.setTooltip (juce::String::fromUTF8 ("Zera o cronômetro do show"));
        resetClockButton.onClick = [this] { if (onResetShowClock) onResetShowClock(); };
        addAndMakeVisible (resetClockButton);

        // Volumes rápidos: as mesmas trilhas do motor de áudio (Track::volumeDb).
        {
            const char* roleNames[] = { "Click", "Guia", "VS" };

            for (int i = 0; i < (int) quickControls.size(); ++i)
            {
                auto& q = quickControls[(size_t) i];

                q.name.setText (roleNames[i], juce::dontSendNotification);
                q.name.setFont (juce::Font (11.0f));
                q.name.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.85f));
                addAndMakeVisible (q.name);

                q.slider.setSliderStyle (juce::Slider::LinearHorizontal);
                q.slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                q.slider.setRange (-100.0, 12.0, 0.1);
                q.slider.setDoubleClickReturnValue (true, 0.0);
                q.slider.setPopupDisplayEnabled (true, false, nullptr);
                q.slider.setEnabled (false);
                q.slider.onValueChange = [this, i]
                {
                    if (updatingQuickControls) return;
                    if (onQuickVolume) onQuickVolume (i, quickControls[(size_t) i].slider.getValue());
                };
                addAndMakeVisible (q.slider);

                q.value.setFont (juce::Font (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::plain));
                q.value.setJustificationType (juce::Justification::centredRight);
                q.value.setColour (juce::Label::textColourId, juce::Colour (0xff94A3B8));
                q.value.setText ("-", juce::dontSendNotification);
                addAndMakeVisible (q.value);
            }
        }

        // Segurança: restringe Modo Show completo só para Buses marcados; In Ear permanece.
        addAndMakeVisible (remoteOnlyAllowedButton);
        remoteOnlyAllowedButton.setButtonText (juce::String::fromUTF8 ("Acesso ao Modo Show"));
        remoteOnlyAllowedButton.onClick = [this] { showRemoteAccessDialog(); };

        // Ação ao chegar ao fim da região (persistida no projeto).
        addAndMakeVisible (regionEndActionLabel);
        regionEndActionLabel.setText (juce::String::fromUTF8 ("Ao fim da região:"), juce::dontSendNotification);
        regionEndActionLabel.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.9f));
        addAndMakeVisible (regionEndActionBox);
        regionEndActionBox.addItem (TRANS ("Parar"), 1);
        regionEndActionBox.addItem (TRANS ("Loopar região"), 2);
        regionEndActionBox.addItem (TRANS ("Avançar para próxima região"), 3);
        regionEndActionBox.addItem (TRANS ("Tocar faixa e parar"), 4);
        regionEndActionBox.setSelectedId (1, juce::dontSendNotification);
        regionEndActionBox.onChange = [this]
        {
            if (onRegionEndActionChanged)
                onRegionEndActionChanged (regionEndActionBox.getSelectedId() - 1);   // 0=Parar 1=Loopar 2=Avançar 3=TocarFaixaParar
        };

        rebuild();

        if (getRegionEndAction)
            regionEndActionBox.setSelectedId (juce::jlimit (0, 3, getRegionEndAction()) + 1, juce::dontSendNotification);
    }

    void rebuild (bool emitOrderChangedAfter = true)
    {
        order.clear();
        const auto& project = arrange.project();
        const auto& regs = project.regions;

        // `Project::setlist` salva ids; `order` usa índices de `regions`.
        for (int id : project.setlist)
        {
            for (size_t i = 0; i < regs.size(); ++i)
            {
                if (regs[i].id == id)
                {
                    order.push_back ((int) i);
                    break;
                }
            }
        }

        // `order` contém somente regiões selecionadas. Projetos antigos com `setlist` vazia ficam vazios até marcar.
        list.updateContent();
        list.repaint();

        if (emitOrderChangedAfter)
            emitOrderChanged();
    }

    // ---- ListBoxModel ----
    int getNumRows() override
    {
        if (organizing) return (int) arrange.project().regions.size();
        return (int) order.size();
    }

    int regionIndexForRow (int rowNumber) const
    {
        if (rowNumber < 0) return -1;
        if (organizing) return rowNumber;
        if (rowNumber >= (int) order.size()) return -1;
        return order[(size_t) rowNumber];
    }

    void paintListBoxItem (int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override
    {
        if (rowNumber < 0 || rowNumber >= getNumRows()) return;

        const int regionIndex = regionIndexForRow (rowNumber);
        const auto& regs = arrange.project().regions;
        if (regionIndex < 0 || regionIndex >= (int) regs.size()) return;

        const auto& r = regs[(size_t) regionIndex];

        const bool isNow  = (regionIndex == nowPlayingRegion);
        const bool isNext = (! isNow && regionIndex == nextRegion);

        if (isNow)            g.fillAll (juce::Colour (0xff272E3B));   // verde: tocando/gravando agora
        else if (isNext)      g.fillAll (juce::Colour (0xff232A36));   // âmbar escuro: a seguir
        else if (rowIsSelected) g.fillAll (juce::Colour (0xff2d4150));
        else               g.fillAll ((rowNumber % 2 == 0) ? juce::Colour (0xff1f262b) : juce::Colour (0xff232b31));

        if (isNow || isNext)
        {
            g.setColour (isNow ? juce::Colour (0xff38BDF8) : juce::Colour (0xffFBBF24));
            g.fillRect (0, 0, 6, height);
        }

        const double totalSec = juce::jmax (0.0, r.endSec - r.startSec);
        const juce::String name = r.name.isNotEmpty() ? r.name : (juce::String::fromUTF8 ("Região ") + juce::String (regionIndex + 1));

        // Linha ÚNICA por música, 3 colunas: nº | nome | tempo.
        const int padL = ((isNow || isNext) ? 14 : 8);
        const bool inPlaylist = std::find (order.begin(), order.end(), regionIndex) != order.end();
        const int checkW = organizing ? 14 : 0;
        const int numX = padL + 12 + checkW;   // checkbox + pastilha + nº
        const int numW = 40;
        const int nameX = numX + numW + 10;
        const int timeW = 104;
        const int timeX = width - 12 - timeW;
        const int nameW = juce::jmax (10, timeX - 8 - nameX);

        // Linha sendo arrastada (modo Organizar): escurece p/ destacar o destino.
        if (dragFromRow == rowNumber)
        {
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.fillAll();
        }

        // Coluna 1: checkbox (Organizar=montar playlist) + número.
        if (organizing)
        {
            const int checkX = padL + 2;
            const int checkY = (height - 12) / 2;
            g.setColour (juce::Colours::white.withAlpha (0.85f));
            g.drawRect (checkX, checkY, 12, 12, 1);
            if (inPlaylist)
            {
                g.setColour (juce::Colour (0xffffc540));
                g.fillRect (checkX + 2, checkY + 2, 8, 8);
            }
        }

        const int playlistPos = inPlaylist ? (int) std::distance (order.begin(), std::find (order.begin(), order.end(), regionIndex)) : rowNumber;
        const int shownNumber = organizing && inPlaylist ? playlistPos + 1 : (organizing ? 0 : playlistPos + 1);
        g.setColour (isNow ? juce::Colour (0xff7ee2a3) : juce::Colours::white.withAlpha (0.75f));
        g.setFont (juce::Font (13.0f, juce::Font::bold));
        g.drawText ((shownNumber > 0 ? juce::String (shownNumber) : juce::String()) + ".",
                    numX, 0, numW, height, juce::Justification::centredRight, true);

        // Cor da região (pastilha antes do número).
        g.setColour (juce::Colour ((juce::uint32) r.colour).withAlpha (0.9f));
        g.fillRoundedRectangle (juce::Rectangle<float> ((float) (padL + checkW), (float) (height - 14) / 2.0f, 8.0f, 14.0f), 2.0f);

        // Coluna 2: nome (▶ agora / » a seguir) + BPM médio em fonte menor.
        juce::String title = name;
        if (isNow)       title = juce::String::fromUTF8 ("\u25b6 ") + title;
        else if (isNext) title = juce::String::fromUTF8 ("\u00bb ") + title;

        const juce::Font regionFont (16.0f, (isNow || isNext) ? juce::Font::bold : juce::Font::plain);
        const juce::Font bpmFont (juce::Font::getDefaultMonospacedFontName(), 8.0f, juce::Font::italic);
        const double avgBpm = arrange.project().averageBpmInRange (r.startSec, r.endSec, r.bpm);
        const juce::String bpmText = avgBpm > 0.0 ? juce::String (avgBpm, 2) + " BPM"
                                                  : juce::String();
        const int bpmW = bpmText.isNotEmpty()
                             ? (int) std::ceil (bpmFont.getStringWidth (bpmText)) + 2
                             : 0;
        const bool showBpm = bpmW > 0 && nameW > bpmW + 50;
        const int nameDrawW = showBpm ? juce::jmax (10, nameW - bpmW - 6) : nameW;

        g.setColour (isNow ? juce::Colour (0xff7ee2a3) : juce::Colours::white);
        g.setFont (regionFont);
        g.drawText (title, nameX, 0, nameDrawW, height, juce::Justification::centredLeft, true);

        if (showBpm)
        {
            g.setColour (juce::Colour (0xff7fd4e8));
            g.setFont (bpmFont);
            g.drawText (bpmText, nameX + nameW - bpmW, 0, bpmW, height,
                        juce::Justification::centredRight, true);
        }

        // Coluna 3: tempo total — ou o restante, se for a música atual.
        if (isNow && remainingSec >= 0.0)
        {
            g.setColour (juce::Colour (0xffffd27a));
            g.setFont (juce::Font (13.0f, juce::Font::bold));
            g.drawText (juce::String::fromUTF8 ("\u2212") + formatShowTime (remainingSec),
                        timeX, 0, timeW, height, juce::Justification::centredRight, true);
        }
        else
        {
            g.setColour (isNext ? juce::Colour (0xffffd27a) : juce::Colours::white.withAlpha (0.85f));
            g.setFont (juce::Font (13.0f));
            g.drawText (formatShowTime (totalSec),
                        timeX, 0, timeW, height, juce::Justification::centredRight, true);
        }

        // Modo Organizar: contorno pontilhado suave (como remoto) + linha de inserção.
        if (organizing)
        {
            g.setColour (juce::Colours::white.withAlpha (0.10f));
            g.drawRect (0, 0, width, height, 1);

            if (dragFromRow >= 0 && dragInsertIndex == rowNumber)
            {
                g.setColour (juce::Colour (0xff4aa3d8));
                g.fillRect (0, 0, width, 2);
            }
            else if (dragFromRow >= 0 && dragInsertIndex == rowNumber + 1)
            {
                g.setColour (juce::Colour (0xff4aa3d8));
                g.fillRect (0, height - 2, width, 2);
            }
        }
    }

    void listBoxItemClicked (int rowNumber, const juce::MouseEvent&) override
    {
        if (! organizing) return;
        toggleRegionPlaylist (regionIndexForRow (rowNumber));
        if (rowNumber >= 0 && rowNumber < getNumRows()) list.selectRow (rowNumber, false, juce::dontSendNotification);
        syncPauseAfterEditor();
    }

    void listBoxItemDoubleClicked (int rowNumber, const juce::MouseEvent&) override
    {
        if (organizing) return;   // arrastando p/ organizar: duplo clique não toca
        if (rowNumber < 0 || rowNumber >= (int) order.size()) return;
        list.selectRow (rowNumber, false, false);
        playSelected (false);
    }

    static juce::String formatShowTime (double totalSec)
    {
        totalSec = juce::jmax (0.0, totalSec);
        const int secs = (int) totalSec;
        const int ms = (int) juce::roundToInt ((totalSec - (double) secs) * 1000.0);
        return juce::String (secs / 60).paddedLeft ('0', 2) + ":"
             + juce::String (secs % 60).paddedLeft ('0', 2) + "."
             + juce::String (ms).paddedLeft ('0', 3);
    }

    // Chamado pelo timer principal (~5x/s): destaca a região atual e a próxima da fila.
    void refreshNowNext (int nowRegion, int nextReg, double remaining)
    {
        nowPlayingRegion = nowRegion;
        nextRegion = nextReg;
        remainingSec = remaining;
        list.repaint();

        const auto& regs = arrange.project().regions;

        auto nameOf = [&regs] (int idx)
        {
            if (idx < 0 || idx >= (int) regs.size()) return juce::String();

            const auto& r = regs[(size_t) idx];
            return r.name.isNotEmpty() ? r.name : (juce::String::fromUTF8 ("Região ") + juce::String (idx + 1));
        };

        // Próxima música do setlist (ou fim, quando a atual é a última).
        juce::String nextText;

        if (nowRegion >= 0 && nextReg < 0)
            nextText = juce::String::fromUTF8 ("Fim do setlist");
        else if (nextReg >= 0)
            nextText = juce::String::fromUTF8 ("A seguir: ") + nameOf (nextReg);
        else
            nextText = juce::String::fromUTF8 ("A seguir: -");

        if (nextSongLabel.getText() != nextText)
            nextSongLabel.setText (nextText, juce::dontSendNotification);

        // Tempo restante da música atual.
        const juce::String rem = remaining >= 0.0
                                     ? (juce::String::fromUTF8 ("Restante ") + formatShowTime (remaining))
                                     : juce::String::fromUTF8 ("Restante --:--");

        if (clockRemainingLabel.getText() != rem)
            clockRemainingLabel.setText (rem, juce::dontSendNotification);
    }

    static juce::String formatDbShort (double db)
    {
        if (db <= -89.9)
            return juce::String::fromUTF8 ("-\u221E");

        return juce::String (db, 1) + " dB";
    }

    // Cronômetro do show (hh:mm:ss): só atualiza o texto quando muda o segundo.
    void setShowClock (double elapsedSec)
    {
        const int s = juce::jmax (0, (int) elapsedSec);
        const juce::String t = juce::String::fromUTF8 ("Show ")
                             + juce::String (s / 3600).paddedLeft ('0', 2) + ":"
                             + juce::String ((s / 60) % 60).paddedLeft ('0', 2) + ":"
                             + juce::String (s % 60).paddedLeft ('0', 2);

        if (clockShowLabel.getText() != t)
            clockShowLabel.setText (t, juce::dontSendNotification);
    }

    // Valores atuais das três trilhas rápidas (nome vazio = não encontrada).
    void setQuickMix (const juce::String& clickName, double clickDb,
                      const juce::String& guiaName, double guiaDb,
                      const juce::String& vsName, double vsDb)
    {
        const juce::String names[] = { clickName, guiaName, vsName };
        const double dbs[] = { clickDb, guiaDb, vsDb };

        const juce::ScopedValueSetter<bool> guard (updatingQuickControls, true);

        for (int i = 0; i < (int) quickControls.size(); ++i)
        {
            auto& q = quickControls[(size_t) i];
            const bool found = names[i].isNotEmpty();

            q.slider.setEnabled (found);

            if (found)
                q.slider.setValue (dbs[i], juce::dontSendNotification);

            const juce::String text = found ? formatDbShort (dbs[i]) : juce::String ("-");

            if (q.value.getText() != text)
                q.value.setText (text, juce::dontSendNotification);

            q.slider.setTooltip (found ? (juce::String::fromUTF8 ("Faixa: ") + names[i])
                                      : juce::String::fromUTF8 ("Faixa não encontrada no projeto"));
        }
    }

    // ---- UI ----
    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        auto remoteRow = r.removeFromBottom (30);
        remoteButton.setBounds (remoteRow.removeFromRight (140));
        remoteRow.removeFromRight (6);
        remoteLabel.setBounds (remoteRow);

        auto remoteOnlyAllowedRow = r.removeFromBottom (24);
        remoteOnlyAllowedButton.setBounds (remoteOnlyAllowedRow);
        r.removeFromBottom (4);

        auto buttons = r.removeFromBottom (30);
        r.removeFromBottom (6);

        // Volumes rápidos: três colunas (rótulo | fader | dB).
        auto quickRow = r.removeFromBottom (26);
        r.removeFromBottom (4);

        {
            const int gap = 8;
            const int cellW = (quickRow.getWidth() - 2 * gap) / 3;

            for (int i = 0; i < (int) quickControls.size(); ++i)
            {
                auto cell = quickRow.removeFromLeft (cellW);

                if (i < (int) quickControls.size() - 1)
                    quickRow.removeFromLeft (gap);

                auto& q = quickControls[(size_t) i];
                q.name.setBounds (cell.removeFromLeft (juce::jmin (38, cell.getWidth() / 3)));
                q.value.setBounds (cell.removeFromRight (juce::jmin (52, cell.getWidth() / 2)));
                q.slider.setBounds (cell);
            }
        }

        // Relógio do show: Restante | Show | Zerar.
        auto clockRow = r.removeFromBottom (24);
        r.removeFromBottom (4);
        resetClockButton.setBounds (clockRow.removeFromRight (56));
        clockRow.removeFromRight (6);
        clockShowLabel.setBounds (clockRow.removeFromRight (110));
        clockRemainingLabel.setBounds (clockRow);

        // Próxima música.
        auto nextRow = r.removeFromBottom (22);
        r.removeFromBottom (4);
        nextSongLabel.setBounds (nextRow);

        auto actionRow = r.removeFromBottom (28);
        r.removeFromBottom (6);
        regionEndActionLabel.setBounds (actionRow.removeFromLeft (130));
        regionEndActionBox.setBounds (actionRow);
        list.setBounds (r);

        const int w = (buttons.getWidth() - 3 * 6) / 4;
        organizeButton.setBounds (buttons.removeFromLeft (w)); buttons.removeFromLeft (6);
        playButton.setBounds (buttons.removeFromLeft (w)); buttons.removeFromLeft (6);
        recButton.setBounds (buttons.removeFromLeft (w)); buttons.removeFromLeft (6);
        refreshButton.setBounds (buttons);
    }

    void visibilityChanged() override
    {
        juce::Component::visibilityChanged();

        if (isVisible())
            list.grabKeyboardFocus();   // espaço (tocar/parar) e setas atuam na lista
    }

    // Barra de espaço = tocar/parar (como na tela principal, mas aqui vale
    // p/ a região selecionada da lista). O evento sobe: lista → este componente.
    bool keyPressed (const juce::KeyPress& key) override
    {
        if (! key.isKeyCode (juce::KeyPress::spaceKey))
            return false;

        if (key.getModifiers().isCommandDown() || key.getModifiers().isAltDown()
            || key.getModifiers().isCtrlDown())
            return false;

        const auto nowMs = juce::Time::getMillisecondCounter();

        if (nowMs - lastSpaceToggleMs < 350)
            return true;   // auto-repeat ao segurar a tecla: ignora

        lastSpaceToggleMs = nowMs;

        if (isTransportActive && isTransportActive())
        {
            if (onStop) onStop();
            return true;
        }

        // Sem seleção: usa a música atual (se houver) ou a primeira da lista.
        int sel = list.getSelectedRow();

        if (sel < 0 || sel >= (int) order.size())
        {
            sel = 0;

            if (nowPlayingRegion >= 0)
                for (size_t i = 0; i < order.size(); ++i)
                    if (order[i] == nowPlayingRegion) { sel = (int) i; break; }

            if (! order.empty())
                list.selectRow (sel, false, false);
        }

        playSelected (false);
        return true;
    }

    //==== Modo Organizar: arrastar linhas (espelho do acesso remoto) ====
    void setOrganizing (bool on)
    {
        organizing = on;
        dragFromRow = -1;
        dragInsertIndex = -1;

        organizeButton.setToggleState (on, juce::dontSendNotification);
        organizeButton.setButtonText (on ? TRANS ("Organizar (ligado)") : TRANS ("Organizar"));
        list.setMouseCursor (on ? juce::MouseCursor (juce::MouseCursor::DraggingHandCursor)
                                : juce::MouseCursor (juce::MouseCursor::NormalCursor));
        list.repaint();
    }

    void moveRowTo (int from, int to)
    {
        const int n = (int) order.size();
        if (from < 0 || from >= n || n == 0) return;
        to = juce::jlimit (0, n - 1, to);
        if (from == to) return;

        const int value = order[(size_t) from];
        order.erase (order.begin() + from);
        order.insert (order.begin() + to, value);

        list.selectRow (to);
        list.scrollToEnsureRowIsOnscreen (to);
        list.updateContent();
        emitOrderChanged();
    }

    int insertionIndexAt (const juce::MouseEvent& e)
    {
        const auto pos = e.getEventRelativeTo (&list).position;
        const int x = juce::jlimit (0, juce::jmax (0, list.getWidth() - 1), (int) pos.x);
        const int y = juce::jlimit (0, juce::jmax (0, list.getHeight() - 1), (int) pos.y);
        return list.getInsertionIndexForPosition (x, y);
    }

    void organizeMouseDown (const juce::MouseEvent& e)
    {
        if (! organizing || ! e.mods.isLeftButtonDown() || order.empty())
            return;

        const int idx = insertionIndexAt (e);
        if (idx < 0) return;

        dragFromRow = juce::jlimit (0, (int) order.size() - 1, idx);
        dragInsertIndex = idx;
        list.repaint();
    }

    void organizeMouseDrag (const juce::MouseEvent& e)
    {
        if (! organizing || dragFromRow < 0)
            return;

        // Rolagem automática nas bordas ao arrastar além da lista.
        const auto pos = e.getEventRelativeTo (&list).position;
        const auto nowMs = juce::Time::getMillisecondCounter();

        if (nowMs - lastAutoScrollMs >= 90)
        {
            if (pos.y < 0.0f)
            {
                const int topRow = list.getRowContainingPosition (1, 0);

                if (topRow > 0)
                {
                    list.scrollToEnsureRowIsOnscreen (topRow - 1);
                    lastAutoScrollMs = nowMs;
                }
            }
            else if (pos.y >= (float) list.getHeight())
            {
                const int bottomRow = list.getRowContainingPosition (1, juce::jmax (0, list.getHeight() - 1));

                if (bottomRow >= 0 && bottomRow + 1 < (int) order.size())
                {
                    list.scrollToEnsureRowIsOnscreen (bottomRow + 1);
                    lastAutoScrollMs = nowMs;
                }
            }
        }

        const int idx = insertionIndexAt (e);

        if (idx >= 0 && idx != dragInsertIndex)
        {
            dragInsertIndex = idx;
            list.repaint();
        }
    }

    void organizeMouseUp (const juce::MouseEvent& e)
    {
        if (dragFromRow < 0)
            return;

        const int from = dragFromRow;
        int insert = dragInsertIndex;

        if (organizing)
        {
            const int idx = insertionIndexAt (e);
            if (idx >= 0) insert = idx;
        }

        dragFromRow = -1;
        dragInsertIndex = -1;

        if (! organizing || insert < 0)
        {
            list.repaint();
            return;
        }

        // Índice de inserção (0..n) → posição final (0..n-1).
        const int to = (insert > from) ? insert - 1 : insert;
        moveRowTo (from, to);
    }

    void playSelected (bool record)
    {
        // Anti duplo-clique acidental (Tocar/Gravar reiniciando a região).
        const auto nowMs = juce::Time::getMillisecondCounter();
        if (nowMs - lastPlayClickTime < 350) return;
        lastPlayClickTime = nowMs;

        // Reclique = PARAR: com algo tocando/gravando, Tocar ou Gravar param
        // (mesmo comportamento do espaço e da página remota), em vez de
        // reiniciar a região do zero.
        if (isTransportActive && isTransportActive())
        {
            if (onStop) onStop();
            return;
        }

        const int sel = list.getSelectedRow();
        if (sel < 0 || sel >= (int) order.size()) return;

        const int regionIndex = order[(size_t) sel];
        const auto& regs = arrange.project().regions;
        if (regionIndex < 0 || regionIndex >= (int) regs.size()) return;

        const auto& r = regs[(size_t) regionIndex];

        if (record) { if (onRecord) onRecord (r.startSec, r.endSec); }
        else        { if (onPlay)   onPlay (r.startSec, r.endSec); }
    }

public:
    // Altura de cada linha da lista + altura fixa do restante do diálogo
    // (mantida em sincronia com resized(): 16 padding + 44 remoto + 34 botões
    // + 6 + 28 ação + 6). Usadas p/ a janela adaptativa ao nº de regiões.
    static constexpr int kRowHeight = 48;   // linha alta: leitura e toque em palco
    static constexpr int kChromeHeight = 244;   // inclui abertura de permissões por Bus

    ArrangeView& arrange;
    std::function<void (double, double)> onPlay, onRecord;
    std::function<void()> onStop;                               // espaço: parar
    std::function<void()> onClose;                              // fechar Modo Show = derruba acesso remoto
    std::function<bool()> isTransportActive;                    // tocando/gravando/sequência?
    juce::ListBox list;
    juce::TextButton organizeButton, playButton, recButton, refreshButton, remoteButton;
    juce::Label remoteLabel;
    juce::Label nextSongLabel, clockRemainingLabel, clockShowLabel;
    juce::TextButton resetClockButton;

    // Volumes rápidos de palco: Click, Guia e VS (trilhas do projeto aberto).
    struct QuickControl
    {
        juce::Label name, value;
        juce::Slider slider;
    };

    std::array<QuickControl, 3> quickControls;
    bool updatingQuickControls = false;
    std::function<void (int role, double db)> onQuickVolume;
    std::function<void()> onResetShowClock;

    juce::Label pauseAfterLabel, showTotalLabel;
    juce::TextEditor pauseAfterEditor;
    juce::TextButton remoteOnlyAllowedButton;
    std::vector<std::pair<int, juce::String>> remoteBusOptions;
    juce::Label regionEndActionLabel;
    juce::ComboBox regionEndActionBox;
    std::vector<int> order;   // playlist order (índices nas regiões); reordenável
    std::function<void()> onToggleRemote;
    std::function<void (const std::vector<int>&)> onOrderChanged;

    std::function<bool()> getRemoteShowOnlyAllowedBuses;
    std::function<void (bool)> setRemoteShowOnlyAllowedBuses;
    std::function<std::set<int>()> getRemoteShowAllowedBusIds;
    std::function<void (const std::set<int>&)> setRemoteShowAllowedBusIds;
    std::function<int()> getRegionEndAction;                    // 0=Parar 1=Loopar 2=Avançar
    std::function<void (int)> onRegionEndActionChanged;
    int nowPlayingRegion = -1;   // índice em regions (via refreshNowNext)
    int nextRegion = -1;
    double remainingSec = -1.0;
    juce::uint32 lastPlayClickTime = 0;
    juce::uint32 lastSpaceToggleMs = 0;
    juce::uint32 lastAutoScrollMs = 0;
    bool organizing = false;
    int dragFromRow = -1;
    int dragInsertIndex = -1;
    ModoShowOrganizeListener organizeListener;

    const std::vector<int>& getOrder() const { return order; }

    void setOrder (const std::vector<int>& newOrder)
    {
        order = newOrder;
        list.updateContent();
        list.repaint();
        emitOrderChanged();
    }

    void setRemoteStatus (const juce::String& text)
    {
        remoteLabel.setText (text, juce::dontSendNotification);
    }

    void syncRemoteAccessList()
    {
        remoteOnlyAllowedButton.repaint();   // permissão vive no dialog/projeto
    }

    void setRemoteBusOptions (const std::vector<std::pair<int, juce::String>>& options)
    {
        remoteBusOptions = options;
        syncRemoteAccessList();
    }

    void showRemoteAccessDialog()
    {
        auto* content = new RemoteBusAccessDialogComponent (
            getRemoteShowAllowedBusIds ? getRemoteShowAllowedBusIds() : std::set<int>{},
            remoteBusOptions);

        content->onConfirmed = [this] (const std::set<int>& allowed)
        {
            if (setRemoteShowOnlyAllowedBuses) setRemoteShowOnlyAllowedBuses (! allowed.empty());
            if (setRemoteShowAllowedBusIds) setRemoteShowAllowedBusIds (allowed);
            syncRemoteAccessList();
        };

        juce::DialogWindow::LaunchOptions opts;
        opts.dialogTitle = juce::String::fromUTF8 ("Acesso ao Modo Show");
        opts.content.setOwned (content);
        opts.componentToCentreAround = this;
        opts.dialogBackgroundColour = juce::Colour (0xff2a343a);
        opts.escapeKeyTriggersCloseButton = true;
        opts.useNativeTitleBar = false;
        opts.resizable = true;
        if (auto* window = opts.launchAsync())
            window->setVisible (true);
    }

    void applyPauseAfterEditor()
    {
        int pauseSec = 0;
        const auto t = pauseAfterEditor.getText().trim();
        if (t.isNotEmpty())
            pauseSec = juce::jlimit (0, 999, t.getIntValue());

        pauseAfterEditor.setText (juce::String (pauseSec), false);

        const int row = list.getSelectedRow();
        const int regionIndex = regionIndexForRow (row);
        auto& proj = arrange.project();
        if (regionIndex < 0 || regionIndex >= (int) proj.regions.size()) return;

        auto& region = proj.regions[(size_t) regionIndex];
        if (region.pauseAfterSec == pauseSec) return;
        region.pauseAfterSec = pauseSec;
        projectNeedsRepaintHack();
        arrange.repaint();
        list.repaint();
        if (onOrderChanged) onOrderChanged (order); // persiste no projeto
    }

    void toggleRegionPlaylist (int regionIndex)
    {
        auto& proj = arrange.project();
        const auto& regs = proj.regions;
        if (regionIndex < 0 || regionIndex >= (int) regs.size()) return;

        auto it = std::find (order.begin(), order.end(), regionIndex);
        if (it != order.end())
            order.erase (it);
        else
        {
            order.push_back (regionIndex);
            std::sort (order.begin(), order.end());
            order.erase (std::unique (order.begin(), order.end()), order.end());
        }

        proj.setlist.clear();
        for (int idx : order)
        {
            if (idx >= 0 && idx < (int) regs.size())
                proj.setlist.push_back (regs[(size_t) idx].id);
        }

        list.updateContent();
        list.repaint();
        arrange.repaint();
        emitOrderChanged();
    }

    void syncPauseAfterEditor()
    {
        const int row = list.getSelectedRow();
        const int regionIndex = regionIndexForRow (row);
        const auto& proj = arrange.project();
        int pauseSec = 0;
        if (regionIndex >= 0 && regionIndex < (int) proj.regions.size())
            pauseSec = juce::jlimit (0, 999, proj.regions[(size_t) regionIndex].pauseAfterSec);
        if (pauseAfterEditor.getText().trim() != juce::String (pauseSec))
            pauseAfterEditor.setText (juce::String (pauseSec), false);
    }

    void projectNeedsRepaintHack() {}


private:

    void emitOrderChanged()
    {
        if (onOrderChanged)
            onOrderChanged (order);
    }
};

//==============================================================================
// Seleção múltipla de regiões p/ exportar stems: um checkbox por região
// (ordem da timeline, todas marcadas por padrão).
struct RegionSelectComponent : public juce::Component
{
    juce::Viewport viewport;
    juce::Component content;
    juce::TextButton markAllButton { "Marcar todas" };
    juce::TextButton unmarkAllButton { "Desmarcar todas" };

    struct Item { int regionId = 0; juce::ToggleButton* toggle = nullptr; };
    std::vector<Item> items;

    std::function<void()> onSelectionChanged;

    RegionSelectComponent (const std::vector<Project::Region>& regions)
    {
        addAndMakeVisible (viewport);
        viewport.setViewedComponent (&content, false);

        int y = 0;

        for (size_t i = 0; i < regions.size(); ++i)
        {
            const auto& r = regions[i];
            const int dur = juce::jmax (0, (int) juce::roundToInt (r.endSec - r.startSec));
            const juce::String label = juce::String ((int) i + 1).paddedLeft ('0', 2) + "  "
                                       + (r.name.trim().isEmpty() ? juce::String::fromUTF8 ("Região") : r.name.trim())
                                       + "   " + juce::String (dur / 60) + ":"
                                       + juce::String (dur % 60).paddedLeft ('0', 2);

            auto* t = new juce::ToggleButton (label);
            t->setToggleState (true, juce::dontSendNotification);
            t->setTooltip (r.name);
            t->onClick = [this] { if (onSelectionChanged) onSelectionChanged(); };
            content.addAndMakeVisible (t);
            t->setBounds (8, y, 384, 24);
            items.push_back ({ r.id, t });
            y += 26;
        }

        content.setSize (396, juce::jmax (26, y));

        markAllButton.onClick = [this] { setAll (true); };
        unmarkAllButton.onClick = [this] { setAll (false); };
        addAndMakeVisible (markAllButton);
        addAndMakeVisible (unmarkAllButton);

        const int viewH = juce::jmin (320, juce::jmax (80, y));
        setSize (412, viewH + 48);
    }

    void resized() override
    {
        viewport.setBounds (8, 4, getWidth() - 16, getHeight() - 48);
        markAllButton.setBounds (8, getHeight() - 38, 130, 28);
        unmarkAllButton.setBounds (146, getHeight() - 38, 150, 28);
    }

    void setAll (bool v)
    {
        for (auto& it : items)
            it.toggle->setToggleState (v, juce::dontSendNotification);

        if (onSelectionChanged)
            onSelectionChanged();
    }

    int selectedCount() const
    {
        int n = 0;

        for (auto& it : items)
            if (it.toggle->getToggleState())
                ++n;

        return n;
    }

    std::vector<int> selectedRegionIds() const
    {
        std::vector<int> ids;

        for (auto& it : items)
            if (it.toggle->getToggleState())
                ids.push_back (it.regionId);

        return ids;
    }
};

//==============================================================================
// Título grande: região; subtítulo menor: projeto. Fica no espaço liberado
// por `processPluginsToggle`, acima dos controles do metrônomo.
class MarqueeRegionNameComponent : public juce::Component, public juce::Timer, public juce::SettableTooltipClient
{
public:
    MarqueeRegionNameComponent()
    {
        startTimerHz (30);
    }

    void setText (const juce::String& textIn)
    {
        const juce::String shown = textIn.isNotEmpty() ? textIn : juce::String::fromUTF8 ("Sem região");
        if (shownRegion == shown)
            return;
        shownRegion = shown;
        scrollOffset = 0.0f;
        setTooltip (shown);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        if (r.isEmpty()) return;

        const auto rf = r.toFloat();
        // Letreiro luminoso dentro do campo `* região *`.
        g.setColour (juce::Colours::white.withAlpha (0.055f));
        g.fillRoundedRectangle (rf, 4.0f);
        g.setColour (juce::Colours::white.withAlpha (0.18f));
        g.drawRoundedRectangle (rf.reduced (1.0f), 4.0f, 1.0f);

        const auto font = regionNameFont();
        const float textW = font.getStringWidthFloat (shownRegion);
        const int innerW = juce::jmax (1, r.getWidth() - 8);
        const bool needsScroll = textW > (float) innerW;
        const juce::String spacer = "   ";
        const juce::String display = needsScroll ? shownRegion + spacer + shownRegion : shownRegion;

        auto textArea = r.reduced (4, 0);
        g.reduceClipRegion (textArea);
        g.setFont (font);

        if (! needsScroll)
        {
            // Nome completo, sempre centralizado horizontal e verticalmente.
            g.setColour (juce::Colours::white.withAlpha (0.45f));
            g.drawText (shownRegion, textArea.translated (1, 1), juce::Justification::centred, false);
            g.setColour (juce::Colours::white);
            g.drawText (shownRegion, textArea, juce::Justification::centred, false);
            scrollOffset = 0.0f;
            return;
        }

        // Nome longo: letreiro horizontal rolante, centralizado verticalmente.
        const float drawY = (float) r.getHeight() * 0.5f + font.getAscent() - font.getHeight() * 0.5f;
        const int drawX = juce::roundToInt (4.0f - scrollOffset);
        const int roundedDrawY = juce::roundToInt (drawY);

        // Claridade + sombra suave, sem truncar o nome.
        g.setColour (juce::Colours::white.withAlpha (0.45f));
        g.drawSingleLineText (display, drawX + 1, roundedDrawY + 1);
        g.setColour (juce::Colours::white);
        g.drawSingleLineText (display, drawX, roundedDrawY);
    }

    void resized() override { repaint(); }

private:
    juce::Font regionNameFont() const
    {
        const float h = getHeight() > 1 ? (float) getHeight() : 18.0f;
        return juce::Font (h, juce::Font::bold);   // usa toda a altura da caixa; sem limite de 28 px
    }

    bool needsScroll() const
    {
        if (getWidth() <= 8) return false;
        const auto font = regionNameFont();
        return font.getStringWidthFloat (shownRegion) > (float) juce::jmax (1, getWidth() - 8);
    }

    void timerCallback() override
    {
        if (! needsScroll())
        {
            if (scrollOffset != 0.0f)
            {
                scrollOffset = 0.0f;
                repaint();
            }
            return;
        }

        const auto font = regionNameFont();
        const float oneCycle = font.getStringWidthFloat (shownRegion + "   ");
        scrollOffset += 1.4f;   // letreiro rolante ~42 px/s
        if (scrollOffset >= oneCycle)
            scrollOffset -= oneCycle;
        repaint();
    }

    juce::String shownRegion;
    float scrollOffset = 0.0f;
};

//==============================================================================
// Chip compacto com ícone vetorial + texto opcional; verde conectado, vermelho off.
class StatusChipComponent : public juce::Component, public juce::SettableTooltipClient
{
public:
    enum class Icon { Usb, Wifi };

    void setIcon (Icon iconIn) { icon = iconIn; repaint(); }
    void setConnected (bool connectedIn) { connected = connectedIn; repaint(); }
    void setText (const juce::String& textIn) { text = textIn; repaint(); }
    bool isConnected() const { return connected; }

    std::function<void()> onChipClick;   // clique abre o menu de consoles

    void mouseUp (const juce::MouseEvent&) override
    {
        if (onChipClick)
            onChipClick();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        if (r.getWidth() < 8.0f || r.getHeight() < 8.0f) return;

        const juce::Colour bg = connected ? juce::Colour (0xff1f6b4f) : juce::Colour (0xff7a3128);
        g.setColour (bg);
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (juce::Colours::white.withAlpha (0.88f));

        const float iconSize = juce::jmin (16.0f, r.getHeight() - 8.0f);   // tamanho original
        const float ix = r.getX() + 8.0f + iconSize * 0.5f;
        const float iy = r.getY() + r.getHeight() * 0.5f;

        if (icon == Icon::Usb) paintUsbIcon (g, ix, iy, iconSize);
        else paintWifiIcon (g, ix, iy, iconSize);

        const float textX = ix + iconSize * 0.5f + 7.0f;
        const float availW = juce::jmax (0.0f, r.getRight() - textX - 8.0f);
        if (! text.isEmpty() && availW > 8.0f)
        {
            g.setColour (juce::Colours::white);
            g.setFont (juce::Font (12.0f, juce::Font::bold));
            g.drawText (text,
                        juce::Rectangle<float> (textX, r.getY(), availW, r.getHeight()).toNearestInt(),
                        juce::Justification::centredLeft, true);
        }
    }

private:
    static void paintUsbIcon (juce::Graphics& g, float cx, float cy, float size)
    {
        const float u = size / 18.0f;
        const float topY = cy - 6.5f * u;
        const float botY = cy + 6.5f * u;
        const juce::Colour c = juce::Colours::white;

        g.setColour (c);
        g.drawLine (cx, topY + 4.0f * u, cx, botY - 3.0f * u, 1.4f * u); // shaft
        g.fillEllipse (cx - 1.7f * u, topY, 3.4f * u, 3.4f * u);         // top

        // upper left connector
        g.drawLine (cx, topY + 5.0f * u, cx - 4.0f * u, topY + 6.5f * u, 1.2f * u);
        g.drawLine (cx - 4.0f * u, topY + 4.2f * u, cx - 4.0f * u, topY + 7.2f * u, 1.1f * u);
        g.drawLine (cx - 4.0f * u, topY + 4.2f * u, cx - 4.0f * u, topY + 7.2f * u, 1.1f * u);
        g.fillRect (cx - 5.5f * u, topY + 3.4f * u, 3.0f * u, 3.0f * u);

        // lower right connector + triangle
        g.drawLine (cx, botY - 4.0f * u, cx + 4.0f * u, botY - 5.2f * u, 1.2f * u);
        juce::Path tri;
        tri.addTriangle (cx + 3.0f * u, botY - 6.0f * u,
                         cx + 6.0f * u, botY - 4.2f * u,
                         cx + 3.0f * u, botY - 2.5f * u);
        g.fillPath (tri);

        // bottom stop
        g.drawLine (cx - 2.0f * u, botY, cx + 2.0f * u, botY, 1.5f * u);
    }

    static void paintWifiIcon (juce::Graphics& g, float cx, float cy, float size)
    {
        const float baseY = cy + size * 0.28f;
        const juce::Colour c = juce::Colours::white;
        g.setColour (c);

        for (int i = 1; i <= 3; ++i)
        {
            const float r = size * 0.16f * (float) i;
            juce::Path arc;
            arc.startNewSubPath (cx - r * 0.75f, baseY - r * 0.10f);
            arc.quadraticTo (cx, baseY - r * 1.25f, cx + r * 0.75f, baseY - r * 0.10f);
            g.strokePath (arc, juce::PathStrokeType (1.3f));
        }

        g.fillEllipse (cx - 1.4f, baseY - 1.4f, 2.8f, 2.8f);
    }

    Icon icon = Icon::Usb;
    bool connected = false;
    juce::String text;
};

//==============================================================================
// Diálogo para mostrar lista de plugins agrupados por fabricante
class PluginListDialogComponent : public juce::Component
{
public:
    PluginListDialogComponent (const juce::Array<juce::PluginDescription>& types,
                                const std::map<juce::String, std::vector<int>>& byMaker,
                                std::function<void (const juce::String&)> onSelect,
                                juce::StringArray* favouritesIn = nullptr,
                                std::function<void()> onFavouritesChangedIn = {})
        : allTypes (types), manufacturers (byMaker), onSelectCallback (std::move (onSelect)),
          favourites (favouritesIn), onFavouritesChanged (std::move (onFavouritesChangedIn))
    {
        setSize (700, 550);

        // Toolbar com filtro
        searchBox.setTextToShowWhenEmpty (TRANS ("Filtrar por nome..."), juce::Colours::grey);
        searchBox.onTextChange = [this] { filterList(); };
        addAndMakeVisible (searchBox);

        filterMakerBox.addItem (TRANS ("(Todos os fabricantes)"), 1);
        int makerId = 2;
        for (const auto& [maker, _] : manufacturers)
            filterMakerBox.addItem (maker, makerId++);
        filterMakerBox.setSelectedId (1);
        filterMakerBox.onChange = [this] { filterList(); };
        addAndMakeVisible (filterMakerBox);

        onlyFavToggle.setButtonText (TRANS ("Só favoritos"));
        onlyFavToggle.onClick = [this] { filterList(); };
        addAndMakeVisible (onlyFavToggle);

        favToggle.setButtonText (juce::String::fromUTF8 ("★ Favoritar/desfavoritar"));
        favToggle.onClick = [this]
        {
            if (favourites == nullptr)
                return;

            auto* pi = dynamic_cast<PluginItem*> (tree.getSelectedItem (0));

            if (pi == nullptr)
                return;

            const auto id = pi->pluginDesc.createIdentifierString();

            if (favourites->contains (id))
                favourites->removeString (id);
            else
                favourites->add (id);

            if (onFavouritesChanged)
                onFavouritesChanged();

            filterList();
        };
        addAndMakeVisible (favToggle);

        // TreeView para mostrar plugins agrupados
        tree.setRootItem (new ManufacturerTreeItem (manufacturers, allTypes, {}, {}, {}, favourites, false));
        tree.setRootItemVisible (false);
        tree.setMultiSelectEnabled (false);
        tree.setColour (juce::TreeView::backgroundColourId, juce::Colour (0xff2d353f));
        addAndMakeVisible (tree);

        // Botão fechar
        closeButton.setButtonText (TRANS ("Fechar"));
        closeButton.onClick = [this]
        {
            if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
                dw->exitModalState (0);
        };
        addAndMakeVisible (closeButton);
    }

    ~PluginListDialogComponent() override
    {
        tree.deleteRootItem();
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10);
        auto top = r.removeFromTop (30);
        searchBox.setBounds (top.removeFromLeft (220));
        top.removeFromLeft (8);
        filterMakerBox.setBounds (top.removeFromLeft (170));
        top.removeFromLeft (8);
        onlyFavToggle.setBounds (top.removeFromLeft (110));
        top.removeFromLeft (8);
        favToggle.setBounds (top.removeFromLeft (170));
        r.removeFromTop (8);

        auto bottom = r.removeFromBottom (36);
        closeButton.setBounds (bottom.removeFromRight (100));
        tree.setBounds (r);
    }

private:
    // Dados próprios (cópias) para evitar problemas de lifetime
    juce::Array<juce::PluginDescription> allTypes;
    std::map<juce::String, std::vector<int>> manufacturers;
    std::function<void (const juce::String&)> onSelectCallback;
    juce::StringArray* favourites = nullptr;          // lista viva (MainComponent)
    std::function<void()> onFavouritesChanged;         // persiste ao alternar

    juce::TextEditor searchBox;
    juce::ComboBox filterMakerBox;
    juce::ToggleButton onlyFavToggle;
    juce::TextButton favToggle;
    juce::TreeView tree;
    juce::TextButton closeButton;

    void filterList()
    {
        const juce::String searchText = searchBox.getText().toLowerCase();
        const juce::String selectedMaker = filterMakerBox.getText();

        tree.deleteRootItem();
        tree.setRootItem (new ManufacturerTreeItem (manufacturers, allTypes, searchText,
                                                     selectedMaker == TRANS ("(Todos os fabricantes)") ? juce::String() : selectedMaker,
                                                     onSelectCallback, favourites,
                                                     onlyFavToggle.getToggleState()));
    }

    // Item de fabricante no tree
    struct ManufacturerTreeItem : public juce::TreeViewItem
    {
        ManufacturerTreeItem (const std::map<juce::String, std::vector<int>>& byMaker,
                              const juce::Array<juce::PluginDescription>& types,
                              const juce::String& filter = {},
                              const juce::String& makerFilter = {},
                              std::function<void (const juce::String&)> cb = {},
                              const juce::StringArray* favouritesIn = nullptr,
                              bool onlyFavouritesIn = false)
            : filterText (filter), makerFilterText (makerFilter), onSelectCallback (std::move (cb)),
              favourites (favouritesIn), onlyFavourites (onlyFavouritesIn)
        {
            for (const auto& [maker, indices] : byMaker)
            {
                if (! makerFilterText.isEmpty() && maker != makerFilterText)
                    continue;

                std::vector<int> filteredIndices;
                for (int idx : indices)
                {
                    if (onlyFavourites && favourites != nullptr
                        && ! favourites->contains (types[idx].createIdentifierString()))
                        continue;

                    if (filterText.isEmpty() ||
                        types[idx].name.toLowerCase().contains (filterText) ||
                        types[idx].pluginFormatName.toLowerCase().contains (filterText))
                    {
                        filteredIndices.push_back (idx);
                    }
                }

                if (! filteredIndices.empty())
                    addSubItem (new MakerItem (maker, filteredIndices, types, onSelectCallback, favourites));
            }
        }

        bool mightContainSubItems() override { return true; }
        juce::String getUniqueName() const override { return "root"; }

        juce::String filterText, makerFilterText;
        std::function<void (const juce::String&)> onSelectCallback;
        const juce::StringArray* favourites = nullptr;
        bool onlyFavourites = false;
    };

    struct MakerItem : public juce::TreeViewItem
    {
        MakerItem (const juce::String& maker, const std::vector<int>& indices,
                   const juce::Array<juce::PluginDescription>& types,
                   std::function<void (const juce::String&)> cb,
                   const juce::StringArray* favouritesIn = nullptr)
            : makerName (maker), pluginIndices (indices), allTypes (types),
              onSelectCallback (std::move (cb)), favourites (favouritesIn) {}

        bool mightContainSubItems() override { return true; }
        juce::String getUniqueName() const override { return "maker_" + makerName; }

        void paintItem (juce::Graphics& g, int width, int height) override
        {
            if (isSelected())
                g.fillAll (juce::Colour (0xff3d4f58));

            g.setColour (juce::Colours::white);
            g.setFont (juce::Font (13.0f, juce::Font::bold));
            g.drawText (makerName + "  (" + juce::String (pluginIndices.size()) + ")",
                        8, 0, width - 16, height, juce::Justification::centredLeft);
        }

        void itemOpennessChanged (bool isNowOpen) override
        {
            if (isNowOpen && getNumSubItems() == 0)
            {
                clearSubItems();
                for (int idx : pluginIndices)
                    addSubItem (new PluginItem (allTypes[idx], onSelectCallback, favourites));
            }
        }

        juce::String makerName;
        std::vector<int> pluginIndices;
        const juce::Array<juce::PluginDescription>& allTypes;
        std::function<void (const juce::String&)> onSelectCallback;
        const juce::StringArray* favourites = nullptr;
    };

    struct PluginItem : public juce::TreeViewItem
    {
        PluginItem (const juce::PluginDescription& desc, std::function<void (const juce::String&)> cb,
                    const juce::StringArray* favouritesIn = nullptr)
            : pluginDesc (desc), onSelectCallback (std::move (cb)), favourites (favouritesIn) {}

        bool mightContainSubItems() override { return false; }
        juce::String getUniqueName() const override { return "plugin_" + pluginDesc.createIdentifierString(); }

        void paintItem (juce::Graphics& g, int width, int height) override
        {
            if (isSelected())
                g.fillAll (juce::Colour (0xff3d4f58));

            g.setColour (juce::Colours::white);
            g.setFont (juce::Font (12.0f));

            const bool fav = favourites != nullptr
                             && favourites->contains (pluginDesc.createIdentifierString());
            const juce::String prefix = fav ? juce::String::fromUTF8 ("★ ") : juce::String();
            g.drawText (prefix + pluginDesc.name + "  [" + pluginDesc.pluginFormatName + "]  v" + pluginDesc.version,
                        24, 0, width - 32, height, juce::Justification::centredLeft);
        }

        void itemClicked (const juce::MouseEvent& e) override
        {
            if (e.getNumberOfClicks() >= 2 && onSelectCallback)
                onSelectCallback (pluginDesc.name);
        }

        juce::PluginDescription pluginDesc;
        std::function<void (const juce::String&)> onSelectCallback;
        const juce::StringArray* favourites = nullptr;
    };
};

//==============================================================================
// Roteamento MIDI por faixa: para onde sai / de onde vem / canal / thru.
class MidiRoutingComponent : public juce::Component
{
public:
    MidiRoutingComponent (Session& s, Player& p, int trackIndexIn,
                         std::function<void()> onBeforeChangeIn, std::function<void()> onChangedIn,
                         std::function<void (int type, int data1, int data2)> onAddMidiCommandIn,
                         std::function<void()> onEditMidiEventsIn,
                         std::function<void()> onRescanMidiIn)
        : session (s), player (p), trackIndex (trackIndexIn),
          onBeforeChange (std::move (onBeforeChangeIn)), onChanged (std::move (onChangedIn)),
          onAddMidiCommand (std::move (onAddMidiCommandIn)), onEditMidiEvents (std::move (onEditMidiEventsIn)),
          onRescanMidi (std::move (onRescanMidiIn))
    {
        if (trackIndex < 0 || trackIndex >= (int) session.trackDefs.size())
            return;

        title.setText (juce::String::fromUTF8 ("Faixa MIDI — saída e entrada"), juce::dontSendNotification);
        title.setFont (juce::Font (15.0f, juce::Font::bold));
        addAndMakeVisible (title);

        outputLabel.setText (juce::String::fromUTF8 ("Enviar para (MIDI Output)"), juce::dontSendNotification);
        channelLabel.setText (juce::String::fromUTF8 ("Canal MIDI de saída"), juce::dontSendNotification);
        inputLabel.setText (juce::String::fromUTF8 ("Receber de (MIDI Input)"), juce::dontSendNotification);
        inputChannelLabel.setText (juce::String::fromUTF8 ("Canal de entrada"), juce::dontSendNotification);

        for (auto* l : { &outputLabel, &channelLabel, &inputLabel, &inputChannelLabel })
            addAndMakeVisible (l);

        outputBox.onChange = [this] { save(); };
        channelBox.onChange = [this] { save(); };
        inputBox.onChange = [this] { save(); };
        inputChannelBox.onChange = [this] { save(); };
        thruToggle.onClick = [this] { save(); };

        addAndMakeVisible (outputBox);
        addAndMakeVisible (channelBox);
        addAndMakeVisible (inputBox);
        addAndMakeVisible (inputChannelBox);
        addAndMakeVisible (thruToggle);

        for (int ch = 1; ch <= 16; ++ch)
            channelBox.addItem (juce::String (ch), ch);

        inputChannelBox.addItem (juce::String::fromUTF8 ("Todos"), 1);
        for (int ch = 1; ch <= 16; ++ch)
            inputChannelBox.addItem (juce::String (ch), ch + 1);

        thruToggle.setButtonText (juce::String::fromUTF8 ("MIDI Thru: encaminhar entrada para a saída desta faixa"));
        midiClockToggle.setButtonText (juce::String::fromUTF8 ("MIDI Clock + Start/Stop + Song Position para outputs MIDI"));
        midiClockToggle.setToggleState (player.isMidiClockEnabled(), juce::dontSendNotification);
        midiClockToggle.onClick = [this]
        {
            player.setMidiClockEnabled (midiClockToggle.getToggleState());
        };
        addAndMakeVisible (midiClockToggle);
        addCommandButton.setButtonText (juce::String::fromUTF8 ("Adicionar comando no playhead..."));
        addCommandButton.onClick = [this] { showAddMidiCommand(); };
        eventsButton.setButtonText (juce::String::fromUTF8 ("Editar eventos MIDI..."));
        eventsButton.onClick = [this] { if (onEditMidiEvents) onEditMidiEvents(); };
        testButton.setButtonText (juce::String::fromUTF8 ("Testar saída"));
        testButton.onClick = [this]
        {
            if (trackIndex < 0 || trackIndex >= (int) session.trackDefs.size()) return;
            const auto& t = session.trackDefs[(size_t) trackIndex];
            if (t.midiOutputId.isEmpty()) return;
            player.getMidiRouter().sendTest (t.midiOutputId, t.midiChannel);
        };
        panicButton.setButtonText (juce::String::fromUTF8 ("Panic / desligar tudo"));
        panicButton.onClick = [this] { player.panicMidi(); };
        refreshButton.setButtonText (juce::String::fromUTF8 ("Atualizar lista"));
        refreshButton.onClick = [this] { if (onRescanMidi) onRescanMidi(); refreshLists(); };

        addAndMakeVisible (addCommandButton);
        addAndMakeVisible (eventsButton);
        addAndMakeVisible (testButton);
        addAndMakeVisible (panicButton);
        addAndMakeVisible (refreshButton);

        info.setJustificationType (juce::Justification::topLeft);
        info.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.75f));
        info.setFont (juce::Font (11.0f));
        addAndMakeVisible (info);

        refreshLists();
        setSize (560, 450);
    }

    void refreshLists()
    {
        if (trackIndex < 0 || trackIndex >= (int) session.trackDefs.size())
            return;

        const auto& t = session.trackDefs[(size_t) trackIndex];

        outputBox.clear (juce::dontSendNotification);
        outputBox.addItem (juce::String::fromUTF8 ("(sem saída MIDI)"), 1);

        auto outputs = player.getMidiRouter().availableOutputs();
        // `availableOutputs()` lê cache; força rescan.
        player.getMidiRouter().refreshOutputs();
        outputs = player.getMidiRouter().availableOutputs();

        int selectedOutputId = 1;
        int outputId = 1;
        for (const auto& d : outputs)
        {
            ++outputId;
            outputBox.addItem (d.name + "  [" + d.identifier + "]", outputId);
            if (t.midiOutputId == d.identifier)
                selectedOutputId = outputId;
        }
        outputBox.setSelectedId (selectedOutputId, juce::dontSendNotification);

        inputBox.clear (juce::dontSendNotification);
        inputBox.addItem (juce::String::fromUTF8 ("Todas as entradas"), 1);
        int selectedInputId = 1;
        int inputId = 1;
        const auto inputs = juce::MidiInput::getAvailableDevices();
        for (const auto& d : inputs)
        {
            ++inputId;
            inputBox.addItem (d.name + "  [" + d.identifier + "]", inputId);
            if (! t.midiInputAllSources && t.midiInputId == d.identifier)
                selectedInputId = inputId;
        }
        inputBox.setSelectedId (selectedInputId, juce::dontSendNotification);

        channelBox.setSelectedId (juce::jlimit (1, 16, t.midiChannel), juce::dontSendNotification);
        inputChannelBox.setSelectedId (juce::jlimit (0, 16, t.midiInputChannel) + 1, juce::dontSendNotification);
        thruToggle.setToggleState (t.midiThru, juce::dontSendNotification);

        const juce::String outputName = outputBox.getSelectedId() > 1 ? outputBox.getText() : juce::String::fromUTF8 ("nenhuma saída");
        info.setText (juce::String::fromUTF8 ("Destino atual: ") + outputName
                          + juce::String::fromUTF8 (" | canal ") + juce::String (juce::jlimit (1, 16, t.midiChannel))
                          + (t.midiOutputId.isNotEmpty() && ! player.getMidiRouter().outputOpen (t.midiOutputId)
                                 ? juce::String::fromUTF8 (" | falha ao abrir / não encontrado")
                                 : juce::String()),
                      juce::dontSendNotification);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        title.setBounds (r.removeFromTop (28));
        r.removeFromTop (8);

        auto row = [&] (juce::Label& label, juce::Component& control)
        {
            auto line = r.removeFromTop (30);
            label.setBounds (line.removeFromLeft (170));
            control.setBounds (line);
            r.removeFromTop (6);
        };

        row (outputLabel, outputBox);
        row (channelLabel, channelBox);
        row (inputLabel, inputBox);
        row (inputChannelLabel, inputChannelBox);
        thruToggle.setBounds (r.removeFromTop (28));
        midiClockToggle.setBounds (r.removeFromTop (28));
        r.removeFromTop (8);

        addCommandButton.setBounds (r.removeFromTop (30));
        r.removeFromTop (4);
        eventsButton.setBounds (r.removeFromTop (30));
        r.removeFromTop (8);

        auto buttons = r.removeFromTop (32);
        testButton.setBounds (buttons.removeFromLeft (150));
        buttons.removeFromLeft (8);
        panicButton.setBounds (buttons.removeFromLeft (150));
        buttons.removeFromLeft (8);
        refreshButton.setBounds (buttons.removeFromLeft (150));
        r.removeFromTop (8);
        info.setBounds (r);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff2d353f));
    }

private:
    void showAddMidiCommand()
    {
        auto* aw = new juce::AlertWindow (juce::String::fromUTF8 ("Adicionar comando MIDI"),
                                          juce::String::fromUTF8 ("Comando no playhead; canal da faixa."),
                                          juce::AlertWindow::QuestionIcon);
        juce::StringArray types;
        types.add (juce::String::fromUTF8 ("Control Change"));
        types.add (juce::String::fromUTF8 ("Program Change"));
        aw->addComboBox ("type", types, juce::String::fromUTF8 ("Tipo"));
        aw->addTextEditor ("data1", "7", juce::String::fromUTF8 ("Controller / Program (0-127)"), false);
        aw->addTextEditor ("data2", "127", juce::String::fromUTF8 ("Valor (0-127; Program ignora)"), false);
        aw->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        aw->addButton (juce::String::fromUTF8 ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));

        auto* self = this;
        aw->enterModalState (true,
            juce::ModalCallbackFunction::create ([self, aw] (int result)
            {
                if (result == 1 && self != nullptr && self->onAddMidiCommand)
                {
                    const int typeSel = aw->getComboBoxComponent ("type") != nullptr
                                            ? aw->getComboBoxComponent ("type")->getSelectedId()
                                            : 1;
                    const int data1 = aw->getTextEditorContents ("data1").getIntValue();
                    const int data2 = aw->getTextEditorContents ("data2").getIntValue();
                    // Project::MidiEvent type: 2=CC, 3=Program Change.
                    self->onAddMidiCommand (typeSel == 2 ? 3 : 2,
                                            juce::jlimit (0, 127, data1),
                                            juce::jlimit (0, 127, data2));
                }
                delete aw;
            }),
            false);
    }

    void save()
    {
        if (trackIndex < 0 || trackIndex >= (int) session.trackDefs.size())
            return;

        if (onBeforeChange) onBeforeChange();
        auto& t = session.trackDefs[(size_t) trackIndex];

        // Output picker: id1=no output, idN=list index N-2.
        auto outputs = player.getMidiRouter().availableOutputs();
        const int outputSel = outputBox.getSelectedId();
        if (outputSel <= 1)
        {
            t.midiOutputId = {};
            t.midiOutput = -1;
        }
        else
        {
            const int idx = outputSel - 2;
            if (idx >= 0 && idx < (int) outputs.size())
            {
                t.midiOutputId = outputs[(size_t) idx].identifier;
                t.midiOutput = idx;   // legado
            }
        }

        t.midiChannel = juce::jlimit (1, 16, channelBox.getSelectedId());

        const int inputSel = inputBox.getSelectedId();
        if (inputSel <= 1)
        {
            t.midiInputAllSources = true;
            t.midiInputId = {};
        }
        else
        {
            const auto inputs = juce::MidiInput::getAvailableDevices();
            const int idx = inputSel - 2;
            if (idx >= 0 && idx < (int) inputs.size())
            {
                t.midiInputAllSources = false;
                t.midiInputId = inputs[idx].identifier;
            }
        }

        const int inChSel = inputChannelBox.getSelectedId();
        t.midiInputChannel = inChSel <= 1 ? 0 : juce::jlimit (1, 16, inChSel - 1);
        t.midiThru = thruToggle.getToggleState();

        if (onChanged) onChanged();
        // `save()` pode reconstruir tracks; ao vivo atualiza outputs + info.
        if (isShowing()) refreshLists();
    }

    Session& session;
    Player& player;
    int trackIndex = -1;
    std::function<void()> onBeforeChange;
    std::function<void()> onChanged;
    std::function<void (int type, int data1, int data2)> onAddMidiCommand;
    std::function<void()> onEditMidiEvents;
    std::function<void()> onRescanMidi;

    juce::Label title;
    juce::Label outputLabel, channelLabel, inputLabel, inputChannelLabel, info;
    juce::ComboBox outputBox, channelBox, inputBox, inputChannelBox;
    juce::ToggleButton thruToggle;
    juce::ToggleButton midiClockToggle;
    juce::TextButton testButton, panicButton, refreshButton, addCommandButton, eventsButton;
};

//==============================================================================
class MainComponent : public Component,
                      private ChangeListener,
                      private AudioIODeviceType::Listener,
                      private Timer,
                      public juce::MidiInputCallback
{
public:
    MainComponent()
    {
        settings.load();

        // Recuperação pós-queda (AutoEQ): se o snapshot do GEQ nativo foi
        // persistido antes de zerar para medir e o app caiu, oferece restaurar
        // na próxima abertura (após a UI estar pronta).
        {
            auto safeThis = juce::Component::SafePointer<MainComponent> (this);
            juce::Timer::callAfterDelay (2000, [safeThis]
            {
                if (safeThis != nullptr)
                    safeThis->offerRecoverNativeSnapshot();
            });
        }

        if (settings.arrangeZoomPps > 0.0)
            arrange.setZoom (settings.arrangeZoomPps);   // reabre no último zoom da timeline

        loadSceneMidiBindings();       // vínculos MIDI dos botões de cena (Configurações)
        loadScenesForCurrentProject(); // cenas globais; openProject troca pelas do projeto

        loadShortcuts();   // atalhos padrão + personalizados do usuário
        setWantsKeyboardFocus (true);

        // Formatos de plugin escolhidos nas configurações
       #if JUCE_PLUGINHOST_VST3
        if (settings.useVst3)
            formatManager.addFormat (new VST3PluginFormat());
       #endif
       #if JUCE_PLUGINHOST_AU && JUCE_MAC
        if (settings.useAu)
            formatManager.addFormat (new AudioUnitPluginFormat());
       #endif

        if (auto xml = parseXML (appDataDir().getChildFile ("plugins.xml")))
            knownPlugins.recreateFromXml (*xml);

        // Favoritos da lista de plugins (persistidos em texto simples).
        if (favouritesFile().existsAsFile())
        {
            juce::StringArray lines;
            lines.addLines (favouritesFile().loadFileAsString());

            for (auto& l : lines)
                if (l.trim().isNotEmpty())
                    favouritePlugins.add (l.trim());
        }

        // Áudio
        std::unique_ptr<XmlElement> saved = parseXML (appDataDir().getChildFile ("audio.xml"));
        auto error = deviceManager.initialise (18, 18, saved.get(), true);

        if (error.isNotEmpty())
        {
            status.setText (TRANS ("Erro de áudio:") + " " + error, dontSendNotification);
        }
        else if (deviceManager.getCurrentAudioDevice() != nullptr)
        {
            // Se o dispositivo não tem 18 canais (ex.: áudio integrado do Mac sem interface externa),
            // re-inicializar com o máximo disponível para evitar ruído/feedback de canal inexistente.
            auto* dev = deviceManager.getCurrentAudioDevice();
            int inputChannels  = dev->getInputChannelNames().size();
            int outputChannels = dev->getOutputChannelNames().size();
            if (inputChannels < 18 || outputChannels < 18)
            {
                deviceManager.closeAudioDevice();
                error = deviceManager.initialise (jmin (18, inputChannels > 0 ? inputChannels : 2),
                                                  jmin (18, outputChannels > 0 ? outputChannels : 2),
                                                  saved.get(), true);
                if (error.isNotEmpty())
                    status.setText (TRANS ("Erro de áudio:") + " " + error, dontSendNotification);
                else
                    std::cout << "AVISO: Áudio inicializado com " << inputChannels << " entradas e "
                              << outputChannels << " saídas (em vez de 18x18)." << std::endl;
            }
        }

        abrirTodosOsCanais();
        deviceManager.addAudioCallback (&recorder);
        deviceManager.addAudioCallback (&player);

        // VU meter por faixa: pegar canal físico selecionado; atualizar header.
        // Esta lambda roda na THREAD DE ÁUDIO: session.trackDefs NÃO pode ser
        // lido aqui (a UI realoca o vetor ao editar faixas). Só copiamos os
        // picos crus (~18 floats) e o mapeamento faixa->canal roda na thread
        // de mensagens, dentro do callAsync.
        recorder.onInputLevels = [this] (const std::vector<float>& inputPeaks)
        {
            juce::Component::SafePointer<MainComponent> safeThis (this);

            juce::MessageManager::callAsync ([safeThis, inputPeaks]
            {
                if (safeThis == nullptr)
                    return;

                const int nTracks = (int) safeThis->session.trackDefs.size();
                std::vector<float> trackPeaks ((size_t) nTracks, 0.0f);

                for (int i = 0; i < nTracks; ++i)
                {
                    const auto& d = safeThis->session.trackDefs[(size_t) i];
                    if (d.isMetronome || d.inputChannel < 0) continue;

                    const int ch = d.inputChannel;
                    if (ch < (int) inputPeaks.size())
                        trackPeaks[(size_t) i] = inputPeaks[(size_t) ch];

                    // Entrada 17/18 estéreo: pico = maior dos dois.
                    if (ch == kNumInputChannels - 1 && ch + 1 < (int) inputPeaks.size())
                        trackPeaks[(size_t) i] = juce::jmax (trackPeaks[(size_t) i], inputPeaks[(size_t) ch + 1]);
                }

                safeThis->arrange.setInputLevels (trackPeaks);

                // VU do mixer M AIR: picos reais por entrada física (16 canais + Aux).
                std::vector<float> stripLevels ((size_t) 16, 0.0f);
                for (int i = 0; i < 15; ++i)
                    if (i < (int) inputPeaks.size())
                        stripLevels[(size_t) i] = inputPeaks[(size_t) i];

                if (inputPeaks.size() > 16)
                    stripLevels[15] = juce::jmax (inputPeaks[16],
                                                 inputPeaks.size() > 17 ? inputPeaks[17] : 0.0f);

                safeThis->mixerWeb.setMeterLevels (stripLevels);
            });
        };
        deviceManager.addChangeListener (this);

        // Avisa na hora quando um dispositivo de áudio aparece ou some (ex.: cabo USB solto)
        if (auto* type = deviceManager.getCurrentDeviceTypeObject())
            type->addListener (this);

        // Telas
        plugins = std::make_unique<PluginsPanel> (session, osc, player, formatManager, knownPlugins,
                                                  appDataDir().getChildFile ("scan-em-andamento.txt"));
        plugins->onChainsChanged = [this] { saveChains(); mixerWeb.reload(); };   // preset carregado -> persiste já
        plugins->onBeforeChange = [this] { recordPluginUndo(); };
        player.onPluginStateChanged = [this] { session.sendChangeMessage(); };   // Carregando/Pronto/Erro -> redesenha painéis
        // Plugin não abriu (movido/desinstalado/incompatível): avisa e OFERECE a
        // busca manual nos plugins instalados. A lista conhecida só muda por busca.
        player.onError = [this] (const String& message)
        {
            status.setText (message, dontSendNotification);

            if (pluginScanOfferInFlight)
                return;   // várias falhas em sequência: uma oferta só

            pluginScanOfferInFlight = true;
            juce::Component::SafePointer<MainComponent> safe (this);

            juce::AlertWindow::showOkCancelBox (
                juce::AlertWindow::WarningIcon,
                juce::String::fromUTF8 ("Plugin não abriu"),
                message + juce::String::fromUTF8 ("\n\nBuscar os plugins instalados (VST3/AU) agora?"),
                juce::String::fromUTF8 ("Buscar plugins"),
                juce::String::fromUTF8 ("Não"),
                nullptr,
                juce::ModalCallbackFunction::create ([safe] (int result)
                {
                    if (safe == nullptr)
                        return;

                    safe->pluginScanOfferInFlight = false;

                    if (result == 1)
                        safe->scanForNewPlugins();
                }));
        };
        plugins->onCopyChainRequested = [this] (int ch) { copyChainToClipboard (ch); };
        plugins->onPasteChainRequested = [this] (int ch) { pasteChainFromClipboard (ch); };
        plugins->canPasteChain = [this] { return hasCopiedChain; };

        settingsPanel = std::make_unique<SettingsPanel> (settings, deviceManager);
        settingsPanel->onFolderChanged = [this]
        {
            arrange.browseStartFolder = settings.recordingsFolder;
            lastSaveFolder = settings.recordingsFolder;

            // Se ainda não há projeto salvo, a pasta escolhida vira raiz do projeto.
            if (! hasExplicitProjectFolder())
            {
                currentProjectDir = settings.recordingsFolder;
                projectData.projectDir = settings.recordingsFolder.getFullPathName();
            }
        };
        settingsPanel->onIpChanged = [this] (const String& ip) { mixer.setIp (ip); };
        // Metrônomo: saída padrão persistente
        settingsPanel->onMetronomeOutputChanged = [this] (int outputChannel)
        {
            player.setTimelineClick (clickToggle.getToggleState(), settings.metronomeVolumeDb, outputChannel);
            aplicarRegraDaUsb();   // novo canal do clique precisa da fonte USB
        };
        // Metrônomo: WAV customizado copiado para pasta de config; vazio=padrão; recarregado ao abrir projeto
        settingsPanel->onMetronomeSoundChanged = [this] (const String& soundPath)
        {
            applyMetronomeSound (soundPath);
        };

        settingsPanel->onAlwaysOnTopChanged = [this] (bool on)
        {
            // Tem que ser no top-level (MainWindow): neste filho, isOnDesktop()
            // é falso e o peer da janela nunca recebe o setLevel.
            getTopLevelComponent()->setAlwaysOnTop (on);
        };

        settingsPanel->onSimulateUsbLoss = [this]
        {
            simulatedLossUntil = Time::getMillisecondCounter() + 8000;
            checkMixer();
        };

        // Atualização pelo próprio app (canal GitHub Releases).
        settingsPanel->onCheckForUpdates = [this] { checkForUpdates (false); };
        settingsPanel->setVersionText (MR18_VERSION);

        updateChecker.onCheckDone = [safe = juce::Component::SafePointer<MainComponent> (this)] (const UpdateChecker::Release& r)
        {
            if (safe != nullptr)
                safe->handleUpdateCheckResult (r);
        };

        updateChecker.onDownloadProgress = [safe = juce::Component::SafePointer<MainComponent> (this)] (double p)
        {
            if (safe == nullptr)
                return;

            if (safe->updateDialog != nullptr)
                safe->updateDialog->setProgress (p);

            if (safe->settingsPanel != nullptr)
                safe->settingsPanel->setUpdateStatus (TRANS ("Baixando atualização... ") + String (roundToInt (p * 100.0)) + "%");
        };

        updateChecker.onDownloaded = [safe = juce::Component::SafePointer<MainComponent> (this)] (juce::File zip)
        {
            if (safe != nullptr)
                safe->installUpdate (zip);
        };

        updateChecker.onError = [safe = juce::Component::SafePointer<MainComponent> (this)] (juce::String message)
        {
            if (safe == nullptr)
                return;

            safe->updateCheckInFlight = false;

            if (safe->settingsPanel != nullptr)
            {
                safe->settingsPanel->setChecking (false);
                safe->settingsPanel->setUpdateStatus (TRANS ("Falha na atualização: ") + message);
            }

            if (safe->updateDialog != nullptr)
            {
                safe->updateDialog->setError (message);   // mostra o erro na própria janela
                return;
            }

            juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::WarningIcon,
                                                    TRANS ("Atualização"),
                                                    message);
        };

        if (settings.autoCheckUpdates)
            juce::Timer::callAfterDelay (5000, [safe = juce::Component::SafePointer<MainComponent> (this)]
            {
                if (safe != nullptr)
                    safe->checkForUpdates (true);
            });

        arrange.browseStartFolder = settings.recordingsFolder;
        arrange.onTakeLoaded = [this] (const File& folder)
        {
            auto aviso = player.load (folder);

            if (aviso.isNotEmpty())
                status.setText (aviso, dontSendNotification);

            // Garante que a mesa roteie USB para a saída quando tocar.
            aplicarRegraDaUsb();
        };

        // Drop na timeline e menu Exportação > Importar áudio...: mesmo diálogo.
        arrange.onImportRequested = [this] (const juce::Array<juce::File>& files)
        {
            showAudioImportDialog (files);
        };

        arrange.onProjectChanged = [this]
        {
            // O snapshot de desfazer é tirado ANTES de cada edição (ArrangeView
            // chama onBeforeEdit). Registrar aqui pegaria o estado já alterado.
            // Preservar posição do playhead ao reconstruir a timeline (corte, mover, região...).
            const double posBefore = player.getPositionSeconds();
            const double arrangeBefore = arrange.getPlayhead();

            projectData = arrange.project();
            player.loadProject (projectData);

            const double restorePos = juce::jmax (0.0, arrangeBefore != 0.0 ? arrangeBefore : posBefore);
            player.seekSeconds (restorePos);   // não voltar ao início
            arrange.setPlayhead (restorePos);
        };

        // Sidebar da Gravação: reordenar lá grava na mesma setlist do Show
        // (com undo) e atualiza os dois lados via setModoShowOrder.
        arrange.onRegionOrderChanged = [this] (const std::vector<int>& order)
        {
            setModoShowOrder (order);
        };
        arrange.onRegionPlayRequested = [this] (int regionIndex)
        {
            const auto& regs = arrange.project().regions;

            if (regionIndex < 0 || regionIndex >= (int) regs.size())
                return;

            if (remoteSequenceActive)
                remoteStop();
            else if (recorder.isRecording())
                alternarGravacao();   // para+salva o take antes: nada de seek no meio da gravação

            stopAtRegionEndOnce = true;   // toca só esta região e para no fim
            playRegion (regs[(size_t) regionIndex].startSec, regs[(size_t) regionIndex].endSec);
        };
        arrange.onCanReorder = [this] { return ! remoteSequenceActive; };

        // Largura do cabeçalho das faixas (divisa arrastável): restaura e salva nas Configurações.
        arrange.setHeaderWidth (juce::jlimit (310, 320, settings.trackHeaderWidth));
        arrange.onHeaderWidthChanged = [this] (int w)
        {
            settings.trackHeaderWidth = w;
            settings.save();
        };

        arrange.onBeforeEdit = [this]
        {
            if (! restoringUndo)
                recordUndo (captureUndoState());   // faixas: snapshot ANTES da alteração
        };

        arrange.onProjectRelinked = [this]
        {
            projectData = arrange.project();
            player.loadProject (projectData);
            lastTrackStateSignature = {};
            status.setText (TRANS ("Mídias localizadas e timeline recarregada."), dontSendNotification);
        };

        mixer.setIp (settings.mixerIp);
        mixer.onIpChosen = [this] (const String& ip)
        {
            settings.mixerIp = ip;
            settings.save();
        };

        player.onFinished = [this] { aplicarRegraDaUsb(); };

        // Busca automática da mesa (multi-console: X-Air + X32/M32)
        finder.onFound = [this] (const ConsoleDiscovery::Found& f) { aoEncontrarConsole (f); };

        // Se a mesa parar de responder, solta a conexão e volta a procurar
        osc.onConnectionLost = [this]
        {
            Component::SafePointer<MainComponent> safe (this);

            MessageManager::callAsync ([safe]
            {
                if (safe == nullptr)
                    return;

                if (! safe->osc.hasTimedOut())
                    return;   // a mesa voltou a responder nesse meio-tempo: não derruba

                safe->osc.disconnect();
                safe->status.setText (TRANS ("Sem resposta da mesa: procurando de novo na rede..."), dontSendNotification);
                safe->gerenciarBusca();
            });
        };

        arrange.getPluginSceneLabel = [this] (int s) -> juce::String
        {
            if (! isPositiveAndBelow (s, kNumPluginScenes))
                return {};

            return pluginScenes[(size_t) s].name.isNotEmpty()
                       ? pluginScenes[(size_t) s].name
                       : juce::String::fromUTF8 ("Cena ") + juce::String (s + 1);
        };
        arrange.isPluginSceneAvailable = [this] (int s)
        {
            return isPositiveAndBelow (s, kNumPluginScenes) && ! pluginScenes[(size_t) s].steps.empty();
        };
        arrange.onMidiRouting = [this] (int trackIndex) { showMidiRouting (trackIndex); };
        arrange.onMidiSendRequest = [this] (int trackIndex, double atSec, int action)
        {
            if (! isPositiveAndBelow (trackIndex, (int) session.trackDefs.size()))
                return;

            auto& d = session.trackDefs[(size_t) trackIndex];

            if (action == 3)   // apagar mensagens no playhead
            {
                const auto before = d.midiSendMessages.size();
                d.midiSendMessages.erase (
                    std::remove_if (d.midiSendMessages.begin(), d.midiSendMessages.end(),
                                    [atSec] (const Project::MidiEvent& m)
                                    { return std::abs (m.timeSec - atSec) <= 0.1; }),
                    d.midiSendMessages.end());
                if (d.midiSendMessages.size() != before)
                {
                    session.sendChangeMessage();
                    arrange.repaint();
                }
                return;
            }

            if (d.midiOutputId.isEmpty())
            {
                status.setText (juce::String::fromUTF8 ("Faixa MIDI sem saída configurada (IO)."), dontSendNotification);
                return;
            }

            const int idx = trackIndex;
            (void) new MidiSendEditorWindow (player.getMidiRouter(), d.midiOutputId, d.midiChannel,
                                             d.midiSendMessages,
                                             [this, idx] (const std::vector<Project::MidiEvent>& updated)
                                             {
                                                 if (isPositiveAndBelow (idx, (int) session.trackDefs.size()))
                                                 {
                                                     session.trackDefs[(size_t) idx].midiSendMessages = updated;
                                                     session.sendChangeMessage();
                                                 }
                                             },
                                             &arrange, atSec, &midiLearnHub);
        };

        addAndMakeVisible (arrange);
        addChildComponent (trackList);   // substituída pelo header interno do ArrangeView
        trackList.setVisible (false);
        addChildComponent (mixer);   // visível só na guia Mixer
        mixer.setVisible (false);
        addChildComponent (mixerWeb);   // Mixer visual M AIR (HTML embutido)
        mixerWeb.setVisible (false);
        addChildComponent (channel);
        channel.onPluginSlot = [this] (int ch, int slot)
        {
            session.selected = ch; session.sendChangeMessage();
            // popup com lista; slot = qual adicionar. plugins visível. 
            plugins->setVisible (true);
            auto area = channel.getLocalBounds().reduced (40);   // local
            if (area.isEmpty()) area = juce::Rectangle<int> (40, 40, 600, 400);
            // MainComponent coord: offset por channel
            auto gpos = channel.getPosition() + area.getPosition();
            plugins->setBounds (juce::Rectangle<int> (gpos.x, gpos.y, area.getWidth(), area.getHeight()));
            plugins->toFront (true);
            plugins->repaint();
            pluginsCloseButton.setBounds (gpos.x + area.getWidth() - 22, gpos.y + 4, 16, 16);   // estilo macOS
            pluginsCloseButton.setVisible (true);
            pluginsCloseButton.toFront (true);
            // adicionar/editar no canal clicado + slot; session.selected=ch
            (void) slot;   // slot vazio=adicionar; slot com plugin=`Player::openEditor` pela lista
        };

        // Slot ocupado (aba Canal): clique esquerdo abre o editor do plugin.
        channel.onOpenPluginSlot = [this] (int ch, int slot)
        {
            session.selected = ch;
            session.sendChangeMessage();
            player.openEditor (ch, slot);
        };

        // Insert clicado no mixer M AIR: editor se ocupado; senão menu popup de
        // plugins (popup nativo aparece por cima da página HTML embutida).
        mixerWeb.onPluginSlotClicked = [this] (int ch, int slot)
        {
            if (ch < 0 || ch >= kNumChannels || slot < 0 || slot >= 5) return;
            session.selected = ch;
            session.sendChangeMessage();

            if (slot < session[ch].chain.size())
            {
                player.openEditor (ch, slot);
                return;
            }

            if (! session.mixerUsbRecognized)
                return;   // sem USB a mesa não recebe plugins

            juce::PopupMenu menu;
            const auto types = knownPlugins.getTypes();

            // Agrupa por fabricante: menu mostra o fabricante; hover desdobra os plugins.
            std::map<juce::String, std::vector<std::pair<int, juce::String>>> byMaker;
            for (int i = 0; i < types.size(); ++i)
                byMaker[types[i].manufacturerName].push_back ({ i, types[i].name });

            for (auto& [maker, items] : byMaker)
            {
                std::sort (items.begin(), items.end(),
                           [] (const auto& a, const auto& b) { return a.second < b.second; });

                juce::PopupMenu sub;
                for (const auto& [idx, name] : items)
                    sub.addItem (idx + 1, name);

                menu.addSubMenu (maker.isEmpty() ? juce::String ("Outros") : maker, sub);
            }

            if (types.isEmpty())
                return;

            juce::Component::SafePointer<MainComponent> safe (this);
            juce::PopupMenu::dismissAllActiveMenus();   // só uma instância do menu por vez
            menu.showMenuAsync (juce::PopupMenu::Options().withStandardItemHeight (27),
                                [safe, ch] (int result)
                                {
                                    if (safe == nullptr || result <= 0)
                                        return;

                                    auto typesNow = safe->knownPlugins.getTypes();
                                    const int idx = result - 1;
                                    if (! juce::isPositiveAndBelow (idx, typesNow.size()))
                                        return;

                                    auto& c = safe->session[ch];
                                    if (c.chain.size() >= 5)
                                        return;

                                    const auto desc = typesNow[idx];
                                    safe->recordPluginUndo();
                                    if (! safe->player.addPlugin (ch, desc))
                                        return;

                                    c.chain.add (desc);
                                    if (! c.usb)
                                    {
                                        c.usb = true;
                                        safe->osc.sendUsbSource (ch, true);
                                    }
                                    safe->aplicarRegraDaUsb();
                                    safe->saveChains();
                                    safe->session.sendChangeMessage();
                                    safe->mixerWeb.reload();
                                });
        };
        mixer.onPluginSlotClicked = mixerWeb.onPluginSlotClicked;   // mesmo handler: plugins no mixer nativo

        // Botão direito no slot de plugin do mixer: copiar, recortar, colar e apagar.
        mixer.onPluginRightClicked = [this] (int ch, int slot) { showPluginSlotMenu (ch, slot); };

        // ---- Aba MIXER (nova): abas próprias, transporte, exportações e REC ARM ----
        mixer.onTabSelected = [this] (int t) { showTab (t); };
        mixer.onPlay = [this] { if (allowToggleShortcut (9102)) alternarReproducao(); };
        mixer.onStop = [this] { if (allowToggleShortcut (9103)) pararReproducao(); };
        mixer.getBpm = [this] { return projectData.bpmAt (player.getPositionSeconds()); };

        // REC ARM: arma/desarma as faixas EXISTENTES que gravam deste canal
        // (não cria faixa nenhuma; criação continua na aba Record & Analysis).
        mixer.onArmChanged = [this] (int ch, bool armed)
        {
            bool found = false;

            for (auto& t : session.trackDefs)
                if (! t.isMetronome && ! t.isFolder && t.inputChannel == ch)
                {
                    t.armed = armed;
                    found = true;
                }

            if (! found)
            {
                status.setText (juce::String::fromUTF8 ("REC ARM: sem faixa de gravação para o canal ")
                                    + juce::String (ch + 1),
                                juce::dontSendNotification);
                session.sendChangeMessage();   // devolve o botão ao estado real
                return;
            }

            session.sendChangeMessage();
            arrange.repaint();
        };

        // Cenas de plugins: os 4 botões à direita do topo do Mixer (clique aplica,
        // clique direito = capturar/renomear/MIDI Learn). Exportar segue no menu Arquivo.
        mixer.onSceneClicked = [this] (int i) { triggerPluginScene (i); };
        mixer.onSceneMenu = [this] (int i) { showPluginSceneMenu (i); };

        // Modo Latência / IEM: rodapé (chip + xruns + buffer + medir loopback).
        latencyBar.onBufferSelected = [this] (int samples) { requestBufferSizeChange (samples); };
        latencyBar.onResetXruns = [this] { resetXRunCounter(); updateLatencyBar(); };
        latencyBar.onMeasureRequested = [this] { showLatencyMeasureDialog(); };
        latencyBar.onInRoutingRequested = [this] { showInRoutingPanel(); };
        addAndMakeVisible (latencyBar);

        // Drag-and-drop de slot: move a MESMA instância/estado/descrição e salva já.
        channel.onMovePluginSlot = [this] (int fromCh, int fromSlot, int toCh, int toSlot) -> bool
        {
            recordPluginUndo();
            if (! player.movePlugin (fromCh, fromSlot, toCh, toSlot))
                return false;

            aplicarRegraDaUsb();   // origem/destino: volta p/ ANL se esvaziar; USB se receber
            saveChains();
            return true;
        };

        // Botão direito -> Apagar plugin: remove da cadeia, reaplica USB e salva já.
        channel.onDeletePluginSlot = [this] (int ch, int slot) -> bool
        {
            if (ch < 0 || ch >= kNumChannels || slot < 0 || slot >= session[ch].chain.size())
                return false;

            recordPluginUndo();
            player.removePlugin (ch, slot);
            player.syncSessionChain (ch);   // descrições visíveis = cadeias reais do Player
            aplicarRegraDaUsb();
            saveChains();
            session.sendChangeMessage();
            return true;
        };

        // Bypass individual do plugin (menu do slot): mantém instância/estado, salva já.
        channel.onTogglePluginBypass = [this] (int ch, int slot) -> bool
        {
            if (ch < 0 || ch >= kNumChannels || slot < 0 || slot >= session[ch].chain.size())
                return false;

            recordPluginUndo();
            const bool nowBypassed = ! player.getPluginBypass (ch, slot);
            player.setPluginBypass (ch, slot, nowBypassed);
            saveChains();
            session.sendChangeMessage();
            return nowBypassed;
        };

        channel.getPluginBypass = [this] (int ch, int slot) { return player.getPluginBypass (ch, slot); };
        channel.pluginSlotState = [this] (int ch, int slot) { return (int) player.pluginSlotState (ch, slot); };
        channel.onCopyChain = [this] (int ch) { copyChainToClipboard (ch); };
        channel.onPasteChain = [this] (int ch) { return pasteChainFromClipboard (ch); };
        channel.canPasteChain = [this] { return hasCopiedChain; };

        // Bypass Geral (Pânico): pausa todo o processamento em um clique (não persiste).
        channel.onBypassAllChanged = [this] (bool on)
        {
            player.setBypassAll (on);
            session.sendChangeMessage();   // redesenha painéis + latência na status bar
        };

        addChildComponent (*plugins);
        addAndMakeVisible (pluginsCloseButton);
        pluginsCloseButton.onClick = [this] { plugins->setVisible (false); pluginsCloseButton.setVisible (false); };   // mesma função
        pluginsCloseButton.setColour (TextButton::buttonColourId, Colour (0xffe0453c));   // macOS vermelho
        pluginsCloseButton.setColour (TextButton::textColourOnId, Colour (0xff7a1f1f));
        pluginsCloseButton.setColour (TextButton::textColourOffId, Colour (0xff7a1f1f));   // × estilo macOS
        pluginsCloseButton.setVisible (false);
        addChildComponent (*settingsPanel);

        // Faixa de aviso (ex.: queda da USB)
        alertBanner.setJustificationType (Justification::centred);
        alertBanner.setFont (Font (14.0f));
        addChildComponent (alertBanner);

        // Barra de transporte: ícones Rec / Play / Stop.
        recordButton.setColour (TextButton::buttonColourId, Colour (0xffa33a2f));
        recordButton.setLookAndFeel (&recIconFont);
        playButton.setLookAndFeel (&playIconFont);
        stopButton.setLookAndFeel (&stopIconFont);
        // Debounce por ação: duplo-clique acidental não alterna duas vezes (ex.: grava e para em seguida).
        recordButton.onClick = [this] { if (allowToggleShortcut (9101)) alternarGravacao(); };
        playButton.onClick = [this] { if (allowToggleShortcut (9102)) alternarReproducao(); };
        stopButton.onClick = [this] { if (allowToggleShortcut (9103)) pararReproducao(); };

        // Transporte inferior (novo): botão Início. O Play alterna tocar/pausar.
        startButton.setTooltip (TRANS ("Ir para o início"));
        startButton.onClick = [this]
        {
            if (recorder.isRecording())
                return;

            player.pause();
            player.seekSeconds (0.0);
            session.playing = false;
            stopAtRegionEndOnce = false;
            regionPlaying = false;
            remoteSequenceActive = false;
            remoteSequencePos = -1;
            arrange.setPlayhead (0.0);
            aplicarRegraDaUsb();
        };

        for (auto* b : { &startButton })
        {
            b->setColour (TextButton::buttonColourId, Colour (0xff252b31));
            b->setColour (TextButton::buttonOnColourId, Colour (0xff8a4a2a));
            b->setColour (TextButton::textColourOffId, Colour (0xffc8d2d8));
            b->setColour (TextButton::textColourOnId, Colours::white);
        }

        transportInfoLabel.setJustificationType (Justification::centredRight);
        transportInfoLabel.setFont (juce::Font (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::bold));
        transportInfoLabel.setColour (Label::textColourId, Colour (0xffffc540));
        // ícones removidos da tela; pasta de gravação + abrir + salvar projeto só via Mac menu / app
        folderButton.setVisible (false);
        openProjectButton.setVisible (false);
        saveProjectButton.setVisible (false);
        // (callbacks mantidos internamente: escolherPastaDeGravacao/escolherProjeto/salvarProjetoComo)

        posSlider.setSliderStyle (Slider::LinearHorizontal);
        posSlider.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
        posSlider.setRange (0.0, 1.0, 0.0);
        posSlider.onValueChange = [this]
        {
            if (posSlider.isMouseButtonDown())
                player.seekSeconds (arrange.snapSec (posSlider.getValue() * player.getLengthSeconds()));
        };

        timeLabel.setJustificationType (Justification::centred);
        status.setFont (Font (10.0f));   // fonte menor; status na parte de baixo
        cpuMemLabel.setFont (juce::Font (juce::Font::getDefaultMonospacedFontName(), 10.5f, juce::Font::plain));
        cpuMemLabel.setJustificationType (Justification::centredRight);
        cpuMemLabel.setColour (Label::textColourId, MixerTheme::textSecondary);

        for (auto* c : std::initializer_list<Component*> { &recordButton, &playButton, &stopButton,
                                                            &startButton,
                                                            &transportInfoLabel, &posSlider,
                                                            &timeLabel, &folderButton, &openProjectButton,
                                                            &saveProjectButton, &status, &cpuMemLabel })
            addAndMakeVisible (c);

        // Exportar/tocar gravação: som cru por padrão; checkbox aplica plugins. Gravação em si é sempre crua.
        processPluginsToggle.setToggleState (player.getProcessPluginsOnPlayback(), dontSendNotification);
        processPluginsToggle.onClick = [this] { player.setProcessPluginsOnPlayback (processPluginsToggle.getToggleState()); };
        addAndMakeVisible (processPluginsToggle);

        // Metrônomo BPM/time sig change handlers

        clickToggle.setToggleState (settings.metronomeOn, dontSendNotification);   // restaura ligado/desligado
        arrange.setMetronomeOn (settings.metronomeOn);
        clickToggle.setTooltip (TRANS ("Liga/desliga o metrônomo (clique + grade)"));
        // aplicar saída + som do metrônomo salvos
        applyMetronomeSound (settings.metronomeSoundPath);
        clickToggle.onClick = [this]
        {
            const bool on = clickToggle.getToggleState();
            // Botão GRID: liga/desliga linhas visuais + ÁUDIO do metrônomo pela saída escolhida
            arrange.setMetronomeOn (on);
            // Áudio do metrônomo pela saída salva (padrão kOutputMaster=-1 = 1+2)
            player.setTimelineClick (on, settings.metronomeVolumeDb, settings.metronomeOutputChannel);
            aplicarRegraDaUsb();   // liga/desliga a fonte USB do canal do clique
            settings.metronomeOn = on;
            settings.save();
        };
        // GRID: grudar trilhas/clipes + playhead no grid; desligado = livre.
        addAndMakeVisible (gridSnapToggle);
        gridSnapToggle.setTooltip (TRANS ("Grudar no grid"));

        // Paleta de estúdio nos toggles da tela de gravação.
        for (auto* t : { &gridSnapToggle, &clickToggle, &processPluginsToggle })
        {
            t->setColour (ToggleButton::textColourId, MixerTheme::textSecondary);
            t->setColour (ToggleButton::tickColourId, MixerTheme::focus);
            t->setColour (ToggleButton::tickDisabledColourId, MixerTheme::well);
        }
        gridSnapToggle.onClick = [this]
        {
            const bool on = gridSnapToggle.getToggleState();
            arrange.setGridSnap (on);

            if (on)
                showGridSubdivisionMenu();   // popup para escolher subdivisão
        };
        addAndMakeVisible (modoShowButton);
        modoShowButton.onClick = [this] { showModoShow(); };
        addAndMakeVisible (clickToggle);

        // --- Controles do Metrônomo ---
        // Rótulo BPM
        
        arrange.onSeek = [this] (double sec) { player.seekSeconds (sec); };
        arrange.onMetronomeInputRequested = [this] (int idx) { generateMetronomeForTrack (idx); };
        arrange.setLiveRecorder (&recorder);   // picos ao vivo (thread de UI puxa do anel)
        // metrônomo: duração (arraste) e BPM (duplo clique na linha horizontal)
        arrange.onMetronomeLengthChange = [this] (double totalSec) { setMetronomeLength (totalSec); };
        arrange.onMetronomeBpmRequest = [this] { showMetronomeBpmDialog(); };
        arrange.onTempoPointRequest = [this] (double t) { showTempoNodeDialog (t); };
        arrange.onTempoRangeScale = [this] (double a, double b, double factor)
        {
            scaleTempoNodesInRange (a, b, factor);
        };
        arrange.onTempoRangeEdit = [this] (double a, double b) { showTempoRangeDialog (a, b); };
        arrange.onTempoSelectionStatus = [this] (const juce::String& text)
        {
            status.setText (text, juce::dontSendNotification);
        };
        arrange.onMetronomeVolumeChange = [this] (double db)
        {
            settings.metronomeVolumeDb = juce::jlimit (-100.0, 12.0, db);
            settings.save();
            player.setTimelineClick (clickToggle.getToggleState(),
                                     settings.metronomeVolumeDb,
                                     settings.metronomeOutputChannel);
        };
        // Volume do metrônomo permanece salvo em settings.metronomeVolumeDb;
        // o knob/botão `Volume do metrônomo` não é exibido.

        // 4 grupos de mute NATIVOS: clique liga/desliga; clique+segurar edita canais.
        for (int g = 0; g < kNumMuteGroups; ++g)
        {
            muteGroupButtons[(size_t) g]->onToggle = [this, g] (int) { toggleMuteGroup (g); };
            muteGroupButtons[(size_t) g]->onHold   = [this, g] (int) { openMuteGroupEditor (g); };
            muteGroupButtons[(size_t) g]->setTooltip (TRANS ("Mute Group ") + String (g + 1)
                                                        + juce::String::fromUTF8 (" \xE2\x80\x94 clique liga/desliga, segure para editar"));
            addAndMakeVisible (*muteGroupButtons[(size_t) g]);
        }

        // Guias: Gravação e Configurações
        tabRec.setRadioGroupId (1);
        tabRec.setClickingTogglesState (true);
        addAndMakeVisible (tabRec);

        tabMixer.setRadioGroupId (1);
        tabMixer.setClickingTogglesState (true);
        addAndMakeVisible (tabMixer);

        // Mesma linguagem visual da barra de abas do MIXER.
        for (auto* b : { &tabRec, &tabMixer })
        {
            b->setColour (TextButton::buttonColourId, MixerTheme::panel);
            b->setColour (TextButton::buttonOnColourId, MixerTheme::interactive);
            b->setColour (TextButton::textColourOffId, MixerTheme::textSecondary);
            b->setColour (TextButton::textColourOnId, MixerTheme::focus);
        }

        tabRec.setToggleState (true, dontSendNotification);
        showTab (juce::jlimit (0, 1, settings.lastMainTab));   // reabre na última aba usada

        tabRec.onClick = [this] { showTab (0); };   // Gravação/projeto 1º
        tabMixer.onClick = [this] { showTab (1); };   // Mixer 2º
        netChip.setIcon (StatusChipComponent::Icon::Wifi);
        usbChip.setConnected (session.mixerUsbRecognized);
        netChip.setConnected (session.oscConnected);
        netChip.onChipClick = [this] { mostrarMenuConsole(); };
        addAndMakeVisible (usbChip);
        addAndMakeVisible (netChip);

        session.addChangeListener (this);

        if (settings.autoConnect && settings.mixerIp.isNotEmpty())
            mixer.conectar();

        checkMixer();

        // Recria as cadeias de plugins salvas (carregam em segundo plano)
        if (auto xml = parseXML (chainsFile()))
            player.restoreChains (*xml);

        // Fechar a janela do plugin salva as cadeias/estados na hora.
        player.onEditorClosed = [this] { saveChains(); };

        lastChainSignature = chainSignature();
        aplicarRegraDaUsb();
        gerenciarBusca();
        atualizarStatus();
        startTimer (100);   // 0.3.2: checa a USB a cada 0,1 s
        setupMidi();
        loadMuteGroups();
        loadRecentProjects();   // histórico últimos 10

        // Modelo do projeto começa com as faixas padrão da lista
        syncProjectFromTrackDefs();
        arrange.setProject (projectData);

        // Metrônomo 100% interno: clique sintetizado, sem track e sem waveform
        configurarMetronomo();

        updateProjectNameLabel();

        // Reabre exatamente o que estava quando o programa foi fechado.
        restoreLastSession();

        setSize (1440, 900);
    }

    // Aplica o "sempre por cima" das Configurações na janela principal (top-level):
    // chamar setAlwaysOnTop neste filho nao alcanca o peer da janela.
    void applyAlwaysOnTopSetting()
    {
        getTopLevelComponent()->setAlwaysOnTop (settings.alwaysOnTop);
    }

    // ---------------- Layout lembrado entre aberturas ----------------
    juce::Rectangle<int> savedWindowBounds() const
    {
        if (settings.windowX < 0 || settings.windowY < 0)
            return {};

        const int w = juce::jlimit (1280, 2600, settings.windowWidth);
        const int h = juce::jlimit (860, 1700, settings.windowHeight);
        const juce::Rectangle<int> b (settings.windowX, settings.windowY, w, h);

        // Monitor removido ou valor inválido: cai no layout padrão (centralizado).
        for (const auto& d : juce::Desktop::getInstance().getDisplays().displays)
            if (d.userArea.intersects (b))
                return b;

        return {};
    }

    void rememberWindowBounds (juce::Rectangle<int> b) { pendingWindowBounds = b; }

    void saveLayoutOnExit()
    {
        if (! pendingWindowBounds.isEmpty())
        {
            settings.windowX = pendingWindowBounds.getX();
            settings.windowY = pendingWindowBounds.getY();
            settings.windowWidth = pendingWindowBounds.getWidth();
            settings.windowHeight = pendingWindowBounds.getHeight();
        }

        settings.lastMainTab = juce::jlimit (0, 1, currentTab);
        settings.arrangeZoomPps = arrange.getZoom();   // último zoom horizontal da timeline
        settings.save();
    }

    // Salva configurações ao fechar. Projeto `.mr18` só é salvo se usuário escolher "Salvar".
    void saveSessionOnExit()
    {
        const bool temArquivo = hasSavedMr18Project();

        settings.lastProjectPath = temArquivo ? currentProjectFile.getFullPathName() : juce::String();
        settings.metronomeOn = clickToggle.getToggleState();
        settings.save();
        saveChainsNow();
    }

    bool hasSavedMr18Project() const
    {
        return currentProjectFile.existsAsFile() && currentProjectFile.hasFileExtension ("mr18");
    }

    // Compara o estado atual com o `.mr18` salvo (evita perguntar sem alteração real).
    bool projectContentEqualsSaved()
    {
        if (! hasSavedMr18Project())
            return false;

        Project::Data d = arrange.project();
        d.projectDir = currentProjectDir.getFullPathName();
        copyTrackDefsTo (d);

        const File tmp = File::getSpecialLocation (File::tempDirectory)
                             .getNonexistentChildFile ("mr18cmp", ".mr18");

        if (! Project::save (d, tmp))
            return false;

        auto currentXml = parseXML (tmp);
        auto savedXml = parseXML (currentProjectFile);
        tmp.deleteFile();

        return currentXml != nullptr && savedXml != nullptr
            && currentXml->isEquivalentTo (savedXml.get(), true);
    }

    bool hasUnsavedChanges()
    {
        if (hasSavedMr18Project())
        {
            if (! projectDirty)
                return false;

            return ! projectContentEqualsSaved();
        }

        // Nunca salvo: só pergunta se há conteúdo real (projeto vazio fecha direto).
        return ! projectData.clips.empty() || ! projectData.regions.empty();
    }

    // Fecha sempre pela UI: pergunta Salvar / Não salvar / Cancelar quando há alterações.
    void requestQuit()
    {
        // Fechamento seguro e não-bloqueante do AutoEQ (se aberto): para o
        // Timer, panicStop atômico no ruído rosa, restore do snapshot (canal
        // RTA fora de mix/on) e destruição assíncrona. Não cria a janela se
        // ela não existir; o ruído nunca continua soando durante o diálogo.
        AutoEqWindow::requestCloseInstance();

        if (quitRequested)
            return;

        if (! hasUnsavedChanges())
        {
            finalizeQuitWithoutSaving();
            return;
        }

        quitRequested = true;

        // Aviso de fechar: janela manual (texto cresce sem cortar; botões fixos na tela).
        auto* comp = new QuitPromptComponent();

        const auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        const auto screen = disp != nullptr ? disp->userArea : juce::Rectangle<int> (0, 0, 1280, 800);
        const int textW0 = (int) comp->label.getFont().getStringWidthFloat (comp->label.getText());
        const int winW0 = juce::jmin (textW0 + 8, screen.getWidth() / 3), winH0 = 133;   // justo no conteúdo (61+72)
        const int winX0 = screen.getX() + (screen.getWidth() - winW0) / 2;
        const int winY0 = screen.getY() + (screen.getHeight() - winH0) / 2;

        comp->buttonsScreenCentreX = screen.getCentreX();
        comp->buttonsScreenY = winY0 + winH0 - 46;
        comp->setBounds (winX0, winY0, winW0, winH0);
        comp->addToDesktop (juce::ComponentPeer::windowIsTemporary);
        comp->setVisible (true);

        quitPrompt = comp;
        quitBlinkLabel = &comp->label;
        quitOriginBottom = winY0 + winH0;
        quitOpenedAt = juce::Time::getCurrentTime();
        quitLastBlinkTurn = -1;
        quitAnimTimer.owner = this;
        quitAnimTimer.startTimer (16);
        comp->salvarButton.grabKeyboardFocus();

        juce::Component::SafePointer<MainComponent> safeThis (this);

        comp->enterModalState (true,
            juce::ModalCallbackFunction::create ([safeThis, comp] (int result)
            {
                if (safeThis == nullptr)
                {
                    delete comp;
                    return;
                }

                auto* self = safeThis.getComponent();

                self->quitAnimTimer.stopTimer();
                self->quitAnimTimer.owner = nullptr;

                if (self->quitPrompt == comp)
                    self->quitPrompt = nullptr;

                if (self->quitBlinkLabel == &comp->label)
                    self->quitBlinkLabel = nullptr;

                delete comp;

                if (result == 1)
                {
                    // Salvar -> só fecha se salvar com sucesso; se usuário cancelar "Salvar como...", volta.
                    if (self->hasSavedMr18Project())
                    {
                        if (self->saveProject (self->currentProjectFile))
                            self->finalizeQuitWithoutSaving();
                        else
                            self->quitRequested = false;
                    }
                    else
                    {
                        self->salvarProjetoComo ([safeThis] (bool saved)
                        {
                            if (safeThis == nullptr)
                                return;

                            auto* self2 = safeThis.getComponent();

                            if (saved)
                                self2->finalizeQuitWithoutSaving();
                            else
                                self2->quitRequested = false;
                        });
                    }
                }
                else if (result == 2)
                {
                    // Não salvar -> fecha sem salvar projeto `.mr18` (só configurações internas).
                    self->finalizeQuitWithoutSaving();
                }
                else
                {
                    // Cancelar -> não fecha.
                    self->quitRequested = false;
                }
            }),
            false);
    }

    // Animação da janela de fechar (~60 fps): piscar alternado 1<->2 (3 repete 1,
    // 4 repete 2) e crescimento em fases até METADE da largura da tela.
    void updateQuitPrompt()
    {
        if (quitPrompt == nullptr || quitBlinkLabel == nullptr)
            return;

        const double elapsedSec = (juce::Time::getCurrentTime() - quitOpenedAt).inSeconds();

        // Piscadas a cada 300 ms (só repinta quando o turno muda).
        const int blinkTurn = (int) (elapsedSec / 0.3);
        if (blinkTurn != quitLastBlinkTurn)
        {
            quitLastBlinkTurn = blinkTurn;
            const int pair = blinkTurn % 2;
            const juce::Colour red (0xffff3b30);

            quitBlinkLabel->setColour (juce::Label::textColourId,
                                       pair == 0 ? red : juce::Colours::white);

            if (quitPrompt->topLabel.isVisible())
                quitPrompt->topLabel.setColour (juce::Label::textColourId,
                                                pair == 1 ? juce::Colour (0xffff2020) : juce::Colours::white);

            if (quitPrompt->bottomLabel.isVisible())
                quitPrompt->bottomLabel.setColour (juce::Label::textColourId,
                                                   pair == 0 ? red : juce::Colours::white);

            if (quitPrompt->molequeLabel.isVisible())
                quitPrompt->molequeLabel.setColour (juce::Label::textColourId,
                                                    pair == 1 ? red : juce::Colours::white);
        }

        if (elapsedSec <= 5.0 || elapsedSec >= 25.2)
            return;

        auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        if (disp == nullptr)
            return;

        const auto screen = disp->userArea;
        const auto smooth = [] (double x) { x = juce::jlimit (0.0, 1.0, x); return x * x * (3.0 - 2.0 * x); };

        const double t1 = smooth ((elapsedSec - 5.0) / 8.0);    // texto principal
        const double t2 = smooth ((elapsedSec - 13.0) / 4.0);   // OHHHH ZÉ!!!!!
        const double t3 = smooth ((elapsedSec - 17.0) / 4.0);   // VERGONHA DA PROFISSION
        const double t4 = smooth ((elapsedSec - 21.0) / 4.0);   // Você é moleque!

        const juce::Font baseFont (30.0f, juce::Font::bold);
        const float textW30 = baseFont.getStringWidthFloat (quitBlinkLabel->getText());
        const int maxLabelW = juce::jmax (200, screen.getWidth() / 3 - 24);   // só 1/3 da tela
        const int startLabelW = juce::jmin (maxLabelW, (int) textW30);   // largura natural a 30pt
        const int targetLabelW = (int) (startLabelW + (double) (maxLabelW - startLabelW) * t1);

        float fontSize = textW30 > 0.0f ? 30.0f * (float) targetLabelW / textW30 : 30.0f;
        fontSize = juce::jmin (fontSize, 260.0f);

        for (int iter = 0; iter < 3; ++iter)
        {
            const float measured = juce::Font (fontSize, juce::Font::bold)
                                       .getStringWidthFloat (quitBlinkLabel->getText());
            if (measured <= (float) targetLabelW || measured <= 0.0f)
                break;
            fontSize *= (float) targetLabelW / measured * 0.98f;
        }

        const int labelW = (int) juce::Font (fontSize, juce::Font::bold)
                                 .getStringWidthFloat (quitBlinkLabel->getText()) + 16;
        const int labelH = (int) (fontSize * 1.5f) + 16;
        const int winW = labelW + 8;

        const auto fitFont = [&] (const juce::String& text, int availW, int availH)
        {
            const float w30 = baseFont.getStringWidthFloat (text);
            float f = w30 > 0.0f ? 30.0f * (float) availW / w30 * 0.99f : 30.0f;

            for (int iter = 0; iter < 3; ++iter)
            {
                const float m = juce::Font (f, juce::Font::bold).getStringWidthFloat (text);
                if (m <= (float) availW || m <= 0.0f)
                    break;
                f *= (float) availW / m * 0.99f;
            }

            return juce::jmin (f, (float) juce::jmax (30, availH) / 1.5f);
        };

        int topH = 0;
        if (t2 > 0.0)
        {
            const int availTopH = (quitPrompt->buttonsScreenY - 8 - labelH) - screen.getY() - 12;
            const float topFont = 30.0f + (fitFont (quitPrompt->topLabel.getText(), labelW, availTopH) - 30.0f) * (float) t2;
            quitPrompt->topLabel.setFont (juce::Font (topFont, juce::Font::bold));
            quitPrompt->topLabel.setVisible (true);
            topH = (int) (topFont * 1.5f) + 8;
        }
        else
        {
            quitPrompt->topLabel.setVisible (false);
        }
        quitPrompt->topLabelHeight = topH;
        quitPrompt->topEmerge = (float) t2;

        int bottomH = 0;
        if (t3 > 0.0)
        {
            const int availBotH = (screen.getBottom() - quitOriginBottom - 16) / 2;
            const float botFont = 30.0f + (fitFont (quitPrompt->bottomLabel.getText(), labelW, availBotH) - 30.0f) * (float) t3;
            quitPrompt->bottomLabel.setFont (juce::Font (botFont, juce::Font::bold));
            quitPrompt->bottomLabel.setVisible (true);
            bottomH = (int) (botFont * 1.5f) + 12;
        }
        else
        {
            quitPrompt->bottomLabel.setVisible (false);
        }
        quitPrompt->bottomLabelHeight = bottomH;
        quitPrompt->bottomEmerge = (float) t3;

        int molequeH = 0;
        if (t4 > 0.0)
        {
            const int availMolH = screen.getBottom() - quitOriginBottom - bottomH - 16;
            const float molFont = 30.0f + (fitFont (quitPrompt->molequeLabel.getText(), labelW, availMolH) - 30.0f) * (float) t4;
            quitPrompt->molequeLabel.setFont (juce::Font (molFont, juce::Font::bold));
            quitPrompt->molequeLabel.setVisible (true);
            molequeH = (int) (molFont * 1.5f) + 12;
        }
        else
        {
            quitPrompt->molequeLabel.setVisible (false);
        }
        quitPrompt->molequeLabelHeight = molequeH;
        quitPrompt->molequeEmerge = (float) t4;

        quitBlinkLabel->setFont (juce::Font (fontSize, juce::Font::bold));
        quitPrompt->mainLabelHeight = labelH;
        // Fundo preto justo: topo/fundo acompanham a posição ATUAL de cada frase.
        const int mainTopScr = quitPrompt->buttonsScreenY - 8 - labelH;
        const int topFinalScr = mainTopScr - 6 - topH;
        const int topStartScr = mainTopScr + juce::jmax (0, (labelH - topH) / 2);
        const int topCurScr = topStartScr + (int) ((topFinalScr - topStartScr) * t2);

        const int botFinalScr = quitPrompt->buttonsScreenY + 40;
        const int botStartScr = mainTopScr + juce::jmax (0, labelH - bottomH);
        const int botCurBottomScr = botStartScr + (int) ((botFinalScr - botStartScr) * t3) + bottomH;

        const int molFinalScr = quitPrompt->buttonsScreenY + 46 + bottomH;
        const int molStartScr = botFinalScr + juce::jmax (0, (bottomH - molequeH) / 2);
        const int molCurBottomScr = molStartScr + (int) ((molFinalScr - molStartScr) * t4) + molequeH;

        const int winTopScr = juce::jmin (mainTopScr, topCurScr) - 12;
        const int winBotScr = juce::jmax (quitPrompt->buttonsScreenY + 36,
                                          juce::jmax (botCurBottomScr, molCurBottomScr)) + 10;
        const int winX = screen.getCentreX() - winW / 2;
        quitPrompt->setBounds (winX, winTopScr, winW, winBotScr - winTopScr);
    }

    void finalizeQuitWithoutSaving()
    {
        quitRequested = false;
        AutoEqWindow::closeInstance();   // shutdown seguro: desliga ruído rosa e restaura snapshot
        stopRemoteShow();
        discardAutosave();   // usuário decidiu (salvar ou não): não perguntar de novo ao reabrir
        saveSessionOnExit();
        juce::JUCEApplication::getInstance()->quit();
    }

    ~MainComponent() override
    {
        localCancelled = true;   // separação local: encerra a thread antes de destruir membros
        if (localStemThread.joinable())
            localStemThread.join();

        tempoAnalysisCancelled = true;
        ++tempoAnalysisGeneration;
        if (tempoAnalysisThread.joinable())
            tempoAnalysisThread.join();

        stopRemoteShow();   // servidor fora antes de session/arrange morrerem (callbacks [this])
        MacStatusItem::remove();   // item da barra de menus do macOS
        quitAnimTimer.stopTimer();
        quitAnimTimer.owner = nullptr;

        if (settingsDialog != nullptr)
        {
            auto* d = settingsDialog.getComponent();
            settingsDialog = nullptr;
            settingsDialogOpen = false;

            if (d != nullptr)
                d->closeButtonPressed();
        }

        for (auto& extra : extraDialogs)
            if (auto* dw = extra.getComponent())
                dw->closeButtonPressed();

        extraDialogs.clear();

        for (auto& midiInput : midiInputs)
            if (midiInput != nullptr)
                midiInput->stop();

        stopTimer();
        player.onEditorClosed = nullptr;   // não chama Main durante a destruição
        saveChainsNow();
        finder.stop();
        recorder.stop();
        player.stop();
        osc.disconnect();

        if (auto* type = deviceManager.getCurrentDeviceTypeObject())
            type->removeListener (this);

        player.setPinkNoise (nullptr);   // nunca deixa ponteiro pendente no Player
        AutoEqWindow::closeInstance();   // garante shutdown seguro do AutoEQ ao destruir o MainComponent
        session.removeChangeListener (this);
        deviceManager.removeChangeListener (this);
        deviceManager.removeAudioCallback (&player);
        deviceManager.removeAudioCallback (&recorder);

        if (auto xml = deviceManager.createStateXml())
            xml->writeTo (appDataDir().getChildFile ("audio.xml"));

        if (auto xml = knownPlugins.createXml())
            xml->writeTo (appDataDir().getChildFile ("plugins.xml"));

        // Fechamento já tratado em `requestQuit`; não auto-salva projeto aqui.
        saveSessionOnExit();
        saveLayoutOnExit();   // último layout da janela/aba fica para a próxima abertura
    }

    void paint (Graphics& g) override { g.fillAll (Colour (0xff181c20)); }

    // Barra de espaço: tocar/parar sempre. Durante a gravação, para o projeto.
    // Popup ao marcar GRID: escolher subdivisão.
    void showGridSubdivisionMenu()
    {
        juce::PopupMenu m;
        const int cur = arrange.getGridSubdivisions();

        struct Opt { int id; const char* label; int sub; };
        const Opt opts[] = {
            { 1, "1/4", 1 },
            { 2, "1/8", 2 },
            { 3, "1/16", 4 },
            { 4, "1/32", 8 },
        };

        for (auto& o : opts)
            m.addItem (o.id, o.label, true, cur == o.sub);

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&gridSnapToggle),
            [this] (int result)
            {
                if (result == 1) arrange.setGridSubdivisions (1);
                else if (result == 2) arrange.setGridSubdivisions (2);
                else if (result == 3) arrange.setGridSubdivisions (4);
                else if (result == 4) arrange.setGridSubdivisions (8);
            });
    }

    // ---- Atalhos configuráveis ----
    void initShortcutDefaults()
    {
        shortcutDefs = {
            { scSaveProject,   TRANS ("Salvar projeto"),
              juce::KeyPress ('S', juce::ModifierKeys::commandModifier, 0) },
            { scSaveProjectAs, TRANS ("Salvar como..."),
              juce::KeyPress ('S', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0) },
            { scRecord,        TRANS ("Gravar / parar gravação"),
              juce::KeyPress ('R', juce::ModifierKeys::commandModifier, 0) },
            { scPlayStop,      TRANS ("Tocar / Parar"),
              juce::KeyPress (juce::KeyPress::spaceKey) },
            { scSplit,         TRANS ("Dividir no playhead"),
              juce::KeyPress ('C') },
            { scCut,           TRANS ("Recortar"),
              juce::KeyPress ('X', juce::ModifierKeys::commandModifier, 0) },
            { scCopy,          TRANS ("Copiar"),
              juce::KeyPress ('C', juce::ModifierKeys::commandModifier, 0) },
            { scPaste,         TRANS ("Colar no playhead"),
              juce::KeyPress ('V', juce::ModifierKeys::commandModifier, 0) },
            { scUndo,          TRANS ("Desfazer"),
              juce::KeyPress ('Z', juce::ModifierKeys::commandModifier, 0) },
            { scRedo,          TRANS ("Refazer"),
              juce::KeyPress ('Z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0) },
            { scGoStart,       TRANS ("Ir para o início"),
              juce::KeyPress ('H') },
            { scPrevRegion,    TRANS ("Região anterior"),
              juce::KeyPress (juce::KeyPress::leftKey) },
            { scNextRegion,    TRANS ("Próxima região"),
              juce::KeyPress (juce::KeyPress::rightKey) },
            { scMinimizeTracks, TRANS ("Minimizar/restaurar faixas"),
              juce::KeyPress ('F') },
            { scDelete,        TRANS ("Apagar seleção"),
              juce::KeyPress (juce::KeyPress::deleteKey) },
            { scNewTrack,      TRANS ("Nova faixa"),
              juce::KeyPress ('N', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0) },
            { scDuplicate,     TRANS ("Duplicar seleção"),
              juce::KeyPress ('D', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0) },
            { scFocusMixer,    TRANS ("Ir para o Mixer"),
              juce::KeyPress (juce::KeyPress::F5Key) },
            { scFocusArrange,  TRANS ("Ir para Gravação/arranjo"),
              juce::KeyPress (juce::KeyPress::F6Key) },
            { scImportAudio,   TRANS ("Importar áudio"),
              juce::KeyPress ('I', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0) },
            { scProjectInfo,   TRANS ("Informações do projeto"),
              juce::KeyPress ('I', juce::ModifierKeys::commandModifier, 0) },
        };
    }

    void loadShortcuts()
    {
        initShortcutDefaults();

        for (auto& d : shortcutDefs)
            shortcuts[d.id] = d.defaultKey;

        // Personalizados salvos em settings.xml ("id=descrição;...").
        const juce::StringArray pairs = juce::StringArray::fromTokens (settings.shortcuts, ";", "");

        for (auto pair : pairs)
        {
            pair = pair.trim();
            const int eq = pair.indexOfChar ('=');
            if (eq <= 0) continue;

            const int id = pair.substring (0, eq).getIntValue();
            if (id <= 0) continue;

            const juce::KeyPress k = juce::KeyPress::createFromDescription (pair.substring (eq + 1).trim());
            if (k.isValid())
                shortcuts[id] = k;
        }
    }

    void saveShortcuts()
    {
        juce::StringArray pairs;

        for (const auto& d : shortcutDefs)
        {
            const auto it = shortcuts.find (d.id);
            if (it != shortcuts.end() && it->second.isValid())
                pairs.add (juce::String (d.id) + "=" + it->second.getTextDescription());
        }

        settings.shortcuts = pairs.joinIntoString (";");
        settings.save();
    }

    // Evita alternar sem parar por causa do auto-repeat ao segurar a tecla.
    bool allowToggleShortcut (int id)
    {
        const auto now = juce::Time::getMillisecondCounter();

        if (id == lastToggleShortcut && now - lastToggleTime < 350)
            return false;

        lastToggleShortcut = id;
        lastToggleTime = now;
        return true;
    }

    void executeShortcut (int id)
    {
        switch (id)
        {
            case scSaveProject:   salvarProjeto(); break;
            case scSaveProjectAs: salvarProjetoComo(); break;

            case scRecord:
                if (allowToggleShortcut (id)) alternarGravacao();   // ⌘R (auto-repeat de tecla ignorado)
                break;

            case scPlayStop:
                if (! allowToggleShortcut (id)) break;
                if (recorder.isRecording())      alternarGravacao();
                else if (player.isPlaying())     pararReproducao();
                else                            alternarReproducao();
                break;

            case scSplit:  arrange.splitSelectedAtPlayhead(); break;
            case scCut:    arrange.cutSelectedClips(); break;
            case scCopy:   arrange.copySelectedClips(); break;
            case scPaste:  arrange.pasteClipsAtPlayhead(); break;
            case scUndo:   if (canUndo()) undo(); break;
            case scRedo:   if (canRedo()) redo(); break;
            case scGoStart: arrange.goToStart(); break;
            case scPrevRegion:
                if (allowToggleShortcut (id)) arrange.jumpToRegionStart (-1);   // auto-repeat não pula várias regiões
                break;
            case scNextRegion:
                if (allowToggleShortcut (id)) arrange.jumpToRegionStart (1);
                break;

            case scMinimizeTracks:
                if (allowToggleShortcut (id))
                    arrange.toggleMinimizeAllTracks();
                break;

            case scDelete: arrange.deleteSelected(); break;
            case scNewTrack: arrange.askAddNovaTracks(); break;
            case scDuplicate: arrange.duplicateSelected(); break;
            case scFocusMixer: showTab (1); break;
            case scFocusArrange: showTab (0); break;
            case scImportAudio: showAudioImportDialog (juce::Array<juce::File>()); break;
            case scProjectInfo: showProjectInfoDialog(); break;
            default: break;
        }
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        for (const auto& d : shortcutDefs)
        {
            const auto it = shortcuts.find (d.id);

            if (it != shortcuts.end() && it->second.isValid() && key == it->second)
            {
                executeShortcut (d.id);
                return true;
            }
        }

        return false;
    }

    void showShortcutsDialog()
    {
        auto* content = new ShortcutsComponent (shortcutDefs, shortcuts, [this]
        {
            saveShortcuts();
            dawMenuBar.menuItemsChanged();   // atualiza os textos do menu Atalhos
        });
        content->setSize (560, 460);

        juce::DialogWindow::LaunchOptions opts;
        WindowWiring::configureOwnedDialog (opts,
                                            { juce::String::fromUTF8 ("Atalhos"), juce::Colour (0xff2a343a), true },
                                            content, this);
        WindowWiring::launchTracked (extraDialogs, opts);   // fechado no destrutor
    }

    void resized() override
    {
        // Overlay de bloqueio do AutoEQ: acompanha o tamanho do conteúdo
        // (somente message thread; nunca toca a audio thread).
        if (autoEqLockOverlay_ != nullptr)
        {
            autoEqLockOverlay_->setBounds (getLocalBounds());
            autoEqLockLabel_->setBounds (0, 0, getWidth(), 26);
        }

        auto r = getLocalBounds().reduced (10);

        if (alertText.isNotEmpty())
        {
            alertBanner.setBounds (r.removeFromTop (30));
            r.removeFromTop (6);
        }

        // Exemplo 4 linhas: região 1–2 + projeto 3 + tabs/mutes/USB/Rede 4.
        // ---- Barra superior unificada: 52 px ----
        addAndMakeVisible (regionNameLabel);
        addAndMakeVisible (projectNameLabel);
        projectNameLabel.setFont (juce::Font (juce::Font::getDefaultMonospacedFontName(), 10.5f, juce::Font::plain));
        projectNameLabel.setColour (juce::Label::textColourId, MixerTheme::textTertiary);
        projectNameLabel.setJustificationType (juce::Justification::centredLeft);
        projectNameLabel.setMinimumHorizontalScale (0.7f);

        auto topRow = r.removeFromTop (52);
        {
            auto full = topRow.reduced (12, 0);
            auto row = full.withSizeKeepingCentre (juce::jmax (0, full.getWidth()), 30);

            tabRec.setBounds (row.removeFromLeft (85));
            row.removeFromLeft (4);
            tabMixer.setBounds (row.removeFromLeft (85));
            row.removeFromLeft (10);

            gridSnapToggle.setBounds (row.removeFromLeft (62));
            row.removeFromLeft (4);
            clickToggle.setBounds (row.removeFromLeft (108));
            row.removeFromLeft (4);
            processPluginsToggle.setBounds (row.removeFromLeft (216));

            // direita: M1..M4, USB, rede e Modo Show
            const int mgw = 56;
            for (int g = kNumMuteGroups - 1; g >= 0; --g)
                muteGroupButtons[(size_t) g]->setBounds (full.removeFromRight (mgw).reduced (1, 5));

            const bool usbOn = session.mixerUsbRecognized;
            const juce::String usbName = mixerInterfaceName.isNotEmpty() ? mixerInterfaceName : juce::String ("MR18");
            int usbW = 34;
            if (usbOn)
            {
                const juce::Font usbFont (12.0f, juce::Font::bold);
                usbW = juce::jmax (34, juce::roundToInt (usbFont.getStringWidthFloat (usbName)) + 38);
            }

            full.removeFromRight (6);
            netChip.setBounds (full.removeFromRight (34).reduced (0, 5));
            full.removeFromRight (6);
            usbChip.setBounds (full.removeFromRight (usbW).reduced (0, 5));
            full.removeFromRight (4);
            modoShowButton.setBounds (full.removeFromRight (120).reduced (0, 6));

            // centro: região/música (destaque) + projeto (subtítulo)
            auto centre = juce::Rectangle<int> (row.getX(), topRow.getY(),
                                               juce::jmax (0, full.getRight() - row.getX()),
                                               topRow.getHeight()).reduced (10, 0);
            projectNameLabel.setBounds (centre.removeFromBottom (14));
            regionNameLabel.setBounds (centre.removeFromBottom (30));
        }

        r.removeFromTop (6);

        // Rodapé de latência/IEM (26 px) no canto inferior; o transporte fica logo acima.
        latencyBar.setBounds (r.removeFromBottom (26).reduced (0, 1));

        // Barra de transporte INFERIOR: Início | Tocar | Parar | Gravar,
        // relógio grande, slider de posição e BPM/compasso à direita.
        {
            // Cores metal dos botões de transporte (Rec mantém o vermelho).
            const juce::Colour metalBg (0xff1F242E), metalOn (0xff162B38);
            for (auto* b : { &startButton, &playButton, &stopButton, &recordButton })
            {
                b->setColour (TextButton::buttonColourId, metalBg);
                b->setColour (TextButton::buttonOnColourId, metalOn);
                b->setColour (TextButton::textColourOffId, MixerTheme::textSecondary);
                b->setColour (TextButton::textColourOnId, MixerTheme::focus);
            }
            recordButton.setColour (TextButton::buttonOnColourId, juce::Colour (0xffa33a2f));   // REC vermelho
            recordButton.setColour (TextButton::textColourOffId, juce::Colour (0xffEF4444));
            recordButton.setColour (TextButton::textColourOnId,  juce::Colour (0xffEF4444));

            auto bar = r.removeFromBottom (58).reduced (0, 7);

            startButton.setBounds (bar.removeFromLeft (46).reduced (0, 3));  bar.removeFromLeft (4);
            playButton.setBounds  (bar.removeFromLeft (46).reduced (0, 3));  bar.removeFromLeft (4);
            stopButton.setBounds  (bar.removeFromLeft (46).reduced (0, 3));  bar.removeFromLeft (4);
            recordButton.setBounds(bar.removeFromLeft (46).reduced (0, 3));  bar.removeFromLeft (4);
            bar.removeFromLeft (10);

            timeLabel.setBounds (bar.removeFromLeft (130).reduced (0, 3));
            bar.removeFromLeft (10);
            timeLabel.setFont (juce::Font (juce::Font::getDefaultMonospacedFontName(), 24.0f, juce::Font::bold));
            timeLabel.setJustificationType (juce::Justification::centred);
            timeLabel.setColour (juce::Label::textColourId, juce::Colour (0xffFBBF24));
            timeLabel.setColour (juce::Label::backgroundColourId, juce::Colour (0xff14181c));

            const int infoW = 210;
            posSlider.setBounds (bar.removeFromLeft (juce::jmax (70, bar.getWidth() - infoW - 10)).reduced (0, 8));
            bar.removeFromLeft (10);
            transportInfoLabel.setBounds (bar);
        }

        auto content = r;
        // Lista de faixas (com mensagens MIDI de envio) à esquerda + arranjo integrado à direita.
        arrange.setBounds (content);
        mixer.setBounds (content);   // guia Mixer
        mixerWeb.setBounds (content);
        {
            auto c2 = content;
            // 5 espaços de plugin... plugins visíveis; canal config ao selecionar; não esconde plugins
            // Canal + plugins integrados; sem lista separada embaixo (slots no canal). 
            // Entrada/gate/comp/EQ abaixo no ChannelPanel.
            channel.setBounds (c2);   // plugins integrados aos slots; params abaixo
            plugins->setBounds (c2.reduced (40));   // popup/lista; slots integrados
        }
        // Com o popup aberto, o painel é filho do DialogWindow: não mexer nos bounds aqui.
        if (settingsPanel->getParentComponent() == this)
            settingsPanel->setBounds (content);

        applyMixerModeVisibility();

        if (currentTab == 1)
        {
            // A aba MIXER ocupa a janela inteira (o chrome antigo fica oculto);
            // o rodapé de latência/IEM fica fixo na base.
            auto mb = getLocalBounds();

            if (alertText.isNotEmpty())
                mb.removeFromTop (36);

            latencyBar.setBounds (mb.removeFromBottom (26));
            mixer.setBounds (mb);
        }
    }

private:
    // Per project: se projeto aberto, chains.xml dentro do projeto; senão global.
    File currentProjectDir;   // pasta do projeto (.mr18)
    File chainsFile() const
    {
        if (currentProjectDir.isDirectory())
            return currentProjectDir.getChildFile ("chains.xml");
        return appDataDir().getChildFile ("chains.xml");
    }

    //==========================================================================
    // Plugins salvos
    bool chainsSaveDue = false;
    int chainsSaveCountdown = 0;

    void saveChainsNow()
    {
        chainsSaveDue = false;
        chainsSaveCountdown = 0;

        if (auto xml = player.createChainsXml())
            xml->writeTo (chainsFile());
    }

    // Debounce: rajadas de mudanças (bypass, mover, colar, assinatura) viram
    // UMA escrita ~500 ms depois — createChainsXml chama getStateInformation
    // de todos os plugins, caro demais para rodar a cada clique.
    // Pontos críticos (fechar app, salvar projeto) chamam saveChainsNow().
    void saveChains()
    {
        chainsSaveDue = true;
        chainsSaveCountdown = 5;   // 5 ticks de 100 ms do timer principal
    }

    // Abrir/reabrir projeto: usa o chains.xml DA PASTA DO PROJETO; se não houver (ou estiver inválido), o global.
    void loadChainsForCurrentProject()
    {
        juce::File projectChains = chainsFile();
        juce::File globalChains = appDataDir().getChildFile ("chains.xml");
        juce::File f = projectChains.existsAsFile() ? projectChains : globalChains;

        bool restored = false;

        if (f.existsAsFile())
        {
            if (auto xml = parseXML (f))
            {
                player.restoreChains (*xml);   // limpa as cadeias antes de restaurar
                restored = true;
            }
        }

        if (! restored && f != globalChains && globalChains.existsAsFile())
        {
            if (auto xml = parseXML (globalChains))
                player.restoreChains (*xml);
        }
        else if (! restored)
        {
            // Sem arquivo válido: não herda plugins do projeto anterior.
            player.resetChains();
        }

        lastChainSignature = chainSignature();
        session.sendChangeMessage();
        aplicarRegraDaUsb();   // reaplica USB nos canais com plugins restaurados
    }

    //==========================================================================
    // Cenas de plugins (4 botões no topo do Mixer).
    // - A cena guarda o estado (parâmetros + bypass) de TODOS os plugins carregados
    //   no momento da captura; aplicar reaplica tudo de uma vez (sem carregar plugin).
    // - scenes.xml fica na pasta do projeto, junto do chains.xml (ou no appDataDir
    //   quando não há projeto aberto).
    // - O vínculo MIDI de cada botão fica nas Configurações (vale para todo projeto).
    File scenesFile() const
    {
        if (currentProjectDir.isDirectory())
            return currentProjectDir.getChildFile ("scenes.xml");

        return appDataDir().getChildFile ("scenes.xml");
    }

    void saveScenesNow()
    {
        if (auto xml = createPluginScenesXml (pluginScenes))
            xml->writeTo (scenesFile());

        arrange.repaint();   // etiquetas das cenas agendadas na timeline acompanham o nome/estado
    }

    //==========================================================================
    // Snapshot local (XML): cena OSC/rotas + cenas de plugins + parâmetros do
    // /show. Captura/restauração rodam SÓ na message thread (sem tocar na
    // thread de áudio); o arquivo é escrito de forma atômica (tmp + move).
    //==========================================================================
    File snapshotsFolder() const
    {
        auto d = appDataDir().getChildFile ("snapshots");
        d.createDirectory();
        return d;
    }

    LocalSnapshot captureLocalSnapshot()
    {
        LocalSnapshot snap;
        snap.appVersion = MR18_VERSION;
        snap.createdMs = juce::Time::currentTimeMillis();
        snap.routingState = settings.inOutRoutingState;
        snap.routingPresets = settings.inOutPresets;

        for (int i = 0; i < kNumPluginScenes; ++i)
            snap.sceneMidi[(size_t) i] = settings.sceneMidi[i];

        snap.scenes = pluginScenes;

        auto& s = snap.show;
        const auto& data = arrange.project();
        s.showMode = projectData.showMode || data.showMode;
        {
            const auto allowed = remoteShowAllowedBusIds();
            s.allowedBusIds = LocalSnapshotDetail::joinInts (std::vector<int> (allowed.begin(), allowed.end()));
        }
        s.regionEndAction = juce::jlimit (0, 3, data.regionEndAction);

        for (int idx : currentModoShowOrder())
            if (idx >= 0 && idx < (int) data.regions.size())
                s.orderRegionIds.push_back (data.regions[(size_t) idx].id);

        for (size_t i = 0; i < data.regions.size(); ++i)
            if (data.regions[i].pauseAfterSec > 0)
                s.regionPauses.push_back ({ (int) i, juce::jlimit (0, 999, data.regions[i].pauseAfterSec) });

        s.showElapsedSec = showElapsedSec;
        s.showClockStarted = showClockStarted;
        s.checkedRegions = remoteCheckedRegions;

        for (int role = 0; role < 3; ++role)
            s.quickVolumeDb[(size_t) role] = showQuickTrackVolumeDb (role);

        auto it = remoteMonitorInstances.find (remoteMonitorKey ("default"));
        if (it != remoteMonitorInstances.end())
        {
            s.screenMode = it->second.screenMode;
            s.busSelected = it->second.busSelected;
            s.monitorBus = juce::jlimit (1, MR18Osc::kMonitorTargets, it->second.bus);
            s.monitorBusVolume = juce::jlimit (0.0f, 1.0f, it->second.busVolume);
        }

        return snap;
    }

    bool applyLocalSnapshot (const LocalSnapshot& snap, juce::String& errorOut)
    {
        // Valida roteamento/presets antes de tocar em qualquer estado.
        if (snap.routingState.isNotEmpty())
        {
            XAirRouting::RoutingState st;
            if (! XAirRouting::stateFromXml (snap.routingState, st))
            {
                errorOut = juce::String::fromUTF8 ("roteamento In/Out inválido no snapshot");
                return false;
            }
        }

        if (snap.routingPresets.isNotEmpty())
        {
            auto px = juce::XmlDocument::parse (snap.routingPresets);
            if (px == nullptr || ! px->hasTagName ("presetBook"))
            {
                errorOut = juce::String::fromUTF8 ("presets In/Out inválidos no snapshot");
                return false;
            }
        }

        // Rotas / cena OSC + vínculos MIDI das cenas.
        settings.inOutRoutingState = snap.routingState;
        settings.inOutPresets = snap.routingPresets;

        for (int i = 0; i < kNumPluginScenes; ++i)
            settings.sceneMidi[i] = snap.sceneMidi[(size_t) i];

        loadSceneMidiBindings();
        settings.save();

        // Cenas de plugins (4 slots) — grava o scenes.xml do projeto atual.
        pluginScenes = snap.scenes;
        saveScenesNow();
        refreshSceneButtons();
        arrange.repaint();

        // ---- parâmetros do /show ----
        const auto& sh = snap.show;
        setRemoteShowOnlyAllowedBuses (sh.showMode);

        {
            std::set<int> ids;
            for (int id : LocalSnapshotDetail::splitInts (sh.allowedBusIds))
                if (id >= 1 && id <= MR18Osc::kMonitorTargets)
                    ids.insert (id);
            setRemoteShowAllowedBusIds (ids);
        }

        setProjectRegionEndAction (sh.regionEndAction);

        for (int role = 0; role < 3; ++role)
            setShowQuickTrackVolumeDb (role, sh.quickVolumeDb[(size_t) role]);

        // Pausas/ordem das regiões: só com o transporte remoto parado (não
        // troca a região corrente de uma sequência em andamento).
        if (! remoteSequenceActive)
        {
            auto& data = arrange.project();
            const int n = (int) data.regions.size();
            std::vector<int> newIds;
            std::vector<bool> seen ((size_t) n, false);

            for (int id : sh.orderRegionIds)
                for (int i = 0; i < n; ++i)
                    if (! seen[(size_t) i] && data.regions[(size_t) i].id == id)
                    {
                        seen[(size_t) i] = true;
                        newIds.push_back (id);
                        break;
                    }

            const bool hasOrderToApply = ! sh.orderRegionIds.empty() && ! newIds.empty();
            const bool setlistChanges = hasOrderToApply && newIds != data.setlist;

            bool pausesChange = false;
            for (const auto& p : sh.regionPauses)
                if (p.first >= 0 && p.first < n
                    && data.regions[(size_t) p.first].pauseAfterSec != juce::jlimit (0, 999, p.second))
                {
                    pausesChange = true;
                    break;
                }

            if (setlistChanges || pausesChange)
            {
                recordUndo (makeUndoState (data, session.trackDefs, arrange.getPlayhead()));

                for (const auto& p : sh.regionPauses)
                    if (p.first >= 0 && p.first < n)
                        data.regions[(size_t) p.first].pauseAfterSec = juce::jlimit (0, 999, p.second);

                if (setlistChanges)
                    data.setlist = std::move (newIds);

                projectData = data;
                projectDirty = true;
                arrange.refreshRegionSidebarOrder();

                if (remoteModoShow != nullptr)
                    remoteModoShow->rebuild (false);
            }
        }

        remoteCheckedRegions.clear();
        {
            const int n = (int) arrange.project().regions.size();
            for (int idx : sh.checkedRegions)
                if (idx >= 0 && idx < n)
                    remoteCheckedRegions.insert (idx);
        }

        if (auto* inst = remoteMonitorInstance ("default"))
        {
            inst->bus = juce::jlimit (1, MR18Osc::kMonitorTargets, sh.monitorBus);
            inst->busVolume = juce::jlimit (0.0f, 1.0f, sh.monitorBusVolume);
            inst->busSelected = sh.busSelected;
            juce::String mode = sh.screenMode;
            if (mode != "BOTH" && mode != "SHOW_ONLY" && mode != "MONITOR_ONLY")
                mode = "MONITOR_ONLY";
            if ((mode == "BOTH" || mode == "SHOW_ONLY") && ! remoteInstanceCanAccessShow ("default"))
                mode = "MONITOR_ONLY";
            inst->screenMode = mode;
        }

        showElapsedSec = juce::jmax (0.0, sh.showElapsedSec);
        showClockStarted = sh.showClockStarted;
        showClockLastMs = juce::Time::getMillisecondCounter();

        if (remoteModoShow != nullptr)
            remoteModoShow->setShowClock (showElapsedSec);

        pushShowQuickMixToUi();
        updateModoShowNowNext (player.getPositionSeconds());
        updateLatencyBar();
        return true;
    }

    void salvarSnapshotLocalComo()
    {
        const File suggested = snapshotsFolder().getChildFile (
            "snapshot-" + juce::Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S") + ".xml");

        chooser = std::make_unique<FileChooser> (juce::String::fromUTF8 ("Salvar snapshot local (XML)"),
                                                 suggested, "*.xml", true);
        chooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles
                                  | FileBrowserComponent::warnAboutOverwriting,
                              [this] (const FileChooser& fc)
                              {
                                  auto f = fc.getResult();
                                  if (f == File())
                                      return;

                                  if (! f.hasFileExtension ("xml"))
                                      f = f.withFileExtension ("xml");

                                  const auto snap = captureLocalSnapshot();

                                  if (saveLocalSnapshotFile (f, snap))
                                      status.setText (juce::String::fromUTF8 ("Snapshot local salvo em ") + f.getFullPathName(),
                                                      dontSendNotification);
                                  else
                                      status.setText (juce::String::fromUTF8 ("Não foi possível salvar o snapshot local."),
                                                      dontSendNotification);
                              });
    }

    void restaurarSnapshotLocal()
    {
        chooser = std::make_unique<FileChooser> (juce::String::fromUTF8 ("Restaurar snapshot local (XML)"),
                                                 snapshotsFolder(), "*.xml", true);
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                              [this] (const FileChooser& fc)
                              {
                                  auto f = fc.getResult();
                                  if (! f.existsAsFile())
                                      return;

                                  LocalSnapshot snap;
                                  if (! loadLocalSnapshotFile (f, snap))
                                  {
                                      status.setText (juce::String::fromUTF8 ("Snapshot local inválido: ") + f.getFileName(),
                                                      dontSendNotification);
                                      return;
                                  }

                                  juce::String err;
                                  if (applyLocalSnapshot (snap, err))
                                      status.setText (juce::String::fromUTF8 ("Snapshot local restaurado: ") + f.getFileName(),
                                                      dontSendNotification);
                                  else
                                      status.setText (juce::String::fromUTF8 ("Não foi possível restaurar o snapshot: ") + err,
                                                      dontSendNotification);
                              });
    }

    void loadScenesForCurrentProject()
    {
        for (auto& sc : pluginScenes)
            sc = {};

        const bool hasProject = currentProjectDir.isDirectory();
        const File projectScenes = currentProjectDir.getChildFile ("scenes.xml");
        const File globalScenes = appDataDir().getChildFile ("scenes.xml");
        const File f = (hasProject && projectScenes.existsAsFile()) ? projectScenes
                     : (globalScenes.existsAsFile() ? globalScenes : File());

        if (f.existsAsFile())
            if (auto xml = parseXML (f))
                restorePluginScenesFromXml (*xml, pluginScenes);

        sceneMidiLearn = -1;
        sceneMidiHeld.fill (false);
        refreshSceneButtons();
        arrange.repaint();   // cenas agendadas na timeline (propaganda do projeto aberto)
    }

    void loadSceneMidiBindings()
    {
        for (int i = 0; i < kNumPluginScenes; ++i)
            sceneMidiBindings[(size_t) i] = SceneMidiBinding::fromString (settings.sceneMidi[i]);

        sceneMidiHeld.fill (false);
    }

    void refreshSceneButtons()
    {
        for (int i = 0; i < kNumPluginScenes; ++i)
        {
            const auto& sc = pluginScenes[(size_t) i];
            const auto& bind = sceneMidiBindings[(size_t) i];
            const bool filled = ! sc.steps.empty();
            const bool learning = (sceneMidiLearn == i);

            juce::String label, tip;

            if (learning)
            {
                label = juce::String::fromUTF8 ("Ouvindo MIDI");
                tip = juce::String::fromUTF8 ("MIDI Learn da cena ") + juce::String (i + 1)
                    + juce::String::fromUTF8 (": envie um CC ou Note On do controlador.\n"
                                              "Clique direito no botão para cancelar.");
            }
            else
            {
                const juce::String fullName = sc.name.isNotEmpty()
                                                  ? sc.name
                                                  : juce::String::fromUTF8 ("Cena ") + juce::String (i + 1);

                label = fullName;

                if (label.length() > 13)
                    label = label.substring (0, 12) + juce::String::fromUTF8 ("…");

                tip = fullName;

                if (filled)
                    tip << "\n" << juce::String ((int) sc.steps.size())
                        << juce::String::fromUTF8 (" plugin(s) — clique: aplica a cena");
                else
                    tip << juce::String::fromUTF8 (" (vazia) — clique direito → Capturar estado atual");

                if (bind.isValid())
                    tip << "\nMIDI: " << bind.describe();

                tip << juce::String::fromUTF8 ("\nClique direito: capturar, renomear, MIDI Learn");
            }

            mixer.setScene (i, label, tip, filled || learning);
        }
    }

    // Aplica a cena: estado + bypass de cada plugin capturado, tudo de uma vez.
    void triggerPluginScene (int i)
    {
        if (! juce::isPositiveAndBelow (i, kNumPluginScenes))
            return;

        const auto& sc = pluginScenes[(size_t) i];

        if (sc.steps.empty())
        {
            status.setText (juce::String::fromUTF8 ("Cena ") + juce::String (i + 1)
                                + juce::String::fromUTF8 (" está vazia — clique direito no botão para capturar o estado atual dos plugins."),
                            juce::dontSendNotification);
            return;
        }

        const auto res = player.applyPluginScene (sc.steps);

        mixer.flashScene (i);
        session.sendChangeMessage();   // atualiza indicadores de bypass/estado nos painéis

        if (res.applied > 0)
            saveChains();   // persiste o estado atual (debounce, como o bypass manual)

        juce::String msg = juce::String::fromUTF8 ("Cena '") + sc.name + juce::String::fromUTF8 ("' aplicada: ")
                         + juce::String (res.applied) + juce::String::fromUTF8 (" plugin(s)");

        if (res.skipped > 0)
            msg << juce::String::fromUTF8 (" · ") << juce::String (res.skipped)
                << juce::String::fromUTF8 (" ignorado(s) (slot vazio ou plugin diferente)");

        status.setText (msg, juce::dontSendNotification);
    }

    //----------------------------------------------------------------------
    // Cenas agendadas na timeline (pista MIDI): disparo durante reprodução/gravação.
    // Chamadas na message thread. `armSceneSchedule` fixa o ponto de partida
    // real (região/playhead); o timer de 30 Hz chama processScheduledPluginScenes.
    void armSceneSchedule (double startSec)
    {
        sceneSchedule.wasActive = false;
        sceneSchedule.lastPos = juce::jmax (0.0, startSec);
    }

    void processScheduledPluginScenes (double pos)
    {
        const bool active = player.isPlaying() || recorder.isRecording();

        std::vector<PluginSceneTrigger> cues;

        for (const auto& td : session.trackDefs)
            for (const auto& trig : td.sceneTriggers)
                cues.push_back (trig);

        const auto due = advanceSceneSchedule (sceneSchedule, active, pos,
                                               regionPlaying, regionStart, regionEnd, cues);

        for (int scene : due)
            triggerPluginScene (scene);
    }

    void showPluginSceneMenu (int i)
    {
        if (! juce::isPositiveAndBelow (i, kNumPluginScenes))
            return;

        const auto& sc = pluginScenes[(size_t) i];
        const auto& bind = sceneMidiBindings[(size_t) i];

        juce::PopupMenu menu;

        if (sceneMidiLearn == i)
        {
            menu.addItem (1, juce::String::fromUTF8 ("Cancelar MIDI Learn"));
        }
        else
        {
            menu.addItem (2, juce::String::fromUTF8 ("Capturar estado atual..."));
            menu.addItem (3, juce::String::fromUTF8 ("Renomear cena..."), ! sc.steps.empty());
            menu.addItem (4, bind.isValid() ? juce::String::fromUTF8 ("Aprender MIDI (trocar vínculo)...")
                                            : juce::String::fromUTF8 ("Aprender MIDI..."));

            if (bind.isValid())
                menu.addItem (5, juce::String::fromUTF8 ("Remover vínculo MIDI (") + bind.describe() + ")");

            menu.addSeparator();
            menu.addItem (7, juce::String::fromUTF8 ("Aplicar cena agora"), ! sc.steps.empty());
            menu.addItem (6, juce::String::fromUTF8 ("Limpar cena"), ! sc.steps.empty());
        }

        juce::Component::SafePointer<MainComponent> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withStandardItemHeight (27).withMousePosition(),
                            [safe, i] (int result)
                            {
                                if (safe == nullptr || result <= 0)
                                    return;

                                switch (result)
                                {
                                    case 1: safe->cancelSceneMidiLearn(); break;
                                    case 2: safe->promptCapturePluginScene (i); break;
                                    case 3: safe->promptRenamePluginScene (i); break;
                                    case 4: safe->startSceneMidiLearn (i); break;
                                    case 5: safe->clearSceneMidiBinding (i); break;
                                    case 6: safe->confirmClearPluginScene (i); break;
                                    case 7: safe->triggerPluginScene (i); break;
                                    default: break;
                                }
                            });
    }

    void promptCapturePluginScene (int i)
    {
        if (! juce::isPositiveAndBelow (i, kNumPluginScenes))
            return;

        std::vector<PluginSceneStep> steps;

        if (! player.capturePluginScene (steps))
        {
            juce::AlertWindow::showMessageBoxAsync (
                juce::AlertWindow::InfoIcon,
                juce::String::fromUTF8 ("Cenas de plugins"),
                juce::String::fromUTF8 ("Nenhum plugin carregado para capturar.\n\n"
                                        "Carregue os plugins nos canais, deixe o som do jeito que você quer "
                                        "e capture a cena de novo."));
            return;
        }

        auto* aw = new juce::AlertWindow (
            juce::String::fromUTF8 ("Capturar cena ") + juce::String (i + 1),
            juce::String::fromUTF8 ("A cena guarda o estado atual (parâmetros + bypass) de ")
                + juce::String ((int) steps.size())
                + juce::String::fromUTF8 (" plugin(s) carregado(s).\n"
                                          "Depois, um clique no botão ou o gatilho MIDI reaplica tudo."),
            juce::AlertWindow::QuestionIcon);

        const juce::String suggested = pluginScenes[(size_t) i].name.isNotEmpty()
                                           ? pluginScenes[(size_t) i].name
                                           : juce::String::fromUTF8 ("Cena ") + juce::String (i + 1);

        aw->addTextEditor ("name", suggested, juce::String::fromUTF8 ("Nome da cena (aparece no botão)"), false);
        aw->addButton (juce::String::fromUTF8 ("Capturar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        aw->addButton (juce::String::fromUTF8 ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));

        juce::Component::SafePointer<MainComponent> safe (this);
        aw->enterModalState (true,
            juce::ModalCallbackFunction::create ([safe, aw, i, steps = std::move (steps)] (int result) mutable
            {
                if (result == 1 && safe != nullptr)
                {
                    auto& sc = safe->pluginScenes[(size_t) i];
                    const auto typed = aw->getTextEditorContents ("name").trim();
                    sc.name = typed.isNotEmpty() ? typed
                                                 : (juce::String::fromUTF8 ("Cena ") + juce::String (i + 1));
                    sc.steps = std::move (steps);
                    safe->saveScenesNow();
                    safe->refreshSceneButtons();
                    safe->status.setText (juce::String::fromUTF8 ("Cena '") + sc.name
                                              + juce::String::fromUTF8 ("' capturada: ")
                                              + juce::String ((int) sc.steps.size())
                                              + juce::String::fromUTF8 (" plugin(s)"),
                                          juce::dontSendNotification);
                }

                delete aw;
            }),
            false);
    }

    void promptRenamePluginScene (int i)
    {
        if (! juce::isPositiveAndBelow (i, kNumPluginScenes))
            return;

        auto* aw = new juce::AlertWindow (juce::String::fromUTF8 ("Renomear cena"),
                                          juce::String::fromUTF8 ("Nome do botão da cena ") + juce::String (i + 1) + ":",
                                          juce::AlertWindow::QuestionIcon);

        aw->addTextEditor ("name", pluginScenes[(size_t) i].name, juce::String::fromUTF8 ("Nome da cena"), false);
        aw->addButton (juce::String::fromUTF8 ("Salvar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        aw->addButton (juce::String::fromUTF8 ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));

        juce::Component::SafePointer<MainComponent> safe (this);
        aw->enterModalState (true,
            juce::ModalCallbackFunction::create ([safe, aw, i] (int result)
            {
                if (result == 1 && safe != nullptr && ! safe->pluginScenes[(size_t) i].steps.empty())
                {
                    auto& sc = safe->pluginScenes[(size_t) i];
                    const auto typed = aw->getTextEditorContents ("name").trim();
                    sc.name = typed.isNotEmpty() ? typed
                                                 : (juce::String::fromUTF8 ("Cena ") + juce::String (i + 1));
                    safe->saveScenesNow();
                    safe->refreshSceneButtons();
                }

                delete aw;
            }),
            false);
    }

    void confirmClearPluginScene (int i)
    {
        if (! juce::isPositiveAndBelow (i, kNumPluginScenes))
            return;

        const auto name = pluginScenes[(size_t) i].name.isNotEmpty()
                              ? pluginScenes[(size_t) i].name
                              : juce::String::fromUTF8 ("Cena ") + juce::String (i + 1);

        juce::Component::SafePointer<MainComponent> safe (this);
        juce::AlertWindow::showOkCancelBox (
            juce::AlertWindow::QuestionIcon,
            juce::String::fromUTF8 ("Limpar cena"),
            juce::String::fromUTF8 ("Limpar a cena '") + name + juce::String::fromUTF8 ("'?\n"
                                        "Só os estados guardados na cena são apagados; os plugins continuam como estão."),
            juce::String::fromUTF8 ("Limpar"),
            juce::String::fromUTF8 ("Cancelar"),
            nullptr,
            juce::ModalCallbackFunction::create ([safe, i] (int result)
            {
                if (safe == nullptr || result == 0)
                    return;

                safe->pluginScenes[(size_t) i] = {};
                safe->saveScenesNow();
                safe->refreshSceneButtons();
            }));
    }

    void startSceneMidiLearn (int i)
    {
        if (! juce::isPositiveAndBelow (i, kNumPluginScenes))
            return;

        sceneMidiLearn = i;
        sceneMidiHeld.fill (false);
        refreshSceneButtons();
        status.setText (juce::String::fromUTF8 ("MIDI Learn — cena ") + juce::String (i + 1)
                            + juce::String::fromUTF8 (": envie um CC ou Note On do controlador (clique direito no botão para cancelar)."),
                        juce::dontSendNotification);
    }

    void cancelSceneMidiLearn()
    {
        if (sceneMidiLearn < 0)
            return;

        sceneMidiLearn = -1;
        refreshSceneButtons();
        status.setText (juce::String::fromUTF8 ("MIDI Learn cancelado."), juce::dontSendNotification);
    }

    void clearSceneMidiBinding (int i)
    {
        if (! juce::isPositiveAndBelow (i, kNumPluginScenes))
            return;

        sceneMidiBindings[(size_t) i] = {};
        settings.sceneMidi[i] = {};
        settings.save();
        sceneMidiHeld.fill (false);
        refreshSceneButtons();
        status.setText (juce::String::fromUTF8 ("Vínculo MIDI removido da cena ") + juce::String (i + 1),
                        juce::dontSendNotification);
    }

    void bindSceneMidi (int i, const SceneMidiBinding& binding)
    {
        if (! juce::isPositiveAndBelow (i, kNumPluginScenes) || ! binding.isValid())
            return;

        // Um mesmo CC/nota não dispara duas cenas: se já era de outro botão, passa para este.
        for (int j = 0; j < kNumPluginScenes; ++j)
        {
            if (j == i)
                continue;

            if (sceneMidiBindings[(size_t) j].toString() == binding.toString())
            {
                sceneMidiBindings[(size_t) j] = {};
                settings.sceneMidi[j] = {};
            }
        }

        sceneMidiBindings[(size_t) i] = binding;
        settings.sceneMidi[i] = binding.toString();
        settings.save();
        sceneMidiLearn = -1;
        sceneMidiHeld.fill (false);
        refreshSceneButtons();
        mixer.flashScene (i);
        status.setText (juce::String::fromUTF8 ("MIDI Learn — cena ") + juce::String (i + 1)
                            + juce::String::fromUTF8 (" ligada a ") + binding.describe(),
                        juce::dontSendNotification);
    }

    // Gatilhos MIDI das cenas. Retorna true se a mensagem era de alguma cena (consumida).
    // CC: dispara ao passar de 64 e só rearma quando volta abaixo de 64.
    // Note On (velocity > 0): dispara na nota.
    bool handleSceneMidiTrigger (const juce::MidiMessage& msg)
    {
        bool matched = false;

        if (msg.isController())
        {
            const int ch = msg.getChannel();
            const int cc = msg.getControllerNumber();
            const bool pressed = msg.getControllerValue() >= 64;

            for (int i = 0; i < kNumPluginScenes; ++i)
            {
                const auto& b = sceneMidiBindings[(size_t) i];

                if (b.type != SceneMidiBinding::Type::Cc || b.channel != ch || b.number != cc)
                    continue;

                matched = true;
                const bool fire = pressed && ! sceneMidiHeld[(size_t) i];
                sceneMidiHeld[(size_t) i] = pressed;

                if (fire)
                    triggerPluginScene (i);
            }
        }
        else if (msg.isNoteOn())
        {
            const int ch = msg.getChannel();
            const int note = msg.getNoteNumber();

            for (int i = 0; i < kNumPluginScenes; ++i)
            {
                const auto& b = sceneMidiBindings[(size_t) i];

                if (b.type != SceneMidiBinding::Type::Note || b.channel != ch || b.number != note)
                    continue;

                matched = true;
                triggerPluginScene (i);
            }
        }

        return matched;
    }

    String chainSignature()
    {
        String s;

        for (int i = 0; i < kNumChannels; ++i)
            s << session[i].chain.size() << ",";

        return s;
    }

    //==========================================================================
    // Busca e conexão automática da mesa
    void gerenciarBusca()
    {
        if (! settings.autoDiscover)
        {
            if (finder.isRunning())
                finder.stop();

            return;
        }

        if (session.oscConnected)
        {
            if (finder.isRunning())
                finder.stop();
        }
        else if (! osc.isActive() || osc.hasTimedOut())
        {
            if (! finder.isRunning())
            {
                discoveredConsoles.clear();   // varredura nova: lista zerada
                consoleChooserOpen = false;
                finder.start();
            }
        }
    }

    // Console encontrado na rede: 1 = conecta direto; ≥2 = menu para escolher.
    void aoEncontrarConsole (const ConsoleDiscovery::Found& f)
    {
        if (session.oscConnected)
            return;

        if (osc.isActive() && ! osc.hasTimedOut())
            return;   // já está tentando conectar

        if (ConsoleDiscovery::addUniqueFound (discoveredConsoles, f))
        {
            status.setText (TRANS ("Console encontrado na rede:") + " " + f.name
                            + " (" + f.model + " @ " + f.ip + ")", dontSendNotification);

            if (discoveredConsoles.size() == 1)
                conectarConsole (f);
            else if (! consoleChooserOpen)
                mostrarSeletorConsole();
        }
    }

    void conectarConsole (const ConsoleDiscovery::Found& f)
    {
        if (osc.isActive())
            osc.disconnect();

        settings.mixerIp = f.ip;
        settings.save();
        mixer.setIp (f.ip);
        remoteConsoleName = f.name;
        remoteConsoleModel = f.model;
        remoteConsoleIp = f.ip;
        mixer.conectar();
        finder.stop();

        status.setText (TRANS ("Mesa encontrada na rede:") + " " + f.name + " (" + f.ip + ")", dontSendNotification);
    }

    // ≥2 consoles na rede: menu para o usuário escolher qual conectar.
    void mostrarSeletorConsole()
    {
        consoleChooserOpen = true;

        PopupMenu menu;
        menu.addSectionHeader (TRANS ("Consoles encontrados — escolha um:"));

        for (int i = 0; i < (int) discoveredConsoles.size(); ++i)
        {
            const auto& f = discoveredConsoles[(size_t) i];
            auto label = (f.model.isEmpty() ? TRANS ("Console") : f.model) + "  —  " + f.ip;

            if (f.profile != nullptr && f.profile->isExperimental())
                label += "  (" + juce::String::fromUTF8 ("experimental, somente leitura") + ")";
            else if (f.profile == nullptr || ! f.profile->controlSupported)
                label += TRANS ("  (controle em breve)");

            menu.addItem (label, [this, i]
            {
                consoleChooserOpen = false;
                conectarConsole (discoveredConsoles[(size_t) i]);
            });
        }

        menu.addItem (TRANS ("Cancelar"), [] {});

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&netChip),
                            [this] (int) { consoleChooserOpen = false; });
    }

    // Clique no chip de rede: status atual + opções de console.
    void mostrarMenuConsole()
    {
        PopupMenu menu;
        menu.addSectionHeader (remoteConsoleModel.isEmpty()
                                ? TRANS ("Console: nenhum conectado")
                                : TRANS ("Console") + ": " + remoteConsoleModel + "  @  " + remoteConsoleIp);

        if (! discoveredConsoles.empty())
        {
            menu.addSectionHeader (TRANS ("Encontrados na rede:"));

            for (int i = 0; i < (int) discoveredConsoles.size(); ++i)
            {
                const auto& f = discoveredConsoles[(size_t) i];
                menu.addItem (f.model + "  —  " + f.ip, [this, i]
                {
                    consoleChooserOpen = false;
                    conectarConsole (discoveredConsoles[(size_t) i]);
                });
            }
        }

        menu.addSectionHeader (TRANS ("Ações:"));

        menu.addItem (TRANS ("Procurar na rede..."), [this]
        {
            discoveredConsoles.clear();
            consoleChooserOpen = false;

            if (osc.isActive())
                osc.disconnect();

            const auto* prof = profileForModel (remoteConsoleModel);
            finder.addProbeTarget (settings.mixerIp, prof != nullptr ? prof->udpPort : 10024);
            finder.start();

            status.setText (TRANS ("Procurando consoles na rede..."), dontSendNotification);
        });

        menu.addItem (TRANS ("Conectar último IP"), [this]
        {
            if (settings.mixerIp.isEmpty())
                return;

            ConsoleDiscovery::Found f;
            f.ip    = settings.mixerIp;
            f.model = remoteConsoleModel;
            f.name  = remoteConsoleName;
            f.profile = profileForModel (f.model);
            f.port  = f.profile != nullptr ? f.profile->udpPort : 10024;
            conectarConsole (f);
        });

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&netChip));
    }

    //==========================================================================
    void showTab (int t)
    {
        if (t == 2 && ! session.mixerUsbRecognized)   // Plugins precisa USB
            t = 0;

        currentTab = t;
        settings.lastMainTab = t;   // lembra a aba na próxima abertura
        arrange.setVisible (t == 0);
        mixer.setVisible (t == 1);           // Mixer: skin genérica nativa
        mixerWeb.setVisible (false);         // skin custom HTML mantida no código, mas não exibida
        channel.setVisible (t == 2);         // ChannelPanel para Plugins (aba Plugins)

        tabRec.setToggleState (t == 0, dontSendNotification);
        tabMixer.setToggleState (t == 1, dontSendNotification);

        mixer.setActiveTab (t);
        applyMixerModeVisibility();
        resized();   // a aba Mixer ocupa a janela inteira
    }

    // Na aba MIXER o mixer ocupa a janela toda (top bar, strips e painel inferior
    // têm layout próprio); o chrome antigo é ocultado e volta nas outras abas.
    void applyMixerModeVisibility()
    {
        const bool m = (currentTab == 1);

        auto show = [m] (juce::Component* c)
        {
            if (c != nullptr)
                c->setVisible (! m);
        };

        for (auto* c : std::initializer_list<juce::Component*> { &regionNameLabel, &projectNameLabel,
                         &gridSnapToggle, &clickToggle, &processPluginsToggle,
                         &tabRec, &tabMixer, &netChip, &usbChip, &modoShowButton,
                         &startButton, &playButton, &stopButton, &recordButton,
                         &timeLabel, &posSlider, &transportInfoLabel,
                         &status, &cpuMemLabel })
            show (c);

        for (auto& b : muteGroupButtons)
            show (b.get());

        if (m)
        {
            trackList.setVisible (false);
            arrange.setVisible (false);
            channel.setVisible (false);
            mixerWeb.setVisible (false);
        }
    }

    // Configurações (MR18 DAW -> Configurações): popup flutuante centralizado,
    // sem substituir a tela/guia atual da janela principal.
    // O settingsPanel vai como conteúdo NON-OWNED: ao fechar (Esc/fechar),
    // o DialogWindow é destruído mas o painel não — o timer o devolve como
    // filho oculto da janela principal e salva as configurações.
    void showSettingsDialog()
    {
        if (settingsPanel == nullptr)
            return;

        if (settingsDialog != nullptr)
        {
            settingsDialog->toFront (true);   // já aberto: só traz à frente
            return;
        }

        settingsPanel->setSize (820, 620);

        juce::DialogWindow::LaunchOptions opts;
        WindowWiring::configureNonOwnedDialog (opts,
                                               { TRANS ("Configurações"), juce::Colour (0xff22282e), true },
                                               settingsPanel.get(), this);

        settingsDialog = opts.launchAsync();
        settingsDialogOpen = true;
    }

    // AutoEQ (MR18 DAW -> AutoEQ): janela não-modal, redimensionável, singleton.
    // O ruído rosa é injetado no Player (thread de áudio) via attach/detach.
    void showAutoEqWindow()
    {
        auto* win = AutoEqWindow::getInstance();

        if (win == nullptr)
            return;

        win->onPinkNoiseAttached = [safe = juce::Component::SafePointer<MainComponent> (this)]
                                   (PinkNoiseGenerator& noise)
        {
            if (safe != nullptr)
                safe->player.setPinkNoise (&noise);
        };

        win->onPinkNoiseDetached = [safe = juce::Component::SafePointer<MainComponent> (this)]
        {
            if (safe != nullptr)
                safe->player.setPinkNoise (nullptr);
        };

        win->onPrepare = [safe = juce::Component::SafePointer<MainComponent> (this)]
        {
            if (safe != nullptr)
                safe->prepareAutoEq();
        };

        win->onShutdownRestore = [safe = juce::Component::SafePointer<MainComponent> (this)]
        {
            if (safe != nullptr)
                safe->restoreAutoEqSnapshot();
        };

        // Bloqueio modal por etapa (segurança + comparativo A/B): Etapas 1–3
        // bloqueiam a interação com a janela principal (overlay transparente
        // que consome cliques/foco — SEM runModalLoop, sem I/O/lock/aloc na
        // thread de áudio); Etapa 4 libera (play/pause + A/B); fechar (X /
        // Aplicar e fechar / Quit / erro) restaura IMEDIATAMENTE.
        win->onMainLockChanged = [safe = juce::Component::SafePointer<MainComponent> (this)]
        (bool locked)
        {
            if (safe != nullptr)
                safe->setAutoEqMainLock (locked);
        };

        // Captura do canal RTA: Player::copyRtaSamples lê só atomics do ring
        // buffer (seguro na message thread; nada de lock/I/O na thread de áudio).
        // Usa SEMPRE o canal de medição atualmente selecionado na janela
        // (model_.rtaChannel()) — assim o VU meter oscila já na ETAPA 1 (ao
        // escolher o canal + ativar 48V), e não só a partir da Etapa 2 (quando
        // autoEqRtaChannel seria atualizado só então).
        win->onFetchRtaSamples = [safe = juce::Component::SafePointer<MainComponent> (this)]
                                 (float* dest, int n) -> int
        {
            if (safe == nullptr || dest == nullptr || n <= 0)
                return 0;

            int ch = safe->autoEqRtaChannel;

            if (auto* w = AutoEqWindow::getExistingInstance())
            {
                const int live = w->getRtaChannel();   // canal vivo escolhido na Etapa 1

                if (live < 0)
                    return 0;   // Input em Off: NENHUMA leitura de microfone

                ch = live;
            }

            if (ch < 0 || ch >= kNumChannels)
                return 0;

            safe->player.copyRtaSamples (ch, dest, n);
            return n;
        };

        // Referência do ruído rosa efetivamente ENVIADO (ring lock-free do
        // Player, escrito na audio thread por injectPinkNoise). Compara o
        // sinal enviado com o captado pelo microfone no gráfico RTA.
        win->onFetchReferenceSamples = [safe = juce::Component::SafePointer<MainComponent> (this)]
                                       (float* dest, int n) -> int
        {
            if (safe == nullptr || dest == nullptr || n <= 0)
                return 0;

            safe->player.copyPinkNoiseReferenceSamples (dest, n);
            return n;
        };

        // +48V manual do canal RTA (botão 48V na Etapa 1/2): lê o estado REAL
        // conhecido do OSC (readback confirmado pela mesa via xremote/query
        // /headamp/NN/phantom > último valor enviado/cacheado na sessão) e, no
        // clique, envia SOMENTE /headamp/NN/phantom (pPhantom, Conv::Int 0/1)
        // para canal físico 1..16 (índice 0..15). Aux estéreo não tem pré-
        // amplificador → não envia nada; a janela mostra o aviso.
        win->onGetPhantom = [safe = juce::Component::SafePointer<MainComponent> (this)]
                            (int ch) -> bool
        {
            if (safe == nullptr || ch < 0 || ch >= 16)
                return false;

            bool on = false, confirmed = false;
            safe->osc.phantomState (ch, on, confirmed);
            return on;
        };

        // true quando o +48V exibido é confirmação de hardware (readback da
        // mesa); false = último valor enviado/cacheado, sem confirmação.
        win->onGetPhantomConfirmed = [safe = juce::Component::SafePointer<MainComponent> (this)]
                                     (int ch) -> bool
        {
            if (safe == nullptr || ch < 0 || ch >= 16)
                return false;

            bool on = false, confirmed = false;
            safe->osc.phantomState (ch, on, confirmed);
            return confirmed;
        };

        // Troca de canal (Etapa 1) / reabertura: pede a LEITURA do +48V do
        // canal (query OSC /headamp/NN/phantom). Nunca dispara SET automático.
        // Input em Off (ch < 0) ou canal sem pré (Aux estéreo): nada é pedido.
        win->onRequestPhantomState = [safe = juce::Component::SafePointer<MainComponent> (this)]
                                     (int ch)
        {
            if (safe == nullptr || ch < 0 || ch >= 16)
                return;

            safe->osc.requestPhantomState (ch);
        };

        // ---- Slot de FX: aplicação DIRETA na Midas MR18 (Stereo/Dual
        // Graphic EQ com insert automático na saída selecionada). Endereços
        // OSC verificados na família X-Air/MR18: /fx/N/type, /fx/N/par/NN e
        // /lr|/bus/insert/{sel,on}. UDP fire-and-forget: sendFxSet devolve
        // false com OSC inativo e a janela registra o endereço EXATO falho no
        // badge (nunca finge sucesso). ----
        win->onSendFxStep = [safe = juce::Component::SafePointer<MainComponent> (this)]
                            (const juce::String& address, float value, bool asInt) -> bool
        {
            if (safe == nullptr)
                return false;

            return safe->osc.sendFxSet (address, value, asInt);
        };

        // Readback do slot FX (tipo + bandas + insert): snapshot de Restore e
        // confirmação após Aplicar. Fila dedicada drenada no timer do OSC.
        win->onRequestFxState = [safe = juce::Component::SafePointer<MainComponent> (this)]
                                (int fxSlot, int bandParCount, int targetBusIndex)
        {
            if (safe == nullptr)
                return;

            safe->osc.requestFxState (fxSlot, bandParCount, targetBusIndex);
        };

        // Valor de readback em cache (true somente quando a mesa respondeu).
        win->onGetFxValue = [safe = juce::Component::SafePointer<MainComponent> (this)]
                            (const juce::String& address, float& value) -> bool
        {
            if (safe == nullptr)
                return false;

            return safe->osc.getFxValue (address, value);
        };

        // Mute/de-mute de canal físico: isolamento do par USB estéreo de
        // reprodução (canais 17/18) na medição Dual (L e R separados).
        win->onSetChannelMute = [safe = juce::Component::SafePointer<MainComponent> (this)]
                                (int ch, bool muted) -> bool
        {
            if (safe == nullptr || ch < 0 || ch >= kNumChannels)
                return false;

            safe->session[ch].muted = muted;
            safe->osc.sendMute (ch, muted);
            safe->session.sendChangeMessage();
            return true;
        };

        win->onSetPhantom = [safe = juce::Component::SafePointer<MainComponent> (this)]
                            (int ch, bool on) -> bool
        {
            if (safe == nullptr || ch < 0 || ch >= 16)
                return false;

            safe->session[ch].p[(size_t) pPhantom] = on ? 1.0 : 0.0;
            safe->osc.sendParam (ch, pPhantom, on ? 1.0 : 0.0);   // /headamp/NN/phantom
            safe->session.sendChangeMessage();
            return true;
        };

        // Ganho do canal de medição (Input (microfone)): controle manual
        // separado do nível do ruído rosa. Único endereço OSC auditado:
        // /headamp/NN/gain (pGain, Conv::Lin, -12..+60 dB), canal físico 1..16.
        // O Auto-Gain da janela também aplica o ganho por este callback.
        win->onGetMeasurementGain = [safe = juce::Component::SafePointer<MainComponent> (this)]
                                    (int ch) -> double
        {
            if (safe == nullptr || ch < 0 || ch >= 16)
                return 0.0;

            return safe->session[ch].p[(size_t) pGain];
        };

        win->onSetMeasurementGain = [safe = juce::Component::SafePointer<MainComponent> (this)]
                                    (int ch, double gainDb) -> bool
        {
            if (safe == nullptr || ch < 0 || ch >= 16)
                return false;

            const double v = juce::jlimit (paramDef (pGain).lo, paramDef (pGain).hi, gainDb);
            safe->session[ch].p[(size_t) pGain] = v;
            safe->osc.sendParam (ch, pGain, v);   // /headamp/NN/gain
            safe->session.sendChangeMessage();
            return true;
        };

        // ---- GEQ NATIVO (Main LR / Bus 1–6) — destino PRIMÁRIO do AutoEQ.
        // Endereços OSC reais, confirmados por sonda em hardware (MR18V2 fw
        // 1.26): /lr|/bus/N/{eq/on, eq/mode, geq/<banda>, insert/on}. O Slot FX
        // (callbacks onSendFxStep etc.) fica como destino secundário. ----
        win->onSendEqSet = [safe = juce::Component::SafePointer<MainComponent> (this)]
                           (const juce::String& address, float value, bool asInt) -> bool
        {
            if (safe == nullptr)
                return false;

            return safe->osc.sendEqSet (address, value, asInt);
        };

        win->onRequestOutputEqState = [safe = juce::Component::SafePointer<MainComponent> (this)]
                                      (int busIndex)
        {
            if (safe == nullptr)
                return;

            safe->osc.requestOutputEqState (busIndex);
        };

        win->onGetOutputEqValue = [safe = juce::Component::SafePointer<MainComponent> (this)]
                                  (const juce::String& address, float& value) -> bool
        {
            if (safe == nullptr)
                return false;

            return safe->osc.getOutputEqValue (address, value);
        };

        // Modelo da mesa (do /xinfo): bloqueia o destino nativo em X32/M32.
        win->onGetConsoleModel = [safe = juce::Component::SafePointer<MainComponent> (this)]
                                 () -> juce::String
        {
            if (safe == nullptr)
                return {};

            return safe->osc.getConsoleModel();
        };

        // Persistência do snapshot nativo em AppSettings (recuperação pós-queda):
        // gravado ANTES de zerar o GEQ para medir; limpo após restaurar ou
        // confirmar a correção.
        win->onPersistNativeSnapshot = [safe = juce::Component::SafePointer<MainComponent> (this)]
                                       (const juce::String& snap)
        {
            if (safe == nullptr)
                return;

            safe->settings.autoEqNativeSnapshot = snap;
            safe->settings.save();
        };

        win->onClearNativeSnapshot = [safe = juce::Component::SafePointer<MainComponent> (this)]
                                     ()
        {
            if (safe == nullptr)
                return;

            if (! safe->settings.autoEqNativeSnapshot.isEmpty())
            {
                safe->settings.autoEqNativeSnapshot = {};
                safe->settings.save();
            }
        };

        win->reopen();   // visível + Etapa 1 (reabre mesmo após fechamento)
        win->toFront (true);
    }

    // Recuperação pós-queda (AutoEQ GEQ nativo): se settings.autoEqNativeSnapshot
    // traz um snapshot completo persistido ANTES de zerar o GEQ para medir e o
    // app caiu (sem restaurar/confirmar), oferece restaurar na próxima abertura.
    // Após restaurar ou descartar, o campo é limpo (a janela AutoEQ também limpa
    // via onClearNativeSnapshot ao restaurar/confirmar).
    void offerRecoverNativeSnapshot()
    {
        if (settings.autoEqNativeSnapshot.isEmpty())
            return;

        const auto snap = autoEqNativeSnapshotFromString (settings.autoEqNativeSnapshot);

        if (! snap.isComplete())
        {
            // Snapshot incompleto/corrompido: descarta (não oferece restaurar um
            // estado desconhecido — nunca presumir flat).
            settings.autoEqNativeSnapshot = {};
            settings.save();
            return;
        }

        const auto outName = snap.busIndex < 0
                                 ? juce::String::fromUTF8 ("Main LR")
                                 : juce::String::fromUTF8 ("Bus ") + juce::String (snap.busIndex + 1);

        auto opts = juce::MessageBoxOptions()
            .withTitle (TRANS ("AutoEQ — recuperação após queda"))
            .withMessage (TRANS ("O AutoEQ deixou o GEQ nativo da saída ") + outName
                          + TRANS (" alterado (zerado para medir) e o app foi fechado antes de restaurar.\n\n")
                          + TRANS ("Restaurar o EQ anterior agora?"))
            .withButton (TRANS ("Restaurar"))
            .withButton (TRANS ("Descartar"));

        auto safeThis = juce::Component::SafePointer<MainComponent> (this);

        juce::AlertWindow::showAsync (opts, [safeThis, snap] (int result)
        {
            if (safeThis == nullptr)
                return;

            if (result == 0)   // Restaurar
            {
                int sent = 0;
                const auto steps = autoEqBuildNativeRestoreSteps (snap);

                for (const auto& s : steps)
                    if (safeThis->osc.sendEqSet (s.address, s.value, s.asInt))
                        ++sent;

                safeThis->setAlert (TRANS ("AutoEQ: GEQ nativo restaurado após queda (")
                                    + juce::String (sent) + "/" + juce::String (steps.size())
                                    + TRANS (" posições)."),
                                    juce::Colour (0xff22C55E), 5000);
            }

            // Em ambos os casos limpa a pendência (evita loop infinito de prompt).
            safeThis->settings.autoEqNativeSnapshot = {};
            safeThis->settings.save();
        });
    }

    // ---- AutoEQ: snapshot / preparação / restore (somente OSC já existente) ----
    // Snapshot ANTES de preparar: mix/on dos 16 canais físicos, parâmetros do
    // canal RTA (EQ/HPF/Gate/Comp; +48V NÃO é tocado automaticamente) e
    // snapshot isolado de EQ por saída.
    bool autoEqSnapshotTaken = false;
    std::array<bool, kNumChannels> autoEqMixOnSnapshot {};
    std::array<double, kNumParams> autoEqRtaParams {};
    int autoEqRtaChannel = 16;

    // Gancho de bloqueio/liberação da janela principal por etapa do AutoEQ
    // (overlay mínimo na message thread — sem runModalLoop, sem I/O/lock/
    // alocação na thread de áudio). Etapas 1–3: overlay transparente consome
    // cliques e foco; Etapa 4: liberado (play/pause + comparativo A/B).
    juce::Component* autoEqLockOverlay_ = nullptr;
    juce::Label* autoEqLockLabel_ = nullptr;

    // -----------------------------------------------------------------------
    // Bloqueio/liberação da interação com a janela principal (chamado pelo
    // callback onMainLockChanged da AutoEqWindow — message thread). Fechar
    // (X / Aplicar e fechar / Quit / erro) dispara false IMEDIATAMENTE.
    // -----------------------------------------------------------------------
    void setAutoEqMainLock (bool locked)
    {
        if (locked)
        {
            if (autoEqLockOverlay_ == nullptr)
            {
                autoEqLockOverlay_ = new juce::Component();
                autoEqLockOverlay_->setInterceptsMouseClicks (true, true);
                autoEqLockOverlay_->setWantsKeyboardFocus (true);
                addAndMakeVisible (autoEqLockOverlay_);

                autoEqLockLabel_ = new juce::Label();
                autoEqLockLabel_->setText (juce::String::fromUTF8 (
                    "AutoEQ — janela principal bloqueada nas Etapas 1–3 (medição em "
                    "andamento). A Etapa 4 libera play/pause e o comparativo A/B."),
                    juce::dontSendNotification);
                autoEqLockLabel_->setFont (juce::Font (11.5f, juce::Font::bold));
                autoEqLockLabel_->setColour (juce::Label::textColourId, MixerTheme::amber);
                autoEqLockLabel_->setColour (juce::Label::backgroundColourId, MixerTheme::well);
                autoEqLockLabel_->setJustificationType (juce::Justification::centred);
                autoEqLockLabel_->setInterceptsMouseClicks (false, false);
                autoEqLockOverlay_->addAndMakeVisible (autoEqLockLabel_);
            }

            autoEqLockOverlay_->setBounds (getLocalBounds());
            autoEqLockLabel_->setBounds (0, 0, getWidth(), 26);
            autoEqLockOverlay_->toFront (false);
        }
        else if (autoEqLockOverlay_ != nullptr)
        {
            removeChildComponent (autoEqLockOverlay_);
            delete autoEqLockOverlay_;
            autoEqLockOverlay_ = nullptr;
            autoEqLockLabel_ = nullptr;
        }
    }

    void takeAutoEqSnapshot()
    {
        if (autoEqSnapshotTaken)
            return;

        autoEqSnapshotTaken = true;

        for (int ch = 0; ch < kNumChannels; ++ch)
            autoEqMixOnSnapshot[(size_t) ch] = ! session[ch].muted;

        if (auto* win = AutoEqWindow::getInstance())
        {
            autoEqRtaChannel = win->getRtaChannel();

            if (autoEqRtaChannel >= 0 && autoEqRtaChannel < kNumChannels)
                autoEqRtaParams = session[autoEqRtaChannel].p;
        }
    }

    // Preparação: mute de todos os canais físicos e EQ/HPF do canal RTA off.
    // +48V NUNCA é acionado automaticamente: é controle manual (botão 48V na
    // Etapa 1/2), via único endereço OSC auditado /headamp/NN/phantom.
    void prepareAutoEq()
    {
        takeAutoEqSnapshot();

        for (int ch = 0; ch < 16; ++ch)
        {
            session[ch].muted = true;
            osc.sendMute (ch, true);
        }

        const int rta = autoEqRtaChannel;

        if (rta >= 0 && rta < kNumChannels)
        {
            session[rta].p[(size_t) pEqOn] = 0.0;
            session[rta].p[(size_t) pLcOn] = 0.0;
            osc.sendParam (rta, pEqOn, 0.0);    // /ch/NN/eq/on
            osc.sendParam (rta, pLcOn, 0.0);    // /ch/NN/preamp/hpon
        }

        session.sendChangeMessage();

        setAlert (TRANS ("AutoEQ: canais físicos mutados e EQ/HPF do canal RTA desligados. "
                         "Verifique o microfone de medição e acione o 48V manualmente "
                         "(botão 48V ou na mesa/app oficial)."),
                  Colour (0xff7a5a1f), 6000);
    }

    // Restore seguro ao fechar/quitar: mix/on de volta aos canais físicos,
    // EXCLUINDO o canal RTA (permanece mutado por padrão); parâmetros do RTA
    // (EQ/HPF/Gate/Comp) restaurados ao estado capturado. +48V fica FORA do
    // restore automático (controle manual do usuário; firmware não confirma).
    void restoreAutoEqSnapshot()
    {
        if (! autoEqSnapshotTaken)
            return;

        autoEqSnapshotTaken = false;

        const auto snap = autoEqCaptureMixOn (autoEqMixOnSnapshot, autoEqRtaChannel);
        const auto restored = autoEqRestoreMixOnExcludingRta (snap);

        for (int ch = 0; ch < kNumChannels; ++ch)
        {
            const bool wantMuted = ! restored[(size_t) ch];

            if (session[ch].muted != wantMuted)
            {
                session[ch].muted = wantMuted;
                osc.sendMute (ch, wantMuted);
            }
        }

        // Restaura EQ/HPF/Gate/Comp do canal RTA — nunca reenvia pPhantom:
        // o estado manual do 48V (botão da Etapa 1/2) é preservado.
        const int rta = autoEqRtaChannel;

        if (rta >= 0 && rta < kNumChannels)
        {
            const double manualPhantom = session[rta].p[(size_t) pPhantom];
            session[rta].p = autoEqRtaParams;
            session[rta].p[(size_t) pPhantom] = manualPhantom;

            for (int id = 0; id < kNumParams; ++id)
                if (autoEqRestoreSendsParam (id))
                    osc.sendParam (rta, id, autoEqRtaParams[(size_t) id]);
        }

        session.sendChangeMessage();
    }

    //==========================================================================
    // Atualização pelo próprio app: verifica o manifesto, baixa o ZIP,
    // confere o SHA-256 e instala (o app fecha e o script troca o bundle).
    void checkForUpdates (bool silent)
    {
        if (updateCheckInFlight)
            return;

        updateCheckInFlight = true;
        silentUpdateCheck = silent;

        if (settingsPanel != nullptr)
        {
            settingsPanel->setChecking (true);
            settingsPanel->setUpdateStatus (TRANS ("Verificando atualizações..."));
        }

        updateChecker.checkForUpdates();
    }

    void handleUpdateCheckResult (const UpdateChecker::Release& r)
    {
        updateCheckInFlight = false;

        if (settingsPanel != nullptr)
            settingsPanel->setChecking (false);

        if (r.error.isNotEmpty())
        {
            if (settingsPanel != nullptr && ! silentUpdateCheck)
                settingsPanel->setUpdateStatus (TRANS ("Falha ao verificar: ") + r.error);

            return;
        }

        if (! r.isValid() || UpdateChecker::compareVersions (r.version, MR18_VERSION) <= 0)
        {
            if (settingsPanel != nullptr && ! silentUpdateCheck)
                settingsPanel->setUpdateStatus (TRANS ("Você está na versão mais recente (") + MR18_VERSION + ").");

            return;
        }

        // Já dispensou esta versão: só avisa de novo na verificação manual.
        if (silentUpdateCheck && r.version == settings.skippedVersion)
            return;

        if (settingsPanel != nullptr)
            settingsPanel->setUpdateStatus (TRANS ("Versão ") + r.version + TRANS (" disponível."));

        askToInstallUpdate (r);
    }

    // Janela própria "Atualização disponível": oferece a atualização e mostra
    // a barra de progresso do download na MESMA janela.
    void askToInstallUpdate (const UpdateChecker::Release& r)
    {
        String sizeText;

        if (r.size > 0)
            sizeText = TRANS ("Tamanho do download: ") + File::descriptionOfSizeInBytes (r.size);

        // Corpo da janela: o changelog (instalada → nova) quando disponível;
        // senão, as notas curtas do manifesto.
        const auto body = r.changelog.isNotEmpty() ? r.changelog : r.notes;

        auto* content = new UpdateDialogComponent (r.version, body, sizeText);
        content->setSize (520, 480);

        juce::Component::SafePointer<MainComponent> safeThis (this);
        juce::Component::SafePointer<UpdateDialogComponent> safeContent (content);

        content->onInstall = [safeThis, r] ()
        {
            if (safeThis == nullptr)
                return;

            auto* self = safeThis.getComponent();

            if (self->player.isPlaying() || self->recorder.isRecording() || self->session.recording)
            {
                juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::WarningIcon,
                                                        TRANS ("Atualização"),
                                                        TRANS ("Pare a gravação e o playback antes de atualizar."));
                return;
            }

            if (self->hasUnsavedChanges())
            {
                juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::WarningIcon,
                                                        TRANS ("Atualização"),
                                                        TRANS ("Salve o projeto antes de atualizar."));
                return;
            }

            if (self->updateDialog != nullptr)
                self->updateDialog->beginDownload();

            if (self->settingsPanel != nullptr)
            {
                self->settingsPanel->setChecking (true);
                self->settingsPanel->setUpdateStatus (TRANS ("Baixando atualização..."));
            }

            self->updateCheckInFlight = true;
            self->updateChecker.download (r);
        };

        content->onSkip = [safeThis, safeContent, r] ()
        {
            if (safeThis != nullptr)
            {
                safeThis->settings.skippedVersion = r.version;
                safeThis->settings.save();
            }

            if (safeContent != nullptr)
                if (auto* w = safeContent->findParentComponentOfClass<juce::DialogWindow>())
                    w->exitModalState (0);
        };

        updateDialog = content;

        juce::DialogWindow::LaunchOptions opts;
        opts.dialogTitle = TRANS ("Atualização disponível");
        opts.content.setOwned (content);
        opts.componentToCentreAround = this;
        opts.dialogBackgroundColour = MixerTheme::panel;
        opts.escapeKeyTriggersCloseButton = true;
        opts.useNativeTitleBar = false;
        opts.resizable = false;
        extraDialogs.push_back (opts.launchAsync());
    }

    void installUpdate (const File& zip)
    {
        String error;

        if (updateChecker.install (zip, error))
        {
            if (settingsPanel != nullptr)
                settingsPanel->setUpdateStatus (TRANS ("Instalando... o app vai reabrir."));

            juce::JUCEApplication::getInstance()->quit();
            return;
        }

        updateCheckInFlight = false;

        if (settingsPanel != nullptr)
        {
            settingsPanel->setChecking (false);
            settingsPanel->setUpdateStatus (TRANS ("Falha ao instalar: ") + error);
        }

        if (updateDialog != nullptr)
        {
            updateDialog->setError (error);   // erro na própria janela de atualização
            return;
        }

        juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::WarningIcon,
                                                TRANS ("Atualização"),
                                                error);
    }

    // Ativa todas as entradas e saídas do dispositivo (18/18 na MR18)
    void abrirTodosOsCanais()
    {
        auto* dev = deviceManager.getCurrentAudioDevice();
        if (dev == nullptr)
            return;

        BigInteger todasEntradas, todasSaidas;
        todasEntradas.setRange (0, dev->getInputChannelNames().size(), true);
        todasSaidas.setRange (0, dev->getOutputChannelNames().size(), true);

        if (dev->getActiveInputChannels() == todasEntradas
             && dev->getActiveOutputChannels() == todasSaidas)
            return;

        auto setup = deviceManager.getAudioDeviceSetup();
        setup.useDefaultInputChannels = false;
        setup.useDefaultOutputChannels = false;
        setup.inputChannels = todasEntradas;
        setup.outputChannels = todasSaidas;
        deviceManager.setAudioDeviceSetup (setup, true);
    }

    //==========================================================================
    // USB da MR18: a queda é tratada na hora; o retorno só é aceito depois de 5 s estável.
    juce::String mixerInterfaceName;   // nome real do dispositivo USB, quando reconhecido
    juce::String remoteConsoleName;    // `/xinfo` m[1]: nome atual da console (inclusive renomeado)
    juce::String remoteConsoleModel;   // `/xinfo` m[2]
    juce::String remoteConsoleIp;      // `/xinfo` m[0]
    juce::String lastUsbChipLayoutName;
    bool lastUsbChipConnected = false;
    void audioDeviceListChanged() override { checkMixer(); }

    void checkMixer()
    {
        const uint32 now = Time::getMillisecondCounter();
        bool found = false;
        juce::String foundName;

        if (auto* type = deviceManager.getCurrentDeviceTypeObject())
        {
            // Nome da interface pode aparecer como entrada, saída ou ambos.
            for (auto& n : type->getDeviceNames (true))
                if (nomeEhMr18 (n))
                {
                    found = true;
                    if (foundName.isEmpty()) foundName = n;
                }

            for (auto& n : type->getDeviceNames (false))
                if (foundName.isEmpty() && nomeEhMr18 (n))
                    foundName = n;
        }

        if (now < simulatedLossUntil)
            found = false;   // teste: simula a queda da USB

        if (! found)
        {
            usbPendingSince = 0;
            mixerInterfaceName.clear();

            if (session.mixerUsbRecognized)
            {
                session.mixerUsbRecognized = false;
                everLostUsb = true;

                auto texto = TRANS ("A USB caiu: os canais voltaram para a entrada física e a cadeia de plugins foi mantida.");

                if (! session.oscConnected)
                    texto << " " << TRANS ("Sem a rede, não foi possível avisar a mesa.");

                aplicarRegraDaUsb();
                setAlert (texto, Colour (0xffa33a2f), 0);
            }

            return;
        }

        mixerInterfaceName = foundName;
        if (mixerInterfaceName.isEmpty() && session.mixerUsbRecognized)
        {
            if (auto* dev = deviceManager.getCurrentAudioDevice())
                mixerInterfaceName = dev->getName();
        }

        if (! session.mixerUsbRecognized)
        {
            if (usbPendingSince == 0)
                usbPendingSince = now;

            const uint32 espera = everLostUsb ? 2000u : 0u;   // 0.3.1-fix: timeout de re-ligação reduzido

            if (now - usbPendingSince >= espera)
            {
                session.mixerUsbRecognized = true;
                usbPendingSince = 0;
                aplicarRegraDaUsb();
                restaurarDispositivoMr18();

                if (everLostUsb)
                    setAlert (TRANS ("USB de volta: os canais com plugins voltaram para USB."), Colour (0xff1f6b4f), 6000);
            }
            else
            {
                setAlert (TRANS ("USB detectada de novo. Religando em alguns segundos..."), Colour (0xff7a5a1f), 0);
            }
        }
    }

    // Regras da fonte de cada canal na mesa:
    //  - sem a MR18 reconhecida por USB, tudo volta para a entrada física (se a proteção estiver ligada);
    //  - com ela, canais que têm plugins usam o retorno USB;
    //  - durante a reprodução, canais que têm gravação também usam o retorno USB.
    // A cadeia de plugins de cada canal nunca é apagada.
    // Ao reconectar a USB, restaura a MR18 como dispositivo de áudio do Mac
    // (o JUCE, sozinho, pode ter caído no áudio padrão do sistema).
    static bool nomeEhMr18 (const String& n)
    {
        for (auto* key : { "MR18", "XR18", "X-AIR", "XAIR", "X AIR", "X18" })
            if (n.containsIgnoreCase (key))
                return true;

        return false;
    }

    void restaurarDispositivoMr18()
    {
        auto* type = deviceManager.getCurrentDeviceTypeObject();
        if (type == nullptr)
            return;

        String inName, outName;

        for (auto& n : type->getDeviceNames (true))   // entradas
            if (nomeEhMr18 (n)) { inName = n; break; }

        for (auto& n : type->getDeviceNames (false))  // saídas
            if (nomeEhMr18 (n)) { outName = n; break; }

        if (inName.isEmpty() && outName.isEmpty())
            return;

        // Já está na mesa? Só reabre todos os canais.
        if (auto* dev = deviceManager.getCurrentAudioDevice())
            if (nomeEhMr18 (dev->getName()))
            {
                abrirTodosOsCanais();
                return;
            }

        auto setup = deviceManager.getAudioDeviceSetup();

        if (inName.isNotEmpty())  setup.inputDeviceName  = inName;
        if (outName.isNotEmpty()) setup.outputDeviceName = outName;

        setup.useDefaultInputChannels  = false;
        setup.useDefaultOutputChannels = false;

        deviceManager.setAudioDeviceSetup (setup, true);  // dispara changeListenerCallback → abrirTodosOsCanais
        abrirTodosOsCanais();
    }

    void aplicarRegraDaUsb()
    {
        for (int i = 0; i < kNumChannels; ++i)
        {
            auto& c = session[i];

            // Alguma faixa gravada ou clipe importado roteado para esta saída USB?
            bool temTakeNaSaida = false;
            for (auto& d : session.trackDefs)
                if (d.outputChannel == i && d.takeFile.existsAsFile())
                {
                    temTakeNaSaida = true;
                    break;
                }

            bool temClipeNaSaida = false;

            if (player.isTimelineMode())
            {
                for (auto& clip : projectData.clips)
                {
                    if (clip.isClick || clip.isMidi || clip.track < 0 || clip.track >= (int) projectData.tracks.size())
                        continue;

                    const int out = projectData.tracks[(size_t) clip.track].outputChannel;

                    if (out == i || (out == Project::kOutputMaster && i <= 1))
                    {
                        temClipeNaSaida = true;
                        break;
                    }
                }
            }

            const bool tocando = session.playing
                                   && (c.takeFile.existsAsFile() || temTakeNaSaida || temClipeNaSaida);

            // Canal designado do metrônomo também precisa da fonte USB p/ o clique ser audível.
            const int clickOut = settings.metronomeOutputChannel;
            const bool metronomeHere = clickToggle.getToggleState()
                && (clickOut == i || (clickOut == Project::kOutputMaster && i <= 1));

            bool wantUsb = session.mixerUsbRecognized && (c.chain.size() > 0 || tocando || metronomeHere);

            if (! session.mixerUsbRecognized && ! settings.usbFailsafe)
                wantUsb = c.usb;   // proteção desligada: não mexe

            if (c.usb != wantUsb)
            {
                c.usb = wantUsb;
                osc.sendUsbSource (i, wantUsb);
            }
        }

        // currentTab não usado mais (abas removidas)

        session.sendChangeMessage();
    }

    void setAlert (const String& text, Colour colour, int clearAfterMs)
    {
        alertText = text;
        alertClearAt = clearAfterMs > 0 ? Time::getMillisecondCounter() + (uint32) clearAfterMs : 0;
        alertBanner.setText (text, dontSendNotification);
        alertBanner.setColour (Label::backgroundColourId, colour);
        alertBanner.setVisible (text.isNotEmpty());
        resized();
    }

    // Animação do playhead a ~30 fps (independente da timer principal de 100 ms).
    // Roda só durante play/gravação e só chama setPlayhead — que agora repinta
    // apenas a régua (waveform só quando rola/muda de região), então é barato na
    // thread de mensagens. Cadeia auto-gerenciada via callAfterDelay + SafePointer:
    // para sozinha quando o play termina (playheadAnimActive=false) e nunca
    // dispara duas em cima (guarda playheadAnimActive).
    void schedulePlayheadAnim()
    {
        juce::Timer::callAfterDelay (33, [safe = juce::Component::SafePointer<MainComponent> (this)]
        {
            if (safe == nullptr)
                return;

            if (safe->player.isPlaying() || safe->recorder.isRecording())
            {
                safe->arrange.setPlayhead (safe->player.getPositionSeconds());
                safe->schedulePlayheadAnim();   // continua enquanto tocar
            }
            else
            {
                safe->playheadAnimActive = false;
            }
        });
    }

    //==========================================================================
    void timerCallback() override
    {
        ++tick;

        if (remotePauseActive)
        {
            const auto nowMs = juce::Time::getMillisecondCounter();
            if (nowMs >= remotePauseUntilMs)
            {
                const int nextPos = remotePauseNextPos;
                remotePauseActive = false;
                remotePauseNextPos = -1;
                remotePauseRemainingSec = 0;
                remotePauseTotalSec = 0;
                remotePauseUntilMs = 0;
                remoteStartSequencePos (nextPos);   // próxima só depois dos segundos configurados
            }
            else
            {
                const int remainingMs = (int) (remotePauseUntilMs - nowMs);
                remotePauseRemainingSec = juce::jmax (1, (remainingMs + 999) / 1000);
            }
        }

        // Popup de Configurações fechou (Esc/fechar)? Devolve o painel à janela
        // principal (oculto, na guia atual) e salva as configurações.
        if (settingsDialogOpen && settingsDialog == nullptr)
        {
            settingsDialogOpen = false;

            if (settingsPanel != nullptr)
            {
                addChildComponent (*settingsPanel);
                settingsPanel->setVisible (false);
                resized();
            }

            settings.save();
        }

        if (chainsSaveDue && --chainsSaveCountdown <= 0)
            saveChainsNow();

        checkMixer();

        if (tick % 10 == 0)
        {
            updateCpuMemSample();
            atualizarStatus();
            gerenciarBusca();
        }

        if (tick % 150 == 0)
            saveChains();   // guarda os ajustes dos plugins a cada 30 s

        if (tick % 300 == 0 && tick != 0)
            writeAutosave();   // recuperação após crash/quita inesperado (a cada 30 s)

        if (alertClearAt != 0 && Time::getMillisecondCounter() >= alertClearAt)
        {
            alertClearAt = 0;
            setAlert ({}, Colours::transparentBlack, 0);
        }

        const double len = player.getLengthSeconds();
        const double pos = player.getPositionSeconds();

        // Modo Show / região: ao chegar ao fim, aplica a ação escolhida
        // (Project::regionEndAction: 0=Parar, 1=Loopar região, 2=Avançar p/ próxima da setlist).
        if (regionPlaying && (player.isPlaying() || recorder.isRecording()) && pos >= regionEnd - 1.0e-3)
        {
            const bool wasRecording = recorder.isRecording();
            const int finishedRegion = remoteCurrentRegion;
            const int endAction = juce::jlimit (0, 2, projectData.regionEndAction);
            const bool seqActiveAtEnd = remoteSequenceActive;   // alternarGravacao (abaixo) limpa o membro

            const bool stopOnce = stopAtRegionEndOnce;
            stopAtRegionEndOnce = false;

            if (stopOnce)
            {
                // Sidebar (duplo clique): tocou só esta região — para no fim,
                // ignorando a ação configurada (que NÃO é alterada).
                regionPlaying = false;

                if (wasRecording)
                    alternarGravacao();   // para gravação da região + salva
                else
                {
                    player.pause();
                    player.seekSeconds (regionEnd);
                    session.playing = false;
                    arrange.setPlayhead (regionEnd);
                }

                remoteMarkCurrentRegionDone();
            }
            else if (! wasRecording && endAction == 1 && ! remoteSequenceActive
                && regionEnd > regionStart)
            {
                // LOOPAR (reprodução): volta ao início e continua; não marca ✓ nem avança.
                player.seekSeconds (regionStart);
                arrange.setPlayhead (regionStart);
            }
            else
            {
                regionPlaying = false;

                if (wasRecording)
                {
                    alternarGravacao();   // para gravação da região + salva
                }
                else
                {
                    player.pause();
                    player.seekSeconds (regionEnd);
                    session.playing = false;
                }

                // Terminou a região SEM interrupção: marca ✓ (local ou remoto).
                remoteMarkCurrentRegionDone();

                if (seqActiveAtEnd)
                    remoteAdvanceSequence();   // sequência remota sempre avança
                else if (endAction == 2)
                    advanceToNextRegionAfter (finishedRegion, wasRecording);
            }
        }

        processScheduledPluginScenes (pos);   // cenas agendadas na timeline (pista MIDI)

        atualizarTimelineSeMudou();
        arrange.setPlayhead (pos);   // cabeça de reprodução

        // Animação suave do playhead (~30 fps) durante play/gravação: a timer
        // principal é 100 ms (10 Hz) e deixa a cabeça "engasgada". O setPlayhead
        // agora é leve (repinta só a régua — waveform só quando rola/muda de
        // região), então um timer dedicado anima suave sem pesar na thread de
        // mensagens. Auto-gerenciado: parte no play, para sozinho ao parar.
        if ((player.isPlaying() || recorder.isRecording()) && ! playheadAnimActive)
        {
            playheadAnimActive = true;
            schedulePlayheadAnim();
        }

        if (! posSlider.isMouseButtonDown())
            posSlider.setValue (len > 0.0 ? pos / len : 0.0, dontSendNotification);

        // só tempo CORRENTE no projeto; NUNCA tempo final/total (projeto pode ter 24h). sempre a partir de 00:00
        timeLabel.setText (formatTime (pos), dontSendNotification);
        transportInfoLabel.setText (formatTransportInfo (pos), dontSendNotification);
        // Ícone desenhado (mesma proporção play <-> quadrado).
        if (playIconFont.playing != player.isPlaying())
        {
            playIconFont.playing = player.isPlaying();
            playButton.repaint();
        }

        updateProjectNameOrRegionLabel (pos);
        updateModoShowNowNext (pos);
    }

    static String formatTime (double seconds)
    {
        const int s = juce::jmax (0, (int) seconds);
        return String (s / 60).paddedLeft ('0', 2) + ":" + String (s % 60).paddedLeft ('0', 2);
    }

    // "120.0 BPM • 4/4" na posição dada; sem número de compasso, com ritmo editável.
    String formatTransportInfo (double sec) const
    {
        const double bpm = projectData.bpmAt (sec);
        const int numerator = juce::jmax (1, projectData.numeratorAt (sec));
        const int denominator = juce::jmax (1, projectData.denominatorAt (sec));

        return juce::String (bpm, 1)
               + juce::String::fromUTF8 (" BPM \xE2\x80\xA2 ")
               + juce::String (numerator) + "/" + juce::String (denominator);
    }

    // Próxima região na ordem da playlist/setlist após `current` (índice em regions); -1 se não houver.
    int nextRegionAfterInSetlist (int current) const
    {
        if (current < 0)
            return -1;

        const auto order = currentModoShowOrder();

        for (size_t i = 0; i < order.size(); ++i)
            if (order[i] == current)
                return (i + 1 < order.size()) ? order[i + 1] : -1;

        return -1;
    }

    // Avança para a próxima região da setlist após `finishedRegion` (tocando ou gravando).
    void advanceToNextRegionAfter (int finishedRegion, bool record)
    {
        const int next = nextRegionAfterInSetlist (finishedRegion);
        if (next < 0)
            return;   // fim da playlist: para

        const auto& regs = arrange.project().regions;
        if (next < 0 || next >= (int) regs.size())
            return;

        if (record) remoteRecordRegion (next);
        else        remotePlayRegion (next);
    }

    // Calcula "tocando agora" + "a seguir" (com tempo restante) e empurra p/ o diálogo Modo Show.
    void updateModoShowNowNext (double pos)
    {
        int now = -1;
        double remaining = -1.0;

        const bool active = player.isPlaying() || recorder.isRecording();

        if (active && regionPlaying && remoteCurrentRegion >= 0
            && remoteCurrentRegion < (int) projectData.regions.size())
        {
            now = remoteCurrentRegion;
            remaining = juce::jmax (0.0, regionEnd - pos);
        }
        else if (active)
        {
            now = regionIndexAtPosition (projectData, pos);

            if (now >= 0)
                remaining = juce::jmax (0.0, projectData.regions[(size_t) now].endSec - pos);
        }

        int next = -1;

        if (now >= 0)
        {
            if (remoteSequenceActive && remoteSequencePos >= 0
                && remoteSequencePos + 1 < (int) remoteSequenceOrder.size())
                next = remoteSequenceOrder[(size_t) remoteSequencePos + 1];
            else
                next = nextRegionAfterInSetlist (now);
        }

        showNowRegion = now;
        showNextRegion = next;
        showRemainingSec = remaining;

        updateShowClock (active);

        if (remoteModoShow != nullptr)
        {
            remoteModoShow->refreshNowNext (now, next, remaining);
            remoteModoShow->setRemoteBusOptions (remoteShowBusOptions());
        }

        pushShowQuickMixToUi();
    }

    // ---------------- Modo Show: volumes rápidos (Click, Guia, VS) ----------------
    // As três trilhas são resolvidas por nome no projeto aberto; nada é
    // duplicado: o volume é o mesmo Track::volumeDb usado pelo motor.
    int showQuickTrackIndex (int role) const
    {
        auto matches = [role] (const Session::TrackDef& t)
        {
            const auto name = t.name.trim();

            if (role == 0)   // Click: track do metrônomo ou nome CLICK/CLIQUE
                return t.isMetronome || t.inputMetronome
                       || name.containsIgnoreCase ("click") || name.containsIgnoreCase ("clique");

            if (role == 1)   // Guia
                return name.containsIgnoreCase ("guia");

            return name.equalsIgnoreCase ("vs");   // VS exato (não confunde com "Guitarra vs")
        };

        for (size_t i = 0; i < session.trackDefs.size(); ++i)
            if (matches (session.trackDefs[i]))
                return (int) i;

        return -1;
    }

    juce::String showQuickTrackName (int role) const
    {
        const int idx = showQuickTrackIndex (role);
        return idx >= 0 ? session.trackDefs[(size_t) idx].name : juce::String();
    }

    double showQuickTrackVolumeDb (int role) const
    {
        const int idx = showQuickTrackIndex (role);
        return idx >= 0 ? session.trackDefs[(size_t) idx].volumeDb : 0.0;
    }

    void setShowQuickTrackVolumeDb (int role, double db)
    {
        const int idx = showQuickTrackIndex (role);
        if (idx < 0) return;

        db = juce::jlimit (-100.0, 12.0, db);
        auto& td = session.trackDefs[(size_t) idx];
        if (std::abs (td.volumeDb - db) < 1.0e-6) return;

        td.volumeDb = db;
        session.sendChangeMessage();   // cabeçalhos + assinatura → syncProjectFromTrackDefs → timeline
        pushShowQuickMixToUi();
    }

    void pushShowQuickMixToUi()
    {
        if (remoteModoShow == nullptr) return;

        remoteModoShow->setQuickMix (showQuickTrackName (0), showQuickTrackVolumeDb (0),
                                    showQuickTrackName (1), showQuickTrackVolumeDb (1),
                                    showQuickTrackName (2), showQuickTrackVolumeDb (2));
    }

    void resetShowClock()
    {
        showElapsedSec = 0.0;
        showClockStarted = false;
        showClockLastMs = juce::Time::getMillisecondCounter();

        if (remoteModoShow != nullptr)
            remoteModoShow->setShowClock (0.0);
    }

    void updateShowClock (bool transportActive)
    {
        const auto nowMs = juce::Time::getMillisecondCounter();

        if (! showClockStarted && transportActive)
        {
            showClockStarted = true;
            showClockLastMs = nowMs;
        }

        if (showClockStarted)
        {
            showElapsedSec += (double) (nowMs - showClockLastMs) / 1000.0;
            showClockLastMs = nowMs;
        }

        if (remoteModoShow != nullptr)
            remoteModoShow->setShowClock (showElapsedSec);
    }

    // Título: região grande + projeto menor; região atual, se houver.
    void updateProjectNameOrRegionLabel (double pos)
    {
        const bool transportActive = player.isPlaying() || recorder.isRecording() || session.playing;
        int activeRegion = -1;

        for (size_t i = 0; i < projectData.regions.size(); ++i)
        {
            const auto& r = projectData.regions[i];

            if (pos >= r.startSec - 1.0e-3 && pos < r.endSec)
            {
                activeRegion = (int) i;
                break;
            }
        }

        if ((transportActive || regionPlaying) && activeRegion >= 0)
        {
            const auto& r = projectData.regions[(size_t) activeRegion];
            const juce::String regionName = r.name.isNotEmpty() ? r.name : (juce::String::fromUTF8 ("Região ") + juce::String (activeRegion + 1));
            const juce::String projectName = projectData.name.isNotEmpty() ? projectData.name
                                                                           : juce::String::fromUTF8 ("Projeto");
            regionNameLabel.setText (regionName);
            projectNameLabel.setText (projectName, juce::dontSendNotification);
            regionNameLabel.setTooltip (regionName + "\n" + projectName);
            return;
        }

        updateProjectNameLabel();
    }

    void changeListenerCallback (ChangeBroadcaster* source) override
    {
        if (source == &deviceManager)
        {
            if (! recorder.isRecording())
                abrirTodosOsCanais();

            atualizarStatus();
            return;
        }

        // Session changed (mute/solo/volume/etc.): propagate INSTANTLY (não espera o timer de 100ms)
        if (source == &session)
        {
            atualizarTimelineSeMudou();
            player.publishAudibility (session);   // snapshot p/ thread de áudio (mute/solo)
        }

        // Ao selecionar outro canal (ou ao conectar), pergunta à mesa os valores dele
        if (session.selected != lastSelected || (session.oscConnected && ! lastConnected))
        {
            lastSelected = session.selected;

            if (session.oscConnected)
                osc.requestChannel (session.selected);
        }

        lastConnected = session.oscConnected;

        // Salva as cadeias de plugins sempre que um plugin é adicionado ou removido
        const auto assinatura = chainSignature();

        if (assinatura != lastChainSignature)
        {
            lastChainSignature = assinatura;
            saveChains();
        }

        atualizarStatus();
    }

    //==========================================================================
    // Modo Latência / IEM (Fase 1 + loopback): tudo na message thread.
    // A estimativa é declarada pelo driver + plugins; a real só com loopback.
    //==========================================================================
    void saveAudioDeviceState()
    {
        if (auto xml = deviceManager.createStateXml())
            xml->writeTo (appDataDir().getChildFile ("audio.xml"));
    }

    // Xruns (falhas de buffer) do dispositivo atual; -1 = não suportado/não iniciado.
    int readXRunCount() const
    {
        if (auto* dev = deviceManager.getCurrentAudioDevice())
            return dev->getXRunCount();

        return -1;
    }

    // O driver conta xruns de forma cumulativa desde a abertura do dispositivo;
    // o rodapé mostra só os que ocorreram desde o último play (ou Zerar).
    void resetXRunCounter()
    {
        const int n = readXRunCount();
        xrunBaseline = n > 0 ? n : 0;
        recorder.resetTelemetry();   // telemetria (dropouts/lacunas/silêncio) recomeça junto
    }

    int currentXruns() const
    {
        const int n = readXRunCount();

        if (n <= 0)
            return 0;

        return n >= xrunBaseline ? n - xrunBaseline : n;
    }

    void updateLatencyBar()
    {
        LatencyTools::LatencyInputs in;
        auto* dev = deviceManager.getCurrentAudioDevice();

        if (dev != nullptr)
        {
            in.sampleRate = dev->getCurrentSampleRate();
            in.bufferSize = dev->getCurrentBufferSizeSamples();
            in.inputLatencySamples = dev->getInputLatencyInSamples();
            in.outputLatencySamples = dev->getOutputLatencyInSamples();
            in.hasLiveInput = player.getSampleRate() > 0.0
                               && dev->getActiveInputChannels().countNumberOfSetBits() > 0
                               && dev->getActiveOutputChannels().countNumberOfSetBits() > 0;

            // Calibração de loopback salva só vale para o dispositivo em que foi medida.
            if (settings.loopbackDeviceName == dev->getName())
                in.calibrationOffsetMs = settings.loopbackOffsetMs;
        }

        in.worstChainSamples = player.worstChainLatencySamples (&in.worstChainChannel);
        in.processPluginsOnPlayback = player.getProcessPluginsOnPlayback();
        in.bypassAll = player.getBypassAll();

        // Telemetria não-bloqueante do DryRecorder (atomics escritos na thread
        // de áudio): lacunas de callback, dropouts de gravação e silêncio.
        const auto tel = recorder.readTelemetry();
        const double sr = tel.sampleRate > 0.0 ? tel.sampleRate
                       : (in.sampleRate > 0.0 ? in.sampleRate : 48000.0);

        LatencyTools::AudioHealth health;
        health.xruns = currentXruns();
        health.callbackXruns = tel.callbackGaps;
        health.dropouts = tel.dropouts;
        health.recording = recorder.isRecording();
        health.recordedSeconds = (double) tel.recordedSamples / sr;
        health.silenceSeconds = (double) tel.silentRunSamples / sr;
        health.longestSilenceSeconds = (double) tel.longestSilentSamples / sr;
        health.totalSilentSeconds = (double) tel.totalSilentSamples / sr;
        health.hasTelemetry = true;

        latencyBar.update (LatencyTools::computeEstimate (in), health.xruns, health);
    }

    void applyBufferSizeChange (int newSamples)
    {
        auto setup = deviceManager.getAudioDeviceSetup();
        setup.bufferSize = newSamples;
        const String err = deviceManager.setAudioDeviceSetup (setup, true);

        if (err.isNotEmpty())
            setAlert (TRANS ("Não foi possível mudar o buffer:") + " " + err, Colour (0xff7a5a1f), 5000);
        else
            saveAudioDeviceState();

        resetXRunCounter();   // o dispositivo reabriu: contador do driver recomeça
        updateLatencyBar();
    }

    // Seletor rápido de buffer (32/64/96/128/256/512). Durante reprodução ou
    // gravação pede confirmação: trocar no show pode causar falha de áudio.
    void requestBufferSizeChange (int samples)
    {
        if (auto* dev = deviceManager.getCurrentAudioDevice())
            if (dev->getCurrentBufferSizeSamples() == samples)
                return;

        if (player.isPlaying() || session.recording || recorder.isRecording())
        {
            auto opts = juce::MessageBoxOptions()
                            .withIconType (juce::MessageBoxIconType::WarningIcon)
                            .withTitle (TRANS ("Mudar buffer de áudio"))
                            .withMessage (TRANS ("Trocar o buffer durante reprodução ou gravação pode causar falhas de áudio e não é recomendado durante o show. Continuar?"))
                            .withButton (TRANS ("Mudar buffer"))
                            .withButton (TRANS ("Cancelar"));

            juce::Component::SafePointer<MainComponent> safeThis (this);

            juce::AlertWindow::showAsync (opts, [safeThis, samples] (int result)
            {
                if (result == 1 && safeThis != nullptr)
                    safeThis->applyBufferSizeChange (samples);
            });

            updateLatencyBar();   // combo volta a mostrar o buffer atual enquanto decide
            return;
        }

        applyBufferSizeChange (samples);
    }

    // Teste de loopback (Fase 2): diálogo próprio; calibração salva em settings.xml.
    void showLatencyMeasureDialog()
    {
        if (deviceManager.getCurrentAudioDevice() == nullptr)
        {
            setAlert (TRANS ("Abra um dispositivo de áudio antes de medir a latência."), Colour (0xff7a5a1f), 4000);
            return;
        }

        auto* content = new LoopbackDialogComponent (player, deviceManager, settings);
        content->onCalibrationChanged = [this] { settings.save(); updateLatencyBar(); };
        content->isBusy = [this] { return player.isPlaying() || session.recording || recorder.isRecording(); };

        // Botão "USB/RTN canal N (OSC)": reutiliza somente o comando já existente
        // de fonte USB/RTN do canal. O roteamento Aux/Bus/Main LR não tem escrita
        // OSC garantida — o diálogo orienta a configurar na mesa.
        content->prepareUsbSource = [this] (int ch) -> bool
        {
            if (! osc.isActive() || ch < 0 || ch >= kNumChannels)
                return false;

            session[ch].usb = true;
            osc.sendUsbSource (ch, true);   // /ch/NN/preamp/rtnsw
            session.sendChangeMessage();
            return true;
        };

        // Ponte: abre o painel de roteamento In/Out (estilo X AIR Edit).
        content->openInRouting = [this] { showInRoutingPanel(); };

        content->setSize (820, 760);   // + caixa do resumo da rota ativa (In/Out)

        juce::DialogWindow::LaunchOptions opts;
        WindowWiring::configureOwnedDialog (opts,
                                            { juce::String::fromUTF8 ("Medir latência (loopback)"), MixerTheme::panel, false },
                                            content, this);
        WindowWiring::launchTracked (extraDialogs, opts);
    }

    // Painel de roteamento In/Out (estilo X AIR Edit): janela própria, não
    // modal, redimensionável. Usa MR18Osc (somente endereços /routing/... e
    // /ch/NN/config/... documentados) e salva presets em settings.xml.
    void showInRoutingPanel()
    {
        auto* content = new XAirRoutingPanel (osc, settings);
        content->setSize (960, 640);

        juce::DialogWindow::LaunchOptions opts;
        WindowWiring::configureOwnedDialog (opts,
                                            { juce::String::fromUTF8 ("In/Out Routing"), MixerTheme::bg, true },
                                            content, this);
        WindowWiring::launchTracked (extraDialogs, opts);
    }

    // CPU (% do processo) + memória (app e Mac), amostrados no timer (~1 s)
    // e exibidos junto à latência na barra de status.
    double lastCpuSeconds = -1.0;
    juce::uint32 lastCpuSampleMs = 0;
    bool playheadAnimActive = false;   // cadeia de animação ~30 fps do playhead ativa?
    String cachedCpuMemText;
    String lastCpuMemText;          // rodapé direito (só setText se mudou)
    String lastStatusText;          // evita setText repetido (repaint desnecessário)
    uint64_t cachedTotalRam = 0;    // hw.memsize (fixo): consulta uma vez
    uint64_t cachedPageSize = 0;    // tamanho de página do VM (fixo)

    void updateCpuMemSample()
    {
#if JUCE_MAC
        mach_task_basic_info_data_t info {};
        mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;

        if (task_info (mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t) &info, &count) != KERN_SUCCESS)
            return;

        const double cpuSec = (double) info.user_time.seconds + info.user_time.microseconds / 1.0e6
                            + (double) info.system_time.seconds + info.system_time.microseconds / 1.0e6;
        const auto nowMs = juce::Time::getMillisecondCounter();

        StringArray parts;

        if (lastCpuSeconds >= 0.0 && lastCpuSampleMs > 0)
        {
            const double elapsed = (double) (nowMs - lastCpuSampleMs) / 1000.0;

            if (elapsed > 0.05)
            {
                const double pct = juce::jmax (0.0, (cpuSec - lastCpuSeconds) / elapsed * 100.0);
                parts.add ("CPU " + String (juce::roundToInt (pct)) + "%");
            }
        }

        lastCpuSeconds = cpuSec;
        lastCpuSampleMs = nowMs;

        const double memMB = (double) info.resident_size / (1024.0 * 1024.0);
        parts.add ("Mem " + String (juce::roundToInt (memMB)) + " MB");

        // Memória do Mac: (ativa + wired + comprimida) / total.
        // hw.memsize e o page size são fixos: consulta uma vez e cacheia.
        if (cachedTotalRam == 0)
        {
            size_t totalSize = sizeof (cachedTotalRam);
            sysctlbyname ("hw.memsize", &cachedTotalRam, &totalSize, nullptr, 0);
        }

        if (cachedPageSize == 0)
        {
            vm_size_t ps = 0;

            if (host_page_size (mach_host_self(), &ps) == KERN_SUCCESS)
                cachedPageSize = (uint64_t) ps;
        }

        if (cachedTotalRam > 0 && cachedPageSize > 0)
        {
            vm_statistics64_data_t vm {};
            mach_msg_type_number_t vmCount = HOST_VM_INFO64_COUNT;

            if (host_statistics64 (mach_host_self(), HOST_VM_INFO64, (host_info64_t) &vm, &vmCount) == KERN_SUCCESS)
            {
                const double usedBytes = (double) (vm.active_count + vm.wire_count + vm.compressor_page_count)
                                       * (double) cachedPageSize;
                const double pct = usedBytes / (double) cachedTotalRam * 100.0;
                const int macPct = juce::jlimit (0, 100, (int) std::lround (pct));
                parts.add ("Mac " + (macPct >= 100 ? String ("100")
                                                   : String (macPct).paddedLeft ('0', 2)) + "%");
            }
        }

        cachedCpuMemText = parts.isEmpty() ? String() : (" | " + parts.joinIntoString (" | "));

        // Espelho compacto na barra de menus do macOS (mesma amostra, ~1 Hz,
        // na message thread do timer).
        MacStatusItem::setText (parts.joinIntoString ("  "));
#endif
    }

    void atualizarStatus()
    {
        if (! session.recording)
        {
            if (auto* dev = deviceManager.getCurrentAudioDevice())
            {
                const String statusStr = dev->getName() + " | "
                                       + String (dev->getCurrentSampleRate(), 0) + " Hz | buffer "
                                       + String (dev->getCurrentBufferSizeSamples()) + " "
                                       + TRANS ("amostras") + " | "
                                       + String (dev->getActiveInputChannels().countNumberOfSetBits()) + " "
                                       + TRANS ("entradas abertas") + " | "
                                       + String (dev->getActiveOutputChannels().countNumberOfSetBits()) + " "
                                       + TRANS ("saídas abertas");

                if (statusStr != lastStatusText)   // evita repaint com texto igual
                {
                    lastStatusText = statusStr;
                    status.setText (statusStr, dontSendNotification);
                }
            }
            else
                status.setText (TRANS ("Nenhum dispositivo de áudio aberto. Veja a guia Configurações."),
                                dontSendNotification);
        }

        const bool usb = session.mixerUsbRecognized;
        const juce::String usbName = mixerInterfaceName.isNotEmpty() ? mixerInterfaceName : juce::String ("MR18");
        usbChip.setConnected (usb);
        usbChip.setText (usb ? usbName : juce::String());
        usbChip.setTooltip (usb ? usbName : juce::String::fromUTF8 ("Interface USB não reconhecida"));

        const juce::String usbChipLayoutName = usb ? usbName : juce::String();
        if (usbChipLayoutName != lastUsbChipLayoutName || usb != lastUsbChipConnected)
        {
            lastUsbChipLayoutName = usbChipLayoutName;
            lastUsbChipConnected = usb;
            resized();   // chip width tracks actual interface name/content
        }

        const bool net = session.oscConnected;
        netChip.setConnected (net);
        netChip.setText (juce::String());   // só ícone WiFi + cor
        netChip.setTooltip (net
            ? juce::String::fromUTF8 ("Console conectado: ") + remoteConsoleModel + " @ " + remoteConsoleIp
                  + juce::String::fromUTF8 ("  (clique para opções)")
            : juce::String::fromUTF8 ("Nenhuma mesa reconhecida na rede  (clique para opções)"));

        // Canto direito do rodapé: CPU | Mem | Mac (+ BYPASS GERAL quando ativo).
        String rightText = cachedCpuMemText.startsWith (" | ") ? cachedCpuMemText.substring (3)
                                                              : cachedCpuMemText;

        if (player.getBypassAll())
            rightText += " | " + TRANS ("BYPASS GERAL");

        if (rightText != lastCpuMemText)
        {
            lastCpuMemText = rightText;
            cpuMemLabel.setText (rightText, dontSendNotification);
        }

        // Rodapé de latência/IEM: estimativa por caminho + xruns desde o último play.
        updateLatencyBar();
    }

    void escolherPastaDeGravacao()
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
                                      lastSaveFolder = f;
                                      arrange.browseStartFolder = f;
                                      settingsPanel->setFolderText (f);

                                      // Se ainda não há projeto salvo, esta pasta vira raiz do projeto.
                                      if (! hasExplicitProjectFolder())
                                      {
                                          currentProjectDir = f;
                                          projectData.projectDir = f.getFullPathName();
                                      }

                                      status.setText (TRANS ("As gravações serão salvas em") + " " + f.getFullPathName(),
                                                      dontSendNotification);
                                  }
                              });
    }

    void alternarReproducao()
    {
        stopAtRegionEndOnce = false;
        // OVERDUB: permite tocar enquanto grava.

        if (player.isPlaying())
        {
            player.pause();
            session.playing = false;
            remoteSequenceActive = false;   // pausar quebra a sequência (senão avança fantasma)
            remoteSequencePos = -1;
        }
        else
        {
            // TOCAR inicia de onde o playhead está (sync player + arrange)
            const double startSec = arrange.getPlayhead();
            player.seekSeconds (startSec);
            playheadBeforeStart = startSec;   // PARAR volta exatamente aqui
            armSceneSchedule (startSec);      // cenas agendadas: primeira cena no ponto de partida dispara
            resetXRunCounter();               // xruns exibidos = só os deste play

            auto erro = player.play();

            if (erro.isNotEmpty())
            {
                status.setText (erro, dontSendNotification);
                return;
            }

            session.playing = true;
        }

        aplicarRegraDaUsb();
    }

    void pararReproducao()
    {
        stopAtRegionEndOnce = false;
        regionPlaying = false;          // sem isto, a próxima reprodução é
        remoteSequenceActive = false;   // sequestrada pelo fim de região antigo
        remoteSequencePos = -1;
        player.stop();                       // `playing=false`
        player.seekSeconds (playheadBeforeStart);   // volta à posição antes de tocar; NÃO sempre 0
        session.playing = false;
        arrange.setPlayhead (playheadBeforeStart);
        aplicarRegraDaUsb();
    }

    //==========================================================================
    // Conferência pós-gravação: duração/tamanho/pico de cada WAV do take
    // recém-parado, apontando ausente/vazio/curta/sem sinal por faixa.
    struct TakeCheckRow
    {
        DryRecorder::TakeFileInfo info;
        bool problem = false;
        String status;
        String line;
    };

    struct TakeReportComponent final : juce::Component
    {
        juce::Label header;
        juce::OwnedArray<juce::Label> rowLabels;   // só os labels do heap; `header` é membro e NÃO entra aqui

        TakeReportComponent (const String& headerText,
                             const std::vector<std::pair<String, bool>>& lines)
        {
            header.setText (headerText, dontSendNotification);
            header.setFont (juce::Font (14.0f, juce::Font::bold));
            header.setColour (juce::Label::textColourId, juce::Colour (0xffffc540));
            addAndMakeVisible (header);

            for (auto& l : lines)
            {
                auto* label = new juce::Label ({}, l.first);
                label->setFont (juce::Font (13.0f));
                label->setJustificationType (juce::Justification::centredLeft);
                label->setColour (juce::Label::textColourId,
                                  l.second ? juce::Colour (0xffff6b5e)
                                            : juce::Colours::white.withAlpha (0.88f));
                addAndMakeVisible (label);
                rowLabels.add (label);
            }
        }

        // Sem destrutor customizado: o OwnedArray apaga os labels do heap e o
        // `header` (membro) é destruído normalmente. Chamar deleteAllChildren()
        // aqui deletava o membro `header` (não alocado no heap) e corrompia a memória.

        void resized() override
        {
            header.setBounds (4, 0, juce::jmax (10, getWidth() - 8), 26);

            int y = 30;
            for (auto* l : rowLabels)
            {
                l->setBounds (4, y, juce::jmax (10, getWidth() - 8), 20);
                y += 22;
            }
        }
    };

    static String formatTakeSize (juce::int64 bytes)
    {
        if (bytes < 1024 * 1024)
            return String ((int) (bytes / 1024)) + " KB";

        return String (bytes / 1048576.0, 1) + " MB";
    }

    static String formatPeakDb (float peak, bool hasPeak)
    {
        if (! hasPeak)
            return "--";

        if (peak <= 0.0000001f)
            return "-inf";

        return String (20.0 * std::log10 ((double) peak), 1) + " dB";
    }

    std::vector<TakeCheckRow> buildTakeCheckRows (const File& tempFolder)
    {
        std::vector<TakeCheckRow> rows;
        auto infos = recorder.buildTakeCheck (tempFolder);

        double maxDur = 0.0;
        for (auto& i : infos)
            maxDur = juce::jmax (maxDur, i.durationSec);

        const auto finishRow = [maxDur] (TakeCheckRow& row)
        {
            auto& info = row.info;
            StringArray flags;

            if (! info.exists)
                flags.add (TRANS ("ausente"));
            else if (info.durationSec <= 0.01)
                flags.add (TRANS ("vazio"));
            else
            {
                if (maxDur > 1.0 && info.durationSec < maxDur - 1.0
                    && info.durationSec < 0.98 * maxDur)
                    flags.add (TRANS ("curta"));

                if (info.hasPeak && info.peak < 0.001f)
                    flags.add (TRANS ("sem sinal"));
            }

            row.problem = ! flags.isEmpty();
            row.status = row.problem ? flags.joinIntoString (", ") : TRANS ("OK");

            const String inLabel = info.inputChannel >= kNumInputChannels - 1 ? String ("IN 17/18")
                                 : info.inputChannel >= 0 ? "IN " + String (info.inputChannel + 1)
                                                          : String ("IN --");
            const String name = info.trackName.isEmpty() ? ("Faixa " + String (info.trackIndex + 1))
                                                         : info.trackName;

            row.line = String (info.trackIndex + 1).paddedLeft ('0', 2) + "  " + name
                     + " (" + inLabel + ")   "
                     + (info.exists ? formatTime (info.durationSec) : String ("--:--"))
                     + juce::String::fromUTF8 (" \xC2\xB7 ")
                     + formatTakeSize (info.sizeBytes)
                     + juce::String::fromUTF8 (" \xC2\xB7 pico ")
                     + formatPeakDb (info.peak, info.hasPeak)
                     + juce::String::fromUTF8 (" \xC2\xB7 ")
                     + row.status;
        };

        std::vector<int> seen;

        for (auto& info : infos)
        {
            seen.push_back (info.trackIndex);

            TakeCheckRow row;
            row.info = std::move (info);
            finishRow (row);
            rows.push_back (std::move (row));
        }

        // Faixas armadas que nem chegaram a ter arquivo neste take.
        for (size_t i = 0; i < session.trackDefs.size(); ++i)
        {
            auto& d = session.trackDefs[i];

            if (! d.armed || d.inputMetronome || d.inputChannel < 0)
                continue;

            if (std::find (seen.begin(), seen.end(), (int) i) != seen.end())
                continue;

            TakeCheckRow row;
            row.info.trackIndex = (int) i;
            row.info.fileName = d.takeFileName ((int) i);
            row.info.trackName = d.name;
            row.info.inputChannel = d.inputChannel;
            finishRow (row);
            rows.push_back (std::move (row));
        }

        return rows;
    }

    // Passo 1: gravação CRUA temporária; você decide ao salvar. (PROCESSADO + latência = passos 2/3.)
    // Antes da decisão: conferência do take (duração/tamanho/pico por faixa).
    void offerSaveRecording (const File& tempFolder)
    {
        if (! tempFolder.isDirectory())
            return;

        const auto rows = buildTakeCheckRows (tempFolder);

        int problems = 0;
        double maxDur = 0.0;

        for (auto& r : rows)
        {
            if (r.problem)
                ++problems;

            maxDur = juce::jmax (maxDur, r.info.durationSec);
        }

        // Modo Show: grava automaticamente na pasta do projeto / subpasta da região (sem perguntar
        // nem travar o show numa janela — problemas aparecem na faixa de alerta).
        if (modoShowRecording)
        {
            File destDir = projectFolder();

            // Se está dentro de uma região -> subpasta com nome da região; senão raiz do projeto.
            if (modoShowRegionName.isNotEmpty())
                destDir = destDir.getChildFile (modoShowRegionName);

            destDir.createDirectory();

            if (problems > 0)
                setAlert (juce::String::fromUTF8 ("Atenção: ") + String (problems)
                              + juce::String::fromUTF8 (" faixa(s) gravada(s) com problema — confira o take."),
                          Colour (0xffa33a2f), 15000);

            saveRawRecordingTo (tempFolder, destDir);   // salva CRU automaticamente
            modoShowRecording = false;
            modoShowRegionName.clear();
            return;
        }

        // Manual: janela de conferência com a decisão de salvar (mesmos botões de antes).
        std::vector<std::pair<String, bool>> lines;

        for (auto& r : rows)
            lines.push_back ({ r.line, r.problem });

        const String header = String ((int) rows.size()) + TRANS (" faixas")
                            + juce::String::fromUTF8 ("  ·  take ") + formatTime (maxDur)
                            + (problems > 0 ? juce::String::fromUTF8 ("  ·  ") + String (problems)
                                                 + TRANS (" com problema(s)")
                                            : String());

        auto* comp = new TakeReportComponent (header, lines);
        comp->setSize (700, 38 + (int) lines.size() * 22);

        auto* aw = new juce::AlertWindow (
            problems > 0 ? TRANS ("Conferência da gravação — atenção")
                         : TRANS ("Conferência da gravação"),
            problems > 0 ? juce::String::fromUTF8 ("Há faixas com problema (em vermelho). O take está na pasta temporária — confira antes de salvar.")
                         : juce::String::fromUTF8 ("Todas as faixas gravaram. A waveform âmbar na timeline é o take temporário."),
            problems > 0 ? juce::AlertWindow::WarningIcon
                         : juce::AlertWindow::QuestionIcon);
        aw->addCustomComponent (comp);
        aw->addButton (TRANS ("Salvar CRU"), 1, juce::KeyPress (juce::KeyPress::returnKey));        // -> 1
        aw->addButton (TRANS ("Descartar"), 2);                                                     // -> 2
        aw->addButton (TRANS ("Manter temporário"), 0, juce::KeyPress (juce::KeyPress::escapeKey));  // -> 0

        aw->enterModalState (true,
            juce::ModalCallbackFunction::create ([this, aw, comp, tempFolder] (int result)
            {
                delete comp;
                delete aw;

                if (result == 1)
                {
                    saveRawRecording (tempFolder);
                }
                else if (result == 2)
                {
                    tempFolder.deleteRecursively();
                    player.clearLoadedAudio();

                    for (auto& d : session.trackDefs)
                        d.takeFile = File();

                    arrange.endLiveRecording();       // limpa a waveform congelada
                    recorder.clearFrozenPeaks();
                    arrange.rebuildHeaders();
                    session.sendChangeMessage();
                }
                // result == 0: manter temporário (waveform congelada continua visível)
            }),
            false);
    }

    // Salvar CRU: salva na pasta do projeto (ou pasta de gravações se ainda não há projeto salvo).
    void saveRawRecording (const File& tempFolder)
    {
        File dest = projectFolder();

        // Se ainda não há pasta de projeto indicada, pergunta UMA VEZ, com default na pasta atual.
        if (! hasExplicitProjectFolder() && ! lastSaveFolder.isDirectory() && settings.recordingsFolder == File())
        {
            chooser = std::make_unique<FileChooser> (TRANS ("Escolher onde salvar as gravações"), dest);

            chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
                [this, tempFolder] (const FileChooser& fc)
                {
                    auto chosen = fc.getResult();

                    if (chosen == File())
                        return;   // cancelar: mantém temporário

                    chosen.createDirectory();
                    lastSaveFolder = chosen;

                    // A pasta escolhida passa a ser a raiz do projeto para não voltar ao usuário/appData.
                    currentProjectDir = chosen;
                    projectData.projectDir = chosen.getFullPathName();

                    saveRawRecordingTo (tempFolder, chosen);
                });

            return;
        }

        dest.createDirectory();
        lastSaveFolder = dest;
        saveRawRecordingTo (tempFolder, dest);
    }

    // Copia SÓ os arquivos criados nesta gravação para `dest`, não a pasta inteira.
    void saveRawRecordingTo (const File& tempFolder, const File& dest)
    {
        const double startPos = recorder.startPosSec;   // punch-in

        // Dentro de qualquer região -> subpasta com nome da região, gravação normal OU Modo Show.
        // Fora de região -> raiz do projeto. `dest` pode já ser `projectFolder/<região>`.
        const File baseRoot = projectFolder();
        baseRoot.createDirectory();

        juce::String regionFolder = regionFolderNameForPosition (projectData, startPos);

        if (regionFolder.isEmpty())
            regionFolder = regionFolderNameForPosition (arrange.project(), startPos);

        auto target = dest;
        if (regionFolder.isNotEmpty())
            target = baseRoot.getChildFile (regionFolder);
        else if (target == baseRoot || ! target.isDirectory())
            target = baseRoot;

        target.createDirectory();

        bool any = false;
        WavAudioFormat wav;

        // usa lastTakeFiles (fileName + trackIndex) quando disponível
        std::vector<std::pair<juce::String,int>> items = recorder.lastTakeFiles;

        if (items.empty())
        {
            StringArray names = StringArray::fromTokens (recorder.lastTakeReport, ";", "");
            for (auto& raw : names)
            {
                auto name = raw.trim();
                if (name.isNotEmpty())
                    items.push_back (std::make_pair (name, 0));
            }
        }

        for (auto& item : items)
        {
            auto name = item.first.trim();
            const int trackIndex = item.second;

            if (name.isEmpty())
                continue;

            auto src = tempFolder.getChildFile (name);

            if (! src.existsAsFile())
                continue;

            // nome no destino: menor número disponível na pasta escolhida.
            const juce::String stem = name.upToLastOccurrenceOf (".", false, false);
            const juce::String ext  = name.fromLastOccurrenceOf (".", false, false);  // wav

            juce::String destName;
            if (! target.getChildFile (stem + "." + ext).existsAsFile())
                destName = stem + "." + ext;
            else
            {
                int nextNum = 2;
                while (true)
                {
                    destName = stem + "_" + juce::String (nextNum) + "." + ext;
                    if (! target.getChildFile (destName).existsAsFile())
                        break;
                    ++nextNum;
                    if (nextNum > 9999) break;
                }
            }

            auto dst = target.getChildFile (destName);

            if (src.copyFileTo (dst))
            {
                any = true;
                addRecordedClip (trackIndex, dst, src, startPos, wav);
            }
        }

        // fallback: se não há relatório, copia a pasta inteira (como antes)
        if (! any && tempFolder.copyDirectoryTo (target))
            any = true;

        if (any)
        {
            arrange.loadTakeFolder (target);

            // punch-in: reconstrói timeline com o novo clipe na mesma faixa, sem remover o antigo
            projectDirty = true;
            arrange.setProject (projectData);   // limpa a waveform congelada (clipe real entra)
            recorder.clearFrozenPeaks();
            player.loadProject (projectData);
            arrange.setPlayhead (startPos);   // volta ao início da gravação (ex compasso 7)
            player.seekSeconds (startPos);    // `player` também; tocar reproduz o que foi gravado de startPos
            status.setText (TRANS ("Gravação salva em") + " " + target.getFullPathName(), dontSendNotification);
        }
        else
        {
            status.setText (TRANS ("Não foi possível salvar."), dontSendNotification);
        }
    }

    // Cria um Clip na timeline para a gravação, sem apagar clipes existentes.
    void addRecordedClip (int trackIndex, const juce::File& dst, const juce::File& src,
                          double startPos, WavAudioFormat& wav)
    {
        (void) src;   // `clip.file`/`clip.sourceFile` apontam para `dst`, não para temp
        Project::Clip clip;
        clip.track = trackIndex;
        clip.positionSec = startPos;
        clip.file = dst.getFullPathName();
        clip.sourceFile = dst.getFullPathName();   // não persiste pasta temporária; mídia dentro da pasta do projeto
        clip.name = dst.getFileName();
        clip.gain = 1.0;
        clip.pan = 0.0;
        clip.muted = false;
        clip.loop = false;
        clip.isClick = false;
        clip.isMidi = false;
        clip.missing = false;
        clip.offsetSec = 0.0;
        clip.playRate = 1.0;
        clip.fadeInSec = 0.0;
        clip.fadeOutSec = 0.0;

        double len = 0.0;
        std::unique_ptr<AudioFormatReader> reader (wav.createReaderFor (new FileInputStream (dst), true));
        if (reader != nullptr)
            len = reader->lengthInSamples / reader->sampleRate;

        clip.lengthSec = len > 0.0 ? len : 1.0;

        if (projectData.tracks.size() <= (size_t) trackIndex)
            projectData.tracks.resize ((size_t) trackIndex + 1);

        projectData.clips.push_back (clip);   // não remove nada; adiciona
    }

    // MIDI externo + MIDI learn. Todas as entradas disponíveis são abertas;
    // roteamento/filtro por faixa decide o que é usado. Controles de mesa MR18
    // continuam separados; faixas MIDI controlam destinos externos.
    std::vector<std::unique_ptr<juce::MidiInput>> midiInputs;
    juce::MidiDeviceListConnection midiDeviceListConnection;
    juce::StringArray midiDevices;
    MidiRecorder midiRecorder;
    MidiLearnHub midiLearnHub;   // MIDI Learn das janelas de mensagens de envio
    bool midiOnlyRecording = false;
    bool midiRecordingAlongsideAudio = false;   // gravação combinada: MIDI junto com áudio
    int midiLearnParam = -1;      // param id (XAirParams) aguardando CC
    int midiLearnChannel = 0;     // 0=all 1..16
    std::map<int,int> midiCcToParam;   // (canal*128+controller) -> paramId

    // Cenas de plugins (4 botões no topo do Mixer): estados no scenes.xml do
    // projeto; vínculo MIDI de cada botão nas Configurações (global).
    std::array<PluginScene, kNumPluginScenes> pluginScenes;
    std::array<SceneMidiBinding, kNumPluginScenes> sceneMidiBindings;
    std::array<bool, kNumPluginScenes> sceneMidiHeld {};   // estado "pressionado" do CC (borda)
    int sceneMidiLearn = -1;   // botão aguardando CC/Note On (-1 = nenhum)
    SceneScheduleState sceneSchedule;   // agendador das cenas na timeline (transporte)

    static int midiCcKey (int channel, int cc)
    {
        const int ch = juce::jlimit (1, 16, channel);
        return (ch - 1) * 128 + juce::jlimit (0, 127, cc);
    }

    void setupMidiOpenInputs()
    {
        const auto available = juce::MidiInput::getAvailableDevices();

        for (const auto& d : available)
        {
            if (auto midiInput = juce::MidiInput::openDevice (d.identifier, this))
            {
                midiInput->start();
                midiInputs.push_back (std::move (midiInput));
            }
        }
    }

    void rescanMidiInputs()
    {
        for (auto& midiInput : midiInputs)
            if (midiInput != nullptr)
                midiInput->stop();
        midiInputs.clear();

        setupMidiOpenInputs();

        midiDevices.clear();
        for (const auto& d : juce::MidiInput::getAvailableDevices())
            midiDevices.add (d.name);
    }

    void setupMidi()
    {
        midiDevices.clear();
        setupMidiOpenInputs();

        for (const auto& d : juce::MidiInput::getAvailableDevices())
            midiDevices.add (d.name);

        midiDeviceListConnection = juce::MidiDeviceListConnection::make (
            [this]
            {
                juce::Component::SafePointer<MainComponent> safe (this);
                juce::MessageManager::callAsync ([safe]
                {
                    if (safe != nullptr)
                    {
                        safe->rescanMidiInputs();
                        safe->player.getMidiRouter().refreshOutputs();
                    }
                });
            });
    }

    void startMidiLearn (int paramId, int midiChannel) { midiLearnParam = paramId; midiLearnChannel = midiChannel; }
    void cancelMidiLearn() { midiLearnParam = -1; }

    static bool midiSourceAccepted (const Session::TrackDef& t, const juce::String& sourceId, int incomingChannel)
    {
        if (! t.midiInputAllSources)
        {
            if (t.midiInputId.isNotEmpty() && t.midiInputId != sourceId)
                return false;
            if (t.midiInputId.isEmpty())
                return false;
        }

        if (t.midiInputChannel != 0 && incomingChannel != t.midiInputChannel)
            return false;

        return true;
    }

    void routeIncomingMidiThru (const juce::String& sourceId, const juce::MidiMessage& msg)
    {
        // Só mensagens com canal podem ser remapeadas; SysEx passa intacto
        // quando implementado; Fase 1 roteia note/CC/program + resto JUCE.
        for (auto& t : session.trackDefs)
        {
            if (! t.isMidi || ! t.midiThru || t.midiOutputId.isEmpty())
                continue;

            if (! midiSourceAccepted (t, sourceId, msg.getChannel()))
                continue;

            juce::MidiMessage routed = msg;
            if (routed.getChannel() > 0)
                routed.setChannel (juce::jlimit (1, 16, t.midiChannel));

            player.getMidiRouter().sendMessageNow (t.midiOutputId, routed);
        }
    }

    void handleIncomingMidiMessage (juce::MidiInput* source, const juce::MidiMessage& msg) override
    {
        // Callback da thread MIDI do CoreMIDI: nunca tocar UI/session aqui.
        juce::String sourceId;
        if (source != nullptr)
            sourceId = source->getDeviceInfo().identifier;

        juce::Component::SafePointer<MainComponent> safe (this);
        juce::MessageManager::callAsync ([safe, msg, sourceId]
        {
            if (safe != nullptr)
                safe->handleMidiMessageOnMessageThread (msg, sourceId);
        });
    }

    void handleMidiMessageOnMessageThread (const juce::MidiMessage& msg, const juce::String& sourceId = {})
    {
        // MIDI Learn das cenas: a próxima mensagem CC ou Note On vira o gatilho do botão.
        if (sceneMidiLearn >= 0 && sceneMidiLearn < kNumPluginScenes)
        {
            SceneMidiBinding b;

            if (msg.isController())
            {
                b.type = SceneMidiBinding::Type::Cc;
                b.channel = msg.getChannel();
                b.number = msg.getControllerNumber();
            }
            else if (msg.isNoteOn())
            {
                b.type = SceneMidiBinding::Type::Note;
                b.channel = msg.getChannel();
                b.number = msg.getNoteNumber();
            }

            if (b.isValid())
                bindSceneMidi (sceneMidiLearn, b);

            return;   // em Learn, a mensagem não dispara mais nada
        }

        // Gatilhos das cenas (CC / Note On aprendidos). Com um editor de mensagens
        // "Ouvindo", deixa a mensagem ir para ele.
        if (! midiLearnHub.isListening() && handleSceneMidiTrigger (msg))
            return;

        midiLearnHub.deliver (msg);   // janelas "Aprender" (mensagens de envio)
        recordIncomingMidiMessage (msg, sourceId);
        routeIncomingMidiThru (sourceId, msg);

        const int ch = juce::jlimit (0, kNumChannels - 1, msg.getChannel() - 1);

        if (msg.isController())
        {
            const int cc = msg.getControllerNumber();
            const float v = (float) msg.getControllerValue() / 127.0f;

            if (midiLearnParam >= 0)   // MIDI learn
            {
                const int incomingChannel = msg.getChannel();
                if (midiLearnChannel == 0 || midiLearnChannel == incomingChannel)
                {
                    midiCcToParam[midiCcKey (incomingChannel, cc)] = midiLearnParam;
                    midiLearnParam = -1;
                }
            }

            auto it = midiCcToParam.find (midiCcKey (msg.getChannel(), cc));
            if (it != midiCcToParam.end())
            {
                const int pid = it->second;
                if (pid >= 0 && pid < kNumParams)
                {
                    const auto& def = paramDef (pid);
                    const double newValue = (double) def.lo + (double) v * ((double) def.hi - (double) def.lo);
                    session[ch].p[(size_t) pid] = newValue;
                    osc.sendParam (ch, pid, newValue);
                    session.sendChangeMessage();
                }
            }
        }
        else if (msg.isNoteOn() && msg.getVelocity() > 0)
        {
            // ex.: notas 0..3 -> mute groups 1..4
            const int n = msg.getNoteNumber();
            if (n >= 0 && n < kNumMuteGroups) toggleMuteGroup (n);
        }
    }

    //==========================================================================
    // Projeto: importar `.rpp` (Reaper/SWS), salvar/abrir `.mr18`.
    bool importReaper (const File& rpp)
    {
        // Atalhos/aliases do macOS são resolvidos antes de ler o projeto,
        // para a pasta de mídia ser a do projeto real.
        const File realRpp = ReaperImport::resolveProjectFile (rpp);
        auto d = ReaperImport::parse (realRpp);

        if (d.tracks.empty() && d.clips.empty())
            return false;

        projectData = d;
        resetUndoHistory();   // importação começa sem histórico do projeto anterior
        currentProjectDir = realRpp.getParentDirectory();
        lastSaveFolder = File();   // novo projeto: pergunta pasta uma vez
        currentProjectFile = realRpp;
        remoteCheckedRegions.clear();   // projeto trocado: vistos do anterior não valem

        removerTrackMetronomoLegada();   // projetos antigos: track/clipe de metrônomo fora
        syncTrackDefsFromProject();
        arrange.setProject (projectData);
        player.loadProject (projectData);

        if (remoteModoShow != nullptr)
            remoteModoShow->rebuild (false);

        configurarMetronomo();   // clique interno (sem track/clipe)
        loadChainsForCurrentProject();   // chains.xml da pasta do .rpp (ou global)
        loadScenesForCurrentProject();   // scenes.xml (cenas de plugins) da pasta do .rpp (ou global)
        lastTrackStateSignature = timelineTrackSignature();   // evita marcar alteração logo após importar
        projectDirty = true;   // importado do Reaper: ainda não salvo como `.mr18`

        status.setText (TRANS ("Projeto importado:") + " " + realRpp.getFileName()
                            + "  (" + String ((int) d.tracks.size()) + " faixas, "
                            + String ((int) d.clips.size()) + " clipes, "
                            + String (d.missingMediaCount()) + juce::String::fromUTF8 (" mídias ausentes)"),
                        dontSendNotification);
        return true;
    }

    bool saveProject (const File& file)
    {
        const File newDir = file.getParentDirectory();
        const bool sameProjectFolder = (currentProjectDir == newDir);
        const double posBefore = arrange.getPlayhead();
        newDir.createDirectory();

        syncProjectFromTrackDefs();
        syncArrangedTrackHeights();

        if (projectData.name.isEmpty() || projectData.name == "Projeto")
            projectData.name = file.getFileNameWithoutExtension();

        updateProjectNameLabel();

        projectData.projectDir = newDir.getFullPathName();

        // Salvar projeto também garante que toda mídia usada esteja dentro da pasta do projeto.
        const bool mediaChanged = copyTimelineMediaTo (newDir);

        // Backup `.mr18.bak`, preserva `.mr18.bak.prev`, gravação atômica + verify.
        const File backup = file.getSiblingFile (file.getFileName() + ".bak");
        const File backupPrev = file.getSiblingFile (file.getFileName() + ".bak.prev");
        const bool hadOriginal = file.existsAsFile();

        if (hadOriginal)
        {
            // `.bak.prev`: versão anterior do backup, atomicamente.
            if (backup.existsAsFile()
                && ! AtomicFile::copyThenRenameReplace (backup, backupPrev))
                return false;   // original + `.bak` intactos

            // `.mr18.bak`: cópia verificada da original, `.tmp` + rename atômico.
            // Não `deleteFile()` no `.bak` existente antes de verificar nova cópia.
            const File backupTmp = backup.getSiblingFile (backup.getFileName() + ".tmp");
            if (backupTmp.existsAsFile() && ! backupTmp.deleteFile()) return false;
            if (! file.copyFileTo (backupTmp))
            {
                backupTmp.deleteFile();
                return false;   // original intacto; `.bak` anterior intacto
            }

            bool backupVerified = false;
            {
                Project::Data verifyBackup;
                backupVerified = Project::load (verifyBackup, backupTmp, false);
            }

            if (! backupVerified)
            {
                backupTmp.deleteFile();
                return false;   // original intacto; `.bak` anterior intacto
            }

            if (! AtomicFile::renameReplace (backupTmp, backup))
            {
                backupTmp.deleteFile();
                return false;   // original intacto; `.bak` anterior intacto
            }
        }

        const File temp = file.getSiblingFile (file.getFileName() + ".tmp");

        if (temp.existsAsFile())
            temp.deleteFile();

        if (! Project::save (projectData, temp))
        {
            temp.deleteFile();
            return false;
        }

        // Verifica output temporário antes de tocar no original.
        {
            Project::Data verifyTemp;
            if (! Project::load (verifyTemp, temp, false))
            {
                temp.deleteFile();
                return false;   // original não foi modificado
            }
        }

        // Substitui o arquivo real só depois do sucesso (rename atômico no mesmo volume).
        // NUNCA `file.deleteFile()` como fallback; preserva original + `.bak`.
        auto originalValid = [&]() -> bool
        {
            Project::Data check;
            return Project::load (check, file);
        };
        auto backupValid = [&]() -> bool
        {
            if (! backup.existsAsFile()) return false;
            Project::Data check;
            return Project::load (check, backup);
        };
        auto recoverOriginal = [&]() -> bool
        {
            // Se original ainda é válida, nada precisa ser revertido.
            if (originalValid()) return true;
            if (! backupValid()) return false;   // não troca original por backup corrompido
            if (! AtomicFile::restoreReplacing (backup, file, ".restore")) return false;
            return originalValid();   // `.mr18.bak` permanece intacto
        };

        bool renamed = AtomicFile::renameReplace (temp, file);

        if (! renamed)
        {
            // `renameReplace` preserva original; `.bak` restaura se algo mudou.
            if (hadOriginal) (void) recoverOriginal();
            temp.deleteFile();
            return false;   // não apaga output antigo nem marca sucesso
        }

        // Verifica output real antes de `ok`. Se falhar, restaura `.bak`.
        {
            Project::Data verifyFinal;
            if (! Project::load (verifyFinal, file, false))
            {
                if (hadOriginal) (void) recoverOriginal();
                else if (file.existsAsFile())
                {
                    // Não havia original; output incompleto não pode ser sucesso.
                    file.deleteFile();   // sem original para restaurar; output inválido não pode contar como sucesso
                }

                return false;
            }
        }

        currentProjectDir = newDir;
        currentProjectFile = file;
        lastSaveFolder = currentProjectDir;
        projectDirty = false;
        projectData.projectDir = currentProjectDir.getFullPathName();

        // Só recarrega arrange/player se a pasta do projeto mudou ou algum
        // caminho de mídia foi reescrito: a recarga reabre toda a mídia e era o
        // que fazia o salvar parecer travar e "recarregar o projeto".
        if (! sameProjectFolder || mediaChanged)
        {
            arrange.setProject (projectData);
            player.loadProject (projectData);
            arrange.setPlayhead (posBefore);
            player.seekSeconds (posBefore);
        }

        lastTrackStateSignature = timelineTrackSignature();   // não re-marca dirty

        settings.lastProjectPath = file.getFullPathName();
        settings.save();
        discardAutosave();   // salvou: não há mais o que recuperar
        saveChainsNow();     // chains.xml dentro da pasta do projeto
        saveScenesNow();     // scenes.xml (cenas de plugins) junto do chains.xml
        return true;
    }

    // Salvar projeto: sobrescreve o projeto atualmente aberto.
    void salvarProjeto()
    {
        if (currentProjectFile == File() || ! currentProjectFile.hasFileExtension ("mr18"))
        {
            // Sem arquivo ou arquivo de OUTRO formato (ex.: .rpp importado):
            // nunca sobrescrever — pergunta onde salvar como .mr18.
            salvarProjetoComo();
            return;
        }

        if (saveProject (currentProjectFile))
            status.setText (TRANS ("Projeto salvo em") + " " + currentProjectFile.getFullPathName(),
                            dontSendNotification);
        else
            status.setText (TRANS ("Não foi possível salvar o projeto."), dontSendNotification);
    }

    // Salvar projeto como...: escolhe pasta/nome (renomear), copia arquivos da timeline
    // para a nova pasta, sem apagar nada da pasta antiga.
    bool saveProjectAs (File file)
    {
        syncProjectFromTrackDefs();
        syncArrangedTrackHeights();

        if (! file.hasFileExtension ("mr18"))
            file = file.withFileExtension ("mr18");

        const File newDir = file.getParentDirectory();
        const File oldDir = currentProjectDir;
        newDir.createDirectory();

        // Copia os arquivos de áudio da timeline para a nova pasta (não remove os originais).
        if (newDir != oldDir)
            copyTimelineMediaTo (newDir);

        // Renomear projeto: nome = novo nome do arquivo escolhido.
        projectData.name = file.getFileNameWithoutExtension();
        updateProjectNameLabel();

        return saveProject (file);
    }

    // Copia cada arquivo referenciado pelos clipes para `newDir`, sem apagar os originais,
    // e atualiza `clip.file`/`clip.sourceFile` para o caminho copiado.
    // Preserva subpasta de região quando a mídia original está dentro da pasta antiga do projeto.
    bool copyTimelineMediaTo (const File& newDir)
    {
        bool changed = false;
        newDir.createDirectory();

        const File oldDir = currentProjectDir.isDirectory()
                                ? currentProjectDir
                                : (projectData.projectDir.isNotEmpty() ? File (projectData.projectDir) : File());

        for (auto& c : projectData.clips)
        {
            if (c.isClick || c.isMidi)
                continue;   // tenta recuperar também clipes marcados como missing

            File src;

            if (c.file.isNotEmpty())
                src = projectData.resolveMedia (c.file);

            if (! src.existsAsFile() && c.sourceFile.isNotEmpty())
                src = projectData.resolveMedia (c.sourceFile);

            if (! src.existsAsFile())
            {
                File direct (c.file);
                if (direct.existsAsFile()) src = direct;
            }

            if (! src.existsAsFile() && c.sourceFile.isNotEmpty())
            {
                File direct (c.sourceFile);
                if (direct.existsAsFile()) src = direct;
            }

            if (! src.existsAsFile())
                continue;

            File destDir = newDir;

            // Áudio dentro de região -> subpasta `<pastaProjeto>/<nomeDaRegião>/`.
            // Áudio fora de região -> raiz `<pastaProjeto>/`.
            const String regionName = regionFolderNameForClip (projectData, c);

            if (regionName.isNotEmpty())
            {
                destDir = newDir.getChildFile (regionName);
            }
            else if (oldDir != File())
            {
                // Mantém `<pastaProjeto>/<região>/` quando já era subpasta interna.
                const File srcParent = src.getParentDirectory();

                if (srcParent == oldDir)
                {
                    destDir = newDir;
                }
                else if (srcParent.isAChildOf (oldDir))
                {
                    const String rel = srcParent.getRelativePathFrom (oldDir);
                    if (rel.isNotEmpty() && rel != ".")
                        destDir = newDir.getChildFile (rel);
                }
            }

            destDir.createDirectory();

            // Já está na nova pasta? não copia de novo.
            if (src.getParentDirectory() == destDir)
                continue;

            File dest = destDir.getChildFile (src.getFileName());

            // Não sobrescreve arquivo diferente já existente na nova pasta; gera nome único.
            if (dest.existsAsFile() && dest != src)
            {
                const String stem = src.getFileNameWithoutExtension();
                const String ext  = src.getFileExtension();
                int n = 2;
                while (true)
                {
                    dest = destDir.getChildFile (stem + "_" + String (n) + ext);
                    if (! dest.existsAsFile()) break;
                    ++n;
                    if (n > 9999) break;
                }
            }

            bool ok = (dest == src) || dest.existsAsFile();

            if (dest != src && ! ok)
                ok = src.copyFileTo (dest);   // copia; NÃO apaga o original

            if (! ok)
                continue;   // não aponta para um caminho que não existe

            c.file = dest.getFullPathName();
            c.sourceFile = dest.getFullPathName();   // não aponta para fonte externa/temp
            c.missing = false;
            changed = true;
        }

        return changed;
    }

    bool openProject (const File& file)
    {
        Project::Data d;
        bool recoveredFromBackup = false;

        if (! Project::load (d, file))
        {
            // Recuperação: usa o `.bak` criado antes do último salvamento.
            const File backup = file.getSiblingFile (file.getFileName() + ".bak");

            if (! backup.existsAsFile() || ! Project::load (d, backup))
                return false;

            recoveredFromBackup = true;
        }

        projectData = d;
        resetUndoHistory();   // histórico de desfazer não atravessa projetos
        currentProjectDir = file.getParentDirectory();
        currentProjectFile = file;

        if (file.hasFileExtension ("mr18"))
        {
            settings.lastProjectPath = file.getFullPathName();   // persiste já: crash reabre ESTE projeto
            settings.save();
        }

        remoteCheckedRegions.clear();
        updateProjectNameLabel();
        lastSaveFolder = File();   // novo projeto: pergunta pasta uma vez

        lastSaveFolder = currentProjectDir;   // gravações vão para a pasta do projeto reaberto
        if (! file.hasFileExtension ("autosave"))
            addRecentProject (file);   // histórico últimos 10 (não inclui autosave)

        removerTrackMetronomoLegada();   // projetos antigos: track/clipe de metrônomo fora

        // Mídia importada/reaberta: copia para a pasta do projeto e região correta sem apagar original.
        copyTimelineMediaTo (currentProjectDir);
        projectData.projectDir = currentProjectDir.getFullPathName();

        syncTrackDefsFromProject();
        arrange.setProject (projectData);
        player.loadProject (projectData);

        if (remoteModoShow != nullptr)
            remoteModoShow->rebuild (false);

        configurarMetronomo();   // clique interno (sem track/clipe)
        loadChainsForCurrentProject();   // chains.xml da pasta do projeto aberto (ou global)
        loadScenesForCurrentProject();   // scenes.xml (cenas de plugins) do projeto aberto
        lastTrackStateSignature = timelineTrackSignature();   // não re-marca dirty pelo change pendente

        projectDirty = recoveredFromBackup;   // recuperado do backup = precisa salvar de novo
        status.setText ((recoveredFromBackup ? juce::String::fromUTF8 ("Projeto recuperado do backup: ")
                                             : TRANS ("Projeto aberto: "))
                            + file.getFileName(),
                        dontSendNotification);
        return true;
    }

    // ---- Autosave / recuperação ----
    static File autosaveFor (const File& projectFile)
    {
        return projectFile.getSiblingFile (projectFile.getFileName() + ".autosave");
    }

    void writeAutosave()
    {
        if (! hasSavedMr18Project() || ! projectDirty)
            return;

        if (session.recording || recorder.isRecording())
            return;   // não escreve autosave no meio da gravação

        syncProjectFromTrackDefs();
        syncArrangedTrackHeights();
        Project::save (projectData, autosaveFor (currentProjectFile));
    }

    void discardAutosave()
    {
        if (! hasSavedMr18Project())
            return;

        const File a = autosaveFor (currentProjectFile);
        if (a.existsAsFile()) a.deleteFile();
    }

    // Ao abrir o app: se existe autosave mais novo, pergunta se recupera.
    void restoreLastSession()
    {
        if (settings.lastProjectPath.isNotEmpty())
        {
            const juce::File f (settings.lastProjectPath);

            if (f.existsAsFile())
            {
                const juce::File autoF = autosaveFor (f);

                if (autoF.existsAsFile()
                     && (! f.existsAsFile()
                          || autoF.getLastModificationTime() >= f.getLastModificationTime()))
                {
                    juce::Component::SafePointer<MainComponent> safe (this);
                    juce::AlertWindow::showOkCancelBox (
                        juce::AlertWindow::QuestionIcon,
                        juce::String::fromUTF8 ("Recuperar alterações?"),
                        juce::String::fromUTF8 ("Há alterações não salvas do último uso. Deseja recuperá-las?"),
                        juce::String::fromUTF8 ("Recuperar"),
                        juce::String::fromUTF8 ("Descartar"),
                        nullptr,
                        juce::ModalCallbackFunction::create ([safe, f, autoF] (int result)
                        {
                            if (safe == nullptr) return;

                            if (result == 1 && safe->openProject (autoF))
                            {
                                // continua salvando no projeto real
                                safe->currentProjectFile = f;
                                safe->currentProjectDir = f.getParentDirectory();
                                safe->projectDirty = true;
                            }
                            else
                            {
                                autoF.deleteFile();
                                safe->openProject (f);
                            }

                            safe->applyMetronomeSound (safe->settings.metronomeSoundPath);
                        }));

                    return;
                }

                openProject (f);
                applyMetronomeSound (settings.metronomeSoundPath);
                return;
            }
        }

        updateProjectNameLabel();
    }

    void syncTrackDefsFromProject()
    {
        session.trackDefs.clear();

        for (auto& t : projectData.tracks)
        {
            Session::TrackDef d;
            d.name = t.name.substring (0, t.isFolder ? 12 : 25);
            d.inputChannel = t.inputChannel;
            d.outputChannel = t.outputChannel;
            d.armed = t.armed;
            d.muted = t.muted;
            d.solo = t.solo;
            d.isMetronome = t.isMetronome;
            d.inputMetronome = t.inputMetronome;
            d.isMidi = t.isMidi;
            d.isFolder = t.isFolder;
            d.folderId = t.folderId;
            d.folderCollapsed = t.folderCollapsed;
            d.volumeDb = t.volumeDb;
            d.midiOutput = t.midiOutput;
            d.midiOutputId = t.midiOutputId;
            d.midiChannel = juce::jlimit (1, 16, t.midiChannel);
            d.midiInputId = t.midiInputId;
            d.midiInputChannel = juce::jlimit (0, 16, t.midiInputChannel);
            d.midiThru = t.midiThru;
            d.midiInputAllSources = t.midiInputAllSources;
            d.midiSendMessages = t.midiSendMessages;
            d.sceneTriggers = t.sceneTriggers;
            session.trackDefs.push_back (d);
        }

        arrange.rebuildHeaders();
        session.sendChangeMessage();
    }

    juce::String titleRegionName (int regionIndex = -1) const
    {
        if (regionIndex < 0)
            regionIndex = regionIndexAtPosition (projectData, arrange.getPlayhead());

        if (regionIndex < 0 || regionIndex >= (int) projectData.regions.size())
            return juce::String::fromUTF8 ("Sem região");

        const auto& r = projectData.regions[(size_t) regionIndex];
        if (r.name.trim().isNotEmpty())
            return r.name.trim();
        return juce::String::fromUTF8 ("Região ") + juce::String (regionIndex + 1);
    }

    void updateProjectNameLabel()
    {
        const juce::String projectName = projectData.name.isNotEmpty() ? projectData.name
                                                                       : juce::String::fromUTF8 ("Projeto");
        const juce::String regionName = titleRegionName();
        regionNameLabel.setText (regionName);
        projectNameLabel.setText (projectName, juce::dontSendNotification);
        regionNameLabel.setTooltip (regionName + "\n" + projectName);
    }

    // Copia o estado das faixas da sessão para um `Project::Data` (sem efeitos colaterais).
    void copyTrackDefsTo (Project::Data& d) const
    {
        if (d.tracks.size() != session.trackDefs.size())
            d.tracks.resize (session.trackDefs.size());

        for (size_t i = 0; i < session.trackDefs.size(); ++i)
        {
            auto& t = d.tracks[i];
            const auto& s = session.trackDefs[i];
            t.name = s.name.substring (0, s.isFolder ? 12 : 25);
            t.inputChannel = s.inputChannel;
            t.outputChannel = s.outputChannel;
            t.armed = s.armed;
            t.muted = s.muted;
            t.solo = s.solo;
            t.isMetronome = s.isMetronome;
            t.inputMetronome = s.inputMetronome;
            t.isMidi = s.isMidi;
            t.isFolder = s.isFolder;
            t.folderId = s.folderId;
            t.folderCollapsed = s.folderCollapsed;
            t.volumeDb = s.volumeDb;
            t.midiOutput = s.midiOutput;
            t.midiOutputId = s.midiOutputId;
            t.midiChannel = juce::jlimit (1, 16, s.midiChannel);
            t.midiInputId = s.midiInputId;
            t.midiInputChannel = juce::jlimit (0, 16, s.midiInputChannel);
            t.midiThru = s.midiThru;
            t.midiInputAllSources = s.midiInputAllSources;
            t.midiSendMessages = s.midiSendMessages;
            t.sceneTriggers = s.sceneTriggers;
        }

        // Profundidade p/ export .rpp quando há pastas nativas (importado preserva a sua).
        bool hasFolders = false;

        for (const auto& s : session.trackDefs)
            if (s.isFolder || s.folderId > 0)
            {
                hasFolders = true;
                break;
            }

        if (hasFolders)
            for (size_t i = 0; i < session.trackDefs.size() && i < d.tracks.size(); ++i)
                d.tracks[i].folderDepth = session.trackDefs[i].isFolder ? 0
                                                  : session.trackDefs[i].folderId > 0 ? 1 : 0;
    }

    void syncProjectFromTrackDefs()
    {
        if (! restoringUndo)
            projectDirty = true;

        copyTrackDefsTo (projectData);
        player.updateTimelineTracks (projectData.tracks);
    }

    // Altura das faixas (minimizar/expandir) é estado do ArrangeView (Project::Data
    // próprio), não do TrackDef: copia de volta antes de gravar, senão não persiste.
    void syncArrangedTrackHeights()
    {
        const auto& arranged = arrange.project().tracks;

        for (size_t i = 0; i < arranged.size() && i < projectData.tracks.size(); ++i)
            projectData.tracks[i].height = arranged[i].height;
    }

    // Migração: remove a antiga track de metrônomo e seus clipes (o clique agora é interno).
    // Retorna true se algo foi removido.
    bool removerTrackMetronomoLegada()
    {
        bool removed = false;

        for (int ti = (int) projectData.tracks.size(); --ti >= 0;)
        {
            const auto& candidate = projectData.tracks[(size_t) ti];
            if (candidate.isMetronome && candidate.name.equalsIgnoreCase ("CLICK"))
                continue;   // pista CLICK permanente; só legado METRONOMO é removido

            bool legado = projectData.tracks[(size_t) ti].isMetronome;

            // Versões antigas não salvavam `isMetronome`: reconhece pelo clipe Metronome.wav.
            if (! legado)
            {
                for (auto& c : projectData.clips)
                    if (c.track == ti && juce::File (c.file).getFileName().equalsIgnoreCase ("Metronome.wav"))
                        legado = true;
            }

            if (! legado)
                continue;

            for (int ci = (int) projectData.clips.size(); --ci >= 0;)
            {
                auto& c = projectData.clips[(size_t) ci];

                if (c.track == ti)
                    projectData.clips.erase (projectData.clips.begin() + ci);
                else if (c.track > ti)
                    --c.track;
            }

            projectData.tracks.erase (projectData.tracks.begin() + ti);
            removed = true;
        }

        for (int i = (int) session.trackDefs.size(); --i >= 0;)
            if (session.trackDefs[(size_t) i].isMetronome
                && ! session.trackDefs[(size_t) i].name.equalsIgnoreCase ("CLICK"))
                session.trackDefs.erase (session.trackDefs.begin() + i);

        // Remove o WAV gerado antigo (mantém os WAVs customizados do usuário).
        auto oldWav = appDataDir().getChildFile ("metronome").getChildFile ("Metronome.wav");
        if (oldWav.existsAsFile())
            oldWav.deleteFile();

        return removed;
    }

    // Clique interno + pista CLICK; sem clipes ou waveform gerados no metrônomo.
    void configurarMetronomo()
    {
        const bool removeu = removerTrackMetronomoLegada();
        const double projLen = projectData.lengthSeconds();

        // Duração padrão: cobre o projeto inteiro (mínimo de 10 min p/ grade/clique em projeto vazio).
        if (metronomeLengthSec < 4.0 || metronomeLengthSec < projLen)
            metronomeLengthSec = juce::jmax (600.0, projLen);

        if (removeu)
            arrange.setProject (projectData);

        // (Re)carrega a timeline com o clique interno, sem clipe/arquivo de metrônomo.
        player.loadProject (projectData);
        player.setMetronomeSound (settings.metronomeSoundPath);
        player.setMetronomeLength (metronomeLengthSec);
        player.setTimelineLength (juce::jmax (projLen, metronomeLengthSec));
        player.setTimelineClick (clickToggle.getToggleState(), settings.metronomeVolumeDb, settings.metronomeOutputChannel);

        arrange.setMetronomeOn (clickToggle.getToggleState());
        arrange.repaint();
    }

    // Aplica o som do metrônomo (WAV copiado p/ pasta de config; vazio = sintetizado).
    void applyMetronomeSound (const String& soundPath)
    {
        if (soundPath.isNotEmpty())
            settings.metronomeSoundPath = soundPath;

        player.setMetronomeSound (settings.metronomeSoundPath);
        player.setTimelineClick (clickToggle.getToggleState(), settings.metronomeVolumeDb, settings.metronomeOutputChannel);
    }

    // Duração do metrônomo: até onde o clique é gerado, sem WAV/clipe.
    void setMetronomeLength (double totalSec)
    {
        metronomeLengthSec = juce::jmax (0.5, totalSec);

        player.setMetronomeLength (metronomeLengthSec);
        player.setTimelineLength (juce::jmax (projectData.lengthSeconds(), metronomeLengthSec));
    }

    //==========================================================================
    // Entrada virtual METRÔNOMO: gera WAV(s) de clique (por região, ou 1 h sem
    // regiões), normalizados a -0,1 dBFS, e os coloca como clipes na faixa.
    struct MetroEvent { juce::int64 samplePos = 0; bool downbeat = false; };
    struct MetroFile { juce::File file; double startSec = 0.0; double lengthSec = 0.0; };

    // Renderiza um WAV de clique (streaming) e normaliza o pico a -0,1 dBFS.
    bool renderMetroFile (const juce::File& dest, const std::vector<MetroEvent>& events,
                          double lengthSec, double sr,
                          const juce::AudioBuffer<float>* customBuf, double customSr)
    {
        const juce::int64 totalSamples = (juce::int64) std::llround (lengthSec * sr);
        const juce::int64 synthLen = juce::jmax<juce::int64> (1, (juce::int64) std::llround (sr * 0.035));
        const bool useCustom = customBuf != nullptr && customBuf->getNumSamples() > 0 && customSr > 0.0;
        const juce::int64 clickLen = useCustom ? juce::jmax<juce::int64> (1, (juce::int64) std::llround ((double) customBuf->getNumSamples() * sr / customSr))
                                               : synthLen;

        WavAudioFormat wav;
        auto* stream = new juce::FileOutputStream (dest);
        if (stream->failedToOpen())
        {
            delete stream;
            return false;
        }

        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream, sr, 1, 24, {}, 0));
        if (writer == nullptr)
            return false;

        constexpr int chunkSize = 65536;
        juce::AudioBuffer<float> chunk (1, chunkSize);
        size_t evIdx = 0;
        float peak = 0.0f;

        for (juce::int64 pos0 = 0; pos0 < totalSamples; pos0 += chunkSize)
        {
            const int n = (int) juce::jmin<juce::int64> (chunkSize, totalSamples - pos0);
            chunk.clear();

            while (evIdx < events.size() && events[evIdx].samplePos + clickLen <= pos0)
                ++evIdx;

            for (size_t e = evIdx; e < events.size() && events[e].samplePos < pos0 + n; ++e)
            {
                const juce::int64 evPos = events[e].samplePos;
                const juce::int64 out0 = juce::jmax (evPos, pos0);
                const juce::int64 out1 = juce::jmin (evPos + clickLen, pos0 + n);

                for (juce::int64 outPos = out0; outPos < out1; ++outPos)
                {
                    const juce::int64 j = outPos - evPos;
                    float s = 0.0f;

                    if (useCustom)
                    {
                        const double srcPos = (double) j * customSr / sr;
                        const int i0 = (int) std::floor (srcPos);
                        const int i1 = juce::jmin (i0 + 1, customBuf->getNumSamples() - 1);
                        const float frac = (float) (srcPos - (double) i0);
                        s = customBuf->getSample (0, i0) * (1.0f - frac)
                          + customBuf->getSample (0, i1) * frac;
                    }
                    else
                    {
                        const double phase = (double) j / sr;
                        const double env = 1.0 - (double) j / (double) synthLen;
                        const double freq = events[e].downbeat ? 1568.0 : 1046.5;
                        s = (float) (std::sin (juce::MathConstants<double>::pi * 2.0 * freq * phase)
                                     * env * env * 0.35);
                    }

                    const int idx = (int) (outPos - pos0);
                    chunk.setSample (0, idx, chunk.getSample (0, idx) + s);
                }
            }

            for (int i = 0; i < n; ++i)
                peak = juce::jmax (peak, std::abs (chunk.getSample (0, i)));

            if (! writer->writeFromAudioSampleBuffer (chunk, 0, n))
                return false;
        }

        writer.reset();   // fecha/flusha o arquivo antes da 2ª passada

        // Normaliza o pico para -0,1 dBFS (2ª passada streaming, sem carregar tudo).
        if (peak > 1.0e-9f)
        {
            const float gain = (float) (std::pow (10.0, -0.1 / 20.0) / (double) peak);
            const juce::File tmp = dest.withFileExtension ("normalized.wav");

            if (tmp.existsAsFile())
                tmp.deleteFile();

            std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (new juce::FileInputStream (dest), true));
            auto* tmpStream = new juce::FileOutputStream (tmp);

            if (reader == nullptr || tmpStream->failedToOpen())
            {
                delete tmpStream;
                return reader != nullptr;
            }

            std::unique_ptr<juce::AudioFormatWriter> tmpWriter (wav.createWriterFor (tmpStream, sr, 1, 24, {}, 0));
            if (tmpWriter == nullptr)
                return false;

            juce::AudioBuffer<float> buf (1, chunkSize);

            for (juce::int64 p = 0; p < totalSamples; p += chunkSize)
            {
                const int n = (int) juce::jmin<juce::int64> (chunkSize, totalSamples - p);
                reader->read (&buf, 0, n, (int) p, true, false);
                buf.applyGain (0, n, gain);
                tmpWriter->writeFromAudioSampleBuffer (buf, 0, n);
            }

            tmpWriter.reset();
            reader.reset();

            if (dest.existsAsFile())
                dest.deleteFile();

            tmp.moveFileTo (dest);
        }

        return dest.existsAsFile();
    }

    // Gera os WAVs do clique: 1 por região (BPM da região) ou 1 h (sem regiões,
    // respeitando o mapa de tempo). Retorna a quantidade de arquivos criados.
    int renderMetronomeFiles (const juce::String& trackName, const Project::Data& proj, double sr,
                              const juce::File& baseFolder, const juce::String& customPath,
                              std::vector<MetroFile>& out)
    {
        struct Seg { double start = 0.0, end = 0.0, bpm = 120.0; int numerator = 4; int denominator = 4; juce::String name; bool isRegion = false; int seq = 0; };
        std::vector<Seg> segs;

        if (! proj.regions.empty())
        {
            std::vector<Project::Region> regs = proj.regions;
            std::sort (regs.begin(), regs.end(),
                       [] (const Project::Region& a, const Project::Region& b) { return a.startSec < b.startSec; });

            int seq = 0;
            for (auto& r : regs)
            {
                ++seq;
                if (r.endSec <= r.startSec)
                    continue;

                Seg s;
                s.start = r.startSec;
                s.end = r.endSec;
                s.bpm = r.bpm > 0.01 ? r.bpm : proj.bpmAt (r.startSec);
                s.numerator = juce::jmax (1, proj.numeratorAt (r.startSec));
                s.denominator = juce::jmax (1, proj.denominatorAt (r.startSec));
                s.name = r.name;
                s.isRegion = true;
                s.seq = seq;
                segs.push_back (s);
            }
        }
        else if (proj.tempoMap.empty())
        {
            Seg s;
            s.start = 0.0; s.end = 3600.0; s.bpm = juce::jmax (1.0, proj.bpm);
            s.numerator = juce::jmax (1, proj.numerator);
            s.denominator = juce::jmax (1, proj.denominator);
            segs.push_back (s);
        }
        else
        {
            const double limit = 3600.0;
            double firstStart = juce::jmax (0.0, proj.tempoMap.front().timeSec);

            if (firstStart > 0.0)
            {
                Seg s;
                s.start = 0.0; s.end = juce::jmin (firstStart, limit);
                s.bpm = proj.bpmAt (0.0); s.numerator = juce::jmax (1, proj.tempoMap.front().numerator);
                s.denominator = juce::jmax (1, proj.tempoMap.front().denominator);
                segs.push_back (s);
            }

            for (size_t i = 0; i < proj.tempoMap.size(); ++i)
            {
                const auto& tp = proj.tempoMap[i];
                Seg s;
                s.start = juce::jmax (0.0, tp.timeSec);
                s.end = (i + 1 < proj.tempoMap.size()) ? proj.tempoMap[i + 1].timeSec : limit;
                s.end = juce::jmin (s.end, limit);
                if (s.start >= limit || s.end <= s.start)
                    continue;

                s.bpm = juce::jmax (1.0, tp.bpm);
                s.numerator = juce::jmax (1, tp.numerator);
                s.denominator = juce::jmax (1, tp.denominator);
                segs.push_back (s);
            }
        }

        // Som de clique customizado (opcional), como no playback interno.
        std::unique_ptr<juce::AudioBuffer<float>> customBuf;
        double customSr = 0.0;
        if (customPath.isNotEmpty() && juce::File (customPath).existsAsFile())
        {
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();

            std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (juce::File (customPath)));

            if (reader != nullptr)
            {
                customSr = reader->sampleRate;
                customBuf = std::make_unique<juce::AudioBuffer<float>> (1, (int) reader->lengthInSamples);
                reader->read (customBuf.get(), 0, (int) reader->lengthInSamples, 0, true, false);
            }
        }

        const juce::String safeTrack = sanitizeFolderName (trackName);
        int created = 0;

        for (auto& s : segs)
        {
            const double quarterDur = 60.0 / juce::jmax (1.0, s.bpm);
            const int numerator = juce::jmax (1, s.numerator);
            const int denominator = juce::jmax (1, s.denominator);
            const double eventBeatDur = quarterDur * (4.0 / (double) denominator);
            std::vector<MetroEvent> events;

            int eventIndex = 0;
            for (double t = s.start; t < s.end - 1.0e-9; t += eventBeatDur, ++eventIndex)
            {
                MetroEvent ev;
                ev.samplePos = (juce::int64) std::llround ((t - s.start) * sr);
                ev.downbeat = (eventIndex % numerator) == 0;
                events.push_back (ev);
            }

            juce::File dir = baseFolder;
            if (s.isRegion)
            {
                const auto rf = regionFolderNameForPosition (proj, s.start);
                if (rf.isNotEmpty())
                    dir = baseFolder.getChildFile (rf);
            }
            dir.createDirectory();

            const juce::String stem = safeTrack + "_METRO"
                + (s.isRegion ? "-" + juce::String (s.seq).paddedLeft ('0', 2) + "-"
                                   + sanitizeFolderName (s.name.trim().isEmpty() ? juce::String ("Regiao") : s.name)
                              : juce::String());
            juce::String fileName = stem + ".wav";
            int suffix = 2;
            while (dir.getChildFile (fileName).existsAsFile())
                fileName = stem + "_" + juce::String (suffix++) + ".wav";

            const juce::File dest = dir.getChildFile (fileName);

            if (renderMetroFile (dest, events, s.end - s.start, sr,
                                 customBuf.get(), customSr))
            {
                MetroFile mf;
                mf.file = dest;
                mf.startSec = s.start;
                mf.lengthSec = s.end - s.start;
                out.push_back (mf);
                ++created;
            }
        }

        return created;
    }

    juce::String uniqueMetronomeTrackName (int excludeIdx) const
    {
        for (int n = 1;; ++n)
        {
            const juce::String cand = n == 1 ? juce::String ("METRONOMO")
                                             : "METRONOMO " + juce::String (n);
            bool used = false;
            for (size_t i = 0; i < session.trackDefs.size(); ++i)
                if ((int) i != excludeIdx && session.trackDefs[i].name.equalsIgnoreCase (cand))
                    used = true;

            if (! used)
                return cand;
        }
    }

    // Janela modal durante a geração (trava a UI) + clipes na faixa ao final.
    void startMetronomeGeneration (int trackIdx)
    {
        if (trackIdx < 0 || trackIdx >= (int) session.trackDefs.size())
            return;

        const Project::Data projSnapshot = projectData;

        double sr = projectData.sampleRate;
        if (auto* dev = deviceManager.getCurrentAudioDevice())
            sr = dev->getCurrentSampleRate();
        if (sr <= 0.0)
            sr = 48000.0;

        const juce::File baseFolder = projectFolder();
        const juce::String trackName = session.trackDefs[(size_t) trackIdx].name;
        const juce::String customPath = settings.metronomeSoundPath;
        const double playhead = arrange.getPlayhead();

        auto* aw = new juce::AlertWindow (
            juce::String::fromUTF8 ("Gerando metrônomo..."),
            juce::String::fromUTF8 ("Expectativa: gravar o take perfeito\nRealidade: brigando com o metrônomo"),
            juce::AlertWindow::NoIcon);

        aw->enterModalState (true,
                             juce::ModalCallbackFunction::create ([aw] (int) { delete aw; }),
                             false);

        juce::Component::SafePointer<MainComponent> safeThis (this);
        juce::MessageManager::callAsync (
            [safeThis, aw, trackIdx, projSnapshot, sr, baseFolder, trackName, customPath, playhead]
            {
                if (safeThis.getComponent() == nullptr)
                {
                    aw->exitModalState (0);
                    return;
                }

                auto* self = safeThis.getComponent();
                std::vector<MetroFile> files;
                self->renderMetronomeFiles (trackName, projSnapshot, sr, baseFolder, customPath, files);

                // Remove clipes _METRO anteriores desta faixa (regeração).
                for (int ci = (int) self->projectData.clips.size(); --ci >= 0;)
                {
                    auto& c = self->projectData.clips[(size_t) ci];
                    if (c.track == trackIdx
                        && juce::File (c.file).getFileName().containsIgnoreCase ("_METRO"))
                    {
                        juce::File (c.file).deleteFile();
                        self->projectData.clips.erase (self->projectData.clips.begin() + ci);
                    }
                }

                for (auto& f : files)
                {
                    Project::Clip clip;
                    clip.track = trackIdx;
                    clip.positionSec = f.startSec;
                    clip.lengthSec = f.lengthSec;
                    clip.file = f.file.getFullPathName();
                    clip.sourceFile = f.file.getFullPathName();
                    clip.name = f.file.getFileName();
                    self->projectData.clips.push_back (clip);
                }

                // Desmarca o metrônomo interno (sem clique duplicado).
                self->clickToggle.setToggleState (false, dontSendNotification);
                self->settings.metronomeOn = false;
                self->settings.save();
                self->arrange.setMetronomeOn (false);
                self->player.setTimelineClick (false, self->settings.metronomeVolumeDb,
                                               self->settings.metronomeOutputChannel);
                self->aplicarRegraDaUsb();

                self->projectDirty = true;
                self->arrange.setProject (self->projectData);
                self->player.loadProject (self->projectData);
                self->arrange.setPlayhead (playhead);
                self->player.seekSeconds (playhead);
                self->status.setText (files.empty()
                                          ? TRANS ("Não foi possível gerar o metrônomo.")
                                          : TRANS ("Metrônomo gerado na faixa ") + trackName,
                                      dontSendNotification);

                aw->exitModalState (0);
            });
    }

    // IO -> entrada METRÔNOMO: gera nesta faixa (vazia) ou pergunta se cria outra.
    void generateMetronomeForTrack (int idx)
    {
        if (recorder.isRecording()
            || idx < 0 || idx >= (int) session.trackDefs.size())
            return;

        syncProjectFromTrackDefs();

        auto& def = session.trackDefs[(size_t) idx];

        if (def.inputMetronome)
        {
            if (! restoringUndo)
                recordUndo (captureUndoState());   // regerar substitui os _METRO: desfazível, como o caminho de conversão

            startMetronomeGeneration (idx);   // regerar (substitui os _METRO)
            return;
        }

        bool hasAudio = false;
        for (auto& c : projectData.clips)
        {
            if (c.track != idx || c.isClick || c.isMidi)
                continue;
            if (juce::File (c.file).getFileName().containsIgnoreCase ("_METRO"))
                continue;   // clique gerado anteriormente não conta como áudio
            hasAudio = true;
            break;
        }

        if (hasAudio)
        {
            auto* aw = new juce::AlertWindow (
                juce::String::fromUTF8 ("Faixa já tem áudio"),
                juce::String::fromUTF8 ("Esta faixa já tem clipes de áudio gravados.\n\n"
                                        "Criar uma nova faixa METRONOMO e gerar o clique nela?"),
                juce::AlertWindow::WarningIcon);
            aw->addButton (juce::String::fromUTF8 ("Criar nova faixa"), 1,
                           juce::KeyPress (juce::KeyPress::returnKey));
            aw->addButton (juce::String::fromUTF8 ("Cancelar"), 0,
                           juce::KeyPress (juce::KeyPress::escapeKey));

            aw->enterModalState (true,
                juce::ModalCallbackFunction::create (
                    [this, aw] (int result)
                    {
                        delete aw;
                        if (result != 1)
                            return;   // faixa original mantém a entrada que tinha

                        if (! restoringUndo)
                            recordUndo (captureUndoState());

                        session.addTrackDef (uniqueMetronomeTrackName (-1),
                                             Session::TrackDef::kInputOff,
                                             settings.metronomeOutputChannel);
                        auto& nd = session.trackDefs.back();
                        nd.inputMetronome = true;
                        nd.muted = true;
                        nd.armed = false;

                        const int newIdx = (int) session.trackDefs.size() - 1;
                        syncProjectFromTrackDefs();
                        startMetronomeGeneration (newIdx);
                    }),
                false);
            return;
        }

        if (! restoringUndo)
            recordUndo (captureUndoState());

        def.name = uniqueMetronomeTrackName (idx);
        def.inputMetronome = true;
        def.muted = true;
        def.armed = false;
        syncProjectFromTrackDefs();
        startMetronomeGeneration (idx);
    }

    // BPM do projeto (1-300): atualiza grade + clique, sem gerar arquivo.
    // Muda só o tempo-base; nós de mudança de tempo posteriores são preservados.
    void setMetronomeBpm (int bpm)
    {
        bpm = juce::jlimit (1, 300, bpm);

        const double currentBpm = projectData.tempoMap.empty () ? projectData.bpm
                                                                  : projectData.tempoMap.front ().bpm;

        if (juce::approximatelyEqual (currentBpm, (double) bpm))
            return;   // sem mudança: sem passo de undo nem dirty

        if (! restoringUndo)
            recordUndo (captureUndoState());

        projectData.bpm = (double) bpm;

        if (projectData.tempoMap.empty())
        {
            arrange.setBpm ((double) bpm);
            player.setProjectTempo ((double) bpm);
        }
        else
        {
            projectData.tempoMap.front().bpm = (double) bpm;
            arrange.setTempoMap (projectData.tempoMap);
            player.setTempoMap (projectData.tempoMap);
        }
    }

    // Índice do nó de tempo mais próximo de `t` (tolerância em segundos).
    bool tempoNodeIndexAt (double t, int& index) const
    {
        for (int i = 0; i < (int) projectData.tempoMap.size(); ++i)
        {
            if (std::abs (projectData.tempoMap[(size_t) i].timeSec - t) <= 0.05)
            {
                index = i;
                return true;
            }
        }

        return false;
    }

    // Scale BPM on EVERY node (metrical level ÷2/×2 or proportional manual
    // editing). Phase/downbeat times and time signature are preserved.
    void scaleEntireTempoMap (double factor)
    {
        if (! std::isfinite (factor) || factor <= 0.0)
            return;
        if (std::abs (factor - 1.0) < 1.0e-9)
            return;

        if (! restoringUndo)
            recordUndo (captureUndoState());

        if (projectData.tempoMap.empty())
            projectData.tempoMap.push_back ({ 0.0, projectData.bpm,
                                              projectData.numerator, projectData.denominator });

        for (auto& p : projectData.tempoMap)
            p.bpm = juce::jlimit (1.0, 300.0, p.bpm * factor);

        projectData.bpm = projectData.tempoMap.front().bpm;
        arrange.setTempoMap (projectData.tempoMap);
        player.setTempoMap (projectData.tempoMap);
    }

    // Aplica uma transformação de BPM SOMENTE nos nós dentro do trecho
    // selecionado. Um único passo de undo; nenhum clipe/áudio é tocado.
    void editTempoNodesInRange (double startSec, double endSec,
                                const std::function<double (double)>& transform,
                                const juce::String& action)
    {
        if (endSec < startSec)
            std::swap (startSec, endSec);

        const double eps = 1.0e-6;
        auto inRange = [startSec, endSec, eps] (double t)
        {
            return t >= startSec - eps && t <= endSec + eps;
        };

        int count = 0;

        for (const auto& p : projectData.tempoMap)
            if (inRange (p.timeSec))
                ++count;

        if (count == 0)
        {
            status.setText (juce::String::fromUTF8 ("Nenhum nó de tempo dentro do trecho selecionado."),
                            juce::dontSendNotification);
            return;
        }

        if (! restoringUndo)
            recordUndo (captureUndoState());

        int clamped = 0;

        for (auto& p : projectData.tempoMap)
        {
            if (! inRange (p.timeSec))
                continue;

            const double wanted = transform (p.bpm);
            const double value = juce::jlimit (1.0, 300.0, wanted);

            if (std::abs (value - wanted) > 1.0e-9)
                ++clamped;

            p.bpm = value;
        }

        if (! projectData.tempoMap.empty())
            projectData.bpm = projectData.tempoMap.front().bpm;

        arrange.setTempoMap (projectData.tempoMap);
        player.setTempoMap (projectData.tempoMap);

        juce::String msg = action + juce::String::fromUTF8 (" aplicado em ")
                         + juce::String (count)
                         + (count == 1 ? juce::String::fromUTF8 (" nó")
                                       : juce::String::fromUTF8 (" nós"))
                         + juce::String::fromUTF8 (" do trecho.");

        if (clamped > 0)
            msg << " " << clamped
                << (clamped == 1 ? juce::String::fromUTF8 (" nó atingiu")
                                 : juce::String::fromUTF8 (" nós atingiram"))
                << juce::String::fromUTF8 (" o limite 1–300 BPM.");

        msg << juce::String::fromUTF8 (" Nenhum áudio foi alterado.");
        status.setText (msg, juce::dontSendNotification);
    }

    void scaleTempoNodesInRange (double startSec, double endSec, double factor)
    {
        if (! std::isfinite (factor) || factor <= 0.0)
            return;
        if (std::abs (factor - 1.0) < 1.0e-9)
            return;

        const juce::String action = std::abs (factor - 2.0) < 1.0e-9
                                        ? juce::String::fromUTF8 ("×2")
                                        : (std::abs (factor - 0.5) < 1.0e-9
                                               ? juce::String::fromUTF8 ("÷2")
                                               : juce::String::fromUTF8 ("Fator ")
                                                     + juce::String (factor, 3));

        editTempoNodesInRange (startSec, endSec,
                               [factor] (double bpm) { return bpm * factor; },
                               action);
    }

    void adjustTempoNodesInRange (double startSec, double endSec, double deltaBpm)
    {
        if (! std::isfinite (deltaBpm) || std::abs (deltaBpm) < 1.0e-9)
            return;

        const juce::String action = juce::String::fromUTF8 ("Ajuste de ")
                                  + (deltaBpm > 0.0 ? "+" : "")
                                  + juce::String (deltaBpm, 3)
                                  + " BPM";

        editTempoNodesInRange (startSec, endSec,
                               [deltaBpm] (double bpm) { return bpm + deltaBpm; },
                               action);
    }

    void showTempoRangeDialog (double startSec, double endSec)
    {
        if (endSec < startSec)
            std::swap (startSec, endSec);

        const double eps = 1.0e-6;
        auto inRange = [startSec, endSec, eps] (double t)
        {
            return t >= startSec - eps && t <= endSec + eps;
        };

        int count = 0;

        for (const auto& p : projectData.tempoMap)
            if (inRange (p.timeSec))
                ++count;

        if (count == 0)
        {
            juce::AlertWindow::showMessageBoxAsync (
                juce::AlertWindow::InfoIcon,
                juce::String::fromUTF8 ("Editar BPM do trecho"),
                juce::String::fromUTF8 ("Não há nós de tempo dentro deste trecho.\n"
                                        "Crie um nó (clique longo) ou selecione outro intervalo."),
                juce::String::fromUTF8 ("OK"), nullptr);
            return;
        }

        const juce::String rangeText = formatTime (startSec) + juce::String::fromUTF8 ("–")
                                     + formatTime (endSec);
        const juce::String nodeText = juce::String (count)
                                    + (count == 1 ? juce::String::fromUTF8 (" nó de tempo")
                                                  : juce::String::fromUTF8 (" nós de tempo"));

        auto aw = std::make_unique<juce::AlertWindow> (
            juce::String::fromUTF8 ("Editar BPM do trecho"),
            juce::String::fromUTF8 ("Trecho ") + rangeText + juce::String::fromUTF8 (" · ") + nodeText
                + juce::String::fromUTF8 ("\n\nAjuste em BPM: digite 10 para somar, -10 para subtrair, "
                                          "ou use ×2/÷2. Só os nós deste trecho mudam."),
            juce::AlertWindow::QuestionIcon);

        aw->addTextEditor ("delta", "0", juce::String::fromUTF8 ("Ajuste (BPM) — ex.: 10 ou -5"), false);

        auto* preview = new juce::Label();
        preview->setFont (juce::Font (12.0f));
        preview->setColour (juce::Label::textColourId, juce::Colour (0xff7fd4e8));
        preview->setJustificationType (juce::Justification::topLeft);
        preview->setMinimumHorizontalScale (1.0f);
        preview->setSize (440, 58);
        aw->addCustomComponent (preview);

        auto makePreview = [this, inRange] (double delta)
        {
            juce::String text = juce::String::fromUTF8 ("Prévia:");

            int shown = 0;

            for (const auto& p : projectData.tempoMap)
            {
                if (! inRange (p.timeSec))
                    continue;

                if (shown >= 4)
                {
                    text << juce::String::fromUTF8 ("\n  …");
                    break;
                }

                const double next = juce::jlimit (1.0, 300.0, p.bpm + delta);
                text << "\n  " << juce::String (p.bpm, 3)
                     << juce::String::fromUTF8 (" → ")
                     << juce::String (next, 3) << " BPM";
                ++shown;
            }

            return text;
        };

        preview->setText (makePreview (0.0), juce::dontSendNotification);

        if (auto* editor = aw->getTextEditor ("delta"))
        {
            editor->onTextChange = [editor, preview, makePreview]
            {
                const double delta = editor->getText().trim().replaceCharacter (',', '.').getDoubleValue();
                preview->setText (makePreview (delta), juce::dontSendNotification);
            };
        }

        aw->addButton (juce::String::fromUTF8 ("Aplicar ajuste"), 1);
        aw->addButton (juce::String::fromUTF8 ("×2"), 2);
        aw->addButton (juce::String::fromUTF8 ("÷2"), 3);
        aw->addButton (juce::String::fromUTF8 ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));

        auto* raw = aw.release();

        raw->enterModalState (true,
            juce::ModalCallbackFunction::create (
                [this, raw, preview, startSec, endSec] (int result)
                {
                    if (result == 1)
                    {
                        const juce::String typed = raw->getTextEditorContents ("delta").trim().replaceCharacter (',', '.');
                        const double delta = typed.getDoubleValue();

                        if (std::abs (delta) >= 1.0e-9)
                            adjustTempoNodesInRange (startSec, endSec, delta);
                    }
                    else if (result == 2)
                    {
                        scaleTempoNodesInRange (startSec, endSec, 2.0);
                    }
                    else if (result == 3)
                    {
                        scaleTempoNodesInRange (startSec, endSec, 0.5);
                    }

                    delete preview;
                    delete raw;
                }),
            false);
    }

    // Cria/edita um nó de mudança de tempo em `timeSec`: do ponto em diante usa `bpm`;
    // antes dele permanece o tempo configurado anteriormente.
    // Editing an existing node scales EVERY tempo point proportionally.
    void setTempoNodeAt (double timeSec, double bpm)
    {
        bpm = juce::jlimit (1.0, 300.0, std::isfinite (bpm) ? bpm : 1.0);
        const double t = juce::jmax (0.0, timeSec);

        int existingIdx = -1;

        if (tempoNodeIndexAt (t, existingIdx))
        {
            const double originalBpm = projectData.tempoMap[(size_t) existingIdx].bpm;
            if (std::abs (originalBpm - bpm) < 1.0e-9)
                return;   // mesmo BPM no nó: sem passo de undo

            if (originalBpm > 0.0 && std::isfinite (originalBpm))
            {
                scaleEntireTempoMap (bpm / originalBpm);
                return;
            }
        }

        if (! restoringUndo)
            recordUndo (captureUndoState());

        // Garante o nó raiz para preservar o tempo anterior ao novo nó.
        if (projectData.tempoMap.empty())
            projectData.tempoMap.push_back ({ 0.0, projectData.bpm,
                                              projectData.numerator, projectData.denominator });

        int num = projectData.numeratorAt (t);
        int den = projectData.denominator;

        for (auto& p : projectData.tempoMap)
            if (p.timeSec <= t)
                den = p.denominator;

        Project::TempoPoint p { t, bpm, num, den };

        auto it = std::upper_bound (projectData.tempoMap.begin(), projectData.tempoMap.end(), t,
                                    [] (double v, const Project::TempoPoint& pt)
                                    { return v < pt.timeSec; });

        projectData.tempoMap.insert (it, p);

        std::sort (projectData.tempoMap.begin(), projectData.tempoMap.end(),
                   [] (const Project::TempoPoint& a, const Project::TempoPoint& b)
                   { return a.timeSec < b.timeSec; });

        if (! projectData.tempoMap.empty())
            projectData.bpm = projectData.tempoMap.front().bpm;

        arrange.setTempoMap (projectData.tempoMap);
        player.setTempoMap (projectData.tempoMap);
    }

    // BPM + ritmo (numerador/denominador), com 4/4 padrão e padrões editáveis.
    // BPM changed on an existing node scales EVERY BPM proportionally; rhythm-only
    // edits leave every other tempo point's BPM untouched.
    void setTempoNodeAtWithRhythm (double timeSec, double bpm, int numerator, int denominator)
    {
        bpm = juce::jlimit (1.0, 300.0, std::isfinite (bpm) ? bpm : 1.0);
        numerator = juce::jlimit (1, 32, numerator);
        denominator = juce::jlimit (1, 32, denominator);
        const double t = juce::jmax (0.0, timeSec);

        int existingIdx = -1;
        const bool exists = tempoNodeIndexAt (t, existingIdx);

        if (exists)
        {
            const auto& current = projectData.tempoMap[(size_t) existingIdx];
            const bool bpmSame = std::abs (current.bpm - bpm) < 1.0e-9;
            const bool rhythmSame = current.numerator == numerator
                                 && current.denominator == denominator;
            if (bpmSame && rhythmSame)
                return;
        }
        else if (projectData.tempoMap.empty())
        {
            const bool bpmSame = std::abs (projectData.bpm - bpm) < 1.0e-9;
            const bool rhythmSame = projectData.numerator == numerator
                                 && projectData.denominator == denominator;
            if (t <= 0.05 && bpmSame && rhythmSame)
                return;
        }

        if (! restoringUndo)
            recordUndo (captureUndoState());

        if (projectData.tempoMap.empty())
        {
            projectData.tempoMap.push_back ({ 0.0, projectData.bpm,
                                              projectData.numerator, projectData.denominator });
        }

        int currentIdx = -1;
        if (tempoNodeIndexAt (t, currentIdx))
        {
            const double originalBpm = projectData.tempoMap[(size_t) currentIdx].bpm;
            const bool bpmChanged = std::abs (originalBpm - bpm) >= 1.0e-9;

            if (bpmChanged && originalBpm > 0.0 && std::isfinite (originalBpm))
            {
                const double factor = bpm / originalBpm;
                for (auto& p : projectData.tempoMap)
                    p.bpm = juce::jlimit (1.0, 300.0, p.bpm * factor);
            }

            int idx = -1;
            if (tempoNodeIndexAt (t, idx))
            {
                auto& p = projectData.tempoMap[(size_t) idx];
                p.numerator = numerator;
                p.denominator = denominator;
                p.bpm = bpm;
            }
        }
        else
        {
            Project::TempoPoint p { t, bpm, numerator, denominator };

            auto it = std::upper_bound (projectData.tempoMap.begin(), projectData.tempoMap.end(), t,
                                        [] (double v, const Project::TempoPoint& pt)
                                        { return v < pt.timeSec; });

            projectData.tempoMap.insert (it, p);

            std::sort (projectData.tempoMap.begin(), projectData.tempoMap.end(),
                       [] (const Project::TempoPoint& a, const Project::TempoPoint& b)
                       { return a.timeSec < b.timeSec; });
        }

        if (! projectData.tempoMap.empty())
        {
            projectData.bpm = projectData.tempoMap.front().bpm;
            projectData.numerator = juce::jmax (1, projectData.tempoMap.front().numerator);
            projectData.denominator = juce::jmax (1, projectData.tempoMap.front().denominator);
        }

        arrange.setTempoMap (projectData.tempoMap);
        player.setTempoMap (projectData.tempoMap);
    }

    void removeTempoNodeAt (double timeSec)
    {
        int idx = -1;

        if (! tempoNodeIndexAt (timeSec, idx))
            return;   // nada a remover: sem passo de undo

        if (! restoringUndo)
            recordUndo (captureUndoState());

        projectData.tempoMap.erase (projectData.tempoMap.begin() + idx);

        // Se o nó removido era a raiz, o próximo passa a valer desde o início.
        if (idx == 0 && ! projectData.tempoMap.empty())
            projectData.tempoMap.front().timeSec = 0.0;

        if (! projectData.tempoMap.empty())
            projectData.bpm = projectData.tempoMap.front().bpm;

        arrange.setTempoMap (projectData.tempoMap);
        player.setTempoMap (projectData.tempoMap);
    }

    RhythmPickerComponent* addRhythmEditorControls (juce::AlertWindow* aw, int numerator, int denominator)
    {
        if (aw == nullptr) return nullptr;

        numerator = numerator >= 1 && numerator <= 32 ? numerator : 4;
        denominator = denominator >= 1 && denominator <= 32 ? denominator : 4;

        auto* picker = new RhythmPickerComponent (numerator, denominator);
        aw->addCustomComponent (picker);
        return picker;
    }

    // Diálogo do nó de tempo (botão direito no envelope acima da track 1).
    void showTempoNodeDialog (double timeSec)
    {
        const double t = juce::jmax (0.0, timeSec);
        int idx = -1;
        const bool existe = tempoNodeIndexAt (t, idx);
        const double atual = juce::jlimit (1.0, 300.0,
                                           existe ? projectData.tempoMap[(size_t) idx].bpm : projectData.bpmAt (t));
        const int numerator = juce::jmax (1, existe ? projectData.tempoMap[(size_t) idx].numerator
                                                    : projectData.numeratorAt (t));
        const int denominator = juce::jmax (1, existe ? projectData.tempoMap[(size_t) idx].denominator
                                                      : projectData.denominatorAt (t));

        const int totalSeg = (int) std::round (t);
        const String tempoTxt = String (totalSeg / 60) + ":" + String (totalSeg % 60).paddedLeft ('0', 2);

        auto aw = std::make_unique<juce::AlertWindow> (
            juce::String::fromUTF8 ("Mudança de tempo"),
            juce::String::fromUTF8 ("BPM a partir de ") + tempoTxt
                + juce::String::fromUTF8 (" (1 a 300; decimais aceitos).\nRitmo numerador/denominador; padrão 4/4; outros padrões editáveis.")
                + (existe ? juce::String::fromUTF8 ("\nEditar BPM escala todos os nós; editar ritmo afeta só este nó.") : juce::String()),
            juce::AlertWindow::QuestionIcon);

        aw->addTextEditor ("bpm", String (atual, 3), "BPM", false);
        auto* rhythmPicker = addRhythmEditorControls (aw.get(), numerator, denominator);
        aw->addButton ("OK", 1);
        aw->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));

        if (existe)
        {
            aw->addButton (juce::String::fromUTF8 ("Remover"), 2);
            aw->addButton (juce::String::fromUTF8 ("÷2"), 3);
            aw->addButton (juce::String::fromUTF8 ("×2"), 4);
        }

        auto* raw = aw.release();

        raw->enterModalState (true,
            juce::ModalCallbackFunction::create ([this, raw, t, numerator, denominator, rhythmPicker] (int result)
            {
                if (result == 1)
                {
                    const juce::String typed = raw->getTextEditorContents ("bpm").trim().replaceCharacter (',', '.');
                    const double newBpm = typed.getDoubleValue();
                    if (newBpm > 0.0 && std::isfinite (newBpm))
                    {
                        const int num = rhythmPicker != nullptr ? rhythmPicker->getNumerator() : numerator;
                        const int den = rhythmPicker != nullptr ? rhythmPicker->getDenominator() : denominator;
                        setTempoNodeAtWithRhythm (t, newBpm, num, den);
                    }
                }
                else if (result == 2)
                {
                    removeTempoNodeAt (t);
                }
                else if (result == 3)
                {
                    scaleEntireTempoMap (0.5);
                }
                else if (result == 4)
                {
                    scaleEntireTempoMap (2.0);
                }

                delete rhythmPicker;
                delete raw;
            }),
            false);   // deleteWhenDismissed=false; deletamos no callback
    }

    // Diálogo do duplo clique na linha horizontal do metrônomo.
    // Modo Show: tocar região do início ao fim.
    void playRegion (double startSec, double endSec)
    {
        const double start = juce::jmax (0.0, startSec);
        const double end   = juce::jmax (start + 0.01, endSec);

        regionStart = start;
        regionEnd = end;
        regionPlaying = true;

        // Região corrente (para marcar ✓ ao terminar sem interrupção, local ou remoto).
        remoteCurrentRegion = regionIndexAtPosition (projectData, start);

        player.seekSeconds (start);
        arrange.setPlayhead (start);
        armSceneSchedule (start);   // cena agendada exatamente no início da região dispara
        resetXRunCounter();

        auto err = player.play();

        if (err.isNotEmpty())
        {
            regionPlaying = false;
            stopAtRegionEndOnce = false;   // não vaza p/ a próxima reprodução local
            status.setText (err, dontSendNotification);
            return;
        }

        session.playing = true;
        aplicarRegraDaUsb();
    }

    // Pasta do projeto (nativa) para gravações/imports.
    juce::File projectFolder() const
    {
        // Pasta escolhida pelo usuário é a raiz de todo o projeto.
        if (currentProjectDir != juce::File())
            return currentProjectDir;

        if (currentProjectFile != juce::File())
        {
            auto parent = currentProjectFile.getParentDirectory();
            if (parent != juce::File())
                return parent;
        }

        if (projectData.projectDir.isNotEmpty())
            return juce::File (projectData.projectDir);

        if (settings.recordingsFolder != juce::File())
            return settings.recordingsFolder;

        return appDataDir();
    }

    bool hasExplicitProjectFolder() const
    {
        return (currentProjectDir != juce::File())
            || (currentProjectFile != juce::File())
            || projectData.projectDir.isNotEmpty();
    }

    // Nome sanitizado da região para subpasta.
    static juce::String sanitizeFolderName (juce::String s)
    {
        return Project::Data::sanitizeFolderName (std::move (s));
    }

    // Índice da região que contém `positionSec`; -1 se fora.
    static int regionIndexAtPosition (const Project::Data& d, double positionSec)
    {
        for (size_t i = 0; i < d.regions.size(); ++i)
        {
            const auto& r = d.regions[i];

            if (positionSec >= r.startSec - 1.0e-3 && positionSec < r.endSec)
                return (int) i;
        }

        return -1;
    }

    // Nome da subpasta para algo que começa em `positionSec`. Vazio = fora de qualquer região (raiz).
    static juce::String regionFolderNameForPosition (const Project::Data& d, double positionSec)
    {
        const int idx = regionIndexAtPosition (d, positionSec);

        if (idx < 0)
            return {};

        juce::String name = d.regions[(size_t) idx].name;
        if (name.trim().isEmpty()) name = "Regiao " + juce::String (idx + 1);
        return sanitizeFolderName (name);
    }

    static juce::String regionFolderNameForClip (const Project::Data& d, const Project::Clip& c)
    {
        return regionFolderNameForPosition (d, c.positionSec);
    }

    // Se `positionSec` cai dentro de uma região, retorna o fim; senão retorna -1.
    static double regionEndForPosition (const Project::Data& d, double positionSec)
    {
        const int idx = regionIndexAtPosition (d, positionSec);
        return idx >= 0 ? d.regions[(size_t) idx].endSec : -1.0;
    }

    // Modo Show: gravar região nos canais previamente armados.
    void recordRegion (double startSec, double endSec)
    {
        const double start = juce::jmax (0.0, startSec);
        const double end   = juce::jmax (start + 0.01, endSec);

        regionStart = start;
        regionEnd = end;
        regionPlaying = true;

        // Região corrente (para marcar ✓ ao terminar sem interrupção).
        remoteCurrentRegion = regionIndexAtPosition (projectData, start);

        // Sem faixa armada com entrada: não inicia; não deixa auto-salvar pendente.
        bool anyArmed = false;
        for (const auto& td : session.trackDefs)
            if (td.armed && td.inputChannel >= 0) { anyArmed = true; break; }

        if (! anyArmed)
        {
            regionPlaying = false;
            stopAtRegionEndOnce = false;   // não vaza p/ a próxima reprodução local
            modoShowRecording = false;
            modoShowRegionName.clear();
            remoteCurrentRegion = -1;
            status.setText (TRANS ("Nenhuma faixa armada para gravar."), dontSendNotification);
            return;
        }

        // parar se já gravando
        if (recorder.isRecording())
            alternarGravacao();

        // Modo Show: grava automaticamente na pasta do projeto / subpasta com nome da região.
        modoShowRecording = true;
        modoShowRegionName = regionFolderNameForPosition (arrange.project(), start);

        // subpasta da região; se não estiver em região, pasta nativa do projeto
        juce::File destDir = projectFolder();
        if (modoShowRegionName.isNotEmpty())
            destDir = destDir.getChildFile (modoShowRegionName);
        destDir.createDirectory();
        lastSaveFolder = destDir;   // salvar CRU aqui automaticamente

        arrange.setPlayhead (start);
        player.seekSeconds (start);

        // `alternarGravacao` usa tracks `armed` previamente selecionadas.
        alternarGravacao();
    }

    static juce::String fileKey (const juce::File& f)
    {
        return f.getFullPathName().replaceCharacter ('\\', '/').toLowerCase();
    }

    static void addUsedMediaPath (juce::StringArray& used, const juce::File& f)
    {
        if (f != juce::File() && f.existsAsFile())
            used.addIfNotAlreadyThere (fileKey (f));
    }

    // Arquivos na pasta do projeto que NÃO são usados por clipes/mídia da timeline.
    juce::Array<juce::File> findUnusedProjectFiles() const
    {
        juce::Array<juce::File> unused;

        const juce::File folder = projectFolder();
        if (! folder.isDirectory())
            return unused;

        juce::StringArray used;

        auto addUsed = [&used] (const Project::Data& d, const juce::String& path)
        {
            if (path.isEmpty()) return;
            addUsedMediaPath (used, juce::File (path));
            addUsedMediaPath (used, d.resolveMedia (path));
        };

        for (const auto& c : projectData.clips)
        {
            if (c.isClick || c.isMidi)
                continue;

            addUsed (projectData, c.file);
            addUsed (projectData, c.sourceFile);
        }

        // Mantém metadados/projeto e cliques que não são clipes da timeline.
        addUsed (projectData, projectData.clickUp);
        addUsed (projectData, projectData.clickDown);
        addUsed (projectData, settings.metronomeSoundPath);
        addUsedMediaPath (used, currentProjectFile);
        addUsedMediaPath (used, folder.getChildFile ("chains.xml"));
        addUsedMediaPath (used, folder.getChildFile ("scenes.xml"));   // cenas de plugins do projeto

        // Mídia referenciada por estados de desfazer/refazer: apagar quebraria o undo.
        for (const auto& st : undoStack)
            for (const auto& c : st.data.clips)
            {
                addUsed (st.data, c.file);
                addUsed (st.data, c.sourceFile);
            }

        for (const auto& st : redoStack)
            for (const auto& c : st.data.clips)
            {
                addUsed (st.data, c.file);
                addUsed (st.data, c.sourceFile);
            }

        // Pastas de região ativas: não entram na limpeza.
        juce::StringArray regionFolders;
        for (size_t i = 0; i < projectData.regions.size(); ++i)
        {
            juce::String n = projectData.regions[i].name;
            if (n.trim().isEmpty()) n = "Regiao " + juce::String ((int) i + 1);
            regionFolders.addIfNotAlreadyThere (Project::Data::sanitizeFolderName (n));
        }

        // Pastas criadas que NÃO pertencem a nenhuma região da timeline (órfãs).
        // Só sugere se não contiver mídia usada, para não quebrar o projeto.
        juce::Array<juce::File> orphanFolders;
        juce::Array<juce::File> dirs;
        folder.findChildFiles (dirs, juce::File::findDirectories, false, "*");

        for (const auto& d : dirs)
        {
            bool isRegionFolder = false;
            for (const auto& rn : regionFolders)
                if (d.getFileName().equalsIgnoreCase (rn)) { isRegionFolder = true; break; }
            if (isRegionFolder) continue;

            juce::Array<juce::File> inside;
            d.findChildFiles (inside, juce::File::findFiles, true, "*");

            // Só sugere pasta VAZIA ou que contenha apenas áudio (take/região órfã).
            // Nunca lista pastas com .app, .dmg, .zip, backup, código-fonte etc.
            static const juce::StringArray audioExts { ".wav", ".mp3", ".aif", ".aiff",
                                                      ".flac", ".ogg", ".m4a", ".w64" };
            bool containsUsed = false;
            bool onlyAudioOrEmpty = true;

            for (const auto& f : inside)
            {
                if (used.contains (fileKey (f))) { containsUsed = true; break; }

                if (! audioExts.contains (f.getFileExtension().toLowerCase()))
                    onlyAudioOrEmpty = false;
            }

            if (containsUsed) continue;
            if (! inside.isEmpty() && ! onlyAudioOrEmpty) continue;

            orphanFolders.add (d);
            unused.add (d);   // pasta órfã inteira vai para a lista (e para a Lixeira, se selecionada)
        }

        juce::Array<juce::File> kids;
        folder.findChildFiles (kids, juce::File::findFiles, true, "*");   // recursivo

        for (const auto& f : kids)
        {
            if (! f.existsAsFile())
                continue;

            // Ignora lixo do sistema/arquivos ocultos e artefatos de salvamento/recuperação.
            if (f.isHidden() || f.getFileName() == ".DS_Store" || f.getFileName() == "Thumbs.db")
                continue;
            if (f.hasFileExtension ("autosave") || f.hasFileExtension ("bak") || f.hasFileExtension ("tmp"))
                continue;

            // Arquivo dentro de pasta órfã já incluída: não duplica na lista.
            bool insideOrphan = false;
            for (const auto& od : orphanFolders)
                if (f.isAChildOf (od)) { insideOrphan = true; break; }
            if (insideOrphan)
                continue;

            // Não sugere o próprio projeto `.mr18` nem arquivos internos de configuração.
            if (f.hasFileExtension ("mr18"))
                continue;
            if (f == folder.getChildFile ("chains.xml"))
                continue;
            if (f == folder.getChildFile ("scenes.xml"))
                continue;
            if (f == folder.getChildFile ("settings.xml"))
                continue;
            if (f == folder.getChildFile ("recent.xml"))
                continue;
            if (f == folder.getChildFile ("audio.xml"))
                continue;
            if (f == folder.getChildFile ("plugins.xml"))
                continue;

            const juce::String key = fileKey (f);

            if (! used.contains (key))
                unused.add (f);
        }

        unused.sort();   // ordem estável
        return unused;
    }

    // Arquivo -> Converter .RPP para .mr18...
    void showConversionSummary (const RppConversionSummary& s)
    {
        if (! s.ok)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::WarningIcon,
                                                   juce::String::fromUTF8 ("Converter para Reaper para MR18 DAW"),
                                                   s.error.isNotEmpty() ? s.error
                                                                        : juce::String::fromUTF8 ("Falha na conversão."));
            return;
        }

        juce::String msg;
        msg << juce::String::fromUTF8 ("Projeto convertido para .mr18\n\n")
            << juce::String::fromUTF8 ("Destino: ") << s.destPath << "\n"
            << juce::String::fromUTF8 ("Faixas: ") << s.tracks << "\n"
            << juce::String::fromUTF8 ("Clipes: ") << s.clips << "\n"
            << juce::String::fromUTF8 ("Regiões: ") << s.regions << "\n"
            << juce::String::fromUTF8 ("Marcadores: ") << s.markers << "\n";

        if (s.audioFolder.isNotEmpty())
            msg << juce::String::fromUTF8 ("Áudio copiado: ") << s.copiedAudio
                << juce::String::fromUTF8 (" arquivo(s)\n  em ") << s.audioFolder << "\n";

        msg << juce::String::fromUTF8 ("Mídias ausentes: ") << s.missingMedia;

        juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::InfoIcon,
                                               juce::String::fromUTF8 ("Conversão concluída"),
                                               msg);
    }

    void converterRppParaMr18()
    {
        chooser = std::make_unique<FileChooser> (juce::String::fromUTF8 ("Escolha o projeto REAPER (.rpp)"),
                                                 settings.recordingsFolder, "*.rpp;*.RPP");

        chooser->launchAsync (juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
                              {
                                  const juce::File rpp = fc.getResult();

                                  if (! rpp.existsAsFile())
                                      return;

                                  chooser = std::make_unique<FileChooser> (
                                      juce::String::fromUTF8 ("Salvar projeto MR18 (.mr18)"),
                                      rpp.withFileExtension ("mr18"), "*.mr18", true);

                                  chooser->launchAsync (juce::FileBrowserComponent::saveMode
                                                            | juce::FileBrowserComponent::canSelectFiles
                                                            | juce::FileBrowserComponent::warnAboutOverwriting,
                                      [this, rpp] (const juce::FileChooser& fc2)
                                      {
                                          juce::File dest = fc2.getResult();

                                          if (dest == juce::File())
                                              return;

                                          if (! dest.hasFileExtension ("mr18"))
                                              dest = dest.withFileExtension ("mr18");

                                          juce::AlertWindow::showYesNoCancelBox (
                                              juce::AlertWindow::QuestionIcon,
                                              juce::String::fromUTF8 ("Converter para Reaper para MR18 DAW"),
                                              juce::String::fromUTF8 ("Copiar os arquivos de áudio para a subpasta Audio junto do .mr18?"),
                                              juce::String::fromUTF8 ("Copiar"),
                                              juce::String::fromUTF8 ("Não copiar"),
                                              juce::String::fromUTF8 ("Cancelar"),
                                              nullptr,
                                              juce::ModalCallbackFunction::create (
                                                  [this, rpp, dest] (int result)
                                                  {
                                                      if (result == 0)
                                                          return;   // Cancelar

                                                      const auto summary = RppConverter::convert (rpp, dest, result == 1);
                                                      showConversionSummary (summary);
                                                  }));
                                      });
                              });
    }

    void showExportSummary (const RppExportSummary& s)
    {
        if (! s.ok)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::WarningIcon,
                                                    juce::String::fromUTF8 ("Exportar para Reaper"),
                                                    s.error.isNotEmpty() ? s.error
                                                                        : juce::String::fromUTF8 ("Falha na exportação."));
            return;
        }

        juce::String msg;
        msg << juce::String::fromUTF8 ("Projeto exportado para .rpp\n\n")
            << juce::String::fromUTF8 ("Destino: ") << s.destPath << "\n"
            << juce::String::fromUTF8 ("Faixas: ") << s.tracks << "\n"
            << juce::String::fromUTF8 ("Clipes: ") << s.clips << "\n"
            << juce::String::fromUTF8 ("Regiões: ") << s.regions << "\n"
            << juce::String::fromUTF8 ("Marcadores: ") << s.markers << "\n";

        if (s.audioFolder.isNotEmpty())
            msg << juce::String::fromUTF8 ("Áudio copiado: ") << s.copiedAudio
                << juce::String::fromUTF8 (" arquivo(s)\n  em ") << s.audioFolder << "\n";

        msg << juce::String::fromUTF8 ("Mídias ausentes: ") << s.missingMedia;

        juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::InfoIcon,
                                                juce::String::fromUTF8 ("Exportação concluída"),
                                                msg);
    }

    // Arquivo -> Exportar .RPP (Reaper): sessão pronta p/ abrir na outra DAW.
    void exportarRpp()
    {
        if (recorder.isRecording())
        {
            status.setText (juce::String::fromUTF8 ("Pare a gravação antes de exportar."),
                            juce::dontSendNotification);
            return;
        }

        syncProjectFromTrackDefs();

        if (projectData.tracks.empty() && projectData.clips.empty())
        {
            status.setText (juce::String::fromUTF8 ("Nada para exportar: o projeto está vazio."),
                            juce::dontSendNotification);
            return;
        }

        juce::String base = projectData.name.trim();
        if (base.isEmpty()) base = "projeto";

        const juce::File startDir = currentProjectDir.isDirectory() ? currentProjectDir
                                                                    : juce::File (settings.recordingsFolder);
        chooser = std::make_unique<FileChooser> (juce::String::fromUTF8 ("Exportar projeto REAPER (.rpp)"),
                                                 startDir.getChildFile (base + ".rpp"), "*.rpp", true);

        chooser->launchAsync (juce::FileBrowserComponent::saveMode
                                  | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this] (const juce::FileChooser& fc)
                              {
                                  juce::File dest = fc.getResult();

                                  if (dest == juce::File())
                                      return;

                                  if (! dest.hasFileExtension ("rpp"))
                                      dest = dest.withFileExtension ("rpp");

                                  juce::AlertWindow::showYesNoCancelBox (
                                      juce::AlertWindow::QuestionIcon,
                                      juce::String::fromUTF8 ("Exportar para Reaper"),
                                      juce::String::fromUTF8 ("Copiar os arquivos de áudio para a subpasta Audio junto do .rpp?"),
                                      juce::String::fromUTF8 ("Copiar"),
                                      juce::String::fromUTF8 ("Não copiar"),
                                      juce::String::fromUTF8 ("Cancelar"),
                                      nullptr,
                                      juce::ModalCallbackFunction::create (
                                          [this, dest] (int result)
                                          {
                                              if (result == 0)
                                                  return;   // Cancelar

                                              syncProjectFromTrackDefs();
                                              const auto summary = RppExport::exportProject (projectData, dest, result == 1);
                                              showExportSummary (summary);
                                          }));
                              });
    }

    void showStemsSummary (const StemExportSummary& s)
    {
        if (! s.ok)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::WarningIcon,
                                                    juce::String::fromUTF8 ("Exportar stems"),
                                                    s.error.isNotEmpty() ? s.error
                                                                        : juce::String::fromUTF8 ("Falha na exportação."));
            return;
        }

        juce::String msg;
        msg << juce::String::fromUTF8 ("Stems exportadas\n\n")
            << juce::String::fromUTF8 ("Arquivos: ") << s.written << "\n";

        if (s.perRegion)
        {
            msg << juce::String::fromUTF8 ("Regiões: ") << s.regions
                << juce::String::fromUTF8 (" (1 pasta por região, WAVs com a duração de cada região)\n");
        }
        else
        {
            msg << juce::String::fromUTF8 ("Duração: ") << juce::String (s.lengthSec, 2)
                << juce::String::fromUTF8 (" s (") << s.totalSamples << juce::String::fromUTF8 (" amostras, todas iguais)\n");
        }

        msg << juce::String::fromUTF8 ("Plugins: ") << (s.processed ? juce::String::fromUTF8 ("processados\n") : juce::String::fromUTF8 ("seco (cru)\n"));

        if (s.processed && s.maxLatencySamples > 0 && s.sampleRate > 0.0)
        {
            msg << juce::String::fromUTF8 ("Latência compensada: até ")
                << juce::String (1000.0 * (double) s.maxLatencySamples / s.sampleRate, 1) << " ms\n";
        }

        msg << juce::String::fromUTF8 ("Clipes ausentes: ") << s.missingClips << "\n"
            << juce::String::fromUTF8 ("Pasta: ") << s.destFolder;

        juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::InfoIcon,
                                                juce::String::fromUTF8 ("Exportação concluída"),
                                                msg);
    }

    // Exportação -> Render mix/master WAV. Renderiza raw mix stereo + track/clip
    // pan/volume/muted/solo + original gain/fades; optional separate CLICK.
    void renderMixWavCustomRangeExport (bool withClick)
    {
        if (projectData.tracks.empty() || projectData.lengthSeconds() <= 0.0)
        {
            status.setText (juce::String::fromUTF8 ("Nada para renderizar."), juce::dontSendNotification);
            return;
        }

        auto* aw = new juce::AlertWindow (juce::String::fromUTF8 ("Renderizar intervalo WAV"),
                                          juce::String::fromUTF8 ("Intervalo em segundos [início,fim); original não é alterado."),
                                          juce::AlertWindow::QuestionIcon);
        const double projectEnd = projectData.lengthSeconds();
        aw->addTextEditor ("start", "0", juce::String::fromUTF8 ("Início"));
        aw->addTextEditor ("end", juce::String (projectEnd, 3), juce::String::fromUTF8 ("Fim"));
        aw->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        aw->addButton (juce::String::fromUTF8 ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        aw->setVisible (true);

        auto* self = this;
        aw->enterModalState (true,
            juce::ModalCallbackFunction::create ([self, aw, withClick, projectEnd] (int result)
            {
                if (result == 1 && self != nullptr)
                {
                    auto parse = [] (juce::String s) -> double
                    {
                        s = s.trim().replaceCharacter (',', '.');
                        return s.getDoubleValue();
                    };

                    const double startSec = juce::jmax (0.0, parse (aw->getTextEditorContents ("start")));
                    const double endSec = juce::jmin (projectEnd, parse (aw->getTextEditorContents ("end")));

                    if (endSec > startSec)
                        self->renderMixWavExport (withClick, startSec, endSec);
                    else if (self != nullptr)
                        self->status.setText (juce::String::fromUTF8 ("Intervalo inválido."), juce::dontSendNotification);
                }
                delete aw;
            }),
            false);
    }

    void renderMixWavExport (bool withClick, double rangeStartSec = -1.0, double rangeEndSec = -1.0)
    {
        if (recorder.isRecording() || midiOnlyRecording)
        {
            status.setText (juce::String::fromUTF8 ("Pare a gravação antes de renderizar."),
                            juce::dontSendNotification);
            return;
        }

        syncProjectFromTrackDefs();

        if (projectData.tracks.empty() || projectData.lengthSeconds() <= 0.0)
        {
            status.setText (juce::String::fromUTF8 ("Nada para renderizar."),
                            juce::dontSendNotification);
            return;
        }

        const double projectEndSec = projectData.lengthSeconds();
        const double renderStartSec = rangeStartSec >= 0.0 ? juce::jlimit (0.0, projectEndSec, rangeStartSec) : 0.0;
        const double renderEndSec = rangeEndSec > 0.0 ? juce::jlimit (renderStartSec, projectEndSec, rangeEndSec) : projectEndSec;

        if (renderEndSec <= renderStartSec)
        {
            status.setText (juce::String::fromUTF8 ("Intervalo de renderização vazio."),
                            juce::dontSendNotification);
            return;
        }

        const juce::File startDir = currentProjectDir.isDirectory() ? currentProjectDir
                                                                    : juce::File (settings.recordingsFolder);
        const juce::String suggestedName = (projectData.name.isEmpty() ? juce::String ("Projeto") : projectData.name)
                                           + (rangeStartSec >= 0.0 ? "-mix-range" : "-mix")
                                           + (withClick ? "-CLICK.wav" : ".wav");
        juce::File suggested = startDir.getChildFile (juce::File::createLegalFileName (suggestedName));

        chooser = std::make_unique<juce::FileChooser> (juce::String::fromUTF8 ("Renderizar mix/master WAV"),
                                                        suggested, "*.wav");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode
                                  | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this, withClick, renderStartSec, renderEndSec] (const juce::FileChooser& fc)
                              {
                                  juce::File dest = fc.getResult();
                                  if (dest == juce::File()) return;
                                  if (! dest.hasFileExtension ("wav")) dest = dest.withFileExtension ("wav");

                                  struct Task final : public juce::ThreadWithProgressWindow
                                  {
                                      Task (const Project::Data& dataIn, juce::File outputIn, bool clickIn,
                                            double startIn, double endIn, juce::Component* centreIn,
                                            juce::File metronomeSoundIn, float metronomeVolumeDbIn)
                                          : juce::ThreadWithProgressWindow (juce::String::fromUTF8 ("Renderizando mix WAV..."), true, true, 10000, juce::String::fromUTF8 ("Cancelar"), centreIn),
                                            data (dataIn), output (std::move (outputIn)), withClick (clickIn),
                                            renderStartSec (startIn), renderEndSec (endIn),
                                            metronomeSound (std::move (metronomeSoundIn)), metronomeVolumeDb (metronomeVolumeDbIn)
                                      {
                                      }

                                      void run() override
                                      {
                                          const int bits = (data.bitDepth == 16 || data.bitDepth == 32) ? data.bitDepth : 24;
                                          result = MixRender::renderMixWav (data, renderStartSec, renderEndSec, output,
                                              [this] (double frac, const juce::String& msg)
                                              {
                                                  setProgress (juce::jlimit (0.0, 1.0, frac));
                                                  if (msg.isNotEmpty()) setStatusMessage (msg);
                                                  return ! threadShouldExit();
                                              },
                                              true, true, bits, withClick,
                                              metronomeSound, metronomeVolumeDb);
                                      }

                                      void threadComplete (bool userPressedCancel) override
                                      {
                                          const bool wasCancelled = userPressedCancel || result.error == juce::String::fromUTF8 ("Exportação cancelada.");
                                          auto cb = finish;
                                          delete this;
                                          if (cb) cb (wasCancelled, result);
                                      }

                                      Project::Data data;
                                      juce::File output;
                                      bool withClick = false;
                                      double renderStartSec = 0.0;
                                      double renderEndSec = 0.0;
                                      juce::File metronomeSound;
                                      float metronomeVolumeDb = 0.0f;
                                      MixRender::Result result;
                                      std::function<void (bool, const MixRender::Result&)> finish;
                                  };

                                  auto* task = new Task (projectData, dest, withClick, renderStartSec, renderEndSec, this,
                                                         juce::File (settings.metronomeSoundPath),
                                                         (float) settings.metronomeVolumeDb);
                                  task->finish = [this, withClick] (bool cancelled, const MixRender::Result& r)
                                  {
                                      if (cancelled)
                                      {
                                          status.setText (juce::String::fromUTF8 ("Renderização cancelada."), juce::dontSendNotification);
                                          return;
                                      }

                                      if (! r.ok)
                                      {
                                          juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::WarningIcon,
                                                                                  juce::String::fromUTF8 ("Renderizar mix WAV"),
                                                                                  r.error.isNotEmpty() ? r.error : juce::String::fromUTF8 ("Falha."));
                                          return;
                                      }

                                      juce::String msg;
                                      msg << juce::String::fromUTF8 ("Mix WAV criado:\n") << r.outputFile << "\n\n";
                                      msg << juce::String (r.samples) << juce::String::fromUTF8 (" amostras; ");
                                      msg << juce::String::fromUTF8 ("clipes ausentes: ") << r.missingClips << "\n";
                                      if (withClick)
                                          msg << "CLICK separado + mesmo intervalo.";
                                      juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::InfoIcon,
                                                                              juce::String::fromUTF8 ("Renderização concluída"), msg);
                                  };
                                  task->launchThread();
                              });
    }

    void renderMixWavPerRegionExport (bool withClick = false)
    {
        if (recorder.isRecording() || midiOnlyRecording)
        {
            status.setText (juce::String::fromUTF8 ("Pare a gravação antes de renderizar."), juce::dontSendNotification);
            return;
        }

        syncProjectFromTrackDefs();
        if (projectData.tracks.empty() || projectData.regions.empty())
        {
            status.setText (juce::String::fromUTF8 ("Sem faixas/regiões para renderizar."), juce::dontSendNotification);
            return;
        }

        const juce::File startDir = currentProjectDir.isDirectory() ? currentProjectDir
                                                                    : juce::File (settings.recordingsFolder);
        chooser = std::make_unique<juce::FileChooser> (juce::String::fromUTF8 ("Renderizar mix por regiões"), startDir, juce::String());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this, withClick] (const juce::FileChooser& fc)
                              {
                                  const juce::File outDir = fc.getResult();
                                  if (outDir == juce::File()) return;
                                  outDir.createDirectory();
                                  renderMixWavPerRegionOutput (projectData, outDir, withClick, this);
                              });
    }

    void renderMixWavPerRegionOutput (const Project::Data& data, const juce::File& outDir, bool withClick, juce::Component* centre)
    {
        struct Task final : public juce::ThreadWithProgressWindow
        {
            Task (const Project::Data& dataIn, juce::File outputIn, bool clickIn, juce::Component* centreIn,
                  juce::File metronomeSoundIn, float metronomeVolumeDbIn)
                : juce::ThreadWithProgressWindow (juce::String::fromUTF8 ("Renderizando regiões..."), true, true, 10000, juce::String::fromUTF8 ("Cancelar"), centreIn),
                  data (dataIn), output (std::move (outputIn)), withClick (clickIn),
                  metronomeSound (std::move (metronomeSoundIn)), metronomeVolumeDb (metronomeVolumeDbIn) {}

            void run() override
            {
                auto regions = data.regions;
                std::sort (regions.begin(), regions.end(),
                           [] (const Project::Region& a, const Project::Region& b) { return a.startSec < b.startSec; });

                const int bits = (data.bitDepth == 16 || data.bitDepth == 32) ? data.bitDepth : 24;
                const int total = juce::jmax (1, (int) regions.size());

                for (int i = 0; i < (int) regions.size(); ++i)
                {
                    const auto& r = regions[(size_t) i];
                    if (r.endSec <= r.startSec) continue;
                    if (threadShouldExit()) { cancelled = true; return; }

                    juce::String name = StemExport::sanitizeName (r.name);
                    if (name.isEmpty()) name = "regiao";

                    const auto dest = output.getChildFile (juce::File::createLegalFileName (
                        juce::String (i + 1).paddedLeft ('0', 2) + "-" + name + "-mix.wav"));

                    auto renderResult = MixRender::renderMixWav (
                        data, r.startSec, r.endSec, dest,
                        [this, i, total] (double frac, const juce::String& msg)
                        {
                            setProgress (((double) i + juce::jlimit (0.0, 1.0, frac)) / (double) total);
                            if (msg.isNotEmpty()) setStatusMessage (msg);
                            return ! threadShouldExit();
                        },
                        true, true, bits, withClick,
                        metronomeSound, metronomeVolumeDb);

                    if (renderResult.ok) ++rendered;
                    else { ++failed; lastError = renderResult.error; }
                }

                if (threadShouldExit()) cancelled = true;
            }

            void threadComplete (bool userPressedCancel) override
            {
                auto cb = finish;
                const bool wasCancelled = cancelled || userPressedCancel;
                const int w = rendered;
                const int f = failed;
                const auto err = lastError;
                delete this;
                if (cb) cb (wasCancelled, w, f, err);
            }

            Project::Data data;
            juce::File output;
            bool withClick = false;
            bool cancelled = false;
            int rendered = 0;
            int failed = 0;
            juce::String lastError;
            juce::File metronomeSound;
            float metronomeVolumeDb = 0.0f;
            std::function<void (bool, int, int, const juce::String&)> finish;
        };

        auto* task = new Task (data, outDir, withClick, centre,
                               juce::File (settings.metronomeSoundPath), (float) settings.metronomeVolumeDb);
        task->finish = [this] (bool cancelled, int rendered, int failed, const juce::String& err)
        {
            if (cancelled)
            {
                status.setText (juce::String::fromUTF8 ("Renderização cancelada."), juce::dontSendNotification);
                return;
            }

            juce::String msg;
            msg << juce::String::fromUTF8 ("Regiões renderizadas: ") << rendered;
            if (failed > 0) msg << "\nFalhas: " << failed << "\n" << err;
            juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::InfoIcon,
                                                    juce::String::fromUTF8 ("Renderização por regiões"), msg);
        };
        task->launchThread();
    }

    void renderMixWavPerTrackExport (bool withClick = false)
    {
        if (recorder.isRecording() || midiOnlyRecording)
        {
            status.setText (juce::String::fromUTF8 ("Pare a gravação antes de renderizar."), juce::dontSendNotification);
            return;
        }

        syncProjectFromTrackDefs();
        if (projectData.tracks.empty() || projectData.lengthSeconds() <= 0.0)
        {
            status.setText (juce::String::fromUTF8 ("Nada para renderizar."), juce::dontSendNotification);
            return;
        }

        const juce::File startDir = currentProjectDir.isDirectory() ? currentProjectDir
                                                                    : juce::File (settings.recordingsFolder);
        chooser = std::make_unique<juce::FileChooser> (juce::String::fromUTF8 ("Renderizar mix por faixas"), startDir, juce::String());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this, withClick] (const juce::FileChooser& fc)
                              {
                                  const juce::File outDir = fc.getResult();
                                  if (outDir == juce::File()) return;
                                  outDir.createDirectory();
                                  renderMixWavPerTrackOutput (projectData, outDir, withClick, this);
                              });
    }

    void renderMixWavPerTrackOutput (const Project::Data& data, const juce::File& outDir, bool withClick, juce::Component* centre)
    {
        struct Task final : public juce::ThreadWithProgressWindow
        {
            Task (const Project::Data& dataIn, juce::File outputIn, bool clickIn, juce::Component* centreIn,
                  juce::File metronomeSoundIn, float metronomeVolumeDbIn)
                : juce::ThreadWithProgressWindow (juce::String::fromUTF8 ("Renderizando faixas..."), true, true, 10000, juce::String::fromUTF8 ("Cancelar"), centreIn),
                  data (dataIn), output (std::move (outputIn)), withClick (clickIn),
                  metronomeSound (std::move (metronomeSoundIn)), metronomeVolumeDb (metronomeVolumeDbIn) {}

            void run() override
            {
                const double startSec = 0.0;
                const double endSec = data.lengthSeconds();
                if (endSec <= startSec) return;

                const int bits = (data.bitDepth == 16 || data.bitDepth == 32) ? data.bitDepth : 24;
                const double sr = data.sampleRate > 0.0 ? data.sampleRate : 48000.0;

                std::vector<int> trackIndices;
                for (int i = 0; i < (int) data.tracks.size(); ++i)
                {
                    const auto& tr = data.tracks[(size_t) i];
                    if (! tr.isMidi && ! tr.isMetronome && ! tr.isFolder)
                        trackIndices.push_back (i);
                }

                const int total = juce::jmax (1, (int) trackIndices.size());
                int rendered = 0;
                int failed = 0;

                for (int job = 0; job < (int) trackIndices.size(); ++job)
                {
                    if (threadShouldExit()) { cancelled = true; return; }

                    const int trackIndex = trackIndices[(size_t) job];
                    const auto& tr = data.tracks[(size_t) trackIndex];

                    Project::Data single = data;
                    single.tracks.clear();
                    single.tracks.push_back (tr);
                    single.tracks[0].muted = false;
                    single.tracks[0].solo = false;
                    single.tracks[0].isMidi = false;
                    single.tracks[0].isMetronome = false;
                    single.tracks[0].isFolder = false;
                    single.clips.clear();

                    for (const auto& c : data.clips)
                    {
                        if (c.track != trackIndex || c.isMidi || c.isClick || c.muted) continue;
                        Project::Clip cc = c;
                        cc.track = 0;
                        single.clips.push_back (cc);
                    }

                    juce::String name = StemExport::sanitizeName (tr.name);
                    if (name.isEmpty()) name = "faixa";

                    const auto dest = output.getChildFile (juce::File::createLegalFileName (
                        juce::String (trackIndex + 1).paddedLeft ('0', 2) + "-" + name + "-mix.wav"));

                    auto renderResult = MixRender::renderMixWav (
                        single, startSec, endSec, dest,
                        [this, job, total] (double frac, const juce::String& msg)
                        {
                            setProgress (((double) job + juce::jlimit (0.0, 1.0, frac)) / (double) total);
                            if (msg.isNotEmpty()) setStatusMessage (msg);
                            return ! threadShouldExit();
                        },
                        true, true, bits, false);

                    if (renderResult.ok) ++rendered;
                    else { ++failed; lastError = renderResult.error; }
                }

                if (withClick && rendered + failed > 0)
                {
                    const juce::File clickFile = output.getChildFile ("CLICK.wav");
                    if (! MetronomeExport::renderClickWav (
                            clickFile, data, startSec, endSec, sr, bits, metronomeSound,
                            juce::Decibels::decibelsToGain (metronomeVolumeDb)))
                    { ++failed; lastError = "Falha CLICK"; }
                }

                written = rendered;
                failedCount = failed;
                if (threadShouldExit()) cancelled = true;
            }

            void threadComplete (bool userPressedCancel) override
            {
                auto cb = finish;
                const bool wasCancelled = cancelled || userPressedCancel;
                const int w = written;
                const int f = failedCount;
                const auto err = lastError;
                delete this;
                if (cb) cb (wasCancelled, w, f, err);
            }

            Project::Data data;
            juce::File output;
            bool withClick = false;
            bool cancelled = false;
            int written = 0;
            int failedCount = 0;
            juce::String lastError;
            juce::File metronomeSound;
            float metronomeVolumeDb = 0.0f;
            std::function<void (bool, int, int, const juce::String&)> finish;
        };

        auto* task = new Task (data, outDir, withClick, centre,
                               juce::File (settings.metronomeSoundPath), (float) settings.metronomeVolumeDb);
        task->finish = [this] (bool cancelled, int rendered, int failed, const juce::String& err)
        {
            if (cancelled)
            {
                status.setText (juce::String::fromUTF8 ("Renderização cancelada."), juce::dontSendNotification);
                return;
            }

            juce::String msg;
            msg << juce::String::fromUTF8 ("Faixas renderizadas: ") << rendered;
            if (failed > 0) msg << "\nFalhas: " << failed << "\n" << err;
            juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::InfoIcon,
                                                    juce::String::fromUTF8 ("Renderização por faixas"), msg);
        };
        task->launchThread();
    }

    // Exporta o clique do metrônomo como MIDI padrão (.mid): mapa de tempo,
    // compasso e uma nota por tempo (acento no 1º tempo do compasso).
    void exportarCliqueMidi()
    {
        syncProjectFromTrackDefs();

        chooser = std::make_unique<juce::FileChooser> (
            juce::String::fromUTF8 ("Exportar clique MIDI"),
            currentProjectDir.isDirectory() ? currentProjectDir : juce::File (settings.recordingsFolder),
            "*.mid");

        chooser->launchAsync (juce::FileBrowserComponent::saveMode
                                  | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this] (const juce::FileChooser& fc)
                              {
                                  juce::File dest = fc.getResult();

                                  if (dest == juce::File())
                                      return;

                                  if (! dest.hasFileExtension ("mid"))
                                      dest = dest.withFileExtension ("mid");

                                  constexpr int ppq = 960;
                                  const double endSec = juce::jmax (1.0, projectData.lengthSeconds());
                                  const auto segs = CakewalkExport::buildTempoSegments (projectData);

                                  auto toTicks = [&segs] (double sec)
                                  {
                                      return juce::jmax (0.0, std::round (CakewalkExport::beatsAt (segs, sec) * ppq));
                                  };

                                  juce::MidiMessageSequence seq;
                                  seq.addEvent (juce::MidiMessage::textMetaEvent (3, "MR18 DAW: clique e mapa de tempo")
                                                    .withTimeStamp (0.0));

                                  for (size_t k = 0; k < segs.size(); ++k)
                                  {
                                      const double ticks = toTicks (segs[k].t);

                                      seq.addEvent (juce::MidiMessage::tempoMetaEvent (
                                                        (int) std::round (60000000.0 / juce::jmax (1.0, segs[k].bpm)))
                                                        .withTimeStamp (ticks));

                                      if (k == 0 || segs[k].num != segs[k - 1].num || segs[k].den != segs[k - 1].den)
                                          seq.addEvent (juce::MidiMessage::timeSignatureMetaEvent (
                                                            juce::jmax (1, segs[k].num), juce::jmax (1, segs[k].den))
                                                            .withTimeStamp (ticks));
                                  }

                                  int beatInBar = 0;

                                  for (size_t k = 0; k < segs.size(); ++k)
                                  {
                                      const double segStart = juce::jmax (0.0, segs[k].t);
                                      const double segEnd = (k + 1 < segs.size()) ? juce::jmin (endSec, segs[k + 1].t)
                                                                                : endSec;
                                      const double beatDur = 60.0 / juce::jmax (1.0, segs[k].bpm);
                                      const int beatsPerBar = juce::jmax (1, segs[k].num);

                                      for (double t = segStart; t < segEnd - 1.0e-6; t += beatDur)
                                      {
                                          const double ticks = toTicks (t);
                                          const bool accent = (beatInBar == 0);
                                          const int note = accent ? 37 : 36;

                                          seq.addEvent (juce::MidiMessage::noteOn (10, note,
                                                                                  (juce::uint8) (accent ? 110 : 80))
                                                            .withTimeStamp (ticks));
                                          seq.addEvent (juce::MidiMessage::noteOff (10, note)
                                                            .withTimeStamp (ticks + ppq * 0.25));

                                          beatInBar = (beatInBar + 1) % beatsPerBar;
                                      }
                                  }

                                  seq.updateMatchedPairs();

                                  juce::MidiFile midi;
                                  midi.setTicksPerQuarterNote (ppq);
                                  midi.addTrack (seq);

                                  dest.deleteFile();
                                  juce::FileOutputStream out (dest);
                                  bool ok = false;

                                  if (out.openedOk())
                                  {
                                      out.setPosition (0);
                                      out.truncate();
                                      ok = midi.writeTo (out, 1);
                                  }

                                  if (ok)
                                  {
                                      status.setText (juce::String::fromUTF8 ("Clique MIDI exportado: ")
                                                          + dest.getFileName(),
                                                      dontSendNotification);
                                  }
                                  else
                                  {
                                      status.setText (juce::String::fromUTF8 ("Falha ao exportar o clique MIDI."),
                                                      dontSendNotification);
                                  }
                              });
    }

    // Arquivo -> Exportar stems alinhados: projeto completo (1 WAV/faixa) ou
    // por regiões selecionadas (pasta por região, WAVs cortados na região).
    void exportarStems (StemExport::Scope scope)
    {
        if (recorder.isRecording())
        {
            status.setText (juce::String::fromUTF8 ("Pare a gravação antes de exportar."),
                            juce::dontSendNotification);
            return;
        }

        syncProjectFromTrackDefs();

        if (projectData.tracks.empty())
        {
            status.setText (juce::String::fromUTF8 ("Nada para exportar: o projeto está vazio."),
                            juce::dontSendNotification);
            return;
        }

        if (scope == StemExport::Scope::PerRegion && projectData.regions.empty())
        {
            status.setText (juce::String::fromUTF8 ("O projeto não tem regiões."),
                            juce::dontSendNotification);
            return;
        }

        // Passo comum: pergunta Processar/Seco e exporta para a pasta dada.
        auto askProcessedAndExport = [this, scope] (const juce::File& dir, const std::vector<int>& regionIds)
        {
            juce::AlertWindow::showYesNoCancelBox (
                juce::AlertWindow::QuestionIcon,
                juce::String::fromUTF8 ("Exportar stems"),
                juce::String::fromUTF8 ("Processar os inserts do app (VST/AU) das cadeias?\n\n"
                                        "A latência de cada cadeia é compensada automaticamente.\n"
                                        "Seco = áudio cru dos clipes, sem plugins.\n"
                                        "(A mesa/PA não entra em nenhum dos dois.)"),
                juce::String::fromUTF8 ("Processar"),
                juce::String::fromUTF8 ("Seco (cru)"),
                juce::String::fromUTF8 ("Cancelar"),
                nullptr,
                juce::ModalCallbackFunction::create (
                    [this, dir, scope, regionIds] (int result)
                    {
                        if (result == 0)
                            return;   // Cancelar

                        const bool processed = result == 1;
                        StemExport::Processor proc;
                        StemExport::LatencyProvider lat;
                        bool prevBypassAll = false;

                        if (processed)
                        {
                            player.pause();

                            // Latências ANTES do bypass geral:
                            // chainLatencySamples retorna 0 com bypassAll ligado.
                            std::array<int, kNumChannels> latByChannel {};
                            for (int ch = 0; ch < kNumChannels; ++ch)
                                latByChannel[(size_t) ch] = player.chainLatencySamples (ch);

                            // Pausa + bypass geral: a thread de áudio para de
                            // chamar os plugins, e o processamento offline
                            // roda a cadeia sem concorrência.
                            prevBypassAll = player.getBypassAll();
                            player.setBypassAll (true);

                            proc = [this] (int ch, juce::AudioBuffer<float>& b)
                                   { player.processBufferOffline (ch, b); };
                            lat = [latByChannel] (int ch)
                                  { return (ch >= 0 && ch < kNumChannels) ? latByChannel[(size_t) ch] : 0; };
                        }

                        syncProjectFromTrackDefs();
                        const auto summary = StemExport::exportStems (projectData, dir, proc, scope, regionIds, lat,
                                                                      juce::File (settings.metronomeSoundPath),
                                                                      (float) settings.metronomeVolumeDb);

                        if (processed)
                            player.setBypassAll (prevBypassAll);

                        showStemsSummary (summary);
                    }));
        };

        auto chooseFolder = [this, askProcessedAndExport] (const std::vector<int>& regionIds)
        {
            const juce::File startDir = currentProjectDir.isDirectory() ? currentProjectDir
                                                                        : juce::File (settings.recordingsFolder);
            chooser = std::make_unique<FileChooser> (juce::String::fromUTF8 ("Escolha a pasta das stems"),
                                                     startDir);

            chooser->launchAsync (juce::FileBrowserComponent::openMode
                                      | juce::FileBrowserComponent::canSelectDirectories,
                                  [askProcessedAndExport, regionIds] (const juce::FileChooser& fc)
                                  {
                                      juce::File dir = fc.getResult();

                                      if (dir == juce::File())
                                          return;

                                      askProcessedAndExport (dir, regionIds);
                                  });
        };

        if (scope == StemExport::Scope::PerRegion)
        {
            std::vector<Project::Region> regs = projectData.regions;
            std::sort (regs.begin(), regs.end(),
                       [] (const Project::Region& a, const Project::Region& b) { return a.startSec < b.startSec; });

            auto* aw = new juce::AlertWindow (juce::String::fromUTF8 ("Exportar stems por região"),
                                              juce::String::fromUTF8 ("Selecione as regiões (uma ou várias):"),
                                              juce::AlertWindow::QuestionIcon);
            auto* panel = new RegionSelectComponent (regs);
            aw->addCustomComponent (panel);

            aw->addButton (juce::String::fromUTF8 ("Exportar"), 1,
                           juce::KeyPress (juce::KeyPress::returnKey));
            aw->addButton (juce::String::fromUTF8 ("Cancelar"), 0,
                           juce::KeyPress (juce::KeyPress::escapeKey));

            auto* exportBtn = aw->getButton (1);
            exportBtn->setEnabled (panel->selectedCount() > 0);
            panel->onSelectionChanged = [exportBtn, panel] { exportBtn->setEnabled (panel->selectedCount() > 0); };

            aw->enterModalState (true,
                                 juce::ModalCallbackFunction::create (
                                     [aw, panel, chooseFolder] (int result)
                                     {
                                         std::vector<int> ids;

                                         if (result == 1)
                                             ids = panel->selectedRegionIds();

                                         delete panel;
                                         delete aw;

                                         if (result != 1 || ids.empty())
                                             return;

                                         chooseFolder (ids);
                                     }),
                                 false);
        }
        else
        {
            chooseFolder ({});
        }
    }

    // Janela de exportação do Cakewalk (projeto inteiro ou uma região).
    struct CakewalkWindow
    {
        double startSec = 0.0, endSec = 0.0;
        juce::String label;   // nome da região (vazio = projeto inteiro)
    };

    // Exportação -> Exportar para Cakewalk: pasta por janela com 1 WAV alinhado
    // por faixa + MIDI de tempo/marcadores + LEIA-ME (ver CakewalkExport.h).
    void exportarCakewalk()
    {
        if (recorder.isRecording())
        {
            status.setText (juce::String::fromUTF8 ("Pare a gravação antes de exportar."),
                            juce::dontSendNotification);
            return;
        }

        syncProjectFromTrackDefs();

        if (projectData.tracks.empty() || projectData.clips.empty())
        {
            status.setText (juce::String::fromUTF8 ("Nada para exportar: o projeto está vazio."),
                            juce::dontSendNotification);
            return;
        }

        auto chooseParentAndRun = [this] (const std::vector<CakewalkWindow>& windows)
        {
            const juce::File startDir = currentProjectDir.isDirectory() ? currentProjectDir
                                                                        : juce::File (settings.recordingsFolder);

            chooser = std::make_unique<FileChooser> (juce::String::fromUTF8 ("Escolha onde criar a pasta do Cakewalk"),
                                                     startDir);

            chooser->launchAsync (juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectDirectories,
                                  [this, windows] (const juce::FileChooser& fc)
                                  {
                                      const juce::File parent = fc.getResult();

                                      if (! parent.isDirectory())
                                          return;

                                      runCakewalkExport (parent, windows);
                                  });
        };

        juce::AlertWindow::showYesNoCancelBox (
            juce::AlertWindow::QuestionIcon,
            juce::String::fromUTF8 ("Exportar para Cakewalk"),
            juce::String::fromUTF8 ("Exportar o projeto inteiro ou só regiões selecionadas?\n\n"
                                    "Cada exportação cria uma pasta \"<projeto> - Cakewalk\" com um WAV por faixa, "
                                    "um MIDI com o mapa de tempo/marcadores e um LEIA-ME de importação."),
            juce::String::fromUTF8 ("Projeto inteiro"),
            juce::String::fromUTF8 ("Por regiões"),
            juce::String::fromUTF8 ("Cancelar"),
            nullptr,
            juce::ModalCallbackFunction::create (
                [this, chooseParentAndRun] (int result)
                {
                    if (result == 1)
                    {
                        chooseParentAndRun ({ { 0.0, projectData.lengthSeconds (), {} } });
                        return;
                    }

                    if (result != 2)
                        return;

                    if (projectData.regions.empty ())
                    {
                        status.setText (juce::String::fromUTF8 ("O projeto não tem regiões."),
                                        juce::dontSendNotification);
                        return;
                    }

                    std::vector<Project::Region> regs = projectData.regions;
                    std::sort (regs.begin (), regs.end (),
                               [] (const Project::Region& a, const Project::Region& b)
                               { return a.startSec < b.startSec; });

                    auto* aw = new juce::AlertWindow (juce::String::fromUTF8 ("Exportar para Cakewalk por região"),
                                                      juce::String::fromUTF8 ("Selecione as regiões (uma ou várias):"),
                                                      juce::AlertWindow::QuestionIcon);
                    auto* panel = new RegionSelectComponent (regs);
                    aw->addCustomComponent (panel);

                    aw->addButton (juce::String::fromUTF8 ("Exportar"), 1,
                                   juce::KeyPress (juce::KeyPress::returnKey));
                    aw->addButton (juce::String::fromUTF8 ("Cancelar"), 0,
                                   juce::KeyPress (juce::KeyPress::escapeKey));

                    auto* exportBtn = aw->getButton (1);
                    exportBtn->setEnabled (panel->selectedCount () > 0);
                    panel->onSelectionChanged = [exportBtn, panel] { exportBtn->setEnabled (panel->selectedCount () > 0); };

                    aw->enterModalState (true,
                                         juce::ModalCallbackFunction::create (
                                             [aw, panel, chooseParentAndRun, regs] (int result2)
                                             {
                                                 std::vector<int> ids;

                                                 if (result2 == 1)
                                                     ids = panel->selectedRegionIds ();

                                                 delete panel;
                                                 delete aw;

                                                 if (result2 != 1 || ids.empty ())
                                                     return;

                                                 std::vector<CakewalkWindow> windows;

                                                 for (int id : ids)
                                                     for (const auto& r : regs)
                                                         if (r.id == id)
                                                             windows.push_back ({ r.startSec, r.endSec, r.name });

                                                 if (! windows.empty ())
                                                     chooseParentAndRun (windows);
                                             }),
                                         false);
                }));
    }

    void runCakewalkExport (const juce::File& parent, const std::vector<CakewalkWindow>& windows)
    {
        struct Task final : public juce::ThreadWithProgressWindow
        {
            Task (const Project::Data& d, juce::File p, std::vector<CakewalkWindow> w, juce::Component* centre,
                  juce::File clickSample, float clickVolumeDb)
                : juce::ThreadWithProgressWindow (juce::String::fromUTF8 ("Exportando para o Cakewalk..."), true, true, 10000, {}, centre),
                  data (d), parentFolder (std::move (p)), windows (std::move (w)),
                  metronomeSound (std::move (clickSample)), metronomeVolumeDb (clickVolumeDb)
            {
            }

            void run() override
            {
                const int total = (int) windows.size ();

                for (int i = 0; i < total; ++i)
                {
                    if (threadShouldExit ())
                    {
                        cancelled = true;
                        break;
                    }

                    const auto& w = windows[(size_t) i];

                    auto res = CakewalkExport::exportPackage (data, parentFolder, w.startSec, w.endSec, w.label,
                        [this, i, total] (double frac, const juce::String& label)
                        {
                            setProgress (((double) i + frac) / (double) juce::jmax (1, total));

                            if (label.isNotEmpty ())
                                setStatusMessage (label);

                            return ! threadShouldExit ();
                        },
                        metronomeSound,
                        metronomeVolumeDb);

                    results.push_back (res);

                    if (! res.ok)
                    {
                        failed = true;
                        break;
                    }
                }
            }

            void threadComplete (bool userPressedCancel) override
            {
                auto cb = finishCallback;
                const bool wasCancelled = userPressedCancel || cancelled;
                const juce::String lastError = results.empty () ? juce::String() : results.back ().message;
                const int doneCount = (int) results.size ();

                delete this;

                if (cb != nullptr)
                    cb (wasCancelled, failed, lastError, doneCount);
            }

            Project::Data data;
            juce::File parentFolder;
            std::vector<CakewalkWindow> windows;
            std::vector<CakewalkExport::Result> results;
            bool cancelled = false, failed = false;
            juce::File metronomeSound;
            float metronomeVolumeDb = 0.0f;
            std::function<void (bool, bool, const juce::String&, int)> finishCallback;
        };

        auto* task = new Task (projectData, parent, windows, this,
                               juce::File (settings.metronomeSoundPath),
                               (float) settings.metronomeVolumeDb);

        task->finishCallback = [this, parent] (bool wasCancelled, bool wasFailed, const juce::String& lastError, int doneCount)
        {
            if (wasCancelled)
            {
                status.setText (juce::String::fromUTF8 ("Exportação para Cakewalk cancelada."),
                                juce::dontSendNotification);
                return;
            }

            if (wasFailed)
            {
                juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::WarningIcon,
                                                        juce::String::fromUTF8 ("Exportar para Cakewalk"),
                                                        lastError.isNotEmpty () ? lastError
                                                                                : juce::String::fromUTF8 ("Falha na exportação."));
                return;
            }

            juce::String msg;
            msg << juce::String::fromUTF8 ("Pacote(s) do Cakewalk criado(s)\n\n")
                << juce::String::fromUTF8 ("Exportações: ") << doneCount << "\n"
                << juce::String::fromUTF8 ("Pasta: ") << parent.getFullPathName ();

            juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::InfoIcon,
                                                    juce::String::fromUTF8 ("Exportação concluída"),
                                                    msg);
        };

        task->launchThread ();
    }

    // Arquivo -> Backup do projeto: copia a pasta INTEIRA (projeto + mídia + chains)
    // para outro destino, sem apagar nada. Pronto p/ outra máquina.
    void copySanitizedDiagnostic()
    {
        juce::String report;
        report << "MR18 DAW diagnostic" << juce::newLine;
        report << "version=" << MR18_VERSION << juce::newLine;
        report << "os=" << juce::SystemStats::getOperatingSystemName() << juce::newLine;
        report << "os64=" << (juce::SystemStats::isOperatingSystem64Bit() ? "yes" : "no") << juce::newLine;
        report << "arch=" << juce::SystemStats::getCpuModel() << juce::newLine;
        report << "cpuCount=" << juce::SystemStats::getNumCpus() << juce::newLine;
        report << "machineMemoryMb=" << juce::SystemStats::getMemorySizeInMegabytes() << juce::newLine;
        report << "appDataFolder=<redacted>" << juce::newLine;
        report << "projectFolder=<redacted>" << juce::newLine;
        report << "projectName=<redacted>" << juce::newLine;
        report << "sampleRate=" << projectData.sampleRate << juce::newLine;
        report << "bitDepth=" << projectData.bitDepth << juce::newLine;
        report << "numerator=" << projectData.numerator << juce::newLine;
        report << "denominator=" << projectData.denominator << juce::newLine;
        report << "tempoPoints=" << (int) projectData.tempoMap.size() << juce::newLine;
        report << "tracks=" << (int) projectData.tracks.size() << juce::newLine;
        report << "midiTracks=" << (int) std::count_if (projectData.tracks.begin(), projectData.tracks.end(),
                                                     [] (const Project::Track& t) { return t.isMidi; }) << juce::newLine;
        report << "pluginsPerChannelMax=5" << juce::newLine;

        if (auto* dev = deviceManager.getCurrentAudioDevice())
        {
            report << "audioDevice=" << dev->getName() << juce::newLine;
            report << "audioType=" << dev->getTypeName() << juce::newLine;
            report << "sampleRateActual=" << dev->getCurrentSampleRate() << juce::newLine;
            report << "bufferSize=" << dev->getCurrentBufferSizeSamples() << juce::newLine;
        }

        // Não inclui keys, tokens, prompts, conteúdo de projeto/áudio, nomes de
        // arquivos, paths, clipes, plugins específicos ou mensagens com dados.
        juce::SystemClipboard::copyTextToClipboard (report);
        status.setText (juce::String::fromUTF8 ("Diagnóstico sanitizado copiado."), juce::dontSendNotification);
    }

    void backupProjectFolder()
    {
        if (! hasSavedMr18Project() || ! currentProjectDir.isDirectory())
        {
            status.setText (juce::String::fromUTF8 ("Salve o projeto antes de fazer backup."),
                            juce::dontSendNotification);
            return;
        }

        chooser = std::make_unique<FileChooser> (juce::String::fromUTF8 ("Escolha onde salvar o backup"),
                                                 settings.recordingsFolder);

        chooser->launchAsync (juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectDirectories,
                              [this] (const juce::FileChooser& fc)
                              {
                                  auto destParent = fc.getResult();

                                  if (! destParent.isDirectory())
                                      return;

                                  // Garante que o backup tenha o estado atual do projeto/mídia.
                                  saveProject (currentProjectFile);

                                  juce::String base = projectData.name.trim();
                                  if (base.isEmpty()) base = currentProjectFile.getFileNameWithoutExtension();

                                  juce::File dest = destParent.getChildFile (base);
                                  int n = 2;
                                  while (dest.exists())
                                      dest = destParent.getChildFile (base + "_" + juce::String (n++));

                                  if (currentProjectDir.copyDirectoryTo (dest))
                                      status.setText (juce::String::fromUTF8 ("Backup criado em ") + dest.getFullPathName(),
                                                      juce::dontSendNotification);
                                  else
                                      status.setText (juce::String::fromUTF8 ("Não foi possível criar o backup."),
                                                      juce::dontSendNotification);
                              });
    }

    // Arquivo -> Limpar Pasta
    void showCleanFolderDialog()
    {
        if (recorder.isRecording())
        {
            status.setText (juce::String::fromUTF8 ("Pare a gravação antes de limpar a pasta."),
                            juce::dontSendNotification);
            return;
        }

        const juce::File folder = projectFolder();
        auto unused = findUnusedProjectFiles();

        auto* content = new CleanFolderComponent (folder, unused);
        content->setSize (640, 420);

        content->onMovedToTrash = [this]
        {
            // Só arquivos realmente não usados foram removidos: o projeto não mudou.
            arrange.rebuildThumbnails();
            arrange.rebuildBars();
            arrange.repaint();
            status.setText (juce::String::fromUTF8 ("Arquivos selecionados movidos para a Lixeira."),
                            juce::dontSendNotification);
        };

        juce::DialogWindow::LaunchOptions opts;
        WindowWiring::configureOwnedDialog (opts,
                                            { juce::String::fromUTF8 ("Limpar Pasta"), juce::Colour (0xff2a343a), true },
                                            content, this);
        WindowWiring::launchTracked (extraDialogs, opts);   // fechado no destrutor
    }

    // Modo Show ordenável sincronizado com Project::setlist e com acesso remoto.
    std::vector<int> currentModoShowOrder() const
    {
        std::vector<int> order;
        const auto& data = arrange.project();
        const auto& regs = data.regions;

        for (int id : data.setlist)
            for (size_t i = 0; i < regs.size(); ++i)
                if (regs[i].id == id)
                {
                    order.push_back ((int) i);
                    break;
                }

        return order;   // `Project::setlist` é subconjunto; não injetar regiões não selecionadas
    }

    double currentModoShowTotalShowSec() const
    {
        const auto order = currentModoShowOrder();
        const auto& regs = arrange.project().regions;
        double total = 0.0;

        for (int ri : order)
        {
            if (ri < 0 || ri >= (int) regs.size()) continue;
            const auto& r = regs[(size_t) ri];
            total += juce::jmax (0.0, r.endSec - r.startSec);
        }

        if (juce::jlimit (0, 3, arrange.project().regionEndAction) == 2)
        {
            int pos = 0;
            for (int ri : order)
            {
                if (ri < 0 || ri >= (int) regs.size()) continue;
                if (pos + 1 < (int) order.size())   // pausa antes da próxima; não conta pausa final
                    total += juce::jlimit (0, 999, regs[(size_t) ri].pauseAfterSec);
                ++pos;
            }
        }

        return total;
    }

    void setModoShowOrder (const std::vector<int>& order)
    {
        // Não reordena no meio de uma sequência em execução (evita trocar a região atual).
        if (remoteSequenceActive)
            return;

        auto& data = arrange.project();   // lista vazia = playlist vazia (não repopula todas)
        const int n = (int) data.regions.size();
        std::vector<bool> seen ((size_t) n, false);
        std::vector<int> newIds;
        newIds.reserve ((size_t) n);

        for (int idx : order)
        {
            if (idx < 0 || idx >= n) continue;
            if (seen[(size_t) idx]) continue;
            seen[(size_t) idx] = true;
            newIds.push_back (data.regions[(size_t) idx].id);
        }

        if (newIds == data.setlist)
            return;   // mesma ordem: não cria passo de undo nem marca o projeto como sujo

        recordUndo (makeUndoState (data, session.trackDefs, arrange.getPlayhead()));

        data.setlist = std::move (newIds);
        projectData = data;
        projectDirty = true;

        // Ordem única: sidebar da Gravação e a janela do Show acompanham
        // (rebuild(false) = sem reemitir, senão vira recursão).
        arrange.refreshRegionSidebarOrder();

        if (remoteModoShow != nullptr)
            remoteModoShow->rebuild (false);
    }

    void moveModoShowItem (int from, int to)
    {
        auto order = currentModoShowOrder();
        const int n = (int) order.size();
        if (from < 0 || from >= n || n <= 0) return;
        to = juce::jlimit (0, n - 1, to);
        if (from == to) return;

        const int value = order[(size_t) from];
        order.erase (order.begin() + from);
        order.insert (order.begin() + to, value);
        setModoShowOrder (order);
    }

    // Acesso remoto ao Modo Show via browser: http://<ip>/show
    std::unique_ptr<RemoteShowServer> remoteShowServer;
    juce::Component::SafePointer<ModoShowComponent> remoteModoShow;

    // Sequência remota: toca ou grava todas as regiões na ordem de `Project::setlist`.
    bool remoteSequenceActive = false;
    bool remoteSequenceRecording = false;
    int remoteSequencePos = -1;
    int remoteCurrentRegion = -1;
    bool remotePauseActive = false;      // `regionEndAction=2`: pausa entre regiões
    int remotePauseNextPos = -1;
    int remotePauseRemainingSec = 0;
    int remotePauseTotalSec = 0;
    juce::uint32 remotePauseUntilMs = 0;
    std::vector<int> remoteSequenceOrder;
    std::set<int> remoteCheckedRegions;   // visto: executado do início ao fim sem interrupção

    // Monitor remoto por instância. Console X-Air é compartilhado; Bus + visão local são por cliente.
    static constexpr int kMaxRemoteInstances = 10;
    static constexpr juce::int64 kRemoteInstanceTimeoutMs = 5000;   // sem requests: slot liberado

    struct RemoteMonitorInstance
    {
        int bus = 1;
        float busVolume = 0.75f;
        std::array<float, kNumChannels> sends {};
        juce::int64 lastSeenMs = 0;
        bool busSelected = false;                    // Bus escolhido nesta página; trocar exige reload
        juce::String screenMode = "MONITOR_ONLY";    // In Ear padrão
    };
    std::map<juce::String, RemoteMonitorInstance> remoteMonitorInstances;

    static juce::int64 remoteMonitorNowMs()
    {
        return juce::Time::getCurrentTime().toMilliseconds();
    }

    static juce::String remoteMonitorKey (const juce::String& instanceId)
    {
        return instanceId.isNotEmpty() ? instanceId : juce::String ("default");
    }

    void pruneRemoteMonitorInstances (juce::int64 nowMs)
    {
        for (auto it = remoteMonitorInstances.begin(); it != remoteMonitorInstances.end(); )
        {
            if (it->second.lastSeenMs > 0 && nowMs - it->second.lastSeenMs > kRemoteInstanceTimeoutMs)
                it = remoteMonitorInstances.erase (it);
            else
                ++it;
        }
    }

    RemoteMonitorInstance* remoteMonitorInstance (const juce::String& instanceId)
    {
        const juce::String key = remoteMonitorKey (instanceId);
        const juce::int64 nowMs = remoteMonitorNowMs();
        pruneRemoteMonitorInstances (nowMs);

        auto it = remoteMonitorInstances.find (key);
        if (it != remoteMonitorInstances.end())
        {
            it->second.lastSeenMs = nowMs;
            return &it->second;
        }

        if ((int) remoteMonitorInstances.size() >= kMaxRemoteInstances)
            return nullptr;   // não expulsa instâncias ativas; rejeita nova

        auto inserted = remoteMonitorInstances.emplace (key, RemoteMonitorInstance{});
        inserted.first->second.lastSeenMs = nowMs;
        return &inserted.first->second;
    }

    bool leaveRemoteMonitorInstance (const juce::String& instanceId)
    {
        return remoteMonitorInstances.erase (remoteMonitorKey (instanceId)) > 0;
    }

    std::set<int> remoteShowAllowedBusIds() const
    {
        std::set<int> ids;
        juce::StringArray tokens;
        const juce::String savedIds = projectData.showModeAllowedBusIds.isNotEmpty()
            ? projectData.showModeAllowedBusIds
            : arrange.project().showModeAllowedBusIds;
        tokens.addTokens (savedIds, ",", "");

        for (auto token : tokens)
        {
            token = token.trim();
            if (token.isEmpty()) continue;

            const int id = token.getIntValue();
            if (id >= 1 && id <= MR18Osc::kMonitorTargets)
                ids.insert (id);
        }
        return ids;
    }

    void setRemoteShowAllowedBusIds (const std::set<int>& ids)
    {
        juce::StringArray tokens;
        for (int id : ids)
            if (id >= 1 && id <= MR18Osc::kMonitorTargets)
                tokens.add (juce::String (id));

        const juce::String savedIds = tokens.joinIntoString (",");
        projectData.showModeAllowedBusIds = savedIds;
        arrange.project().showModeAllowedBusIds = savedIds;
        projectDirty = true;
    }

    bool remoteShowOnlyAllowedBuses() const { return projectData.showMode || arrange.project().showMode; }

    void setRemoteShowOnlyAllowedBuses (bool enabled)
    {
        projectData.showMode = enabled;
        arrange.project().showMode = enabled;
        projectDirty = true;
    }

    bool remoteInstanceCanAccessShow (const juce::String& instanceId) const
    {
        if (! projectData.showMode && ! arrange.project().showMode)
            return true;

        auto it = remoteMonitorInstances.find (remoteMonitorKey (instanceId));
        if (it == remoteMonitorInstances.end())
            return false;

        const auto allowed = remoteShowAllowedBusIds();
        return allowed.find (it->second.bus) != allowed.end();
    }

    std::vector<std::pair<int, juce::String>> remoteShowBusOptions()
    {
        std::vector<std::pair<int, juce::String>> options;
        for (int bus = 1; bus <= MR18Osc::kMonitorTargets; ++bus)
        {
            juce::String name;
            if (session.oscConnected)
                name = osc.getMonitorBusName (bus);

            juce::String factoryName;
            if (bus <= 6)
                factoryName = "Bus " + juce::String (bus);
            else
                factoryName = "FXSnd" + juce::String (bus - 6);

            options.push_back ({ bus, name.isNotEmpty() ? name : factoryName });
        }
        return options;
    }

    juce::var remoteMonitorInstanceLimitResult() const
    {
        auto* err = new juce::DynamicObject();
        err->setProperty ("instanceLimit", true);
        err->setProperty ("error", "instance_limit");
        err->setProperty ("maxInstances", kMaxRemoteInstances);
        err->setProperty ("message", juce::String::fromUTF8 ("Limite de 10 instâncias simultâneas."));
        err->setProperty ("retryAfterMs", kRemoteInstanceTimeoutMs);
        return juce::var (err);
    }

    juce::var makeRemoteShowState (const juce::String& instanceId = juce::String ("default"))
    {
        updateModoShowNowNext (player.getPositionSeconds());

        auto* monitorInstance = remoteMonitorInstance (instanceId);
        if (monitorInstance == nullptr)
            return remoteMonitorInstanceLimitResult();

        const int remoteMonitorBus = juce::jlimit (1, MR18Osc::kMonitorTargets, monitorInstance->bus);
        monitorInstance->bus = remoteMonitorBus;
        const float remoteMonitorBusVolume = monitorInstance->busVolume;
        const auto& remoteMonitorSends = monitorInstance->sends;

        juce::Array<juce::var> orderVar;
        for (int i : currentModoShowOrder())
            orderVar.add (i);

        juce::Array<juce::var> regionsVar;
        const auto& regs = arrange.project().regions;

        for (size_t i = 0; i < regs.size(); ++i)
        {
            const auto& r = regs[i];
            auto* o = new juce::DynamicObject();
            const juce::Colour c ((juce::uint32) r.colour);

            o->setProperty ("index", (int) i);
            o->setProperty ("id", r.id);
            o->setProperty ("name", r.name.isNotEmpty() ? r.name : (juce::String::fromUTF8 ("Região ") + juce::String ((int) i + 1)));
            o->setProperty ("startSec", r.startSec);
            o->setProperty ("endSec", r.endSec);
            o->setProperty ("duration", juce::jmax (0.0, r.endSec - r.startSec));
            o->setProperty ("colour", r.colour);
            o->setProperty ("colourCss", juce::String::formatted ("#%02x%02x%02x", c.getRed(), c.getGreen(), c.getBlue()));
            o->setProperty ("isCurrent", (int) i == showNowRegion);
            o->setProperty ("isNext", (int) i == showNextRegion);
            o->setProperty ("checked", remoteCheckedRegions.count ((int) i) > 0);
            o->setProperty ("pauseAfterSec", juce::jlimit (0, 999, r.pauseAfterSec));
            regionsVar.add (juce::var (o));
        }

        juce::Array<juce::var> channelsVar;
        for (int ch = 0; ch < kNumChannels; ++ch)
        {
            auto* c = new juce::DynamicObject();
            const auto& src = session[ch];
            const float send = session.oscConnected
                                 ? osc.getChannelMonitorSendLevel (ch, remoteMonitorBus)
                                 : remoteMonitorSends[(size_t) ch];
            c->setProperty ("id", ch);
            c->setProperty ("channelId", ch + 1);
            c->setProperty ("name", src.name.isNotEmpty() ? src.name : ("Canal " + juce::String (ch + 1)));
            c->setProperty ("customName", src.name.isNotEmpty() ? src.name : juce::String());
            c->setProperty ("renderedName", src.name.isNotEmpty() ? src.name : ("Canal " + juce::String (ch + 1)));
            c->setProperty ("muted", src.muted);
            c->setProperty ("fader", src.fader);
            c->setProperty ("mainFader", src.fader);
            c->setProperty ("level", send);
            c->setProperty ("sendLevel", send);
            channelsVar.add (juce::var (c));
        }

        auto* consoleInfo = new juce::DynamicObject();
        consoleInfo->setProperty ("name", remoteConsoleName.isNotEmpty() ? remoteConsoleName : mixerInterfaceName);
        consoleInfo->setProperty ("customName", remoteConsoleName.isNotEmpty() ? remoteConsoleName : juce::String());
        consoleInfo->setProperty ("renderedName", remoteConsoleName.isNotEmpty() ? remoteConsoleName : mixerInterfaceName);
        consoleInfo->setProperty ("consoleName", remoteConsoleName);
        consoleInfo->setProperty ("mixerName", remoteConsoleName);
        consoleInfo->setProperty ("model", remoteConsoleModel);
        consoleInfo->setProperty ("ip", remoteConsoleIp);
        consoleInfo->setProperty ("usbName", mixerInterfaceName);
        consoleInfo->setProperty ("connected", session.oscConnected);
        consoleInfo->setProperty ("source", session.oscConnected ? "xinfo" : "local");

        auto* monitorInfo = new juce::DynamicObject();
        monitorInfo->setProperty ("available", true);
        monitorInfo->setProperty ("hardwareWired", session.oscConnected);
        monitorInfo->setProperty ("name", session.oscConnected ? osc.getMonitorBusName (remoteMonitorBus) : juce::String());
        monitorInfo->setProperty ("reason", session.oscConnected
            ? juce::String::fromUTF8 ("Bus carregado pela mesa X-Air: nome, volume e sends por canal.")
            : juce::String::fromUTF8 ("Sem conexão com mesa: estado local. Conectado, o Bus carrega nome/volume/sends reais por OSC."));

        juce::Array<juce::var> busOptions;
        for (int b = 1; b <= MR18Osc::kMonitorTargets; ++b)
        {
            auto* bus = new juce::DynamicObject();
            juce::String realName;
            if (session.oscConnected)
                realName = osc.getMonitorBusName (b);
            juce::String factoryName;
            if (b <= 6)
                factoryName = "Bus " + juce::String (b);
            else
                factoryName = "FXSnd" + juce::String (b - 6);
            juce::String shownName = realName.isNotEmpty() ? realName : factoryName;
            bus->setProperty ("id", b);
            bus->setProperty ("name", shownName);
            bus->setProperty ("renderedName", shownName);
            bus->setProperty ("customName", realName);
            bus->setProperty ("kind", b <= 6 ? "bus" : "fxsend");
            busOptions.add (juce::var (bus));
        }
        monitorInfo->setProperty ("busOptions", busOptions);
        monitorInfo->setProperty ("selectedBus", remoteMonitorBus);
        monitorInfo->setProperty ("busId", remoteMonitorBus);
        monitorInfo->setProperty ("outputId", remoteMonitorBus);
        monitorInfo->setProperty ("busVolume", session.oscConnected ? osc.getMonitorBusVolume (remoteMonitorBus) : remoteMonitorBusVolume);

        auto* root = new juce::DynamicObject();
        root->setProperty ("project", projectData.name);
        root->setProperty ("channels", channelsVar);
        root->setProperty ("console", juce::var (consoleInfo));
        root->setProperty ("mixer", juce::var (consoleInfo));
        root->setProperty ("renderedName", remoteConsoleName.isNotEmpty() ? remoteConsoleName : mixerInterfaceName);
        root->setProperty ("mixerName", remoteConsoleName);
        root->setProperty ("consoleName", remoteConsoleName);
        const bool canAccessShow = remoteInstanceCanAccessShow (instanceId);
        if (! canAccessShow)
            monitorInstance->screenMode = "MONITOR_ONLY";
        else if (monitorInstance->screenMode != "BOTH"
                 && monitorInstance->screenMode != "SHOW_ONLY"
                 && monitorInstance->screenMode != "MONITOR_ONLY")
            monitorInstance->screenMode = "MONITOR_ONLY";

        root->setProperty ("monitor", juce::var (monitorInfo));
        root->setProperty ("order", orderVar);
        root->setProperty ("regions", regionsVar);
        root->setProperty ("playing", player.isPlaying());
        root->setProperty ("recording", recorder.isRecording());
        root->setProperty ("position", player.getPositionSeconds());
        root->setProperty ("regionPlaying", regionPlaying);
        root->setProperty ("regionEnd", regionEnd);
        root->setProperty ("modoShowRecording", modoShowRecording);
        root->setProperty ("remoteSequenceActive", remoteSequenceActive);
        root->setProperty ("remoteSequenceRecording", remoteSequenceRecording);
        root->setProperty ("remoteSequencePos", remoteSequencePos);
        root->setProperty ("remotePauseActive", remotePauseActive);
        root->setProperty ("remotePauseRemainingSec", remotePauseRemainingSec);
        root->setProperty ("remotePauseTotalSec", remotePauseTotalSec);
        root->setProperty ("pauseActive", remotePauseActive);
        root->setProperty ("pauseRemainingSec", remotePauseRemainingSec);
        root->setProperty ("currentRegion", remoteCurrentRegion);
        root->setProperty ("nowPlayingRegion", showNowRegion);
        root->setProperty ("nextRegion", showNextRegion);
        root->setProperty ("remainingSec", showRemainingSec);
        root->setProperty ("regionEndAction", juce::jlimit (0, 3, projectData.regionEndAction));   // 0=Parar 1=Loopar 2=Avançar 3=TocarFaixaParar
        root->setProperty ("totalShowSec", currentModoShowTotalShowSec());
        root->setProperty ("totalShow", currentModoShowTotalShowSec());

        root->setProperty ("screenMode", monitorInstance->screenMode);
        root->setProperty ("canAccessShow", canAccessShow);
        root->setProperty ("busSelected", monitorInstance->busSelected);
        root->setProperty ("maxRemoteInstances", kMaxRemoteInstances);

        auto regionNameOr = [&regs] (int idx)
        {
            if (idx < 0 || idx >= (int) regs.size())
                return juce::String();

            const auto& r = regs[(size_t) idx];
            return r.name.isNotEmpty() ? r.name : (juce::String::fromUTF8 ("Região ") + juce::String (idx + 1));
        };

        root->setProperty ("nowPlayingName", regionNameOr (showNowRegion));
        root->setProperty ("nextRegionName", regionNameOr (showNextRegion));

        // Volumes rápidos de palco (Click, Guia, VS) e cronômetro do show.
        auto* quickMix = new juce::DynamicObject();
        const char* quickKeys[] = { "click", "guia", "vs" };

        for (int role = 0; role < 3; ++role)
        {
            auto* q = new juce::DynamicObject();
            const int trackIdx = showQuickTrackIndex (role);
            q->setProperty ("found", trackIdx >= 0);
            q->setProperty ("name", showQuickTrackName (role));
            q->setProperty ("volumeDb", showQuickTrackVolumeDb (role));
            quickMix->setProperty (quickKeys[role], juce::var (q));
        }

        root->setProperty ("quickMix", juce::var (quickMix));
        root->setProperty ("showElapsedSec", showElapsedSec);
        root->setProperty ("showClockStarted", showClockStarted);

        juce::Array<juce::var> checkedVar;
        for (int idx : remoteCheckedRegions)
            checkedVar.add (idx);
        root->setProperty ("checked", checkedVar);
        root->setProperty ("checkedRegions", checkedVar);
        return juce::var (root);
    }

    void setRegionPauseAfter (int regionIndex, int pauseAfterSec)
    {
        auto& data = arrange.project();
        if (regionIndex < 0 || regionIndex >= (int) data.regions.size()) return;

        pauseAfterSec = juce::jlimit (0, 999, pauseAfterSec);
        auto& region = data.regions[(size_t) regionIndex];
        if (region.pauseAfterSec == pauseAfterSec) return;

        recordUndo (makeUndoState (data, session.trackDefs, arrange.getPlayhead()));
        region.pauseAfterSec = pauseAfterSec;
        projectData = data;
        projectDirty = true;
    }

    void setProjectRegionEndAction (int regionEndAction)
    {
        regionEndAction = juce::jlimit (0, 3, regionEndAction);
        auto& data = arrange.project();
        if (data.regionEndAction == regionEndAction) return;

        recordUndo (makeUndoState (data, session.trackDefs, arrange.getPlayhead()));
        data.regionEndAction = regionEndAction;
        projectData = data;
        projectDirty = true;

        if (remoteModoShow != nullptr)
            remoteModoShow->regionEndActionBox.setSelectedId (regionEndAction + 1, juce::dontSendNotification);
    }

    // Anti duplo-disparo (clique repetido no celular): mesma região em <350 ms é ignorada.
    bool allowRemoteRegionAction (int index)
    {
        const auto now = juce::Time::getMillisecondCounter();

        if (index == lastRemoteActionRegion && now - lastRemoteActionTime < 350)
            return false;

        lastRemoteActionRegion = index;
        lastRemoteActionTime = now;
        return true;
    }

    // Devolve se a região realmente começou (a sequência usa p/ não travar
    // "ativa" quando o início falha: debounce, erro de play, sem faixa armada).
    bool remotePlayRegion (int index, bool bypassDebounce = false)
    {
        const auto& regs = arrange.project().regions;
        if (index < 0 || index >= (int) regs.size()) return false;
        if (! bypassDebounce && ! allowRemoteRegionAction (index)) return false;

        remoteCurrentRegion = index;
        const auto& r = regs[(size_t) index];
        stopAtRegionEndOnce = false;
        playRegion (r.startSec, r.endSec);
        return regionPlaying;
    }

    bool remoteRecordRegion (int index, bool bypassDebounce = false)
    {
        const auto& regs = arrange.project().regions;
        if (index < 0 || index >= (int) regs.size()) return false;
        if (! bypassDebounce && ! allowRemoteRegionAction (index)) return false;

        remoteCurrentRegion = index;
        const auto& r = regs[(size_t) index];
        stopAtRegionEndOnce = false;
        recordRegion (r.startSec, r.endSec);
        return recorder.isRecording();
    }

    // Top remoto Tocar/Gravar toda a playlist; `order` = `Project::setlist`.
    void remoteStartSequence (bool record)
    {
        // Toggle: iniciar de novo durante a sequência para (mesmo efeito do 2º clique).
        if (remoteSequenceActive || remotePauseActive)
        {
            remoteStop();
            return;
        }

        auto order = currentModoShowOrder();
        if (order.empty()) return;

        remoteStop();   // reseta estado anterior sem limpar vistos antes...
        remoteSequenceOrder = std::move (order);   // playlist somente regiões selecionadas
        remoteSequenceActive = true;
        remoteSequenceRecording = record;
        remoteSequencePos = -1;
        remotePauseActive = false;
        remotePauseNextPos = -1;
        remotePauseRemainingSec = 0;
        remotePauseTotalSec = 0;

        remoteStartSequencePos (0);
    }

    void remoteStop()
    {
        remoteSequenceActive = false;
        remoteSequencePos = -1;
        remoteCurrentRegion = -1;
        remotePauseActive = false;
        remotePauseNextPos = -1;
        remotePauseRemainingSec = 0;
        remotePauseTotalSec = 0;
        remotePauseUntilMs = 0;
        regionPlaying = false;

        if (recorder.isRecording())
            alternarGravacao();   // gravação remota: para + salva automaticamente
        else if (player.isPlaying())
            pararReproducao();    // pausa na música atual
        else
            session.playing = false;
    }

    // PÂNICO (kit de palco, botão /show): para reprodução/gravação e liga o
    // bypass geral. O bypass geral pausa o processamento de plugins (sinal
    // seco) — interrompe na hora feedback, gates e amps pesados. A mesa MR18
    // não é alterada; o botão Pânico do painel de plugins fica sincronizado.
    void remotePanic()
    {
        remoteStop();
        player.setBypassAll (true);
        session.sendChangeMessage();   // redesenha painéis (botão Pânico) + latência
        setAlert (juce::String::fromUTF8 ("PÂNICO: show parado e bypass geral ligado (sinal seco)."),
                  Colour (0xffEF4444), 6000);
    }

    // Copiar/colar cadeia de plugins entre canais (snapshot com estados das instâncias).
    Player::ChainSnapshot copiedChain;
    bool hasCopiedChain = false;

    void copyChainToClipboard (int ch)
    {
        if (ch < 0 || ch >= kNumChannels)
            return;

        copiedChain = player.copyChain (ch);
        hasCopiedChain = ! copiedChain.entries.empty();

        status.setText (TRANS ("Cadeia do canal") + " " + String (ch + 1) + ": "
                            + String ((int) copiedChain.entries.size()) + " " + TRANS ("plugin(s) copiado(s)."),
                        dontSendNotification);
    }

    bool pasteChainFromClipboard (int ch)
    {
        if (! hasCopiedChain) return false;
        recordPluginUndo();
        if (! player.pasteChain (ch, copiedChain))
            return false;

        aplicarRegraDaUsb();
        saveChains();
        session.sendChangeMessage();
        return true;
    }

    // Copiar/recortar/colar/apagar um slot de plugin (botão direito no mixer nativo).
    PluginDescription copiedPlugin;
    bool hasCopiedPlugin = false;

    void showPluginSlotMenu (int ch, int slot)
    {
        if (ch < 0 || ch >= kNumChannels || slot < 0 || slot >= 5)
            return;

        session.selected = ch;
        session.sendChangeMessage();

        const bool occupied = slot < session[ch].chain.size();
        const bool canPaste = hasCopiedPlugin && session[ch].chain.size() < 5;

        juce::PopupMenu menu;
        menu.addItem (1, TRANS ("Copiar"), occupied);
        menu.addItem (2, TRANS ("Recortar"), occupied);
        menu.addItem (3, TRANS ("Colar"), canPaste);
        menu.addItem (4, TRANS ("Apagar"), occupied);

        juce::Component::SafePointer<MainComponent> safe (this);
        juce::PopupMenu::dismissAllActiveMenus();
        menu.showMenuAsync (juce::PopupMenu::Options(),
                            [safe, ch, slot] (int result)
                            {
                                if (safe != nullptr && result > 0)
                                    safe->handlePluginSlotMenu (ch, slot, result);
                            });
    }

    void handlePluginSlotMenu (int ch, int slot, int result)
    {
        if (ch < 0 || ch >= kNumChannels || slot < 0 || slot >= 5)
            return;

        const bool occupied = slot < session[ch].chain.size();

        if (result == 1)   // Copiar
        {
            if (! occupied) return;
            copiedPlugin = session[ch].chain[slot];
            hasCopiedPlugin = true;
            status.setText (TRANS ("Plugin copiado: ") + copiedPlugin.name, dontSendNotification);
        }
        else if (result == 2)   // Recortar
        {
            if (! occupied) return;
            copiedPlugin = session[ch].chain[slot];
            hasCopiedPlugin = true;
            removePluginFromSlot (ch, slot);
        }
        else if (result == 3)   // Colar
        {
            if (! hasCopiedPlugin || session[ch].chain.size() >= 5) return;

            const auto desc = copiedPlugin;
            recordPluginUndo();
            if (! player.addPlugin (ch, desc)) return;

            session[ch].chain.add (desc);
            if (! session[ch].usb)
            {
                session[ch].usb = true;
                osc.sendUsbSource (ch, true);
            }
            aplicarRegraDaUsb();
            saveChains();
            session.sendChangeMessage();
            mixerWeb.reload();
        }
        else if (result == 4)   // Apagar
        {
            if (occupied) removePluginFromSlot (ch, slot);
        }
    }

    void removePluginFromSlot (int ch, int slot)
    {
        if (ch < 0 || ch >= kNumChannels || slot < 0 || slot >= session[ch].chain.size())
            return;

        recordPluginUndo();
        player.removePlugin (ch, slot);
        player.syncSessionChain (ch);
        aplicarRegraDaUsb();
        saveChains();
        session.sendChangeMessage();
    }

    void remoteMarkCurrentRegionDone()
    {
        if (remoteCurrentRegion >= 0)
            remoteCheckedRegions.insert (remoteCurrentRegion);
    }

    int remoteRegionPauseAfterSec (int regionIndex) const
    {
        const auto& regs = arrange.project().regions;
        if (regionIndex < 0 || regionIndex >= (int) regs.size()) return 0;
        return juce::jlimit (0, 999, regs[(size_t) regionIndex].pauseAfterSec);
    }

    bool remoteStartSequencePos (int pos)
    {
        const int n = (int) remoteSequenceOrder.size();
        if (! remoteSequenceActive || pos < 0 || pos >= n) return false;

        remoteSequencePos = pos;
        const int next = remoteSequenceOrder[(size_t) pos];
        const bool started = remoteSequenceRecording ? remoteRecordRegion (next, true)
                                                     : remotePlayRegion (next, true);

        if (! started)
        {
            remoteStop();
            return false;
        }
        return true;
    }

    void remoteAdvanceSequence()
    {
        if (! remoteSequenceActive) return;

        const int endAction = juce::jlimit (0, 3, projectData.regionEndAction);
        const int n = (int) remoteSequenceOrder.size();

        // Fim de região quando NÃO está em sequência remota? `remoteAdvanceSequence` só roda com `remoteSequenceActive`.
        if (endAction == 0 || endAction == 3)
        {
            remoteStop();   // 0=Parar; 3=Tocar faixa e parar
            return;
        }

        if (endAction == 1)
        {
            // Loopar só a região atual; `remoteCurrentRegion` acabou de terminar.
            const int currentPos = juce::jlimit (0, juce::jmax (0, n - 1), remoteSequencePos);
            const int region = remoteSequenceOrder[(size_t) currentPos];
            const bool started = remoteSequenceRecording ? remoteRecordRegion (region, true)
                                                         : remotePlayRegion (region, true);
            if (! started) remoteStop();
            return;
        }

        // 2 = Avançar para próxima região. `pauseAfterSec` conta antes da próxima; pausa final não é contada.
        const int nextPos = remoteSequencePos + 1;
        if (nextPos < n)
        {
            const int pauseSec = remoteRegionPauseAfterSec (remoteCurrentRegion);
            if (pauseSec > 0)
            {
                remotePauseActive = true;
                remotePauseNextPos = nextPos;
                remotePauseRemainingSec = pauseSec;
                remotePauseTotalSec = pauseSec;
                remotePauseUntilMs = juce::Time::getMillisecondCounter() + (juce::uint32) (pauseSec * 1000);
                return;
            }

            remoteStartSequencePos (nextPos);
            return;
        }

        remoteStop();   // acabou playlist; nenhuma pausa final
    }

    void addMidiCommand (int trackIndex, int type, int data1, int data2)
    {
        if (trackIndex < 0 || trackIndex >= (int) session.trackDefs.size())
            return;
        if (! session.trackDefs[(size_t) trackIndex].isMidi)
            return;
        if (restoringUndo) return;

        recordUndo (captureUndoState());   // um passo de undo

        auto& proj = arrange.project();
        const double position = juce::jmax (0.0, arrange.getPlayhead());
        const int midiChannel = juce::jlimit (1, 16, session.trackDefs[(size_t) trackIndex].midiChannel);

        // Clipe MIDI-only no playhead; nenhum áudio, tempo, clipe original ou mixer muda.
        Project::Clip clip;
        clip.track = trackIndex;
        clip.positionSec = position;
        clip.lengthSec = 1.0;
        clip.offsetSec = 0.0;
        clip.playRate = 1.0;
        clip.gain = 1.0;
        clip.isMidi = true;
        clip.isClick = false;
        clip.muted = false;
        clip.name = type == 3 ? "MIDI Program" : "MIDI CC";
        proj.clips.push_back (clip);

        Project::MidiEvent ev;
        ev.track = trackIndex;
        ev.timeSec = position;
        ev.type = type == 3 ? 3 : 2;   // Project::MidiEvent: 2=CC, 3=Program
        ev.channel = midiChannel;
        ev.data1 = juce::jlimit (0, 127, data1);
        ev.data2 = juce::jlimit (0, 127, data2);
        ev.lengthSec = 0.0;
        proj.midiEvents.push_back (ev);

        arrange.notifyProjectChanged();
    }

    void replaceMidiEventsForTrack (int trackIndex, const std::vector<Project::MidiEvent>& trackEvents)
    {
        if (trackIndex < 0 || trackIndex >= (int) session.trackDefs.size())
            return;
        if (restoringUndo) return;

        recordUndo (captureUndoState());   // por operação add/edit/delete/clear, não por letra

        auto& proj = arrange.project();

        proj.midiEvents.erase (std::remove_if (proj.midiEvents.begin(), proj.midiEvents.end(),
                                               [trackIndex] (const Project::MidiEvent& ev) { return ev.track == trackIndex; }),
                               proj.midiEvents.end());

        for (auto ev : trackEvents)
        {
            ev.track = trackIndex;
            ev.channel = juce::jlimit (1, 16, ev.channel);
            ev.type = juce::jlimit (0, 7, ev.type);
            ev.data1 = juce::jlimit (0, ev.type == 4 ? 16383 : 127, ev.data1);
            ev.data2 = juce::jlimit (0, ev.type == 4 ? 16383 : 127, ev.data2);   // output type4 pitch bend 14bit
            if (ev.type != 4)
            {
                ev.data1 = juce::jlimit (0, 127, ev.data1);
                ev.data2 = juce::jlimit (0, 127, ev.data2);
            }
            ev.timeSec = juce::jmax (0.0, ev.timeSec);
            proj.midiEvents.push_back (ev);
        }

        std::stable_sort (proj.midiEvents.begin(), proj.midiEvents.end(),
                          [] (const Project::MidiEvent& a, const Project::MidiEvent& b)
                          {
                              if (std::abs (a.timeSec - b.timeSec) > 1.0e-9) return a.timeSec < b.timeSec;
                              if (a.track != b.track) return a.track < b.track;
                              return a.type < b.type;
                          });

        // Se não há clipe MIDI, cria um só no intervalo coberto; eventos renderizam por tempo.
        bool hasMidiClip = false;
        for (const auto& c : proj.clips)
            if (c.track == trackIndex && c.isMidi)
            {
                hasMidiClip = true;
                break;
            }

        if (! hasMidiClip && ! trackEvents.empty())
        {
            double first = trackEvents.front().timeSec;
            double last = trackEvents.front().timeSec;

            for (const auto& ev : trackEvents)
            {
                first = juce::jmin (first, ev.timeSec);
                last = juce::jmax (last, ev.timeSec + juce::jmax (0.0, ev.lengthSec));
            }

            Project::Clip clip;
            clip.track = trackIndex;
            clip.positionSec = juce::jmax (0.0, first);
            clip.lengthSec = juce::jmax (0.1, last - first + 0.1);
            clip.offsetSec = 0.0;
            clip.playRate = 1.0;
            clip.gain = 1.0;
            clip.isMidi = true;
            clip.isClick = false;
            clip.muted = false;
            clip.name = "MIDI Commands";
            proj.clips.push_back (clip);
        }

        arrange.notifyProjectChanged();
    }

    void showMidiEventEditor (int trackIndex)
    {
        if (trackIndex < 0 || trackIndex >= (int) session.trackDefs.size())
            return;
        if (! session.trackDefs[(size_t) trackIndex].isMidi)
            return;

        std::vector<Project::MidiEvent> trackEvents;
        for (const auto& ev : arrange.project().midiEvents)
            if (ev.track == trackIndex)
                trackEvents.push_back (ev);

        const int midiChannel = juce::jlimit (1, 16, session.trackDefs[(size_t) trackIndex].midiChannel);
        const double playhead = juce::jmax (0.0, arrange.getPlayhead());

        auto* content = new MidiEventEditor (trackEvents, trackIndex, midiChannel, playhead,
            [this, trackIndex] (std::vector<Project::MidiEvent> updated)
            {
                replaceMidiEventsForTrack (trackIndex, updated);
            });

        juce::DialogWindow::LaunchOptions opts;
        opts.content = juce::OptionalScopedPointer<juce::Component> (content, true);
        opts.dialogTitle = juce::String::fromUTF8 ("Editor de eventos MIDI");
        opts.dialogBackgroundColour = juce::Colour (0xff2d353f);
        opts.escapeKeyTriggersCloseButton = true;
        opts.useNativeTitleBar = true;
        opts.resizable = true;
        opts.componentToCentreAround = this;

        extraDialogs.push_back (opts.launchAsync());
    }

    void showMidiRouting (int trackIndex)
    {
        if (trackIndex < 0 || trackIndex >= (int) session.trackDefs.size())
            return;

        if (! session.trackDefs[(size_t) trackIndex].isMidi)
            return;

        auto* content = new MidiRoutingComponent (session, player, trackIndex,
            [this]
            {
                if (! restoringUndo)
                    recordUndo (captureUndoState());
            },
            [this]
            {
                syncProjectFromTrackDefs();
                session.sendChangeMessage();
            },
            [this, trackIndex] (int type, int data1, int data2)
            {
                addMidiCommand (trackIndex, type, data1, data2);
            },
            [this, trackIndex] { showMidiEventEditor (trackIndex); },
            [this]
            {
                rescanMidiInputs();
                player.getMidiRouter().refreshOutputs();
            });

        juce::DialogWindow::LaunchOptions opts;
        opts.content = juce::OptionalScopedPointer<juce::Component> (content, true);
        opts.dialogTitle = juce::String::fromUTF8 ("Saída/entrada MIDI");
        opts.dialogBackgroundColour = juce::Colour (0xff2d353f);
        opts.escapeKeyTriggersCloseButton = true;
        opts.useNativeTitleBar = true;
        opts.resizable = false;
        opts.componentToCentreAround = this;

        extraDialogs.push_back (opts.launchAsync());
    }

    void showRemoteQrCode()
    {
        if (remoteShowServer == nullptr || ! remoteShowServer->isRunning())
            if (! startRemoteShow())
                return;

        const juce::String url = remoteShowServer->getPreferredNetworkUrl();
        if (url.isEmpty())
            return;

        auto* content = new RemoteConnectComponent (url);
        content->setSize (420, 430);

        juce::DialogWindow::LaunchOptions opts;
        WindowWiring::configureOwnedDialog (opts,
                                            { juce::String::fromUTF8 ("Conectar - Modo Show"), juce::Colours::white, true },
                                            content, this);
        WindowWiring::launchTracked (extraDialogs, opts);   // fechado no destrutor

        if (remoteModoShow != nullptr)
            remoteModoShow->setRemoteStatus (url);
    }

    // macOS Application Firewall: pedir `admin` uma única vez e adicionar app como "permitir conexões de entrada".
    // NÃO silencia alertas do sistema; só evita repetir quando socketfilterfw retorna sucesso.
    static juce::String shellQuote (juce::String s)
    {
        return "'" + s.replace ("'", "'\\''") + "'";
    }

    static juce::String appleScriptQuote (juce::String s)
    {
        s = s.replace ("\\", "\\\\").replace ("\"", "\\\"");
        return "\"" + s + "\"";
    }

    void configureMacOSFirewallOnce()
    {
       #if JUCE_MAC
        if (settings.remoteShowFirewallConfigured)
            return;

        const juce::String app = juce::File::getSpecialLocation (juce::File::currentApplicationFile).getFullPathName();

        if (app.isEmpty())
            return;

        const juce::String firewall = "/usr/libexec/ApplicationFirewall/socketfilterfw";

        // `sudo` via `osascript ... with administrator privileges`: usuário digita senha de admin UMA vez.
        const juce::String shellCommand =
            shellQuote (firewall) + " --add " + shellQuote (app) + " && " +
            shellQuote (firewall) + " --unblockapp " + shellQuote (app);

        const juce::String appleScript =
            "do shell script " + appleScriptQuote (shellCommand) + " with administrator privileges";

        if (firewallPromptInFlight)
            return;   // já há um prompt em andamento

        firewallPromptInFlight = true;

        // A espera pelo prompt de admin roda FORA da thread de mensagens:
        // travar aqui por até 60 s pausaria o timer de fim de região.
        juce::Component::SafePointer<MainComponent> safeThis (this);
        const juce::String command = "osascript -e " + shellQuote (appleScript);

        std::thread ([safeThis, command]
        {
            juce::ChildProcess child;
            int exitCode = -1;
            juce::String output;

            if (child.start (command))
            {
                child.waitForProcessToFinish (60000);
                output = child.readAllProcessOutput();
                exitCode = static_cast<int> (child.getExitCode());
            }

            juce::MessageManager::callAsync ([safeThis, exitCode, output]
            {
                if (safeThis == nullptr)
                    return;

                safeThis->firewallPromptInFlight = false;

                if (exitCode == 0)
                {
                    safeThis->settings.remoteShowFirewallConfigured = true;   // só marca após sucesso
                    safeThis->settings.save();
                    safeThis->status.setText (juce::String::fromUTF8 ("Firewall macOS: MR18 DAW autorizado."),
                                              juce::dontSendNotification);
                }
                else
                {
                    // usuário cancelou `admin` ou socketfilterfw falhou: NÃO marca; tentará de novo.
                    safeThis->status.setText (juce::String::fromUTF8 ("Firewall macOS não autorizado; permite conexões manualmente se o aviso aparecer.") + " " + output,
                                              juce::dontSendNotification);
                }
            });
        }).detach();
       #endif
    }

    bool startRemoteShow (int port = 80)
    {
        remoteCheckedRegions.clear();   // abrir acesso remoto novamente limpa vistos

        configureMacOSFirewallOnce();
        remoteSequenceActive = false;
        remoteSequencePos = -1;
        remoteCurrentRegion = -1;

        #pragma clang diagnostic push
        #pragma clang diagnostic ignored "-Wshadow"
        RemoteShowServer::Callbacks serverCallbacks;
        serverCallbacks.getState = [this] (const juce::String& instanceId) -> juce::var { return makeRemoteShowState (instanceId); };
        serverCallbacks.playRegion = [this] (int index) { remotePlayRegion (index); };
        serverCallbacks.recordRegion = [this] (int index) { remoteRecordRegion (index); };
        serverCallbacks.startSequence = [this] (bool record) { remoteStartSequence (record); };
        serverCallbacks.stop = [this] { remoteStop(); };
        serverCallbacks.panic = [this] { remotePanic(); };
        serverCallbacks.moveRegion = [this] (int from, int to) { moveModoShowItem (from, to); };
        serverCallbacks.setOrder = [this] (const std::vector<int>& order) { setModoShowOrder (order); };
        serverCallbacks.setMonitorBus = [this] (const juce::String& instanceId, int bus) -> bool
        {
            auto* monitor = remoteMonitorInstance (instanceId);
            if (monitor == nullptr)
                return false;

            if (monitor->busSelected)
                return false;   // Bus travado por página; trocar exige recarregar

            monitor->bus = juce::jlimit (1, MR18Osc::kMonitorTargets, bus);
            monitor->busSelected = true;
            monitor->screenMode = "MONITOR_ONLY";   // Bus → In Ear direto; Layout só depois se permitido
            if (osc.isActive())
                osc.queryMonitorBus (monitor->bus);   // carrega nome + volume + sends atuais deste Bus
            return true;
        };
        serverCallbacks.setMonitorBusVolume = [this] (const juce::String& instanceId, int bus, float value) -> bool
        {
            auto* monitor = remoteMonitorInstance (instanceId);
            if (monitor == nullptr)
                return false;

            const int targetBus = bus > 0 ? juce::jlimit (1, MR18Osc::kMonitorTargets, bus) : monitor->bus;
            monitor->bus = targetBus;
            monitor->busVolume = juce::jlimit (0.0f, 1.0f, value);
            if (session.oscConnected)
                osc.sendMonitorBusVolume (targetBus, monitor->busVolume);   // /bus/N/mix/fader ou /fxsend/N/mix/fader
            return true;
        };
        serverCallbacks.setChannelMonitorSend = [this] (const juce::String& instanceId, int channel, int bus, float value) -> bool
        {
            auto* monitor = remoteMonitorInstance (instanceId);
            if (monitor == nullptr)
                return false;

            const int targetBus = bus > 0 ? juce::jlimit (1, MR18Osc::kMonitorTargets, bus) : monitor->bus;
            monitor->bus = targetBus;
            const float clamped = juce::jlimit (0.0f, 1.0f, value);
            if (channel >= 0 && channel < kNumChannels)
            {
                monitor->sends[(size_t) channel] = clamped;
                if (session.oscConnected)
                    osc.sendChannelMonitorSend (channel, targetBus, clamped);   // /ch/NN/mix/MM/level
            }
            return true;
        };
        serverCallbacks.leaveInstance = [this] (const juce::String& instanceId)
        {
            leaveRemoteMonitorInstance (instanceId);
        };
        serverCallbacks.canAccessShow = [this] (const juce::String& instanceId) { return remoteInstanceCanAccessShow (instanceId); };
        serverCallbacks.setRegionPause = [this] (int regionIndex, int pauseAfterSec) { setRegionPauseAfter (regionIndex, pauseAfterSec); };
        serverCallbacks.setRegionEndAction = [this] (int regionEndAction) { setProjectRegionEndAction (regionEndAction); };
        serverCallbacks.setQuickVolume = [this] (int role, double volumeDb) { setShowQuickTrackVolumeDb (role, volumeDb); };
        serverCallbacks.resetShowClock = [this] { resetShowClock(); };
        serverCallbacks.setScreenMode = [this] (const juce::String& instanceId, const juce::String& mode) -> bool
        {
            auto* monitor = remoteMonitorInstance (instanceId);
            if (monitor == nullptr)
                return false;

            if (mode == "MONITOR_ONLY")
            {
                monitor->screenMode = "MONITOR_ONLY";
                return true;
            }

            if ((mode == "BOTH" || mode == "SHOW_ONLY") && remoteInstanceCanAccessShow (instanceId))
            {
                monitor->screenMode = mode;
                return true;
            }

            monitor->screenMode = "MONITOR_ONLY";
            return false;
        };

        if (osc.isActive())
        {
            int initialBus = 1;
            if (auto* defaultMonitor = remoteMonitorInstance ("default"))
                initialBus = defaultMonitor->bus;
            osc.queryMonitorBus (initialBus);   // Bus atual: nome + volume + sends reais
            osc.queryMonitorBusNames();         // lista dos Buses renomeados na mesa
        }

        remoteShowServer = std::make_unique<RemoteShowServer> (std::move (serverCallbacks));
        #pragma clang diagnostic pop

        bool ok = remoteShowServer->start (port);

        // macOS/Linux exigem privilégio para porta 80. Fallback preserva `/show`, com porta no path.
        if (! ok && port == 80)
        {
            remoteShowServer->stop();
            ok = remoteShowServer->start (8080);
        }

        if (ok)
        {
            if (remoteModoShow != nullptr)
                remoteModoShow->setRemoteStatus (remoteShowServer->getNetworkUrls().joinIntoString ("  "));
        }
        else
        {
            const auto err = remoteShowServer->getLastError();
            remoteShowServer.reset();
            if (remoteModoShow != nullptr)
                remoteModoShow->setRemoteStatus (err);
        }

        return ok;
    }

    void stopRemoteShow()
    {
        if (remoteShowServer != nullptr)
            remoteShowServer->stop();
        remoteShowServer.reset();

        remoteSequenceActive = false;
        remoteSequencePos = -1;
        remoteCurrentRegion = -1;
        remoteCheckedRegions.clear();   // fechar/abrir acesso remoto remove marcações
        remoteMonitorInstances.clear();  // derruba todas as instâncias; páginas antigas precisam recarregar

        if (remoteModoShow != nullptr)
            remoteModoShow->setRemoteStatus (juce::String::fromUTF8 ("Acesso remoto desligado"));
    }

    // Modo Show: popup com playlist de regiões.
    void showModoShow()
    {
        remoteCheckedRegions.clear();   // abrir Modo Show novamente reseta vistos
        remoteSequenceActive = false;
        remoteSequencePos = -1;
        remoteCurrentRegion = -1;
        resetShowClock();               // cronômetro do show recomeça a cada abertura

        auto* content = new ModoShowComponent (arrange,
            [this] (double a, double b) { stopAtRegionEndOnce = false; playRegion (a, b); },
            [this] (double a, double b) { stopAtRegionEndOnce = false; recordRegion (a, b); });
        remoteModoShow = content;

        content->onQuickVolume = [this] (int role, double db) { setShowQuickTrackVolumeDb (role, db); };
        content->onResetShowClock = [this] { resetShowClock(); };
        content->setShowClock (showElapsedSec);
        pushShowQuickMixToUi();

        content->getRemoteShowOnlyAllowedBuses = [this] { return remoteShowOnlyAllowedBuses(); };
        content->setRemoteShowOnlyAllowedBuses = [this] (bool enabled) { setRemoteShowOnlyAllowedBuses (enabled); };
        content->getRemoteShowAllowedBusIds = [this] { return remoteShowAllowedBusIds(); };
        content->setRemoteShowAllowedBusIds = [this] (const std::set<int>& ids) { setRemoteShowAllowedBusIds (ids); };

        // Barra de espaço dentro do diálogo: tocar/parar (para = mesmo
        // comportamento do Parar remoto, inclusive sequência/gravação).
        content->onStop = [this] { remoteStop(); };
        content->onClose = [this] { stopRemoteShow(); };
        content->isTransportActive = [this]
        {
            return remoteSequenceActive || recorder.isRecording() || player.isPlaying();
        };

        // Janela adaptativa ao número de regiões: uma linha por música
        // (sem rolar quando cabe); teto = área útil da tela menos a barra
        // de título/margens — a partir daí a lista rola internamente.
        {
            const int nRegions = (int) content->getOrder().size();
            int availableH = 0;
            if (auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
                availableH = disp->userArea.getHeight();

            const int h = WindowWiring::adaptiveListDialogHeight (
                ModoShowComponent::kChromeHeight, ModoShowComponent::kRowHeight, 3, nRegions,
                availableH > 0 ? availableH : 1000000, 90);

            content->setSize (560, h);
        }

        content->onToggleRemote = [this]
        {
            // Botão Acesso remoto: gera QR Code automático; escanear abre Modo Show no celular.
            showRemoteQrCode();   // http://<ip>/show (ou http://<ip>:8080/show no fallback)
        };

        content->onOrderChanged = [this] (const std::vector<int>& order)
        {
            // setModoShowOrder já emite; proteger contra reentrada simples
            setModoShowOrder (order);
        };

        content->getRegionEndAction = [this]
        {
            return juce::jlimit (0, 3, arrange.project().regionEndAction);
        };

        content->onRegionEndActionChanged = [this] (int action)
        {
            action = juce::jlimit (0, 3, action);

            if (! restoringUndo)
                recordUndo (makeUndoState (arrange.project(), session.trackDefs, arrange.getPlayhead()));

            arrange.project().regionEndAction = action;
            projectData = arrange.project();
            projectDirty = true;
        };

        // Sincroniza o combo com o valor salvo no projeto (callback foi ligado após a construção).
        content->regionEndActionBox.setSelectedId (juce::jlimit (0, 3, arrange.project().regionEndAction) + 1,
                                                   juce::dontSendNotification);

        if (remoteShowServer != nullptr && remoteShowServer->isRunning() && remoteModoShow != nullptr)
            remoteModoShow->setRemoteStatus (remoteShowServer->getNetworkUrls().joinIntoString ("  "));

        juce::DialogWindow::LaunchOptions opts;
        WindowWiring::configureOwnedDialog (opts,
                                            { juce::String::fromUTF8 ("Modo Show"), juce::Colour (0xff2a343a), true },
                                            content, this);
        WindowWiring::launchTracked (extraDialogs, opts);   // fechado no destrutor

        // Ao abrir Modo Show, mostra no rodapé o caminho de rede para celular/browser.
        startRemoteShow();   // http://<ip>/show ou http://<ip>:8080/show no fallback

        if (osc.isActive())
            osc.queryMonitorBusNames();
        if (remoteModoShow != nullptr)
            remoteModoShow->setRemoteBusOptions (remoteShowBusOptions());
        content->syncRemoteAccessList();
    }

    void showMetronomeBpmDialog()
    {
        const double currentBpm = juce::jlimit (1.0, 300.0,
                                                projectData.tempoMap.empty() ? projectData.bpm
                                                                             : projectData.tempoMap.front().bpm);
        const int numerator = juce::jmax (1, projectData.numeratorAt (0.0));
        const int denominator = juce::jmax (1, projectData.denominatorAt (0.0));

        auto aw = std::make_unique<juce::AlertWindow> (
            juce::String::fromUTF8 ("BPM do metrônomo"),
            juce::String::fromUTF8 ("BPM (1 a 300; decimais aceitos).\nRitmo numerador/denominador; padrão 4/4; outros padrões editáveis."),
            juce::AlertWindow::QuestionIcon);

        aw->addTextEditor ("bpm", String (currentBpm, 3), "BPM", false);
        auto* rhythmPicker = addRhythmEditorControls (aw.get(), numerator, denominator);
        aw->addButton ("OK", 1);
        aw->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));

        auto* raw = aw.release();
        raw->enterModalState (true,
            juce::ModalCallbackFunction::create ([this, raw, numerator, denominator, rhythmPicker] (int result)
            {
                if (result == 1)
                {
                    const juce::String typed = raw->getTextEditorContents ("bpm").trim().replaceCharacter (',', '.');
                    const double newBpm = typed.getDoubleValue();
                    if (newBpm > 0.0 && std::isfinite (newBpm))
                    {
                        const int num = rhythmPicker != nullptr ? rhythmPicker->getNumerator() : numerator;
                        const int den = rhythmPicker != nullptr ? rhythmPicker->getDenominator() : denominator;
                        setTempoNodeAtWithRhythm (0.0, newBpm, num, den);
                    }
                }

                delete rhythmPicker;
                delete raw;
            }),
            false);   // deleteWhenDismissed=false; deletamos no callback
    }

    double metronomeLengthSec = 0.0;   // duração do clique; 0 = cobre o projeto

    String timelineTrackSignature() const
    {
        String s;

        for (auto& d : session.trackDefs)
            s << (d.muted ? '1' : '0') << (d.solo ? '1' : '0')
              << d.outputChannel << (d.armed ? '1' : '0') << d.volumeDb << ',';

        return s;
    }

    // Mute/solo/saída alterados na lista de faixas chegam à timeline.
    void atualizarTimelineSeMudou()
    {
        if (! player.isTimelineMode())
            return;

        auto sig = timelineTrackSignature();

        if (sig == lastTrackStateSignature)
            return;

        lastTrackStateSignature = sig;
        syncProjectFromTrackDefs();
    }

    void escolherProjeto()
    {
        chooser = std::make_unique<FileChooser> (TRANS ("Abrir projeto Reaper (.rpp) ou MR18 (.mr18)"),
                                                 settings.recordingsFolder,
                                                 "*.rpp;*.RPP;*.mr18", true);

        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                              [this] (const FileChooser& fc)
                              {
                                  auto f = fc.getResult();

                                  if (! f.existsAsFile())
                                      return;

                                  bool ok = false;

                                  if (f.hasFileExtension ("rpp;RPP"))
                                      ok = importReaper (f);
                                  else
                                      ok = openProject (f);

                                  if (! ok)
                                      status.setText (TRANS ("Não foi possível abrir o projeto."), dontSendNotification);
                              });
    }

    void salvarProjetoComo (std::function<void (bool)> onDone = {})
    {
        auto suggested = currentProjectFile != File()
                             ? currentProjectFile
                             : settings.recordingsFolder.getChildFile (projectData.name + ".mr18");

        chooser = std::make_unique<FileChooser> (TRANS ("Salvar projeto MR18"), suggested, "*.mr18", true);

        chooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles
                                  | FileBrowserComponent::warnAboutOverwriting,
                              [this, onDone = std::move (onDone)] (const FileChooser& fc) mutable
                              {
                                  auto f = fc.getResult();

                                  if (f == File())
                                  {
                                      if (onDone) onDone (false);   // cancelar "Salvar como..." não fecha
                                      return;
                                  }

                                  if (! f.hasFileExtension ("mr18"))
                                      f = f.withFileExtension ("mr18");

                                  const bool saved = saveProjectAs (f);

                                  if (saved)
                                      status.setText (TRANS ("Projeto salvo em") + " " + f.getFullPathName(),
                                                      dontSendNotification);
                                  else
                                      status.setText (TRANS ("Não foi possível salvar o projeto."),
                                                      dontSendNotification);

                                  if (onDone) onDone (saved);
                              });
    }

    // Grupo de mute NATIVO (X Air /Parameters.txt): /config/mute/N + membership /ch/NN/grp/mute
    void toggleMuteGroup (int group)
    {
        if (group < 0 || group >= kNumMuteGroups)
            return;

        const bool on = ! muteGroupActive[(size_t) group];
        muteGroupActive[(size_t) group] = on;
        muteGroupButtons[(size_t) group]->setToggleState (on, dontSendNotification);

        applyMuteGroupMembership (group);   // /ch/NN/grp/mute bitmask
        osc.sendMuteGroup (group, on);      // /config/mute/N on/off

        session.sendChangeMessage();
        status.setText ((on ? TRANS ("Grupo de mute ligado") : TRANS ("Grupo de mute desligado"))
                            + " " + String (group + 1), dontSendNotification);
    }

    // Aplica membership na mesa. bit order do %0000 não verificado na mesa.
    void applyMuteGroupMembership (int group)
    {
        const int bit = 1 << group; (void) bit;
        for (int ch = 0; ch < kNumChannels; ++ch)
        {
            int mask = 0;
            for (int g = 0; g < kNumMuteGroups; ++g)
                if (muteGroupMembers[(size_t) g][(size_t) ch])
                    mask |= (1 << g);
            osc.sendMuteGroupAssign (ch, mask);
        }
        saveMuteGroups();   // salva grupos
    }

    void saveMuteGroups()
    {
        juce::XmlElement root ("mutegroups");
        for (int g = 0; g < kNumMuteGroups; ++g)
        {
            auto* ge = root.createNewChildElement ("group");
            ge->setAttribute ("index", g);
            for (int ch = 0; ch < kNumChannels; ++ch)
                if (muteGroupMembers[(size_t) g][(size_t) ch])
                {
                    auto* m = ge->createNewChildElement ("member");
                    m->setAttribute ("channel", ch);
                }
        }
        root.writeTo (appDataDir().getChildFile ("mutegroups.xml"));
    }

    void loadMuteGroups()
    {
        auto xml = juce::parseXML (appDataDir().getChildFile ("mutegroups.xml"));
        if (xml == nullptr) return;
        for (auto* ge : xml->getChildWithTagNameIterator ("group"))
        {
            const int g = ge->getIntAttribute ("index", -1);
            if (g < 0 || g >= kNumMuteGroups) continue;
            for (auto* m : ge->getChildWithTagNameIterator ("member"))
            {
                const int ch = m->getIntAttribute ("channel", -1);
                if (ch >= 0 && ch < kNumChannels) muteGroupMembers[(size_t) g][(size_t) ch] = true;
            }
        }
    }

    void openMuteGroupEditor (int group)
    {
        if (group < 0 || group >= kNumMuteGroups)
            return;

        muteGroupEditor = std::make_unique<MuteGroupEditor> (group,
                                                             session,
                                                             muteGroupMembers[(size_t) group],
                                                             [this, group]
                                                             {
                                                                 // se o grupo está ativo, reaplica mute aos membros atuais
                                                                 applyMuteGroupMembership (group);
                                                                 if (muteGroupActive[(size_t) group])
                                                                     osc.sendMuteGroup (group, true);
                                                             });
    }

    std::vector<int> armedMidiTracks() const
    {
        std::vector<int> out;
        for (size_t i = 0; i < session.trackDefs.size(); ++i)
            if (session.trackDefs[i].armed && session.trackDefs[i].isMidi)
                out.push_back ((int) i);
        return out;
    }

    bool hasArmedMidiTracks() const { return ! armedMidiTracks().empty(); }

    bool hasArmedAudioTracks() const
    {
        for (const auto& t : session.trackDefs)
        {
            if (! t.armed) continue;
            if (t.isMidi || t.isFolder || t.isMetronome || t.inputMetronome) continue;
            if (t.inputChannel < 0) continue;
            return true;
        }
        return false;
    }

    void recordIncomingMidiMessage (const juce::MidiMessage& msg, const juce::String& sourceId)
    {
        if (! session.recording || (! midiOnlyRecording && ! midiRecordingAlongsideAudio)) return;
        if (msg.isMidiClock() || msg.isMidiStart() || msg.isMidiStop() || msg.isMidiContinue()) return;

        const double wallClockMs = (double) juce::Time::getMillisecondCounter();
        const int incomingChannel = msg.getChannel();   // 0 para SysEx/system; per track filters check 0 safe

        for (size_t i = 0; i < session.trackDefs.size(); ++i)
        {
            const auto& t = session.trackDefs[i];
            if (! t.armed || ! t.isMidi) continue;
            if (! midiSourceAccepted (t, sourceId, incomingChannel)) continue;

            midiRecorder.handleMessage ((int) i, msg, wallClockMs);
        }
    }

    void startMidiOnlyRecording()
    {
        const double recStartSec = juce::jmax (0.0, arrange.getPlayhead());
        playheadBeforeStart = recStartSec;

        midiRecorder.start (recStartSec, (double) juce::Time::getMillisecondCounter(), armedMidiTracks());
        midiOnlyRecording = true;
        session.recording = true;
        session.playing = true;

        player.seekSeconds (recStartSec);
        player.pause();
        armSceneSchedule (recStartSec);   // cenas agendadas também disparam durante a gravação MIDI
        resetXRunCounter();
        const juce::String err = player.play();
        (void) err;

        recordButton.setButtonText (juce::String::fromUTF8 ("■"));   // gravando
        status.setText (juce::String::fromUTF8 ("Gravando MIDI..."), juce::dontSendNotification);
        session.sendChangeMessage();
    }

    void appendRecordedMidiEvents (const std::map<int, std::vector<Project::MidiEvent>>& recorded)
    {
        if (recorded.empty()) return;

        recordUndo (captureUndoState());   // one undo per MIDI take

        auto& proj = arrange.project();

        for (auto& kv : recorded)
        {
            const int track = kv.first;
            const auto& evs = kv.second;
            if (track < 0 || track >= (int) session.trackDefs.size() || evs.empty()) continue;

            proj.midiEvents.insert (proj.midiEvents.end(), evs.begin(), evs.end());

            bool hasClip = false;
            for (const auto& c : proj.clips)
                if (c.track == track && c.isMidi)
                {
                    hasClip = true;
                    break;
                }

            if (! hasClip)
            {
                double first = evs.front().timeSec;
                double last = evs.front().timeSec;
                for (const auto& ev : evs)
                {
                    first = juce::jmin (first, ev.timeSec);
                    last = juce::jmax (last, ev.timeSec);
                }

                Project::Clip clip;
                clip.track = track;
                clip.positionSec = juce::jmax (0.0, first);
                clip.lengthSec = juce::jmax (0.1, last - first + 0.1);
                clip.offsetSec = 0.0;
                clip.playRate = 1.0;
                clip.gain = 1.0;
                clip.isMidi = true;
                clip.isClick = false;
                clip.muted = false;
                clip.name = "MIDI Recording";
                proj.clips.push_back (clip);
            }
        }

        std::stable_sort (proj.midiEvents.begin(), proj.midiEvents.end(),
                          [] (const Project::MidiEvent& a, const Project::MidiEvent& b)
                          {
                              if (std::abs (a.timeSec - b.timeSec) > 1.0e-9) return a.timeSec < b.timeSec;
                              if (a.track != b.track) return a.track < b.track;
                              if (a.type != b.type) return a.type < b.type;
                              return a.data1 < b.data1;
                          });

        arrange.notifyProjectChanged();
    }

    void stopMidiOnlyRecording()
    {
        midiRecorder.stopAtWallClock ((double) juce::Time::getMillisecondCounter());

        auto recorded = midiRecorder.allEvents();
        midiOnlyRecording = false;
        session.recording = false;
        session.playing = false;

        player.pause();
        player.seekSeconds (playheadBeforeStart);   // não apaga eventos; só transport
        arrange.setPlayhead (playheadBeforeStart);

        appendRecordedMidiEvents (recorded);

        recordButton.setButtonText (juce::String::fromUTF8 ("●"));
        status.setText (juce::String::fromUTF8 ("MIDI gravado."), juce::dontSendNotification);
        session.sendChangeMessage();
    }

    void alternarGravacao()
    {
        stopAtRegionEndOnce = false;

        if (midiOnlyRecording)
        {
            stopMidiOnlyRecording();
            return;
        }

        if (recorder.isRecording())
        {
            recorder.stop();              // PARAR imediato ao clicar gravar novamente; não espera salvar

            // Fecha a captura MIDI combinada e grava os eventos no projeto.
            if (midiRecordingAlongsideAudio)
            {
                midiRecorder.stopAtWallClock ((double) juce::Time::getMillisecondCounter());
                auto recordedMidi = midiRecorder.allEvents();
                midiRecordingAlongsideAudio = false;
                appendRecordedMidiEvents (recordedMidi);
            }

            regionPlaying = false;
            remoteSequenceActive = false;   // parar a gravação encerra a sequência (o timer captura antes, ver seqActiveAtEnd)
            remoteSequencePos = -1;
            player.pause();               // parar reprodução na hora
            player.seekSeconds (playheadBeforeStart);   // volta à posição antes de gravar; não voltar ao início
            arrange.setPlayhead (playheadBeforeStart);   // playhead exatamente no início da gravação
            session.recording = false;
            session.playing = false;
            recordButton.setButtonText (juce::String::fromUTF8 ("●"));

            if (session.lastTakeFolder.isDirectory())
            {
                // carrega os arquivos gravados nas faixas correspondentes
                for (size_t i = 0; i < session.trackDefs.size(); ++i)
                {
                    auto& d = session.trackDefs[i];

                    if (! d.armed || d.inputMetronome || d.inputChannel < 0)
                        continue;

                    const String fileName = d.takeFileName ((int) i);

                    if (fileName.isEmpty())
                        continue;

                    auto f = session.lastTakeFolder.getChildFile (fileName);

                    if (f.existsAsFile())
                        d.takeFile = f;
                }

                arrange.rebuildHeaders();

                // NOTA: não chamar player.load aqui; isso apaga a timeline (clearTimeline).
                // saveRawRecordingTo reconstrói via arrange.setProject + player.loadProject.
            }

            session.recording = false;
            // Congela a waveform do take (âmbar) até salvar/descartar, em vez
            // de apagá-la; o clipe real é registrado logo abaixo via
            // offerSaveRecording/saveRawRecordingTo (e substitui o congelado).
            arrange.freezeLiveRecording();
            session.sendChangeMessage();
            atualizarStatus();

            offerSaveRecording (session.lastTakeFolder);   // temporário; você decide salvar CRU
            aplicarRegraDaUsb();   // playing=false: saídas só-playback voltam p/ ANL
            return;
        }

        // OVERDUB: permite gravar sobre faixa existente enquanto a timeline toca.
        // `recorder` e `player` são callbacks separados; não bloqueia por reprodução.

        // MIDI-only tracks: se não há áudio armado, grava MIDI externo sem exigir dispositivo de áudio.
        if (hasArmedMidiTracks() && ! hasArmedAudioTracks())
        {
            startMidiOnlyRecording();
            return;
        }

        auto* dev = deviceManager.getCurrentAudioDevice();

        if (dev == nullptr)
        {
            status.setText (TRANS ("Escolha um dispositivo de áudio na guia Configurações."), dontSendNotification);
            return;
        }

        // Monta a lista de faixas armadas para gravar (apenas as que o usuário selecionou)
        std::vector<DryRecorder::TrackToRecord> tracksToRecord;

        for (size_t i = 0; i < session.trackDefs.size(); ++i)
        {
            if (! session.trackDefs[i].armed)
                continue;   // não grava faixas desarmadas

            if (session.trackDefs[i].inputMetronome)
                continue;   // entrada virtual METRÔNOMO: arquivo gerado, não captura da mesa

            if (session.trackDefs[i].inputChannel < 0)
                continue;   // entrada OFF: nada para gravar

            DryRecorder::TrackToRecord tr;
            tr.trackIndex = (int) i;
            tr.inputChannel = session.trackDefs[i].inputChannel;
            tr.trackName = session.trackDefs[i].name.isEmpty() ? ("Faixa " + String (i + 1)) : session.trackDefs[i].name;
            tracksToRecord.push_back (tr);
        }

        if (tracksToRecord.empty())
        {
            status.setText (TRANS ("Nenhuma faixa armada para gravar."), dontSendNotification);
            return;
        }

        // Temporário FORA da pasta do usuário, em subpasta ÚNICA por take.
        // O WAV final vai para `projectFolder()`; nada da gravação fica referenciado no `.mr18`.
        auto baseTemp = File::getSpecialLocation (File::tempDirectory).getChildFile ("MR18Daw").getChildFile ("Temp");
        baseTemp.createDirectory();

        auto folder = baseTemp.getChildFile ("Take_"
                                             + juce::Time::getCurrentTime().formatted ("%Y%m%d_%H%M%S")
                                             + "_" + juce::String (juce::Time::getMillisecondCounter() % 1000));
        folder.createDirectory();

        // punch-in: guarda a posição da timeline ao iniciar gravação; GRAVAR inicia de onde o playhead está
        session.playing = true;
        recorder.startPosSec = arrange.getPlayhead();
        playheadBeforeStart = recorder.startPosSec;   // volta aqui ao parar
        const double recStartSec = recorder.startPosSec;
        player.seekSeconds (recStartSec);   // sync player EXATAMENTE no playhead; não volta ao início

        // LIVE WAVEFORM: o DryRecorder acumula picos min/max nos anéis
        // lock-free (thread de áudio); o ArrangeView puxa via Timer de UI
        // assim que o take começa (logo após recorder.start abaixo).
        // OVERDUB: iniciar timeline na posição do playhead enquanto grava; session.playing p/ playhead andar
        session.playing = true;
        player.pause();                 // reset `playing=false` p/ garantir play depois
        resetXRunCounter();             // gravação começa um novo relógio de xruns
        const String err = player.play();   // `Player::playing=true`; `timelineMode`
        (void) err;

        // Só as faixas ARMADAS + entrada!=OFF foram adicionadas a tracksToRecord.
        auto result = recorder.start (folder, tracksToRecord);

        // GARANTE playing após recorder.start + NÃO voltar ao início: re-seek EXATO + playing sem re-seek
        player.seekSeconds (recStartSec);
        armSceneSchedule (recStartSec);   // cenas agendadas disparam durante a gravação
        const String resumeErr = player.resumeNoSeek();   // SEM re-seek: mantém a posição exata; `nOut`,`nCh`,`nOut`,`kOutput*`,`nOut`,`kNumChannels`,`kNumInputChannels`,`kInputOff`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`,`nOut`.

        if (result.failed() || resumeErr.isNotEmpty())
        {
            player.pause();   // gravação não começou: playback também não fica rodando
            session.playing = false;
            regionPlaying = false;
            remoteSequenceActive = false;
            remoteSequencePos = -1;
            modoShowRecording = false;
            modoShowRegionName.clear();
            status.setText (result.failed() ? result.getErrorMessage() : resumeErr, dontSendNotification);
            return;
        }

        // Gravação combinada: se há faixas MIDI armadas junto com o áudio,
        // captura MIDI na mesma passada (mesmo relógio/posição inicial).
        if (hasArmedMidiTracks())
        {
            midiRecorder.start (recStartSec, (double) juce::Time::getMillisecondCounter(), armedMidiTracks());
            midiRecordingAlongsideAudio = true;
        }

        session.recording = true;
        session.playing = true;   // playhead acompanha enquanto grava
        session.lastTakeFolder = folder;

        // Waveform ao vivo: anéis já criados em recorder.start(); o clipe em
        // gravação nasce no playhead de início e cresce com ele.
        {
            std::vector<int> liveTracks;
            for (auto& t : tracksToRecord)
                liveTracks.push_back (t.trackIndex);
            arrange.beginLiveRecording (recStartSec, liveTracks);
        }

        // Gravação normal fora do Modo Show, mas iniciada dentro de uma região:
        // para automaticamente no fim da região e salva na mesma regra de pasta/região.
        const double regionEndAtStart = regionEndForPosition (projectData, recStartSec);

        if (regionEndAtStart > recStartSec + 0.01)
        {
            regionEnd = regionEndAtStart;
            regionPlaying = true;
            modoShowRecording = true;   // `offerSaveRecording` salva CRU automaticamente
            modoShowRegionName = regionFolderNameForPosition (projectData, recStartSec);

            const File baseRoot = projectFolder();
            File destDir = baseRoot;
            if (modoShowRegionName.isNotEmpty())
                destDir = baseRoot.getChildFile (modoShowRegionName);
            destDir.createDirectory();
            lastSaveFolder = destDir;
        }

        // USB na mesa: sessão.playing=true liga a fonte USB das saídas com
        // clipes da timeline (ex.: VS) — mesmo caminho do playRegion.
        // Sem isto, ao gravar as tracks existentes continuavam em ANL na
        // mesa e ficavam mudas durante a gravação.
        aplicarRegraDaUsb();

        recordButton.setButtonText (juce::String::fromUTF8 ("■"));   // gravando: parar
        status.setText (TRANS ("Gravando em") + " " + folder.getFullPathName()
                            + (recorder.lastTakeReport.isNotEmpty() ? "  [" + recorder.lastTakeReport + "]" : ""),
                        dontSendNotification);
        session.sendChangeMessage();
    }

    AppSettings settings;
    Session session;
    Project::Data projectData;
    File currentProjectFile;
    File lastSaveFolder;   // pasta escolhida uma vez para Salvar CRU no projeto
    MR18Osc osc { session };
    ConsoleDiscovery finder;
    AudioPluginFormatManager formatManager;
    KnownPluginList knownPlugins;
    juce::StringArray favouritePlugins;   // identificadores estáveis (createIdentifierString)

    juce::File favouritesFile() const { return appDataDir().getChildFile ("plugin-favorites.txt"); }

    void saveFavouritePlugins() const
    {
        juce::String text;

        for (const auto& f : favouritePlugins)
            text << f << "\n";

        favouritesFile().replaceWithText (text);
    }
    AudioDeviceManager deviceManager;
    DryRecorder recorder;
    double playheadBeforeStart = 0.0;   // posição antes de gravar/tocar; volta aqui ao parar
    Player player { session, formatManager };

    ArrangeView arrange { session, osc };
    TrackList trackList { session, osc, &player.getMidiRouter(), &midiLearnHub };
    juce::TooltipWindow tooltipWindow { this, 700 };   // sem isto, setTooltip() não aparece (ex.: seta "lista das regiões")
    juce::UndoManager undoManager;   // editar desfazer/refazer

    // Undo/redo próprio: snapshots, máximo 20 alterações.
    struct UndoState
    {
        Project::Data data;
        std::vector<Session::TrackDef> tracks;
        double playhead = 0.0;
        bool restorePlugins = false;
        juce::String chainsXml;
    };

    UndoState makeUndoState (const Project::Data& data, const std::vector<Session::TrackDef>& tracks, double playhead) const
    {
        UndoState state;
        state.data = data;
        state.tracks = tracks;
        state.playhead = playhead;
        return state;
    }
    std::vector<UndoState> undoStack;
    std::vector<UndoState> redoStack;
    int maxUndo = 20;
    bool restoringUndo = false;
    bool projectDirty = false;   // alterações não salvas no projeto
    bool quitRequested = false;  // evita várias caixas de fechamento ao mesmo tempo
    // Janela manual de confirmação ao fechar: texto em cima, botões embaixo.
    // O crescimento expande para cima/lados; os botões ficam fixos na tela.
    struct QuitPromptComponent final : juce::Component
    {
        juce::Label label;
        juce::Label topLabel;   // "OHHHH ZÉ!!!!!" (só aparece no limite da tela)
        int topLabelHeight = 0;
        juce::Label bottomLabel;   // "VERGONHA DA PROFISSION" (só aparece no fim)
        int bottomLabelHeight = 0;
        juce::Label molequeLabel;   // "Você é moleque!" (última fase, embaixo da anterior)
        int molequeLabelHeight = 0;
        float topEmerge = 0.0f, bottomEmerge = 0.0f, molequeEmerge = 0.0f;
        int mainLabelHeight = 61;   // 30pt * 1.5 + 16 (mesma fórmula do crescimento)
        juce::TextButton salvarButton, naoSalvarButton, cancelarButton;
        int buttonsScreenCentreX = 0;
        int buttonsScreenY = 0;

        QuitPromptComponent()
        {
            label.setText (juce::String::fromUTF8 ("Oia ocê dando má nota!!! vai salvar não?"), dontSendNotification);
            label.setFont (juce::Font (30.0f, juce::Font::bold));
            label.setJustificationType (juce::Justification::centredBottom);   // base fixa: cresce p/ cima sem andar
            label.setColour (juce::Label::textColourId, juce::Colours::white);
            label.setMinimumHorizontalScale (0.5f);   // aperta no máx. p/ NUNCA cortar o texto
            label.setColour (juce::Label::backgroundColourId, juce::Colour (0xff232323));   // opaco: esconde quem nasce atrás
            addAndMakeVisible (label);

            topLabel.setText (juce::String::fromUTF8 ("OHHHH ZÉ!!!!!"), dontSendNotification);
            topLabel.setFont (juce::Font (30.0f, juce::Font::bold));
            topLabel.setJustificationType (juce::Justification::centred);
            topLabel.setColour (juce::Label::textColourId, juce::Colour (0xffff3b30));
            topLabel.setMinimumHorizontalScale (0.5f);
            topLabel.setVisible (false);
            addAndMakeVisible (topLabel);

            bottomLabel.setText (juce::String::fromUTF8 ("VERGONHA DA PROFISSION"), dontSendNotification);
            bottomLabel.setFont (juce::Font (30.0f, juce::Font::bold));
            bottomLabel.setJustificationType (juce::Justification::centred);
            bottomLabel.setColour (juce::Label::textColourId, juce::Colours::white);
            bottomLabel.setMinimumHorizontalScale (0.5f);
            bottomLabel.setColour (juce::Label::backgroundColourId, juce::Colour (0xff232323));   // opaco: esconde a 4ª frase
            bottomLabel.setVisible (false);
            addAndMakeVisible (bottomLabel);

            molequeLabel.setText (juce::String::fromUTF8 ("Você é moleque!"), dontSendNotification);
            molequeLabel.setFont (juce::Font (30.0f, juce::Font::bold));
            molequeLabel.setJustificationType (juce::Justification::centred);
            molequeLabel.setColour (juce::Label::textColourId, juce::Colours::white);
            molequeLabel.setMinimumHorizontalScale (0.5f);
            molequeLabel.setVisible (false);
            addAndMakeVisible (molequeLabel);

            salvarButton.setButtonText (TRANS ("Salvar"));
            naoSalvarButton.setButtonText (TRANS ("Não salvar"));
            cancelarButton.setButtonText (TRANS ("Cancelar"));
            salvarButton.onClick = [this] { exitModalState (1); };
            naoSalvarButton.onClick = [this] { exitModalState (2); };
            cancelarButton.onClick = [this] { exitModalState (0); };

            for (auto* b : { &salvarButton, &naoSalvarButton, &cancelarButton })
            {
                b->setColour (juce::TextButton::buttonColourId, juce::Colour (0xff4a4a4a));
                b->setColour (juce::TextButton::textColourOffId, juce::Colours::white);
                addAndMakeVisible (b);
            }

            // Ordem de desenho p/ emergências limpas (sem misturar as letras):
            topLabel.toBehind (&label);
            bottomLabel.toBehind (&label);
            molequeLabel.toBehind (&bottomLabel);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (juce::Colour (0xff232323));   // sem borda: nada de caixa mudando de tamanho
        }

        void resized() override
        {
            const int bx = buttonsScreenCentreX - getX() - 235;
            const int by = buttonsScreenY - getY();
            const int mainH = juce::jmax (10, mainLabelHeight);
            const int mainTop = by - 8 - mainH;   // base da 1ª frase fixa (8px acima dos botões)

            // 2ª frase: nasce atrás da 1ª (centrada nela) e sobe até o lugar final.
            const int topFinalY = mainTop - 6 - topLabelHeight;
            const int topStartY = mainTop + juce::jmax (0, (mainH - topLabelHeight) / 2);
            const int topY = topStartY + (int) ((topFinalY - topStartY) * topEmerge);
            topLabel.setBounds (4, topY, juce::jmax (10, getWidth() - 8), juce::jmax (0, topLabelHeight));

            label.setBounds (4, mainTop, juce::jmax (10, getWidth() - 8), mainH);
            salvarButton.setBounds (bx, by, 150, 36);
            naoSalvarButton.setBounds (bx + 160, by, 150, 36);
            cancelarButton.setBounds (bx + 320, by, 150, 36);

            // 3ª frase: nasce atrás da 1ª e desce (atrás dos botões) até embaixo deles.
            const int botFinalY = by + 40;
            const int botStartY = mainTop + juce::jmax (0, mainH - bottomLabelHeight);
            const int botY = botStartY + (int) ((botFinalY - botStartY) * bottomEmerge);
            bottomLabel.setBounds (4, botY, juce::jmax (10, getWidth() - 8), juce::jmax (0, bottomLabelHeight));

            // 4ª frase: nasce atrás da 3ª e desce até embaixo dela.
            const int molFinalY = by + 46 + bottomLabelHeight;
            const int molStartY = botFinalY + juce::jmax (0, (bottomLabelHeight - molequeLabelHeight) / 2);
            const int molY = molStartY + (int) ((molFinalY - molStartY) * molequeEmerge);
            molequeLabel.setBounds (4, molY, juce::jmax (10, getWidth() - 8), juce::jmax (0, molequeLabelHeight));
        }

        void mouseDown (const juce::MouseEvent&) override { grabKeyboardFocus(); }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::escapeKey) { exitModalState (0); return true; }
            if (key == juce::KeyPress::returnKey) { exitModalState (1); return true; }
            return juce::Component::keyPressed (key);
        }
    };

    QuitPromptComponent* quitPrompt = nullptr;
    juce::Label* quitBlinkLabel = nullptr;   // texto piscando da janela de fechar
    int quitOriginBottom = 0;                // base fixa da janela (botões não se movem)
    juce::Time quitOpenedAt;
    int quitLastBlinkTurn = -1;

    struct QuitAnimTimer final : public juce::Timer
    {
        MainComponent* owner = nullptr;
        void timerCallback() override { if (owner != nullptr) owner->updateQuitPrompt(); }
    };
    QuitAnimTimer quitAnimTimer;   // ~60 fps: crescimento fluido (o timer principal é 100 ms)

    // Atalhos configuráveis (persistidos em settings.xml).
    std::vector<ShortcutDef> shortcutDefs;
    std::map<int, juce::KeyPress> shortcuts;
    int lastToggleShortcut = -1;
    juce::uint32 lastToggleTime = 0;
    bool regionPlaying = false; double regionEnd = 0.0; double regionStart = 0.0;
    bool stopAtRegionEndOnce = false;   // duplo clique na sidebar: toca só a região e para no fim
    int showNowRegion = -1;    // região ativa agora (Modo Show/remoto)
    int showNextRegion = -1;   // próxima na fila (ordem da setlist)
    double showRemainingSec = -1.0;

    // Cronômetro do show (message thread): começa no primeiro play com o Modo
    // Show aberto e segue contando (inclusive pausas) até zerar/fechar.
    double showElapsedSec = 0.0;
    bool showClockStarted = false;
    juce::uint32 showClockLastMs = 0;
    int lastRemoteActionRegion = -1;
    juce::uint32 lastRemoteActionTime = 0;
    bool modoShowRecording = false; String modoShowRegionName;

    bool canUndo() const { return ! undoStack.empty(); }
    bool canRedo() const { return ! redoStack.empty(); }

    // Novo projeto/abertura: o histórico do projeto anterior não pode ser desfeito
    // dentro do projeto atual.
    void resetUndoHistory()
    {
        undoStack.clear();
        redoStack.clear();
        lastUndoTime = 0;
        dawMenuBar.menuItemsChanged();   // menu nativo Editar -> Desfazer/Refazer
    }

    UndoState captureUndoState() const
    {
        // arrange.project() é o modelo vivo (projectData pode ficar atrás em
        // caminhos que não chamam onProjectChanged, ex.: duplicar faixa).
        return makeUndoState (const_cast<ArrangeView&> (arrange).project(), session.trackDefs, const_cast<ArrangeView&> (arrange).getPlayhead());
    }

    UndoState capturePluginUndoState() const
    {
        auto state = captureUndoState();
        state.restorePlugins = true;
        if (auto chains = const_cast<Player&> (player).createChainsXml())
            state.chainsXml = chains->toString();
        return state;
    }

    void recordPluginUndo()
    {
        if (restoringUndo) return;
        undoStack.push_back (capturePluginUndoState());
        if ((int) undoStack.size() > maxUndo)
            undoStack.erase (undoStack.begin(), undoStack.begin() + ((int) undoStack.size() - maxUndo));
        redoStack.clear();
        projectDirty = true;
        lastUndoTime = 0;
        dawMenuBar.menuItemsChanged();
    }

    // Agrupa alterações muito próximas (arraste etc.) num único passo de desfazer.
    juce::uint32 lastUndoTime = 0;
    static constexpr juce::uint32 undoCoalesceMs = 350;

    void recordUndo (const UndoState& before)
    {
        if (restoringUndo) return;

        const juce::uint32 now = juce::Time::getMillisecondCounter();

        // Menu nativo: só reconstrói quando a disponibilidade muda (evita
        // reconstruir o menu inteiro a cada movimento de arraste).
        const bool hadUndo = ! undoStack.empty();
        const bool hadRedo = ! redoStack.empty();

        // Mantém o estado MAIS ANTIGO da rajada de alterações (1 passo por gesto).
        if (! undoStack.empty() && now - lastUndoTime < undoCoalesceMs)
        {
            lastUndoTime = now;
            projectDirty = true;
            redoStack.clear();

            if (hadRedo)
                dawMenuBar.menuItemsChanged();

            return;
        }

        lastUndoTime = now;
        projectDirty = true;
        undoStack.push_back (before);

        if ((int) undoStack.size() > maxUndo)
            undoStack.erase (undoStack.begin(), undoStack.begin() + ((int) undoStack.size() - maxUndo));

        redoStack.clear();

        if (! hadUndo || hadRedo)
            dawMenuBar.menuItemsChanged();
    }

    void applyUndoState (const UndoState& st)
    {
        // RAII: `restoringUndo` volta a false mesmo com qualquer saída antecipada.
        juce::ScopedValueSetter<bool> restoring (restoringUndo, true);

        // Para reprodução/gravação antes de trocar o estado do projeto.
        if (recorder.isRecording())
            alternarGravacao();
        else if (player.isPlaying())
            pararReproducao();

        regionPlaying = false;
        remoteSequenceActive = false;
        remoteCurrentRegion = -1;
        remoteCheckedRegions.clear();

        projectData = st.data;
        session.trackDefs = st.tracks;

        arrange.setProject (projectData);
        arrange.setTempoMap (projectData.tempoMap);
        player.loadProject (projectData);
        player.setTempoMap (projectData.tempoMap);

        // Restaura posição exata do playhead e evita re-sync automático das trackS.
        arrange.setPlayhead (st.playhead);
        player.seekSeconds (st.playhead);
        lastTrackStateSignature = timelineTrackSignature();

        syncProjectFromTrackDefs();   // não registra undo enquanto restoringUndo

        if (st.restorePlugins && st.chainsXml.isNotEmpty())
        {
            if (auto chainsXml = juce::XmlDocument::parse (st.chainsXml))
            {
                player.restoreChains (*chainsXml);
                for (int ch = 0; ch < kNumChannels; ++ch)
                    player.syncSessionChain (ch);
                aplicarRegraDaUsb();
                saveChains();       // persiste cadeia restaurada + flush agendado
                mixerWeb.reload();
                session.sendChangeMessage();
            }
        }

        arrange.refreshRegionSidebarOrder();   // reinstala a ordem restaurada

        if (remoteModoShow != nullptr)
            remoteModoShow->rebuild (false);   // janela do Show (se aberta) acompanha

        arrange.repaint();
        session.sendChangeMessage();

        projectDirty = true;
    }

    void undo()
    {
        if (undoStack.empty()) return;
        const bool restorePlugins = undoStack.back().restorePlugins;
        redoStack.push_back (restorePlugins ? capturePluginUndoState() : captureUndoState());
        UndoState st = undoStack.back();
        undoStack.pop_back();
        lastUndoTime = 0;   // próxima edição começa um novo passo
        applyUndoState (st);
        dawMenuBar.menuItemsChanged();
    }

    void redo()
    {
        if (redoStack.empty()) return;
        const bool restorePlugins = redoStack.back().restorePlugins;
        undoStack.push_back (restorePlugins ? capturePluginUndoState() : captureUndoState());
        UndoState st = redoStack.back();
        redoStack.pop_back();
        lastUndoTime = 0;
        applyUndoState (st);
        dawMenuBar.menuItemsChanged();
    }
    //==============================================================================
    // Exportação -> Importar áudio... (diálogo; mesma entrada do drop na timeline)
    // Separação local (neste Mac, offline): thread trabalhadora + cancelamento.
    bool localBusy = false;
    int localGeneration = 0;
    std::atomic<bool> localCancelled { false };
    std::thread localStemThread;

    // Beat This! tempo analysis: worker + progress + cancellation. Cancellation
    // invalidates completion; no tracks/regions/tempo can be created afterward.
    bool tempoAnalysisBusy = false;
    int tempoAnalysisGeneration = 0;
    std::atomic<bool> tempoAnalysisCancelled { false };
    std::thread tempoAnalysisThread;

    // Adia para o próximo ciclo de mensagens: chamado do callback do
    // FileChooser, o NSOpenPanel ainda está fechando e jogaria a janela
    // do diálogo para trás da principal.
    void showAudioImportDialog (juce::Array<juce::File> chosen)
    {
        juce::Component::SafePointer<MainComponent> safeThis (this);
        juce::MessageManager::callAsync ([safeThis, chosen]
        {
            if (safeThis != nullptr)
                safeThis->showAudioImportDialogNow (chosen);
        });
    }

    int chooseFirstDownbeatIndexForImport (const std::vector<double>& downbeats,
                                           double globalBpm, int numerator,
                                           double minTimeSec = 0.0) const
    {
        if (downbeats.empty())
            return -1;

        int firstAtOrAfter = 0;
        if (minTimeSec > 0.0)
        {
            while (firstAtOrAfter < (int) downbeats.size()
                   && downbeats[(size_t) firstAtOrAfter] < minTimeSec - 1.0e-4)
                ++firstAtOrAfter;
            if (firstAtOrAfter >= (int) downbeats.size())
                firstAtOrAfter = 0;   // fallback: no output after detected audio start
        }

        if (downbeats.size() < 5)
            return firstAtOrAfter;

        const int n = juce::jmax (1, numerator);
        double targetBarDur = 60.0 * n / (globalBpm > 1.0 ? globalBpm : 120.0);
        if (targetBarDur <= 0.05)
            return firstAtOrAfter;

        const int windowBars = juce::jmin (4, (int) downbeats.size() - 1 - firstAtOrAfter);
        if (windowBars <= 0)
            return firstAtOrAfter;

        for (int i = firstAtOrAfter; i + windowBars < (int) downbeats.size(); ++i)
        {
            std::vector<double> intervals;
            for (int j = i; j < i + windowBars; ++j)
                if (downbeats[(size_t) j + 1] > downbeats[(size_t) j])
                    intervals.push_back (downbeats[(size_t) j + 1] - downbeats[(size_t) j]);

            if (intervals.size() < (size_t) windowBars)
                continue;

            std::sort (intervals.begin(), intervals.end());
            const double med = intervals[intervals.size() / 2];
            if (med > 0.05 && std::abs (med - targetBarDur) < 0.12 * targetBarDur)
                return i;
        }

        return firstAtOrAfter;
    }

    std::vector<Project::TempoPoint> tempoVariationsForImport (const BeatThisTempo::Analysis& analysis,
                                                               int numerator, int denominator,
                                                               double globalBpm) const
    {
        std::vector<Project::TempoPoint> out;
        const auto& db = analysis.downbeats;
        if (db.size() < 2)
            return out;

        const int n = juce::jmax (1, numerator);
        const int den = juce::jmax (1, denominator);

        for (size_t i = 0; i < db.size(); ++i)
        {
            double bpmBar = globalBpm > 0.0 ? globalBpm : analysis.globalBpm;
            if (i + 1 < db.size() && db[i + 1] > db[i])
                bpmBar = 60.0 * n / (db[i + 1] - db[i]);
            else if (i > 0 && db[i] > db[i - 1])
                bpmBar = 60.0 * n / (db[i] - db[i - 1]);

            if (bpmBar < 1.0 || bpmBar > 300.0 || ! std::isfinite (bpmBar))
                bpmBar = juce::jlimit (1.0, 300.0, globalBpm > 0.0 ? globalBpm : 120.0);

            out.push_back ({ db[i], juce::jlimit (1.0, 300.0, bpmBar), n, den });
        }

        return out;
    }

    void openAudioImportDialog (const AudioImport::Source& source,
                                double detectedBpm,
                                const std::vector<Project::TempoPoint>& tempoVariations,
                                double firstDownbeatSec,
                                bool detectedWithBeatThis = false)
    {
        (void) detectedWithBeatThis;

        std::vector<AudioImportTrackChoice> trackChoices;
        for (size_t i = 0; i < session.trackDefs.size(); ++i)
        {
            const auto& d = session.trackDefs[i];
            if (! d.isFolder && ! d.isMetronome)
                trackChoices.push_back ({ (int) i, d.name });
        }

        auto* dialog = new AudioImportDialog (source,
                                              trackChoices,
                                              arrange.getSelectedTrackIndex(),
                                              detectedBpm,
                                              juce::jlimit (1, 32, projectData.numerator),
                                              juce::jlimit (1, 32, projectData.denominator));
        dialog->setTempoAnalysis (detectedBpm, tempoVariations, firstDownbeatSec);

        auto* window = new juce::DialogWindow (juce::String::fromUTF8 ("Importar áudio"),
                                               juce::Colour (0xff2a3138), true);
        window->setContentOwned (dialog, false);
        window->setResizable (false, false);
        // Extra rows for rhythm + variations; window scrolls aren't used, so keep it tall enough.
        window->setSize (590, source.kind == AudioImport::Kind::SingleMix ? 860 : 810);
        {
            auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
            const juce::Point<int> centre = display != nullptr ? display->userArea.getCentre()
                                                               : juce::Point<int> (640, 400);
            window->setCentrePosition (centre.x, centre.y);
        }

        window->setAlwaysOnTop (true);
        juce::Component::SafePointer<MainComponent> safeThis (this);
        window->enterModalState (true,
                                 juce::ModalCallbackFunction::create (
                                     [safeThis, window, dialog, source, detectedBpm] (int resultCode)
                                     {
                                         const AudioImportChoice choice = dialog->result; // antes de destruir
                                         delete window;                                   // destrói o diálogo junto
                                         if (resultCode == 1 && choice.accepted && safeThis != nullptr)
                                         {
                                             juce::MessageManager::callAsync ([safeThis, source, choice, detectedBpm]
                                             {
                                                 if (safeThis != nullptr)
                                                     safeThis->applyAudioImportChoice (source, choice, detectedBpm);
                                             });
                                         }
                                     }),
                                 false);
    }

    void startTempoAnalysisAndOpenDialog (const AudioImport::Source& source)
    {
        juce::String modelError;
        const bool beatThisAvailable = BeatThisTempo::modelAvailable (modelError);

        if (! beatThisAvailable)
        {
            // Fallback: local BPM only; no first-downbeat/variations map.
            double fallbackBpm = 0.0;
            if (source.hasAnalysisFile)
                fallbackBpm = TempoDetector::detectBpmInFile (source.analysisFile);
            openAudioImportDialog (source, fallbackBpm, {}, -1.0);
            return;
        }

        // If the user cancels and immediately reopens, stop/join the old worker
        // before clearing the shared cancellation flag.
        if (tempoAnalysisThread.joinable())
        {
            tempoAnalysisCancelled = true;
            tempoAnalysisThread.join();
        }

        tempoAnalysisBusy = true;
        tempoAnalysisCancelled = false;
        const int generation = ++tempoAnalysisGeneration;

        auto* progress = new ImportProgressComponent();
        progress->setStatus (juce::String::fromUTF8 ("Carregando Beat This!...\nDetectando BPM, fase e variações (offline)."));
        progress->setFraction (0.0);

        auto* window = new juce::DialogWindow (juce::String::fromUTF8 ("Analisando andamento..."),
                                               juce::Colour (0xff2a3138), true);
        window->setContentOwned (progress, false);
        window->setResizable (false, false);
        window->setSize (480, 190);
        {
            auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
            const juce::Point<int> centre = display != nullptr ? display->userArea.getCentre()
                                                               : juce::Point<int> (640, 400);
            window->setCentrePosition (centre.x, centre.y);
        }
        window->setAlwaysOnTop (true);

        juce::Component::SafePointer<ImportProgressComponent> safeProgress (progress);
        juce::Component::SafePointer<juce::DialogWindow> safeWindow (window);
        juce::Component::SafePointer<MainComponent> safeThis (this);

        progress->onCancel = [this, generation]
        {
            tempoAnalysisCancelled = true;
            if (generation == tempoAnalysisGeneration)
                ++tempoAnalysisGeneration;   // canceled completion becomes cleanup only
            tempoAnalysisBusy = false;
        };

        window->enterModalState (true,
                                 juce::ModalCallbackFunction::create ([this, generation, window] (int resultCode)
                                 {
                                     if (resultCode == 0 && generation == tempoAnalysisGeneration)
                                     {
                                         tempoAnalysisCancelled = true;
                                         ++tempoAnalysisGeneration;   // invalidate completion; create nothing
                                         tempoAnalysisBusy = false;
                                     }
                                     delete window;
                                 }),
                                 false);

        if (tempoAnalysisThread.joinable())
            tempoAnalysisThread.join();

        std::atomic<bool>* cancelledPtr = &tempoAnalysisCancelled;
        const juce::File analysisFile = source.analysisFile;
        const int numerator = juce::jmax (1, projectData.numerator);
        const int denominator = juce::jmax (1, projectData.denominator);

        tempoAnalysisThread = std::thread ([safeThis, spOuter = safeProgress, safeWindow, source, generation,
                                            analysisFile, cancelledPtr, numerator, denominator]
        {
            BeatThisTempo::Analysis analysis;
            if (analysisFile.existsAsFile())
                analysis = BeatThisTempo::analyzeFile (analysisFile, cancelledPtr,
                    #pragma clang diagnostic push
                    #pragma clang diagnostic ignored "-Wshadow"
                    [sp = spOuter] (float fraction, const juce::String& status)
                    {
                        juce::MessageManager::callAsync ([sp, fraction, status]
                        {
                            if (sp != nullptr)
                            {
                                sp->setStatus (status);
                                sp->setFraction (fraction);
                            }
                        });
                    #pragma clang diagnostic pop
                    }, numerator);
            else
                analysis.error = juce::String::fromUTF8 ("Nenhum arquivo para análise.");

            juce::MessageManager::callAsync ([safeThis, safeWindow, source, generation, analysis,
                                              numerator, denominator, cancelledPtr]
            {
                if (safeThis == nullptr)
                    return;

                if (safeThis->tempoAnalysisThread.joinable())
                    safeThis->tempoAnalysisThread.join();

                safeThis->tempoAnalysisBusy = false;

                if (generation != safeThis->tempoAnalysisGeneration
                    || (cancelledPtr != nullptr && cancelledPtr->load())
                    || analysis.cancelled)
                    return;   // Cancelar/fechar: nada é importado nem inserido

                double detectedBpm = 0.0;
                std::vector<Project::TempoPoint> tempoVariations;
                double firstDownbeatSec = -1.0;
                bool usedBeatThis = false;

                if (analysis.ok && analysis.globalBpm > 0.0 && ! analysis.downbeats.empty())
                {
                    detectedBpm = juce::jlimit (30.0, 300.0, analysis.globalBpm);
                    tempoVariations = safeThis->tempoVariationsForImport (analysis, numerator, denominator, detectedBpm);

                    const int firstIdx = safeThis->chooseFirstDownbeatIndexForImport (
                        analysis.downbeats, detectedBpm, numerator,
                        analysis.firstSustainedAudioSec >= 0.0 ? analysis.firstSustainedAudioSec : 0.0);
                    if (firstIdx >= 0 && firstIdx < (int) analysis.downbeats.size())
                        firstDownbeatSec = analysis.downbeats[(size_t) firstIdx];

                    usedBeatThis = ! tempoVariations.empty();
                }
                else
                {
                    // Beat This! failed or found nothing reliable: current local BPM detector.
                    if (source.hasAnalysisFile)
                        detectedBpm = TempoDetector::detectBpmInFile (source.analysisFile);
                }

                if (safeWindow != nullptr)
                    safeWindow->exitModalState (1);

                juce::MessageManager::callAsync ([safeThis, source, detectedBpm, tempoVariations, firstDownbeatSec, usedBeatThis]
                {
                    if (safeThis != nullptr)
                        safeThis->openAudioImportDialog (source, detectedBpm, tempoVariations,
                                                         firstDownbeatSec, usedBeatThis);
                });
            });
        });
    }

    void showAudioImportDialogNow (juce::Array<juce::File> chosen)
    {
        if (localBusy || tempoAnalysisBusy)
        {
            AlertWindow::showMessageBoxAsync (AlertWindow::InfoIcon,
                                              juce::String::fromUTF8 ("Importar áudio"),
                                              juce::String::fromUTF8 ("Já há uma análise ou separação em andamento. "
                                                                      "Aguarde concluir ou cancele antes de importar outra música."),
                                              juce::String::fromUTF8 ("OK"), nullptr);
            return;
        }

        if (chosen.isEmpty())
        {
            const juce::File startFolder = currentProjectDir.isDirectory() ? currentProjectDir
                                                                           : settings.recordingsFolder;
            chooser = std::make_unique<FileChooser> (juce::String::fromUTF8 ("Importar áudio"),
                                                     startFolder,
                                                     "*.wav;*.mp3;*.aif;*.aiff;*.flac;*.m4a;*.ogg;*.WAV;*.MP3");
            juce::Component::SafePointer<MainComponent> safeThis (this);
            chooser->launchAsync (FileBrowserComponent::openMode
                                      | FileBrowserComponent::canSelectFiles
                                      | FileBrowserComponent::canSelectDirectories
                                      | FileBrowserComponent::canSelectMultipleItems,
                                  [safeThis] (const FileChooser& fc)
                                  {
                                      if (safeThis != nullptr && ! fc.getResults().isEmpty())
                                          safeThis->showAudioImportDialog (fc.getResults());
                                  });
            return;
        }

        const AudioImport::Source source = AudioImport::classify (chosen);

        if (source.files.isEmpty())
        {
            AlertWindow::showMessageBoxAsync (AlertWindow::WarningIcon,
                                              juce::String::fromUTF8 ("Importar áudio"),
                                              juce::String::fromUTF8 ("Nenhum arquivo de áudio reconhecido (WAV/MP3/AIFF/FLAC/M4A/OGG)."),
                                              juce::String::fromUTF8 ("OK"), nullptr);
            return;
        }

        if (source.hasAnalysisFile)
            startTempoAnalysisAndOpenDialog (source);
        else
            openAudioImportDialog (source, 0.0, {}, -1.0);
    }

    // Faixas novas de importação já saem na mesma saída do metrônomo: se o
    // clique é audível, o material importado também é. A entrada continua OFF.
    // Metrônomo desligado (ou canal inválido): a faixa nasce com OUT OFF.
    int newTrackOutputForImport() const
    {
        const int out = settings.metronomeOutputChannel;
        return (out >= 0 && out < kNumChannels) ? out : Session::TrackDef::kOutputOff;
    }

    juce::String newTrackOutputNote() const
    {
        const int out = newTrackOutputForImport();
        return out >= 0
                   ? juce::String::fromUTF8 (" Saída das faixas novas: OUT ") + juce::String (out + 1) + "."
                   : juce::String::fromUTF8 (" Faixas novas com OUT OFF; configure o IO para ouvir.");
    }

    void applyAudioImportChoice (const AudioImport::Source& source, const AudioImportChoice& choice, double detectedBpm)
    {
        const double playheadNow = arrange.getPlayhead();   // tudo a partir do playhead

        if (recorder.isRecording())
            alternarGravacao();
        else if (player.isPlaying())
            pararReproducao();

        if (! choice.splitStems)
        {
            arrange.importFilesAsIs (source.files, choice.destTrack, playheadNow, newTrackOutputForImport());
            status.setText (juce::String::fromUTF8 ("Áudio importado no playhead.")
                                + (choice.destTrack < 0 ? newTrackOutputNote() : juce::String()),
                            juce::dontSendNotification);
            return;
        }

        const double bpm = choice.bpm > 0.0 ? choice.bpm : detectedBpm;

        if (source.kind == AudioImport::Kind::Folder || source.kind == AudioImport::Kind::MultipleFiles)
        {
            std::vector<ArrangeView::StemImportItem> items;
            for (int i = 0; i < source.files.size(); ++i)
            {
                juce::String name = i < choice.stemNames.size() ? choice.stemNames[i].trim() : juce::String();
                if (name.isEmpty())
                    name = AudioImport::stemTrackNameFromFileName (source.files[i].getFileName());
                items.push_back ({ source.files[i], name });
            }

            juce::String createdRegion;
            if (arrange.importStemFiles (items, bpm, choice.regionName, choice.createRegion,
                                         choice.withBars, choice.withTempoNode, choice.trimSec, playheadNow, &createdRegion,
                                         newTrackOutputForImport(),
                                         choice.followTempoVariations, choice.firstDownbeatSec, choice.tempoVariations,
                                         choice.numerator, choice.denominator))
                status.setText ((createdRegion.isNotEmpty()
                                     ? juce::String::fromUTF8 ("Faixas separadas importadas (") + createdRegion + ")."
                                     : juce::String::fromUTF8 ("Faixas separadas importadas; região criada no playhead."))
                                    + newTrackOutputNote(),
                                juce::dontSendNotification);
            return;
        }

        if (source.kind == AudioImport::Kind::MultiChannel)
        {
            const juce::File tmpDir = appDataDir().getChildFile ("imports").getChildFile (
                AudioImport::sanitizeFileComponent (source.files[0].getFileNameWithoutExtension()) + "_canais");

            juce::Array<juce::File> parts;
            if (! AudioImport::splitMultiChannel (source.files[0], tmpDir, choice.stemNames, parts))
            {
                AlertWindow::showMessageBoxAsync (AlertWindow::WarningIcon,
                                                  juce::String::fromUTF8 ("Importar áudio"),
                                                  juce::String::fromUTF8 ("Não consegui dividir os canais deste arquivo."),
                                                  juce::String::fromUTF8 ("OK"), nullptr);
                return;
            }

            std::vector<ArrangeView::StemImportItem> items;
            for (int i = 0; i < parts.size(); ++i)
            {
                juce::String name = i < choice.stemNames.size() ? choice.stemNames[i].trim() : juce::String();
                if (name.isEmpty())
                    name = "Canal " + juce::String (i + 1).paddedLeft ('0', 2);
                items.push_back ({ parts[i], name });
            }

            juce::String createdRegion;
            if (arrange.importStemFiles (items, bpm, choice.regionName, choice.createRegion,
                                         choice.withBars, choice.withTempoNode, choice.trimSec, playheadNow, &createdRegion,
                                         newTrackOutputForImport(),
                                         choice.followTempoVariations, choice.firstDownbeatSec, choice.tempoVariations,
                                         choice.numerator, choice.denominator))
                status.setText ((createdRegion.isNotEmpty()
                                     ? juce::String::fromUTF8 ("Canais importados em faixas (") + createdRegion + ")."
                                     : juce::String::fromUTF8 ("Canais importados em faixas; região criada no playhead."))
                                    + newTrackOutputNote(),
                                juce::dontSendNotification);
            return;
        }

        // SingleMix: separação em faixas local neste Mac, sempre offline.
        startLocalStemImport (source.files[0], choice, bpm, playheadNow);
    }

    // Oferece importar como está depois que a separação local falha.
    void offerImportAsIsAfterSeparationFailure (const juce::File& sourceFile, const juce::String& error,
                                                double playheadNow, const juce::String& title)
    {
        juce::Component::SafePointer<MainComponent> safeThis (this);
        AlertWindow::showOkCancelBox (AlertWindow::WarningIcon,
                                      title,
                                      error + juce::String::fromUTF8 ("\n\nImportar a música como está (sem dividir, no playhead)?"),
                                      juce::String::fromUTF8 ("Importar como está"),
                                      juce::String::fromUTF8 ("Cancelar"),
                                      nullptr,
                                      juce::ModalCallbackFunction::create (
                                          [safeThis, sourceFile, playheadNow] (int result)
                                          {
                                              if (result == 1 && safeThis != nullptr)
                                              {
                                                  if (safeThis->recorder.isRecording())
                                                      safeThis->alternarGravacao();
                                                  else if (safeThis->player.isPlaying())
                                                      safeThis->pararReproducao();

                                                  safeThis->arrange.importFilesAsIs ({ sourceFile }, -1, playheadNow,
                                                                                     safeThis->newTrackOutputForImport());
                                                  safeThis->status.setText (juce::String::fromUTF8 ("Áudio importado no playhead (sem dividir).")
                                                                                + safeThis->newTrackOutputNote(),
                                                                            juce::dontSendNotification);
                                              }
                                          }));
    }

    // Separação local (neste Mac, offline): thread trabalhadora com progresso
    // (bloco, tempo decorrido, previsão) e Cancelar; importa pelo mesmo
    // caminho local/pasta (importStemFiles).
    void startLocalStemImport (const juce::File& sourceFile, const AudioImportChoice& choice, double bpm, double playheadNow)
    {
        if (localBusy)
        {
            AlertWindow::showMessageBoxAsync (AlertWindow::InfoIcon,
                                              juce::String::fromUTF8 ("Importar áudio"),
                                              juce::String::fromUTF8 ("Já há uma separação em andamento."),
                                              juce::String::fromUTF8 ("OK"), nullptr);
            return;
        }

        juce::String modelError;
        if (! LocalStems::modelAvailable (modelError))
        {
            offerImportAsIsAfterSeparationFailure (sourceFile, modelError, playheadNow,
                                                   juce::String::fromUTF8 ("Separação local indisponível"));
            return;
        }

        // Cancel-then-reopen: stop/join old worker before clearing cancellation.
        if (localStemThread.joinable())
        {
            localCancelled = true;
            localStemThread.join();
        }

        localBusy = true;
        localCancelled = false;
        const int generation = ++localGeneration;

        auto* progress = new ImportProgressComponent();
        progress->setStatus (juce::String::fromUTF8 ("Preparando a separação local..."));
        progress->setFraction (0.0);

        auto* window = new juce::DialogWindow (juce::String::fromUTF8 ("Separando localmente..."),
                                               juce::Colour (0xff2a3138), true);
        window->setContentOwned (progress, false);
        window->setResizable (false, false);
        window->setSize (460, 180);
        {
            auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
            const juce::Point<int> centre = display != nullptr ? display->userArea.getCentre()
                                                               : juce::Point<int> (640, 400);
            window->setCentrePosition (centre.x, centre.y);
        }

        window->setAlwaysOnTop (true);

        juce::Component::SafePointer<ImportProgressComponent> safeProgress (progress);
        juce::Component::SafePointer<juce::DialogWindow> safeWindow (window);
        juce::Component::SafePointer<MainComponent> safeThis (this);

        progress->onCancel = [this, generation]
        {
            localCancelled = true;
            if (generation == localGeneration)
                ++localGeneration;   // o completion vira apenas limpeza (join da thread)
        };

        const juce::File tmpDir = appDataDir().getChildFile ("imports").getChildFile (
            AudioImport::sanitizeFileComponent (sourceFile.getFileNameWithoutExtension()) + "_local");

        auto formatProgress = [] (const LocalStems::Progress& p)
        {
            auto fmtTime = [] (double sec)
            {
                const int total = (int) std::floor (juce::jmax (0.0, sec));
                return juce::String (total / 60).paddedLeft ('0', 2) + ":" + juce::String (total % 60).paddedLeft ('0', 2);
            };

            juce::String text = p.phase;
            if (p.totalChunks > 0 && p.chunk > 0)
            {
                text << "\n" << juce::String::fromUTF8 ("Bloco ") << juce::String (p.chunk)
                     << juce::String::fromUTF8 (" de ") << juce::String (p.totalChunks);
                if (p.fraction >= 0.0)
                    text << " (" << juce::String ((int) std::floor (p.fraction * 100.0)) << "%)";
                text << "\n" << juce::String::fromUTF8 ("Tempo decorrido: ") << fmtTime (p.elapsedSec);
                if (p.chunk > 1 && p.fraction > 0.0 && p.fraction < 1.0)
                {
                    const double eta = p.elapsedSec * (1.0 - p.fraction) / p.fraction;
                    text << "\n" << juce::String::fromUTF8 ("Faltam cerca de ") << fmtTime (eta);
                }
            }
            else if (p.elapsedSec > 1.0)
            {
                text << "\n" << juce::String::fromUTF8 ("Tempo decorrido: ") << fmtTime (p.elapsedSec);
            }
            return text;
        };

        std::atomic<bool>* cancelledPtr = &localCancelled;
        if (localStemThread.joinable())
            localStemThread.join();

        localStemThread = std::thread ([safeThis, safeProgress, safeWindow, generation, choice, bpm, playheadNow,
                                        sourceFile, tmpDir, cancelledPtr, formatProgress]
        {
            std::vector<LocalStems::StemResult> results;
            juce::String error;
            const bool ok = LocalStems::separate (sourceFile, tmpDir,
                                                  [safeProgress, formatProgress] (const LocalStems::Progress& p)
                                                  {
                                                      juce::MessageManager::callAsync ([safeProgress, p, formatProgress]
                                                      {
                                                          if (safeProgress != nullptr)
                                                          {
                                                              safeProgress->setStatus (formatProgress (p));
                                                              safeProgress->setFraction (p.fraction);
                                                          }
                                                      });
                                                  },
                                                  cancelledPtr, results, error);

            juce::MessageManager::callAsync ([safeThis, safeWindow, generation, ok, results, error, choice, bpm,
                                              playheadNow, sourceFile] () mutable
            {
                if (safeThis == nullptr)
                    return;   // Main destruído: a thread já foi juntada no destrutor

                if (safeThis->localStemThread.joinable())
                    safeThis->localStemThread.join();

                safeThis->localBusy = false;

                if (generation != safeThis->localGeneration)
                    return;   // cancelado pelo usuário: só a limpeza acima

                if (safeWindow != nullptr)
                    safeWindow->exitModalState (ok ? 1 : -1);   // 0 reserved for explicit cancellation

                if (generation != safeThis->localGeneration)
                    return;   // canceled at completion boundary: create nothing

                if (ok)
                {
                    std::vector<ArrangeView::StemImportItem> items;
                    for (const auto& r : results)
                        items.push_back ({ r.file, r.trackName });

                    juce::String createdRegion;
                    if (safeThis->arrange.importStemFiles (items, bpm, choice.regionName, choice.createRegion,
                                                           choice.withBars, choice.withTempoNode, choice.trimSec,
                                                           playheadNow, &createdRegion, safeThis->newTrackOutputForImport(),
                                                           choice.followTempoVariations, choice.firstDownbeatSec, choice.tempoVariations,
                                                           choice.numerator, choice.denominator))
                        safeThis->status.setText ((createdRegion.isNotEmpty()
                                                       ? juce::String::fromUTF8 ("Faixas separadas importadas (") + createdRegion + ")."
                                                       : juce::String::fromUTF8 ("Faixas separadas importadas."))
                                                      + safeThis->newTrackOutputNote(),
                                                  juce::dontSendNotification);
                }
                else if (error.isNotEmpty() && ! error.startsWith (juce::String::fromUTF8 ("Cancelado")))
                {
                    safeThis->offerImportAsIsAfterSeparationFailure (sourceFile, error, playheadNow,
                                                                     juce::String::fromUTF8 ("Separação local falhou"));
                }
            });
        });

        window->enterModalState (true,
                                 juce::ModalCallbackFunction::create ([this, generation, window] (int resultCode)
                                 {
                                     if (resultCode == 0 && generation == localGeneration)
                                     {
                                         localCancelled = true;   // Cancelar / fechou sem concluir
                                         ++localGeneration;       // invalida completion; nada é criado
                                     }
                                     delete window;
                                 }),
                                 false);
    }

    juce::StringArray recentProjects;   // últimos projetos abertos (nome + caminho), máx 10; persistido
    juce::File recentProjectsFile() const { return appDataDir().getChildFile ("recent.xml"); }

    void loadRecentProjects()
    {
        recentProjects.clear();
        if (auto xml = juce::parseXML (recentProjectsFile()))
            for (int i = 0; i < xml->getNumChildElements(); ++i)
                recentProjects.add (xml->getChildElement (i)->getStringAttribute ("path"));
    }

    void saveRecentProjects()
    {
        juce::XmlElement root ("recent");
        for (auto& p : recentProjects)
        {
            auto* c = root.createNewChildElement ("project");
            c->setAttribute ("path", p);
        }
        root.writeTo (recentProjectsFile());
    }

    void addRecentProject (const juce::File& file)
    {
        const juce::String p = file.getFullPathName();
        recentProjects.removeString (p);
        recentProjects.insert (0, p);
        while (recentProjects.size() > 10) recentProjects.remove (recentProjects.size() - 1);   // últimos 10
        saveRecentProjects();
        dawMenuBar.menuItemsChanged();   // atualiza menu Histórico
    }

    // ---- Mac menu bar (topo, ao lado da maçã / "MR18 DAW") ----
    struct DawMenuBar : juce::MenuBarModel
    {
        MainComponent& owner;
        explicit DawMenuBar (MainComponent& o) : owner (o) {}

        juce::StringArray getMenuBarNames() override
        {
            return { juce::String::fromUTF8 ("Arquivo"),
                     juce::String::fromUTF8 ("Editar"),
                     juce::String::fromUTF8 ("Track"),
                     juce::String::fromUTF8 ("Plugin"),
                     juce::String::fromUTF8 ("Ajuda") };
        }

        // Itens do menu da aplicação (o do nome em negrito), onde o macOS
        // espera Preferências. Entregues ao menuItemSelected() com
        // topLevelIndex = -1 (o id continua sendo tratado por handleMenuCommand).
        static juce::PopupMenu appMenuExtras()
        {
            juce::PopupMenu m;
            // Ordem: Configurações (104) → AutoEQ (169). O JUCE insere o
            // separador + Services logo depois (abaixo de Configurações,
            // acima de Services, conforme o macOS espera).
            const auto items = AutoEqMenu::itemOrder();
            m.addItem (AutoEqMenu::kIdSettings, items[0]);   // abre as Configurações
            m.addItem (AutoEqMenu::kIdAutoEq,   items[1]);   // AutoEQ
            return m;
        }

        juce::PopupMenu getMenuForIndex (int topIndex, const juce::String&) override
        {
            juce::PopupMenu m;
            if (topIndex == 0)   // Arquivo: projeto, importação e exportação
            {
                m.addItem (100, juce::String::fromUTF8 ("Iniciar novo projeto"));     // novo
                m.addItem (101, juce::String::fromUTF8 ("Abrir..."));                 // abrir
                m.addSeparator();

                // Últimos 5 projetos abertos (mais recente primeiro).
                const int nRecentes = juce::jmin (5, owner.recentProjects.size());

                if (nRecentes <= 0)
                {
                    m.addItem (-1, juce::String::fromUTF8 ("(nenhum projeto)"), false);
                }
                else
                {
                    for (int i = 0; i < nRecentes; ++i)
                    {
                        juce::File f (owner.recentProjects[i]);
                        m.addItem (130 + i, f.getFileNameWithoutExtension(), true);   // por nome
                    }
                }

                m.addSeparator();
                {
                    juce::PopupMenu::Item salvarItem (juce::String::fromUTF8 ("Salvar projeto"));
                    salvarItem.itemID = 102;
                    salvarItem.shortcutKeyDescription = "Cmd+S";
                    m.addItem (salvarItem);
                }
                {
                    juce::PopupMenu::Item salvarComoItem (juce::String::fromUTF8 ("Salvar projeto como..."));
                    salvarComoItem.itemID = 103;
                    salvarComoItem.shortcutKeyDescription = "Cmd+Shift+S";
                    m.addItem (salvarComoItem);
                }
                m.addItem (105, juce::String::fromUTF8 ("Informações do projeto..."));
                m.addSeparator();
                m.addItem (147, juce::String::fromUTF8 ("Importar áudio..."));

                {
                    juce::PopupMenu exportMenu;
                    exportMenu.addItem (142, juce::String::fromUTF8 ("Converter para Reaper para MR18 DAW..."));
                    exportMenu.addItem (143, juce::String::fromUTF8 ("Exportar para Reaper..."));
                    exportMenu.addSeparator();
                    exportMenu.addItem (144, juce::String::fromUTF8 ("Exportar stems (projeto completo)..."));
                    exportMenu.addItem (145, juce::String::fromUTF8 ("Exportar stems (por região)..."));
                    exportMenu.addItem (146, juce::String::fromUTF8 ("Exportar para Cakewalk..."));
                    exportMenu.addItem (158, juce::String::fromUTF8 ("Exportar clique MIDI..."));
                    exportMenu.addItem (148, juce::String::fromUTF8 ("Renderizar mix/master WAV..."));
                    exportMenu.addItem (149, juce::String::fromUTF8 ("Renderizar mix/master WAV + CLICK..."));
                    exportMenu.addItem (152, juce::String::fromUTF8 ("Renderizar intervalo WAV..."));
                    exportMenu.addItem (153, juce::String::fromUTF8 ("Renderizar intervalo WAV + CLICK..."));
                    exportMenu.addItem (154, juce::String::fromUTF8 ("Renderizar mix por regiões..."));
                    exportMenu.addItem (155, juce::String::fromUTF8 ("Renderizar mix por regiões + CLICK..."));
                    exportMenu.addItem (156, juce::String::fromUTF8 ("Renderizar mix por faixas..."));
                    exportMenu.addItem (157, juce::String::fromUTF8 ("Renderizar mix por faixas + CLICK..."));
                    m.addSubMenu (juce::String::fromUTF8 ("Exportação"), exportMenu);
                }

                m.addSeparator();
                m.addItem (140, juce::String::fromUTF8 ("Limpar Pasta"));
                m.addItem (141, juce::String::fromUTF8 ("Backup do projeto..."));
                m.addSeparator();
                m.addItem (167, juce::String::fromUTF8 ("Salvar snapshot local (XML)..."));
                m.addItem (168, juce::String::fromUTF8 ("Restaurar snapshot local (XML)..."));
                m.addSeparator();
                m.addItem (151, juce::String::fromUTF8 ("Copiar diagnóstico sanitizado"));
                m.addItem (109, juce::String::fromUTF8 ("Encerrar programa"));        // quit
            }
            else if (topIndex == 1)   // Editar
            {
                m.addItem (110, juce::String::fromUTF8 ("Desfazer"), owner.canUndo());   // undo
                m.addItem (111, juce::String::fromUTF8 ("Refazer"), owner.canRedo());    // redo
                m.addSeparator();
                m.addItem (112, juce::String::fromUTF8 ("Recortar"));
                m.addItem (113, juce::String::fromUTF8 ("Copiar"));
                m.addItem (114, juce::String::fromUTF8 ("Colar no playhead"));
                m.addSeparator();
                m.addItem (115, juce::String::fromUTF8 ("Dividir no playhead"));
                m.addItem (116, juce::String::fromUTF8 ("Apagar seleção"));
                m.addItem (117, juce::String::fromUTF8 ("Duplicar seleção"));
                m.addSeparator();
                m.addItem (118, juce::String::fromUTF8 ("Nova faixa"));
                m.addItem (119, juce::String::fromUTF8 ("Informações do projeto..."));
            }
            else if (topIndex == 2)   // Track
            {
                m.addItem (120, juce::String::fromUTF8 ("Nova Track"));
                m.addItem (121, juce::String::fromUTF8 ("Duplicar"));     // duplica selecionadas (multi)
                m.addItem (122, juce::String::fromUTF8 ("Apagar"));       // apaga selecionadas (multi)
                m.addItem (123, juce::String::fromUTF8 ("Congelar"));
                m.addSeparator();
                m.addItem (124, juce::String::fromUTF8 ("Exportar mensagens MIDI de envio..."));
                m.addItem (125, juce::String::fromUTF8 ("Importar mensagens MIDI de envio..."));
            }
            else if (topIndex == 3)   // Plugin
            {
                m.addItem (166, juce::String::fromUTF8 ("Lista de plugins..."));
                m.addSeparator();
                m.addItem (160, juce::String::fromUTF8 ("Limpar lista de plugins"));
                m.addSeparator();
                m.addItem (161, juce::String::fromUTF8 ("Remover todos VST3"));
                m.addItem (162, juce::String::fromUTF8 ("Remover todos AudioUnit"));
                m.addSeparator();
                m.addItem (163, juce::String::fromUTF8 ("Remover plugin selecionado..."));
                m.addSeparator();
                m.addItem (164, juce::String::fromUTF8 ("Mostrar pasta do plugin..."));
                m.addSeparator();
                m.addItem (165, juce::String::fromUTF8 ("Buscar novos plugins VST3/AudioUnit"));
            }
            else if (topIndex == 4)   // Ajuda: atalhos (lista atual + personalização)
            {
#if ! JUCE_MAC
                // Equivalente funcional no desktop: no macOS o AutoEQ vive no
                // menu da aplicação (appMenuExtras); nos demais o MenuBarModel
                // é a barra de menus visível do app.
                m.addItem (AutoEqMenu::kIdAutoEq, AutoEqMenu::itemOrder()[1]);
                m.addSeparator();
#endif
                juce::PopupMenu atalhos;

                for (const auto& d : owner.shortcutDefs)
                {
                    const auto it = owner.shortcuts.find (d.id);
                    const juce::String k = (it != owner.shortcuts.end() && it->second.isValid())
                                               ? it->second.getTextDescription()
                                               : juce::String ("-");

                    atalhos.addItem (2000 + d.id, d.name + "    " + k, false);   // só exibe
                }

                m.addSubMenu (juce::String::fromUTF8 ("Atalhos"), atalhos);
                m.addSeparator();
                m.addItem (150, juce::String::fromUTF8 ("Personalizar atalhos..."));
            }
            return m;
        }

        void menuItemSelected (int itemID, int) override
        {
            if (itemID >= 130 && itemID < 140)
            {
                const int idx = itemID - 130;
                if (idx >= 0 && idx < owner.recentProjects.size())
                    owner.openProject (juce::File (owner.recentProjects[idx]));   // abre projeto do histórico
                return;
            }
            owner.handleMenuCommand (itemID);
        }
    };
    DawMenuBar dawMenuBar { *this };

public:
    juce::MenuBarModel* getMenuBarModel() { return &dawMenuBar; }

    // Menu nativo do macOS: menus do modelo + Configurações no menu da
    // aplicação (convenção do macOS). Chamado pela MainWindow.
    void installMacMainMenu()
    {
        auto extras = DawMenuBar::appMenuExtras();
        juce::MenuBarModel::setMacMainMenu (&dawMenuBar, &extras);
    }

private:
    void handleMenuCommand (int itemID)
    {
        switch (itemID)
        {
            case 100: iniciarNovoProjeto(); break;                 // novo projeto
            case 101: escolherProjeto(); break;                    // abrir
            case 102: salvarProjeto(); break;                      // salvar: sobrescreve o projeto aberto
            case 103: salvarProjetoComo(); break;                  // salvar como...: escolhe pasta + copia arquivos
            case 104: showSettingsDialog(); break;                          // Configurações (popup flutuante)
            case AutoEqMenu::kIdAutoEq: showAutoEqWindow(); break;          // AutoEQ (janela não-modal, singleton)
            case 105: showProjectInfoDialog(); break;               // Informações do projeto (metadados)
            case 109: juce::JUCEApplication::getInstance()->systemRequestedQuit(); break;   // encerrar
            case 140: showCleanFolderDialog(); break;                   // MR18 DAW -> Limpar Pasta
            case 141: backupProjectFolder(); break;                     // MR18 DAW -> Backup portátil
            case 167: salvarSnapshotLocalComo(); break;                 // Arquivo -> Salvar snapshot local
            case 168: restaurarSnapshotLocal(); break;                  // Arquivo -> Restaurar snapshot local
            case 151: copySanitizedDiagnostic(); break;                // diagnóstico sanitizado
            case 147: showAudioImportDialog (juce::Array<juce::File>()); break; // Exportação -> Importar áudio...
            case 142: converterRppParaMr18(); break;                    // Exportação -> Converter .RPP
            case 143: exportarRpp(); break;                             // Exportação -> Exportar .RPP
            case 144: exportarStems (StemExport::Scope::FullProject); break;  // Exportação -> Stems completo
            case 145: exportarStems (StemExport::Scope::PerRegion); break;    // Exportação -> Stems por região
            case 146: exportarCakewalk(); break;                    // Exportação -> Cakewalk
            case 158: exportarCliqueMidi(); break;                    // Exportação -> Clique MIDI
            case 148: renderMixWavExport (false); break;               // Exportação -> Render mix WAV
            case 149: renderMixWavExport (true); break;                // Exportação -> Render mix WAV + CLICK
            case 152: renderMixWavCustomRangeExport (false); break;    // Exportação -> Render intervalo
            case 153: renderMixWavCustomRangeExport (true); break;     // Exportação -> Render intervalo + CLICK
            case 154: renderMixWavPerRegionExport (false); break;      // Exportação -> Mix por regiões
            case 155: renderMixWavPerRegionExport (true); break;       // Exportação -> Mix por regiões + CLICK
            case 156: renderMixWavPerTrackExport (false); break;       // Exportação -> Mix por faixas
            case 157: renderMixWavPerTrackExport (true); break;        // Exportação -> Mix por faixas + CLICK
            case 150: showShortcutsDialog(); break;                     // Atalhos -> Personalizar
            case 160: clearPluginList(); break;                         // Plugin -> Limpar lista
            case 161: removeAllVst3(); break;                           // Plugin -> Remover todos VST3
            case 162: removeAllAudioUnit(); break;                      // Plugin -> Remover todos AudioUnit
            case 163: removeSelectedPlugin(); break;                    // Plugin -> Remover plugin selecionado
            case 164: showPluginFolder(); break;                        // Plugin -> Mostrar pasta do plugin
            case 165: scanForNewPlugins(); break;                       // Plugin -> Buscar novos plugins
            case 166: showPluginListDialog(); break;                    // Plugin -> Lista de plugins
            case 110: if (canUndo()) undo(); break;   // desfazer (até 20)
            case 111: if (canRedo()) redo(); break;   // refazer
            case 112: arrange.cutSelectedClips(); break;          // Editar -> Recortar
            case 113: arrange.copySelectedClips(); break;         // Editar -> Copiar
            case 114: arrange.pasteClipsAtPlayhead(); break;      // Editar -> Colar
            case 115: arrange.splitSelectedAtPlayhead(); break;   // Editar -> Dividir
            case 116: arrange.deleteSelected(); break;            // Editar -> Apagar seleção
            case 117: arrange.duplicateSelected(); break;         // Editar -> Duplicar
            case 118: arrange.askAddNovaTracks(); break;          // Editar -> Nova faixa
            case 119: showProjectInfoDialog(); break;             // Editar -> Informações do projeto
            case 120: /* Nova Track */ arrange.askAddNovaTracks(); break;
            case 121: arrange.duplicateSelectedTracks(); break;   // duplica selecionadas
            case 122: arrange.deleteSelectedTracks(); break;      // apaga selecionadas
            case 123: /* Congelar */ break;
            case 124: exportMidiSendMessages(); break;             // exporta mensagens MIDI de envio
            case 125: importMidiSendMessages(); break;             // importa mensagens MIDI de envio
            default: break;
        }
    }

    // ==================== Plugin Menu Actions ====================
    void clearPluginList()
    {
        knownPlugins.clear();
        if (auto xml = knownPlugins.createXml())
            xml->writeTo (appDataDir().getChildFile ("plugins.xml"));
        status.setText (TRANS ("Lista de plugins limpa."), dontSendNotification);
    }

    void removeAllVst3()
    {
        const auto types = knownPlugins.getTypes();
        const int typeCount = static_cast<int> (types.size());
        for (int i = typeCount - 1; i >= 0; --i)
        {
            #pragma clang diagnostic push
            #pragma clang diagnostic ignored "-Wshorten-64-to-32"
            const auto& desc = types[(size_t) i];
            #pragma clang diagnostic pop
            if (desc.pluginFormatName == "VST3")
                knownPlugins.removeType (desc);
        }
        if (auto xml = knownPlugins.createXml())
            xml->writeTo (appDataDir().getChildFile ("plugins.xml"));
        status.setText (TRANS ("Todos os plugins VST3 removidos."), dontSendNotification);
    }

    void removeAllAudioUnit()
    {
        const auto types = knownPlugins.getTypes();
        const int typeCount = static_cast<int> (types.size());
        for (int i = typeCount - 1; i >= 0; --i)
        {
            #pragma clang diagnostic push
            #pragma clang diagnostic ignored "-Wshorten-64-to-32"
            const auto& desc = types[(size_t) i];
            #pragma clang diagnostic pop
            if (desc.pluginFormatName == "AudioUnit" || desc.pluginFormatName == "AU")
                knownPlugins.removeType (desc);
        }
        if (auto xml = knownPlugins.createXml())
            xml->writeTo (appDataDir().getChildFile ("plugins.xml"));
        status.setText (TRANS ("Todos os plugins AudioUnit removidos."), dontSendNotification);
    }

    void removeSelectedPlugin()
    {
        const auto types = knownPlugins.getTypes();
        if (types.isEmpty())
        {
            status.setText (TRANS ("Nenhum plugin conhecido para remover."), dontSendNotification);
            return;
        }

        juce::PopupMenu menu;
        for (int i = 0; i < types.size(); ++i)
            menu.addItem (i + 1, types[i].name + "  (" + types[i].pluginFormatName + ")");

        juce::Component::SafePointer<MainComponent> safe (this);
        juce::PopupMenu::dismissAllActiveMenus();
        menu.showMenuAsync (juce::PopupMenu::Options(),
                            [safe, types] (int result)
                            {
                                if (safe != nullptr && result > 0)
                                {
                                    const int idx = result - 1;
                                    if (juce::isPositiveAndBelow (idx, types.size()))
                                    {
                                        safe->knownPlugins.removeType (types[idx]);
                                        if (auto xml = safe->knownPlugins.createXml())
                                            xml->writeTo (appDataDir().getChildFile ("plugins.xml"));
                                        safe->status.setText (TRANS ("Plugin removido: ") + types[idx].name,
                                                            dontSendNotification);
                                    }
                                }
                            });
    }

    void showPluginFolder()
    {
        const auto types = knownPlugins.getTypes();
        if (types.isEmpty())
        {
            status.setText (TRANS ("Nenhum plugin conhecido."), dontSendNotification);
            return;
        }

        juce::PopupMenu menu;
        for (int i = 0; i < types.size(); ++i)
            menu.addItem (i + 1, types[i].name + "  (" + types[i].pluginFormatName + ")");

        juce::Component::SafePointer<MainComponent> safe (this);
        juce::PopupMenu::dismissAllActiveMenus();
        menu.showMenuAsync (juce::PopupMenu::Options(),
                            [safe, types] (int result)
                            {
                                if (safe != nullptr && result > 0)
                                {
                                    const int idx = result - 1;
                                    if (juce::isPositiveAndBelow (idx, types.size()))
                                    {
                                        const auto& desc = types[idx];
                                        juce::File f (desc.fileOrIdentifier);
                                        if (f.existsAsFile())
                                            f.revealToUser();
                                        else if (f.getParentDirectory().exists())
                                            f.getParentDirectory().revealToUser();
                                        else
                                            safe->status.setText (TRANS ("Arquivo do plugin não encontrado: ") + desc.fileOrIdentifier,
                                                                dontSendNotification);
                                    }
                                }
                            });
    }

    void scanForNewPlugins()
    {
        status.setText (TRANS ("Escaneando plugins... aguarde."), dontSendNotification);

        juce::OwnedArray<juce::AudioPluginFormat> formatsToScan;
       #if JUCE_PLUGINHOST_VST3
        if (settings.useVst3)
            formatsToScan.add (new VST3PluginFormat());
       #endif
       #if JUCE_PLUGINHOST_AU && JUCE_MAC
        if (settings.useAu)
            formatsToScan.add (new AudioUnitPluginFormat());
       #endif

        if (formatsToScan.isEmpty())
        {
            status.setText (TRANS ("Nenhum formato de plugin habilitado nas configurações."), dontSendNotification);
            return;
        }

        // Os formatos vivem além deste método: a thread do scan usa a mesma lista
        // (ponteiros crus para um OwnedArray local ficariam pendurados).
        auto sharedFormats = std::make_shared<juce::OwnedArray<juce::AudioPluginFormat>>();
        for (auto* f : formatsToScan)
            sharedFormats->add (f);
        formatsToScan.clear (false);   // posse transferida para sharedFormats

        // Escanear cada formato em sequência
        juce::Thread::launch ([this, sharedFormats] () mutable
        {
            int totalCount = 0;
            juce::String failed;

            for (auto* fmt : *sharedFormats)
            {
                juce::FileSearchPath searchPaths (fmt->getDefaultLocationsToSearch());
                juce::File deadMansPedal (appDataDir().getChildFile ("deadmanspedal_" + fmt->getName() + ".txt"));

                juce::PluginDirectoryScanner scanner (knownPlugins, *fmt, searchPaths, true, deadMansPedal);

                int count = 0;
                juce::String fmtFailed;
                while (scanner.scanNextFile (true, fmtFailed))
                    ++count;

                totalCount += count;
                if (fmtFailed.isNotEmpty())
                {
                    if (failed.isNotEmpty()) failed << ", ";
                    failed << fmt->getName() << ": " << fmtFailed;
                }
            }

            juce::MessageManager::callAsync ([this, totalCount, failed] ()
            {
                if (auto xml = knownPlugins.createXml())
                    xml->writeTo (appDataDir().getChildFile ("plugins.xml"));

                if (failed.isNotEmpty())
                    status.setText (TRANS ("Escaneamento concluído. ") + String (totalCount) + " " + TRANS ("novos plugins. Falhas: ") + failed,
                                    dontSendNotification);
                else
                    status.setText (TRANS ("Escaneamento concluído. ") + String (totalCount) + " " + TRANS ("novos plugins encontrados."),
                                    dontSendNotification);

                // A KnownPluginList é ChangeBroadcaster; o PluginListComponent atualiza sozinho
            });
        });
    }

    // ==================== Plugin List Dialog ====================
    void showPluginListDialog()
    {
        const auto types = knownPlugins.getTypes();
        if (types.isEmpty())
        {
            status.setText (TRANS ("Nenhum plugin conhecido."), dontSendNotification);
            return;
        }

        // Agrupar por fabricante
        std::map<juce::String, std::vector<int>> byMaker;
        for (int i = 0; i < types.size(); ++i)
        {
            const auto& desc = types[i];
            juce::String maker = desc.manufacturerName.trim();
            if (maker.isEmpty()) maker = TRANS ("(Desconhecido)");
            byMaker[maker].push_back (i);
        }

        // Criar tree/estrutura para o diálogo
        juce::DialogWindow::LaunchOptions opts;
        opts.dialogTitle = TRANS ("Lista de Plugins Conhecidos");
        opts.content = juce::OptionalScopedPointer<juce::Component> (
            new PluginListDialogComponent (types, byMaker, [this] (const juce::String& name)
            {
                status.setText (TRANS ("Plugin selecionado: ") + name, dontSendNotification);
            },
            &favouritePlugins,
            [this] { saveFavouritePlugins(); }), true);
        opts.escapeKeyTriggersCloseButton = true;
        opts.useNativeTitleBar = true;
        opts.resizable = true;
       #if JUCE_MODAL_LOOPS_PERMITTED
        opts.runModal();
       #else
        opts.launchAsync();
       #endif
    }

    // Metadados do projeto (título/artista/gênero/comentário) salvos no .mr18.
    void showProjectInfoDialog()
    {
        auto* aw = new juce::AlertWindow (juce::String::fromUTF8 ("Informações do projeto"),
                                          juce::String::fromUTF8 ("Metadados gravados no arquivo .mr18."),
                                          juce::AlertWindow::InfoIcon);
        aw->addTextEditor ("name", projectData.name, juce::String::fromUTF8 ("Título"));
        aw->addTextEditor ("artist", projectData.artist, juce::String::fromUTF8 ("Artista/Autor"));
        aw->addTextEditor ("genre", projectData.genre, juce::String::fromUTF8 ("Gênero"));
        aw->addTextEditor ("comment", projectData.comment, juce::String::fromUTF8 ("Comentário"));
        aw->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        aw->addButton (juce::String::fromUTF8 ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));

        juce::Component::SafePointer<MainComponent> safe (this);

        aw->enterModalState (true,
            juce::ModalCallbackFunction::create ([safe, aw] (int result)
            {
                if (result == 1 && safe != nullptr)
                {
                    safe->projectData.name = aw->getTextEditorContents ("name").trim();
                    if (safe->projectData.name.isEmpty())
                        safe->projectData.name = "Projeto";
                    safe->projectData.artist = aw->getTextEditorContents ("artist").trim();
                    safe->projectData.genre = aw->getTextEditorContents ("genre").trim();
                    safe->projectData.comment = aw->getTextEditorContents ("comment").trim();
                    safe->projectDirty = true;
                    safe->status.setText (juce::String::fromUTF8 ("Informações do projeto atualizadas."),
                                          juce::dontSendNotification);
                }
                delete aw;
            }),
            false);
    }

    // Mensagens MIDI de envio: exporta/importa por nome de faixa num arquivo
    // `.mr18midi` (XML), independente do projeto. Import acrescenta mensagens
    // às faixas de mesmo nome (sem duplicar em outra faixa).
    void exportMidiSendMessages()
    {
        auto root = std::make_shared<juce::XmlElement> ("mr18MidiSend");
        root->setAttribute ("version", 1);

        int total = 0;

        for (const auto& t : session.trackDefs)
        {
            if (t.midiSendMessages.empty())
                continue;

            auto* tx = root->createNewChildElement ("track");
            tx->setAttribute ("name", t.name);

            for (const auto& m : t.midiSendMessages)
            {
                auto* sx = tx->createNewChildElement ("midiSend");
                sx->setAttribute ("time", m.timeSec);
                sx->setAttribute ("type", m.type);
                sx->setAttribute ("channel", m.channel);
                sx->setAttribute ("data1", m.data1);
                sx->setAttribute ("data2", m.data2);
                sx->setAttribute ("length", m.lengthSec);
                if (! m.sysEx.empty())
                    sx->setAttribute ("sysEx", Project::midiBytesToHex (m.sysEx));
                ++total;
            }
        }

        if (total <= 0)
        {
            status.setText (juce::String::fromUTF8 ("Nenhuma mensagem MIDI de envio para exportar."),
                            dontSendNotification);
            return;
        }

        chooser = std::make_unique<juce::FileChooser> (
            juce::String::fromUTF8 ("Exportar mensagens MIDI de envio"),
            currentProjectDir.isDirectory() ? currentProjectDir : juce::File (settings.recordingsFolder),
            "*.mr18midi");

        chooser->launchAsync (juce::FileBrowserComponent::saveMode
                                  | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this, root] (const juce::FileChooser& fc)
                              {
                                  juce::File dest = fc.getResult();
                                  if (dest == juce::File()) return;
                                  if (! dest.hasFileExtension ("mr18midi"))
                                      dest = dest.withFileExtension ("mr18midi");

                                  if (root->writeTo (dest))
                                      status.setText (juce::String::fromUTF8 ("Mensagens MIDI exportadas: ")
                                                          + dest.getFileName(),
                                                      dontSendNotification);
                                  else
                                      status.setText (juce::String::fromUTF8 ("Falha ao exportar mensagens MIDI."),
                                                      dontSendNotification);
                              });
    }

    void importMidiSendMessages()
    {
        chooser = std::make_unique<juce::FileChooser> (
            juce::String::fromUTF8 ("Importar mensagens MIDI de envio"),
            currentProjectDir.isDirectory() ? currentProjectDir : juce::File (settings.recordingsFolder),
            "*.mr18midi;*.xml");

        chooser->launchAsync (juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
                              {
                                  const juce::File src = fc.getResult();
                                  if (src == juce::File()) return;

                                  auto xml = juce::parseXML (src);

                                  if (xml == nullptr || xml->getTagName() != "mr18MidiSend")
                                  {
                                      juce::AlertWindow::showMessageBoxAsync (
                                          juce::AlertWindow::WarningIcon,
                                          juce::String::fromUTF8 ("Importar mensagens MIDI"),
                                          juce::String::fromUTF8 ("Arquivo de mensagens MIDI inválido."));
                                      return;
                                  }

                                  int applied = 0, skipped = 0;

                                  for (auto* tx : xml->getChildWithTagNameIterator ("track"))
                                  {
                                      const auto name = tx->getStringAttribute ("name");
                                      int idx = -1;

                                      for (size_t i = 0; i < session.trackDefs.size(); ++i)
                                          if (session.trackDefs[i].name.equalsIgnoreCase (name))
                                          {
                                              idx = (int) i;
                                              break;
                                          }

                                      if (idx < 0)
                                      {
                                          ++skipped;
                                          continue;
                                      }

                                      auto& list = session.trackDefs[(size_t) idx].midiSendMessages;

                                      for (auto* sx : tx->getChildWithTagNameIterator ("midiSend"))
                                      {
                                          Project::MidiEvent m;
                                          m.timeSec = sx->getDoubleAttribute ("time");
                                          m.type = juce::jlimit (0, 7, sx->getIntAttribute ("type"));
                                          m.channel = juce::jlimit (1, 16, sx->getIntAttribute ("channel", 1));
                                          m.data1 = sx->getIntAttribute ("data1");
                                          m.data2 = sx->getIntAttribute ("data2");
                                          m.lengthSec = sx->getDoubleAttribute ("length");
                                          const auto sysEx = sx->getStringAttribute ("sysEx");
                                          if (sysEx.isNotEmpty())
                                              m.sysEx = Project::midiHexToBytes (sysEx);
                                          list.push_back (m);
                                          ++applied;
                                      }

                                      std::stable_sort (list.begin(), list.end(),
                                                        [] (const Project::MidiEvent& a, const Project::MidiEvent& b)
                                                        { return a.timeSec < b.timeSec; });
                                  }

                                  if (applied > 0)
                                  {
                                      projectDirty = true;
                                      session.sendChangeMessage();
                                      arrange.repaint();
                                  }

                                  juce::String msg;
                                  msg << juce::String::fromUTF8 ("Mensagens importadas: ") << applied;

                                  if (skipped > 0)
                                      msg << juce::String::fromUTF8 ("; faixas não encontradas: ") << skipped;

                                  status.setText (msg, dontSendNotification);
                              });
    }

    void iniciarNovoProjeto()
    {
        resetUndoHistory();   // novo projeto: sem histórico do anterior
        currentProjectFile = juce::File();    // senão Cmd+S/autosave sobrescrevem o projeto anterior
        currentProjectDir = juce::File();
        projectDirty = false;
        remoteCheckedRegions.clear();
        lastTrackStateSignature = {};
        projectData = Project::Data();
        projectData.tracks.clear(); projectData.clips.clear();
        session.trackDefs.clear();

        // Novo projeto começa só com a pista CLICK; nada além da faixa extra
        // de clique interno. Entrada OFF; saída = metrônomo; gravação/arm off.
        Session::TrackDef clickTrack;
        clickTrack.name = "CLICK";
        clickTrack.inputChannel = Session::TrackDef::kInputOff;
        clickTrack.outputChannel = settings.metronomeOutputChannel;
        clickTrack.isMetronome = true;
        clickTrack.inputMetronome = false;
        clickTrack.armed = false;
        clickTrack.muted = false;
        session.trackDefs.push_back (clickTrack);

        syncProjectFromTrackDefs();
        arrange.setProject (projectData);
        player.loadProject (projectData);
        loadScenesForCurrentProject();   // sem pasta de projeto: cenas globais (ou vazias)
        session.sendChangeMessage();
    }

    MixerPanel mixer { session, osc, player };
    MixerWebPanel mixerWeb { session, osc };
    ChannelPanel channel { session, osc };
    std::unique_ptr<PluginsPanel> plugins;
    std::unique_ptr<SettingsPanel> settingsPanel;
    juce::Component::SafePointer<juce::DialogWindow> settingsDialog;   // popup de Configurações (null = fechado)
    bool settingsDialogOpen = false;
    UpdateChecker updateChecker;              // verifica/baixa/instala atualizações
    juce::Component::SafePointer<UpdateDialogComponent> updateDialog;   // janela de atualização aberta
    bool updateCheckInFlight = false;         // verificação ou download em andamento
    bool silentUpdateCheck = false;           // verificação automática (sem aviso se nada mudou)
    std::vector<juce::Component::SafePointer<juce::DialogWindow>> extraDialogs;   // diálogos avulsos (fechados no destrutor)
    bool firewallPromptInFlight = false;   // prompt de admin do firewall em andamento (thread separada)
    bool pluginScanOfferInFlight = false;  // oferta de scan após falha de plugin já aberta
    std::unique_ptr<FileChooser> chooser;

    // Fonte maior para os ícones do transporte.
    struct IconFont : juce::LookAndFeel_V4
    {
        juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override
        {
            return juce::Font (juce::jmin (28.0f, (float) buttonHeight * 0.72f));
        }
    };

    // Rec 2x maior.
    struct RecIconFont : IconFont
    {
        juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override
        {
            return juce::Font (juce::jmin (56.0f, (float) buttonHeight * 1.4f));
        }
    };

    // Play/pausa desenhados com a MESMA proporção: triângulo e quadrado.
    struct PlayIconFont : IconFont
    {
        bool playing = false;

        void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool) override
        {
            auto r = b.getLocalBounds().toFloat();
            const float H = juce::jmin (r.getWidth(), r.getHeight()) * 0.5f;
            const float cx = r.getCentreX();
            const float cy = r.getCentreY();

            g.setColour (b.findColour (juce::TextButton::textColourOffId));

            if (playing)
            {
                // Quadrado com área visual equivalente ao play.
                const float side = H * 0.9f;
                g.fillRect (cx - side * 0.5f, cy - side * 0.5f, side, side);
            }
            else
            {
                juce::Path p;
                p.addTriangle (cx - H * 0.35f, cy - H * 0.5f,
                               cx - H * 0.35f, cy + H * 0.5f,
                               cx + H * 0.50f, cy);
                g.fillPath (p);
            }
        }
    };

    // Parar: duas barras verticais paralelas desenhadas (o glifo Z parecia "ZZ").
    struct StopIconFont : IconFont
    {
        void drawButtonText (juce::Graphics& g, juce::TextButton& b,
                             bool, bool) override
        {
            auto r = b.getLocalBounds().toFloat();
            const float barW = juce::jmax (3.0f, r.getWidth() * 0.09f);
            const float barH = r.getHeight() * 0.52f;
            const float gap = barW * 0.9f;
            const float cx = r.getCentreX();
            const float cy = r.getCentreY();

            g.setColour (b.findColour (juce::TextButton::textColourOffId));
            g.fillRect (cx - gap * 0.5f - barW, cy - barH * 0.5f, barW, barH);
            g.fillRect (cx + gap * 0.5f,        cy - barH * 0.5f, barW, barH);
        }
    };

    IconFont iconFont;
    RecIconFont recIconFont;
    StopIconFont stopIconFont;
    PlayIconFont playIconFont;

    TextButton recordButton { juce::String::fromUTF8 ("●") },
               playButton { juce::String::fromUTF8 ("▶") },
               stopButton { juce::String::fromUTF8 ("❚❚") },
               startButton { TRANS ("Início") },
               folderButton { TRANS ("Pasta de gravação...") },
               openProjectButton { TRANS ("Abrir projeto...") },
               saveProjectButton { TRANS ("Salvar projeto...") };
    TextButton tabRec { TRANS ("Gravação") }, tabMixer { TRANS ("Mixer") }, tabSet { TRANS ("Configurações") };
    Slider posSlider;
    TextButton pluginsCloseButton { juce::String::fromUTF8 ("x") };   // macOS close style
    ToggleButton processPluginsToggle { TRANS ("Processar plugins ao tocar gravação") };
    ToggleButton clickToggle { TRANS ("Metrônomo") };
    ToggleButton gridSnapToggle { "GRID" };
    TextButton modoShowButton { TRANS ("Modo Show") };
    
    // Controles do metrônomo
    
    
    // Metrônomo UI

    // 4 grupos de mute NATIVOS (X Air /config/mute/1..4)
    std::array<std::unique_ptr<MuteGroupButton>, kNumMuteGroups> muteGroupButtons {
        std::make_unique<MuteGroupButton> (0, "M1"),
        std::make_unique<MuteGroupButton> (1, "M2"),
        std::make_unique<MuteGroupButton> (2, "M3"),
        std::make_unique<MuteGroupButton> (3, "M4") };
    std::array<std::array<bool, kNumChannels>, kNumMuteGroups> muteGroupMembers {};
    std::array<bool, kNumMuteGroups> muteGroupActive {};
    std::unique_ptr<MuteGroupEditor> muteGroupEditor;
    Label status, cpuMemLabel, timeLabel, alertBanner, transportInfoLabel;
    LatencyBar latencyBar;   // Modo Latência / IEM (rodapé, visível em Gravação e Mixer)
    int xrunBaseline = 0;    // contagem do driver no último play/Zerar
    StatusChipComponent usbChip, netChip;
    std::vector<ConsoleDiscovery::Found> discoveredConsoles;   // varredura atual (≥2 = menu)
    bool consoleChooserOpen = false;                           // seletor já aberto?
    MarqueeRegionNameComponent regionNameLabel;   // região rolante, nome grande
    juce::Label projectNameLabel;                   // projeto, linha 4, fonte 24

    String alertText, lastChainSignature, lastTrackStateSignature;
    uint32 alertClearAt = 0, usbPendingSince = 0, simulatedLossUntil = 0;
    bool everLostUsb = false, lastConnected = false;
    int currentTab = 0, tick = 0, lastSelected = 0;
    juce::Rectangle<int> pendingWindowBounds;   // capturado em moved()/resized(); salvo ao sair

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

//==============================================================================
class MR18DawApplication : public JUCEApplication
{
public:
    const String getApplicationName() override       { return "MR18 DAW"; }
    const String getApplicationVersion() override    { return MR18_VERSION; }
    bool moreThanOneInstanceAllowed() override       { return false; }

    void initialise (const String&) override
    {
        // Mac native theme: segue dark/light do sistema
        const bool dark = juce::Desktop::getInstance().isDarkModeActive();
        macLookAndFeel.setColourScheme (dark ? juce::LookAndFeel_V4::getDarkColourScheme()
                                             : juce::LookAndFeel_V4::getLightColourScheme());
        juce::LookAndFeel::setDefaultLookAndFeel (&macLookAndFeel);   // padrão Mac

        // Paleta de estúdio compartilhada (Configurações, popup de plugins, combos...).
        {
            auto& laf = macLookAndFeel;

            laf.setColour (juce::PopupMenu::backgroundColourId,          MixerTheme::panel);
            laf.setColour (juce::PopupMenu::textColourId,                MixerTheme::textPrimary);
            laf.setColour (juce::PopupMenu::headerTextColourId,          MixerTheme::textSecondary);
            laf.setColour (juce::PopupMenu::highlightedBackgroundColourId, MixerTheme::interactive);
            laf.setColour (juce::PopupMenu::highlightedTextColourId,     MixerTheme::focus);

            laf.setColour (juce::ComboBox::backgroundColourId,           MixerTheme::surface);
            laf.setColour (juce::ComboBox::textColourId,                 MixerTheme::textPrimary);
            laf.setColour (juce::ComboBox::outlineColourId,              MixerTheme::border);
            laf.setColour (juce::ComboBox::focusedOutlineColourId,       MixerTheme::focus);
            laf.setColour (juce::ComboBox::arrowColourId,                MixerTheme::textSecondary);

            laf.setColour (juce::TextEditor::backgroundColourId,         MixerTheme::surface);
            laf.setColour (juce::TextEditor::textColourId,               MixerTheme::textPrimary);
            laf.setColour (juce::TextEditor::outlineColourId,            MixerTheme::border);
            laf.setColour (juce::TextEditor::focusedOutlineColourId,     MixerTheme::focus);
            laf.setColour (juce::TextEditor::highlightColourId,          MixerTheme::focus.withAlpha (0.35f));
            laf.setColour (juce::TextEditor::highlightedTextColourId,    MixerTheme::bg);

            laf.setColour (juce::ToggleButton::textColourId,             MixerTheme::textPrimary);
            laf.setColour (juce::ToggleButton::tickColourId,             MixerTheme::focus);
            laf.setColour (juce::ToggleButton::tickDisabledColourId,     MixerTheme::textTertiary);

            laf.setColour (juce::TextButton::buttonColourId,             MixerTheme::surface);
            laf.setColour (juce::TextButton::buttonOnColourId,           MixerTheme::interactive);
            laf.setColour (juce::TextButton::textColourOffId,            MixerTheme::textPrimary);
            laf.setColour (juce::TextButton::textColourOnId,             MixerTheme::focus);

            laf.setColour (juce::Label::textColourId,                    MixerTheme::textPrimary);
            laf.setColour (juce::AlertWindow::backgroundColourId,        MixerTheme::panel);
            laf.setColour (juce::AlertWindow::textColourId,              MixerTheme::textPrimary);
            laf.setColour (juce::AlertWindow::outlineColourId,           MixerTheme::border);
            laf.setColour (juce::ResizableWindow::backgroundColourId,    MixerTheme::bg);
            laf.setColour (juce::ListBox::backgroundColourId,            MixerTheme::well);
            laf.setColour (juce::ListBox::textColourId,                  MixerTheme::textPrimary);
            laf.setColour (juce::ScrollBar::thumbColourId,               MixerTheme::focus);
            laf.setColour (juce::ScrollBar::trackColourId,               MixerTheme::panel);
            laf.setColour (juce::ScrollBar::backgroundColourId,          MixerTheme::panel);
            laf.setColour (juce::Slider::thumbColourId,                  MixerTheme::focus);
            laf.setColour (juce::Slider::trackColourId,                  MixerTheme::border);
            laf.setColour (juce::Slider::backgroundColourId,             MixerTheme::well);
            laf.setColour (juce::Slider::textBoxTextColourId,            MixerTheme::textPrimary);
            laf.setColour (juce::Slider::textBoxOutlineColourId,         MixerTheme::border);
            laf.setColour (juce::Slider::textBoxBackgroundColourId,      MixerTheme::well);
        }

        auto args = getCommandLineParameterArray();

        // Conversão em lote p/ testes: --convert origem.rpp destino.mr18 [copiar]
        if (args.size() >= 3 && args[0] == "--convert")
        {
            const bool copyAudio = args.size() >= 4
                                   && (args[3].equalsIgnoreCase ("copiar")
                                       || args[3].equalsIgnoreCase ("copy")
                                       || args[3] == "1");

            const auto s = RppConverter::convert (File (args[1]), File (args[2]), copyAudio);

            std::cout << "CONVERT " << (s.ok ? "ok" : "erro") << "\n"
                      << "  destino=" << s.destPath << "\n"
                      << "  faixas=" << s.tracks << " clipes=" << s.clips
                      << " regioes=" << s.regions << " marcadores=" << s.markers
                      << " audio=" << s.copiedAudio << " ausentes=" << s.missingMedia
                      << (s.error.isNotEmpty() ? ("\n  erro=" + s.error) : String()) << std::endl;

            quit();
            return;
        }

        // Exportação em lote p/ testes: --export-rpp origem.mr18 destino.rpp [copiar]
        if (args.size() >= 3 && args[0] == "--export-rpp")
        {
            const bool copyAudio = args.size() >= 4
                                   && (args[3].equalsIgnoreCase ("copiar")
                                       || args[3].equalsIgnoreCase ("copy")
                                       || args[3] == "1");

            Project::Data d;

            if (! Project::load (d, File (args[1])))
            {
                std::cout << "EXPORT erro=origem nao carregou" << std::endl;
                quit();
                return;
            }

            const auto s = RppExport::exportProject (d, File (args[2]), copyAudio);

            std::cout << "EXPORT " << (s.ok ? "ok" : "erro") << "\n"
                      << "  destino=" << s.destPath << "\n"
                      << "  faixas=" << s.tracks << " clipes=" << s.clips
                      << " regioes=" << s.regions << " marcadores=" << s.markers
                      << " audio=" << s.copiedAudio << " ausentes=" << s.missingMedia
                      << (s.error.isNotEmpty() ? ("\n  erro=" + s.error) : String()) << std::endl;

            quit();
            return;
        }

        // Stems alinhados em lote p/ testes: --stems origem.mr18 pastaDestino [regioes [id...]]
        if (args.size() >= 3 && args[0] == "--stems")
        {
            Project::Data d;

            if (! Project::load (d, File (args[1])))
            {
                std::cout << "STEMS erro=origem nao carregou" << std::endl;
                quit();
                return;
            }

            const auto scope = (args.size() >= 4 && (args[3].equalsIgnoreCase ("regioes")
                                                       || args[3].equalsIgnoreCase ("regions")
                                                       || args[3] == "1"))
                                   ? StemExport::Scope::PerRegion
                                   : StemExport::Scope::FullProject;

            std::vector<int> regionIds;

            if (scope == StemExport::Scope::PerRegion)
                for (int i = 4; i < args.size(); ++i)
                    regionIds.push_back (args[i].getIntValue());

            const auto s = StemExport::exportStems (d, File (args[2]), nullptr, scope, regionIds);

            std::cout << "STEMS " << (s.ok ? "ok" : "erro") << "\n"
                      << "  pasta=" << s.destFolder << "\n"
                      << "  arquivos=" << s.written << "/" << s.tracks
                      << " regioes=" << s.regions
                      << " amostras=" << s.totalSamples
                      << " ausentes=" << s.missingClips
                      << (s.error.isNotEmpty() ? ("\n  erro=" + s.error) : String()) << std::endl;

            quit();
            return;
        }

        if (args.size() >= 2 && args[0] == "--audiotest")
        {
            File f (args[1]);
            auto real = ReaperImport::resolveProjectFile (f);
            auto d = ReaperImport::parse (real);

            AudioFormatManager fm;
            fm.registerBasicFormats();
           #if JUCE_MAC
            fm.registerFormat (new CoreAudioFormat(), true);
           #endif

            TimelineSource src (d, fm);
            const double sr = 48000.0;
            const int bs = 512;
            src.prepareToPlay (bs, sr);

            double start = 0.0;
            bool found = false;

            for (auto& c : d.clips)
                if (! c.isClick && ! c.isMidi && ! c.missing && c.file.isNotEmpty())
                {
                    start = c.positionSec + 0.5;
                    found = true;
                    break;
                }

            if (args.size() >= 3)
                start = args[2].getDoubleValue();
            else if (! found)
                start = 0.0;

            src.setNextReadPosition ((int64) (start * sr));

            AudioBuffer<float> buf (kNumChannels, bs);
            float peak = 0.0f;
            double sum = 0.0;
            int64 n = 0;
            const int blocks = (int) (2.0 * sr / bs);

            for (int b = 0; b < blocks; ++b)
            {
                buf.clear();
                AudioSourceChannelInfo info (&buf, 0, bs);
                src.getNextAudioBlock (info);

                for (int ch = 0; ch < buf.getNumChannels(); ++ch)
                {
                    auto* p = buf.getReadPointer (ch);

                    for (int i = 0; i < bs; ++i)
                    {
                        const float v = p[i];
                        peak = juce::jmax (peak, std::abs (v));
                        sum += (double) v * v;
                        ++n;
                    }
                }
            }

            std::cout << "AUDIOTEST " << real.getFileName() << "\n"
                      << "  clipes=" << d.clips.size() << " inicio=" << start
                      << "s peak=" << peak
                      << " rms=" << (n > 0 ? std::sqrt (sum / (double) n) : 0.0)
                      << "\n";

            quit();
            return;
        }

        if (args.size() >= 2 && args[0] == "--roundtrip")
        {
            File f (args[1]);
            auto real = ReaperImport::resolveProjectFile (f);
            auto d = ReaperImport::parse (real);
            auto out = real.getParentDirectory().getChildFile ("__mr18_roundtrip.mr18");

            const bool saved = Project::save (d, out);
            Project::Data back;

            const bool loaded = Project::load (back, out);

            std::cout << "ROUNDTRIP " << real.getFullPathName() << "\n"
                      << "  salvo=" << (saved ? "sim" : "nao")
                      << " carregado=" << (loaded ? "sim" : "nao") << "\n"
                      << "  antes: faixas=" << d.tracks.size() << " clipes=" << d.clips.size()
                      << " ausentes=" << d.missingMediaCount() << "\n"
                      << "  depois: faixas=" << back.tracks.size() << " clipes=" << back.clips.size()
                      << " ausentes=" << back.missingMediaCount()
                      << " duracao=" << back.lengthSeconds() << "\n";

            if (auto xml = parseXML (out))
            {
                for (auto* c : xml->getChildWithTagNameIterator ("clip"))
                {
                    const String fileAttr = c->getStringAttribute ("file");

                    if (fileAttr.isNotEmpty())
                    {
                        std::cout << "  1o caminho salvo: " << fileAttr << "\n";
                        break;
                    }
                }
            }

            out.deleteFile();
            quit();
            return;
        }

        // Modo de diagnóstico: `MR18 DAW --parse arquivo.rpp [...]`
        // Imprime o que o importador leu e encerra, sem abrir a interface.
        if (args.size() >= 2 && args[0] == "--parse")
        {
            for (int i = 1; i < args.size(); ++i)
            {
                File f (args[i]);
                auto resolved = ReaperImport::resolveProjectFile (f);
                auto d = ReaperImport::parse (f);

                std::cout << "ARQUIVO: " << f.getFullPathName() << "\n";
                std::cout << "  existe=" << (f.existsAsFile() ? "sim" : "nao")
                          << " alias->" << resolved.getFullPathName() << "\n";
                std::cout << "  nome=" << d.name << " faixas=" << d.tracks.size()
                          << " clipes=" << d.clips.size()
                          << " regioes=" << d.regions.size()
                          << " marcadores=" << d.markers.size()
                          << " tempo=" << d.tempoMap.size()
                          << " setlist=" << d.setlist.size()
                          << " bpm=" << d.bpm
                          << " sr=" << d.sampleRate
                          << " duracao=" << d.lengthSeconds()
                          << " ausentes=" << d.missingMediaCount() << "\n";

                for (size_t t = 0; t < d.tracks.size(); ++t)
                {
                    auto& tr = d.tracks[t];
                    int clips = 0;

                    for (auto& c : d.clips)
                        if (c.track == (int) t)
                            ++clips;

                    std::cout << "  [" << t + 1 << "] " << tr.name
                              << " in=" << tr.inputChannel
                              << " out=" << tr.outputChannel
                              << " vol=" << tr.volumeDb
                              << " pan=" << tr.pan
                              << " clipes=" << clips << "\n";
                }

                if (d.missingMediaCount() > 0)
                {
                    std::cout << "  MIDIAS AUSENTES:\n";

                    for (auto& c : d.clips)
                        if (! c.isClick && ! c.isMidi && c.missing)
                            std::cout << "    " << c.sourceFile << "\n";
                }

                std::cout << std::endl;
            }

            quit();
            return;
        }

        // O idioma é aplicado ao abrir o app, antes de criar a janela
        AppSettings s;
        s.load();
        applyLanguage (s.language);

        window = std::make_unique<MainWindow> (String (getApplicationName()) + "  v" + MR18_VERSION);
    }

    void shutdown() override { window = nullptr; }

    void systemRequestedQuit() override
    {
        if (window != nullptr)
        {
            if (auto* content = dynamic_cast<MainComponent*> (window->getContentComponent()))
            {
                content->requestQuit();   // pergunta salvar/não salvar/cancelar; não fecha aqui
                return;
            }
        }

        quit();
    }

    // Mac native theme: LookAndFeel_V4 + cores/fundo do tema do sistema
    // LookAndFeel do app: paleta de estúdio + fonte compacta dos menus de plugin.
    struct AppLookAndFeel : juce::LookAndFeel_V4
    {
        juce::Font getPopupMenuFont() override { return juce::Font (12.5f); }
    };

    AppLookAndFeel macLookAndFeel;

private:
    class MainWindow : public DocumentWindow
    {
    public:
        explicit MainWindow (const String& name)
            : DocumentWindow (name, Colour (0xff181c20), DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            auto* content = new MainComponent();
            setContentOwned (content, true);
            content->applyAlwaysOnTopSetting();   // "sempre por cima" lembrado das Configurações
            // MAC NATIVE top menu bar (black bar, next to apple + app + wifi) — NOT in-app menu
            setMenuBar (nullptr);                                  // remove in-app menu bar
            content->installMacMainMenu();                        // native macOS app menu
            setResizable (true, true);
            setResizeLimits (1280, 860, 2600, 1700);

            // Reabre no último layout; inválido/fora da tela = centraliza no padrão.
            if (const auto saved = content->savedWindowBounds(); ! saved.isEmpty())
                setBounds (saved);
            else
                centreWithSize (getWidth(), getHeight());

            setVisible (true);
        }

        void moved() override
        {
            rememberBounds();
            DocumentWindow::moved();
        }

        void resized() override
        {
            DocumentWindow::resized();
            rememberBounds();
        }

        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }

    private:
        void rememberBounds()
        {
            auto* mc = static_cast<MainComponent*> (getContentComponent());

            if (mc != nullptr)
                mc->rememberWindowBounds (getBounds());
        }
    };

    std::unique_ptr<MainWindow> window;
};

START_JUCE_APPLICATION (MR18DawApplication)
