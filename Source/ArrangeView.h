#pragma once

#include "Utf8Trans.h"
#include "Session.h"
#include "DryRecorder.h"
#include "MR18Osc.h"
#include "Project.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <functional>
#include <map>
#include <memory>
#include <vector>
#include <algorithm>
#include <cmath>

// Componente simples que delega pintura e mouse para lambdas.
// Visual estilo Reaper: faixas com a cor padrão recebem uma cor da paleta, por índice.
inline juce::Colour trackColourFor (juce::uint32 col, int idx)
{
    static const juce::uint32 pal[] = { 0xff4aa3d8, 0xffe0734f, 0xff5cb877, 0xffc7a43a,
                                        0xff9a6fd1, 0xffd9618f, 0xff3fb5ab, 0xff8e9aa6 };
    return col == 0xff4aa3d8u ? juce::Colour (pal[(size_t) juce::jmax (0, idx) % 8]) : juce::Colour (col);
}

class PaintCallbackComponent : public juce::Component
{
public:
    std::function<void (juce::Graphics&)> onPaint;
    std::function<void (const juce::MouseEvent&)> onMouseDown, onMouseDrag, onMouseDoubleClick, onMouseUp, onMouseMove;
    std::function<void (const juce::MouseEvent&, const juce::MouseWheelDetails&)> onMouseWheel;

    void paint (juce::Graphics& g) override { if (onPaint) onPaint (g); }
    void mouseMove (const juce::MouseEvent& e) override { if (onMouseMove) onMouseMove (e); }
    void mouseDown (const juce::MouseEvent& e) override { if (onMouseDown) onMouseDown (e); }
    void mouseDrag (const juce::MouseEvent& e) override { if (onMouseDrag) onMouseDrag (e); }
    void mouseUp (const juce::MouseEvent& e) override { if (onMouseUp) onMouseUp (e); }
    void mouseDoubleClick (const juce::MouseEvent& e) override { if (onMouseDoubleClick) onMouseDoubleClick (e); }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (onMouseWheel)
            onMouseWheel (e, w);
    }
};

// Viewport que avisa quando a área visível muda (para sincronizar a coluna
// de cabeçalhos com a rolagem vertical da timeline).
class SyncViewport : public juce::Viewport
{
public:
    std::function<void()> onScroll;

    void visibleAreaChanged (const juce::Rectangle<int>&) override
    {
        if (onScroll)
            onScroll();
    }
};

// Listener de arrastar p/ reordenar linhas (Modo Organizar da sidebar).
class RegionSidebarDragListener : public juce::MouseListener
{
public:
    std::function<void (const juce::MouseEvent&)> onDown, onDrag, onUp;

    void mouseDown (const juce::MouseEvent& e) override { if (onDown) onDown (e); }
    void mouseDrag (const juce::MouseEvent& e) override { if (onDrag) onDrag (e); }
    void mouseUp (const juce::MouseEvent& e) override { if (onUp) onUp (e); }
};

//==============================================================================
// Sidebar de regiões (aba Gravação): lista no padrão do Modo Show
// (cor · nº · nome · tempo), ordem = setlist compartilhada com o Show.
// Clique numa música posiciona o playhead; "Organizar" reordena arrastando.
class RegionSidebarComponent : public juce::Component, public juce::ListBoxModel
{
public:
    struct Row
    {
        int regionIndex = -1;   // índice em Project::Data::regions
        juce::String name;
        double startSec = 0.0, endSec = 0.0;
        juce::uint32 colour = 0;
        double averageBpm = 0.0;   // BPM médio (se fosse um só) no trecho da região

        bool operator== (const Row& o) const
        {
            return regionIndex == o.regionIndex && name == o.name
                && juce::approximatelyEqual (startSec, o.startSec)
                && juce::approximatelyEqual (endSec, o.endSec)
                && colour == o.colour
                && juce::approximatelyEqual (averageBpm, o.averageBpm);
        }
    };

    std::function<void (double)> onRegionClicked;                          // sec = início da região
    std::function<void (int)> onRegionDoubleClicked;                       // duplo clique: tocar só a região
    std::function<void (const std::vector<int>&)> onOrderChanged;          // índices em regions
    std::function<bool()> canReorder;   // false = recusa o arrasto (ex.: sequência remota)

    RegionSidebarComponent()
    {
        addAndMakeVisible (list);
        list.setModel (this);
        list.setRowHeight (kRowHeight);
        list.setWantsKeyboardFocus (false);   // não roubar Espaço/setas dos atalhos globais
        list.setFocusContainerType (juce::Component::FocusContainerType::none);
        list.addMouseListener (&dragListener, true);
        dragListener.onDown = [this] (const juce::MouseEvent& e) { organizeMouseDown (e); };
        dragListener.onDrag = [this] (const juce::MouseEvent& e) { organizeMouseDrag (e); };
        dragListener.onUp   = [this] (const juce::MouseEvent& e) { organizeMouseUp (e); };

        addAndMakeVisible (organizeButton);
        organizeButton.setButtonText (TRANS ("Organizar"));
        organizeButton.setTooltip (TRANS ("Arraste as músicas para reordenar a lista"));
        organizeButton.setClickingTogglesState (true);
        organizeButton.setWantsKeyboardFocus (false);
        organizeButton.onClick = [this] { setOrganizing (organizeButton.getToggleState()); };

        setOpaque (true);
    }

    bool setRowsIfChanged (std::vector<Row> newRows)
    {
        if (newRows == rows)
            return false;

        // Se a lista mudar no meio de um arrasto (undo, remoção de região...),
        // os índices de origem/destino ficariam apontando para outras linhas.
        dragFromRow = -1;
        dragInsertIndex = -1;

        rows = std::move (newRows);
        list.updateContent();
        list.repaint();   // conteúdo mudou sem o índice da linha mudar (nome/ordem)
        return true;
    }

    void setCurrentRegion (int regionIndex)
    {
        if (regionIndex == currentRegion)
            return;

        currentRegion = regionIndex;

        if (regionIndex >= 0)
            for (size_t i = 0; i < rows.size(); ++i)
                if (rows[(size_t) i].regionIndex == regionIndex)
                {
                    list.scrollToEnsureRowIsOnscreen ((int) i);
                    break;
                }

        list.repaint();
    }

    // ---- ListBoxModel ----
    int getNumRows() override { return (int) rows.size(); }

    static juce::String formatRowTime (double totalSec)
    {
        totalSec = juce::jmax (0.0, totalSec);
        const int secs = (int) totalSec;
        const int ms = (int) juce::roundToInt ((totalSec - (double) secs) * 1000.0);
        return juce::String (secs / 60).paddedLeft ('0', 2) + ":"
             + juce::String (secs % 60).paddedLeft ('0', 2) + "."
             + juce::String (ms).paddedLeft ('0', 3);
    }

    void paintListBoxItem (int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override
    {
        if (rowNumber < 0 || rowNumber >= (int) rows.size())
            return;

        const auto& r = rows[(size_t) rowNumber];
        const bool isCurrent = (r.regionIndex == currentRegion);

        if (isCurrent)            g.fillAll (juce::Colour (0xff1d3325));
        else if (rowIsSelected)   g.fillAll (juce::Colour (0xff2d4150));
        else g.fillAll ((rowNumber % 2 == 0) ? juce::Colour (0xff1f262b) : juce::Colour (0xff232b31));

        if (isCurrent)
        {
            g.setColour (juce::Colour (0xff35c26a));
            g.fillRect (0, 0, 6, height);
        }

        const int padL = isCurrent ? 14 : 8;
        const int numX = padL + 12;
        const int numW = 36;
        const int nameX = numX + numW + 8;
        const int timeW = 86;
        const int timeX = width - 8 - timeW;
        const int nameW = juce::jmax (10, timeX - 6 - nameX);

        g.setColour (juce::Colour (r.colour).withAlpha (0.9f));
        g.fillRoundedRectangle (juce::Rectangle<float> ((float) padL, (float) (height - 14) / 2.0f, 8.0f, 14.0f), 2.0f);

        g.setColour (isCurrent ? juce::Colour (0xff7ee2a3) : juce::Colours::white.withAlpha (0.75f));
        g.setFont (juce::Font (13.0f, juce::Font::bold));
        g.drawText (juce::String (rowNumber + 1) + ".", numX, 0, numW, height, juce::Justification::centredRight, true);

        g.setColour (isCurrent ? juce::Colour (0xff7ee2a3) : juce::Colours::white);
        const juce::Font regionFont (16.0f, isCurrent ? juce::Font::bold : juce::Font::plain);
        const juce::Font bpmFont (juce::Font::getDefaultMonospacedFontName(), 8.0f, juce::Font::italic);
        const juce::String bpmText = r.averageBpm > 0.0
                                         ? juce::String (r.averageBpm, 2) + " BPM"
                                         : juce::String();
        const int bpmW = bpmText.isNotEmpty()
                             ? (int) std::ceil (bpmFont.getStringWidth (bpmText)) + 2
                             : 0;
        const bool showBpm = bpmW > 0 && nameW > bpmW + 50;
        const int nameDrawW = showBpm ? juce::jmax (10, nameW - bpmW - 6) : nameW;

        g.setFont (regionFont);
        g.drawText ((isCurrent ? juce::String::fromUTF8 ("▶ ") : juce::String()) + r.name,
                    nameX, 0, nameDrawW, height, juce::Justification::centredLeft, true);

        if (showBpm)
        {
            g.setColour (juce::Colour (0xff7fd4e8));
            g.setFont (bpmFont);
            g.drawText (bpmText, nameX + nameW - bpmW, 0, bpmW, height,
                        juce::Justification::centredRight, true);
        }

        g.setColour (isCurrent ? juce::Colour (0xffffd27a) : juce::Colours::white.withAlpha (0.85f));
        g.setFont (juce::Font (13.0f));
        g.drawText (formatRowTime (r.endSec - r.startSec), timeX, 0, timeW, height, juce::Justification::centredRight, true);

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
        if (organizing || rowNumber < 0 || rowNumber >= (int) rows.size())
            return;

        list.selectRow (rowNumber, false, false);

        if (onRegionClicked)
            onRegionClicked (rows[(size_t) rowNumber].startSec);
    }

    void listBoxItemDoubleClicked (int rowNumber, const MouseEvent&) override
    {
        if (organizing || rowNumber < 0 || rowNumber >= (int) rows.size())
            return;

        if (onRegionDoubleClicked)
            onRegionDoubleClicked (rows[(size_t) rowNumber].regionIndex);
    }

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff232a30)); }

    void resized() override
    {
        auto r = getLocalBounds();
        auto header = r.removeFromTop (30);
        organizeButton.setBounds (header.removeFromLeft (110));
        list.setBounds (r);
    }

    // ---- Modo Organizar (arrastar; ordem persistida via onOrderChanged) ----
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

    int insertionIndexAt (const juce::MouseEvent& e)
    {
        const auto pos = e.getEventRelativeTo (&list).position;
        const int x = juce::jlimit (0, juce::jmax (0, list.getWidth() - 1), (int) pos.x);
        const int y = juce::jlimit (0, juce::jmax (0, list.getHeight() - 1), (int) pos.y);
        return list.getInsertionIndexForPosition (x, y);
    }

    void organizeMouseDown (const juce::MouseEvent& e)
    {
        // Fora do Organizar, quem trata o clique é o próprio ListBox
        // (listBoxItemClicked dispara exatamente 1x por clique).
        if (! organizing || ! e.mods.isLeftButtonDown() || rows.empty())
            return;

        // Clique na barra de rolagem não é clique numa linha.
        if (dynamic_cast<juce::ScrollBar*> (e.eventComponent) != nullptr)
            return;

        const int idx = insertionIndexAt (e);
        if (idx < 0)
            return;

        // Arrasta a linha SOB o cursor (o índice de inserção é a borda,
        // não a linha — usar ele como origem erra a linha na metade de baixo).
        const auto pos = e.getEventRelativeTo (&list).position;
        const int rowUnder = list.getRowContainingPosition ((int) pos.x, (int) pos.y);
        dragFromRow = rowUnder >= 0 ? rowUnder
                                    : juce::jlimit (0, (int) rows.size() - 1, idx);
        dragInsertIndex = idx;
        list.repaint();
    }

    void organizeMouseDrag (const juce::MouseEvent& e)
    {
        if (! organizing || dragFromRow < 0)
            return;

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
            if (idx >= 0)
                insert = idx;
        }

        dragFromRow = -1;
        dragInsertIndex = -1;

        if (! organizing || insert < 0)
        {
            list.repaint();
            return;
        }

        if (canReorder && ! canReorder())
        {
            // Main recusou (ex.: sequência remota em execução): não altera a
            // ordem local, senão a sidebar mostraria uma ordem que o projeto não tem.
            list.repaint();
            return;
        }

        // Índice de inserção (0..n) -> posição final (0..n-1).
        const int to = (insert > from) ? insert - 1 : insert;
        const int n = (int) rows.size();

        if (to < 0 || to >= n || to == from)
        {
            list.repaint();
            return;
        }

        const Row value = rows[(size_t) from];
        rows.erase (rows.begin() + from);
        rows.insert (rows.begin() + to, value);
        list.selectRow (to);
        list.scrollToEnsureRowIsOnscreen (to);
        list.updateContent();
        list.repaint();   // o ListBox não repinta linhas cujo índice não mudou

        if (onOrderChanged)
        {
            std::vector<int> order;
            order.reserve (rows.size());
            for (auto& row : rows)
                order.push_back (row.regionIndex);
            onOrderChanged (order);
        }
    }

private:
    static constexpr int kRowHeight = 30;

    juce::ListBox list;
    juce::TextButton organizeButton;
    RegionSidebarDragListener dragListener;
    std::vector<Row> rows;
    int currentRegion = -1;
    bool organizing = false;
    int dragFromRow = -1;
    int dragInsertIndex = -1;
};

//==============================================================================
// Visão de arranjo única (DAW): cabeçalhos das faixas à esquerda + timeline
// com clipes, formas de onda, regiões, marcadores, régua e playhead.
class ArrangeView : public juce::Component, private juce::ChangeListener, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    // Importação por arrastar arquivos WAV/MP3 (e formatos JUCE) para a timeline.
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

    std::function<void (double)> onSeek;
    std::function<void (const std::vector<int>&)> onRegionOrderChanged;   // sidebar: nova ordem (índices em regions) -> Main grava na setlist
    std::function<bool()> onCanReorder;   // Main diz se pode reordenar agora (sequência remota bloqueia)
    std::function<void (int)> onMetronomeInputRequested;   // IO: entrada METRÔNOMO escolhida (Main gera)
    std::function<void (const juce::File&)> onTakeLoaded;
    std::function<void()> onProjectRelinked;
    std::function<void()> onProjectChanged;   // clipes alterados (mover/duplicar)
    std::function<void()> onBeforeEdit;       // snapshot p/ desfazer antes de editar faixas
    std::function<void (int)> onMidiRouting;  // abrir saída/entrada MIDI da faixa
    // Clique direito na timeline sobre faixa MIDI: action 1=adicionar no playhead,
    // 2=editar no playhead, 3=apagar no playhead, 4=abrir editor completo.
    std::function<void (int trackIndex, double atSec, int action)> onMidiSendRequest;
    // Cenas de plugins agendadas na pista MIDI (clique direito na timeline).
    // Devolvem o nome curto da cena e se ela está capturada (não vazia).
    std::function<juce::String (int scene)> getPluginSceneLabel;
    std::function<bool (int scene)> isPluginSceneAvailable;
    std::function<void (int)> onHeaderWidthChanged;  // largura do cabeçalho -> salvar nas Configurações
    std::function<void (int)> onRegionPlayRequested;   // duplo clique na sidebar: tocar só a região
    // Drop sobre a timeline: Main abre o diálogo de importação (escolha do
    // usuário). Sem callback, vale o comportamento antigo (faixa nova por arquivo).
    std::function<void (const juce::Array<juce::File>&)> onImportRequested;
    juce::File browseStartFolder;

    static constexpr int toolbarH = 34;
    static constexpr int rulerH = 30;
    int tempoLaneH = 72;   // envelope de BPM compacto acima da track 1 (ajustável)
    int markerLaneH = 26;  // faixa compacta de marcadores/regiões ACIMA do envelope de BPM
    int tempoTop() const { return markerLaneH; }                 // y onde começa o envelope de BPM
    int tracksTop() const { return markerLaneH + tempoLaneH; }   // y onde começa a track 1
    static constexpr int minTempoLaneH = 26;
    static constexpr int maxTempoLaneH = 220;
    static constexpr int kHeaderWMax = 300;      // largura máxima do cabeçalho das faixas (padrão atual)
    int headerWidth = 300;                       // arrastável pela divisa; persistido nas Configurações
    static constexpr double kMinPixelsPerSecond = 1.5;   // zoom mínimo (critério da sidebar de regiões)
    static constexpr int kRegionSidebarW = 260;          // largura da sidebar expandida
    static constexpr int kRegionTabW = 22;               // largura da seta recolhida (borda direita)
    static constexpr int minTrackH = 24;
    static constexpr int maxTrackH = 220;   // track pode crescer p/ mostrar tudo
    static constexpr int kDefaultTrackH = 34;   // linha recolhida compacta (R/M/S/IO visíveis)
    static constexpr int kResizeMargin = 9;
    static constexpr int kClipEdgeMargin = 7;    // borda lateral p/ trim/resize
    static constexpr int kFadeCornerMargin = 14; // canto superior p/ fade-in/out   // área de atuação da divisa de resize (seta ↕), margem maior

    ArrangeView (Session& s, MR18Osc& o);
    ~ArrangeView() override;

    void setProject (const Project::Data& d);
    Project::Data& project() { return data; }
    const Project::Data& project() const { return data; }

    void setPlayhead (double sec);
    double getPlayhead() const { return playheadSec; }
    void goToStart();                     // H: volta ao início (tempo 0) + rolagem para a esquerda
    void jumpToRegionStart (int dir);     // ←/→: início da região anterior/próxima
    void minimizeAllTracks();            // F: minimiza todas as faixas
    void restoreAllTrackHeights();       // F novamente: restaura alturas anteriores
    void toggleMinimizeAllTracks();      // F alterna: minimiza <-> restaura
    void setZoom (double pps);
    double getZoom() const { return pixelsPerSecond; }   // p/ persistir nas Configurações
    std::function<void (double totalSec)> onMetronomeLengthChange;
    std::function<void()> onMetronomeBpmRequest;                // duplo clique na linha -> diálogo de BPM
    std::function<void (double timeSec)> onTempoPointRequest;   // clique longo/botão direito/duplo clique na faixa de tempo
    std::function<void (double, double, double)> onTempoRangeScale;   // trecho: início, fim, fator (×2/÷2)
    std::function<void (double, double)> onTempoRangeEdit;            // trecho: diálogo +N BPM / ×2 / ÷2
    std::function<void (const juce::String&)> onTempoSelectionStatus;  // barra de status da seleção
    std::function<void (double volumeDb)> onMetronomeVolumeChange;   // knob de volume do metrônomo
    void setMetronomeOn (bool v);
    void setGridSnap (bool v);   // grudar no grid
    void setGridSubdivisions (int sub);   // subdivisões por batida
    int  getGridSubdivisions() const { return gridSubdivisions; }
    bool isGridSnap() const { return gridSnap; }
    double snapSec (double sec) const;   // snap a marcadores do grid
    bool splitClipAt (int index, double t);   // dividir clipe no tempo t
    bool writeWavSegment (const juce::File& src, const juce::File& dst, double startSec, double lengthSec);   // grava WAV do trecho
    void splitSelectedAtPlayhead();   // tecla C: cortar tracks selecionadas no playhead
    void setMetronomeVolume (double volumeDb);
    juce::Slider& metronomeVolumeSlider() { return metronomeVolume; }
    // Atualiza o BPM global (grade + clique) sem resetar o playhead.
    void setBpm (double bpm);
    // Aplica um mapa de tempo (nós de mudança de BPM) sem resetar o playhead.
    void setTempoMap (const std::vector<Project::TempoPoint>& map);

    // Seleção efêmera da faixa TEMPO (não é salva no projeto). Os pontos de
    // BPM dentro do trecho são os únicos afetados por ×2/÷2/+N.
    void setTempoSelection (double startSec, double endSec);
    void clearTempoSelection();
    int tempoNodeCountInRange (double startSec, double endSec) const;
    bool hasTempoRangeSelection() const { return hasTempoSelection; }
    void extendMetronome (int track, double totalSec);
    void duplicateSelected();
    void copySelectedClips();    // Cmd+C
    void cutSelectedClips();     // Cmd+X
    void pasteClipsAtPlayhead(); // Cmd+V: mesma track, sempre à direita do playhead
    void rebuildHeaders();
    void loadTakeFolder (const juce::File& folder);

    // ---- Importação de áudio (menu Exportação > Importar áudio...) ----
    int getSelectedTrackIndex() const { return selectedTrack; }

    // Importa "como está": 1º arquivo na faixa `destTrack` (ou nova se <0),
    // demais em faixas novas; tudo no playhead. Um passo de undo.
    void importFilesAsIs (const juce::Array<juce::File>& files, int destTrack, double positionSec,
                          int newTrackOutput = Session::TrackDef::kOutputOff);

    struct StemImportItem
    {
        juce::File source;
        juce::String trackName;   // nome da faixa pelo conteúdo do stem
    };

    // Importa stems já separados (pasta, WAV multicanal dividido ou nuvem):
    // reaproveita faixas pelo nome (novas nascem IN OFF, com a saída pedida),
    // posiciona a partir de `positionSec`, cria a região (2 compassos
    // antes/depois se `withBars`) e o nó de tempo no início. Um passo de undo.
    bool importStemFiles (const std::vector<StemImportItem>& items,
                          double bpm, const juce::String& regionName,
                          bool createRegion, bool withBars, bool withTempoNode,
                          double trimSec, double positionSec,
                          juce::String* createdRegionNameOut = nullptr,
                          int newTrackOutput = Session::TrackDef::kOutputOff,
                          bool followTempoVariations = false,
                          double firstDownbeatSec = -1.0,
                          std::vector<Project::TempoPoint> tempoVariations = {},
                          int numerator = 4,
                          int denominator = 4);

    void scrollToSec (double sec);   // rola a timeline para mostrar `sec`
    void scrollToTrack (int index);  // rola verticalmente para mostrar a faixa

    void resized() override;
    void paint (juce::Graphics& g) override;

    // Usado pelo Main para refletir nomes/estados no desenho.
    void refreshFromSession();

    // Reconstrói a lista da sidebar de regiões a partir de project() (setlist).
    void refreshRegionSidebarOrder();

    // Largura do cabeçalho das faixas: arrastável entre minHeaderWidth() e 300 (padrão).
    void setHeaderWidth (int w);
    int getHeaderWidth() const { return headerWidth; }
    int minHeaderWidth() const;   // recolhe até caber só o maior nome de track
    int longestTrackNameWidth() const;
    int nameFieldWidthFor (const juce::String& name) const;   // largura do campo do nome (texto + respiro)
    int standardNameFieldWidth() const;   // padrão único: 20 caracteres (ref.: DIRECAO NARRADA, 15)
    int headerButtonsFitWidth() const;   // abaixo disso os botões descem de linha

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    int trackHeight (size_t i) const;
    int trackY (int index) const;
    int totalTracksHeight() const;
    double totalSeconds() const;
    double xForSec (double sec) const;
    double secForX (double x) const;
    int trackAtY (int y) const;
    void setTrackHeight (int i, int h);   // redimensionar track (altura)

    // Faixa TEMPO: hit-test e seleção de trecho.
    int tempoNodeAtX (int x) const;
    void notifyTempoSelectionChanged();
    void beginTempoSelectionDrag (int x);
    void updateTempoSelectionDrag (int x);
    void completeTempoSelectionAtNode (int nodeIndex);
    void showTempoSelectionMenu (const juce::MouseEvent& e);
public:
    void showTrackMenu (int trackIndex, const juce::MouseEvent& e);   // right-click menu
    void showTrackIoMenu (int idx);   // botão IO do TCP: menu Entrada/Saída da faixa
    juce::String ioSummaryFor (int idx) const;   // "IN x • OUT y" (tooltip do IO)
    void askAddNovaTracks();   // pergunta quantas + adiciona; entrada=nº track; >16 OFF
    std::set<int> selectedTracks;   // multi-select (Cmd/Ctrl toggle + Shift range)
    void duplicateSelectedTracks();   // duplica todas multi-selecionadas (tudo + timeline)
    void moveTrackTo (int from, int insertIndex);   // reordena arrastando (insere antes de insertIndex)
    void moveTrackSet (std::vector<int> froms, int insertIndex);   // idem p/ várias faixas (pasta arrasta o bloco)
    void moveSelectedTracksToFolder (int folderIdx);   // menu da pasta: seleção inteira p/ dentro dela
    void mergeTracks (int source, int target);      // mescla o conteúdo da origem no destino
    void deleteSelectedTracks();      // apaga todas multi-selecionadas
    void deleteSelected();             // apaga clipe selecionado + tracks selecionadas
    void addNovaTracks (int count);   // adiciona N novas tracks; entrada=nº track; >16 in/out OFF

    void paintRuler (juce::Graphics& g);
    void paintTimeline (juce::Graphics& g);
    void paintHeaders (juce::Graphics& g);
    void layoutHeaderWidgets();
    void rebuildThumbnails();
    void ensureThumb (const juce::String& path);
    juce::AudioThumbnail* thumbFor (const juce::String& path);
    void seekFromMouse (const juce::MouseEvent& e);
    int barStepForSpacing (double atSec, double minPx) const;
    void paintMetronome (juce::Graphics& g, int h, double t0, double t1);
    void paintTempoLane (juce::Graphics& g, int w, double t0, double t1);
    void layoutTempoControls();
    void zoomAtTime (double anchorSec, double newPps);
    void paintMarkerLane (juce::Graphics& g, int w, double t0, double t1);
    void moveRange (double startSec, double endSec, double delta);
    bool addRegion (double startSec, double endSec);
    void renameRegion (int index, const juce::String& name);
    double dominantRegionBpm (int index) const;   // BPM com maior duração dentro da região
    void removeRegion (int index);   // apagar região
    int  regionEdgeAt (int x, int y) const;   // 1=marcador início,2=marcador fim,0=nada
    void setRegionColor (int index, juce::uint32 argb);
    void setAllRegionsColor (juce::uint32 argb);
    void showRegionMenu (int index, const juce::MouseEvent& e);
    void showRegionInsertDialog (double timeSec);
    juce::String formatTimeSec (double sec) const;
    double parseTimeSec (const juce::String& s, double fallback) const;
    void renameRegionDialog (int index);
    void pickRegionColor (int index, bool all);
    int  regionAt (int x, int y) const;
    int hitTestClip (double x, double y) const;
    int clipEdgeAt (double x, double y) const;   // 1=esq,2=dir,3=fade-in,4=fade-out,0=nada
    void moveClip (int index, double newPositionSec, int targetTrack = -1);
    void reorganizeClipFileForRegion (int index);   // move arquivo p/ subpasta da região
    void deleteClip (int index);
    void showClipContextMenu (int clipIdx, const juce::MouseEvent& e);
    void normalizeClipPeak (int clipIdx, double targetDb = -0.1);
    void showMidiSendMenu (int trackIndex, const juce::MouseEvent& e);   // right-click em faixa MIDI na timeline
    // Cenas de plugins agendadas na timeline (pista MIDI): marcar, remover e sincronizar p/ o projeto.
    void addSceneTriggerAt (int trackIndex, double timeSec, int scene);
    void removeSceneTriggerAt (int trackIndex, int index);
    int  sceneTriggerNear (int trackIndex, double canvasX, int tolerancePx = 8) const;
    void syncSceneTriggersToData (int trackIndex);
    juce::String sceneTriggerText (int scene) const;
    void relinkClipFromDialog (int clipIdx);   // escolhe arquivo p/ clipe ausente
    void notifyProjectChanged();
    void beginEditGesture();   // snapshot de undo uma vez por gesto da timeline
    void updateHeaderDragTargets (int y);          // arrasto de faixa: inserção x mesclar
    void applyTrackOrder (const std::vector<int>& newOrder);
    void syncDataTracksSize();
    int  ensureTrackNamedForImport (const juce::String& name,
                                    int newTrackOutput = Session::TrackDef::kOutputOff);   // reaproveita por nome ou cria (IN OFF)
    juce::File copyMediaForImport (const juce::File& src, const juce::String& folderName);
    int  newRegionIdForImport() const;
    double audioDurationOfFile (const juce::File& f);
    // Pastas de faixas (um nível; pasta = item sem canal/clipes)
    int folderIndexById (int folderId) const;
    int folderChildCount (int folderIndex) const;
    bool isHiddenByCollapsedFolder (size_t i) const;
    bool folderAllArmed (int folderIndex) const;
    bool folderAllMuted (int folderIndex) const;
    int newFolderId() const;
    std::vector<int> gatherFolderChildren (std::vector<int> order) const;
    void addFolder();
    void addMidiTrack();
    void deleteFolder (int idx);
    void toggleFolderCollapsed (int idx);
    void toggleFolderChildren (int folderIdx, bool arm);
    void updateCanvasSizes();
    bool regionsFitAtMinZoom() const;      // todas as regiões cabem no zoom mínimo?
    void updateRegionSidebarSnapshot();    // linhas da sidebar a partir de data (setlist)
    int regionIndexAtSec (double sec) const;
    void chooseRecordingFolder();
    void rebuildBars();

    struct BarMark { double time = 0.0; int number = 1; };
    std::vector<BarMark> bars;

    // Formatação de volume em dB: piso silencioso = -infinito dB, maximo = +12 dB.
    static juce::String formatVolumeDb (double db)
    {
        if (db <= -99.5)
            return juce::String::fromUTF8 ("-\xE2\x88\x9E" " dB");   // −∞ dB (silêncio)

        return (db > 0.0 ? juce::String ("+") : juce::String())
             + juce::String (db, 1) + " dB";
    }

    // Knob rotativo pequeno, sempre renderizado (não depende do tamanho do LookAndFeel JUCE),
    // mesmo tamanho dos botões M/S, totalmente clicável.
    // Faixa: -infinito dB .. +12 dB. Clicar e segurar mostra o valor num popup flutuante ao lado.
    struct MiniKnob : juce::Slider
    {
        MiniKnob()
        {
            setSliderStyle (juce::Slider::Rotary);
            setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            setRange (-100.0, 12.0, 0.1);
            setDoubleClickReturnValue (true, 0.0);   // duplo clique = 0 dB
            setPopupDisplayEnabled (true, false, nullptr);   // popup flutuante no clique/arraste
            textFromValueFunction = [] (double v) { return formatVolumeDb (v); };
            setRotaryParameters (juce::MathConstants<float>::pi * 1.25f,
                                 juce::MathConstants<float>::pi * 2.75f, true);
            setMouseDragSensitivity (100);
            setScrollWheelEnabled (true);                                  // responde ao scroll
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);           // hover: pode mover por scroll
        }

        void paint (juce::Graphics& g) override
        {
            auto b = getLocalBounds().toFloat().reduced (1.0f);
            if (b.getWidth() < 4.0f || b.getHeight() < 4.0f) return;

            const float cx = b.getCentreX();
            const float cy = b.getCentreY();
            const float rad = juce::jmin (b.getWidth(), b.getHeight()) * 0.5f - 1.0f;

            // knob BRANCO + contorno PRETO (destaque); hover clareia borda
            g.setColour (juce::Colours::white);
            g.fillEllipse (b);
            // borda preta
            g.setColour (juce::Colours::black);
            g.drawEllipse (b, 1.4f);

            // indicador de valor
            const double mn = getMinimum();
            const double mx = getMaximum();
            const float prop = (float) ((mx > mn) ? (getValue() - mn) / (mx - mn) : 0.0);
            const float startAng = juce::MathConstants<float>::pi * 1.25f;
            const float endAng   = juce::MathConstants<float>::pi * 2.75f;
            const float ang = startAng + prop * (endAng - startAng);

            // indicador preto (contraste no knob branco)
            g.setColour (juce::Colours::black);
            g.drawLine (cx, cy, cx + std::sin (ang) * rad, cy - std::cos (ang) * rad, 1.4f);
        }
    };

    // Botão de armar redondo (estilo Reaper): círculo vermelho quando armado.
    struct RoundToggleButton final : juce::TextButton
    {
        using juce::TextButton::TextButton;

        void paintButton (juce::Graphics& g, bool shouldDrawButtonAsHighlighted,
                          bool shouldDrawButtonAsDown) override
        {
            auto b = getLocalBounds().toFloat().reduced (1.0f);
            const float d = juce::jmin (b.getWidth(), b.getHeight());
            const juce::Rectangle<float> ellipse (b.getCentreX() - d * 0.5f,
                                                  b.getCentreY() - d * 0.5f, d, d);
            const bool on = getToggleState();

            juce::Colour fill = on ? findColour (buttonOnColourId)
                                   : findColour (buttonColourId);
            if (shouldDrawButtonAsDown)
                fill = fill.darker (0.25f);
            else if (shouldDrawButtonAsHighlighted)
                fill = fill.brighter (0.2f);

            g.setColour (fill);
            g.fillEllipse (ellipse);
            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.drawEllipse (ellipse, 1.0f);

            g.setColour (on ? findColour (textColourOnId) : findColour (textColourOffId));
            g.setFont (juce::Font (11.0f, juce::Font::bold));
            g.drawText (getButtonText(), ellipse, juce::Justification::centred, false);
        }
    };

    // Janela do botão IO: duas colunas de listas clicáveis (Entradas | Saídas).
    struct TrackIoDialogComponent final : juce::Component
    {
        struct IoListModel final : juce::ListBoxModel
        {
            juce::StringArray names;
            bool greyed = false;   // coluna Entrada de faixa METRÔNOMO (esmaecida)
            std::function<void()> onDoubleClick;

            int getNumRows() override { return names.size(); }

            void paintListBoxItem (int row, juce::Graphics& g, int width, int height,
                                   bool rowIsSelected) override
            {
                if (rowIsSelected)
                {
                    g.setColour (greyed ? juce::Colour (0xff6e5f3a) : juce::Colour (0xffffc540));
                    g.fillRect (0, 0, width, height);
                }
                else if (row % 2 == 1)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.05f));
                    g.fillRect (0, 0, width, height);
                }

                g.setColour (rowIsSelected ? juce::Colour (0xff2b2b2b)
                                           : greyed ? juce::Colours::white.withAlpha (0.4f)
                                           : juce::Colours::white);
                g.setFont (juce::Font (12.0f));
                g.drawText (names[row], 10, 0, width - 16, height, juce::Justification::centredLeft, false);
            }

            void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override
            {
                if (onDoubleClick)
                    onDoubleClick();
            }
        };

        // Modelos antes das listas (destruição na ordem certa).
        IoListModel inModel, outModel;

        juce::ListBox inList, outList;   // sem cabeçalho: esquerda=Entrada, direita=Saída

        const bool showInput;
        bool ensuredScroll = false;          // rola p/ o item atual na 1ª exibição
        std::function<void()> onConfirmed;   // duplo clique numa linha = OK

        // Linhas de entrada: 0=OFF, 1=METRÔNOMO, 2..17=IN 1..16, 18=IN 17/18.
        TrackIoDialogComponent (int inputChannel, int outputChannel, bool showInputIn,
                                bool inputIsMetronome)
            : showInput (showInputIn)
        {
            inModel.greyed = inputIsMetronome;
            inModel.names.add ("OFF");
            inModel.names.add (juce::String::fromUTF8 ("METRÔNOMO"));
            for (int c = 1; c <= 16; ++c)
                inModel.names.add ("IN " + juce::String (c));
            inModel.names.add (juce::String::fromUTF8 ("IN 17/18"));
            inModel.onDoubleClick = [this] { if (onConfirmed) onConfirmed(); };

            // Saídas: OFF + Master + OUT 1..kNumChannels.
            outModel.names.add ("OFF");
            outModel.names.add (juce::String::fromUTF8 ("Master (L/R)"));
            for (int c = 1; c <= kNumChannels; ++c)
                outModel.names.add ("OUT " + juce::String (c));
            outModel.onDoubleClick = [this] { if (onConfirmed) onConfirmed(); };

            auto setupList = [] (juce::ListBox& l)
            {
                l.setRowHeight (19);
                l.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
                l.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
                l.setColour (juce::ListBox::textColourId, juce::Colours::white);
            };

            inList.setModel (&inModel);
            setupList (inList);
            inList.setVisible (showInput);
            inList.setEnabled (! inputIsMetronome);   // faixa METRÔNOMO: coluna esmaecida/travada
            addAndMakeVisible (inList);
            const int inRow = inputIsMetronome ? 1
                            : inputChannel < 0 ? 0 : inputChannel + 2;
            inList.selectRow (inRow, false, juce::dontSendNotification);
            inList.scrollToEnsureRowIsOnscreen (inRow);

            outList.setModel (&outModel);
            setupList (outList);
            addAndMakeVisible (outList);
            const int outRow = outputChannel == Session::TrackDef::kOutputOff ? 0
                             : outputChannel == Session::TrackDef::kOutputMaster ? 1
                             : outputChannel + 2;
            outList.selectRow (outRow, false, juce::dontSendNotification);
            outList.scrollToEnsureRowIsOnscreen (outRow);

            setSize (showInput ? 252 : 130, (kNumChannels + 2) * 19 + 12);
        }

        void resized() override
        {
            const int listW = 118;
            const int listH = getHeight() - 12;

            inList.setBounds (6, 6, listW, listH);

            const int outX = showInput ? 128 : 6;
            outList.setBounds (outX, 6, listW, listH);

            if (! ensuredScroll)
            {
                ensuredScroll = true;

                if (inList.getSelectedRow() >= 0)
                    inList.scrollToEnsureRowIsOnscreen (inList.getSelectedRow());

                if (outList.getSelectedRow() >= 0)
                    outList.scrollToEnsureRowIsOnscreen (outList.getSelectedRow());
            }
        }
    };

    // Editor de nome da faixa: começa somente-leitura (1 clique só seleciona a
    // faixa); duplo-clique entra em edição. Enter/fora confirma, Esc reverte.
    struct TrackNameEditor final : juce::TextEditor
    {
        std::function<void()> onDoubleClick;
        std::function<void()> onFolderSingleClick;   // clique simples numa pasta: recolher/expandir
        std::function<void (const juce::ModifierKeys&)> onSingleClick;   // qualquer faixa: seleciona (como a linha)

        void mouseDown (const juce::MouseEvent& e) override
        {
            juce::TextEditor::mouseDown (e);

            if (e.getNumberOfClicks() >= 2 && onDoubleClick)
                onDoubleClick();
            else if (e.getNumberOfClicks() == 1 && onSingleClick)
                onSingleClick (e.mods);
            else if (e.getNumberOfClicks() == 1 && onFolderSingleClick)
                onFolderSingleClick();
        }
    };

    struct HeaderWidgets
    {
        std::unique_ptr<TrackNameEditor> name;
        bool editingName = false;
        juce::String editingOriginal;
        std::unique_ptr<juce::TextButton> arm, mute, solo, remove;
        std::unique_ptr<juce::TextButton> io;              // botão IO (menu IN/OUT)
        std::unique_ptr<juce::Slider> volume;              // fader horizontal (dB)
        std::unique_ptr<juce::Label> volLabel;             // valor em dB ao lado do fader
    };

    void beginTrackNameEdit (int idx)
    {
        if (idx < 0 || idx >= (int) widgets.size())
            return;

        auto* w = widgets[(size_t) idx].get();

        if (w == nullptr || w->name == nullptr || w->editingName)
            return;

        // Outra faixa em edição? Confirma ela antes.
        for (size_t i = 0; i < widgets.size(); ++i)
            if ((int) i != idx && widgets[i]->editingName)
                commitTrackNameEdit ((int) i);

        w->editingName = true;
        w->editingOriginal = session.trackDefs[(size_t) idx].name;
        w->name->setReadOnly (false);
        w->name->setText (w->editingOriginal, false);
        w->name->selectAll();
        w->name->grabKeyboardFocus();
    }

    void commitTrackNameEdit (int idx)
    {
        if (idx < 0 || idx >= (int) widgets.size())
            return;

        auto* w = widgets[(size_t) idx].get();

        if (w == nullptr || w->name == nullptr || ! w->editingName)
            return;

        if (onBeforeEdit) onBeforeEdit();   // undo: snapshot antes de renomear

        w->editingName = false;
        w->name->setReadOnly (true);

        juce::String newName = w->name->getText().trim();

        if (newName.isEmpty())
            newName = "Faixa " + juce::String (idx + 1);   // apagou tudo -> nome padrão

        const int maxNameLen = session.trackDefs[(size_t) idx].isFolder ? 12 : 25;

        if (newName.length() > maxNameLen)
            newName = newName.substring (0, maxNameLen).trimEnd();   // pasta: máx. 12 · faixa: máx. 25

        w->name->setText (newName, false);
        session.trackDefs[(size_t) idx].name = newName;
        session.sendChangeMessage();
    }

    void cancelTrackNameEdit (int idx)
    {
        if (idx < 0 || idx >= (int) widgets.size())
            return;

        auto* w = widgets[(size_t) idx].get();

        if (w == nullptr || w->name == nullptr || ! w->editingName)
            return;

        w->editingName = false;
        w->name->setReadOnly (true);
        w->name->setText (w->editingOriginal, false);   // Esc: volta ao nome anterior
        grabKeyboardFocus();   // tira o foco do editor (método não existe no TextEditor)
    }

    Session& session;
    MR18Osc& osc;
    Project::Data data;
    // ComboBox font 12 (juce::ComboBox has no setFont; override LookAndFeel::getComboBoxFont)
    struct ComboFont12 : juce::LookAndFeel_V4
    {
        juce::Font getComboBoxFont (juce::ComboBox&) override { return juce::Font (12.0f); }

        // caixa justa SEM seta para baixo
        void drawComboBox (juce::Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox& box) override
        {
            juce::Rectangle<int> b (0, 0, width, height);
            g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
            g.fillRoundedRectangle (b.toFloat(), 3.0f);
            g.setColour (box.findColour (juce::ComboBox::outlineColourId));
            g.drawRoundedRectangle (b.toFloat().reduced (0.5f, 0.5f), 3.0f, 1.0f);
            // seta removida
        }
    };
    ComboFont12 comboFont12;

    std::vector<std::unique_ptr<HeaderWidgets>> widgets;

    juce::AudioFormatManager formatManager;
    juce::AudioThumbnailCache thumbCache { 64 };
    std::map<juce::String, std::unique_ptr<juce::AudioThumbnail>> thumbs;
    std::vector<Project::TempoPoint> sortedTempoCache;   // paintTempoLane não copia/ordena a cada pintura
    juce::uint64 sortedTempoSig = 0;

    // Seleção efêmera do trecho de tempo (não persiste no .mr18).
    bool hasTempoSelection = false;
    bool tempoSelecting = false;
    double tempoSelStartSec = 0.0, tempoSelEndSec = 0.0;
    double tempoSelAnchorSec = 0.0;
    double tempoMarkInSec = -1.0;   // primeiro Shift+clique: aguardando o nó final

    // LIVE WAVEFORM: a thread de áudio só acumula picos min/max nos anéis
    // lock-free do DryRecorder; aqui (thread de UI) um Timer ~30 fps repinta
    // a timeline e a pintura puxa o snapshot só da janela visível.
    DryRecorder* liveRecorder = nullptr;
    bool liveRecording = false;
    bool frozenLiveRecording = false;     // take parado: picos congelados visíveis até salvar/descartar
    int liveRecordTrack = -1;             // compat: primeira faixa do take
    double liveRecordStartSec = 0.0;      // onde o playhead iniciou a gravação
    std::vector<int> liveRecordTracks;    // faixas armadas neste take
    std::vector<float> liveScratchMin, liveScratchMax;   // snapshot UI (reutilizado)

    void setLiveRecorder (DryRecorder* r) { liveRecorder = r; }

    void beginLiveRecording (double startSec, const std::vector<int>& tracks)
    {
        liveRecording = true;
        frozenLiveRecording = false;
        liveRecordStartSec = juce::jmax (0.0, startSec);
        liveRecordTracks = tracks;
        liveRecordTrack = tracks.empty() ? -1 : tracks.front();
        liveScratchMin.clear();
        liveScratchMax.clear();
        startTimer (33);   // ~30 fps: o clipe cresce acompanhando o playhead
        timelineCanvas.repaint();
    }

    // Para o timer mas MANTÉM a waveform desenhada (take temporário até
    // salvar/descartar). O clipe real (pós-salvar) substitui o congelado.
    void freezeLiveRecording()
    {
        liveRecording = false;
        frozenLiveRecording = true;
        stopTimer();
        timelineCanvas.repaint();
    }

    void endLiveRecording()
    {
        liveRecording = false;
        frozenLiveRecording = false;
        liveRecordTrack = -1;
        liveRecordTracks.clear();
        liveScratchMin.clear();
        liveScratchMax.clear();
        stopTimer();
        timelineCanvas.repaint();
    }

    bool isLiveRecording() const { return liveRecording; }
    bool isFrozenLiveRecording() const { return frozenLiveRecording; }

    void timerCallback() override
    {
        if (liveRecording)
            timelineCanvas.repaint();
    }

    void clearLiveWaveform() { liveScratchMin.clear(); liveScratchMax.clear(); timelineCanvas.repaint(); }

    // VU METER por faixa: pico de entrada suavizado (0..1+clipping clamp).
    std::vector<float> trackInputLevels;
    void setInputLevels (const std::vector<float>& levels);
    // desenha o clipe em gravação + waveform simétrica ao vivo na faixa
    void paintLiveWaveform (juce::Graphics& g, int track, int cy, int th, int xStart, int pxPlayhead, double pps);

    SyncViewport headerViewport, timelineViewport;
    PaintCallbackComponent headerCanvas, timelineCanvas, rulerCanvas;
    PaintCallbackComponent headerSplitter;   // divisa arrastável da largura do cabeçalho

    // Sidebar de regiões (seta na borda direita quando o projeto não cabe no zoom mínimo).
    RegionSidebarComponent regionSidebar;
    juce::TextButton regionTabButton;
    bool regionSidebarExpanded = false;
    bool regionSidebarShownCached = false;

    juce::TextButton addTrackButton { "+ Faixa" };
    juce::TextButton openButton { TRANS ("Abrir gravação...") };
    juce::TextButton relinkButton { TRANS ("Localizar mídia...") };
    juce::TextButton zoomInButton { "+" }, zoomOutButton { "-" }, fitButton { TRANS ("Ajustar") };
    juce::TextButton dupButton { TRANS ("Duplicar") };
    juce::Label titleLabel;
    juce::Slider metronomeVolume;
    std::unique_ptr<juce::FileChooser> chooser;

    static constexpr double zoomStep = 1.15;   // zoom mais suave (botões e roda)
    double pixelsPerSecond = 16.0;
    double playheadSec = 0.0;

    // Guard de assinatura do changeListenerCallback: pula o rebuild de
    // cabeçalhos/compassos quando NADA que a ArrangeView desenha mudou (ex.:
    // updates OSC de canais do mixer durante o play, que disparam
    // sendChangeMessage mas não tocam em tracks/tempo). Sem isso, o rebuild
    // pesado (3000+ compassos) a cada update saturava a thread de mensagens
    // e a área das tracks travava.
    juce::uint64 lastArrangeSig = 0;
    bool haveArrangeSig = false;
    juce::uint64 arrangeSignature() const;

    int selectedTrack = 0;
    int selectedClip = -1;
    std::set<int> selectedClips;   // multi-seleção de clipes/pedaços
    int draggingClip = -1;
    double dragStartX = 0.0;
    double dragStartPos = 0.0;
    bool syncing = false;
    bool metronomeOn = true;
    int resizingTrack = -1; int resizeStartY = 0; int resizeStartH = 0;
    int headerDragStartX = 0; int headerDragStartW = 300;   // arrasto da divisa do cabeçalho
    // Arrasto no cabeçalho: reordenar (soltar entre faixas) ou mesclar (soltar sobre uma faixa).
    int headerTrackDragSource = -1;    // faixa arrastada (-1 = nenhuma)
    int headerClickTrack = -1;         // clique numa faixa da seleção múltipla (reduz no mouseUp se não arrastar)
    int headerShiftDragAnchor = -1;    // Shift+arrastar: faixa âncora do intervalo
    int headerShiftClickPrev = -1;     // Shift+clique: faixa selecionada antes do clique
    bool headerTrackDragShift = false; // arrasto começou com Shift apertado
    bool headerClickWasMultiMember = false;
    int headerTrackDragStartY = 0;
    bool headerTrackDragging = false;
    bool headerTrackDragMulti = false;   // arrastando a seleção múltipla inteira
    int headerTrackInsertIndex = -1;   // 0..n: linha de inserção (modo reordenar)
    int headerTrackMergeTarget = -1;   // faixa sob o mouse (modo mesclar)
    int headerFolderToggleTrack = -1;  // pasta sob o mouse (clique solto recolhe/expande)
    std::vector<int> savedTrackHeights;   // F: alturas antes de minimizar
    std::vector<Project::Clip> clipClipboard;   // copiar/recortar/colar clipes
    bool resizingTempoLane = false; int tempoLaneStartY = 0; int tempoLaneStartH = 0;
    bool creatingRegion = false; double regionCreateStart = 0.0; double regionCreateEnd = 0.0;
    bool marquee = false; juce::Point<float> marqueeStart { 0.0f, 0.0f }; juce::Rectangle<float> marqueeRect;
    int trimmingClip = -1; int trimMode = 0; int trimStartX = 0; double trimOrigPos = 0.0, trimOrigLen = 0.0, trimOrigOffset = 0.0;
    int fadingClip = -1; int fadeMode = 0; int fadeStartX = 0; double fadeOrig = 0.0;
    bool draggingRegion = false; int draggingRegionIndex = -1; double regionDragStartX = 0.0; double regionDragOrigStart = 0.0; double regionDragOrigEnd = 0.0; double regionDragDelta = 0.0;
    int draggingRegionEdge = -1;   // 1=ajusta início,2=ajusta fim
    bool tempoPressed = false; int tempoPressX = 0; int tempoPressY = 0; bool tempoLongPressDone = false;
    bool gridSnap = false;
    int gridSubdivisions = 4;   // subdivisões por batida (snap + grade); 4 = 1/16
    int metroExtendTrack = -1; int metroExtendStartX = 0; double metroExtendStartLen = 0.0; int metroLineStartY = 0;   // metrônomo extend drag
    bool draggingMetroLine = false;   // arrastar a linha horizontal do metrônomo
    // Undo por gesto: o snapshot é tirado no primeiro movimento real, não no
    // clique (senão selecionar um clipe criaria um passo de desfazer).
    bool gestureUndoCaptured = false;
    bool gestureChanged = false;

    // HORIZONTAL METRONOME LINE: linha horizontal que atravessa todo o projeto
    double metroLineY = 50.0;   // y-position (50px from top); arrastar para mover - linha visível por padrão
    bool metroLineRamp = false; // se verdadeiro, linha rampa (indica mudança de tempo)
    int metroLineTrack = -1;    // track associada; -1 = global

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ArrangeView)
};

//==============================================================================
inline ArrangeView::ArrangeView (Session& s, MR18Osc& o)
    : session (s), osc (o)
{
    formatManager.registerBasicFormats();
   #if JUCE_MAC
    formatManager.registerFormat (new juce::CoreAudioFormat(), true);
   #endif

    // Projeto vazio começa só com a pista CLICK; faixas extras são adicionadas sob demanda.
    if (session.trackDefs.empty())
    {
        Session::TrackDef clickTrack;
        clickTrack.name = "CLICK";
        clickTrack.inputChannel = Session::TrackDef::kInputOff;
        clickTrack.outputChannel = Session::TrackDef::kOutputMaster;
        clickTrack.isMetronome = true;
        clickTrack.inputMetronome = false;
        clickTrack.armed = false;
        clickTrack.muted = false;
        session.trackDefs.push_back (clickTrack);
    }

    setOpaque (true);

    titleLabel.setFont (juce::Font (13.0f, juce::Font::bold));
    titleLabel.setColour (juce::Label::textColourId, juce::Colour (0xffd6e0e5));
    addAndMakeVisible (titleLabel);
    titleLabel.setVisible (false);   // nome do projeto + nº faixas removido

    // Knob de volume do metrônomo, dentro do envelope de tempo (cabeçalho).
    metronomeVolume.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    metronomeVolume.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    metronomeVolume.setRange (-100.0, 12.0, 0.1);   // -infinito dB .. +12 dB
    metronomeVolume.setValue (-6.0, juce::dontSendNotification);
    metronomeVolume.setDoubleClickReturnValue (true, -6.0);
    metronomeVolume.setPopupDisplayEnabled (true, false, nullptr);   // popup flutuante com o valor
    metronomeVolume.textFromValueFunction = [] (double v) { return formatVolumeDb (v); };
    metronomeVolume.setColour (juce::Slider::rotarySliderFillColourId, juce::Colour (0xff7fc4ff));
    metronomeVolume.setColour (juce::Slider::rotarySliderOutlineColourId, juce::Colour (0xff4a5a63));
    metronomeVolume.setTooltip (TRANS ("Volume do metrônomo"));
    metronomeVolume.onValueChange = [this]
    {
        if (onMetronomeVolumeChange)
            onMetronomeVolumeChange (metronomeVolume.getValue());
    };
    // O knob é reparentado para a barra superior do Main (junto ao toggle Metrônomo).
    // Toolbar acima das tracks: removido (+Faixa, Abrir gravação, -/+, Ajustar, Duplicar, Localizar mídia, título/projeto/faixas)
    // ações agora no right-click menu da track (Apagar / Nova Track / Duplicar / Congelar);

    for (auto* b : { &addTrackButton, &openButton, &relinkButton, &zoomInButton, &zoomOutButton, &fitButton, &dupButton })
    {
        b->setColour (juce::TextButton::buttonColourId, juce::Colour (0xff1F242E));
        b->setColour (juce::TextButton::textColourOffId, juce::Colour (0xffE6EDF3));
        addAndMakeVisible (b);
        b->setVisible (false);   // removido da toolbar
    }

    // Toolbar de 34 px no topo: só o essencial (+ faixa e abrir gravação).
    addTrackButton.setButtonText ("+");
    addTrackButton.setVisible (true);
    openButton.setVisible (true);

    addTrackButton.onClick = [this]
    {
        session.addTrackDef ("Faixa " + juce::String (session.trackDefs.size() + 1),
                             (int) session.trackDefs.size() % kNumChannels,
                             (int) session.trackDefs.size() % kNumChannels);

        if (data.tracks.size() < session.trackDefs.size())
        {
            Project::Track t;
            t.name = session.trackDefs.back().name;
            t.inputChannel = session.trackDefs.back().inputChannel;
            t.outputChannel = session.trackDefs.back().outputChannel;
            t.height = (double) kDefaultTrackH;
            data.tracks.push_back (t);
        }

        rebuildHeaders();
        rebuildBars();
    };

    openButton.onClick = [this] { chooseRecordingFolder(); };
    relinkButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> (TRANS ("Escolha a pasta onde estão as mídias"),
                                                       browseStartFolder);

        chooser->launchAsync (juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectDirectories,
                              [this] (const juce::FileChooser& fc)
                              {
                                  auto dir = fc.getResult();

                                  if (! dir.isDirectory())
                                      return;

                                  int fixed = 0;

                                  for (auto& c : data.clips)
                                  {
                                      if (c.isClick || c.isMidi)
                                          continue;

                                      // Já existe no caminho salvo? só corrige o flag.
                                      juce::File direct (c.file);
                                      if (! direct.existsAsFile() && c.sourceFile.isNotEmpty())
                                          direct = juce::File (c.sourceFile);

                                      if (direct.existsAsFile())
                                      {
                                          if (c.missing)
                                          {
                                              c.file = direct.getFullPathName();
                                              c.sourceFile = direct.getFullPathName();
                                              c.missing = false;
                                              ++fixed;
                                          }
                                          continue;
                                      }

                                      if (! c.missing)
                                          continue;

                                      // Procura pelo nome do sourceFile, do file e do nome do clipe.
                                      juce::StringArray candidates;
                                      candidates.addIfNotAlreadyThere (juce::File::createFileWithoutCheckingPath (c.sourceFile).getFileName());
                                      candidates.addIfNotAlreadyThere (juce::File::createFileWithoutCheckingPath (c.file).getFileName());
                                      candidates.addIfNotAlreadyThere (c.name);

                                      juce::File found;
                                      for (const auto& name : candidates)
                                      {
                                          if (name.isEmpty()) continue;
                                          found = Project::findMediaRecursive (dir, name, 6);
                                          if (found.existsAsFile()) break;
                                      }

                                      if (found.existsAsFile())
                                      {
                                          c.file = found.getFullPathName();
                                          c.sourceFile = found.getFullPathName();
                                          c.missing = false;
                                          ++fixed;
                                      }
                                  }

                                  if (fixed > 0)
                                  {
                                      rebuildThumbnails();
                                      rebuildBars();
                                      timelineCanvas.repaint();
                                      headerCanvas.repaint();

                                      if (onProjectRelinked)
                                          onProjectRelinked();
                                  }

                                  titleLabel.setText (data.name + "   "
                                                        + juce::String (fixed) + TRANS (" mídias religadas"),
                                                      juce::dontSendNotification);
                              });
    };
    zoomInButton.onClick = [this] { setZoom (pixelsPerSecond * zoomStep); };
    dupButton.onClick = [this] { duplicateSelected(); };
    zoomOutButton.onClick = [this] { setZoom (pixelsPerSecond / zoomStep); };
    fitButton.onClick = [this]
    {
        const double sec = juce::jmax (1.0, totalSeconds());
        const int w = juce::jmax (100, timelineViewport.getWidth() - 20);
        setZoom ((double) w / sec);
    };

    headerViewport.setViewedComponent (&headerCanvas, false);
    headerViewport.setScrollBarsShown (false, false);
    addAndMakeVisible (headerViewport);

    timelineViewport.setViewedComponent (&timelineCanvas, false);
    timelineViewport.setScrollBarsShown (true, true);
    addAndMakeVisible (timelineViewport);

    addAndMakeVisible (rulerCanvas);

    // Sidebar de regiões: seta (borda direita) -> lista; clique numa música
    // posiciona o playhead (setPlayhead já rola a timeline até ela).
    addAndMakeVisible (regionSidebar);
    addAndMakeVisible (regionTabButton);

    // Divisa arrastável da largura do cabeçalho das faixas (duplo clique = volta a 300).
    headerSplitter.setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
    headerSplitter.onMouseDown = [this] (const juce::MouseEvent& e)
    {
        headerDragStartX = e.getScreenX();
        headerDragStartW = headerWidth;
    };
    headerSplitter.onMouseDrag = [this] (const juce::MouseEvent& e)
    {
        setHeaderWidth (headerDragStartW + (e.getScreenX() - headerDragStartX));
    };
    headerSplitter.onMouseUp = [this] (const juce::MouseEvent&)
    {
        if (onHeaderWidthChanged) onHeaderWidthChanged (headerWidth);
    };
    headerSplitter.onMouseDoubleClick = [this] (const juce::MouseEvent&)
    {
        setHeaderWidth (kHeaderWMax);
        if (onHeaderWidthChanged) onHeaderWidthChanged (headerWidth);
    };
    addAndMakeVisible (headerSplitter);
    regionSidebar.setVisible (false);
    regionTabButton.setVisible (false);
    regionTabButton.setButtonText (juce::String::fromUTF8 ("<"));
    regionTabButton.setTooltip (TRANS ("lista das regiões"));
    regionTabButton.setWantsKeyboardFocus (false);
    regionTabButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff3a4650));
    regionTabButton.onClick = [this]
    {
        regionSidebarExpanded = ! regionSidebarExpanded;   // mesmo botão abre/fecha (espelhado)
        resized();
    };
    regionSidebar.onRegionClicked = [this] (double sec)
    {
        setPlayhead (sec);

        if (onSeek)
            onSeek (sec);
    };
    regionSidebar.onRegionDoubleClicked = [this] (int regionIndex)
    {
        if (onRegionPlayRequested)
            onRegionPlayRequested (regionIndex);
    };
    regionSidebar.onOrderChanged = [this] (const std::vector<int>& orderList)
    {
        if (onRegionOrderChanged)
            onRegionOrderChanged (orderList);
    };
    regionSidebar.canReorder = [this]
    {
        return onCanReorder == nullptr || onCanReorder();
    };
    timelineViewport.onScroll = [this]
    {
        headerViewport.setViewPosition (0, timelineViewport.getViewPositionY());
        rulerCanvas.repaint();
        timelineCanvas.repaint();   // sticky marker lane follows scroll
    };

    rulerCanvas.onPaint = [this] (juce::Graphics& g) { paintRuler (g); };
    rulerCanvas.onMouseDown = [this] (const juce::MouseEvent& e)
    {
        const double secRaw = juce::jmax (0.0, (double) (e.position.x + timelineViewport.getViewPositionX()) / pixelsPerSecond);
        const double sec = snapSec (secRaw);   // GRID snap; off = livre
        playheadSec = sec;
        if (onSeek) onSeek (sec);
        rulerCanvas.repaint();
        timelineCanvas.repaint();
    };
    rulerCanvas.onMouseDrag = rulerCanvas.onMouseDown;

    headerCanvas.onPaint = [this] (juce::Graphics& g) { paintHeaders (g); };
    timelineCanvas.onPaint = [this] (juce::Graphics& g) { paintTimeline (g); };

    // Roda do mouse sobre a timeline: zoom horizontal ancorado no cursor.
    timelineCanvas.onMouseWheel = [this] (const juce::MouseEvent& e,
                                          const juce::MouseWheelDetails& w)
    {
        const double delta = (std::abs (w.deltaY) > 0.0001) ? w.deltaY : w.deltaX;

        if (std::abs (delta) < 0.0001)
            return;

        const double anchorSec = secForX (e.position.x);
        const double factor = std::pow (zoomStep, delta * 2.0);   // zoom mais suave
        zoomAtTime (anchorSec, pixelsPerSecond * factor);
    };

    // --- Cursor muda na divisa de resize (seta cima+baixo) ---
    headerCanvas.onMouseMove = [this] (const juce::MouseEvent& e)
    {
        const int py = (int) e.position.y;

        // Divisa inferior do envelope de tempo (redimensiona como as tracks).
        const int tempoBottom = tracksTop();
        const bool onTempoEdge = py >= tempoBottom - kResizeMargin
                              && py <= tempoBottom + kResizeMargin
                              && (int) e.position.x < headerWidth;

        if (onTempoEdge)
        {
            headerCanvas.setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            return;
        }

        bool onEdge = false;
        int y = tracksTop();

        for (size_t i = 0; i < session.trackDefs.size(); ++i)
        {
            const int th = trackHeight (i);

            if (py >= y + th - kResizeMargin && py <= y + th + kResizeMargin && (int) e.position.x < headerWidth)
            {
                onEdge = true;
                break;
            }

            y += th;
        }

        headerCanvas.setMouseCursor (onEdge ? juce::MouseCursor::UpDownResizeCursor
                                            : juce::MouseCursor::NormalCursor);
    };

    // --- Track resize drag + right-click menu + SELECT track no header da track ---
    headerCanvas.onMouseDown = [this] (const juce::MouseEvent& e)
    {
        const int py = (int) e.position.y;

        // Redimensionar o envelope de tempo (divisa inferior do cabeçalho TEMPO).
        if (! e.mods.isPopupMenu()
             && py >= tracksTop() - kResizeMargin
             && py <= tracksTop() + kResizeMargin
             && (int) e.position.x < headerWidth)
        {
            resizingTempoLane = true;
            tempoLaneStartY = py;
            tempoLaneStartH = tempoLaneH;
            return;
        }

        const int clickedTrack = trackAtY (py);

        if (e.mods.isPopupMenu()) { showTrackMenu (clickedTrack, e); return; }   // right-click menu

        // SELECT track -> destaque; MULTI-SELECT (Cmd/Ctrl toggle + Shift range)
        if (clickedTrack >= 0)
        {
            const int prevTrack = selectedTrack;   // antes de atualizar
            selectedTrack = clickedTrack;
            headerClickWasMultiMember = false;

            if (e.mods.isShiftDown())
            {
                // Shift: seleção por intervalo adiada — arrasto vira seleção ao vivo;
                // clique seco aplica o intervalo no mouseUp (comportamento antigo).
                headerShiftDragAnchor = clickedTrack;
                headerShiftClickPrev = prevTrack;
                headerTrackDragShift = true;
            }
            else if (e.mods.isCommandDown() || e.mods.isCtrlDown())
            {
                // Cmd/Ctrl: toggle individual
                if (selectedTracks.count (clickedTrack)) selectedTracks.erase (clickedTrack);
                else selectedTracks.insert (clickedTrack);
            }
            else if (selectedTracks.size () > 1 && selectedTracks.count (clickedTrack) > 0)
            {
                // Clique numa faixa já selecionada (de várias): mantém a seleção
                // p/ um possível arrasto do conjunto; o mouseUp reduz p/ ela se
                // não arrastar (comportamento padrão de DAWs).
                headerClickTrack = clickedTrack;
                headerClickWasMultiMember = true;
            }
            else
            {
                selectedTracks = { clickedTrack };
                headerClickTrack = clickedTrack;
            }

            headerCanvas.repaint();
        }

        resizingTrack = -1;
        resizeStartY = (int) e.position.y;
        resizeStartH = 0;

        // detectar track + borda inferior (ultimos ~4px)
        int y = tracksTop();
        for (size_t i = 0; i < session.trackDefs.size(); ++i)
        {
            const int th = trackHeight (i);
            if ((int) e.position.y >= y + th - kResizeMargin && (int) e.position.y <= y + th + kResizeMargin && (int) e.position.x < headerWidth)
            {
                resizingTrack = (int) i;
                resizeStartH = th;
                break;
            }
            y += th;
        }

        // Arrastar o cabeçalho (longe da borda de resize): reordenar/mesclar faixas.
        if (resizingTrack < 0 && clickedTrack >= 0 && e.mods.isLeftButtonDown()
            && ! e.mods.isCommandDown() && ! e.mods.isCtrlDown()
            && ! session.recording && e.getNumberOfClicks() == 1)
        {
            headerTrackDragSource = clickedTrack;
            headerTrackDragStartY = (int) e.position.y;
            headerTrackDragging = false;
            headerTrackDragMulti = false;
            headerTrackDragShift = e.mods.isShiftDown ();
            headerTrackInsertIndex = -1;
            headerTrackMergeTarget = -1;
            headerFolderToggleTrack = session.trackDefs[(size_t) clickedTrack].isFolder ? clickedTrack : -1;
        }
    };

    headerCanvas.onMouseDrag = [this] (const juce::MouseEvent& e)
    {
        if (resizingTempoLane)
        {
            const int newH = juce::jlimit (minTempoLaneH, maxTempoLaneH,
                                           tempoLaneStartH + ((int) e.position.y - tempoLaneStartY));

            if (newH != tempoLaneH)
            {
                tempoLaneH = newH;

                if (metroLineY < (double) tempoTop() + 4.0)
                    metroLineY = (double) tempoTop() + 20.0;

                layoutHeaderWidgets();
                updateCanvasSizes();
                headerCanvas.repaint();
                timelineCanvas.repaint();
                rulerCanvas.repaint();
            }

            return;
        }

        if (headerTrackDragSource >= 0 && resizingTrack < 0)
        {
            if (! headerTrackDragging && std::abs ((int) e.position.y - headerTrackDragStartY) > 5)
            {
                headerTrackDragging = true;
                headerTrackDragMulti = selectedTracks.size () > 1
                                       && selectedTracks.count (headerTrackDragSource) > 0;
                headerCanvas.setMouseCursor (juce::MouseCursor::DraggingHandCursor);
            }

            // Shift apertado: seleção vira o intervalo âncora..faixa sob o mouse (ao vivo).
            if (headerTrackDragShift && e.mods.isShiftDown ())
            {
                const int hover = trackAtY ((int) e.position.y);

                if (hover >= 0 && headerShiftDragAnchor >= 0)
                {
                    int a = headerShiftDragAnchor, b = hover;
                    if (a > b) std::swap (a, b);

                    selectedTracks.clear ();

                    for (int k = a; k <= b; ++k)
                        selectedTracks.insert (k);

                    selectedTrack = hover;
                    headerTrackDragMulti = selectedTracks.size () > 1;
                }
            }

            if (headerTrackDragging)
            {
                updateHeaderDragTargets ((int) e.position.y);
                headerCanvas.repaint();
                timelineCanvas.repaint();
                return;
            }
        }

        if (resizingTrack < 0) return;
        const int newH = resizeStartH + ((int) e.position.y - resizeStartY);
        setTrackHeight (resizingTrack, newH);
    };

    headerCanvas.onMouseUp = [this] (const juce::MouseEvent&)
    {
        const bool wasDragging = headerTrackDragging;

        if (headerTrackDragging)
        {
            const int src = headerTrackDragSource;
            const int ins = headerTrackInsertIndex;
            const int mer = headerTrackMergeTarget;
            headerTrackDragSource = -1;
            headerTrackDragging = false;
            headerTrackInsertIndex = -1;
            headerTrackMergeTarget = -1;
            headerCanvas.setMouseCursor (juce::MouseCursor::NormalCursor);

            if (headerTrackDragMulti)
            {
                std::vector<int> set (selectedTracks.begin (), selectedTracks.end ());
                moveTrackSet (set, ins >= 0 ? ins : src);   // seleção inteira junto
            }
            else if (mer >= 0 && mer != src)
                mergeTracks (src, mer);        // soltou SOBRE a faixa: mescla
            else if (ins >= 0)
                moveTrackTo (src, ins);        // soltou ENTRE faixas: reordena

            headerCanvas.repaint();
            timelineCanvas.repaint();
        }

        else if (headerFolderToggleTrack >= 0)
            toggleFolderCollapsed (headerFolderToggleTrack);   // clique (sem arrasto) na pasta: recolhe/expande

        // Soltou sem arrastar sobre membro da seleção múltipla: reduz p/ aquela faixa.
        if (! wasDragging && headerClickWasMultiMember && headerClickTrack >= 0)
        {
            selectedTracks = { headerClickTrack };
            selectedTrack = headerClickTrack;
            headerCanvas.repaint();
        }

        // Shift+clique sem arrastar: aplica o intervalo prev..clicada (comportamento antigo).
        if (! wasDragging && headerTrackDragShift && headerShiftDragAnchor >= 0)
        {
            if (headerShiftClickPrev >= 0)
            {
                int a = headerShiftClickPrev, b = headerShiftDragAnchor;
                if (a > b) std::swap (a, b);

                for (int k = a; k <= b; ++k)
                    selectedTracks.insert (k);
            }
            else
                selectedTracks.insert (headerShiftDragAnchor);

            selectedTrack = headerShiftDragAnchor;
            headerCanvas.repaint ();
        }

        headerTrackDragShift = false;
        headerShiftDragAnchor = -1;
        headerShiftClickPrev = -1;
        headerClickWasMultiMember = false;
        headerClickTrack = -1;
        headerFolderToggleTrack = -1;
        headerTrackDragSource = -1;
        headerTrackDragging = false;
        headerTrackDragMulti = false;
        resizingTempoLane = false;
        resizingTrack = -1;
    };

    timelineCanvas.onMouseDown = [this] (const juce::MouseEvent& e)
    {
        // Limpa qualquer gesto de tempo pendente do clique anterior.
        tempoPressed = false;
        tempoLongPressDone = false;
        gestureUndoCaptured = false;
        gestureChanged = false;

        // FAIXA DE MARCADORES/REGIÕES, fixa no topo (acima do envelope de BPM).
        const int markerVy = juce::jmax (0, timelineViewport.getViewPositionY());
        if ((int) e.position.y >= markerVy && (int) e.position.y < markerVy + markerLaneH)
        {
            const int py = (int) e.position.y - markerVy;   // sticky-lane local Y
            const int px = (int) e.position.x;
            const int reg = regionAt (px, py);

            // Botão direito (clique + segurar): menu. Numa região = renomear/cor; em área vazia = adicionar região.
            if (e.mods.isPopupMenu())
            {
                if (reg >= 0) showRegionMenu (reg, e);
                else          showRegionInsertDialog (secForX (e.position.x));
                return;
            }

            // Duplo clique numa região: renomear.
            if (reg >= 0 && e.getNumberOfClicks() == 2)
            {
                renameRegionDialog (reg);
                return;
            }

            // Marcador de início/fim: arrastar para ajustar a região.
            const int edge = regionEdgeAt (px, py);

            if (reg >= 0 && (edge == 1 || edge == 2) && e.mods.isLeftButtonDown())
            {
                draggingRegion = true;
                draggingRegionIndex = reg;
                draggingRegionEdge = edge;   // 1=ajusta início,2=ajusta fim
                regionDragStartX = e.position.x;
                regionDragOrigStart = data.regions[(size_t) reg].startSec;
                regionDragOrigEnd = data.regions[(size_t) reg].endSec;
                regionDragDelta = 0.0;
                return;
            }

            // Arrastar no meio da região: move a região inteira + tudo dentro + BPM. Preparar.
            if (reg >= 0 && e.mods.isLeftButtonDown())
            {
                draggingRegion = true;
                draggingRegionIndex = reg;
                draggingRegionEdge = -1;     // meio: move tudo
                regionDragStartX = e.position.x;
                regionDragOrigStart = data.regions[(size_t) reg].startSec;
                regionDragOrigEnd = data.regions[(size_t) reg].endSec;
                regionDragDelta = 0.0;
                return;
            }

            // Criar região arrastando em área vazia.
            if (reg < 0 && ! e.mods.isPopupMenu())
            {
                creatingRegion = true;
                regionCreateStart = regionCreateEnd = secForX (e.position.x);
                return;
            }

            return;
        }

        // ENVELOPE DE TEMPO (acima da track 1):
        //  - botão direito/duplo clique: edita o nó (ou abre o menu do trecho)
        //  - Shift+clique no nó: marca In; clique no nó final fecha o trecho
        //  - arrastar: seleção livre (com snap, se o grid estiver ligado)
        //  - clique esquerdo curto: move o playhead
        //  - clique esquerdo segurando (~450 ms): cria o nó de mudança de BPM
        if ((int) e.position.y >= markerLaneH && (int) e.position.y < tracksTop())
        {
            const int px = (int) e.position.x;
            const int nodeIdx = tempoNodeAtX (px);
            const double clickSec = juce::jmax (0.0, secForX (e.position.x));

            if (e.mods.isPopupMenu())
            {
                if (hasTempoSelection
                    && clickSec >= tempoSelStartSec - 1.0e-6
                    && clickSec <= tempoSelEndSec + 1.0e-6)
                    showTempoSelectionMenu (e);
                else if (onTempoPointRequest)
                    onTempoPointRequest (clickSec);

                timelineCanvas.repaint();
                return;
            }

            if (e.getNumberOfClicks() == 2)
            {
                if (onTempoPointRequest)
                    onTempoPointRequest (clickSec);

                timelineCanvas.repaint();
                return;
            }

            if (e.mods.isLeftButtonDown())
            {
                // Seleção por nós: Shift+clique marca o In; o próximo clique
                // (com ou sem Shift) no nó final fecha o trecho.
                if ((e.mods.isShiftDown() || tempoMarkInSec >= 0.0) && nodeIdx >= 0)
                {
                    completeTempoSelectionAtNode (nodeIdx);
                    return;
                }

                // Shift+arrastar em área livre: seleção livre.
                if (e.mods.isShiftDown())
                {
                    beginTempoSelectionDrag (px);
                    return;
                }

                tempoPressed = true;
                tempoPressX = (int) e.position.x;
                tempoPressY = (int) e.position.y;

                juce::Component::SafePointer<ArrangeView> safeThis (this);

                juce::Timer::callAfterDelay (450, [safeThis]
                {
                    if (auto* av = safeThis.getComponent())
                    {
                        if (av->tempoPressed && ! av->tempoLongPressDone)
                        {
                            av->tempoLongPressDone = true;
                            av->tempoPressed = false;

                            if (av->onTempoPointRequest)
                                av->onTempoPointRequest (av->secForX ((double) av->tempoPressX));
                        }
                    }
                });
            }

            return;
        }

        // DUPLO CLIQUE na linha horizontal do metrônomo: criar marca de mudança de tempo (BPM 1-300)
        if (metroLineY >= 0.0 && e.getNumberOfClicks() == 2)
        {
            const int py = (int) e.position.y;
            if (py >= (int) metroLineY - 8 && py <= (int) metroLineY + 8)
            {
                // Duplo clique na linha horizontal: abre o diálogo de BPM.
                if (onMetronomeBpmRequest)
                    onMetronomeBpmRequest();

                timelineCanvas.repaint();
                return;   // não iniciar arraste no duplo clique
            }
        }

        // HORIZONTAL METRONOME LINE drag start: clique perto da linha arrasta na vertical
        if (metroLineY >= 0.0)
        {
            const int py = (int) e.position.y;

            if (py >= (int) metroLineY - 8 && py <= (int) metroLineY + 8)
            {
                draggingMetroLine = true;
                metroLineStartY = py;
                return;
            }
        }

        // METRONOMO extend drag: click end-of-metronome + drag to extend (regenera conforme tempo; metrônomo em todo projeto)
        metroExtendTrack = -1; metroExtendStartX = 0; metroExtendStartLen = 0.0;
        const int clipIdxTmp = hitTestClip (e.position.x, e.position.y);
        if (clipIdxTmp >= 0 && clipIdxTmp < (int) data.clips.size())
        {
            auto& mc = data.clips[(size_t) clipIdxTmp];
            if (mc.track >= 0 && mc.track < (int) session.trackDefs.size() && session.trackDefs[(size_t) mc.track].isMetronome)
            {
                const int xEnd = (int) xForSec (mc.positionSec + mc.lengthSec);
                if ((int) e.position.x >= xEnd - 8 && (int) e.position.x <= xEnd + 8)
                {
                    metroExtendTrack = mc.track;
                    metroExtendStartX = (int) e.position.x;
                    metroExtendStartLen = mc.lengthSec;
                }
            }
        }

        const int clipIdx = hitTestClip (e.position.x, e.position.y);

        // botão direito no clipe: janela pequena com Apagar/Duplicar
        // botão direito em área vazia de faixa MIDI: mensagens MIDI no playhead
        if (e.mods.isRightButtonDown() || e.mods.isPopupMenu())
        {
            if (clipIdx >= 0)
            {
                selectedClip = clipIdx;

                if (e.mods.isShiftDown())
                {
                    // Shift + botão direito: inclui esta track na seleção múltipla.
                    selectedTracks.insert (data.clips[(size_t) clipIdx].track);
                    selectedTrack = data.clips[(size_t) clipIdx].track;
                    headerCanvas.repaint();
                }

                showClipContextMenu (clipIdx, e);
                timelineCanvas.repaint();
            }
            else
            {
                const int trackIdx = trackAtY ((int) e.position.y);
                if (isPositiveAndBelow (trackIdx, (int) session.trackDefs.size())
                    && session.trackDefs[(size_t) trackIdx].isMidi)
                    showMidiSendMenu (trackIdx, e);
            }
            return;
        }

        const int clipEdge = (clipIdx >= 0) ? clipEdgeAt (e.position.x, e.position.y) : 0;

        if (clipIdx >= 0 && (clipEdge == 3 || clipEdge == 4))
        {
            // Canto superior: fade-in (início) / fade-out (fim).
            selectedClip = clipIdx;
            fadingClip = clipIdx;
            fadeMode = clipEdge;   // 3=fade-in,4=fade-out
            fadeStartX = (int) e.position.x;

            auto& c = data.clips[(size_t) clipIdx];
            fadeOrig = (clipEdge == 3) ? c.fadeInSec : c.fadeOutSec;

            headerCanvas.repaint();
        }
        else if (clipIdx >= 0 && (clipEdge == 1 || clipEdge == 2))
        {
            // Borda lateral: encurtar/trim. Cria espaço mudo se arrastar para deixar maior.
            selectedClip = clipIdx;
            trimmingClip = clipIdx;
            trimMode = clipEdge;   // 1=esq,2=dir
            trimStartX = (int) e.position.x;

            auto& c = data.clips[(size_t) clipIdx];
            trimOrigPos = c.positionSec;
            trimOrigLen = c.lengthSec;
            trimOrigOffset = c.offsetSec;

            headerCanvas.repaint();
        }
        else if (clipIdx >= 0)
        {
            selectedClip = clipIdx;
            draggingClip = clipIdx;
            dragStartX = e.position.x;
            dragStartPos = data.clips[(size_t) clipIdx].positionSec;

            // Selecionar track do clipe: track única ou múltipla.
            const int t = data.clips[(size_t) clipIdx].track;
            selectedTrack = t;

            // Multi-seleção de CLIPES/pedaços (não só tracks).
            if (e.mods.isShiftDown())
            {
                if (selectedClips.count (clipIdx)) selectedClips.erase (clipIdx);   // Shift toggle
                else selectedClips.insert (clipIdx);
            }
            else if (e.mods.isCommandDown() || e.mods.isCtrlDown())
            {
                if (selectedClips.count (clipIdx)) selectedClips.erase (clipIdx);
                else selectedClips.insert (clipIdx);
            }
            else
            {
                selectedClips = { clipIdx };
            }

            // Shift/Cmd que DESLIGA o clipe clicado: selectedClip acompanha o
            // conjunto (senão o clipe continua "selecionado" no paint e no Delete).
            if (e.mods.isShiftDown() || e.mods.isCommandDown() || e.mods.isCtrlDown())
            {
                if (! selectedClips.count (clipIdx))
                    selectedClip = selectedClips.empty () ? -1 : *selectedClips.begin ();
                else
                    selectedClip = clipIdx;
            }

            if (e.mods.isShiftDown())
            {
                selectedTracks.insert (t);   // Shift: adiciona
            }
            else if (e.mods.isCommandDown() || e.mods.isCtrlDown())
            {
                if (selectedTracks.count (t)) selectedTracks.erase (t);   // Cmd/Ctrl: toggle
                else selectedTracks.insert (t);
            }
            else
            {
                selectedTracks = { t };   // única
            }

            headerCanvas.repaint();
        }
        else
        {
            selectedClip = -1;
            draggingClip = -1;

            if (e.mods.isShiftDown())
            {
                // Shift + clique numa track vazia: adiciona à seleção múltipla.
                const int t = trackAtY ((int) e.position.y);
                if (t >= 0)
                {
                    const int prevTrack = selectedTrack;
                    selectedTrack = t;
                    selectedTracks.insert (t);

                    // Shift range se já havia uma track base.
                    if (prevTrack >= 0 && prevTrack != t)
                    {
                        int a = prevTrack, b = t;
                        if (a > b) std::swap (a, b);
                        for (int k = a; k <= b; ++k) selectedTracks.insert (k);
                    }

                    headerCanvas.repaint();
                }
            }
            else if (e.mods.isLeftButtonDown())
            {
                // Clique + segurar em área vazia: retângulo de seleção (marquee).
                marquee = true;
                marqueeStart = e.position;
                marqueeRect = juce::Rectangle<float> (e.position, e.position);
                // (não move playhead ainda; clique curto move no mouseUp)
            }
            else
            {
                seekFromMouse (e);
            }
        }

        timelineCanvas.repaint();
    };
    timelineCanvas.onMouseDrag = [this] (const juce::MouseEvent& e)
    {
        // Retângulo de seleção (marquee) em área vazia.
        if (marquee)
        {
            marqueeRect = juce::Rectangle<float>::leftTopRightBottom (
                juce::jmin (marqueeStart.x, e.position.x),
                juce::jmin (marqueeStart.y, e.position.y),
                juce::jmax (marqueeStart.x, e.position.x),
                juce::jmax (marqueeStart.y, e.position.y));
            timelineCanvas.repaint();
            return;
        }

        // Criando região arrastando.
        if (creatingRegion)
        {
            regionCreateEnd = secForX (e.position.x);
            timelineCanvas.repaint();
            return;
        }

        // Arrastando região existente.
        if (draggingRegion && draggingRegionIndex >= 0 && draggingRegionIndex < (int) data.regions.size())
        {
            beginEditGesture();
            const double delta = (e.position.x - regionDragStartX) / pixelsPerSecond;
            auto& r = data.regions[(size_t) draggingRegionIndex];

            if (draggingRegionEdge == 1)
            {
                // ajusta início do marcador; não ultrapassa o fim
                r.startSec = juce::jlimit (0.0, r.endSec - 0.01, snapSec (regionDragOrigStart + delta));
                regionDragDelta = 0.0;   // ajuste de borda não move conteúdo aqui
            }
            else if (draggingRegionEdge == 2)
            {
                // ajusta fim do marcador
                r.endSec = juce::jmax (r.startSec + 0.01, snapSec (regionDragOrigEnd + delta));
                regionDragDelta = 0.0;
            }
            else
            {
                // meio: visual; aplica mover tudo no mouseUp
                regionDragDelta = delta;
            }

            timelineCanvas.repaint();
            return;
        }

        // Gesto no envelope de tempo: arrastar (antes do clique longo) cria
        // uma seleção livre do trecho; clique curto continua movendo o playhead.
        if (tempoSelecting)
        {
            updateTempoSelectionDrag ((int) e.position.x);
            return;
        }

        if (tempoPressed)
        {
            if (std::abs ((int) e.position.x - tempoPressX) > 4
                 || std::abs ((int) e.position.y - tempoPressY) > 4)
            {
                tempoPressed = false;
                tempoLongPressDone = true;
                beginTempoSelectionDrag (tempoPressX);
                updateTempoSelectionDrag ((int) e.position.x);
            }

            return;
        }

        if (tempoLongPressDone && (int) e.position.y < tracksTop())
            return;

        // METRONOMO extend drag: estende conforme tempo (+regenera); arrastar até onde necessário
        // HORIZONTAL METRONOME LINE drag: mover linha verticalmente
        if (draggingMetroLine)
        {
            metroLineY = juce::jlimit ((double) tempoTop() + 4.0, (double) tracksTop() - 4.0,
                                       e.position.y - 1.5);
            timelineCanvas.repaint();
            return;
        }

        if (metroExtendTrack >= 0)
        {
            beginEditGesture();
            const double deltaSec = ((int) e.position.x - metroExtendStartX) / pixelsPerSecond;
            const double newLen = juce::jmax (0.1, metroExtendStartLen + deltaSec);
            extendMetronome (metroExtendTrack, newLen);   // regenera WAV + ajusta;
            return;
        }

        // Trim lateral: encurtar/ajustar; arrastar para deixar maior cria ESPAÇO MUDO.
        if (trimmingClip >= 0 && trimmingClip < (int) data.clips.size())
        {
            beginEditGesture();
            auto& c = data.clips[(size_t) trimmingClip];
            const double delta = (e.position.x - trimStartX) / pixelsPerSecond;
            const double rate = (c.playRate == 0.0) ? 1.0 : c.playRate;

            if (trimMode == 2)
            {
                // borda direita: aumentar lengthSec = espaço mudo; reduzir = encurtar
                const double newEnd = snapSec (trimOrigPos + trimOrigLen + delta);
                c.lengthSec = juce::jmax (0.01, newEnd - trimOrigPos);
            }
            else
            {
                // borda esquerda: move início; ajusta offset + length
                const double newPos = snapSec (juce::jmax (0.0, trimOrigPos + delta));
                const double shift = newPos - trimOrigPos;
                c.positionSec = newPos;
                c.lengthSec   = juce::jmax (0.01, trimOrigLen - shift);
                c.offsetSec   = trimOrigOffset + shift * rate;
            }

            timelineCanvas.repaint();
            rulerCanvas.repaint();
            return;
        }

        // Fade-in (canto sup-esq) / Fade-out (canto sup-dir).
        if (fadingClip >= 0 && fadingClip < (int) data.clips.size())
        {
            beginEditGesture();
            auto& c = data.clips[(size_t) fadingClip];
            const double delta = (e.position.x - fadeStartX) / pixelsPerSecond;

            if (fadeMode == 3)   // fade-in: arrastar para direita aumenta
                c.fadeInSec  = juce::jlimit (0.0, c.lengthSec, fadeOrig + delta);
            else                 // fade-out: arrastar para esquerda aumenta
                c.fadeOutSec = juce::jlimit (0.0, c.lengthSec, fadeOrig - delta);

            timelineCanvas.repaint();
            return;
        }

        if (draggingClip >= 0 && draggingClip < (int) data.clips.size())
        {
            beginEditGesture();
            double newPos = dragStartPos + (e.position.x - dragStartX) / pixelsPerSecond;
            newPos = snapSec (juce::jmax (0.0, newPos));   // GRID snap ao marcador
            const int targetTrack = trackAtY ((int) e.position.y);   // arrastar para outra track
            moveClip (draggingClip, newPos, targetTrack);
        }
        else
        {
            seekFromMouse (e);
        }
    };
    timelineCanvas.onMouseMove = [this] (const juce::MouseEvent& e)
    {
        const int py = (int) e.position.y;
        const bool overMetroLine = metroLineY >= 0.0
                                      && py >= (int) metroLineY - 6
                                      && py <= (int) metroLineY + 6;

        if (overMetroLine)
        {
            timelineCanvas.setMouseCursor (juce::MouseCursor::IBeamCursor);
            return;
        }

        // Nó de tempo: mãozinha para indicar Shift+clique / edição.
        if (py >= tempoTop() && py < tracksTop() && tempoNodeAtX ((int) e.position.x) >= 0)
        {
            timelineCanvas.setMouseCursor (juce::MouseCursor::PointingHandCursor);
            return;
        }

        // Faixa de regiões fixa no topo: perto do marcador início/fim -> left-right.
        const int markerVy = juce::jmax (0, timelineViewport.getViewPositionY());
        if (py >= markerVy && py < markerVy + markerLaneH)
        {
            if (regionEdgeAt ((int) e.position.x, py - markerVy) != 0)
                timelineCanvas.setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            else
                timelineCanvas.setMouseCursor (juce::MouseCursor::NormalCursor);
            return;
        }

        // Bordas de clipe de áudio: trim (left-right) e fade-in/out (canto superior).
        const int edge = clipEdgeAt (e.position.x, e.position.y);

        if (edge == 1 || edge == 2)
            timelineCanvas.setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);   // encolher/ajustar lateral
        else if (edge == 3 || edge == 4)
            timelineCanvas.setMouseCursor (juce::MouseCursor::CrosshairCursor);          // barra p/ fade-in/fade-out
        else
            timelineCanvas.setMouseCursor (juce::MouseCursor::NormalCursor);
    };

    timelineCanvas.onMouseUp = [this] (const juce::MouseEvent& e)
    {
        // Fim do retângulo de seleção: seleciona todas as tracks dentro.
        if (marquee)
        {
            const bool tiny = marqueeRect.getWidth() < 3.0f && marqueeRect.getHeight() < 3.0f;
            marquee = false;

            if (tiny)
            {
                // clique curto em área vazia: só move playhead
                seekFromMouse (e);
            }
            else
            {
                selectedTracks.clear();
                const int n = (int) session.trackDefs.size();

                for (int i = 0; i < n; ++i)
                {
                    const float ty = (float) trackY (i);
                    const float th = (float) trackHeight ((size_t) i);
                    juce::Rectangle<float> trackRect (0.0f, ty, (float) timelineCanvas.getWidth(), th);

                    if (marqueeRect.intersects (trackRect))
                    {
                        selectedTracks.insert (i);
                        selectedTrack = i;
                    }
                }

                headerCanvas.repaint();
            }

            timelineCanvas.repaint();
            return;
        }

        // Fim de criação de região.
        if (creatingRegion)
        {
            regionCreateEnd = secForX (e.position.x);
            const double a = regionCreateStart, b = regionCreateEnd;
            creatingRegion = false;
            beginEditGesture();
            addRegion (a, b);
            timelineCanvas.repaint();
            return;
        }

        // Fim de arrastar região: aplica movimento a tudo + BPM dentro.
        if (draggingRegion && draggingRegionIndex >= 0)
        {
            const int idx = draggingRegionIndex;
            const int edge = draggingRegionEdge;
            const double delta = regionDragDelta;
            draggingRegion = false; draggingRegionIndex = -1; regionDragDelta = 0.0; draggingRegionEdge = -1;

            if (idx < (int) data.regions.size())
            {
                if (! gestureChanged)
                {
                    // clique sem arrasto: nada mudou (sem passo de undo)
                }
                else if (edge == 1 || edge == 2)
                {
                    // ajuste de marcador início/fim (já aplicado ao vivo); notifica
                    timelineCanvas.repaint();
                    notifyProjectChanged();
                }
                else
                {
                    const double s0 = data.regions[(size_t) idx].startSec;
                    const double e0 = data.regions[(size_t) idx].endSec;
                    // meio: move região inteira + tudo dentro + BPM
                    moveRange (s0, e0, delta);
                    data.regions[(size_t) idx].startSec = juce::jmax (0.0, s0 + delta);
                    data.regions[(size_t) idx].endSec   = juce::jmax (0.0, e0 + delta);
                    timelineCanvas.repaint();
                    notifyProjectChanged();
                }
            }

            return;
        }

        // Fim da seleção livre do trecho de tempo.
        if (tempoSelecting)
        {
            tempoSelecting = false;

            if (tempoSelEndSec - tempoSelStartSec > 0.01)
            {
                hasTempoSelection = true;
                tempoMarkInSec = -1.0;
                notifyTempoSelectionChanged();
            }
            else
            {
                hasTempoSelection = false;
                tempoMarkInSec = -1.0;
                tempoSelStartSec = tempoSelEndSec = tempoSelAnchorSec = 0.0;
                seekFromMouse (e);
            }

            timelineCanvas.repaint();
            return;
        }

        // Fim do gesto no envelope de tempo.
        if (tempoPressed || tempoLongPressDone)
        {
            const bool curto = tempoPressed && ! tempoLongPressDone;

            tempoPressed = false;
            tempoLongPressDone = false;

            if (curto)
                seekFromMouse (e);

            timelineCanvas.repaint();
            return;
        }

        if (metroExtendTrack >= 0) { metroExtendTrack = -1; }
        // Reset metro line drag state on release
        draggingMetroLine = false;
        metroLineTrack = -1;
        // resto onMouseUp...
        draggingClip = -1;
        trimmingClip = -1;   // fim trim lateral
        fadingClip = -1;     // fim fade
        timelineCanvas.repaint();
        if (gestureChanged)
            notifyProjectChanged();
    };

    session.addChangeListener (this);
    rebuildHeaders();
    rebuildBars();
}

inline ArrangeView::~ArrangeView()
{
    stopTimer();   // timer visual da waveform ao vivo
    session.removeChangeListener (this);
}

//==============================================================================
inline void ArrangeView::setProject (const Project::Data& d)
{
    data = d;
    playheadSec = 0.0;
    selectedTrack = 0;
    selectedTracks.clear();        // seleção do projeto anterior não vale neste
    selectedClip = -1;
    selectedClips.clear();
    savedTrackHeights.clear();     // F restauraria alturas do projeto anterior

    // Seleção de tempo é efêmera: não atravessa a troca de projeto.
    hasTempoSelection = false;
    tempoSelecting = false;
    tempoMarkInSec = -1.0;
    tempoSelStartSec = tempoSelEndSec = tempoSelAnchorSec = 0.0;

    // Projeto trocado/salvo: o take congelado não pertence mais a esta
    // timeline (se gravando, mantém o ao vivo intacto).
    if (! liveRecording)
    {
        frozenLiveRecording = false;
        liveRecordTrack = -1;
        liveRecordTracks.clear();
        liveScratchMin.clear();
        liveScratchMax.clear();
    }

    String info = data.name + "   " + juce::String ((int) data.tracks.size()) + " faixas, "
                    + juce::String ((int) data.clips.size()) + " clipes";

    if (data.missingMediaCount() > 0)
        info << "   (" << data.missingMediaCount() << " mídias ausentes)";

    titleLabel.setText (info, juce::dontSendNotification);
    relinkButton.setEnabled (data.missingMediaCount() > 0);

    if (session.trackDefs.size() != data.tracks.size())
        rebuildHeaders();

    rebuildThumbnails();
    rebuildBars();
    rebuildHeaders();

    timelineViewport.setViewPosition (0, 0);
    headerViewport.setViewPosition (0, 0);
    updateCanvasSizes();
    repaint();
}

inline void ArrangeView::refreshFromSession()
{
    syncing = true;

    for (size_t i = 0; i < session.trackDefs.size() && i < widgets.size(); ++i)
    {
        auto& d = session.trackDefs[i];
        auto& w = *widgets[i];

        if (w.name != nullptr && ! w.editingName)   // não atropela edição em andamento
            w.name->setText (d.name, false);

        if (w.arm != nullptr)  w.arm->setToggleState (d.isFolder ? folderAllArmed ((int) i) : d.armed, juce::dontSendNotification);
        if (w.mute != nullptr) w.mute->setToggleState (d.isFolder ? folderAllMuted ((int) i) : d.muted, juce::dontSendNotification);
        if (w.solo != nullptr) w.solo->setToggleState (d.solo, juce::dontSendNotification);

        if (w.io != nullptr)
            w.io->setTooltip (ioSummaryFor ((int) i));

        if (w.volume != nullptr)
            w.volume->setValue (d.volumeDb, juce::dontSendNotification);

        if (w.volLabel != nullptr)
            w.volLabel->setText (formatVolumeDb (d.volumeDb), juce::dontSendNotification);

        if (i < data.tracks.size())
        {
            data.tracks[i].name = d.name;
            data.tracks[i].muted = d.muted;
            data.tracks[i].solo = d.solo;
            data.tracks[i].volumeDb = d.volumeDb;
            data.tracks[i].inputMetronome = d.inputMetronome;
            data.tracks[i].isFolder = d.isFolder;
            data.tracks[i].folderId = d.folderId;
            data.tracks[i].folderCollapsed = d.folderCollapsed;
            data.tracks[i].inputChannel = d.inputChannel;
            data.tracks[i].outputChannel = d.outputChannel;
        }
    }

    syncing = false;

    for (auto& d : session.trackDefs)
        if (d.takeFile.existsAsFile())
            ensureThumb (d.takeFile.getFullPathName());

    timelineCanvas.repaint();
    headerCanvas.repaint();
}

// Assinatura (hash FNV-1a) de tudo que a ArrangeView desenha via
// changeListenerCallback: cabeçalhos das faixas + grade de compassos. Estável
// durante o play (o OSC mexe em canais do mixer, não em tracks/tempo); muda em
// qualquer edição real de faixa ou de tempo.
inline juce::uint64 ArrangeView::arrangeSignature() const
{
    juce::uint64 sig = 1469598103934665603ull;

    auto mix = [&sig] (juce::uint64 v)
    {
        sig ^= v + 0x9e3779b97f4a7c15ull + (sig << 6) + (sig >> 2);
    };

    auto mixD = [&mix] (double v)
    {
        mix ((juce::uint64) (juce::int64) std::llround (v * 1000.0));   // precisão 1/1000
    };

    mix ((juce::uint64) session.trackDefs.size());

    for (const auto& d : session.trackDefs)
    {
        mix ((juce::uint64) (juce::uint32) d.name.hashCode());
        mix (d.armed ? 1ull : 0ull);
        mix (d.muted ? 1ull : 0ull);
        mix (d.solo ? 1ull : 0ull);
        mix (d.isFolder ? 1ull : 0ull);
        mix (d.folderCollapsed ? 1ull : 0ull);
        mix ((juce::uint64) d.folderId);
        mix ((juce::uint64) d.inputChannel);
        mix ((juce::uint64) d.outputChannel);
        mix (d.isMetronome ? 1ull : 0ull);
        mix (d.inputMetronome ? 1ull : 0ull);
        mix (d.isMidi ? 1ull : 0ull);
        mixD (d.volumeDb);
        mix ((juce::uint64) (juce::uint32) d.takeFile.getFullPathName().hashCode());
        mix ((juce::uint64) d.midiOutput * 17ull + (juce::uint64) d.midiChannel);
        mix ((juce::uint64) d.midiInputChannel * 19ull + (d.midiThru ? 1ull : 0ull));
        mix (d.midiInputAllSources ? 1ull : 0ull);
        mix ((juce::uint64) d.midiOutputId.hashCode());
        mix ((juce::uint64) d.midiInputId.hashCode());
        mix ((juce::uint64) d.midiSendMessages.size());
        mix ((juce::uint64) d.sceneTriggers.size());

        for (const auto& trig : d.sceneTriggers)
        {
            mixD (trig.timeSec);
            mix ((juce::uint64) trig.scene);
        }
    }

    mix ((juce::uint64) data.tempoMap.size());
    mixD (data.bpm);
    mix ((juce::uint64) data.numerator * 131ull + (juce::uint64) data.denominator);

    for (const auto& p : data.tempoMap)
    {
        mixD (p.timeSec);
        mixD (p.bpm);
        mix ((juce::uint64) p.numerator * 31ull + (juce::uint64) p.denominator);
    }

    // totalSeconds()/rebuildBars() dependem da duração dos clipes+regiões.
    mixD (data.lengthSeconds());

    return sig;
}

inline void ArrangeView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // Só reconstrói se algo que ESTA view desenha mudou (faixas ou tempo).
    // Durante o play, updates OSC dos canais do mixer disparam sendChangeMessage
    // com frequência, mas não tocam em tracks/tempo — rebuildar cabeçalhos e a
    // grade de ~3000 compassos a cada um deles saturava a thread de mensagens e
    // a área das tracks travava. A assinatura pula o rebuild quando nada mudou.
    const juce::uint64 sig = arrangeSignature();

    if (haveArrangeSig && sig == lastArrangeSig)
        return;

    haveArrangeSig = true;
    lastArrangeSig = sig;

    if (session.trackDefs.size() != widgets.size())
        rebuildHeaders();
    else
        refreshFromSession();

    rebuildBars();
}

//==============================================================================
inline int ArrangeView::trackHeight (size_t i) const
{
    if (isHiddenByCollapsedFolder (i))
        return 0;

    if (i < data.tracks.size())
        return (int) juce::jlimit ((double) minTrackH, (double) maxTrackH, data.tracks[i].height);

    return kDefaultTrackH;
}

inline int ArrangeView::trackY (int index) const
{
    int y = tracksTop();

    for (int i = 0; i < index && i < (int) session.trackDefs.size(); ++i)
        y += trackHeight ((size_t) i);

    return y;
}

inline int ArrangeView::totalTracksHeight() const
{
    int y = tracksTop();

    for (size_t i = 0; i < session.trackDefs.size(); ++i)
        y += trackHeight (i);

    return y;
}

inline double ArrangeView::totalSeconds() const
{
    // Piso longo: a grade/metrônomo continua por todo o projeto (e além),
    // em vez de parar no 16º compasso de um projeto vazio.
    // Mínimo de 3000 compassos (numerados na régua), convertido pelo tempo inicial.
    double bpm = juce::jmax (1.0, data.bpm);
    int num = juce::jmax (1, data.numerator);

    if (! data.tempoMap.empty())
    {
        bpm = juce::jmax (1.0, data.tempoMap.front().bpm);
        num = juce::jmax (1, data.tempoMap.front().numerator);
    }

    const double barDur = (double) num * 60.0 / bpm;
    const double minBarsSec = 3000.0 * barDur + 60.0;

    return juce::jmax (600.0, minBarsSec, data.lengthSeconds() + 5.0);
}

// Todas as regiões cabem na largura da timeline mesmo no zoom mínimo?
// (critério da seta/sidebar; usa a largura SEM a sidebar p/ não oscilar)
inline bool ArrangeView::regionsFitAtMinZoom() const
{
    if (data.regions.empty())
        return true;

    double lastEnd = 0.0;
    for (auto& r : data.regions)
        lastEnd = juce::jmax (lastEnd, r.endSec);

    const int availW = juce::jmax (0, getWidth() - headerWidth);
    return lastEnd * kMinPixelsPerSecond <= (double) availW;
}

inline int ArrangeView::regionIndexAtSec (double sec) const
{
    for (size_t i = 0; i < data.regions.size(); ++i)
        if (sec >= data.regions[i].startSec && sec < data.regions[i].endSec)
            return (int) i;

    return -1;
}

inline void ArrangeView::updateRegionSidebarSnapshot()
{
    std::vector<RegionSidebarComponent::Row> rows;
    const auto& regs = data.regions;

    // Mesma derivação do Modo Show: setlist (ids) primeiro, faltantes depois.
    std::vector<int> order;

    for (int id : data.setlist)
        for (size_t i = 0; i < regs.size(); ++i)
            if (regs[i].id == id)
            {
                order.push_back ((int) i);
                break;
            }

    for (size_t i = 0; i < regs.size(); ++i)
        if (std::find (order.begin(), order.end(), (int) i) == order.end())
            order.push_back ((int) i);

    for (int idx : order)
    {
        const auto& r = regs[(size_t) idx];
        RegionSidebarComponent::Row row;
        row.regionIndex = idx;
        row.name = r.name.isNotEmpty() ? r.name : (juce::String::fromUTF8 ("Região ") + juce::String (idx + 1));
        row.startSec = r.startSec;
        row.endSec = r.endSec;
        row.colour = (juce::uint32) r.colour;
        row.averageBpm = data.averageBpmInRange (r.startSec, r.endSec, r.bpm);
        rows.push_back (row);
    }

    regionSidebar.setRowsIfChanged (std::move (rows));
    regionSidebar.setCurrentRegion (regionIndexAtSec (playheadSec));
}

inline void ArrangeView::refreshRegionSidebarOrder()
{
    updateRegionSidebarSnapshot();
}

inline void ArrangeView::setHeaderWidth (int w)
{
    const int clamped = juce::jlimit (minHeaderWidth(), kHeaderWMax, w);

    if (clamped == headerWidth)
        return;

    headerWidth = clamped;
    resized();
}

inline int ArrangeView::longestTrackNameWidth() const
{
    // Maior nome de track na fonte do campo de nome (12pt).
    // O getStringWidth submede vs o desenho do TextEditor (~1.35x): margem calibrada.
    const juce::Font nameFont (12.0f);
    int longest = 0;

    for (const auto& td : session.trackDefs)
        longest = juce::jmax (longest, nameFont.getStringWidth (td.name));

    return (int) std::round ((double) longest * 1.35) + 4;
}

inline int ArrangeView::nameFieldWidthFor (const juce::String& name) const
{
    // Mesma calibragem de longestTrackNameWidth: getStringWidth submede vs o editor (~1.35x).
    return (int) std::round ((double) juce::Font (12.0f).getStringWidth (name) * 1.35) + 12;
}

inline int ArrangeView::standardNameFieldWidth() const
{
    // Padrão único de 20 caracteres, tomando "DIRECAO NARRADA" (15) como referência de medida.
    const int ref15 = nameFieldWidthFor (juce::String::fromUTF8 ("DIRECAO NARRADA"));
    return (int) std::round ((double) (ref15 - 12) * 20.0 / 15.0) + 12;
}

inline int ArrangeView::minHeaderWidth() const
{
    // Recolher até caber só o maior nome: padding/nº (24) + nome + VU/borda (12).
    // Piso real é a linha de botões do modo recolhido (R/M/S/IO em offsets fixos,
    // filho indentado +18): abaixo disso o IO fica cortado e inclicável.
    const int byName = 24 + longestTrackNameWidth() + 6 + 12;
    const int byButtons = 24 + 18 + 72 + 38 + 6;
    return juce::jmin (kHeaderWMax, juce::jmax (byName, byButtons));
}

inline int ArrangeView::headerButtonsFitWidth() const
{
    // A partir daqui nome + R/M/S/IO cabem na mesma linha (modo normal);
    // abaixo disso os botões descem para a linha de baixo (modo recolhido).
    return juce::jmin (kHeaderWMax, 24 + longestTrackNameWidth() + 4 + 110 + 12);
}

inline double ArrangeView::xForSec (double sec) const
{
    return sec * pixelsPerSecond;
}

inline double ArrangeView::secForX (double x) const
{
    return juce::jmax (0.0, x / juce::jmax (1.0, pixelsPerSecond));
}

inline void ArrangeView::setTrackHeight (int i, int h)
{
    if (i < 0 || i >= (int) session.trackDefs.size()) return;

    const int clamped = juce::jlimit (minTrackH, maxTrackH, h);

    // garantir data.tracks sincronizado com session.trackDefs (TODAS as tracks redimensionáveis)
    if (data.tracks.size() < session.trackDefs.size())
    {
        const size_t old = data.tracks.size();
        data.tracks.resize (session.trackDefs.size());
        for (size_t k = old; k < data.tracks.size(); ++k)
            data.tracks[k].name = session.trackDefs[k].name;
    }

    if (i < (int) data.tracks.size())
        data.tracks[(size_t) i].height = (double) clamped;

    rebuildHeaders();
    rebuildBars();
    updateCanvasSizes();
    timelineCanvas.repaint();
    headerCanvas.repaint();
}

inline void ArrangeView::askAddNovaTracks()
{
    // pergunta quantas tracks adicionar (modal async). entrada=nº da track; passar dos 16 -> OFF
    auto aw = std::make_unique<juce::AlertWindow> (juce::String::fromUTF8 ("Nova Track"),
                                                   juce::String::fromUTF8 ("Quantas tracks adicionar?"),
                                                   juce::AlertWindow::QuestionIcon);
    aw->addTextEditor ("n", "1", juce::String::fromUTF8 ("nº tracks"), false);
    aw->addButton ("OK", 1);
    aw->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    auto* raw = aw.release();
    raw->enterModalState (true,
        juce::ModalCallbackFunction::create ([this, raw] (int result)
        {
            if (result == 1)
            {
                const int count = juce::jmax (1, raw->getTextEditorContents ("n").getIntValue());
                addNovaTracks (count);   // entrada=nº track; >16 in/out OFF;
            }
            delete raw;
        }),
        true);   // deleteWhenDismissed=false; deletamos no callback
}

// adiciona `count` novas tracks. entrada=nº da track; output master se <=16, senão OFF; kInputOff/kOutputOff.
inline void ArrangeView::addNovaTracks (int count)
{
    if (onBeforeEdit) onBeforeEdit();   // undo: snapshot antes de adicionar faixas

    for (int n = 0; n < count; ++n)
    {
        const int trackIndex = (int) session.trackDefs.size();   // nº da track (0-based interno)
        const int trackNum   = trackIndex + 1;                   // nº da track humano (1-based)

        // entrada SEMPRE de acordo com nº da track; passar dos 16 -> kInputOff
        const int inCh  = (trackNum - 1 < 16) ? (trackNum - 1) : Session::TrackDef::kInputOff;   // kInputOff=-1
        // saída: kOutputMaster; passar dos 16 -> kOutputOff=-2 (sem seleção)
        const int outCh = (trackNum - 1 < 16) ? Session::TrackDef::kOutputMaster : Session::TrackDef::kOutputOff;   // kOutputMaster=-1 / kOutputOff=-2

        session.addTrackDef ("Faixa " + juce::String (trackNum), inCh, outCh);
        session.trackDefs.back().inputChannel  = inCh;     // garante
        session.trackDefs.back().outputChannel = outCh;    //

        Project::Track t;
        t.name = session.trackDefs.back().name;
        t.inputChannel = inCh;
        t.outputChannel = outCh;
        t.height = kDefaultTrackH;
        data.tracks.push_back (t);
    }

    rebuildHeaders(); rebuildBars(); updateCanvasSizes();
    session.sendChangeMessage();
}

inline void ArrangeView::duplicateSelectedTracks()
{
    if (onBeforeEdit) onBeforeEdit();

    std::vector<int> idx (selectedTracks.begin(), selectedTracks.end());
    std::sort (idx.rbegin(), idx.rend());

    for (int trackIndex : idx)
    {
        if (trackIndex < 0 || trackIndex >= (int) session.trackDefs.size()) continue;
        const int newIndex = trackIndex + 1;

        auto copy = session.trackDefs[(size_t) trackIndex]; copy.armed=false; copy.name += " (cópia)";
        session.trackDefs.insert (session.trackDefs.begin()+newIndex, copy);
        Project::Track p; if (trackIndex < (int) data.tracks.size()) p = data.tracks[(size_t) trackIndex];
        p.armed=false; p.name += " (cópia)"; p.isMetronome=false; data.tracks.insert (data.tracks.begin()+newIndex, p);

        for (auto& c : data.clips) if (c.track >= newIndex) c.track += 1;
        std::vector<Project::Clip> cl;
        for (auto& c : data.clips) if (c.track == trackIndex) { Project::Clip cc=c; cc.track=newIndex; cl.push_back(cc); }
        for (auto& cc : cl) data.clips.push_back (cc);

        // Inserção em newIndex desloca seleção/alturas em/after dela
        {
            std::set<int> sel;
            for (int t : selectedTracks) sel.insert (t >= newIndex ? t + 1 : t);
            selectedTracks = std::move (sel);
        }

        if (selectedTrack >= newIndex) selectedTrack += 1;

        if (! savedTrackHeights.empty())
        {
            const int h = (int) trackHeight ((size_t) newIndex);

            if (newIndex < (int) savedTrackHeights.size())
                savedTrackHeights.insert (savedTrackHeights.begin() + newIndex, h);
            else
                savedTrackHeights.push_back (h);
        }
    }

    rebuildHeaders(); rebuildBars(); updateCanvasSizes(); session.sendChangeMessage();
}

inline void ArrangeView::updateHeaderDragTargets (int y)
{
    headerTrackInsertIndex = -1;
    headerTrackMergeTarget = -1;

    const int n = (int) session.trackDefs.size();

    if (y < tracksTop())
    {
        headerTrackInsertIndex = 0;
        return;
    }

    int top = tracksTop();

    for (int i = 0; i < n; ++i)
    {
        const int th = trackHeight ((size_t) i);
        const int rel = y - top;

        if (rel >= 0 && rel < th)
        {
            const int edge = 8;

            if (rel < edge)
                headerTrackInsertIndex = i;
            else if (rel >= th - edge)
                headerTrackInsertIndex = i + 1;
            else if (headerTrackDragMulti)
                headerTrackInsertIndex = i;   // bloco: insere antes da faixa sob o mouse
            else if (i != headerTrackDragSource)
                headerTrackMergeTarget = i;   // sobre outra faixa: mesclar
            else
                headerTrackInsertIndex = i;   // sobre si mesma: sem efeito

            return;
        }

        top += th;
    }

    headerTrackInsertIndex = n;   // abaixo da última faixa
}

inline void ArrangeView::syncDataTracksSize()
{
    const int n = (int) session.trackDefs.size();

    while ((int) data.tracks.size() < n)
    {
        const int idx = (int) data.tracks.size();
        Project::Track t;
        t.name = (idx < (int) session.trackDefs.size()) ? session.trackDefs[(size_t) idx].name : juce::String();
        t.height = (double) kDefaultTrackH;
        data.tracks.push_back (t);
    }

    if ((int) data.tracks.size() > n)
        data.tracks.resize ((size_t) n);
}

inline void ArrangeView::applyTrackOrder (const std::vector<int>& newOrder)
{
    const int n = (int) session.trackDefs.size();

    if ((int) newOrder.size() != n)
        return;

    syncDataTracksSize();

    std::vector<Session::TrackDef> newDefs;
    std::vector<Project::Track> newTracks;
    std::vector<int> oldToNew ((size_t) n, -1);
    newDefs.reserve ((size_t) n);
    newTracks.reserve ((size_t) n);

    for (int pos = 0; pos < n; ++pos)
    {
        const int old = newOrder[(size_t) pos];
        oldToNew[(size_t) old] = pos;
        newDefs.push_back (session.trackDefs[(size_t) old]);
        newTracks.push_back (data.tracks[(size_t) old]);
    }

    session.trackDefs = std::move (newDefs);
    data.tracks = std::move (newTracks);

    for (auto& c : data.clips)
        if (c.track >= 0 && c.track < n)
            c.track = oldToNew[(size_t) c.track];

    if (selectedTrack >= 0 && selectedTrack < n)
        selectedTrack = oldToNew[(size_t) selectedTrack];

    std::set<int> sel;
    for (int t : selectedTracks)
        if (t >= 0 && t < n)
            sel.insert (oldToNew[(size_t) t]);

    selectedTracks = std::move (sel);
    savedTrackHeights.clear();

    rebuildHeaders(); rebuildBars(); updateCanvasSizes();
    session.sendChangeMessage();
    notifyProjectChanged();
}

inline void ArrangeView::moveTrackTo (int from, int insertIndex)
{
    moveTrackSet ({ from }, insertIndex);
}

inline void ArrangeView::moveTrackSet (std::vector<int> froms, int insertIndex)
{
    const int n = (int) session.trackDefs.size();

    if (n == 0)
        return;

    std::sort (froms.begin (), froms.end ());
    froms.erase (std::unique (froms.begin (), froms.end ()), froms.end ());

    // Pasta na seleção arrasta seus filhos junto (o bloco inteiro).
    std::set<int> setIdx (froms.begin (), froms.end ());

    for (int f : froms)
    {
        if (f < 0 || f >= n || ! session.trackDefs[(size_t) f].isFolder)
            continue;

        const int fid = session.trackDefs[(size_t) f].folderId;

        for (int i = 0; i < n; ++i)
            if (! session.trackDefs[(size_t) i].isFolder && session.trackDefs[(size_t) i].folderId == fid)
                setIdx.insert (i);
    }

    // Metrônomo fica de fora (exceto no arrasto solo dele: só reordena).
    std::vector<int> movable;

    for (int i : setIdx)
    {
        if (i < 0 || i >= n)
            continue;

        const auto& td = session.trackDefs[(size_t) i];

        if (td.isMetronome || td.inputMetronome)
            continue;

        movable.push_back (i);
    }

    if (movable.empty ())
    {
        if (froms.size () == 1 && froms[0] >= 0 && froms[0] < n)
            movable = froms;   // arrasto solo do metrônomo
        else
            return;
    }

    std::sort (movable.begin (), movable.end ());
    insertIndex = juce::jlimit (0, n, insertIndex);

    // Pasta de destino pela vizinhança anterior (lista original):
    // anterior é pasta -> entra nela; é filho -> entra na mesma; senão sai (top-level).
    // Exceção: soltar na borda inferior de pasta RECOLHIDA (ou logo após um filho
    // escondido dela) é "depois da pasta", não "primeiro filho invisível".
    int targetFolderId = insertIndex > 0 ? session.trackDefs[(size_t) (insertIndex - 1)].folderId : -1;

    if (insertIndex > 0)
    {
        const int pred = insertIndex - 1;
        const auto& pd = session.trackDefs[(size_t) pred];

        if ((pd.isFolder && pd.folderCollapsed) || isHiddenByCollapsedFolder ((size_t) pred))
            targetFolderId = -1;
    }

    const bool hasFolderInSet = std::any_of (movable.begin (), movable.end (),
                                             [this] (int i) { return session.trackDefs[(size_t) i].isFolder; });

    const std::set<int> movableSet (movable.begin (), movable.end ());
    std::vector<int> rest;

    for (int i = 0; i < n; ++i)
        if (! movableSet.count (i))
            rest.push_back (i);

    // Destino nas coordenadas da lista restante.
    int dest = insertIndex;
    for (int i : movable)
        if (i < insertIndex)
            --dest;

    dest = juce::jlimit (0, (int) rest.size (), dest);
    int effectiveFolderId = targetFolderId;

    if (hasFolderInSet && targetFolderId > 0 && ! movableSet.count (folderIndexById (targetFolderId)))
    {
        // Bloco com pasta caindo dentro de outra pasta: pousa DEPOIS do bloco dela, fora dela.
        int posInRest = -1;

        for (int i = 0; i < (int) rest.size (); ++i)
            if (rest[(size_t) i] == folderIndexById (targetFolderId))
            {
                posInRest = i;
                break;
            }

        if (posInRest >= 0)
        {
            int end = posInRest + 1;

            while (end < (int) rest.size ()
                   && ! session.trackDefs[(size_t) rest[(size_t) end]].isFolder
                   && session.trackDefs[(size_t) rest[(size_t) end]].folderId == targetFolderId)
                ++end;

            dest = end;
            effectiveFolderId = -1;
        }
    }

    std::vector<int> order;
    order.reserve ((size_t) n);

    for (int i = 0; i < dest; ++i) order.push_back (rest[(size_t) i]);
    for (int i : movable) order.push_back (i);
    for (size_t i = (size_t) dest; i < rest.size (); ++i) order.push_back (rest[i]);

    // Filiação nova aplicada ANTES do gather (ele usa os folderIds atuais):
    // assim filho que SAI não é puxado de volta p/ dentro da pasta, e quem
    // ENTRA cai no slot exato do drop. Filhos de pasta movida junto mantêm a
    // pasta (senão arrastar a pasta esvaziava os filhos). O undo fotografa o
    // estado restaurado logo abaixo, antes de reaplicar a filiação.
    std::set<int> movedFolderIds;

    for (int i : movable)
        if (session.trackDefs[(size_t) i].isFolder)
            movedFolderIds.insert (session.trackDefs[(size_t) i].folderId);

    struct FolderChange { int index, oldId, newId; };
    std::vector<FolderChange> changes;

    for (int i : movable)
    {
        const auto& td = session.trackDefs[(size_t) i];

        if (td.isFolder || td.isMetronome || td.inputMetronome)
            continue;

        if (movedFolderIds.count (td.folderId) != 0)
            continue;

        if (td.folderId != effectiveFolderId)
            changes.push_back ({ i, td.folderId, effectiveFolderId });
    }

    const bool folderChange = ! changes.empty();

    syncDataTracksSize();

    auto setFolderIds = [&] (bool restore)
    {
        for (auto& c : changes)
        {
            const int v = restore ? c.oldId : c.newId;
            session.trackDefs[(size_t) c.index].folderId = v;

            if (c.index < (int) data.tracks.size ())
                data.tracks[(size_t) c.index].folderId = v;
        }
    };

    setFolderIds (false);
    std::vector<int> gathered = gatherFolderChildren (order);   // com a filiação nova

    bool identity = true;
    for (int i = 0; i < n; ++i)
        if (gathered[(size_t) i] != i)
        {
            identity = false;
            break;
        }

    if (identity && ! folderChange)
    {
        setFolderIds (true);   // nada mudou de fato: desfaz por segurança e sai
        return;
    }

    setFolderIds (true);            // volta ao estado anterior p/ o snapshot de undo
    if (onBeforeEdit) onBeforeEdit();   // undo (um passo só)
    setFolderIds (false);           // reaplica a filiação nova
    applyTrackOrder (gathered);
}

inline void ArrangeView::moveSelectedTracksToFolder (int folderIdx)
{
    if (folderIdx < 0 || folderIdx >= (int) session.trackDefs.size ())
        return;

    const auto& fd = session.trackDefs[(size_t) folderIdx];

    if (! fd.isFolder)
        return;

    const int fid = fd.folderId;

    std::vector<int> movable;

    for (int i : selectedTracks)
    {
        if (i < 0 || i >= (int) session.trackDefs.size ())
            continue;

        const auto& td = session.trackDefs[(size_t) i];

        if (td.isFolder || td.isMetronome || td.inputMetronome)
            continue;

        if (td.folderId == fid)
            continue;   // já está nesta pasta

        movable.push_back (i);
    }

    if (movable.empty ())
        return;

    std::sort (movable.begin (), movable.end ());

    if (onBeforeEdit) onBeforeEdit();   // undo (um passo só)
    syncDataTracksSize();

    for (int i : movable)
    {
        session.trackDefs[(size_t) i].folderId = fid;

        if (i < (int) data.tracks.size ())
            data.tracks[(size_t) i].folderId = fid;
    }

    // Ordem: tira da lista e reinsere logo após o bloco atual da pasta.
    const std::set<int> mset (movable.begin (), movable.end ());
    std::vector<int> rest;

    for (int i = 0; i < (int) session.trackDefs.size (); ++i)
        if (! mset.count (i))
            rest.push_back (i);

    int at = 0;

    for (int i = 0; i < (int) rest.size (); ++i)
        if (rest[(size_t) i] == folderIdx)
        {
            at = i + 1;
            break;
        }

    while (at < (int) rest.size ()
           && ! session.trackDefs[(size_t) rest[(size_t) at]].isFolder
           && session.trackDefs[(size_t) rest[(size_t) at]].folderId == fid)
        ++at;

    std::vector<int> order;
    order.reserve ((size_t) session.trackDefs.size ());

    for (int i = 0; i < at; ++i) order.push_back (rest[(size_t) i]);
    for (int i : movable) order.push_back (i);
    for (size_t i = (size_t) at; i < rest.size (); ++i) order.push_back (rest[i]);

    applyTrackOrder (gatherFolderChildren (order));
}

inline void ArrangeView::mergeTracks (int source, int target)
{
    const int n = (int) session.trackDefs.size();

    if (source < 0 || target < 0 || source >= n || target >= n || source == target)
        return;

    if (session.trackDefs[(size_t) source].isFolder)
    {
        moveTrackTo (source, target);   // pasta arrastada: move o bloco inteiro
        return;
    }

    if (session.trackDefs[(size_t) target].isFolder)
    {
        moveTrackTo (source, target + 1);   // sobre a pasta: entra como primeiro filho
        return;
    }

    auto isMetro = [this] (int i)
    {
        const auto& td = session.trackDefs[(size_t) i];
        return td.isMetronome || td.inputMetronome;
    };

    // Faixa de metrônomo não mescla: só reordena para junto do alvo.
    if (isMetro (source) || isMetro (target))
    {
        moveTrackTo (source, target);
        return;
    }

    if (onBeforeEdit) onBeforeEdit();   // undo
    syncDataTracksSize();

    // Todo o conteúdo da origem passa para o destino...
    for (auto& c : data.clips)
        if (c.track == source)
            c.track = target;

    session.trackDefs.erase (session.trackDefs.begin() + source);
    data.tracks.erase (data.tracks.begin() + source);

    // ...e quem estava depois da origem desce uma posição.
    for (auto& c : data.clips)
        if (c.track > source)
            c.track -= 1;

    std::set<int> sel;
    for (int t : selectedTracks)
    {
        if (t == source) continue;
        sel.insert (t > source ? t - 1 : t);
    }

    selectedTracks = std::move (sel);

    if (selectedTrack == source)
        selectedTrack = target > source ? target - 1 : target;
    else if (selectedTrack > source)
        selectedTrack -= 1;

    selectedTrack = juce::jlimit (0, juce::jmax (0, n - 2), selectedTrack);
    savedTrackHeights.clear();

    rebuildHeaders(); rebuildBars(); updateCanvasSizes();
    session.sendChangeMessage();
    notifyProjectChanged();
}

inline int ArrangeView::folderIndexById (int folderId) const
{
    if (folderId <= 0)
        return -1;

    for (int i = 0; i < (int) session.trackDefs.size(); ++i)
        if (session.trackDefs[(size_t) i].isFolder && session.trackDefs[(size_t) i].folderId == folderId)
            return i;

    return -1;
}

inline int ArrangeView::folderChildCount (int folderIndex) const
{
    if (folderIndex < 0 || folderIndex >= (int) session.trackDefs.size())
        return 0;

    const int fid = session.trackDefs[(size_t) folderIndex].folderId;
    int count = 0;

    for (const auto& td : session.trackDefs)
        if (! td.isFolder && td.folderId == fid && fid > 0)
            ++count;

    return count;
}

inline bool ArrangeView::isHiddenByCollapsedFolder (size_t i) const
{
    if (i >= session.trackDefs.size())
        return false;

    const auto& td = session.trackDefs[i];

    if (td.isFolder || td.folderId <= 0)
        return false;

    const int f = folderIndexById (td.folderId);
    return f >= 0 && session.trackDefs[(size_t) f].folderCollapsed;
}

inline bool ArrangeView::folderAllArmed (int folderIndex) const
{
    if (folderIndex < 0 || folderIndex >= (int) session.trackDefs.size())
        return false;

    const int fid = session.trackDefs[(size_t) folderIndex].folderId;
    bool any = false;

    for (const auto& td : session.trackDefs)
        if (! td.isFolder && td.folderId == fid)
        {
            any = true;
            if (! td.armed)
                return false;
        }

    return any;
}

inline bool ArrangeView::folderAllMuted (int folderIndex) const
{
    if (folderIndex < 0 || folderIndex >= (int) session.trackDefs.size())
        return false;

    const int fid = session.trackDefs[(size_t) folderIndex].folderId;
    bool any = false;

    for (const auto& td : session.trackDefs)
        if (! td.isFolder && td.folderId == fid)
        {
            any = true;
            if (! td.muted)
                return false;
        }

    return any;
}

inline int ArrangeView::newFolderId() const
{
    std::set<int> used;

    for (const auto& td : session.trackDefs)
        if (td.isFolder)
            used.insert (td.folderId);

    int id = 1;

    do
    {
        id = 1 + juce::Random::getSystemRandom().nextInt (1000000000);
    }
    while (used.count (id) > 0);

    return id;
}

inline std::vector<int> ArrangeView::gatherFolderChildren (std::vector<int> order) const
{
    // Filhos de cada pasta ficam logo após ela (mesmo que estivessem antes dela na ordem).
    std::set<int> childIdx;

    for (int idx : order)
    {
        const auto& td = session.trackDefs[(size_t) idx];

        if (! td.isFolder && td.folderId > 0 && folderIndexById (td.folderId) >= 0)
            childIdx.insert (idx);
    }

    std::vector<int> result;
    result.reserve (order.size());

    std::set<int> emitted;
    auto emit = [&] (int idx)
    {
        if (! emitted.count (idx))
        {
            emitted.insert (idx);
            result.push_back (idx);
        }
    };

    for (int idx : order)
    {
        if (childIdx.count (idx))
            continue;   // filho: só sai quando a pasta for emitida

        emit (idx);

        const auto& td = session.trackDefs[(size_t) idx];

        if (td.isFolder)
            for (int c : order)
                if (! session.trackDefs[(size_t) c].isFolder
                    && session.trackDefs[(size_t) c].folderId == td.folderId)
                    emit (c);
    }

    for (int idx : order)
        emit (idx);   // segurança: filho órfão volta ao fim

    return result;
}

inline void ArrangeView::addMidiTrack()
{
    if (onBeforeEdit) onBeforeEdit();   // undo
    syncDataTracksSize();

    const int idx = (int) session.trackDefs.size();
    Session::TrackDef def;
    def.name = "MIDI";
    def.isMidi = true;
    def.armed = false;
    def.muted = false;
    def.solo = false;
    def.inputChannel = Session::TrackDef::kInputOff;
    def.outputChannel = Session::TrackDef::kOutputOff;
    def.midiOutput = -1;
    def.midiOutputId = {};
    def.midiChannel = 1;
    def.midiInputChannel = 0;
    def.midiThru = false;
    def.midiInputAllSources = true;

    session.trackDefs.push_back (def);

    Project::Track pt;
    pt.name = def.name;
    pt.isMidi = true;
    pt.inputChannel = Session::TrackDef::kInputOff;
    pt.outputChannel = Session::TrackDef::kOutputOff;
    pt.midiOutput = -1;
    pt.midiOutputId = {};
    pt.midiChannel = 1;
    pt.midiInputChannel = 0;
    pt.midiThru = false;
    pt.midiInputAllSources = true;
    pt.height = (double) kDefaultTrackH;
    data.tracks.push_back (pt);

    selectedTrack = idx;
    selectedTracks = { idx };

    rebuildHeaders(); rebuildBars(); updateCanvasSizes();
    session.sendChangeMessage();
    notifyProjectChanged();

    beginTrackNameEdit (idx);   // já nasce piscando p/ renomear
}

inline void ArrangeView::addFolder()
{
    if (onBeforeEdit) onBeforeEdit();   // undo
    syncDataTracksSize();

    Session::TrackDef def;
    def.name = TRANS ("Pasta");
    def.isFolder = true;
    def.folderId = newFolderId();
    def.armed = false;
    def.muted = false;
    def.solo = false;
    def.inputChannel = Session::TrackDef::kInputOff;
    def.outputChannel = Session::TrackDef::kOutputOff;
    def.volumeDb = 0.0;

    Project::Track pt;
    pt.name = def.name;
    pt.isFolder = true;
    pt.folderId = def.folderId;
    pt.inputChannel = def.inputChannel;
    pt.outputChannel = def.outputChannel;
    pt.height = (double) kDefaultTrackH;

    session.trackDefs.push_back (def);
    data.tracks.push_back (pt);

    const int idx = (int) session.trackDefs.size() - 1;
    selectedTrack = idx;
    selectedTracks = { idx };

    rebuildHeaders(); rebuildBars(); updateCanvasSizes();
    session.sendChangeMessage();
    notifyProjectChanged();

    beginTrackNameEdit (idx);   // já nasce piscando p/ renomear
}

inline void ArrangeView::deleteFolder (int idx)
{
    if (idx < 0 || idx >= (int) session.trackDefs.size()
        || ! session.trackDefs[(size_t) idx].isFolder)
        return;

    if (onBeforeEdit) onBeforeEdit();   // undo
    syncDataTracksSize();

    const int fid = session.trackDefs[(size_t) idx].folderId;

    // Filhos sobem para top-level (nada além da pasta é apagado).
    for (auto& td : session.trackDefs)
        if (! td.isFolder && td.folderId == fid)
            td.folderId = -1;

    for (auto& t : data.tracks)
        if (! t.isFolder && t.folderId == fid)
            t.folderId = -1;

    session.removeTrackDef (idx);

    if (idx < (int) data.tracks.size())
        data.tracks.erase (data.tracks.begin() + idx);

    data.clips.erase (std::remove_if (data.clips.begin(), data.clips.end (),
                                       [idx] (const Project::Clip& c) { return c.track == idx; }),
                      data.clips.end ());

    for (auto& c : data.clips)
        if (c.track > idx)
            c.track -= 1;

    std::set<int> sel;
    for (int t : selectedTracks)
    {
        if (t == idx) continue;
        sel.insert (t > idx ? t - 1 : t);
    }

    selectedTracks = std::move (sel);

    if (selectedTrack == idx)
        selectedTrack = juce::jlimit (0, juce::jmax (0, (int) session.trackDefs.size () - 1), idx);
    else if (selectedTrack > idx)
        selectedTrack -= 1;

    savedTrackHeights.clear();

    rebuildHeaders(); rebuildBars(); updateCanvasSizes();
    session.sendChangeMessage();
    notifyProjectChanged();
}

inline void ArrangeView::toggleFolderCollapsed (int idx)
{
    if (idx < 0 || idx >= (int) session.trackDefs.size())
        return;

    auto& td = session.trackDefs[(size_t) idx];

    if (! td.isFolder)
        return;

    td.folderCollapsed = ! td.folderCollapsed;

    if (idx < (int) data.tracks.size())
        data.tracks[(size_t) idx].folderCollapsed = td.folderCollapsed;

    updateCanvasSizes();
    layoutHeaderWidgets();
    headerCanvas.repaint();
    timelineCanvas.repaint();
    rulerCanvas.repaint();

    // Persiste via sync do Main (sem passo de undo; não recarrega o player).
    session.sendChangeMessage();
}

inline void ArrangeView::toggleFolderChildren (int folderIdx, bool arm)
{
    if (folderIdx < 0 || folderIdx >= (int) session.trackDefs.size())
        return;

    const int fid = session.trackDefs[(size_t) folderIdx].folderId;

    std::vector<int> children;

    for (int i = 0; i < (int) session.trackDefs.size(); ++i)
        if (! session.trackDefs[(size_t) i].isFolder && session.trackDefs[(size_t) i].folderId == fid)
            children.push_back (i);

    if (children.empty())
        return;

    if (onBeforeEdit) onBeforeEdit();   // undo

    bool all = true;
    for (int i : children)
        all = all && (arm ? session.trackDefs[(size_t) i].armed
                          : session.trackDefs[(size_t) i].muted);

    const bool target = ! all;

    for (int i : children)
    {
        auto& td = session.trackDefs[(size_t) i];

        if (arm)
            td.armed = target;
        else
        {
            td.muted = target;

            if (td.inputChannel >= 0)
                osc.sendMute (td.inputChannel, td.muted);
        }
    }

    session.sendChangeMessage();

    // Botão da pasta reflete o novo estado agregado.
    if (folderIdx < (int) widgets.size ())
    {
        if (arm && widgets[(size_t) folderIdx]->arm != nullptr)
            widgets[(size_t) folderIdx]->arm->setToggleState (folderAllArmed (folderIdx), juce::dontSendNotification);

        if (! arm && widgets[(size_t) folderIdx]->mute != nullptr)
            widgets[(size_t) folderIdx]->mute->setToggleState (folderAllMuted (folderIdx), juce::dontSendNotification);
    }
}

// Apaga seleção: clipe selecionado + todas as tracks multi-selecionadas.
inline void ArrangeView::deleteSelected()
{
    // Reunir todos os clipes/pedaços selecionados: `selectedClip` + `selectedClips`.
    std::set<int> toRemove = selectedClips;
    if (selectedClip >= 0) toRemove.insert (selectedClip);

    if (toRemove.empty())
        return;

    if (onBeforeEdit) onBeforeEdit();   // undo

    // Eraser de trás para frente (índices não invalidam).
    std::vector<int> idx (toRemove.begin(), toRemove.end());
    std::sort (idx.rbegin(), idx.rend());

    for (int i : idx)
    {
        if (i < 0 || i >= (int) data.clips.size()) continue;
        data.clips.erase (data.clips.begin() + i);
    }

    selectedClip = -1;
    selectedClips.clear();
    draggingClip = -1;

    // Apagar SELEÇÃO = só os pedaços/tracks explicitamente selecionados; NÃO apaga track inteira
    // ao apagar um pedaço dividido. (Track inteira só via deleteSelectedTracks / menu Track->Apagar.)
    rebuildBars();
    updateCanvasSizes();
    timelineCanvas.repaint();
    rulerCanvas.repaint();
    notifyProjectChanged();
}

inline void ArrangeView::deleteSelectedTracks()
{
    if (onBeforeEdit) onBeforeEdit();

    // Pastas na seleção: filhos viram top-level (só a pasta some por causa disso).
    for (int t : selectedTracks)
        if (t >= 0 && t < (int) session.trackDefs.size() && session.trackDefs[(size_t) t].isFolder)
        {
            const int fid = session.trackDefs[(size_t) t].folderId;

            for (auto& td : session.trackDefs)
                if (! td.isFolder && td.folderId == fid)
                    td.folderId = -1;
        }

    std::vector<int> idx (selectedTracks.begin(), selectedTracks.end());
    std::sort (idx.rbegin(), idx.rend());

    for (int trackIndex : idx)
    {
        if (trackIndex < 0 || trackIndex >= (int) session.trackDefs.size()) continue;
        session.removeTrackDef (trackIndex);
        if (trackIndex < (int) data.tracks.size()) data.tracks.erase (data.tracks.begin()+trackIndex);
        data.clips.erase (std::remove_if (data.clips.begin(), data.clips.end(), [trackIndex](Project::Clip& c){ return c.track==trackIndex; }), data.clips.end());
        for (auto& c : data.clips) if (c.track > trackIndex) c.track -= 1;

        if (selectedTrack == trackIndex) selectedTrack = trackIndex;   // quem ocupou o lugar (clamp abaixo)
        else if (selectedTrack > trackIndex) selectedTrack -= 1;
    }

    selectedTrack = juce::jlimit (0, juce::jmax (0, (int) session.trackDefs.size() - 1), selectedTrack);
    selectedClip = -1;          // clipes apagados/deslocados: seleção antiga não vale
    selectedClips.clear();
    savedTrackHeights.clear();
    selectedTracks.clear();
    rebuildHeaders(); rebuildBars(); updateCanvasSizes(); session.sendChangeMessage();
}

inline juce::String ArrangeView::sceneTriggerText (int scene) const
{
    juce::String label = juce::String ("C") + juce::String (scene + 1);

    if (getPluginSceneLabel)
    {
        const auto name = getPluginSceneLabel (scene);

        if (name.isNotEmpty())
            label << " " << name;
    }

    return label;
}

inline int ArrangeView::sceneTriggerNear (int trackIndex, double canvasX, int tolerancePx) const
{
    if (! isPositiveAndBelow (trackIndex, (int) session.trackDefs.size()))
        return -1;

    const auto& list = session.trackDefs[(size_t) trackIndex].sceneTriggers;

    int best = -1;
    double bestDist = (double) tolerancePx + 1.0;

    for (int i = 0; i < (int) list.size(); ++i)
    {
        const double d = std::abs (xForSec (list[(size_t) i].timeSec) - canvasX);

        if (d <= (double) tolerancePx && d < bestDist)
        {
            bestDist = d;
            best = i;
        }
    }

    return best;
}

inline void ArrangeView::syncSceneTriggersToData (int trackIndex)
{
    if (isPositiveAndBelow (trackIndex, (int) data.tracks.size())
        && isPositiveAndBelow (trackIndex, (int) session.trackDefs.size()))
        data.tracks[(size_t) trackIndex].sceneTriggers = session.trackDefs[(size_t) trackIndex].sceneTriggers;
}

inline void ArrangeView::addSceneTriggerAt (int trackIndex, double timeSec, int scene)
{
    if (! isPositiveAndBelow (trackIndex, (int) session.trackDefs.size())
        || ! isPositiveAndBelow (scene, kNumPluginScenes))
        return;

    const double t = juce::jmax (0.0, std::round (timeSec * 1000.0) / 1000.0);
    auto& list = session.trackDefs[(size_t) trackIndex].sceneTriggers;

    for (const auto& existing : list)
        if (existing.scene == scene && std::abs (existing.timeSec - t) < 0.001)
            return;   // já existe neste ponto

    if (onBeforeEdit) onBeforeEdit();   // undo

    list.push_back ({ t, scene });
    std::stable_sort (list.begin(), list.end(),
                      [] (const PluginSceneTrigger& a, const PluginSceneTrigger& b)
                      { return a.timeSec < b.timeSec; });

    syncSceneTriggersToData (trackIndex);
    session.sendChangeMessage();
    timelineCanvas.repaint();
}

inline void ArrangeView::removeSceneTriggerAt (int trackIndex, int index)
{
    if (! isPositiveAndBelow (trackIndex, (int) session.trackDefs.size()))
        return;

    auto& list = session.trackDefs[(size_t) trackIndex].sceneTriggers;

    if (! isPositiveAndBelow (index, (int) list.size()))
        return;

    if (onBeforeEdit) onBeforeEdit();   // undo

    list.erase (list.begin() + index);
    syncSceneTriggersToData (trackIndex);
    session.sendChangeMessage();
    timelineCanvas.repaint();
}

inline void ArrangeView::showMidiSendMenu (int trackIndex, const juce::MouseEvent& e)
{
    if (! isPositiveAndBelow (trackIndex, (int) session.trackDefs.size()))
        return;

    const auto& td = session.trackDefs[(size_t) trackIndex];
    if (! td.isMidi)
        return;

    const double atSec = getPlayhead();
    const double clickSec = secForX (e.position.x);   // ponto clicado na timeline (p/ agendar cenas)
    const int nearTrigger = sceneTriggerNear (trackIndex, e.position.x);

    int countAtPlayhead = 0;
    for (const auto& m : td.midiSendMessages)
        if (std::abs (m.timeSec - atSec) <= 0.1)
            ++countAtPlayhead;

    auto screenPos = e.getScreenPosition();
    auto opts = juce::PopupMenu::Options()
                    .withTargetScreenArea (juce::Rectangle<int> (screenPos.x, screenPos.y, 1, 1))
                    .withMousePosition();

    juce::PopupMenu m;
    m.addSectionHeader (juce::String::fromUTF8 ("MIDI: ") + td.name + "  @ " + juce::String (atSec, 3) + "s");
    m.addItem (1, juce::String::fromUTF8 ("Adicionar mensagem no playhead..."));
    if (countAtPlayhead > 0)
    {
        m.addItem (2, juce::String::fromUTF8 ("Editar mensagem no playhead..."));
        m.addItem (3, countAtPlayhead == 1
                         ? juce::String::fromUTF8 ("Apagar mensagem no playhead")
                         : juce::String::fromUTF8 ("Apagar ") + juce::String (countAtPlayhead)
                               + juce::String::fromUTF8 (" mensagens no playhead"));
    }
    m.addSeparator();
    m.addItem (4, juce::String::fromUTF8 ("Abrir editor de mensagens..."));

    // Cenas de plugins: agendar neste ponto da timeline; o playhead dispara ao passar.
    m.addSeparator();
    m.addSectionHeader (juce::String::fromUTF8 ("Cenas de plugins  @ ") + formatTimeSec (clickSec));

    for (int s = 0; s < kNumPluginScenes; ++s)
    {
        const bool available = isPluginSceneAvailable && isPluginSceneAvailable (s);
        juce::String label = sceneTriggerText (s);

        if (! available)
            label << juce::String::fromUTF8 (" (vazia)");

        m.addItem (200 + s, juce::String::fromUTF8 ("Agendar ") + label, available);
    }

    if (nearTrigger >= 0)
    {
        const auto& trig = td.sceneTriggers[(size_t) nearTrigger];
        m.addItem (220, juce::String::fromUTF8 ("Remover cena agendada aqui: ") + sceneTriggerText (trig.scene));
    }

    m.showMenuAsync (opts, [this, trackIndex, atSec, clickSec, nearTrigger] (int result)
    {
        if (result >= 200 && result < 200 + kNumPluginScenes)
        {
            addSceneTriggerAt (trackIndex, clickSec, result - 200);
            return;
        }

        if (result == 220)
        {
            removeSceneTriggerAt (trackIndex, nearTrigger);
            return;
        }

        if (result > 0 && onMidiSendRequest)
            onMidiSendRequest (trackIndex, atSec, result);
    });
}

inline void ArrangeView::showTrackMenu (int trackIndex, const juce::MouseEvent& e)
{
    // popup onde o cursor está
    auto screenPos = e.getScreenPosition();
    auto opts = juce::PopupMenu::Options()
                    .withTargetScreenArea (juce::Rectangle<int> (screenPos.x, screenPos.y, 1, 1))
                    .withMousePosition();

    // --- clique em área vazia (sem canal): só NOVA TRACK ---
    if (trackIndex < 0 || trackIndex >= (int) session.trackDefs.size())
    {
        juce::PopupMenu m;
        m.addItem (2, juce::String::fromUTF8 ("Nova Track"));
        m.addItem (3, juce::String::fromUTF8 ("Adicionar Pasta"));
        m.addItem (4, juce::String::fromUTF8 ("Nova Track MIDI"));
        m.showMenuAsync (opts, [this] (int result)
        {
            if (result == 2) askAddNovaTracks();   // pergunta quantas + adiciona
            else if (result == 3) addFolder();     // pasta nova já entra em edição de nome
            else if (result == 4) addMidiTrack();
        });
        return;
    }

    const bool metro = session.trackDefs[(size_t) trackIndex].isMetronome;
    const int inputCh = session.trackDefs[(size_t) trackIndex].inputChannel;   // kInputOff=-1

    // Pasta: menu próprio (renomear/apagar a pasta; filhos viram top-level).
    if (session.trackDefs[(size_t) trackIndex].isFolder)
    {
        const int fid = session.trackDefs[(size_t) trackIndex].folderId;
        int movableCount = 0;

        for (int t : selectedTracks)
        {
            if (t < 0 || t >= (int) session.trackDefs.size ())
                continue;

            const auto& td = session.trackDefs[(size_t) t];

            if (td.isFolder || td.isMetronome || td.inputMetronome || td.folderId == fid)
                continue;

            ++movableCount;
        }

        juce::PopupMenu m;
        m.addItem (1, juce::String::fromUTF8 ("Renomear"));

        if (movableCount > 0)
            m.addItem (3, movableCount == 1 ? TRANS ("Mover 1 faixa selecionada para esta pasta")
                                           : TRANS ("Mover ") + juce::String (movableCount)
                                                 + TRANS (" faixas selecionadas para esta pasta"));

        m.addItem (2, juce::String::fromUTF8 ("Apagar pasta"));
        m.showMenuAsync (opts, [this, trackIndex] (int result)
        {
            if (result == 1)
                beginTrackNameEdit (trackIndex);
            else if (result == 2)
                deleteFolder (trackIndex);
            else if (result == 3)
                moveSelectedTracksToFolder (trackIndex);
        });
        return;
    }

    juce::PopupMenu m;
    m.addItem (1, juce::String::fromUTF8 ("Apagar"));                                   // apagar track
    m.addItem (2, juce::String::fromUTF8 ("Nova Track"));                               // incluir nova trilha de áudio
    m.addItem (3, juce::String::fromUTF8 ("Duplicar"));                                 // duplicar
    m.addSeparator();
    m.addItem (4, juce::String::fromUTF8 ("Congelar"), ! metro);   // processa canal com plugin na entrada selecionada; metrônomo não

    const bool isMidiTrack = session.trackDefs[(size_t) trackIndex].isMidi;
    if (isMidiTrack)
    {
        m.addSeparator();
        m.addItem (100, juce::String::fromUTF8 ("Saída/entrada MIDI..."));   // porta + canal + thru + teste
        m.addItem (101, juce::String::fromUTF8 ("Mensagens MIDI de envio..."));   // editor no playhead
        m.addItem (5, juce::String::fromUTF8 ("Nova Track MIDI"));            // incluir faixa somente MIDI
    }
    else
    {
        m.addItem (5, juce::String::fromUTF8 ("Nova Track MIDI"));            // incluir faixa somente MIDI
    }

    const bool shiftDown = e.mods.isShiftDown();   // Shift + multi + right-click + Apagar -> apaga todas selecionadas
    m.showMenuAsync (opts,
        [this, trackIndex, inputCh, metro, shiftDown] (int result)
        {
            if (result == 1)
            {
                if (shiftDown && selectedTracks.size() > 1)
                {
                    deleteSelectedTracks();   // APAGAR TODAS as tracks multi-selecionadas (Shift)
                }
                else
                {
                    // apaga só a track aonde o ponteiro está
                    if (onBeforeEdit) onBeforeEdit();   // undo
                    session.removeTrackDef (trackIndex);
                    if (trackIndex < (int) data.tracks.size()) data.tracks.erase (data.tracks.begin() + trackIndex);
                    data.clips.erase (std::remove_if (data.clips.begin(), data.clips.end(), [trackIndex](Project::Clip& c){ return c.track==trackIndex; }), data.clips.end());
                    for (auto& c : data.clips) if (c.track > trackIndex) c.track -= 1;

                    // Remapeia seleção/alturas (índices maiores descem 1), como em mergeTracks.
                    {
                        std::set<int> sel;
                        for (int t : selectedTracks)
                        {
                            if (t == trackIndex) continue;
                            sel.insert (t > trackIndex ? t - 1 : t);
                        }
                        selectedTracks = std::move (sel);
                    }

                    if (selectedTrack == trackIndex) selectedTrack = trackIndex;   // quem ocupou o lugar (clamp abaixo)
                    else if (selectedTrack > trackIndex) selectedTrack -= 1;

                    selectedTrack = juce::jlimit (0, juce::jmax (0, (int) session.trackDefs.size() - 1), selectedTrack);
                    selectedClip = -1;
                    selectedClips.clear();
                    savedTrackHeights.clear();
                    rebuildHeaders(); rebuildBars(); updateCanvasSizes();
                }
            }
            else if (result == 2)
            {
                askAddNovaTracks();   // pergunta quantas + adiciona; entrada=nº track; >16 OFF
            }
            else if (result == 3)
            {
                // DUPLICAR: copia TODAS as informações da track + tudo na timeline do canal
                //
                if (trackIndex >= 0 && trackIndex < (int) session.trackDefs.size())
                {
                    if (onBeforeEdit) onBeforeEdit();   // undo

                    // Session::TrackDef completo (name, in/out, armed, muted, solo, isMetronome, volumeDb, takeFile...)
                    auto copy = session.trackDefs[(size_t) trackIndex];
                    copy.armed = false;                                   // não arma a cópia
                    copy.takeFile = juce::File();                         // nova cópia sem take
                    copy.name = copy.name + " (cópia)";
                    const int newIndex = trackIndex + 1;
                    session.trackDefs.insert (session.trackDefs.begin() + newIndex, copy);

                    // Project::Track completo (nome, cor, in/out, muted, solo, volumeDb, pan, height, isMidi, isMetronome...)
                    Project::Track pcopy;
                    if (trackIndex < (int) data.tracks.size()) pcopy = data.tracks[(size_t) trackIndex];
                    pcopy.armed = false; pcopy.name = pcopy.name + " (cópia)"; pcopy.isMetronome = false;   // cópia não é metrônomo
                    data.tracks.insert (data.tracks.begin() + newIndex, pcopy);

                    // remap clipes + duplicar TUDO o que está na timeline do canal
                    const int srcTrack = trackIndex;
                    for (auto& c : data.clips) if (c.track >= newIndex) c.track += 1;   // remap +1
                    std::vector<Project::Clip> cloned;
                    for (auto& c : data.clips)
                    {
                        if (c.track == srcTrack)
                        {
                            Project::Clip cc = c;                          // copia TUDO (file, pos, offset, playRate, fades, gain, pan, muted, loop, name, isClick, isMidi, ...)
                            cc.track = newIndex;
                            cloned.push_back (cc);
                        }
                    }
                    for (auto& cc : cloned) data.clips.push_back (cc);

                    // Inserção em newIndex desloca seleção/alturas em/after dela
                    {
                        std::set<int> sel;
                        for (int t : selectedTracks) sel.insert (t >= newIndex ? t + 1 : t);
                        selectedTracks = std::move (sel);
                    }

                    if (selectedTrack >= newIndex) selectedTrack += 1;

                    if (! savedTrackHeights.empty())
                    {
                        const int h = (int) trackHeight ((size_t) newIndex);

                        if (newIndex < (int) savedTrackHeights.size())
                            savedTrackHeights.insert (savedTrackHeights.begin() + newIndex, h);
                        else
                            savedTrackHeights.push_back (h);
                    }

                    rebuildHeaders(); rebuildBars(); updateCanvasSizes();
                    session.sendChangeMessage();                            // propaga
                }
            }
            else if (result == 5)
            {
                addMidiTrack();
            }
            else if (result == 100)
            {
                if (onMidiRouting) onMidiRouting (trackIndex);
            }
            else if (result == 101)
            {
                if (onMidiSendRequest) onMidiSendRequest (trackIndex, getPlayhead(), 4);
            }
            else if (result == 4 && ! metro)
            {
                if (onBeforeEdit) onBeforeEdit();   // undo

                // Congelar: processar o canal com o plugin inserido na entrada selecionada
                if (inputCh >= 0) session.trackDefs[(size_t) trackIndex].inputChannel = inputCh;   // kInputOff=-1 preserva
                session.sendChangeMessage();   // Player::processChain;
                // NOTE: render offline saved-file + plugin não é trivial; aplica cadeia no canal de entrada selecionada.
            }
        });
}

inline int ArrangeView::trackAtY (int y) const
{
    int top = tracksTop();

    if (y < tracksTop())
        return -1;

    for (size_t i = 0; i < session.trackDefs.size(); ++i)
    {
        const int h = trackHeight (i);

        if (y >= top && y < top + h)
            return (int) i;

        top += h;
    }

    return -1;
}

//==============================================================================
inline void ArrangeView::setPlayhead (double sec)
{
    const double oldSec = playheadSec;
    const bool moved = std::abs (sec - playheadSec) > 1.0e-9;
    playheadSec = juce::jmax (0.0, sec);

    // Mantém o playhead visível durante a reprodução, sem impedir a rolagem
    // manual quando a posição não mudou.
    bool scrolled = false;

    if (moved)
    {
        const double x = xForSec (playheadSec);
        const int vx = timelineViewport.getViewPositionX();
        const int vw = timelineViewport.getViewWidth();

        if (x > vx + vw - 40)
        {
            timelineViewport.setViewPosition (juce::jmax (0, (int) x - 100), timelineViewport.getViewPositionY());
            scrolled = true;
        }
        else if (x < vx)
        {
            timelineViewport.setViewPosition (juce::jmax (0, (int) x - 40), timelineViewport.getViewPositionY());
            scrolled = true;
        }
    }

    const int reg = regionIndexAtSec (playheadSec);
    regionSidebar.setCurrentRegion (reg);   // early-return se a região não mudou

    // O playhead também aparece como linha vertical na timeline (tracks), então
    // durante o play a régua E uma faixa estreita da timeline precisam redesenhar.
    // Repintar a timeline INTEIRA a cada tick (clipes + waveforms) é caro e
    // saturava a thread de mensagens (engasgo). Quando ela rola, muda a região
    // corrente ou está gravando ao vivo, repinta tudo; caso contrário repinta
    // só as faixas de ~9 px em volta da posição antiga e da nova do playhead.
    rulerCanvas.repaint ();

    if (scrolled || reg != regionIndexAtSec (oldSec) || liveRecording)
    {
        timelineCanvas.repaint ();
    }
    else if (moved)
    {
        const int h = timelineCanvas.getHeight();

        for (const double sx : { oldSec, playheadSec })
            timelineCanvas.repaint ((int) xForSec (sx) - 4, 0, 9, h);
    }
}

inline void ArrangeView::setZoom (double pps)
{
    pixelsPerSecond = juce::jlimit (kMinPixelsPerSecond, 600.0, pps);
    updateCanvasSizes();
    rulerCanvas.repaint();
    timelineCanvas.repaint();
}

// H: início absoluto (tempo 0), com a timeline rolada para a esquerda.
inline void ArrangeView::goToStart()
{
    setPlayhead (0.0);
    timelineViewport.setViewPosition (0, timelineViewport.getViewPositionY());

    if (onSeek)
        onSeek (0.0);

    rulerCanvas.repaint();
    timelineCanvas.repaint();
}

// ←/→: caminha entre os inícios das regiões (inclui o início do projeto).
inline void ArrangeView::jumpToRegionStart (int dir)
{
    std::vector<double> starts;
    starts.push_back (0.0);

    for (const auto& r : data.regions)
        starts.push_back (juce::jmax (0.0, r.startSec));

    std::sort (starts.begin(), starts.end());
    starts.erase (std::unique (starts.begin(), starts.end(),
                              [] (double a, double b) { return std::abs (a - b) < 1.0e-6; }), starts.end());

    if (starts.empty())
        return;

    double target = playheadSec;

    if (dir > 0)
    {
        for (double s : starts)
            if (s > playheadSec + 1.0e-3) { target = s; break; }
    }
    else
    {
        for (auto it = starts.rbegin(); it != starts.rend(); ++it)
            if (*it < playheadSec - 1.0e-3) { target = *it; break; }
    }

    if (std::abs (target - playheadSec) < 1.0e-9)
        return;

    setPlayhead (target);

    if (onSeek)
        onSeek (target);

    rulerCanvas.repaint();
    timelineCanvas.repaint();
}

inline void ArrangeView::minimizeAllTracks()
{
    savedTrackHeights.clear();
    savedTrackHeights.resize (session.trackDefs.size());

    for (size_t i = 0; i < session.trackDefs.size(); ++i)
    {
        // Filho de pasta recolhida: trackHeight()==0 destruiria a altura real
        // salva no projeto — guarda a altura armazenada e não mexe nela.
        savedTrackHeights[i] = isHiddenByCollapsedFolder (i)
                                   ? (int) (i < data.tracks.size() ? data.tracks[i].height : trackHeight (i))
                                   : trackHeight (i);
    }

    if (data.tracks.size() < session.trackDefs.size())
    {
        const size_t old = data.tracks.size();
        data.tracks.resize (session.trackDefs.size());
        for (size_t k = old; k < data.tracks.size(); ++k)
            data.tracks[k].name = session.trackDefs[k].name;
    }

    for (size_t i = 0; i < session.trackDefs.size() && i < data.tracks.size(); ++i)
        if (! isHiddenByCollapsedFolder (i))
            data.tracks[i].height = (double) minTrackH;

    rebuildHeaders();
    rebuildBars();
    updateCanvasSizes();
    timelineCanvas.repaint();
    headerCanvas.repaint();
    rulerCanvas.repaint();
}

// F alterna entre minimizar e restaurar.
inline void ArrangeView::toggleMinimizeAllTracks()
{
    if (savedTrackHeights.empty())
        minimizeAllTracks();
    else
        restoreAllTrackHeights();
}

inline void ArrangeView::restoreAllTrackHeights()
{
    if (savedTrackHeights.empty())
        return;

    if (data.tracks.size() < session.trackDefs.size())
    {
        const size_t old = data.tracks.size();
        data.tracks.resize (session.trackDefs.size());
        for (size_t k = old; k < data.tracks.size(); ++k)
            data.tracks[k].name = session.trackDefs[k].name;
    }

    for (size_t i = 0; i < savedTrackHeights.size() && i < data.tracks.size(); ++i)
        data.tracks[i].height = (double) juce::jlimit (minTrackH, maxTrackH, savedTrackHeights[i]);

    savedTrackHeights.clear();

    rebuildHeaders();
    rebuildBars();
    updateCanvasSizes();
    timelineCanvas.repaint();
    headerCanvas.repaint();
    rulerCanvas.repaint();
}

// Zoom horizontal mantendo o tempo sob o cursor na mesma posição da tela.
inline void ArrangeView::zoomAtTime (double anchorSec, double newPps)
{
    const double oldPps = pixelsPerSecond;
    const double target = juce::jlimit (kMinPixelsPerSecond, 600.0, newPps);

    if (std::abs (target - oldPps) < 1.0e-9)
        return;

    const int viewX = timelineViewport.getViewPositionX();
    const int screenX = (int) std::round (anchorSec * oldPps) - viewX;

    pixelsPerSecond = target;
    updateCanvasSizes();

    const int newViewX = (int) std::round (anchorSec * target) - screenX;
    timelineViewport.setViewPosition (juce::jmax (0, newViewX),
                                      timelineViewport.getViewPositionY());

    rulerCanvas.repaint();
    timelineCanvas.repaint();
}

//==============================================================================
inline void ArrangeView::rebuildHeaders()
{
    for (auto& w : widgets)
    {
        if (w->name != nullptr)   headerCanvas.removeChildComponent (w->name.get());
        if (w->arm != nullptr)    headerCanvas.removeChildComponent (w->arm.get());
        if (w->mute != nullptr)   headerCanvas.removeChildComponent (w->mute.get());
        if (w->solo != nullptr)   headerCanvas.removeChildComponent (w->solo.get());
        if (w->remove != nullptr) headerCanvas.removeChildComponent (w->remove.get());
        if (w->io != nullptr)     headerCanvas.removeChildComponent (w->io.get());
        if (w->volLabel != nullptr) headerCanvas.removeChildComponent (w->volLabel.get());
    }

    widgets.clear();

    for (size_t i = 0; i < session.trackDefs.size(); ++i)
    {
        auto w = std::make_unique<HeaderWidgets>();
        auto& d = session.trackDefs[i];
        const int idx = (int) i;

        w->name = std::make_unique<TrackNameEditor>();
        w->name->setText (d.name, false);
        w->name->setJustification (juce::Justification::centredLeft);
        w->name->setFont (juce::Font (12.0f));
        w->name->setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff2b2b2b));
        w->name->setColour (juce::TextEditor::textColourId, juce::Colours::white);
        w->name->setColour (juce::TextEditor::outlineColourId, juce::Colour (0xff3b444d));
        w->name->setTooltip (d.isMidi ? TRANS ("Faixa MIDI — saída externa") : TRANS ("Duplo clique para editar o nome"));
        w->name->setReadOnly (true);   // 1 clique NÃO edita (só seleciona a faixa)
        w->name->onDoubleClick = [this, idx] { beginTrackNameEdit (idx); };
        w->name->onSingleClick = [this, idx] (const juce::ModifierKeys& mods)
        {
            if (idx < 0 || idx >= (int) session.trackDefs.size() || widgets[(size_t) idx]->editingName)
                return;

            // Mesmo comportamento da linha do cabeçalho (o editor filho recebe
            // o clique e o headerCanvas nunca vê): plain seleciona, Cmd alterna
            // na seleção, Shift seleciona o intervalo.
            const int prevTrack = selectedTrack;
            selectedTrack = idx;

            if (mods.isShiftDown())
            {
                const int lo = juce::jmin (prevTrack, idx), hi = juce::jmax (prevTrack, idx);
                for (int t = lo; t <= hi; ++t)
                    if (t >= 0 && t < (int) session.trackDefs.size())
                        selectedTracks.insert (t);
            }
            else if (mods.isCommandDown() || mods.isCtrlDown())
            {
                if (selectedTracks.count (idx)) selectedTracks.erase (idx);
                else selectedTracks.insert (idx);
            }
            else
            {
                selectedTracks = { idx };
            }

            headerCanvas.repaint();

            // Clique simples (sem modificador) no nome de pasta recolhe/expande.
            if (! mods.isShiftDown() && ! mods.isCommandDown() && ! mods.isCtrlDown()
                && session.trackDefs[(size_t) idx].isFolder)
                toggleFolderCollapsed (idx);
        };
        w->name->onFolderSingleClick = [this, idx]
        {
            if (idx < 0 || idx >= (int) session.trackDefs.size() || widgets[(size_t) idx]->editingName)
                return;

            if (! session.trackDefs[(size_t) idx].isFolder)
                return;

            selectedTrack = idx;
            selectedTracks = { idx };
            headerCanvas.repaint();
            toggleFolderCollapsed (idx);   // clique no nome (sem ícone) recolhe/expande
        };
        w->name->onReturnKey = [this, idx] { commitTrackNameEdit (idx); };
        w->name->onFocusLost = [this, idx]
        {
            if (idx < (int) widgets.size() && widgets[(size_t) idx]->editingName)
                commitTrackNameEdit (idx);   // clicou fora -> confirma
        };
        w->name->onEscapeKey = [this, idx] { cancelTrackNameEdit (idx); };
        headerCanvas.addAndMakeVisible (w->name.get());

        w->arm = std::make_unique<RoundToggleButton> ("R");   // círculo (estilo Reaper)
        w->arm->setClickingTogglesState (true);
        w->arm->setToggleState (d.isFolder ? folderAllArmed (idx) : d.armed, juce::dontSendNotification);
        w->arm->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffEF4444));
        w->arm->setColour (juce::TextButton::buttonColourId,   juce::Colour (0xff2A171A));
        w->arm->setColour (juce::TextButton::textColourOnId,   juce::Colour (0xffFFFFFF));
        w->arm->setColour (juce::TextButton::textColourOffId,  juce::Colour (0xff94A3B8));
        w->arm->onClick = [this, idx]
        {
            if (session.trackDefs[(size_t) idx].isFolder)
            {
                toggleFolderChildren (idx, true);   // arma/desarma todos os filhos de uma vez
                return;
            }

            if (onBeforeEdit) onBeforeEdit();   // undo
            session.trackDefs[(size_t) idx].armed = widgets[(size_t) idx]->arm->getToggleState();
            session.sendChangeMessage();
        };
        headerCanvas.addAndMakeVisible (w->arm.get());

        w->mute = std::make_unique<juce::TextButton> ("M");
        w->mute->setClickingTogglesState (true);
        w->mute->setToggleState (d.isFolder ? folderAllMuted (idx) : d.muted, juce::dontSendNotification);
        w->mute->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffF59E0B));
        w->mute->setColour (juce::TextButton::buttonColourId,   juce::Colour (0xff1F242E));
        w->mute->setColour (juce::TextButton::textColourOnId,   juce::Colour (0xff111318));
        w->mute->setColour (juce::TextButton::textColourOffId,  juce::Colour (0xffc8d2d8));
        w->mute->onClick = [this, idx]
        {
            if (session.trackDefs[(size_t) idx].isFolder)
            {
                toggleFolderChildren (idx, false);   // muta/desmuta todos os filhos de uma vez
                return;
            }

            if (onBeforeEdit) onBeforeEdit();   // undo
            auto& td = session.trackDefs[(size_t) idx];
            td.muted = widgets[(size_t) idx]->mute->getToggleState();
            session.sendChangeMessage();

            if (td.inputChannel >= 0)
                osc.sendMute (td.inputChannel, td.muted);
        };
        headerCanvas.addAndMakeVisible (w->mute.get());

        w->solo = std::make_unique<juce::TextButton> ("S");
        w->solo->setClickingTogglesState (true);
        w->solo->setToggleState (d.solo, juce::dontSendNotification);
        w->solo->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff38BDF8));
        w->solo->setColour (juce::TextButton::buttonColourId,   juce::Colour (0xff1F242E));
        w->solo->setColour (juce::TextButton::textColourOnId,   juce::Colour (0xff111318));
        w->solo->setColour (juce::TextButton::textColourOffId,  juce::Colour (0xffc8d2d8));
        w->solo->onClick = [this, idx]
        {
            if (onBeforeEdit) onBeforeEdit();   // undo
            session.trackDefs[(size_t) idx].solo = widgets[(size_t) idx]->solo->getToggleState();
            session.sendChangeMessage();
        };
        headerCanvas.addAndMakeVisible (w->solo.get());

        w->remove = std::make_unique<juce::TextButton> ("x");
        w->remove->setColour (juce::TextButton::buttonColourId, juce::Colour (0xff5a1f1f));
        w->remove->onClick = [this, idx]
        {
            if (onBeforeEdit) onBeforeEdit();   // undo
            session.removeTrackDef (idx);

            if (idx < (int) data.tracks.size())
                data.tracks.erase (data.tracks.begin() + idx);

            rebuildHeaders();
            rebuildBars();
        };
        headerCanvas.addAndMakeVisible (w->remove.get());

        // Botão IO: um menu só p/ Entrada/Saída (substitui os dois combos do TCP).
        w->io = std::make_unique<juce::TextButton> ("IO");
        w->io->setColour (juce::TextButton::buttonColourId,   juce::Colour (0xff4a4a4a));
        w->io->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff5a5a5a));
        w->io->setColour (juce::TextButton::textColourOffId,  juce::Colours::white);
        w->io->setColour (juce::TextButton::textColourOnId,   juce::Colours::white);
        w->io->setTooltip (ioSummaryFor (idx));
        w->io->onClick = [this, idx] { showTrackIoMenu (idx); };
        headerCanvas.addAndMakeVisible (w->io.get());

        // Metrônomo: não tem entrada nem gravação -> esconde só o armar
        // (o IO continua visível p/ escolher a saída do clique).
        if (d.isMetronome)
            w->arm->setVisible (false);

        // Volume integrado à track: fader horizontal fino + valor em dB ao lado.
        // Aplica-se só aos arquivos salvos na track (ts.gain), NÃO ao canal físico da mesa.
        w->volume = std::make_unique<juce::Slider>();
        w->volume->setSliderStyle (juce::Slider::LinearHorizontal);
        w->volume->setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        w->volume->setRange (-100.0, 12.0, 0.1);   // -infinito dB .. +12 dB
        w->volume->setDoubleClickReturnValue (true, 0.0);   // duplo clique = 0 dB
        w->volume->setPopupDisplayEnabled (true, false, nullptr);
        w->volume->textFromValueFunction = [] (double v) { return formatVolumeDb (v); };
        w->volume->setValue (d.volumeDb, juce::dontSendNotification);
        w->volume->setTooltip (TRANS ("Volume da track"));
        w->volume->onValueChange = [this, idx]
        {
            if (onBeforeEdit) onBeforeEdit();   // undo
            const double db = widgets[(size_t) idx]->volume->getValue();
            session.trackDefs[(size_t) idx].volumeDb = db;

            if (widgets[(size_t) idx]->volLabel != nullptr)
                widgets[(size_t) idx]->volLabel->setText (formatVolumeDb (db), juce::dontSendNotification);

            session.sendChangeMessage();   // NÃO toca canal físico; só ts.gain no saved-file
        };
        headerCanvas.addAndMakeVisible (w->volume.get());

        w->volLabel = std::make_unique<juce::Label>();
        w->volLabel->setFont (juce::Font (11.0f));
        w->volLabel->setJustificationType (juce::Justification::centredLeft);
        w->volLabel->setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.85f));
        w->volLabel->setText (formatVolumeDb (d.volumeDb), juce::dontSendNotification);
        headerCanvas.addAndMakeVisible (w->volLabel.get());

        widgets.push_back (std::move (w));
    }

    layoutHeaderWidgets();
    updateCanvasSizes();
    headerCanvas.repaint();
    timelineCanvas.repaint();
}

inline juce::String ArrangeView::ioSummaryFor (int idx) const
{
    if (idx < 0 || idx >= (int) session.trackDefs.size())
        return "IO";

    const auto& d = session.trackDefs[(size_t) idx];

    const juce::String inText = d.inputMetronome ? juce::String::fromUTF8 ("METRÔNOMO")
                              : d.inputChannel < 0 ? juce::String ("OFF")
                              : d.inputChannel >= kNumInputChannels - 1 ? juce::String::fromUTF8 ("17/18")
                              : juce::String (d.inputChannel + 1);
    const juce::String outText = d.outputChannel == Session::TrackDef::kOutputOff ? juce::String ("OFF")
                               : d.outputChannel == Session::TrackDef::kOutputMaster ? juce::String ("Master")
                               : juce::String (d.outputChannel + 1);

    return juce::String ("IN ") + inText + juce::String::fromUTF8 (" \xE2\x80\xA2 OUT ") + outText;
}

inline void ArrangeView::showTrackIoMenu (int idx)
{
    if (idx < 0 || idx >= (int) session.trackDefs.size()
        || idx >= (int) widgets.size())
        return;

    auto& d = session.trackDefs[(size_t) idx];
    const bool showInput = ! d.isMetronome;

    auto* aw = new juce::AlertWindow (
        juce::String::fromUTF8 ("Entrada / Saída"),
        juce::String::fromUTF8 ("Faixa: ") + d.name,
        juce::AlertWindow::NoIcon);

    auto* panel = new TrackIoDialogComponent (d.inputChannel, d.outputChannel, showInput,
                                              d.inputMetronome);
    panel->onConfirmed = [aw] { aw->exitModalState (1); };
    aw->addCustomComponent (panel);

    aw->addButton (juce::String::fromUTF8 ("OK"), 1,
                   juce::KeyPress (juce::KeyPress::returnKey));
    aw->addButton (juce::String::fromUTF8 ("Cancelar"), 0,
                   juce::KeyPress (juce::KeyPress::escapeKey));

    aw->enterModalState (true,
        juce::ModalCallbackFunction::create (
            [this, aw, panel, idx, showInput, wasMetro = d.inputMetronome] (int result)
            {
                const int inRow = panel->inList.getSelectedRow();
                const int outRow = panel->outList.getSelectedRow();

                delete panel;
                delete aw;

                if (result != 1 || idx >= (int) session.trackDefs.size())
                    return;

                // Linha 1 = METRÔNOMO: quem gera (e registra o undo) é o Main.
                if (showInput && ! wasMetro && inRow == 1 && onMetronomeInputRequested)
                {
                    onMetronomeInputRequested (idx);
                    return;
                }

                if (onBeforeEdit) onBeforeEdit();   // undo (uma vez p/ as duas trocas)

                auto& td = session.trackDefs[(size_t) idx];

                if (showInput && ! wasMetro && inRow >= 0)
                    td.inputChannel = inRow <= 0 ? Session::TrackDef::kInputOff : inRow - 2;

                if (outRow >= 0)
                    td.outputChannel = outRow <= 0 ? Session::TrackDef::kOutputOff
                                     : outRow == 1 ? Session::TrackDef::kOutputMaster
                                     : outRow - 2;

                session.sendChangeMessage();   // sincroniza projeto/player + tooltip do IO
            }),
        false);
}

inline void ArrangeView::layoutHeaderWidgets()
{
    layoutTempoControls();

    // Renomear p/ um nome maior eleva o mínimo: o cabeçalho acompanha sozinho.
    const int clampedW = juce::jlimit (minHeaderWidth(), kHeaderWMax, headerWidth);
    if (clampedW != headerWidth)
    {
        headerWidth = clampedW;
        resized();   // redesenha viewports/régua com a nova largura
    }

    // Recolhido: nome numa linha e botões embaixo (o que couber na altura da faixa).
    const bool wrappedControls = headerWidth < headerButtonsFitWidth();

    int y = tracksTop();

    for (size_t i = 0; i < widgets.size(); ++i)
    {
        const int th = trackHeight (i);
        auto& w = *widgets[i];

        // Faixa minimizada: só o nome. A partir de 48 px: nome em cima + controles embaixo.
        const bool metro = (i < session.trackDefs.size())
                        && (session.trackDefs[i].isMetronome || session.trackDefs[i].inputMetronome);
        const bool showControls = th >= 32;

        const bool isFolder = (i < session.trackDefs.size()) && session.trackDefs[i].isFolder;
        const bool isChild = (i < session.trackDefs.size()) && ! session.trackDefs[i].isFolder
                             && session.trackDefs[i].folderId > 0;
        const int indentX = isChild ? 18 : 0;   // um degrau à frente dentro da pasta
        const bool hidden = th <= 0;            // filho de pasta recolhida
        const bool folderHasArrow = isFolder && folderChildCount ((int) i) > 0;   // seta ▲▼ à direita do nome

        // Recolhido, o fader só aparece se a altura comporta a 3ª linha (68px). Pasta não tem fader.
        const bool showFader = showControls && ! isFolder && th >= 68;

        // Pasta em largura normal: R/M sempre visíveis (mesmo minimizada na vertical);
        // só somem quando o cabeçalho encolhe na horizontal (modo recolhido).
        const bool folderButtons = isFolder && ! wrappedControls;

        if (w.name != nullptr)   w.name->setVisible (! hidden);
        if (w.remove != nullptr) w.remove->setVisible (false);
        if (w.arm != nullptr)    w.arm->setVisible ((showControls || folderButtons) && ! metro && ! hidden);
        if (w.mute != nullptr)   w.mute->setVisible ((showControls || folderButtons) && ! hidden);
        if (w.solo != nullptr)   w.solo->setVisible (showControls && ! isFolder && ! hidden);
        if (w.io != nullptr)     w.io->setVisible (showControls && ! isFolder && ! hidden);
        if (w.volume != nullptr) w.volume->setVisible (showFader && ! hidden);
        if (w.volLabel != nullptr) w.volLabel->setVisible (showFader && ! hidden);

        // Linha 1: número (desenhado) + nome. Com controles, o nome divide a
        // linha com R (redondo) / M / S / IO; minimizada, volta à largura toda.
        if (w.name != nullptr)
        {
            const int availableW = ! (showControls || folderButtons) ? juce::jmax (10, headerWidth - 54 - indentX - (folderHasArrow ? 24 : 0))
                                      : wrappedControls ? juce::jmax (10, headerWidth - 36 - indentX - (folderHasArrow ? 24 : 0))
                                                        : juce::jmax (10, headerWidth - 150 - indentX);
            // Padrão único de 20 caracteres (não estica até os botões nem encolhe por nome).
            w.name->setBounds (24 + indentX, y + 2, juce::jmin (availableW, standardNameFieldWidth ()), 20);
        }

        if (w.remove != nullptr)
            w.remove->setBounds (headerWidth - 26, y + 2, 20, 20);

        if (showControls || folderButtons)
        {
            const int btnH = 20;

            if (! wrappedControls)
            {
                const int row1Y = y + 2;
                const int row2Y = y + 28;

                // Linha 1 (direita do nome): R redondo, M, S e IO, ancorados na direita.
                // O VU vertical desenhado ocupa os últimos ~12 px da largura (headerWidth - 10).
                const int ioX = headerWidth - 50;
                if (w.arm != nullptr)  w.arm->setBounds  (ioX - 72, row1Y, 20, btnH);
                if (w.mute != nullptr) w.mute->setBounds (ioX - 48, row1Y, 20, btnH);
                if (w.solo != nullptr) w.solo->setBounds (ioX - 24, row1Y, 20, btnH);
                if (w.io != nullptr)   w.io->setBounds   (ioX, row1Y, 38, btnH);

                // Linha 2: fader fino horizontal + valor em dB (slider encolhe junto).
                const int labelX = headerWidth - 84;
                const int sliderW = juce::jmax (30, labelX - 4 - (24 + indentX));
                if (w.volume != nullptr)   w.volume->setBounds   (24 + indentX, row2Y, sliderW, btnH);
                if (w.volLabel != nullptr) w.volLabel->setBounds (labelX, row2Y, 70, btnH);
            }
            else
            {
                // Recolhido: nome sozinho na linha 1; R/M/S/IO na linha 2;
                // fader+dB na linha 3 (só quando a altura comporta, via showFader).
                const int btnY = y + 24;
                const int btnX = 24 + indentX;
                if (w.arm != nullptr)  w.arm->setBounds  (btnX, btnY, 20, btnH);
                if (w.mute != nullptr) w.mute->setBounds (btnX + 24, btnY, 20, btnH);
                if (w.solo != nullptr) w.solo->setBounds (btnX + 48, btnY, 20, btnH);
                if (w.io != nullptr)   w.io->setBounds   (btnX + 72, btnY, 38, btnH);

                const int faderY = y + 46;
                const int sliderW = juce::jmax (30, headerWidth - btnX - 70 - 8);
                if (w.volume != nullptr)   w.volume->setBounds   (btnX, faderY, sliderW, btnH);
                if (w.volLabel != nullptr) w.volLabel->setBounds (btnX + sliderW + 4, faderY, 70, btnH);
            }
        }

        y += th;
    }
}

inline void ArrangeView::updateCanvasSizes()
{
    const int w = juce::jmax (timelineViewport.getWidth(), (int) (totalSeconds() * pixelsPerSecond) + 20);
    const int h = juce::jmax (timelineViewport.getHeight(), totalTracksHeight());

    timelineCanvas.setSize (w, h);
    headerCanvas.setSize (headerWidth, h);

    updateRegionSidebarSnapshot();

    // Projeto/janela mudou de tamanho: a seta pode ter aparecido/sumido.
    const bool shouldShow = ! regionsFitAtMinZoom();

    if (shouldShow != regionSidebarShownCached)
    {
        regionSidebarShownCached = shouldShow;
        resized();
    }
}

//==============================================================================
inline void ArrangeView::resized()
{
    auto r = getLocalBounds();
    auto toolbar = r.removeFromTop (toolbarH).reduced (6, 4);

    addTrackButton.setBounds (toolbar.removeFromLeft (78));
    toolbar.removeFromLeft (4);
    openButton.setBounds (toolbar.removeFromLeft (140));
    toolbar.removeFromLeft (8);
    zoomOutButton.setBounds (toolbar.removeFromLeft (28));
    toolbar.removeFromLeft (2);
    zoomInButton.setBounds (toolbar.removeFromLeft (28));
    toolbar.removeFromLeft (2);
    fitButton.setBounds (toolbar.removeFromLeft (74));
    toolbar.removeFromLeft (6);
    dupButton.setBounds (toolbar.removeFromLeft (78));
    toolbar.removeFromLeft (6);
    relinkButton.setBounds (toolbar.removeFromLeft (132));
    toolbar.removeFromLeft (10);
    titleLabel.setBounds (toolbar);

    // Sidebar de regiões: só reserva espaço quando nem no zoom mínimo
    // todas as regiões cabem (seta recolhida ou lista expandida).
    regionSidebarShownCached = ! regionsFitAtMinZoom();
    const int sideW = regionSidebarShownCached
                        ? (regionSidebarExpanded ? kRegionSidebarW : kRegionTabW) : 0;

    auto rulerRow = r.removeFromTop (rulerH);
    if (sideW > 0)
        rulerRow = rulerRow.withWidth (juce::jmax (0, rulerRow.getWidth() - sideW));
    rulerRow.removeFromLeft (headerWidth);
    rulerCanvas.setBounds (rulerRow);

    r.removeFromLeft (headerWidth);

    // A timeline não pode passar por baixo da sidebar (senão o fim do
    // projeto e a barra de rolagem horizontal ficam cobertos por ela).
    if (sideW > 0)
        r.removeFromRight (juce::jmin (sideW, juce::jmax (0, r.getWidth())));

    headerViewport.setBounds (getLocalBounds().withTrimmedTop (toolbarH + rulerH).withWidth (headerWidth));
    timelineViewport.setBounds (r);

    if (sideW > 0)
    {
        const int sideX = getWidth() - sideW;
        const int sideH = juce::jmax (0, getHeight() - toolbarH);

        if (regionSidebarExpanded)
        {
            // Mesmo botão de abrir, espelhado: faixa na margem esquerda da sidebar.
            regionTabButton.setBounds (sideX, toolbarH, kRegionTabW, sideH);
            regionSidebar.setBounds (sideX + kRegionTabW, toolbarH, sideW - kRegionTabW, sideH);
        }
        else
        {
            auto side = juce::Rectangle<int> (sideX, toolbarH, sideW, sideH);
            regionSidebar.setBounds (side);
            regionTabButton.setBounds (side);
        }
    }

    regionSidebar.setVisible (regionSidebarShownCached && regionSidebarExpanded);
    regionTabButton.setVisible (regionSidebarShownCached);
    regionTabButton.setButtonText (regionSidebarExpanded ? juce::String::fromUTF8 (">") : juce::String::fromUTF8 ("<"));
    regionTabButton.setTooltip (regionSidebarExpanded ? TRANS ("recolher lista das regiões")
                                                      : TRANS ("lista das regiões"));

    updateRegionSidebarSnapshot();
    updateCanvasSizes();
    layoutHeaderWidgets();
    headerSplitter.setBounds (headerWidth - 3, toolbarH, 7, juce::jmax (0, getHeight() - toolbarH));
    rulerCanvas.repaint();
}

inline void ArrangeView::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff2b2b2b));

    // Canto superior esquerdo (acima dos cabeçalhos); título fica no header principal.
    g.setColour (juce::Colour (0xff333333));
    g.fillRect (0, toolbarH, headerWidth, rulerH);
}

//==============================================================================
inline void ArrangeView::paintRuler (juce::Graphics& g)
{
    const int w = rulerCanvas.getWidth();
    const int vx = timelineViewport.getViewPositionX();

    // INDUSTRIAL: fundo escuro + bordas + marcas tick. tempo SEMPRE de 00:00; NUNCA total/24h.
    g.fillAll (juce::Colour (0xff262626));
    const int rh = rulerCanvas.getHeight();
    g.setColour (juce::Colour (0xff3b444d));
    g.fillRect (0, rh - 3, w, 3);                       // trilho inferior
    g.setColour (juce::Colour (0xff0e1418));
    g.drawHorizontalLine (rh - 1, 0.0f, (float) w);
    g.setColour (juce::Colour (0xff4a4a4a));
    g.drawHorizontalLine (rh - 3, 0.0f, (float) w);     // acento âmbar

    const double t0 = secForX ((double) vx);
    const double t1 = secForX ((double) (vx + w));

    // Linha de cima da régua (estilo Reaper): tempo em mm:ss; a de baixo traz os compassos.
    {
        static const double steps[] = { 0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800, 3600 };
        double step = 3600.0;
        for (double st : steps) { if (st * pixelsPerSecond >= 70.0) { step = st; break; } }

        g.setFont (juce::Font (10.0f));
        for (double t = std::floor (juce::jmax (0.0, t0) / step) * step; t <= t1 + step; t += step)
        {
            const int tx = (int) xForSec (t) - vx;
            g.setColour (juce::Colour (0x44ffffff));
            g.drawVerticalLine (tx, 0.0f, (float) (rh / 2));
            const int total = (int) t;
            juce::String label = juce::String (total / 60) + ":" + juce::String (total % 60).paddedLeft ('0', 2);
            if (step < 1.0) label += "." + juce::String ((int) std::round ((t - total) * 10.0));
            g.setColour (juce::Colour (0xffb8b8b8));
            g.drawText (label, tx + 2, 0, 60, rh / 2, juce::Justification::centredLeft);
        }
    }

    // Grade adaptativa: ticks a cada >=18 px e textos a cada >=60 px (potências de 2 compassos).
    const int tickStepBars = barStepForSpacing (t0, 18.0);
    const int textStepBars = barStepForSpacing (t0, 60.0);
    const int originX = (int) xForSec (0.0) - vx;
    int lastTickX = -1000000;
    int lastTextX = (originX >= -4 && originX <= w + 4) ? originX : -1000000;

    for (auto& b : bars)
    {
        if (b.time < t0 - 1.0 || b.time > t1 + 1.0)
            continue;

        const int x = (int) xForSec (b.time) - vx;

        if ((b.number - 1) % tickStepBars == 0 && x - lastTickX >= 18)
        {
            g.setColour (juce::Colour (0x33ffffff));
            g.drawVerticalLine (x, 0.0f, (float) rulerCanvas.getHeight());
            lastTickX = x;
        }

        if ((b.number - 1) % textStepBars == 0 && x - lastTextX >= 60)
        {
            g.setColour (juce::Colour (0xff9fb0b8));
            g.setFont (juce::Font (10.0f));
            g.drawText (juce::String (b.number), x + 2, rh / 2, 58, rh / 2 - 3,
                        juce::Justification::centredLeft);
            lastTextX = x;
        }
    }

    // Marcadores: linha sempre; nome só se houver >=60 px desde o último texto.
    for (auto& m : data.markers)
    {
        const int x = (int) xForSec (m.timeSec) - vx;

        if (x < -40 || x > w + 40)
            continue;

        g.setColour (juce::Colour (0xffffc857));
        g.drawVerticalLine (x, 0.0f, (float) rulerCanvas.getHeight());

        if (x - lastTextX >= 60)
        {
            g.setFont (juce::Font (10.0f));
            g.drawText (m.name, x + 3, 0, 140, rulerCanvas.getHeight(), juce::Justification::centredLeft);
            lastTextX = x;
        }
    }

    // ORIGEM 00:00 (sempre)
    {
        const int x0 = (int) xForSec (0.0) - vx;
        if (x0 >= -4 && x0 <= w + 4)
        {
            g.setColour (juce::Colour (0xffffc540));
            g.drawVerticalLine (x0, 0.0f, (float) rh);
            g.setColour (juce::Colour (0xffffc540));
            g.setFont (juce::Font (juce::Font::getDefaultMonospacedFontName(), 9.0f, juce::Font::bold));
            
        }
    }

    // Playhead.
    const int px = (int) xForSec (playheadSec) - vx;

    if (px >= -4 && px <= w + 4)
    {
        g.setColour (juce::Colour (0xff38BDF8));
        g.drawVerticalLine (px, 0.0f, (float) rulerCanvas.getHeight());
        juce::Path p;
        p.addTriangle ((float) px - 5.0f, 0.0f, (float) px + 5.0f, 0.0f, (float) px, 7.0f);
        g.fillPath (p);
    }

    g.setColour (juce::Colour (0xff4a4a4a));
    g.drawHorizontalLine (rulerCanvas.getHeight() - 1, 0.0f, (float) w);
}

inline void ArrangeView::paintHeaders (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff3a3a3a));

    // Cabeçalho do envelope de tempo (abaixo da faixa de regiões, acima da track 1).
    const int laneTop = tempoTop();
    g.setColour (juce::Colour (0xff14181c));
    g.fillRect (0, laneTop, headerWidth, tempoLaneH);
    g.setColour (juce::Colours::white.withAlpha (0.25f));
    g.drawHorizontalLine (laneTop + tempoLaneH - 1, 0.0f, (float) headerWidth);
    const int textW = headerWidth - 16;

    g.setColour (juce::Colour (0xff38BDF8));
    g.setFont (juce::Font (11.0f, juce::Font::bold));
    g.drawText ("TEMPO", 8, laneTop + 2, textW, 14, juce::Justification::centredLeft);
    g.setColour (juce::Colours::white.withAlpha (0.7f));
    g.setFont (juce::Font (10.0f));
    g.drawText (juce::String (data.bpmAt (0.0), 1) + " BPM",
                8, laneTop + tempoLaneH - 16, textW, 12, juce::Justification::centredLeft);

    // Divisória clara entre cabeçalhos e timeline.
    g.setColour (juce::Colour (0xff1c1c1c));
    g.drawVerticalLine (headerWidth - 1, (float) tracksTop(), (float) headerCanvas.getHeight());

    int y = tracksTop();

    for (size_t i = 0; i < session.trackDefs.size(); ++i)
    {
        const int th = trackHeight (i);

        if (th <= 0)
            continue;   // filho de pasta recolhida: invisível

        const bool selected = ((int) i == selectedTrack);

        // selecionado: esmaecido + mudança de cor (destaque)
        const bool multi = selectedTracks.count ((int) i) > 0;
        g.setColour (selected ? juce::Colour (0xff4d4d4d) : juce::Colour (0xff3a3a3a));
        g.fillRect (0, y, headerWidth, th);
        if (selected || multi)
        {
            g.setColour (juce::Colour (0xffffc540).withAlpha (multi ? 0.18f : 0.12f));   // destaque esmaecido; multi
            g.fillRect (0, y, headerWidth, th);
        }

        juce::Colour col = trackColourFor ((i < data.tracks.size()) ? data.tracks[i].colour : 0xff4aa3d8u, (int) i);
        g.setColour (col);
        g.fillRect (0, y + 2, 5, th - 4);

        g.setColour (juce::Colours::grey);
        g.setFont (juce::Font (11.0f));
        g.drawText (juce::String ((int) i + 1), 5, y + 3, 18, 18, juce::Justification::centredRight);

        // VU METER ao lado de cada faixa: pico de ENTRADA (não volume da track), 12 segmentos + clipping.
        const bool hasInput = i < session.trackDefs.size()
                           && ! session.trackDefs[i].isMetronome
                           && session.trackDefs[i].inputChannel >= 0;
        const float peak = (i < trackInputLevels.size()) ? trackInputLevels[i] : 0.0f;
        const int vuX = headerWidth - 10;
        const int vuW = 5;
        const int vuY = y + 3;
        const int vuH = juce::jmax (4, th - 6);
        const int segments = 12;
        const int segGap = 1;
        const int segH = juce::jmax (1, (vuH - (segments - 1) * segGap) / segments);

        // Escala em dB (-60..0): mais útil que linear para controlar entrada.
        const float dbNorm = peak > 1.0e-5f
                                 ? juce::jlimit (0.0f, 1.0f,
                                                 (juce::Decibels::gainToDecibels (peak, -60.0f) + 60.0f) / 60.0f)
                                 : 0.0f;
        const int lit = hasInput ? juce::jlimit (0, segments, (int) std::ceil (dbNorm * (float) segments)) : 0;
        const bool clipping = hasInput && peak >= 1.0f;

        g.setColour (juce::Colour (0xff101619));
        g.fillRect (vuX, vuY, vuW, vuH);

        for (int s = 0; s < segments; ++s)
        {
            // `s=0` = fundo; `s=segments-1` = pico/clipping.
            const int sy = vuY + vuH - (s + 1) * segH - s * segGap;
            const bool on = s < lit;

            const juce::Colour segColour = (s >= segments - 2) ? juce::Colour (0xffff3b30)   // clipping/vermelho
                                        : (s >= segments - 5) ? juce::Colour (0xffffc540)   // amarelo
                                                              : juce::Colour (0xff2ed573);  // verde
            g.setColour (on ? segColour : segColour.withAlpha (0.18f));
            g.fillRect (vuX + 1, sy, vuW - 2, segH);
        }

        if (clipping)   // pico estourou 0 dBFS: topo vermelho aceso
        {
            g.setColour (juce::Colour (0xffff3b30));
            g.fillRect (vuX + 1, vuY, vuW - 2, segH);
        }

        // Seta da pasta (só quando tem filhos): para baixo = recolhida, para cima = expandida.
        if (session.trackDefs[i].isFolder && folderChildCount ((int) i) > 0)
        {
            const bool wrapped = headerWidth < headerButtonsFitWidth();
            const int arrowCx = wrapped ? headerWidth - 24 : headerWidth - 64;
            const int arrowCy = th >= 48 ? y + 12 : y + th / 2;
            const bool collapsed = session.trackDefs[i].folderCollapsed;

            juce::Path tri;

            if (collapsed)
                tri.addTriangle ((float) (arrowCx - 6), (float) (arrowCy - 3), (float) (arrowCx + 6), (float) (arrowCy - 3), (float) arrowCx, (float) (arrowCy + 4));
            else
                tri.addTriangle ((float) (arrowCx - 6), (float) (arrowCy + 3), (float) (arrowCx + 6), (float) (arrowCy + 3), (float) arrowCx, (float) (arrowCy - 4));

            g.setColour (juce::Colours::white.withAlpha (0.85f));
            g.fillPath (tri);
        }

        g.setColour (juce::Colour (0xff1c1c1c));   // divisória escura entre faixas
        g.drawHorizontalLine (y + th - 1, 0.0f, (float) headerWidth);

        y += th;
    }

    // Arrasto de faixa: esmaece a faixa-alvo (mesclar) ou marca a inserção (reordenar).
    if (headerTrackDragging)
    {
        if (headerTrackMergeTarget >= 0 && headerTrackMergeTarget < (int) session.trackDefs.size())
        {
            const int i = headerTrackMergeTarget;
            const int ty = trackY (i);
            const int th = trackHeight ((size_t) i);
            g.setColour (juce::Colour (0xa6000000));
            g.fillRect (0, ty, headerWidth, th);
            g.setColour (juce::Colours::white.withAlpha (0.8f));
            g.drawRect (0, ty, headerWidth, th, 2);
        }
        else if (headerTrackInsertIndex >= 0)
        {
            int iy = tracksTop();
            const int upto = juce::jmin (headerTrackInsertIndex, (int) session.trackDefs.size());

            for (int i = 0; i < upto; ++i)
                iy += trackHeight ((size_t) i);

            g.setColour (juce::Colour (0xff4aa3d8));
            g.fillRect (0, iy - 1, headerWidth, 3);
            g.fillRect (0, iy - 4, 6, 9);
            g.fillRect (headerWidth - 6, iy - 4, 6, 9);
        }

        if (headerTrackDragSource >= 0 && headerTrackDragSource < (int) session.trackDefs.size())
        {
            const int i = headerTrackDragSource;
            g.setColour (juce::Colour (0xffffff00).withAlpha (0.9f));
            g.drawRect (0, trackY (i), headerWidth, trackHeight ((size_t) i), 2);
        }
    }
}

inline void ArrangeView::paintTimeline (juce::Graphics& g)
{
    const int w = timelineCanvas.getWidth();
    const int h = timelineCanvas.getHeight();
    const int vx = timelineViewport.getViewPositionX();
    const int vw = juce::jmax (1, timelineViewport.getViewWidth());
    const double t0 = secForX ((double) vx);
    const double t1 = secForX ((double) (vx + vw));

    g.fillAll (juce::Colour (0xff1f1f1f));

    // Faixas (fundo alternado), começando abaixo do envelope de tempo.
    // Só a área VISÍVEL é preenchida: a timeline pode ter milhões de pixels no zoom máximo.
    int y = tracksTop();

    for (size_t i = 0; i < session.trackDefs.size(); ++i)
    {
        const int th = trackHeight (i);
        const bool trackSel = ((int) i == selectedTrack) || selectedTracks.count ((int) i) > 0;

        // track selecionada: cor diferente para mostrar seleção
        if (trackSel)
            g.setColour (juce::Colour (0xff333333));
        else
            g.setColour ((i % 2 == 0) ? juce::Colour (0xff1f1f1f) : juce::Colour (0xff232323));

        g.fillRect (vx, y, vw, th);

        if (trackSel)
        {
            g.setColour (juce::Colour (0xffffc540).withAlpha (0.10f));   // destaque suave
            g.fillRect (vx, y, vw, th);
            g.setColour (juce::Colour (0xffffc540).withAlpha (0.55f));   // borda superior
            g.drawHorizontalLine (y, (float) vx, (float) (vx + vw));
        }

        g.setColour (juce::Colour (0xff2c2c2c));   // divisória sutil entre faixas
        g.drawHorizontalLine (y + th - 1, (float) vx, (float) (vx + vw));
        y += th;
    }

    // Regiões.
    for (auto& r : data.regions)
    {
        if (r.endSec <= t0 || r.startSec >= t1)
            continue;

        const int x0 = (int) xForSec (r.startSec);
        const int x1 = (int) xForSec (r.endSec);

        // Região: véu escuro discreto + bordas nítidas (não cobre a timeline no zoom out).
        g.setColour (juce::Colour (0x3514181c));
        g.fillRect (x0, tracksTop(), juce::jmax (1, x1 - x0), h - tracksTop());
        g.setColour (juce::Colour (0x73ffc540));
        g.drawVerticalLine (x0, (float) tracksTop(), (float) h);
        g.drawVerticalLine (x1, (float) tracksTop(), (float) h);

        // Nome dentro do corpo só com largura confortável (zoom out limpo).
        if (x1 - x0 >= 180)
        {
            g.setColour (juce::Colour (0xffffc540));
            g.setFont (juce::Font (10.0f, juce::Font::bold));
            g.drawText (r.name, x0 + 3, 1, 160, 14, juce::Justification::centredLeft);
        }
    }

    // Linhas de compasso adaptativas: pelo menos 18 px entre linhas verticais.
    {
        const int stepBars = barStepForSpacing (t0, 18.0);
        int lastX = -1000000;

        for (auto& b : bars)
        {
            if (b.time < t0 - 1.0 || b.time > t1 + 1.0)
                continue;

            if ((b.number - 1) % stepBars != 0)
                continue;

            const int x = (int) xForSec (b.time);

            if (x - lastX < 18)
                continue;

            g.setColour (juce::Colour (0x18ffffff));
            g.drawVerticalLine (x, 0.0f, (float) h);
            lastX = x;
        }
    }

    // Clipes.
    size_t clipIdx = 0;
    for (auto& c : data.clips)
    {
        const size_t thisClipIdx = clipIdx++;

        if (c.track < 0 || c.track >= (int) session.trackDefs.size())
            continue;

        if (c.isClick)   // item interno de click: não desenha waveform/clipe
            continue;

        if (c.positionSec + c.lengthSec < t0 || c.positionSec > t1)
            continue;

        const int cy = trackY (c.track);
        const int th = trackHeight ((size_t) c.track);

        if (th <= 0)
            continue;   // filho de pasta recolhida: não desenha

        const int x = (int) xForSec (c.positionSec);
        const int cw = juce::jmax (2, (int) (c.lengthSec * pixelsPerSecond));

        // Estilo Reaper: o item usa a cor da faixa (áudio, click e MIDI).
        juce::Colour base = trackColourFor ((c.track < (int) data.tracks.size()) ? data.tracks[(size_t) c.track].colour
                                                                                  : 0xff4aa3d8u, c.track);

        base = base.withMultipliedBrightness (c.muted ? 0.45f : 1.0f);

        juce::Rectangle<int> r (x, cy + 2, cw, th - 4);

        // Título só quando a parte VISÍVEL do clipe tem mais de 56 px (zoom out limpo, sem embolar).
        const int visibleClipW = juce::jmax (0, juce::jmin (x + cw, vx + vw) - juce::jmax (x, vx));
        const int titleH = (visibleClipW > 56 && r.getHeight() >= 24)
                               ? juce::jmin (16, r.getHeight() / 3) : 0;

        // camadas não escondem: opacidade + borda (overdub visível)
        g.setColour (base.darker (0.6f).withAlpha (0.95f));
        g.fillRoundedRectangle (r.toFloat(), 2.0f);
        g.setColour (base.brighter (0.15f));
        g.drawRoundedRectangle (r.toFloat(), 2.0f, 1.0f);

        // Barra superior de título do clipe (nome legível acima da forma de onda),
        // recortada pelo raio dos cantos do clipe.
        if (titleH > 0)
        {
            auto titleBar = r.withHeight (titleH);

            g.saveState();
            juce::Path clipPath;
            clipPath.addRoundedRectangle (r.toFloat(), 3.0f);
            g.reduceClipRegion (clipPath);
            g.setColour (base.withAlpha (0.95f));
            g.fillRect (titleBar.getX(), titleBar.getY(), titleBar.getWidth(), titleBar.getHeight());
            g.restoreState();

            g.setColour (juce::Colour (0xff3b444d));
            g.drawHorizontalLine (roundToInt (titleBar.getBottom() - 1.0f), (float) titleBar.getX(), (float) titleBar.getRight());
        }

        // seleção (single + multi)
        if ((int) thisClipIdx == selectedClip || selectedClips.count ((int) thisClipIdx) > 0)
        {
            g.setColour (juce::Colours::white);
            g.drawRoundedRectangle (r.toFloat().expanded (1.5f), 3.0f, 2.0f);
        }

        // Forma de onda.
        if (! c.isClick && ! c.isMidi && ! c.missing)
        {
            if (auto* thumb = thumbFor (c.file))
            {
                if (thumb->getTotalLength() > 0.0)
                {
                    juce::Rectangle<int> wave = r.reduced (1);

                    if (wave.getHeight() > titleH + 8)
                        wave.removeFromTop (titleH);

                    const bool clipTrackSel = (c.track == selectedTrack)
                                               || selectedTracks.count (c.track) > 0;

                    // Waveform/picos em preto para contraste com o fundo; azul não é usado na forma de onda.
                    (void) clipTrackSel;
                    g.setColour (base.brighter (1.3f).withAlpha (0.95f));

                    // Em repaint parcial (faixa estreita do playhead) desenha só a
                    // parte visível da waveform: o drawChannels percorre a largura
                    // da área recebida e mapeia o tempo nela, então recortamos a
                    // área pelo clip do Graphics e ajustamos offset/duração na
                    // mesma proporção.
                    const auto fullWave = wave;
                    const auto visibleWave = fullWave.getIntersection (g.getClipBounds());
                    const double span = juce::jmax (0.01, c.lengthSec * c.playRate);

                    if (! visibleWave.isEmpty() && fullWave.getWidth() > 0)
                    {
                        const double f0 = (double) (visibleWave.getX() - fullWave.getX()) / (double) fullWave.getWidth();
                        const double f1 = (double) (visibleWave.getRight() - fullWave.getX()) / (double) fullWave.getWidth();

                        thumb->drawChannels (g, visibleWave,
                                             c.offsetSec + span * f0,
                                             c.offsetSec + span * f1,
                                             0.85f);
                    }
                }
            }
        }

        // Barra visual no canto p/ fade-in/fade-out + drag.
        if (! c.isMidi)
        {
            const bool fadeInHover  = ((int) thisClipIdx == fadingClip && fadeMode == 3);
            const bool fadeOutHover = ((int) thisClipIdx == fadingClip && fadeMode == 4);

            g.setColour (juce::Colours::white.withAlpha (0.8f));

            // canto superior esquerdo (fade-in)
            if (c.fadeInSec > 0.0f || fadeInHover)
                g.fillRect (r.getX() + 1, r.getY() + 1, 3, 10);

            // canto superior direito (fade-out)
            if (c.fadeOutSec > 0.0f || fadeOutHover)
                g.fillRect (r.getRight() - 4, r.getY() + 1, 3, 10);

            // barra vertical enquanto arrasta
            // fade-in: barra no FIM do fade (inferior->superior até ponto marcado)
            if (fadeInHover)
                g.fillRect (r.getX() + (int) (c.fadeInSec * pixelsPerSecond), r.getY() + 1, 2, r.getHeight() - 2);
            // fade-out: barra no INÍCIO do fade (ponto marcado->inferior ao final)
            else if (fadeOutHover)
                g.fillRect (r.getRight() - (int) (c.fadeOutSec * pixelsPerSecond), r.getY() + 1, 2, r.getHeight() - 2);
        }

        // Fades.
        g.setColour (juce::Colour (0x66000000));

        if (c.fadeInSec > 0.0)
        {
            const int fw = (int) (c.fadeInSec * pixelsPerSecond);
            juce::Path p;
            // FADE-IN: inferior-esquerda -> superior -> inferior no ponto marcado
            p.addTriangle ((float) x, (float) r.getBottom(),
                           (float) (x + juce::jmin (fw, cw)), (float) r.getBottom(),
                           (float) (x + juce::jmin (fw, cw)), (float) r.getY());
            g.fillPath (p);
        }

        if (c.fadeOutSec > 0.0)
        {
            const int fw = (int) (c.fadeOutSec * pixelsPerSecond);
            juce::Path p;
            // FADE-OUT: ponto marcado -> inferior-direita ao final; superior no ponto marcado
            p.addTriangle ((float) (x + cw - juce::jmin (fw, cw)), (float) r.getY(),
                           (float) (x + cw - juce::jmin (fw, cw)), (float) r.getBottom(),
                           (float) (x + cw), (float) r.getBottom());
            g.fillPath (p);
        }

        if (c.missing)
        {
            g.setColour (juce::Colour (0xffff5555));
            g.drawRoundedRectangle (r.toFloat(), 3.0f, 1.5f);
        }

        if (titleH > 0)
        {
            g.setColour (juce::Colour (0xff101010));
            g.setFont (juce::Font (10.0f, juce::Font::bold));
            g.drawText (c.name, r.withHeight (titleH).reduced (4, 0),
                        juce::Justification::centredLeft, true);
        }
    }

    // Cenas de plugins agendadas nas pistas MIDI: linha vertical + etiqueta no
    // ponto onde o playhead dispara a cena (clique direito no ponto remove).
    for (size_t ti = 0; ti < session.trackDefs.size(); ++ti)
    {
        const auto& td = session.trackDefs[ti];

        if (! td.isMidi || td.sceneTriggers.empty())
            continue;

        const int cy = trackY ((int) ti);
        const int th = trackHeight (ti);

        if (th <= 0)
            continue;

        for (const auto& trig : td.sceneTriggers)
        {
            if (trig.timeSec < t0 - 0.5 || trig.timeSec > t1 + 0.5)
                continue;

            const double xd = xForSec (trig.timeSec);

            if (xd < (double) vx - 2.0 || xd > (double) (vx + vw) + 2.0)
                continue;

            const int x = (int) xd;

            g.setColour (juce::Colour (0xff38BDF8));
            g.drawVerticalLine (x, (float) (cy + 2), (float) (cy + th - 2));

            juce::String label = sceneTriggerText (trig.scene);

            if (label.length() > 16)
                label = label.substring (0, 15) + juce::String::fromUTF8 ("\xE2\x80\xA6");

            const juce::Font f (9.5f, juce::Font::bold);
            const int pillW = juce::jlimit (30, 120, (int) std::ceil (f.getStringWidth (label)) + 10);
            const int pillH = juce::jmax (12, juce::jmin (16, th - 4));
            const juce::Rectangle<int> pill (x + 2, cy + 3, pillW, pillH);

            g.setColour (juce::Colour (0xff38BDF8));
            g.fillRoundedRectangle (pill.toFloat(), 3.0f);
            g.setColour (juce::Colour (0xff0E1116));
            g.setFont (f);
            g.drawText (label, pill.reduced (4, 0), juce::Justification::centredLeft, true);
        }
    }

    // Clipe em gravação crescendo com o playhead + waveform ao vivo,
    // em TODAS as faixas armadas deste take (congelada após parar, até salvar).
    if (liveRecording || frozenLiveRecording)
    {
        const int xStart = (int) xForSec (juce::jmax (0.0, liveRecordStartSec));
        const int pxPlayhead = (int) xForSec (playheadSec);

        for (int track : liveRecordTracks)
        {
            if (track < 0 || track >= (int) session.trackDefs.size()) continue;
            const int cy = trackY (track);
            const int th = trackHeight ((size_t) track);
            paintLiveWaveform (g, track, cy, th, xStart, pxPlayhead, pixelsPerSecond);
        }
    }

    // Grade do metrônomo.
    paintMetronome (g, h, t0, t1);

    // Envelope de tempo (acima da track 1, por cima da grade).
    paintTempoLane (g, w, t0, t1);

    // Faixa de marcadores/regiões, fixa no topo durante a rolagem vertical.
    paintMarkerLane (g, w, t0, t1);

    // Retângulo de seleção (marquee).
    if (marquee && marqueeRect.getWidth() > 0.0f && marqueeRect.getHeight() > 0.0f)
    {
        g.setColour (juce::Colour (0x22ffffff));
        g.fillRect (marqueeRect);
        g.setColour (juce::Colour (0xffffffff));
        g.drawRect (marqueeRect, 1.0f);
    }

    // Arrasto de faixa: esmaece a linha da timeline da faixa-alvo (mesclar).
    if (headerTrackDragging && headerTrackMergeTarget >= 0
        && headerTrackMergeTarget < (int) session.trackDefs.size())
    {
        const int i = headerTrackMergeTarget;
        const int ty = trackY (i);
        const int th = trackHeight ((size_t) i);
        g.setColour (juce::Colour (0x99000000));
        g.fillRect (0, ty, w, th);
        g.setColour (juce::Colours::white.withAlpha (0.6f));
        g.drawRect (0, ty, w, th, 2);
    }

    // Playhead (por cima de tudo).
    const int px = (int) xForSec (playheadSec);
    g.setColour (juce::Colour (0xff38BDF8));
    g.drawVerticalLine (px, 0.0f, (float) h);
}

inline void ArrangeView::paintMetronome (juce::Graphics& g, int h, double t0, double t1)
{
    if (! metronomeOn)
        return;

    std::vector<Project::TempoPoint> map = data.tempoMap;

    if (map.empty())
        map.push_back ({ 0.0, data.bpm, data.numerator, data.denominator });

    const double end = totalSeconds();
    const float y0 = (float) tracksTop();
    const float y1 = (float) h;

    // Cada trecho do mapa de tempo tem seu próprio BPM: a grade muda a partir do nó.
    for (size_t i = 0; i < map.size(); ++i)
    {
        const double segStart = juce::jmax (0.0, map[i].timeSec);
        const double segEnd = (i + 1 < map.size()) ? map[i + 1].timeSec : end;

        if (segEnd <= t0 || segStart >= t1)
            continue;

        double bpm = map[i].bpm;
        int numerator = map[i].numerator;
        int denominator = map[i].denominator;

        if (bpm <= 0.0)     bpm = 120.0;
        if (numerator <= 0) numerator = 4;
        if (denominator <= 0) denominator = 4;

        const double eventBeatDur = (60.0 / bpm) * (4.0 / (double) denominator);
        const int sub = juce::jmax (1, gridSubdivisions);

        // Densidade em pixels: com zoom out as linhas ficam transparentes em vez de cobrir a tela.
        const double beatPx = eventBeatDur * (double) pixelsPerSecond;
        const double subPx = beatPx / (double) sub;
        const double barPx = beatPx * (double) numerator;
        const float beatFade = (float) juce::jlimit (0.0, 1.0, (beatPx - 1.5) / 10.0);
        const float subFade  = (float) juce::jlimit (0.0, 1.0, (subPx - 1.2) / 8.0);
        const float barFade  = (float) juce::jlimit (0.0, 1.0, (barPx - 2.0) / 16.0);

        // Zoom out: só compassos espaçados >=18 px (sem batidas/subdivisões densas).
        if (beatPx < 18.0)
        {
            const double barDur = eventBeatDur * (double) numerator;
            const int stepBars = barStepForSpacing (juce::jmax (segStart, t0), 18.0);

            if (barFade > 0.02f)
            {
                double t = segStart;
                int barIndex = 0;

                if (t < t0)   // começa no primeiro compasso visível, mantendo o passo
                {
                    const int skip = (int) std::floor ((t0 - t) / barDur);
                    t += (double) skip * barDur;
                    barIndex = skip;
                }

                for (; t < segEnd && t <= t1 + barDur; t += barDur, ++barIndex)
                {
                    if (barIndex % stepBars != 0)
                        continue;

                    const float x = (float) xForSec (t);
                    g.setColour (juce::Colour (0x66ffc540).withMultipliedAlpha (barFade));
                    g.drawLine (x, y0, x, y1, 1.0f);
                }
            }

            continue;
        }

        // Pula batidas fora da área visível (projetos longos).
        int kStart = 0;
        if (segStart < t0)
            kStart = (int) std::floor ((t0 - segStart) / eventBeatDur);

        for (int k = kStart; ; ++k)
        {
            const double t = segStart + (double) k * eventBeatDur;

            if (t >= segEnd || t > t1 + eventBeatDur * 2.0)
                break;

            const bool isDownbeat = (k % numerator) == 0;
            const float x = (float) xForSec (t);

            if (isDownbeat)
            {
                if (barFade > 0.02f)
                {
                    g.setColour (juce::Colour (0x66ffc540).withMultipliedAlpha (barFade));
                    g.drawLine (x, y0, x, y1, 1.0f);
                    // Números de compasso ficam só na régua (sem sobreposição na timeline).
                }
            }
            else if (beatFade > 0.02f)
            {
                g.setColour (juce::Colour (0x5588aabb).withMultipliedAlpha (beatFade));
                g.drawLine (x, y0, x, y1, 1.0f);
            }

            // Subdivisões só quando espaçadas >=18 px (omitidas no zoom out).
            if (subPx >= 18.0 && subFade > 0.02f)
            {
                for (int j = 1; j < sub; ++j)
                {
                    const double ts = t + (double) j * (eventBeatDur / (double) sub);
                    if (ts >= segEnd || ts > t1 + eventBeatDur) break;
                    const float xs = (float) xForSec (ts);
                    g.setColour (juce::Colour (0x88558aab).withMultipliedAlpha (subFade));
                    g.drawLine (xs, y0, xs, y1, 0.8f);
                }
            }
        }
    }
}

//==============================================================================
// Envelope de tempo acima da track 1: linha de BPM com nós de mudança.
inline void ArrangeView::paintTempoLane (juce::Graphics& g, int w, double t0, double t1)
{
    const int laneTop = tempoTop();
    const int lvx0 = juce::jmax (0, (int) xForSec (t0));
    const int lvx1 = juce::jmin (w, (int) xForSec (t1) + 2);

    g.setColour (juce::Colour (0xff14181c));
    g.fillRect (lvx0, laneTop, juce::jmax (1, lvx1 - lvx0), tempoLaneH);
    g.setColour (juce::Colours::white.withAlpha (0.22f));
    g.drawHorizontalLine (laneTop + tempoLaneH - 1, (float) lvx0, (float) lvx1);

    const bool showSelection = hasTempoSelection
                               || (tempoSelecting && tempoSelEndSec > tempoSelStartSec + 1.0e-9);

    const int selX0 = showSelection ? (int) xForSec (tempoSelStartSec) : 0;
    const int selX1 = showSelection ? (int) xForSec (tempoSelEndSec) : 0;

    if (showSelection)
    {
        g.setColour (juce::Colour (0xff4aa3d8).withAlpha (0.20f));
        g.fillRect (selX0, laneTop, juce::jmax (1, selX1 - selX0), tempoLaneH);

        g.setColour (juce::Colour (0xff38BDF8).withAlpha (0.75f));
        g.drawVerticalLine (selX0, (float) laneTop, (float) (laneTop + tempoLaneH));
        g.drawVerticalLine (selX1, (float) laneTop, (float) (laneTop + tempoLaneH));
    }

    if (tempoMarkInSec >= 0.0)
    {
        const int markX = (int) xForSec (tempoMarkInSec);
        g.setColour (juce::Colour (0xffffc540).withAlpha (0.30f));
        g.fillRect (markX - 1, laneTop, 3, tempoLaneH);
        g.setColour (juce::Colour (0xffffc540));
        g.fillRect (markX - 1, laneTop, 2, tempoLaneH);
    }

    // Mapa ordenado cacheado: assinatura barata a cada pintura; copia/ordena só quando muda.
    juce::uint64 sig = 1469598103934665603ull;
    auto mixSig = [&sig] (juce::uint64 v) { sig ^= v + 0x9e3779b97f4a7c15ull + (sig << 6) + (sig >> 2); };

    mixSig ((juce::uint64) data.tempoMap.size());
    mixSig ((juce::uint64) (data.bpm * 1000.0));
    mixSig ((juce::uint64) data.numerator * 131ull + (juce::uint64) data.denominator);

    for (auto& p : data.tempoMap)
    {
        mixSig ((juce::uint64) (p.timeSec * 100000.0));
        mixSig ((juce::uint64) (p.bpm * 1000.0));
        mixSig ((juce::uint64) ((juce::uint64) p.numerator * 31ull + (juce::uint64) p.denominator));
    }

    if (sig != sortedTempoSig)
    {
        sortedTempoSig = sig;
        sortedTempoCache = data.tempoMap;

        if (sortedTempoCache.empty())
            sortedTempoCache.push_back ({ 0.0, data.bpm, data.numerator, data.denominator });

        std::sort (sortedTempoCache.begin(), sortedTempoCache.end(),
                   [] (const auto& a, const auto& b) { return a.timeSec < b.timeSec; });
    }

    const auto& map = sortedTempoCache;

    const double end = totalSeconds() + 60.0;
    const float top = 4.0f;
    const float bot = (float) tempoLaneH - 5.0f;
    const float laneTopF = (float) laneTop;   // bot é relativo ao topo do envelope

    auto yForBpm = [top, bot, laneTopF] (double bpm)
    {
        const double lo = 40.0, hi = 240.0;
        const double v = juce::jlimit (lo, hi, bpm);
        return laneTopF + (float) (top + (1.0 - (v - lo) / (hi - lo)) * (bot - top));
    };

    float lastBpmTextX = -1000000.0f;   // texto do BPM só a cada >=60 px (zoom out limpo)

    auto nodeIsSelected = [&] (double timeSec)
    {
        if (hasTempoSelection && timeSec >= tempoSelStartSec - 1.0e-6
            && timeSec <= tempoSelEndSec + 1.0e-6)
            return true;

        if (tempoSelecting && tempoSelEndSec > tempoSelStartSec + 1.0e-6
            && timeSec >= tempoSelStartSec - 1.0e-6 && timeSec <= tempoSelEndSec + 1.0e-6)
            return true;

        return tempoMarkInSec >= 0.0 && std::abs (timeSec - tempoMarkInSec) < 1.0e-6;
    };

    for (size_t i = 0; i < map.size(); ++i)
    {
        const double start = juce::jmax (0.0, map[i].timeSec);
        const double segEnd = (i + 1 < map.size()) ? map[(size_t) i + 1].timeSec : end;

        if (segEnd < t0 || start > t1)
            continue;

        const float x0 = (float) xForSec (start);
        const float x1 = (float) xForSec (segEnd);
        const float y = yForBpm (map[i].bpm);
        const bool selectedNode = nodeIsSelected (map[i].timeSec);

        g.setColour (selectedNode ? juce::Colour (0xffffc540)
                                  : juce::Colour (0xff38BDF8).withAlpha (0.85f));
        g.drawLine (x0, y, x1, y, 3.0f);

        if (i > 0)
        {
            g.setColour (selectedNode ? juce::Colour (0xffffc540).withAlpha (0.9f)
                                      : juce::Colour (0xff38BDF8).withAlpha (0.7f));
            g.drawLine (x0, y, x0, yForBpm (map[(size_t) i - 1].bpm), 2.0f);
        }

        // Nó de mudança de tempo (diâmetro 12 px; âmbar quando selecionado).
        if (selectedNode)
        {
            g.setColour (juce::Colour (0xffffc540));
            g.fillEllipse (x0 - 6.0f, y - 6.0f, 12.0f, 12.0f);
            g.setColour (juce::Colours::white.withAlpha (0.9f));
            g.drawEllipse (x0 - 6.0f, y - 6.0f, 12.0f, 12.0f, 1.5f);
        }
        else
        {
            g.setColour (juce::Colour (0xff38BDF8));
            g.fillEllipse (x0 - 6.0f, y - 6.0f, 12.0f, 12.0f);
        }

        if (x0 - lastBpmTextX >= 60.0f)
        {
            g.setColour (juce::Colours::white.withAlpha (0.78f));
            g.setFont (juce::Font (9.0f));
            g.drawText (juce::String (map[i].bpm, 1) + " BPM",
                        (int) x0 + 9, juce::jmax (laneTop + 2, (int) y - 18), 80, 12,
                        juce::Justification::centredLeft);
            lastBpmTextX = x0;
        }
    }

    if (showSelection)
    {
        const int count = tempoNodeCountInRange (tempoSelStartSec, tempoSelEndSec);
        const int labelW = 86;
        const int labelX = juce::jlimit (lvx0 + 2, juce::jmax (lvx0 + 2, lvx1 - labelW - 4),
                                         (selX0 + selX1) / 2 - labelW / 2);

        g.setColour (juce::Colour (0xffffc540));
        g.setFont (juce::Font (10.0f, juce::Font::bold));
        g.drawText (juce::String (count) + (count == 1 ? juce::String::fromUTF8 (" nó") : juce::String::fromUTF8 (" nós")),
                    labelX, laneTop + 2, labelW, 12, juce::Justification::centred, true);

        const int fullH = timelineCanvas.getHeight();
        g.setColour (juce::Colour (0xffffc540).withAlpha (0.60f));
        g.drawVerticalLine (selX0, (float) laneTop, (float) fullH);
        g.drawVerticalLine (selX1, (float) laneTop, (float) fullH);
    }
}


//==============================================================================
inline void ArrangeView::paintMarkerLane (juce::Graphics& g, int w, double t0, double t1)
{
    // Sticky region bar: render at the current vertical scroll offset so it
    // remains on the first visible row when the user scrolls down.
    const int vy = juce::jmax (0, timelineViewport.getViewPositionY());
    g.saveState();
    g.addTransform (juce::AffineTransform::translation (0.0f, (float) vy));

    // fundo (só a área visível: a timeline pode ter milhões de pixels)
    const int vx0 = juce::jmax (0, (int) xForSec (t0));
    const int vx1 = juce::jmin (w, (int) xForSec (t1) + 2);

    g.setColour (juce::Colour (0xff141820));
    g.fillRect (vx0, 0, juce::jmax (1, vx1 - vx0), markerLaneH);
    g.setColour (juce::Colour (0xff232A36));
    g.drawHorizontalLine (markerLaneH - 1, (float) vx0, (float) vx1);

    const int currentRegion = regionIndexAtSec (playheadSec);

    // Regiões numeradas + nomeadas.
    int number = 0;
    for (size_t i = 0; i < data.regions.size(); ++i)
    {
        auto& r = data.regions[i];
        ++number;

        double rs = r.startSec, re = r.endSec;
        if (draggingRegion && (int) i == draggingRegionIndex)
        {
            rs += regionDragDelta;
            re += regionDragDelta;
        }

        if (re < t0 || rs > t1) continue;

        const int x0 = (int) xForSec (rs);
        const int x1 = (int) xForSec (re);

        const juce::Colour regionColour ((juce::uint32) r.colour);
        const bool isCurrent = ((int) i == currentRegion);
        g.setColour (isCurrent ? juce::Colour (0xff272E3B) : juce::Colour (0xff1F242E));
        g.fillRect (x0, 1, juce::jmax (1, x1 - x0), markerLaneH - 2);
        g.setColour (isCurrent ? juce::Colour (0xff38BDF8) : juce::Colour (0xff2C3442));
        g.drawRect (juce::Rectangle<int> (x0, 1, juce::jmax (1, x1 - x0), markerLaneH - 2), 1.0f);
        g.setColour (regionColour.withAlpha (0.9f));
        g.fillRect (x0, 1, 3, markerLaneH - 2);

        // marcadores de início e fim
        g.fillRect (x0 - 1, 0, 2, markerLaneH);
        g.fillRect (x1 - 1, 0, 2, markerLaneH);

        // Rótulo estilo REAPER: número + nome; o BPM médio (se fosse um só)
        // aparece ao lado, em fonte monoespaçada de metade do tamanho e cor
        // ciano. No zoom out encolhe para só o número e some se nem ele couber.
        const juce::Font nameFont (13.5f, juce::Font::bold);
        const juce::Font bpmFont (juce::Font::getDefaultMonospacedFontName(), 8.0f, juce::Font::italic);
        const int avail = (x1 - x0) - 12;
        const juce::String base = juce::String (number)
                                + (r.name.isNotEmpty() ? (" " + r.name) : juce::String());
        const double avgBpm = data.averageBpmInRange (r.startSec, r.endSec, r.bpm);
        const juce::String bpmText = avgBpm > 0.0 ? juce::String (avgBpm, 2) + " BPM"
                                                  : juce::String();
        const int bpmW = bpmText.isNotEmpty()
                             ? (int) std::ceil (bpmFont.getStringWidth (bpmText)) + 2
                             : 0;

        if (avail >= 56)
        {
            const int nameTextW = (int) std::ceil (nameFont.getStringWidth (base));
            const bool bpmAfterName = bpmW > 0 && nameTextW + 6 + bpmW <= avail;
            const bool bpmTruncating = bpmW > 0 && ! bpmAfterName && avail > bpmW + 50;

            g.setFont (nameFont);
            g.setColour (juce::Colours::white);

            if (bpmAfterName)
            {
                g.drawText (base, x0 + 6, 1, nameTextW + 1, markerLaneH - 2,
                            juce::Justification::centredLeft, false);

                g.setColour (juce::Colour (0xff7fd4e8));
                g.setFont (bpmFont);
                g.drawText (bpmText, x0 + 6 + nameTextW + 6, 1, bpmW, markerLaneH - 2,
                            juce::Justification::centredLeft, false);
            }
            else if (bpmTruncating)
            {
                const int nameW = avail - bpmW - 6;
                g.drawText (base, x0 + 6, 1, nameW, markerLaneH - 2,
                            juce::Justification::centredLeft, true);

                g.setColour (juce::Colour (0xff7fd4e8));
                g.setFont (bpmFont);
                g.drawText (bpmText, x0 + 6 + nameW + 6, 1, bpmW, markerLaneH - 2,
                            juce::Justification::centredLeft, false);
            }
            else
            {
                g.drawText (base, x0 + 6, 1, avail, markerLaneH - 2,
                            juce::Justification::centredLeft, true);
            }
        }
        else if (avail >= 14)
        {
            g.setColour (juce::Colours::white);
            g.setFont (nameFont);
            g.drawText (juce::String (number), x0 + 2, 1, juce::jmax (10, (x1 - x0) - 4), markerLaneH - 2,
                        juce::Justification::centredLeft);
        }
    }

    // preview de criação
    if (creatingRegion)
    {
        const int x0 = (int) xForSec (juce::jmin (regionCreateStart, regionCreateEnd));
        const int x1 = (int) xForSec (juce::jmax (regionCreateStart, regionCreateEnd));
        g.setColour (juce::Colour (0x88ffffff));
        g.fillRect (x0, 1, juce::jmax (1, x1 - x0), markerLaneH - 2);
    }

    g.restoreState();
}

inline int ArrangeView::regionAt (int x, int y) const
{
    if (y < 0 || y >= markerLaneH) return -1;
    const double t = secForX (x);

    for (size_t i = 0; i < data.regions.size(); ++i)
    {
        const auto& r = data.regions[i];
        if (t >= r.startSec && t <= r.endSec)
            return (int) i;
    }

    return -1;
}

inline bool ArrangeView::addRegion (double startSec, double endSec)
{
    double a = juce::jmax (0.0, juce::jmin (startSec, endSec));
    double b = juce::jmax (startSec, endSec);
    if (b - a < 0.01) return false;

    if (onBeforeEdit) onBeforeEdit();   // undo

    Project::Region r;
    r.id = (int) data.regions.size() + 1;
    r.startSec = a;
    r.endSec = b;
    r.name = juce::String::fromUTF8 ("Região ") + juce::String ((int) data.regions.size() + 1);
    data.regions.push_back (r);

    rebuildBars();
    updateCanvasSizes();
    timelineCanvas.repaint();
    notifyProjectChanged();
    return true;
}

inline juce::String ArrangeView::formatTimeSec (double sec) const
{
    sec = juce::jmax (0.0, sec);
    const int ms = (int) juce::roundToInt ((sec - (double) (int) sec) * 1000.0);
    const int total = (int) sec;
    return juce::String (total / 60).paddedLeft ('0', 2) + ":"
         + juce::String (total % 60).paddedLeft ('0', 2) + "."
         + juce::String (ms).paddedLeft ('0', 3);
}

inline void ArrangeView::showRegionInsertDialog (double timeSec)
{
    const double t = juce::jmax (0.0, timeSec);
    const int regionNumber = (int) data.regions.size() + 1;

    auto* selector = new juce::ColourSelector (juce::ColourSelector::showColourAtTop
                                                  | juce::ColourSelector::showSliders
                                                  | juce::ColourSelector::showColourspace);
    selector->setCurrentColour (juce::Colour (0x4455a3d4u));
    selector->setSize (320, 320);

    juce::Component::SafePointer<ArrangeView> safeThis (this);
    auto* aw = new juce::AlertWindow (juce::String::fromUTF8 ("Adicionar região"),
                                      juce::String::fromUTF8 ("Região nº ") + juce::String (regionNumber)
                                          + "\n" + juce::String::fromUTF8 ("Tempo exato: ") + formatTimeSec (t),
                                      juce::AlertWindow::QuestionIcon);

    aw->addTextEditor ("name", juce::String::fromUTF8 ("Região ") + juce::String (regionNumber), "Nome", false);
    aw->addTextEditor ("inicio", formatTimeSec (t), juce::String::fromUTF8 ("Início"), false);
    aw->addTextEditor ("fim", formatTimeSec (t + 1.0), juce::String::fromUTF8 ("Fim"), false);
    aw->addCustomComponent (selector);
    aw->addButton ("OK", 1);
    aw->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    aw->enterModalState (true, juce::ModalCallbackFunction::create (
        [safeThis, aw, selector, t] (int result)
        {
            if (auto* av = safeThis.getComponent())
            {
                if (result == 1)
                {
                    const juce::uint32 argb = selector->getCurrentColour().getARGB();

                    double ini = av->parseTimeSec (aw->getTextEditorContents ("inicio"), t);
                    double fim = av->parseTimeSec (aw->getTextEditorContents ("fim"), t + 1.0);

                    if (av->addRegion (ini, fim))
                    {
                        // nome + cor
                        auto& r = av->data.regions.back();
                        const juce::String nm = aw->getTextEditorContents ("name");
                        if (nm.isNotEmpty()) r.name = nm;
                        r.colour = (int) argb;

                        av->timelineCanvas.repaint();
                        av->notifyProjectChanged();
                    }
                }
            }

            aw->removeChildComponent (selector);
            delete selector;
            delete aw;
        }), false);
}

inline double ArrangeView::parseTimeSec (const juce::String& s, double fallback) const
{
    // aceita "mm:ss.mmm" ou segundos
    const juce::String t = s.trim();
    if (t.isEmpty()) return fallback;

    if (t.containsChar (':'))
    {
        const juce::String mins = t.upToFirstOccurrenceOf (":", false, false);
        const juce::String secs = t.fromFirstOccurrenceOf (":", false, false);
        return juce::jmax (0.0, mins.getIntValue() * 60.0 + secs.getDoubleValue());
    }

    return juce::jmax (0.0, t.getDoubleValue());
}

// BPM na maior parte da região: maior soma de duração com mesmo BPM no `tempoMap`.
inline double ArrangeView::dominantRegionBpm (int index) const
{
    if (index < 0 || index >= (int) data.regions.size())
        return juce::jmax (1.0, data.bpm);

    const auto& r = data.regions[(size_t) index];
    const double start = juce::jmax (0.0, r.startSec);
    const double end = juce::jmax (start + 0.000001, r.endSec);

    std::vector<double> cuts;
    cuts.push_back (start);
    cuts.push_back (end);

    for (const auto& tp : data.tempoMap)
        if (tp.timeSec > start + 1.0e-9 && tp.timeSec < end - 1.0e-9)
            cuts.push_back (tp.timeSec);

    std::sort (cuts.begin(), cuts.end());
    cuts.erase (std::unique (cuts.begin(), cuts.end(),
                             [] (double a, double b) { return std::abs (a - b) < 1.0e-9; }), cuts.end());

    double bestBpm = juce::jmax (1.0, data.bpmAt (start));
    double bestDuration = -1.0;

    // Region::bpm fallback para projetos sem tempoMap.
    if (data.tempoMap.empty())
        bestBpm = juce::jmax (1.0, r.bpm > 0.0 ? r.bpm : data.bpm);

    for (size_t i = 0; i + 1 < cuts.size(); ++i)
    {
        const double segStart = cuts[i];
        const double segEnd = cuts[i + 1];
        const double duration = segEnd - segStart;

        if (duration <= 0.0)
            continue;

        const double bpm = juce::jmax (1.0, data.bpmAt (segStart + 1.0e-7));

        if (duration > bestDuration + 1.0e-9)
        {
            bestDuration = duration;
            bestBpm = bpm;
        }
    }

    return juce::jmax (1.0, bestBpm);
}

inline void ArrangeView::renameRegion (int index, const juce::String& name)
{
    if (index < 0 || index >= (int) data.regions.size()) return;

    if (onBeforeEdit) onBeforeEdit();   // undo

    auto& region = data.regions[(size_t) index];
    const juce::String oldName = region.name;
    const int regionNumber = index + 1;

    // Subpasta usada para gravações/imports dentro da região.
    auto sanitizeFolder = [regionNumber] (juce::String s)
    {
        return Project::Data::sanitizeFolderName (std::move (s), "Regiao " + juce::String (regionNumber));
    };

    const juce::String oldFolderName = sanitizeFolder (oldName.isNotEmpty() ? oldName : ("Regiao " + juce::String (regionNumber)));
    const juce::String newFolderName = sanitizeFolder (name.isNotEmpty() ? name : ("Regiao " + juce::String (regionNumber)));

    // Raiz do projeto: onde `.mr18` e `chains.xml` ficam; pasta da região fica embaixo.
    juce::File root;
    if (data.projectDir.isNotEmpty())
        root = juce::File (data.projectDir);

    juce::File oldFolder;
    juce::File newFolder;

    if (root.isDirectory() && oldFolderName.isNotEmpty() && newFolderName.isNotEmpty())
    {
        oldFolder = root.getChildFile (oldFolderName);
        newFolder = root.getChildFile (newFolderName);
    }

    region.name = name;   // `renameRegion` mantém nome do usuário; pasta usa nome sanitizado

    // Atualiza clipes que apontam para um arquivo movido.
    auto remapClipPath = [this] (const juce::String& oldPath, const juce::String& newPath)
    {
        for (auto& c : data.clips)
        {
            if (c.file == oldPath)       c.file = newPath;
            if (c.sourceFile == oldPath) c.sourceFile = newPath;
        }
    };

    auto remapFolder = [this] (const juce::File& fromDir, const juce::File& toDir)
    {
        for (auto& c : data.clips)
        {
            auto movePath = [&fromDir, &toDir] (juce::String& path)
            {
                if (path.isEmpty()) return;

                juce::File f (path);
                if (f == fromDir || f.isAChildOf (fromDir))
                {
                    const juce::String rel = f == fromDir ? juce::String() : f.getRelativePathFrom (fromDir);
                    f = rel.isEmpty() ? toDir : toDir.getChildFile (rel);
                    path = f.getFullPathName();
                }
            };

            movePath (c.file);
            movePath (c.sourceFile);
        }
    };

    // Renomeia a pasta automaticamente, sem criar cópias. Trata:
    //  - pasta nova inexistente: rename direto;
    //  - só mudança de maiúsculas/minúsculas (macOS): via nome temporário;
    //  - pasta nova já existente: MESCLA arquivos (nome único) e remove a antiga vazia.
    if (oldFolder.isDirectory() && oldFolderName != newFolderName)
    {
        const bool caseOnly = oldFolder.getFullPathName().equalsIgnoreCase (newFolder.getFullPathName());

        if (caseOnly)
        {
            juce::File tmp = root.getChildFile (oldFolderName + ".renomeando");
            int n = 2;
            while (tmp.exists()) tmp = root.getChildFile (oldFolderName + ".renomeando" + juce::String (n++));

            if (oldFolder.moveFileTo (tmp))
            {
                if (tmp.moveFileTo (newFolder))
                    remapFolder (oldFolder, newFolder);
                else
                    tmp.moveFileTo (oldFolder);   // restaura
            }
        }
        else if (newFolder.exists())
        {
            juce::Array<juce::File> inside;
            oldFolder.findChildFiles (inside, juce::File::findFiles, true, "*");

            for (auto f : inside)
            {
                juce::String rel = f.getRelativePathFrom (oldFolder);
                juce::File dest = newFolder.getChildFile (rel);
                dest.getParentDirectory().createDirectory();

                if (dest.existsAsFile())
                {
                    const juce::String stem = dest.getFileNameWithoutExtension();
                    const juce::String ext = dest.getFileExtension();
                    int k = 2;
                    while (dest.existsAsFile())
                        dest = dest.getParentDirectory().getChildFile (stem + "_" + juce::String (k++) + ext);
                }

                if (f.moveFileTo (dest))
                    remapClipPath (f.getFullPathName(), dest.getFullPathName());
            }

            // Só remove a antiga se não sobrou nada.
            juce::Array<juce::File> left;
            oldFolder.findChildFiles (left, juce::File::findFiles, true, "*");
            if (left.isEmpty()) oldFolder.deleteRecursively();
        }
        else if (oldFolder.moveFileTo (newFolder))
        {
            remapFolder (oldFolder, newFolder);
        }
    }

    timelineCanvas.repaint();
    notifyProjectChanged();
}

inline void ArrangeView::setRegionColor (int index, juce::uint32 argb)
{
    if (index < 0 || index >= (int) data.regions.size()) return;
    if (onBeforeEdit) onBeforeEdit();   // undo
    data.regions[(size_t) index].colour = (int) argb;
    timelineCanvas.repaint();
    notifyProjectChanged();
}

inline void ArrangeView::setAllRegionsColor (juce::uint32 argb)
{
    if (onBeforeEdit) onBeforeEdit();   // undo
    for (auto& r : data.regions)
        r.colour = (int) argb;
    timelineCanvas.repaint();
    notifyProjectChanged();
}

inline void ArrangeView::renameRegionDialog (int index)
{
    if (index < 0 || index >= (int) data.regions.size()) return;

    juce::Component::SafePointer<ArrangeView> safeThis (this);
    const auto& region = data.regions[(size_t) index];
    const double totalSec = juce::jmax (0.0, region.endSec - region.startSec);
    const double bpm = dominantRegionBpm (index);
    const juce::String info =
        juce::String::fromUTF8 ("Tempo total: ")
            + formatTimeSec (totalSec)
            + juce::String::fromUTF8 ("\nBPM ")
            + juce::String::formatted ("%.3f", bpm);

    auto* aw = new juce::AlertWindow (juce::String::fromUTF8 ("Região"),
                                      info,
                                      juce::AlertWindow::QuestionIcon);
    aw->addTextEditor ("name", data.regions[(size_t) index].name, "Nome", false);
    aw->addButton ("OK", 1);
    aw->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    aw->enterModalState (true, juce::ModalCallbackFunction::create (
        [safeThis, index, aw] (int result)
        {
            if (auto* av = safeThis.getComponent())
            {
                if (result == 1)
                    av->renameRegion (index, aw->getTextEditorContents ("name"));
                delete aw;
            }
        }), false);
}

inline void ArrangeView::pickRegionColor (int index, bool all)
{
    if (! all && (index < 0 || index >= (int) data.regions.size())) return;

    const int current = all ? 0x4455a3d4 : data.regions[(size_t) index].colour;

    auto* selector = new juce::ColourSelector (juce::ColourSelector::showColourAtTop
                                                  | juce::ColourSelector::showSliders
                                                  | juce::ColourSelector::showColourspace);
    selector->setCurrentColour (juce::Colour ((juce::uint32) current));
    selector->setSize (320, 320);

    juce::Component::SafePointer<ArrangeView> safeThis (this);
    auto* aw = new juce::AlertWindow (juce::String::fromUTF8 ("Cor da região"),
                                      all ? juce::String::fromUTF8 ("Cor para todas as regiões:")
                                          : juce::String::fromUTF8 ("Cor desta região:"),
                                      juce::AlertWindow::QuestionIcon);
    aw->addCustomComponent (selector);
    aw->addButton ("OK", 1);
    aw->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    aw->enterModalState (true, juce::ModalCallbackFunction::create (
        [safeThis, aw, selector, index, all] (int result)
        {
            if (auto* av = safeThis.getComponent())
            {
                if (result == 1)
                {
                    const juce::uint32 argb = selector->getCurrentColour().getARGB();

                    if (all) av->setAllRegionsColor (argb);
                    else     av->setRegionColor (index, argb);
                }
            }

            aw->removeChildComponent (selector);
            delete selector;
            delete aw;
        }), false);
}

inline void ArrangeView::showRegionMenu (int index, const juce::MouseEvent& e)
{
    juce::PopupMenu m;
    m.addItem (1, juce::String::fromUTF8 ("Renomear região"));
    m.addItem (2, juce::String::fromUTF8 ("Cor da região..."));
    m.addItem (3, juce::String::fromUTF8 ("Aplicar cor a todas as regiões..."));
    m.addItem (5, juce::String::fromUTF8 ("Editar BPM do trecho..."));
    m.addSeparator();
    m.addItem (4, juce::String::fromUTF8 ("Apagar região"));

    juce::Component::SafePointer<ArrangeView> safeThis (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (e.eventComponent),
        [safeThis, index] (int result)
        {
            if (auto* av = safeThis.getComponent())
            {
                if (result == 1) av->renameRegionDialog (index);
                else if (result == 2) av->pickRegionColor (index, false);
                else if (result == 3) av->pickRegionColor (index, true);
                else if (result == 4) av->removeRegion (index);   // apagar região
                else if (result == 5 && index >= 0 && index < (int) av->data.regions.size())
                {
                    const auto& r = av->data.regions[(size_t) index];
                    av->setTempoSelection (r.startSec, r.endSec);

                    if (av->onTempoRangeEdit)
                        av->onTempoRangeEdit (r.startSec, r.endSec);
                }
            }
        });
}

inline void ArrangeView::removeRegion (int index)
{
    if (index < 0 || index >= (int) data.regions.size()) return;
    if (onBeforeEdit) onBeforeEdit();   // undo
    data.regions.erase (data.regions.begin() + index);
    draggingRegion = false; draggingRegionIndex = -1; draggingRegionEdge = -1;
    rebuildBars(); updateCanvasSizes(); timelineCanvas.repaint();
    notifyProjectChanged();
}

// Marcador de região: 1=início,2=fim. `markerLaneH`. 0=nada.
inline int ArrangeView::regionEdgeAt (int x, int y) const
{
    if (y < 0 || y >= markerLaneH) return 0;
    const double t = secForX (x);
    const int edgePx = 7;

    for (size_t i = 0; i < data.regions.size(); ++i)
    {
        const auto& r = data.regions[i];
        const int x0 = (int) xForSec (r.startSec);
        const int x1 = (int) xForSec (r.endSec);
        if (std::abs (x - x0) <= edgePx) return 1;
        if (std::abs (x - x1) <= edgePx) return 2;
    }

    (void) t;
    return 0;
}

inline void ArrangeView::moveRange (double startSec, double endSec, double delta)
{
    if (endSec <= startSec) return;
    if (delta == 0.0) return;

    if (onBeforeEdit) onBeforeEdit();   // undo

    const double eps = 1.0e-6;
    auto inside = [&] (double t) { return t >= startSec - eps && t < endSec - eps; };

    // clipes em TODOS os canais entre início e fim
    for (auto& c : data.clips)
        if (inside (c.positionSec))
            c.positionSec = juce::jmax (0.0, c.positionSec + delta);

    // configuração de BPM (nós do tempo) dentro da região
    for (auto& tp : data.tempoMap)
        if (inside (tp.timeSec))
            tp.timeSec = juce::jmax (0.0, tp.timeSec + delta);

    std::sort (data.tempoMap.begin(), data.tempoMap.end(),
               [] (const Project::TempoPoint& a, const Project::TempoPoint& b) { return a.timeSec < b.timeSec; });

    rebuildBars();
    updateCanvasSizes();
    timelineCanvas.repaint();
    notifyProjectChanged();
}

//==============================================================================
inline bool ArrangeView::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
    {
        const juce::File file (f);

        if (! file.existsAsFile())
            continue;

        if (! file.hasFileExtension ("wav;mp3;WAV;MP3"))   // WAV + MP3 obrigatórios; reader valida abaixo
        {
            // formatos JUCE (aiff/flac/ogg/m4a etc.) também se `reader` for criado.
            std::unique_ptr<juce::AudioFormatReader> reader (formatManager.createReaderFor (file));
            if (reader == nullptr)
                continue;
        }

        return true;
    }

    return false;
}

//==============================================================================
inline void ArrangeView::filesDropped (const juce::StringArray& files, int x, int y)
{
    juce::ignoreUnused (x);

    // Com o diálogo de importação ligado (Main), o drop pergunta antes de aplicar.
    if (onImportRequested)
    {
        juce::Array<juce::File> chosen;
        for (const auto& p : files)
        {
            juce::File f (p);
            if (f.exists())
                chosen.add (f);
        }

        if (chosen.size() > 0)
        {
            onImportRequested (chosen);
            return;
        }
    }

    // Base comum = playhead no momento do drop. Todos os arquivos começam exatamente aqui.
    const double startPos = juce::jmax (0.0, playheadSec);
    int baseTrack = trackAtY (y);
    if (baseTrack < 0) baseTrack = (int) session.trackDefs.size();

    // Pasta do projeto para importar sem referenciar arquivo externo.
    juce::File root;
    if (data.projectDir.isNotEmpty()) root = juce::File (data.projectDir);
    if (root == juce::File() || ! root.isDirectory()) root = juce::File();   // novo projeto ainda não salvo: cópia no `saveProject`

    bool any = false;
    int fileIndex = 0;

    for (const auto& path : files)
    {
        juce::File src (path);
        if (! src.existsAsFile()) continue;

        // Reader valida WAV/MP3/etc. e mede duração.
        std::unique_ptr<juce::AudioFormatReader> reader (formatManager.createReaderFor (src));
        if (reader == nullptr) continue;

        const double sr = reader->sampleRate > 0.0 ? reader->sampleRate : 48000.0;
        const double len = reader->lengthInSamples > 0 ? (double) reader->lengthInSamples / sr : 0.01;

        // Um arquivo por faixa; todos usam `startPos` como margem inicial.
        int track = baseTrack + fileIndex;

        while (track >= (int) session.trackDefs.size())
        {
            const int idx = (int) session.trackDefs.size();
            session.addTrackDef ("Faixa " + juce::String (idx + 1),
                                 juce::jlimit (0, kNumChannels - 1, idx % kNumChannels),
                                 juce::jlimit (0, kNumChannels - 1, idx % kNumChannels));
            session.trackDefs.back().inputChannel = Session::TrackDef::kInputOff;   // arquivo importado não arma entrada
            session.trackDefs.back().armed = false;

            if (data.tracks.size() < session.trackDefs.size())
            {
                Project::Track t;
                t.name = session.trackDefs.back().name;
                t.inputChannel = session.trackDefs.back().inputChannel;
                t.outputChannel = session.trackDefs.back().outputChannel;
                t.height = (double) kDefaultTrackH;
                data.tracks.push_back (t);
            }
        }

        // Destino: copiar para pasta do projeto; região => subpasta `<projeto>/<região>`.
        juce::File dest = src;

        if (root.isDirectory())
        {
            juce::File destDir = root;
            juce::String regionName;

            for (size_t r = 0; r < data.regions.size(); ++r)
            {
                const auto& reg = data.regions[r];
                if (startPos >= reg.startSec - 1.0e-3 && startPos < reg.endSec)
                {
                    regionName = reg.name;
                    if (regionName.trim().isEmpty()) regionName = "Regiao " + juce::String ((int) r + 1);
                    regionName = Project::Data::sanitizeFolderName (regionName);
                    break;
                }
            }

            if (regionName.isNotEmpty())
                destDir = root.getChildFile (regionName);

            destDir.createDirectory();
            dest = destDir.getChildFile (src.getFileName());

            if (dest.existsAsFile() && dest != src)
            {
                const juce::String stem = src.getFileNameWithoutExtension();
                const juce::String ext = src.getFileExtension();
                int n = 2;
                while (dest.existsAsFile())
                {
                    dest = destDir.getChildFile (stem + "_" + juce::String (n) + ext);
                    if (! dest.existsAsFile()) break;
                    ++n; if (n > 9999) break;
                }
            }

            if (dest != src)
                src.copyFileTo (dest);   // importa CÓPIA; não apaga arquivo original
        }

        Project::Clip clip;
        clip.track = track;
        clip.positionSec = startPos;      // exatamente no playhead / margem comum
        clip.lengthSec = juce::jmax (0.01, len);
        clip.offsetSec = 0.0;
        clip.playRate = 1.0;
        clip.fadeInSec = 0.0;
        clip.fadeOutSec = 0.0;
        clip.gain = 1.0;
        clip.pan = 0.0;
        clip.muted = false;
        clip.loop = false;
        clip.isClick = false;
        clip.isMidi = false;
        clip.missing = false;
        clip.file = dest.getFullPathName();
        clip.sourceFile = dest.getFullPathName();
        clip.name = dest.getFileName();

        if (! any && onBeforeEdit)
            onBeforeEdit();   // undo: antes do primeiro arquivo importado

        data.clips.push_back (clip);
        any = true;
        ++fileIndex;
    }

    if (any)
    {
        rebuildHeaders();
        rebuildThumbnails();
        rebuildBars();
        updateCanvasSizes();
        timelineCanvas.repaint();
        rulerCanvas.repaint();
        notifyProjectChanged();
    }
}

//==============================================================================
// Importação de áudio (diálogo do menu Exportação > Importar áudio...)
//==============================================================================
inline int ArrangeView::ensureTrackNamedForImport (const juce::String& wantedName, int newTrackOutput)
{
    juce::String name = wantedName.trim().substring (0, 25);
    if (name.isEmpty())
        name = "Faixa " + juce::String ((int) session.trackDefs.size() + 1);

    for (size_t i = 0; i < session.trackDefs.size(); ++i)
    {
        const auto& d = session.trackDefs[i];
        if (! d.isFolder && ! d.isMetronome && name.equalsIgnoreCase (d.name))
            return (int) i;
    }

    // Faixa nova de importação: sem entrada (para não realimentar); a saída
    // vem do chamador (por padrão OFF; o Main usa a saída do metrônomo).
    session.addTrackDef (name, Session::TrackDef::kInputOff, newTrackOutput);
    auto& def = session.trackDefs.back();
    def.armed = false;
    def.muted = false;
    def.solo = false;

    syncDataTracksSize();

    const int idx = (int) session.trackDefs.size() - 1;
    if (idx >= 0 && idx < (int) data.tracks.size())
    {
        auto& t = data.tracks[(size_t) idx];
        t.name = name;
        t.inputChannel = def.inputChannel;
        t.outputChannel = def.outputChannel;
        t.armed = false;
        t.muted = false;
        t.solo = false;
        t.isFolder = false;
        t.isMetronome = false;
        t.inputMetronome = false;
        if (t.height <= 0.0)
            t.height = (double) kDefaultTrackH;
    }

    return idx;
}

inline int ArrangeView::newRegionIdForImport() const
{
    int id = 1;
    for (const auto& r : data.regions)
        id = juce::jmax (id, r.id + 1);
    return id;
}

inline double ArrangeView::audioDurationOfFile (const juce::File& f)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formatManager.createReaderFor (f));
    if (reader == nullptr)
        return 0.0;

    const double sr = reader->sampleRate > 0.0 ? reader->sampleRate : 48000.0;
    return reader->lengthInSamples > 0 ? (double) reader->lengthInSamples / sr : 0.0;
}

inline juce::File ArrangeView::copyMediaForImport (const juce::File& src, const juce::String& folderName)
{
    juce::File root;
    if (data.projectDir.isNotEmpty())
        root = juce::File (data.projectDir);

    if (! root.isDirectory())
        root = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("MR18Daw").getChildFile ("imports");

    juce::File destDir = folderName.trim().isEmpty()
                             ? root
                             : root.getChildFile (Project::Data::sanitizeFolderName (folderName));
    destDir.createDirectory();

    juce::File dest = destDir.getChildFile (src.getFileName());
    if (dest == src)
        return src;

    if (dest.existsAsFile())
    {
        const juce::String stem = src.getFileNameWithoutExtension();
        const juce::String ext = src.getFileExtension();
        int n = 2;
        while (dest.existsAsFile())
        {
            dest = destDir.getChildFile (stem + "_" + juce::String (n) + ext);
            if (! dest.existsAsFile())
                break;
            ++n;
            if (n > 9999)
                break;
        }
    }

    return src.copyFileTo (dest) ? dest : src;
}

inline void ArrangeView::scrollToSec (double sec)
{
    const int x = (int) xForSec (juce::jmax (0.0, sec));
    timelineViewport.setViewPosition (juce::jmax (0, x - 40), timelineViewport.getViewPositionY());
}

inline void ArrangeView::scrollToTrack (int index)
{
    if (index < 0 || index >= (int) session.trackDefs.size())
        return;

    const int y = trackY (index);
    const int h = trackHeight ((size_t) index);
    const int viewH = timelineViewport.getViewHeight();
    const int viewY = timelineViewport.getViewPositionY();

    if (y < viewY || y + h > viewY + viewH)
    {
        const int newY = juce::jmax (0, y - juce::jmax (0, (viewH - h) / 3));
        timelineViewport.setViewPosition (timelineViewport.getViewPositionX(), newY);
        headerViewport.setViewPosition (0, newY);
    }
}

inline void ArrangeView::importFilesAsIs (const juce::Array<juce::File>& files, int destTrack, double positionSec,
                                         int newTrackOutput)
{
    const double startPos = juce::jmax (0.0, positionSec);

    // Valida primeiro: o snapshot de undo precisa vir ANTES de criar faixas/clipes.
    juce::Array<juce::File> valid;
    for (const auto& f : files)
        if (f.existsAsFile() && audioDurationOfFile (f) > 0.0)
            valid.add (f);

    if (valid.isEmpty())
        return;

    // Pasta da região que contém o playhead (mesma convenção do drop antigo).
    juce::String folderName;
    for (size_t r = 0; r < data.regions.size(); ++r)
    {
        const auto& reg = data.regions[r];
        if (startPos >= reg.startSec - 1.0e-3 && startPos < reg.endSec)
        {
            folderName = reg.name.trim().isEmpty() ? ("Regiao " + juce::String ((int) r + 1)) : reg.name;
            folderName = Project::Data::sanitizeFolderName (folderName);
            break;
        }
    }

    if (onBeforeEdit)
        onBeforeEdit();   // undo único, antes de qualquer mutação

    std::vector<int> newClipIdx;
    int firstTrack = -1;
    int fileIndex = 0;

    for (const auto& src : valid)
    {
        int track = -1;

        if (fileIndex == 0 && destTrack >= 0 && destTrack < (int) session.trackDefs.size()
            && ! session.trackDefs[(size_t) destTrack].isFolder)
            track = destTrack;
        else
        {
            // Faixa nova com nome livre (não reaproveita por engano).
            juce::String fresh = "Faixa " + juce::String ((int) session.trackDefs.size() + 1);
            int suffix = 2;
            auto nameTaken = [this] (const juce::String& n)
            {
                for (const auto& d : session.trackDefs)
                    if (! d.isFolder && n.equalsIgnoreCase (d.name))
                        return true;
                return false;
            };
            while (nameTaken (fresh))
                fresh = "Faixa " + juce::String ((int) session.trackDefs.size() + suffix++);
            track = ensureTrackNamedForImport (fresh, newTrackOutput);
        }

        juce::File dest = copyMediaForImport (src, folderName);

        Project::Clip clip;
        clip.track = track;
        clip.positionSec = startPos;
        clip.lengthSec = juce::jmax (0.01, audioDurationOfFile (src));
        clip.offsetSec = 0.0;
        clip.playRate = 1.0;
        clip.gain = 1.0;
        clip.file = dest.getFullPathName();
        clip.sourceFile = dest.getFullPathName();
        clip.name = dest.getFileName();

        newClipIdx.push_back ((int) data.clips.size());
        data.clips.push_back (clip);

        if (firstTrack < 0)
            firstTrack = track;
        ++fileIndex;
    }

    if (! newClipIdx.empty())
    {
        selectedClips.clear();
        for (int i : newClipIdx)
            selectedClips.insert (i);
        selectedClip = newClipIdx.front();
        if (firstTrack >= 0)
            selectedTrack = firstTrack;
    }

    rebuildHeaders();
    rebuildThumbnails();
    rebuildBars();
    updateCanvasSizes();
    timelineCanvas.repaint();
    rulerCanvas.repaint();
    scrollToSec (startPos);
    scrollToTrack (firstTrack);   // faixas novas podem nascer fora da tela
    notifyProjectChanged();       // o playhead atual é preservado pelo Main
}

inline bool ArrangeView::importStemFiles (const std::vector<StemImportItem>& items,
                                          double bpmIn, const juce::String& regionName,
                                          bool createRegion, bool withBars, bool withTempoNode,
                                          double trimSecIn, double positionSec,
                                          juce::String* createdRegionNameOut,
                                          int newTrackOutput,
                                          bool followTempoVariations,
                                          double firstDownbeatSec,
                                          std::vector<Project::TempoPoint> tempoVariations,
                                          int numeratorIn,
                                          int denominatorIn)
{
    const double startPos = juce::jmax (0.0, positionSec);
    const double regionStart = startPos;
    const double bpm = juce::jlimit (30.0, 300.0, bpmIn > 0.0 ? bpmIn : data.bpm);
    const double trimReq = juce::jmax (0.0, trimSecIn);

    struct Prepared { juce::File source; juce::String trackName; double duration = 0.0; };
    std::vector<Prepared> prepared;

    for (const auto& item : items)
    {
        const double d = item.source.existsAsFile() ? audioDurationOfFile (item.source) : 0.0;
        if (d <= 0.0)
            continue;
        prepared.push_back ({ item.source, item.trackName, d });
    }

    if (prepared.empty())
        return false;

    juce::String finalName = regionName.trim().substring (0, 64);
    if (finalName.isEmpty())
        finalName = juce::String::fromUTF8 ("Região ") + juce::String ((int) data.regions.size() + 1);

    const int numerator = juce::jlimit (1, 32, numeratorIn);
    const int denominator = juce::jlimit (1, 32, denominatorIn);
    const double barDur = (60.0 / bpm) * (double) numerator * (4.0 / (double) denominator);

    double audioSpan = 0.0;
    for (const auto& p : prepared)
        audioSpan = juce::jmax (audioSpan, p.duration - trimReq);
    audioSpan = juce::jmax (0.01, audioSpan);

    // Beat This!: D = first downbeat inside the (trimmed) source, in seconds.
    // Put it at bar 3 when two bars of count-in are requested (bar 1 otherwise),
    // while keeping source content and adding/removing only leading material needed
    // to make the metrical phase match. `leadIn` is one bar * 2; `trailing` mirrors it.
    const bool withCountIn = createRegion && withBars;
    const double leadIn = withCountIn ? 2.0 * barDur : 0.0;
    const double trailing = withCountIn ? 2.0 * barDur : 0.0;

    int firstDownbeatIdx = -1;
    double firstDownbeatSourceSec = firstDownbeatSec;

    // Prefer explicitly supplied downbeat data. Honor `firstDownbeatSec`;
    // otherwise use the first downbeat after trim, or tolerate an earlier
    // downbeat when the user trims ahead of it.
    if (! tempoVariations.empty())
    {
        if (firstDownbeatSourceSec >= trimReq - 1.0e-4)
        {
            for (int i = 0; i < (int) tempoVariations.size(); ++i)
            {
                if (std::abs (tempoVariations[(size_t) i].timeSec - firstDownbeatSourceSec) < 1.0e-4)
                {
                    firstDownbeatIdx = i;
                    firstDownbeatSourceSec = tempoVariations[(size_t) i].timeSec;
                    break;
                }
            }
        }

        if (firstDownbeatIdx < 0)
        {
            for (int i = 0; i < (int) tempoVariations.size(); ++i)
            {
                if (tempoVariations[(size_t) i].timeSec >= trimReq - 1.0e-4)
                {
                    firstDownbeatIdx = i;
                    firstDownbeatSourceSec = tempoVariations[(size_t) i].timeSec;
                    break;
                }
            }
        }
    }

    if (firstDownbeatSourceSec < trimReq - 1.0e-4 && firstDownbeatSourceSec >= 0.0
        && firstDownbeatIdx < 0)
        firstDownbeatSourceSec = trimReq;   // first downbeat inside trimmed source

    double trimExtra = 0.0;
    double audioStart = regionStart + leadIn;

    if (firstDownbeatSourceSec >= trimReq - 1.0e-4)
    {
        const double sourceDownbeatInClip = juce::jmax (0.0, firstDownbeatSourceSec - trimReq);

        if (sourceDownbeatInClip <= leadIn + 1.0e-4)
            audioStart = regionStart + leadIn - sourceDownbeatInClip;
        else
        {
            // More than `leadIn` of intro: keep only the two bars immediately
            // before the first downbeat; trim earlier source material.
            trimExtra = sourceDownbeatInClip - leadIn;
            audioStart = regionStart;
        }
    }

    const double trimEffective = trimReq + trimExtra;
    audioSpan = juce::jmax (0.01, audioSpan - trimExtra);
    audioStart = juce::jmax (regionStart, audioStart);

    if (onBeforeEdit)
        onBeforeEdit();   // undo único, antes de criar faixas/clipes/região

    std::vector<int> newClipIdx;
    int firstTrack = -1;

    for (const auto& p : prepared)
    {
        const int track = ensureTrackNamedForImport (p.trackName, newTrackOutput);
        if (track < 0)
            continue;

        // Se a faixa mora numa pasta recolhida, expande para o clipe aparecer.
        const int fid = (track < (int) session.trackDefs.size()) ? session.trackDefs[(size_t) track].folderId : -1;
        if (fid > 0)
        {
            for (size_t i = 0; i < session.trackDefs.size(); ++i)
                if (session.trackDefs[i].isFolder && session.trackDefs[i].folderId == fid)
                    session.trackDefs[i].folderCollapsed = false;
            for (auto& t : data.tracks)
                if (t.isFolder && t.folderId == fid)
                    t.folderCollapsed = false;
        }

        const double trim = juce::jmin (trimEffective, juce::jmax (0.0, p.duration - 0.01));
        juce::File dest = copyMediaForImport (p.source, finalName);

        Project::Clip clip;
        clip.track = track;
        clip.positionSec = audioStart;
        clip.lengthSec = juce::jmax (0.01, p.duration - trim);
        clip.offsetSec = trim;
        clip.playRate = 1.0;
        clip.gain = 1.0;
        clip.file = dest.getFullPathName();
        clip.sourceFile = dest.getFullPathName();
        clip.name = dest.getFileName();

        newClipIdx.push_back ((int) data.clips.size());
        data.clips.push_back (clip);

        if (firstTrack < 0)
            firstTrack = track;
    }

    if (newClipIdx.empty())
        return false;

    if (createRegion)
    {
        const double regionEnd = audioStart + audioSpan + trailing;
        const bool withVariations = followTempoVariations
                                 && ! tempoVariations.empty()
                                 && firstDownbeatIdx >= 0;

        Project::Region r;
        r.id = newRegionIdForImport();
        r.startSec = regionStart;
        r.endSec = regionEnd;
        r.name = finalName;
        r.bpm = bpm;
        data.regions.push_back (r);
        data.setlist.push_back (r.id);

        if (withTempoNode)
        {
            if (data.tempoMap.empty())
                data.tempoMap.push_back ({ 0.0, juce::jlimit (1.0, 300.0, data.bpm), numerator, denominator });

            // Remember restoration at the far edge before removing interior nodes.
            const double originalBpmAtRegionEnd = data.bpmAt (regionEnd);
            const bool originalHasNodeAtRegionEnd = std::any_of (data.tempoMap.begin(), data.tempoMap.end(),
                [regionEnd] (const Project::TempoPoint& p)
                { return std::abs (p.timeSec - regionEnd) < 1.0e-6; });

            // Replace a node at the region start; remove nodes strictly inside;
            // leave everything before and at/after regionEnd untouched.
            auto shouldRemove = [regionStart, regionEnd] (const Project::TempoPoint& p)
            {
                if (std::abs (p.timeSec - regionStart) < 1.0e-6)
                    return true;
                return p.timeSec > regionStart + 1.0e-6 && p.timeSec < regionEnd - 1.0e-6;
            };

            const bool removingInterior = std::any_of (data.tempoMap.begin(), data.tempoMap.end(),
                [regionStart, regionEnd] (const Project::TempoPoint& p)
                { return p.timeSec > regionStart + 1.0e-6 && p.timeSec < regionEnd - 1.0e-6; });

            data.tempoMap.erase (std::remove_if (data.tempoMap.begin(), data.tempoMap.end(), shouldRemove),
                                 data.tempoMap.end());

            std::vector<Project::TempoPoint> generated;
            double initialBpm = bpm;
            if (withVariations)
            {
                const auto& first = tempoVariations[(size_t) firstDownbeatIdx];
                if (first.bpm > 0.0)
                    initialBpm = first.bpm;
            }
            initialBpm = juce::jlimit (1.0, 300.0, initialBpm);

            generated.push_back ({ regionStart, initialBpm, numerator, denominator });

            if (withVariations)
            {
                const double outputClipOffset = trimReq + trimExtra;
                const double audioEnd = audioStart + audioSpan;

                for (int i = firstDownbeatIdx + 1; i < (int) tempoVariations.size(); ++i)
                {
                    const auto& src = tempoVariations[(size_t) i];
                    const double outputTime = audioStart + (src.timeSec - outputClipOffset);
                    if (outputTime < regionStart + leadIn - 1.0e-4)
                        continue;
                    if (outputTime > audioEnd + 1.0e-4)
                        break;
                    if (outputTime <= regionStart + 1.0e-4)
                        continue;   // regionStart node owns bar 1; first downbeat remains bar 3

                    double nodeBpm = src.bpm > 0.0 ? src.bpm : bpm;
                    nodeBpm = juce::jlimit (1.0, 300.0, nodeBpm);
                    generated.push_back ({ outputTime, nodeBpm, numerator, denominator });
                }
            }

            // Restore whatever came after the inserted song if interior nodes were removed.
            if (removingInterior && ! originalHasNodeAtRegionEnd)
                generated.push_back ({ regionEnd,
                                       juce::jlimit (1.0, 300.0, originalBpmAtRegionEnd),
                                       numerator, denominator });

            data.tempoMap.insert (data.tempoMap.end(), generated.begin(), generated.end());
            std::sort (data.tempoMap.begin(), data.tempoMap.end(),
                       [] (const Project::TempoPoint& a, const Project::TempoPoint& b) { return a.timeSec < b.timeSec; });
        }
    }

    selectedClips.clear();
    for (int i : newClipIdx)
        selectedClips.insert (i);
    selectedClip = newClipIdx.front();
    if (firstTrack >= 0)
        selectedTrack = firstTrack;

    rebuildHeaders();
    rebuildThumbnails();
    rebuildBars();
    updateCanvasSizes();

    setPlayhead (regionStart);   // antes do notify: o Main preserva esta posição
    scrollToSec (regionStart);
    scrollToTrack (firstTrack);

    timelineCanvas.repaint();
    rulerCanvas.repaint();
    notifyProjectChanged();

    if (createdRegionNameOut != nullptr)
        *createdRegionNameOut = createRegion ? finalName : juce::String();

    return true;
}

//==============================================================================
inline void ArrangeView::setInputLevels (const std::vector<float>& levels)
{
    const int n = (int) session.trackDefs.size();

    if ((int) trackInputLevels.size() != n)
        trackInputLevels.assign ((size_t) n, 0.0f);

    for (int i = 0; i < n; ++i)
    {
        const float incoming = (i < (int) levels.size()) ? levels[(size_t) i] : 0.0f;
        float& current = trackInputLevels[(size_t) i];

        // peak hold instantâneo + decay suave para leitura; clamp anti-clipping separado no paint.
        current = juce::jmax (incoming, current * 0.88f);

        if (current < 0.001f)
            current = 0.0f;
    }

    headerCanvas.repaint();
}

//==============================================================================
inline void ArrangeView::paintLiveWaveform (juce::Graphics& g, int track, int cy, int th, int xStart, int pxPlayhead, double pps)
{
    juce::ignoreUnused (pps, pxPlayhead);

    if (liveRecorder == nullptr || th <= 4)
        return;

    const double sr = liveRecorder->livePeakSampleRate() > 0.0 ? liveRecorder->livePeakSampleRate() : 48000.0;
    const double entryDur = (double) DryRecorder::kLivePeakBlockSamples / sr;   // s por entrada
    const juce::int64 totalEntries = liveRecorder->livePeakCountForTrack (track);

    // O clipe cresce com o cursor: fim = playhead atual (ou o fim dos picos
    // já acumulados, o que estiver mais à frente — suaviza entre os ticks
    // de 100 ms que atualizam o playhead na tela principal). Congelado (take
    // parado), o fim é só o fim dos picos — não estica com o playhead.
    const double peaksEndSec = liveRecordStartSec + (double) totalEntries * entryDur;
    const double endSec = frozenLiveRecording ? peaksEndSec
                                              : juce::jmax (playheadSec, peaksEndSec);
    const int xEnd = (int) xForSec (endSec);

    if (xEnd <= xStart)
        return;

    const int w = timelineCanvas.getWidth();
    const int midY = cy + th / 2;

    g.saveState();
    g.reduceClipRegion (0, cy, w, th);

    // Fundo + borda do clipe em gravação (vermelho translúcido); congelado
    // (take temporário não salvo) em âmbar, p/ distinguir do clipe definitivo.
    const juce::Colour clipColour = frozenLiveRecording ? juce::Colour (0xffffc540)
                                                        : juce::Colour (0xffff4d4d);
    const juce::Rectangle<float> clipRect ((float) xStart, (float) cy + 1.0f,
                                           (float) (xEnd - xStart), (float) (th - 2));
    g.setColour (clipColour.withAlpha (0.16f));
    g.fillRoundedRectangle (clipRect, 3.0f);
    g.setColour (clipColour);
    g.drawRoundedRectangle (clipRect, 3.0f, 1.2f);

    if (totalEntries > 0)
    {
        // Snapshot só da janela visível (nunca o take inteiro).
        const int vx = timelineViewport.getViewPositionX();
        const int vx1 = vx + timelineViewport.getViewWidth();
        const double visStartSec = juce::jmax (liveRecordStartSec, secForX ((double) juce::jmax (vx, xStart)));
        const double visEndSec = juce::jmin (endSec, secForX ((double) juce::jmin (vx1, xEnd)));

        juce::int64 firstEntry = (juce::int64) juce::jmax (0.0, std::floor ((visStartSec - liveRecordStartSec) / entryDur));
        juce::int64 lastEntry = (juce::int64) std::ceil ((visEndSec - liveRecordStartSec) / entryDur);
        lastEntry = juce::jmin (lastEntry, totalEntries);

        if (liveRecorder->copyLivePeaks (track, firstEntry, lastEntry, liveScratchMin, liveScratchMax)
            && ! liveScratchMin.empty())
        {
            const int px0 = juce::jmax (xStart, vx);
            const int px1 = juce::jmin (xEnd, vx1);
            const float half = (float) (th * 0.5 - 2.0f);   // amplitude: nunca invade vizinhas

            g.setColour (clipColour);

            for (int px = px0; px < px1; ++px)
            {
                const double secPx = secForX ((double) px);
                const double secPxNext = secForX ((double) (px + 1));

                juce::int64 e0 = (juce::int64) std::floor ((secPx - liveRecordStartSec) / entryDur);
                juce::int64 e1 = (juce::int64) std::ceil ((secPxNext - liveRecordStartSec) / entryDur);
                e0 = juce::jlimit (firstEntry, lastEntry, e0);
                e1 = juce::jlimit (e0, lastEntry, juce::jmax (e1, e0 + 1));

                float mn = 0.0f, mx = 0.0f;
                bool any = false;

                for (juce::int64 e = e0; e < e1; ++e)
                {
                    const size_t idx = (size_t) (e - firstEntry);

                    if (idx >= liveScratchMin.size())
                        break;

                    mn = any ? juce::jmin (mn, liveScratchMin[idx]) : liveScratchMin[idx];
                    mx = any ? juce::jmax (mx, liveScratchMax[idx]) : liveScratchMax[idx];
                    any = true;
                }

                if (! any)
                    continue;

                mn = juce::jlimit (-1.0f, 1.0f, mn);
                mx = juce::jlimit (-1.0f, 1.0f, mx);

                if (mn == 0.0f && mx == 0.0f)
                    continue;

                const float top = (float) midY + mn * half;     // mn <= 0: para cima
                const float bottom = (float) midY + mx * half;  // mx >= 0: para baixo
                g.drawVerticalLine (px, juce::jmin (top, bottom), juce::jmax (top, bottom));
            }
        }
    }

    g.restoreState();
}

inline void ArrangeView::extendMetronome (int track, double totalSec)
{
    // metrônomo em todo o projeto; ajusta lengthSec + regenera WAV conforme tempo (`onMetronomeLengthChange` -> Main::setMetronomeLength)
    //
    for (auto& c : data.clips)
        if (c.track == track) c.lengthSec = totalSec;

    rebuildBars(); updateCanvasSizes(); timelineCanvas.repaint();
    if (onMetronomeLengthChange) onMetronomeLengthChange (totalSec);   // regenera WAV conforme tempo; metrônomo em todo projeto
}

inline void ArrangeView::setGridSnap (bool v)
{
    gridSnap = v;
    timelineCanvas.repaint();
    rulerCanvas.repaint();
}

// Snap ao marcador do grid mais próximo (linhas de compasso + batidas); off = livre.
inline void ArrangeView::setGridSubdivisions (int sub)
{
    gridSubdivisions = juce::jmax (1, sub);
    timelineCanvas.repaint();
    rulerCanvas.repaint();
}

inline double ArrangeView::snapSec (double sec) const
{
    if (! gridSnap)
        return sec;

    sec = juce::jmax (0.0, sec);

    // marcadores de compasso (`bars` ordenados): busca binária no vizinho mais próximo.
    double best = sec;
    double bestDist = std::numeric_limits<double>::max();
    bool found = false;

    if (! bars.empty())
    {
        auto it = std::lower_bound (bars.begin(), bars.end(), sec,
                                   [] (const BarMark& b, double t) { return b.time < t; });

        for (auto k : { it, it == bars.begin() ? it : it - 1 })
        {
            if (k == bars.end())
                continue;

            const double d = std::abs (k->time - sec);
            if (d < bestDist) { bestDist = d; best = k->time; found = true; }
        }
    }

    // batidas dentro do compasso (resolução de grid)
    {
        const double bpm = juce::jmax (1.0, data.bpmAt (sec));
        const int denominator = juce::jmax (1, data.denominatorAt (sec));
        const double eventBeatDur = (60.0 / bpm) * (4.0 / (double) denominator);
        const double sub = (double) juce::jmax (1, gridSubdivisions);
        const double gridStep = eventBeatDur / sub;   // snap dentro das subdivisões
        const double snapped = std::round (sec / gridStep) * gridStep;
        const double d = std::abs (snapped - sec);
        if (d < bestDist) { bestDist = d; best = snapped; found = true; }
    }

    return found ? juce::jmax (0.0, best) : sec;
}

inline void ArrangeView::setMetronomeOn (bool v)
{
    metronomeOn = v;
    timelineCanvas.repaint();
}

inline void ArrangeView::setMetronomeVolume (double volumeDb)
{
    metronomeVolume.setValue (juce::jlimit (-100.0, 12.0, volumeDb), juce::dontSendNotification);
    layoutTempoControls();
    headerCanvas.repaint();
}

// O knob fica na barra superior do Main; aqui só garantimos visibilidade se já reparentado.
inline void ArrangeView::layoutTempoControls()
{
    if (metronomeVolume.getParentComponent() != nullptr)
        metronomeVolume.setVisible (true);
}

inline void ArrangeView::setBpm (double bpm)
{
    data.bpm = juce::jlimit (1.0, 300.0, bpm);

    // Atualiza só o tempo-base (primeiro nó), preservando as mudanças de tempo seguintes.
    if (! data.tempoMap.empty())
        data.tempoMap.front().bpm = data.bpm;

    rebuildBars();
    updateCanvasSizes();
    updateRegionSidebarSnapshot();
    rulerCanvas.repaint();
    timelineCanvas.repaint();
}

inline void ArrangeView::setTempoMap (const std::vector<Project::TempoPoint>& map)
{
    data.tempoMap = map;

    if (! data.tempoMap.empty())
        data.bpm = juce::jlimit (1.0, 300.0, data.tempoMap.front().bpm);

    rebuildBars();
    updateCanvasSizes();
    updateRegionSidebarSnapshot();
    rulerCanvas.repaint();
    timelineCanvas.repaint();
}

inline int ArrangeView::tempoNodeCountInRange (double startSec, double endSec) const
{
    if (endSec < startSec)
        std::swap (startSec, endSec);

    const double eps = 1.0e-6;
    int count = 0;

    for (const auto& p : data.tempoMap)
        if (p.timeSec >= startSec - eps && p.timeSec <= endSec + eps)
            ++count;

    return count;
}

inline void ArrangeView::notifyTempoSelectionChanged()
{
    if (! onTempoSelectionStatus)
        return;

    if (hasTempoSelection)
    {
        const int count = tempoNodeCountInRange (tempoSelStartSec, tempoSelEndSec);
        onTempoSelectionStatus (juce::String::fromUTF8 ("Trecho ")
                                + formatTimeSec (tempoSelStartSec) + juce::String::fromUTF8 ("–")
                                + formatTimeSec (tempoSelEndSec) + juce::String::fromUTF8 (" · ")
                                + juce::String (count)
                                + (count == 1 ? juce::String::fromUTF8 (" nó")
                                              : juce::String::fromUTF8 (" nós"))
                                + juce::String::fromUTF8 (" · botão direito para ×2/÷2/fator"));
    }
    else if (tempoMarkInSec >= 0.0)
    {
        onTempoSelectionStatus (juce::String::fromUTF8 ("In marcado em ")
                                + formatTimeSec (tempoMarkInSec)
                                + juce::String::fromUTF8 (" — clique no nó final (ou Shift+clique)."));
    }
    else
    {
        onTempoSelectionStatus (juce::String::fromUTF8 ("Seleção de tempo limpa."));
    }
}

inline void ArrangeView::clearTempoSelection()
{
    if (! hasTempoSelection && tempoMarkInSec < 0.0 && ! tempoSelecting)
        return;

    hasTempoSelection = false;
    tempoSelecting = false;
    tempoMarkInSec = -1.0;
    tempoSelStartSec = tempoSelEndSec = tempoSelAnchorSec = 0.0;

    timelineCanvas.repaint();
    notifyTempoSelectionChanged();
}

inline void ArrangeView::setTempoSelection (double startSec, double endSec)
{
    const double a = juce::jmax (0.0, juce::jmin (startSec, endSec));
    const double b = juce::jmax (0.0, juce::jmax (startSec, endSec));

    if (b - a < 0.001)
    {
        clearTempoSelection();
        return;
    }

    hasTempoSelection = true;
    tempoSelecting = false;
    tempoMarkInSec = -1.0;
    tempoSelStartSec = a;
    tempoSelEndSec = b;

    timelineCanvas.repaint();
    notifyTempoSelectionChanged();
}

inline int ArrangeView::tempoNodeAtX (int x) const
{
    int best = -1;
    double bestDist = 10.5;

    for (int i = 0; i < (int) data.tempoMap.size(); ++i)
    {
        const double px = xForSec (data.tempoMap[(size_t) i].timeSec);
        const double dist = std::abs (px - (double) x);

        if (dist <= bestDist)
        {
            bestDist = dist;
            best = i;
        }
    }

    return best;
}

inline void ArrangeView::beginTempoSelectionDrag (int x)
{
    tempoSelecting = true;
    hasTempoSelection = false;
    tempoMarkInSec = -1.0;
    tempoSelAnchorSec = juce::jmax (0.0, snapSec (secForX ((double) x)));
    tempoSelStartSec = tempoSelEndSec = tempoSelAnchorSec;

    timelineCanvas.repaint();
}

inline void ArrangeView::updateTempoSelectionDrag (int x)
{
    if (! tempoSelecting)
        return;

    const double t = juce::jmax (0.0, snapSec (secForX ((double) x)));
    tempoSelStartSec = juce::jmin (tempoSelAnchorSec, t);
    tempoSelEndSec = juce::jmax (tempoSelAnchorSec, t);

    timelineCanvas.repaint();
}

inline void ArrangeView::completeTempoSelectionAtNode (int nodeIndex)
{
    if (nodeIndex < 0 || nodeIndex >= (int) data.tempoMap.size())
        return;

    const double t = data.tempoMap[(size_t) nodeIndex].timeSec;

    if (tempoMarkInSec < 0.0)
    {
        tempoMarkInSec = t;
        hasTempoSelection = false;
        timelineCanvas.repaint();
        notifyTempoSelectionChanged();
        return;
    }

    setTempoSelection (tempoMarkInSec, t);
}

inline void ArrangeView::showTempoSelectionMenu (const juce::MouseEvent& e)
{
    const double a = tempoSelStartSec;
    const double b = tempoSelEndSec;
    const int count = tempoNodeCountInRange (a, b);
    const juce::String nodes = juce::String (count)
                             + (count == 1 ? juce::String::fromUTF8 (" nó")
                                           : juce::String::fromUTF8 (" nós"));

    juce::PopupMenu m;
    m.addItem (1, juce::String::fromUTF8 ("Editar BPM do trecho..."));
    m.addItem (2, juce::String::fromUTF8 ("Aplicar ×2 no trecho (") + nodes + ")");
    m.addItem (3, juce::String::fromUTF8 ("Aplicar ÷2 no trecho (") + nodes + ")");
    m.addSeparator();
    m.addItem (4, juce::String::fromUTF8 ("Limpar seleção"));
    m.addItem (5, juce::String::fromUTF8 ("Mudança de tempo neste ponto..."));

    const double clickedSec = juce::jmax (0.0, secForX ((double) e.position.x));
    juce::Component::SafePointer<ArrangeView> safeThis (this);

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (e.eventComponent),
        [safeThis, a, b, clickedSec] (int result)
        {
            if (auto* av = safeThis.getComponent())
            {
                if (result == 1)
                {
                    if (av->onTempoRangeEdit)
                        av->onTempoRangeEdit (a, b);
                }
                else if (result == 2)
                {
                    if (av->onTempoRangeScale)
                        av->onTempoRangeScale (a, b, 2.0);
                }
                else if (result == 3)
                {
                    if (av->onTempoRangeScale)
                        av->onTempoRangeScale (a, b, 0.5);
                }
                else if (result == 4)
                {
                    av->clearTempoSelection();
                }
                else if (result == 5)
                {
                    if (av->onTempoPointRequest)
                        av->onTempoPointRequest (clickedSec);
                }
            }
        });
}

//==============================================================================
inline int ArrangeView::hitTestClip (double x, double y) const
{
    // retorna o índice do último clipe sob o ponto (topo visual ganha)
    int best = -1;

    for (size_t i = 0; i < data.clips.size(); ++i)
    {
        auto& c = data.clips[i];

        if (c.track < 0 || c.track >= (int) session.trackDefs.size())
            continue;

        const int cy = trackY (c.track);
        const int th = trackHeight ((size_t) c.track);
        const double cx = xForSec (c.positionSec);
        const double cw = juce::jmax (2.0, c.lengthSec * pixelsPerSecond);

        if (x >= cx && x <= cx + cw && y >= cy + 2 && y <= cy + th - 2)
            best = (int) i;
    }

    return best;
}

// Divide um clipe no tempo `t` (mantém fades/gain/pan; ajusta offset/length). false se fora.
// Detecta borda de clipe. 1=esquerda(trim início),2=direita(trim fim),3=fade-in canto sup-esq,4=fade-out canto sup-dir.
inline int ArrangeView::clipEdgeAt (double x, double y) const
{
    const int clipIdx = hitTestClip (x, y);
    if (clipIdx < 0) return 0;

    const auto& c = data.clips[(size_t) clipIdx];
    if (c.isClick || c.isMidi) return 0;

    const int cy = trackY (c.track);
    const double cx = xForSec (c.positionSec);
    const double cw = juce::jmax (2.0, c.lengthSec * pixelsPerSecond);

    const bool topArea = (y - (cy + 2)) <= kFadeCornerMargin;
    const bool nearLeft = std::abs (x - cx) <= kClipEdgeMargin;
    const bool nearRight = std::abs (x - (cx + cw)) <= kClipEdgeMargin;

    if (topArea && nearLeft)  return 3;   // canto superior esquerdo: FADE-IN
    if (topArea && nearRight) return 4;   // canto superior direito: FADE-OUT
    if (nearLeft)  return 1;              // lateral esquerda: trim início
    if (nearRight) return 2;              // lateral direita: trim fim

    return 0;
}

inline bool ArrangeView::splitClipAt (int index, double t)
{
    if (index < 0 || index >= (int) data.clips.size())
        return false;

    auto& c = data.clips[(size_t) index];
    const double pos = c.positionSec;
    const double end = pos + c.lengthSec;
    const double eps = 1.0e-6;

    if (t <= pos + eps || t >= end - eps)
        return false;

    if (c.isMidi)
    {
        // MIDI: divide na posição; não há offset de amostra.
        Project::Clip b = c;
        c.lengthSec = t - pos;
        b.positionSec = t;
        b.lengthSec = end - t;
        data.clips.insert (data.clips.begin() + index + 1, b);
    }
    else
    {
        const double rate = (c.playRate == 0.0) ? 1.0 : c.playRate;
        const double cutInSource = (t - pos) * rate;   // onde cortar dentro do arquivo

        Project::Clip b = c;
        c.lengthSec = t - pos;
        b.positionSec = t;
        b.lengthSec = end - t;
        b.offsetSec = 0.0;
        b.playRate = 1.0;

        // Fades não atravessam o corte: o 1º mantém fade-in, o 2º mantém fade-out.
        c.fadeInSec  = juce::jmin (c.fadeInSec,  c.lengthSec);
        c.fadeOutSec = 0.0;
        b.fadeInSec  = 0.0;
        b.fadeOutSec = juce::jmin (b.fadeOutSec, b.lengthSec);

        // Original também vira arquivo próprio trimado (não só offset em clipe).
        const juce::File srcFile = c.file.isNotEmpty() ? juce::File (c.file) : juce::File (c.sourceFile);
        const double srcStart = c.offsetSec;                 // início original dentro do arquivo

        // comprimento original do trecho no arquivo (antes de cortar):
        const double origClipLen = (end - pos) * rate;       // `end` calculado antes de ajustar
        const double seg1Len = cutInSource;                  // arquivo 1: [srcStart, srcStart+cut)
        const double seg2Len = juce::jmax (0.0, origClipLen - cutInSource);   // arquivo 2: resto

        juce::File f1, f2;
        bool splitFiles = false;

        if (srcFile.existsAsFile() && ! srcFile.hasFileExtension ("midi") && ! srcFile.hasFileExtension ("mid"))
        {
            const juce::File parent = srcFile.getParentDirectory();
            const juce::String stem = srcFile.getFileNameWithoutExtension();

            f1 = parent.getChildFile (stem + "_part1.wav");
            f2 = parent.getChildFile (stem + "_part2.wav");

            // nomes únicos
            int n = 2;
            while (f1.existsAsFile()) f1 = parent.getChildFile (stem + "_part1_" + juce::String (n++) + ".wav");
            n = 2;
            while (f2.existsAsFile()) f2 = parent.getChildFile (stem + "_part2_" + juce::String (n++) + ".wav");

            const bool ok1 = writeWavSegment (srcFile, f1, srcStart, seg1Len);
            const bool ok2 = writeWavSegment (srcFile, f2, srcStart + cutInSource, seg2Len);
            splitFiles = ok1 && ok2;

            // Não deixa parte órfã se um dos lados falhar.
            if (! ok1 && f1.existsAsFile()) f1.deleteFile();
            if (! ok2 && f2.existsAsFile()) f2.deleteFile();
        }

        // nomes de arquivo separados por parte
        if (splitFiles)
        {
            // segundo pedaço aponta para arquivo próprio
            b.file = f2.getFullPathName();
            b.sourceFile = f2.getFullPathName();
            b.name = b.name + " (2)";
        }
        else
        {
            // fallback: mesmo arquivo + offset (se não deu para gravar os pedaços)
            b.offsetSec = srcStart + cutInSource;
        }

        // primeiro pedaço aponta para arquivo próprio (se gravado)
        if (splitFiles)
        {
            c.file = f1.getFullPathName();
            c.sourceFile = f1.getFullPathName();
            c.offsetSec = 0.0;
            c.playRate = 1.0;
            // `c.name` mantém + possivelmente " (1)"
        }

        data.clips.insert (data.clips.begin() + index + 1, b);
    }

    // A inserção em index+1 desloca a seleção de clipes em/after dela
    if (selectedClip >= index + 1)
        selectedClip += 1;

    {
        std::set<int> sel;
        for (int ci : selectedClips)
            sel.insert (ci >= index + 1 ? ci + 1 : ci);
        selectedClips = std::move (sel);
    }

    return true;
}

inline bool ArrangeView::writeWavSegment (const juce::File& src, const juce::File& dst, double startSec, double lengthSec)
{
    if (lengthSec <= 0.0)
        return false;

    auto* reader = formatManager.createReaderFor (src);

    if (reader == nullptr)
        return false;

    const double sr = reader->sampleRate;
    const int numCh = (int) reader->numChannels;

    const juce::int64 startSample = (juce::int64) juce::roundToInt (startSec * sr);
    const juce::int64 numSamples  = (juce::int64) juce::roundToInt (lengthSec * sr);
    const juce::int64 avail = reader->lengthInSamples - startSample;
    const juce::int64 toRead = juce::jmax ((juce::int64) 0, juce::jmin (numSamples, avail));

    juce::WavAudioFormat wav;
    auto* outStream = new juce::FileOutputStream (dst);
    auto* out = wav.createWriterFor (outStream, sr, (unsigned int) juce::jmax (1, numCh), 24, {}, 0);

    if (out == nullptr)
    {
        delete outStream;
        delete reader;
        dst.deleteFile();
        return false;
    }

    juce::AudioBuffer<float> buf (juce::jmax (1, numCh), (int) toRead);
    buf.clear();

    if (toRead > 0)
        reader->read (buf.getArrayOfWritePointers(), numCh, startSample, (int) toRead);

    out->writeFromAudioSampleBuffer (buf, 0, (int) toRead);
    delete out;   // fecha stream
    delete reader;

    if (toRead <= 0)   // nada lido: não deixa WAV vazio
    {
        dst.deleteFile();
        return false;
    }

    return true;
}

// Tecla C: corta as tracks selecionadas no playhead. Várias tracks selecionadas -> mesma posição.
inline void ArrangeView::splitSelectedAtPlayhead()
{
    const double t = juce::jmax (0.0, playheadSec);

    // Determina as tracks-alvo.
    std::vector<int> tracks;

    if (! selectedTracks.empty())
    {
        tracks.assign (selectedTracks.begin(), selectedTracks.end());
    }
    else
    {
        int tr = selectedTrack;

        if (selectedClip >= 0 && selectedClip < (int) data.clips.size())
            tr = data.clips[(size_t) selectedClip].track;

        tracks.push_back (tr);
    }

    bool changed = false;

    // Só registra desfazer se alguma track realmente será dividida.
    bool willChange = false;
    for (const auto& c : data.clips)
    {
        if (c.isClick) continue;

        bool trackSel = false;
        for (int ti : tracks) if (ti == c.track) { trackSel = true; break; }
        if (! trackSel) continue;

        if (t > c.positionSec + 1.0e-6 && t < c.positionSec + c.lengthSec - 1.0e-6)
        {
            willChange = true;
            break;
        }
    }

    if (! willChange)
        return;

    if (onBeforeEdit) onBeforeEdit();   // undo

    // Itera de trás para frente pois `splitClipAt` insere elementos.
    for (int k = (int) data.clips.size(); --k >= 0;)
    {
        const auto& c = data.clips[(size_t) k];

        if (c.isClick) continue;

        bool trackSel = false;
        for (int ti : tracks) if (ti == c.track) { trackSel = true; break; }
        if (! trackSel) continue;

        if (splitClipAt (k, t))
            changed = true;
    }

    if (! changed)
        return;

    rebuildBars();
    updateCanvasSizes();
    timelineCanvas.repaint();
    rulerCanvas.repaint();
    notifyProjectChanged();
}

inline void ArrangeView::moveClip (int index, double newPositionSec, int targetTrack)
{
    if (index < 0 || index >= (int) data.clips.size())
        return;

    data.clips[(size_t) index].positionSec = newPositionSec;

    // arrastar para outra track altera `clip.track`
    if (targetTrack >= 0 && targetTrack < (int) session.trackDefs.size())
        data.clips[(size_t) index].track = targetTrack;

    // Se foi movido PARA DENTRO de uma região, o arquivo vai para a subpasta da região.
    reorganizeClipFileForRegion (index);

    timelineCanvas.repaint();
    rulerCanvas.repaint();
    notifyProjectChanged();
}

// Move o arquivo de áudio para a subpasta da região (pasta nativa/projeto), se o clipe estiver dentro.
inline void ArrangeView::reorganizeClipFileForRegion (int index)
{
    if (index < 0 || index >= (int) data.clips.size()) return;

    auto& c = data.clips[(size_t) index];
    if (c.isClick || c.isMidi || c.missing || c.file.isEmpty()) return;

    juce::File src (c.file);
    if (! src.existsAsFile()) return;

    // pasta nativa do projeto: raiz onde está o `.mr18`; NÃO usa pasta da mídia/temp.
    juce::File root;
    if (data.projectDir.isNotEmpty()) root = juce::File (data.projectDir);

    if (root == juce::File() || ! root.isDirectory()) return;

    // região que contém o clipe
    juce::String regionName;

    for (auto& r : data.regions)
    {
        if (c.positionSec >= r.startSec - 1.0e-3 && c.positionSec < r.endSec)
        {
            regionName = r.name.isNotEmpty() ? r.name : ("Regiao " + juce::String ((int) (&r - &data.regions[0]) + 1));
            break;
        }
    }

    // sanitizar nome de pasta
    if (regionName.isNotEmpty())
        regionName = Project::Data::sanitizeFolderName (regionName);

    juce::File destDir = regionName.isNotEmpty() ? root.getChildFile (regionName) : root;

    // já está na pasta correta?
    if (src.getParentDirectory() == destDir) return;

    destDir.createDirectory();

    juce::File dest = destDir.getChildFile (src.getFileName());

    // nome único se já existe
    if (dest.existsAsFile() && dest != src)
    {
        const juce::String stem = src.getFileNameWithoutExtension();
        const juce::String ext  = src.getFileExtension();
        int n = 2;
        while (true)
        {
            dest = destDir.getChildFile (stem + "_" + juce::String (n) + ext);
            if (! dest.existsAsFile()) break;
            ++n; if (n > 9999) break;
        }
    }

    if (dest == src) return;

    if (src.moveFileTo (dest))   // MOVER (não copiar); mantém conteúdo
    {
        c.file = dest.getFullPathName();
        c.sourceFile = dest.getFullPathName();
    }
}

inline void ArrangeView::deleteClip (int index)
{
    if (index < 0 || index >= (int) data.clips.size())
        return;

    if (onBeforeEdit) onBeforeEdit();   // undo
    data.clips.erase (data.clips.begin() + index);
    selectedClip = -1;
    draggingClip = -1;

    {
        std::set<int> sel;
        for (int ci : selectedClips)
        {
            if (ci == index) continue;
            sel.insert (ci > index ? ci - 1 : ci);
        }
        selectedClips = std::move (sel);
    }
    timelineCanvas.repaint();
    notifyProjectChanged();
}

inline void ArrangeView::showClipContextMenu (int clipIdx, const juce::MouseEvent& e)
{
    const bool shift = e.mods.isShiftDown();

    const bool missing = clipIdx >= 0 && clipIdx < (int) data.clips.size()
                         && data.clips[(size_t) clipIdx].missing;

    juce::PopupMenu m;
    m.addItem (1, shift ? TRANS ("Apagar selecionados") : TRANS ("Apagar"));
    m.addItem (2, TRANS ("Duplicar"));
    m.addSeparator();
    m.addItem (3, TRANS ("Mostrar na pasta"));   // abre o Finder na pasta do arquivo
    m.addItem (5, TRANS ("Normalizar (pico)..."));   // ajusta o ganho ao pico alvo

    if (missing)
        m.addItem (4, TRANS ("Localizar mídia..."));   // religa este clipe

    m.showMenuAsync (juce::PopupMenu::Options(),
                     [this, clipIdx, shift] (int result)
                     {
                         if (result == 4)
                         {
                             relinkClipFromDialog (clipIdx);
                             return;
                         }

                         if (result == 5)
                         {
                             if (clipIdx < 0 || clipIdx >= (int) data.clips.size())
                                 return;

                             auto* aw = new juce::AlertWindow (TRANS ("Normalizar clipe"),
                                                               TRANS ("Ajusta o ganho do clipe para o pico alvo."),
                                                               juce::AlertWindow::QuestionIcon);
                             aw->addTextEditor ("target", "-0.1", TRANS ("Pico alvo (dBFS)"));
                             aw->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
                             aw->addButton (TRANS ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));

                             juce::Component::SafePointer<ArrangeView> safe (this);
                             aw->enterModalState (true,
                                 juce::ModalCallbackFunction::create ([safe, aw, clipIdx] (int res)
                                 {
                                     if (res == 1 && safe != nullptr)
                                         safe->normalizeClipPeak (clipIdx,
                                                                  aw->getTextEditorContents ("target").getDoubleValue());

                                     delete aw;
                                 }),
                                 false);
                             return;
                         }

                         if (result == 1)
                         {
                             if (shift)
                             {
                                 selectedClip = clipIdx;   // inclui este + tracks multi-selecionadas
                                 deleteSelected();         // apaga TODA a seleção quando Shift está pressionado
                             }
                             else
                             {
                                 deleteClip (clipIdx);
                             }
                         }
                         else if (result == 2)
                         {
                             selectedClip = clipIdx;
                             duplicateSelected();
                         }
                         else if (result == 3)
                         {
                             if (clipIdx >= 0 && clipIdx < (int) data.clips.size())
                             {
                                 const auto& c = data.clips[(size_t) clipIdx];

                                 juce::File f (c.file.isNotEmpty() ? c.file : c.sourceFile);

                                 if (! f.existsAsFile() && c.sourceFile.isNotEmpty())
                                     f = juce::File (c.sourceFile);

                                 if (f.existsAsFile())
                                     f.revealToUser();   // Finder na pasta do arquivo
                                 else if (f != juce::File())
                                     f.getParentDirectory().revealToUser();
                             }
                         }
                     });
}

// Normaliza o pico do clipe para `targetDb` (padrão -0,1 dBFS) ajustando o
// ganho do clipe. A leitura do arquivo roda fora da UI thread.
inline void ArrangeView::normalizeClipPeak (int clipIdx, double targetDb)
{
    if (clipIdx < 0 || clipIdx >= (int) data.clips.size())
        return;

    const Project::Clip clip = data.clips[(size_t) clipIdx];

    if (clip.isClick || clip.isMidi)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::InfoIcon,
                                                TRANS ("Normalizar clipe"),
                                                TRANS ("Clipes de MIDI/clique não têm pico de áudio."));
        return;
    }

    juce::File f (clip.file.isNotEmpty() ? clip.file : clip.sourceFile);

    if (! f.existsAsFile() && clip.sourceFile.isNotEmpty())
        f = juce::File (clip.sourceFile);

    if (! f.existsAsFile())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::WarningIcon,
                                                TRANS ("Normalizar clipe"),
                                                TRANS ("Mídia do clipe não encontrada."));
        return;
    }

    juce::Component::SafePointer<ArrangeView> safe (this);

    juce::Thread::launch ([safe, f, clipIdx, targetDb]
    {
        double peak = 0.0;

        {
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
           #if JUCE_MAC
            fm.registerFormat (new juce::CoreAudioFormat(), true);
           #endif

            std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));

            if (reader != nullptr && reader->lengthInSamples > 0)
            {
                constexpr int block = 65536;
                const int numCh = (int) juce::jmax ((juce::uint32) 1, reader->numChannels);
                juce::AudioBuffer<float> buf (numCh, block);

                for (juce::int64 pos = 0; pos < reader->lengthInSamples; pos += block)
                {
                    const int n = (int) juce::jmin<juce::int64> (block, reader->lengthInSamples - pos);
                    reader->read (&buf, 0, n, pos, true, true);

                    for (int ch = 0; ch < numCh; ++ch)
                        peak = juce::jmax (peak, (double) buf.getMagnitude (ch, 0, n));
                }
            }
        }

        juce::MessageManager::callAsync ([safe, clipIdx, targetDb, peak]
        {
            if (safe == nullptr)
                return;

            if (clipIdx < 0 || clipIdx >= (int) safe->data.clips.size())
                return;

            if (peak <= 1.0e-9)
            {
                juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::WarningIcon,
                                                        TRANS ("Normalizar clipe"),
                                                        TRANS ("Clipe silencioso (pico zero)."));
                return;
            }

            const double target = juce::Decibels::decibelsToGain (targetDb);
            safe->data.clips[(size_t) clipIdx].gain = target / peak;
            safe->notifyProjectChanged();
            safe->repaint();
        });
    });
}

// Localizar mídia de um clipe ausente: mantém track/posição/fades; atualiza só o caminho.
inline void ArrangeView::relinkClipFromDialog (int clipIdx)
{
    if (clipIdx < 0 || clipIdx >= (int) data.clips.size())
        return;

    auto& c = data.clips[(size_t) clipIdx];
    juce::File start (c.sourceFile.isNotEmpty() ? c.sourceFile : c.file);

    chooser = std::make_unique<juce::FileChooser> (
        TRANS ("Localizar mídia do clipe"),
        start.isDirectory() ? start : start.getParentDirectory(),
        "*.wav;*.mp3;*.aif;*.aiff;*.flac;*.ogg;*.m4a");

    const int idx = clipIdx;

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, idx] (const juce::FileChooser& fc)
                          {
                              auto f = fc.getResult();

                              if (! f.existsAsFile() || idx < 0 || idx >= (int) data.clips.size())
                                  return;

                              auto& clip = data.clips[(size_t) idx];
                              clip.file = f.getFullPathName();
                              clip.sourceFile = f.getFullPathName();
                              clip.missing = false;
                              if (clip.name.isEmpty())
                                  clip.name = f.getFileName();

                              rebuildThumbnails();
                              rebuildBars();
                              timelineCanvas.repaint();
                              headerCanvas.repaint();

                              if (onProjectRelinked)
                                  onProjectRelinked();
                          });
}

inline void ArrangeView::duplicateSelected()
{
    if (selectedClip < 0 || selectedClip >= (int) data.clips.size())
        return;

    if (onBeforeEdit) onBeforeEdit();   // undo

    Project::Clip copy = data.clips[(size_t) selectedClip];
    copy.positionSec = copy.positionSec + copy.lengthSec;   // logo após o original
    copy.name = copy.name + " copy";

    data.clips.push_back (copy);
    selectedClip = (int) data.clips.size() - 1;

    timelineCanvas.repaint();
    notifyProjectChanged();
}

// Cmd+C: guarda os clipes selecionados, normalizados pelo início do bloco.
inline void ArrangeView::copySelectedClips()
{
    std::set<int> idx = selectedClips;
    if (selectedClip >= 0) idx.insert (selectedClip);

    clipClipboard.clear();

    if (idx.empty())
        return;

    double minPos = std::numeric_limits<double>::max();
    bool anyValid = false;

    for (int i : idx)
        if (i >= 0 && i < (int) data.clips.size())
        {
            minPos = juce::jmin (minPos, data.clips[(size_t) i].positionSec);
            anyValid = true;
        }

    if (! anyValid)
        return;

    for (int i : idx)
    {
        if (i < 0 || i >= (int) data.clips.size())
            continue;

        Project::Clip c = data.clips[(size_t) i];
        c.positionSec -= minPos;   // offset relativo ao bloco copiado
        clipClipboard.push_back (c);
    }
}

// Cmd+X: copia e apaga a seleção.
inline void ArrangeView::cutSelectedClips()
{
    copySelectedClips();
    deleteSelected();
}

// Cmd+V: cola na MESMA track, sempre à direita do playhead (respeitando offsets do bloco).
inline void ArrangeView::pasteClipsAtPlayhead()
{
    if (clipClipboard.empty())
        return;

    if (onBeforeEdit) onBeforeEdit();   // undo

    const double at = juce::jmax (0.0, playheadSec);
    std::set<int> pasted;
    bool addedTracks = false;

    // Subpasta de região para `pos`; vazio = raiz do projeto.
    auto regionFolderFor = [this] (double pos) -> juce::String
    {
        for (size_t i = 0; i < data.regions.size(); ++i)
        {
            const auto& r = data.regions[i];
            if (pos >= r.startSec - 1.0e-3 && pos < r.endSec)
            {
                juce::String n = r.name;
                if (n.trim().isEmpty()) n = "Regiao " + juce::String ((int) i + 1);
                return Project::Data::sanitizeFolderName (n);
            }
        }
        return {};
    };

    for (const auto& stored : clipClipboard)
    {
        Project::Clip c = stored;
        c.positionSec = at + juce::jmax (0.0, stored.positionSec);

        if (c.track < 0)
            continue;

        // Track de destino não existe: cria até o índice necessário (entrada OFF).
        while (c.track >= (int) session.trackDefs.size())
        {
            const int idx = (int) session.trackDefs.size();
            session.addTrackDef ("Faixa " + juce::String (idx + 1),
                                 juce::jlimit (0, kNumChannels - 1, idx % kNumChannels),
                                 juce::jlimit (0, kNumChannels - 1, idx % kNumChannels));
            session.trackDefs.back().inputChannel = Session::TrackDef::kInputOff;
            session.trackDefs.back().armed = false;

            if (data.tracks.size() < session.trackDefs.size())
            {
                Project::Track t;
                t.name = session.trackDefs.back().name;
                t.inputChannel = session.trackDefs.back().inputChannel;
                t.outputChannel = session.trackDefs.back().outputChannel;
                t.height = (double) kDefaultTrackH;
                data.tracks.push_back (t);
            }

            addedTracks = true;
        }

        // Mídia colada em outra região: COPIA o arquivo (não move o original).
        juce::File src (c.file);
        if (src.existsAsFile() && data.projectDir.isNotEmpty())
        {
            const juce::File root (data.projectDir);
            const juce::String folderName = regionFolderFor (c.positionSec);
            juce::File destDir = folderName.isNotEmpty() ? root.getChildFile (folderName) : root;

            if (root.isDirectory() && src.getParentDirectory() != destDir)
            {
                destDir.createDirectory();
                juce::File dest = destDir.getChildFile (src.getFileName());

                if (dest.existsAsFile())
                {
                    const juce::String stem = src.getFileNameWithoutExtension();
                    const juce::String ext = src.getFileExtension();
                    int n = 2;
                    while (dest.existsAsFile())
                    {
                        dest = destDir.getChildFile (stem + "_" + juce::String (n) + ext);
                        if (! dest.existsAsFile()) break;
                        ++n; if (n > 9999) break;
                    }
                }

                if (src.copyFileTo (dest))
                {
                    c.file = dest.getFullPathName();
                    c.sourceFile = dest.getFullPathName();
                    c.name = dest.getFileName();
                }
            }
        }

        data.clips.push_back (c);
        pasted.insert ((int) data.clips.size() - 1);
    }

    if (pasted.empty())
        return;

    selectedClips = pasted;
    selectedClip = *pasted.begin();

    if (addedTracks)
        rebuildHeaders();

    rebuildBars();
    updateCanvasSizes();
    timelineCanvas.repaint();
    rulerCanvas.repaint();
    notifyProjectChanged();
}

inline void ArrangeView::beginEditGesture()
{
    if (gestureUndoCaptured)
        return;

    gestureUndoCaptured = true;
    gestureChanged = true;

    if (onBeforeEdit)
        onBeforeEdit();   // snapshot ANTES da alteração (uma vez por gesto)
}

inline void ArrangeView::notifyProjectChanged()
{
    updateRegionSidebarSnapshot();

    if (onProjectChanged)
        onProjectChanged();
}

inline void ArrangeView::seekFromMouse (const juce::MouseEvent& e)
{
    const int y = (int) e.position.y;
    const int t = trackAtY (y);

    if (t >= 0)
        selectedTrack = t;

    const double secRaw = secForX (e.position.x);
    const double sec = snapSec (secRaw);   // GRID: snap a marcadores; off = livre
    playheadSec = juce::jmax (0.0, sec);   // livre em qualquer ponto; não limita ao total

    if (onSeek)
        onSeek (playheadSec);   // Player::seekSeconds sem upper-bound

    headerCanvas.repaint();
    timelineCanvas.repaint();
    rulerCanvas.repaint();
}

inline void ArrangeView::chooseRecordingFolder()
{
    chooser = std::make_unique<juce::FileChooser> (TRANS ("Escolha a pasta da gravação"), browseStartFolder);

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectDirectories,
                          [this] (const juce::FileChooser& fc)
                          {
                              auto f = fc.getResult();

                              if (f.isDirectory())
                                  loadTakeFolder (f);
                          });
}

inline void ArrangeView::loadTakeFolder (const juce::File& folder)
{
    for (size_t i = 0; i < session.trackDefs.size(); ++i)
    {
        auto& d = session.trackDefs[i];
        const juce::String fileName = d.takeFileName ((int) i);

        if (fileName.isEmpty())
            continue;

        auto f = folder.getChildFile (fileName);

        if (! f.existsAsFile())
        {
            // procura take somado no final: stem.wav, stem_2.wav, stem_3.wav...
            const juce::String stem = fileName.upToLastOccurrenceOf (".", false, false);

            juce::Array<juce::File> kids;
            folder.findChildFiles (kids, juce::File::findFiles, false, stem + "*.wav");

            int bestScore = -1;
            juce::File best;

            for (auto& k : kids)
            {
                int score = 1;
                const juce::String n = k.getFileNameWithoutExtension();

                if (n.startsWith (stem + "_"))
                {
                    const int num = n.substring (stem.length() + 1).getIntValue();
                    if (num > 0) score = num;
                }

                if (score >= bestScore) { bestScore = score; best = k; }
            }

            if (best.existsAsFile())
                f = best;
        }

        d.takeFile = f.existsAsFile() ? f : juce::File();
    }

    session.lastTakeFolder = folder;
    session.sendChangeMessage();

    if (onTakeLoaded)
        onTakeLoaded (folder);
}

//==============================================================================
inline void ArrangeView::rebuildThumbnails()
{
    thumbs.clear();

    for (auto& c : data.clips)
        if (! c.isClick && ! c.isMidi && ! c.missing && c.file.isNotEmpty())
            ensureThumb (c.file);

    for (auto& d : session.trackDefs)
        if (d.takeFile.existsAsFile())
            ensureThumb (d.takeFile.getFullPathName());
}

inline void ArrangeView::ensureThumb (const juce::String& path)
{
    if (path.isEmpty() || thumbs.find (path) != thumbs.end())
        return;

    auto f = juce::File (path);

    if (! f.existsAsFile())
        return;

    auto thumb = std::make_unique<juce::AudioThumbnail> (512, formatManager, thumbCache);
    thumb->setSource (new juce::FileInputSource (f));
    thumbs[path] = std::move (thumb);
}

inline juce::AudioThumbnail* ArrangeView::thumbFor (const juce::String& path)
{
    auto it = thumbs.find (path);
    return it == thumbs.end() ? nullptr : it->second.get();
}

//==============================================================================
// Passo (em compassos, potência de 2) para manter pelo menos `minPx` entre marcações.
inline int ArrangeView::barStepForSpacing (double atSec, double minPx) const
{
    const double bpm = juce::jmax (1.0, data.bpmAt (atSec));
    const int numerator = juce::jmax (1, data.numeratorAt (atSec));
    const int denominator = juce::jmax (1, data.denominatorAt (atSec));
    const double eventBeatDur = (60.0 / bpm) * (4.0 / (double) denominator);
    const double barPx = (double) numerator * eventBeatDur * pixelsPerSecond;

    if (barPx <= 0.0)
        return 1024;

    int step = 1;
    while (step < 1024 && (double) step * barPx < minPx)
        step *= 2;

    return step;
}

inline void ArrangeView::rebuildBars()
{
    bars.clear();

    // numeração de compassos INFINITA: estende conforme projeto cresce + folga; `totalSeconds`.
    // numeração de compassos INFINITA: estende conforme projeto cresce + folga.
    // `totalSeconds` garante no mínimo 3000 compassos numerados.
    const double end = totalSeconds() + 60.0;   // não corta em 15; `totalSeconds`+folga
    std::vector<Project::TempoPoint> map = data.tempoMap;

    if (map.empty())
        map.push_back ({ 0.0, data.bpm, data.numerator, data.denominator });

    int number = 1;

    for (size_t i = 0; i < map.size(); ++i)
    {
        const double segStart = map[i].timeSec;
        const double segEnd = (i + 1 < map.size()) ? map[i + 1].timeSec : end;
        const double bpm = juce::jmax (1.0, map[i].bpm);
        const int beats = juce::jmax (1, map[i].numerator);
        const int denominator = juce::jmax (1, map[i].denominator);
        const double eventBeatDur = (60.0 / bpm) * (4.0 / (double) denominator);
        const double barDur = (double) beats * eventBeatDur;

        if (segStart > end)
            break;

        for (double t = segStart; t < segEnd && t < end; t += barDur)
            bars.push_back ({ t, number++ });
    }
}
