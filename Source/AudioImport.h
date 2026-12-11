#pragma once

// Diálogo "Importar áudio..." (menu Exportação) + classificação do material:
//   - SingleMix:   um arquivo mixado (estéreo) -> só importar ou separar em
//                  faixas locais offline (neste Mac)
//   - Folder:      pasta com um WAV por instrumento -> mapear para faixas por nome
//   - MultipleFiles: vários arquivos soltos -> idem
//   - MultiChannel: um WAV com >2 canais -> dividir cada canal numa faixa
// BPM + fase + variações são analisados localmente (Beat This!; fallback
// TempoDetector) e confirmados/editáveis no diálogo. Nada é enviado para rede.

#include "Utf8Trans.h"
#include "TempoDetector.h"
#include "LocalStems.h"
#include "Project.h"
#include "RhythmPickerComponent.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <functional>
#include <memory>
#include <vector>

namespace AudioImport
{
    enum class Kind { SingleMix, Folder, MultipleFiles, MultiChannel };

    struct Source
    {
        Kind kind = Kind::SingleMix;
        juce::Array<juce::File> files;   // SingleMix/MultiChannel: 1 arquivo; Folder/Multiple: os stems
        juce::File folder;               // Kind::Folder
        int numChannels = 0;
        juce::String suggestedRegionName;
        juce::File analysisFile;         // arquivo usado para detectar o BPM
        bool hasAnalysisFile = false;
    };

    inline bool isReadableAudio (const juce::File& f)
    {
        if (! f.existsAsFile())
            return false;
        std::unique_ptr<juce::AudioFormatReader> reader (TempoDetector::sharedFormatManager().createReaderFor (f));
        return reader != nullptr;
    }

    inline double fileDuration (const juce::File& f)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (TempoDetector::sharedFormatManager().createReaderFor (f));
        if (reader == nullptr)
            return 0.0;
        const double sr = reader->sampleRate > 0.0 ? reader->sampleRate : 48000.0;
        return reader->lengthInSamples > 0 ? (double) reader->lengthInSamples / sr : 0.0;
    }

    inline int fileNumChannels (const juce::File& f)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (TempoDetector::sharedFormatManager().createReaderFor (f));
        return reader != nullptr ? (int) reader->numChannels : 0;
    }

    inline juce::Array<juce::File> collectAudioFiles (const juce::File& dir, bool recursive)
    {
        juce::Array<juce::File> all;
        dir.findChildFiles (all, juce::File::findFiles, recursive);

        std::vector<juce::File> kept;
        for (const auto& f : all)
            if (isReadableAudio (f))
                kept.push_back (f);

        std::sort (kept.begin(), kept.end(), [] (const juce::File& a, const juce::File& b)
        {
            return a.getFileName().compareIgnoreCase (b.getFileName()) < 0;
        });

        juce::Array<juce::File> out;
        for (const auto& f : kept)
            out.add (f);
        return out;
    }

    // Arquivo preferido para o BPM: caixa/bateria; senão o mais longo.
    inline juce::File pickAnalysisFile (const juce::Array<juce::File>& files)
    {
        static const char* keys[] = { "caixa", "snare", "bateria", "drums", "drum", "bumbo", "kick" };
        for (const char* key : keys)
            for (const auto& f : files)
                if (f.getFileName().containsIgnoreCase (key))
                    return f;

        juce::File best;
        double bestDur = -1.0;
        for (const auto& f : files)
        {
            const double d = fileDuration (f);
            if (d > bestDur) { bestDur = d; best = f; }
        }
        return best;
    }

    inline Source classify (const juce::Array<juce::File>& chosen)
    {
        Source result;

        juce::File singleDir;
        juce::Array<juce::File> looseFiles;
        for (const auto& f : chosen)
        {
            if (f.isDirectory() && singleDir == juce::File())
                singleDir = f;
            else if (isReadableAudio (f))
                looseFiles.add (f);
        }

        if (singleDir != juce::File())
        {
            auto files = collectAudioFiles (singleDir, false);
            if (files.isEmpty())
                files = collectAudioFiles (singleDir, true);

            result.kind = Kind::Folder;
            result.folder = singleDir;
            result.files = files;
            result.suggestedRegionName = singleDir.getFileName();
            result.analysisFile = pickAnalysisFile (files);
            result.hasAnalysisFile = result.analysisFile.existsAsFile();
            result.numChannels = files.isEmpty() ? 0 : fileNumChannels (files[0]);
            return result;
        }

        if (looseFiles.size() == 1)
        {
            const juce::File f = looseFiles[0];
            const int ch = fileNumChannels (f);
            result.files = looseFiles;
            result.numChannels = ch;
            result.suggestedRegionName = f.getFileNameWithoutExtension();
            result.analysisFile = f;
            result.hasAnalysisFile = true;
            result.kind = ch > 2 ? Kind::MultiChannel : Kind::SingleMix;
            return result;
        }

        result.kind = Kind::MultipleFiles;
        result.files = looseFiles;
        result.numChannels = looseFiles.isEmpty() ? 0 : fileNumChannels (looseFiles[0]);
        result.suggestedRegionName = looseFiles.isEmpty() ? juce::String()
                                                           : looseFiles[0].getFileNameWithoutExtension();
        result.analysisFile = pickAnalysisFile (looseFiles);
        result.hasAnalysisFile = result.analysisFile.existsAsFile();
        return result;
    }

    // "Bumbo_01.wav" -> "Bumbo"; "01 - Caixa.wav" -> "Caixa";
    // "Cidade - Bateria.wav" -> "Bateria"; "Over_06.wav" -> "Over".
    inline juce::String stemTrackNameFromFileName (const juce::String& fileName)
    {
        juce::String base = juce::File (fileName).getFileNameWithoutExtension().trim();

        // Remove numeração inicial: "01 - ", "03_ ", "7. "
        if (base.isNotEmpty() && base[0] >= '0' && base[0] <= '9')
        {
            int i = 0;
            while (i < base.length() && base[i] >= '0' && base[i] <= '9')
                ++i;
            int j = i;
            while (j < base.length() && (base[j] == ' ' || base[j] == '-' || base[j] == '_' || base[j] == '.'))
                ++j;
            if (j > i && j < base.length())
                base = base.substring (j).trim();
        }

        // Remove sufixos de canal repetidamente: "_01", "-02", " 03", " (4)".
        for (;;)
        {
            juce::String t = base.trimEnd();
            if (t.endsWithChar (')'))
            {
                const int open = t.lastIndexOfChar ('(');
                if (open > 0 && t.substring (open + 1, t.length() - 1).trim().containsOnly ("0123456789"))
                    t = t.substring (0, open).trimEnd();
            }
            int end = t.length();
            while (end > 0 && t[end - 1] >= '0' && t[end - 1] <= '9')
                --end;
            if (end < t.length() && end > 0)
            {
                const auto sep = t[end - 1];
                if (sep == '_' || sep == '-' || sep == ' ' || sep == '.')
                    t = t.substring (0, end - 1).trimEnd();
            }
            if (t == base)
                break;
            base = t;
            if (base.isEmpty())
                break;
        }

        const juce::String lower = base.toLowerCase();
        struct KeyMap { const char* key; const char* name; };
        static const KeyMap maps[] = {
            { "caixa", "Caixa" }, { "snare", "Caixa" },
            { "bumbo", "Bumbo" }, { "kick", "Bumbo" },
            { "bateria", "Bateria" }, { "drums", "Bateria" }, { "drum", "Bateria" },
            { "baixo", "Baixo" }, { "contrabaixo", "Baixo" }, { "bass", "Baixo" },
            { "guitarra", "Guitarra" }, { "guitar", "Guitarra" },
            { "vocal", "Voz" }, { "voz", "Voz" }, { "vozes", "Voz" }, { "voice", "Voz" }, { "vocals", "Voz" },
            { "piano", "Piano" }, { "teclado", "Piano" }, { "keyboard", "Piano" }, { "keys", "Piano" },
            { "percuss", "Percussão" }, { "cordas", "Cordas" }, { "strings", "Cordas" },
            { "outros", "Outros" }, { "other", "Outros" }, { "instrumental", "Outros" }, { "instrum", "Outros" },
        };
        for (const auto& m : maps)
            if (lower.contains (m.key))
                return juce::String::fromUTF8 (m.name);

        juce::String out = base.substring (0, 25).trim();
        return out.isEmpty() ? juce::String ("Faixa") : out;
    }

    inline juce::String sanitizeFileComponent (juce::String s)
    {
        juce::String out;
        for (int i = 0; i < s.length(); ++i)
        {
            const juce::juce_wchar c = s[i];
            const juce::juce_wchar replacement = (c == '/' || c == '\\' || c == ':' || c < 32)
                                                     ? (juce::juce_wchar) '_'
                                                     : c;
            out += replacement;   // juce_wchar direto (ternário viraria int e anexaria o número!)
        }
        out = out.trim();
        if (out == "." || out == "..")
            out = "_" + out;
        return out.isEmpty() ? juce::String ("Canal") : out;
    }

    // Divide um WAV multicanal em WAVs mono (um por canal) dentro de destDir.
    inline bool splitMultiChannel (const juce::File& src, const juce::File& destDir,
                                   const juce::StringArray& channelNames,
                                   juce::Array<juce::File>& outFiles)
    {
        outFiles.clear();
        destDir.createDirectory();

        std::unique_ptr<juce::AudioFormatReader> reader (TempoDetector::sharedFormatManager().createReaderFor (src));
        if (reader == nullptr || reader->numChannels < 1)
            return false;

        const int numCh = (int) reader->numChannels;
        const double sr = reader->sampleRate > 0.0 ? reader->sampleRate : 48000.0;

        juce::WavAudioFormat wavFormat;
        std::vector<std::unique_ptr<juce::AudioFormatWriter>> writers;

        for (int ch = 0; ch < numCh; ++ch)
        {
            juce::String name = ch < channelNames.size() ? channelNames[ch].trim()
                                                         : juce::String ("Canal " + juce::String (ch + 1).paddedLeft ('0', 2));
            if (name.isEmpty())
                name = "Canal " + juce::String (ch + 1).paddedLeft ('0', 2);

            juce::File dest = destDir.getChildFile (sanitizeFileComponent (name) + ".wav");
            int suffix = 2;
            while (dest.existsAsFile())
                dest = destDir.getChildFile (sanitizeFileComponent (name) + "_" + juce::String (suffix++) + ".wav");

            std::unique_ptr<juce::OutputStream> stream (dest.createOutputStream());
            if (stream == nullptr)
                return false;

            std::unique_ptr<juce::AudioFormatWriter> writer (
                wavFormat.createWriterFor (stream.release(), sr, 1, 16, juce::StringPairArray(), 0));
            if (writer == nullptr)
                return false;

            writers.push_back (std::move (writer));
            outFiles.add (dest);
        }

        juce::AudioBuffer<float> all (numCh, 8192);
        juce::AudioBuffer<float> mono (1, 8192);
        juce::int64 pos = 0;

        while (pos < reader->lengthInSamples)
        {
            const int n = (int) std::min<juce::int64> (8192, reader->lengthInSamples - pos);
            reader->read (&all, 0, n, pos, true, true);

            for (int ch = 0; ch < numCh; ++ch)
            {
                for (int i = 0; i < n; ++i)
                    mono.setSample (0, i, all.getSample (ch, i));
                writers[(size_t) ch]->writeFromAudioSampleBuffer (mono, 0, n);
            }

            pos += n;
        }

        writers.clear();
        return outFiles.size() > 0;
    }
} // namespace AudioImport

//==============================================================================
// Diálogo de importação: modo, destino, nomes das faixas, região, BPM, tempo.
struct AudioImportChoice
{
    bool accepted = false;
    bool splitStems = false;
    int destTrack = -1;                    // só importar; -1 = faixa nova
    juce::StringArray stemNames;           // alinhado aos arquivos/canais (modo stems local)
    juce::String regionName;               // vazio = "Região N"
    double bpm = 0.0;
    int numerator = 4;                     // ritmo; padrão 4/4
    int denominator = 4;                   // numerador + denominador 1..32
    bool createRegion = true;
    bool withBars = true;                  // 2 compassos antes/depois
    bool withTempoNode = true;
    bool followTempoVariations = false;    // Beat This!: nós nos downbeats vs nó fixo
    bool singleAverageBpm = false;          // um único nó com o BPM médio do trecho
    double averageBpm = 0.0;                // BPM médio (se fosse um só) após o escala do diálogo
    double firstDownbeatSec = -1.0;       // início da música dentro do arquivo
    // Per-bar BPM at source downbeats (timeSec in the original file, before trim).
    // Scaled together when BPM is edited or ÷2/×2 is used.
    std::vector<Project::TempoPoint> tempoVariations;
    double trimSec = 0.0;                  // início da música dentro do arquivo
};

struct AudioImportTrackChoice
{
    int index = -1;
    juce::String name;
};

class AudioImportHelpComponent;   // guia completo, definido no fim do arquivo

class AudioImportDialog : public juce::Component
{
public:
    AudioImportDialog (const AudioImport::Source& sourceIn,
                       const std::vector<AudioImportTrackChoice>& trackChoices,
                       int defaultDestTrack,
                       double detectedBpmIn,
                       int numeratorIn = 4,
                       int denominatorIn = 4)
        : source (sourceIn), detectedBpm (detectedBpmIn)
    {
        setOpaque (true);
        rhythmPicker.setRhythm (numeratorIn, denominatorIn);

        titleLabel.setFont (juce::Font (15.0f, juce::Font::bold));
        titleLabel.setColour (juce::Label::textColourId, juce::Colours::white);
        titleLabel.setText (juce::String::fromUTF8 ("Importar áudio"), juce::dontSendNotification);
        addAndMakeVisible (titleLabel);

        juce::String info;
        switch (source.kind)
        {
            case AudioImport::Kind::SingleMix:
                info = source.files[0].getFileName() + "  (" + juce::String (source.numChannels) + " ch)";
                break;
            case AudioImport::Kind::Folder:
                info = juce::String::fromUTF8 ("Pasta com ") + juce::String (source.files.size())
                     + juce::String::fromUTF8 (" arquivo(s): ") + source.folder.getFileName();
                break;
            case AudioImport::Kind::MultipleFiles:
                info = juce::String::fromUTF8 ("Múltiplos arquivos (") + juce::String (source.files.size()) + ")";
                break;
            case AudioImport::Kind::MultiChannel:
                info = source.files[0].getFileName() + juce::String::fromUTF8 ("  (") + juce::String (source.numChannels)
                     + juce::String::fromUTF8 (" canais — dividir em faixas)");
                break;
        }
        infoLabel.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.75f));
        infoLabel.setText (info, juce::dontSendNotification);
        addAndMakeVisible (infoLabel);

        // Passo a passo visível já na tela (conforme o modo) e
        // limitações em destaque — ninguém precisa adivinhar como usar.
        guidanceLabel.setFont (juce::Font (12.0f));
        guidanceLabel.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.88f));
        guidanceLabel.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (guidanceLabel);

        limitsLabel.setFont (juce::Font (11.5f));
        limitsLabel.setColour (juce::Label::textColourId, juce::Colour (0xffffd27a).withAlpha (0.9f));
        limitsLabel.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (limitsLabel);

        helpButton.setButtonText (juce::String::fromUTF8 ("Como usar / limitações..."));
        helpButton.onClick = [this] { showHelp(); };
        addAndMakeVisible (helpButton);

        asIsButton.setRadioGroupId (1);
        asIsButton.setButtonText (juce::String::fromUTF8 ("Só importar (sem dividir)"));
        asIsButton.onClick = [this] { refreshVisibility(); };
        addAndMakeVisible (asIsButton);

        stemsButton.setRadioGroupId (1);
        stemsButton.setButtonText (source.kind == AudioImport::Kind::SingleMix
                                       ? juce::String::fromUTF8 ("Dividir em faixas separadas (stems)")
                                       : juce::String::fromUTF8 ("Dividir em faixas separadas (uma faixa por instrumento)"));
        stemsButton.onClick = [this] { refreshVisibility(); };
        addAndMakeVisible (stemsButton);

        const bool defaultStems = source.kind != AudioImport::Kind::SingleMix;
        stemsButton.setToggleState (defaultStems, juce::dontSendNotification);
        asIsButton.setToggleState (! defaultStems, juce::dontSendNotification);

        destLabel.setText (juce::String::fromUTF8 ("Faixa de destino"), juce::dontSendNotification);
        addAndMakeVisible (destLabel);

        destCombo.addItem (juce::String::fromUTF8 ("(nova faixa)"), 100000);
        for (const auto& t : trackChoices)
            destCombo.addItem (t.name, t.index + 1);
        int defaultId = 100000;
        for (const auto& t : trackChoices)
            if (t.index == defaultDestTrack)
                defaultId = t.index + 1;
        destCombo.setSelectedId (defaultId, juce::dontSendNotification);
        addAndMakeVisible (destCombo);

        // Linhas de nomes das faixas (stem local: pasta/arquivos/multicanal).
        addAndMakeVisible (stemViewport);
        stemViewport.setViewedComponent (&stemContent, false);
        buildStemRows();

        regionLabel.setText (juce::String::fromUTF8 ("Nome da região"), juce::dontSendNotification);
        regionEditor.setText (source.suggestedRegionName, juce::dontSendNotification);
        regionEditor.setTooltip (juce::String::fromUTF8 ("Vazio = Região N (número da região)"));
        addAndMakeVisible (regionLabel);
        addAndMakeVisible (regionEditor);

        bpmLabel.setText (juce::String::fromUTF8 ("BPM da música"), juce::dontSendNotification);
        bpmEditor.setInputRestrictions (0, "0123456789.,");
        if (detectedBpm > 0.0)
            bpmEditor.setText (juce::String (detectedBpm, 2), juce::dontSendNotification);
        addAndMakeVisible (bpmLabel);
        addAndMakeVisible (bpmEditor);

        halfButton.setButtonText (juce::String::fromUTF8 ("÷2"));
        halfButton.onClick = [this] { scaleBpm (0.5); };
        addAndMakeVisible (halfButton);

        doubleButton.setButtonText (juce::String::fromUTF8 ("×2"));
        doubleButton.onClick = [this] { scaleBpm (2.0); };
        addAndMakeVisible (doubleButton);

        bpmNote.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.6f));
        bpmNote.setFont (juce::Font (11.0f));
        bpmNote.setJustificationType (juce::Justification::topLeft);
        bpmNote.setText (detectedBpm > 0.0
                             ? juce::String::fromUTF8 ("Detectado automaticamente — ajuste se precisar. Editar BPM ou ÷2/×2 escala todo o mapa.")
                             : juce::String::fromUTF8 ("Não detectado automaticamente — digite o BPM."),
                         juce::dontSendNotification);
        addAndMakeVisible (bpmNote);

        bpmAverage.setColour (juce::Label::textColourId, juce::Colour (0xff7fd4e8));
        bpmAverage.setFont (juce::Font (11.0f));
        bpmAverage.setJustificationType (juce::Justification::topLeft);
        bpmAverage.setText (juce::String::fromUTF8 ("BPM médio se fosse um só: —"),
                            juce::dontSendNotification);
        addAndMakeVisible (bpmAverage);

        bpmEditor.onTextChange = [this] { refreshAverageLabel(); };

        addAndMakeVisible (rhythmPicker);   // Ritmo único; padrão 4/4; Customizado…

        regionToggle.setButtonText (juce::String::fromUTF8 ("Criar região para a música"));
        regionToggle.setToggleState (true, juce::dontSendNotification);
        addAndMakeVisible (regionToggle);

        barsToggle.setButtonText (juce::String::fromUTF8 ("2 compassos de contagem antes e 2 depois da música"));
        barsToggle.setToggleState (true, juce::dontSendNotification);
        addAndMakeVisible (barsToggle);

        tempoToggle.setButtonText (juce::String::fromUTF8 ("Criar nó(s) de tempo"));
        tempoToggle.setToggleState (true, juce::dontSendNotification);
        addAndMakeVisible (tempoToggle);

        tempoModeBox.addItem (juce::String::fromUTF8 ("Variações por downbeat (como hoje)"), 1);
        tempoModeBox.addItem (juce::String::fromUTF8 ("BPM único pela média (metrônomo constante)"), 2);
        tempoModeBox.setSelectedId (1, juce::dontSendNotification);
        tempoModeBox.setTooltip (juce::String::fromUTF8 ("Como o mapa de tempo da música é criado. "
                                                         "BPM único usa a média e mantém o clique constante."));
        tempoModeBox.onChange = [this] { refreshAverageLabel(); };
        addAndMakeVisible (tempoModeBox);

        trimLabel.setText (juce::String::fromUTF8 ("Início da música (s)"), juce::dontSendNotification);
        trimEditor.setInputRestrictions (0, "0123456789.,");
        trimEditor.setText ("0.0", juce::dontSendNotification);
        trimEditor.setTooltip (juce::String::fromUTF8 ("Use se a música tem silêncio/intro antes do primeiro tempo forte"));
        addAndMakeVisible (trimLabel);
        addAndMakeVisible (trimEditor);

        localTitle.setFont (juce::Font (13.0f, juce::Font::bold));
        localTitle.setColour (juce::Label::textColourId, juce::Colours::white);
        localTitle.setText (juce::String::fromUTF8 ("Separação local — neste Mac (offline)"), juce::dontSendNotification);
        addAndMakeVisible (localTitle);

        localNote.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.7f));
        localNote.setFont (juce::Font (11.0f));
        localNote.setJustificationType (juce::Justification::topLeft);
        localNote.setText (juce::String::fromUTF8 ("Nada é enviado para a internet. Gera 6 faixas separadas: voz, bateria, baixo, guitarra, piano, outros. "
                                                   "No Intel, pode levar vários minutos por música; confira ouvindo faixas difíceis."),
                           juce::dontSendNotification);
        addAndMakeVisible (localNote);

        {
            juce::String modelError;
            const bool modelOk = LocalStems::modelAvailable (modelError);
            localModelStatus.setFont (juce::Font (11.0f));
            localModelStatus.setColour (juce::Label::textColourId,
                                        modelOk ? juce::Colour (0xff7ee2a3) : juce::Colour (0xffff9d9d));
            localModelStatus.setText (modelOk
                                          ? juce::String::fromUTF8 ("Modelo embutido pronto (HT-Demucs 6s, 136 MB).")
                                          : juce::String::fromUTF8 ("Modelo embutido não encontrado — reinstale o app."),
                                      juce::dontSendNotification);
            addAndMakeVisible (localModelStatus);
        }

        importButton.setButtonText (juce::String::fromUTF8 ("Importar"));
        importButton.onClick = [this] { fillResult (true); closeDialog (1); };
        addAndMakeVisible (importButton);

        cancelButton.setButtonText (juce::String::fromUTF8 ("Cancelar"));
        cancelButton.onClick = [this] { fillResult (false); closeDialog (0); };
        addAndMakeVisible (cancelButton);

        refreshVisibility();
    }

    AudioImportChoice result;

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff2a3138));
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        auto buttons = r.removeFromBottom (36);
        r.removeFromBottom (8);
        cancelButton.setBounds (buttons.removeFromRight (130));
        buttons.removeFromRight (8);
        importButton.setBounds (buttons.removeFromRight (150));
        helpButton.setBounds (buttons.removeFromLeft (210));

        auto row = [&r] (int h)
        {
            auto a = r.removeFromTop (h);
            r.removeFromTop (6);
            return a;
        };

        titleLabel.setBounds (row (24));
        infoLabel.setBounds (row (20));
        asIsButton.setBounds (row (26));
        stemsButton.setBounds (row (26));

        guidanceLabel.setBounds (row (62));

        if (destLabel.isVisible())
        {
            destLabel.setBounds (row (20));
            destCombo.setBounds (row (26).removeFromLeft (330));
        }

        if (stemViewport.isVisible())
            stemViewport.setBounds (row (140));

        if (regionLabel.isVisible())
        {
            regionLabel.setBounds (row (20));
            regionEditor.setBounds (row (26).removeFromLeft (360));

            auto bpmRow = row (26);
            bpmLabel.setBounds (bpmRow.removeFromLeft (120));
            bpmEditor.setBounds (bpmRow.removeFromLeft (90));
            bpmRow.removeFromLeft (6);
            halfButton.setBounds (bpmRow.removeFromLeft (44));
            bpmRow.removeFromLeft (6);
            doubleButton.setBounds (bpmRow.removeFromLeft (44));

            auto noteRow = row (34);

            if (bpmAverage.isVisible())
            {
                bpmNote.setBounds (noteRow.removeFromLeft (330));
                bpmAverage.setBounds (noteRow);
            }
            else
            {
                bpmNote.setBounds (noteRow);
            }

            rhythmPicker.setBounds (row (30));
            regionToggle.setBounds (row (24));
            barsToggle.setBounds (row (24));
            tempoToggle.setBounds (row (24));
            tempoModeBox.setBounds (row (26));

            auto trimRow = row (26);
            trimLabel.setBounds (trimRow.removeFromLeft (150));
            trimEditor.setBounds (trimRow.removeFromLeft (90));
        }

        if (localTitle.isVisible())
        {
            localTitle.setBounds (row (22));
            localNote.setBounds (row (48));
            localModelStatus.setBounds (row (20));
        }

        if (limitsLabel.isVisible())
            limitsLabel.setBounds (row (50));
    }

private:
    bool stemsSelected() const { return stemsButton.getToggleState(); }

    void refreshVisibility()
    {
        const bool stems = stemsSelected();
        const bool localStems = stems && source.kind != AudioImport::Kind::SingleMix;
        const bool localSep = stems && source.kind == AudioImport::Kind::SingleMix;

        destLabel.setVisible (! stems);
        destCombo.setVisible (! stems);
        stemViewport.setVisible (localStems);

        juce::Component* regionControls[] = { &regionLabel, &regionEditor, &bpmLabel, &bpmEditor,
                                              &halfButton, &doubleButton, &bpmNote, &rhythmPicker, &regionToggle,
                                              &barsToggle, &tempoToggle, &tempoModeBox, &trimLabel, &trimEditor };
        for (auto* c : regionControls)
            c->setVisible (stems);

        const bool hasVariations = ! originalTempoVariations.empty();
        bpmAverage.setVisible (stems && hasVariations);
        tempoModeBox.setEnabled (stems && hasVariations);

        juce::Component* localControls[] = { &localTitle, &localNote, &localModelStatus };
        for (auto* c : localControls)
            c->setVisible (localSep);

        limitsLabel.setVisible (stems);
        guidanceLabel.setVisible (true);

        refreshTexts();
        resized();
        repaint();
    }

    // Textos do "Como usar" resumido, conforme modo.
    void refreshTexts()
    {
        guidanceLabel.setText (guidanceText(), juce::dontSendNotification);
        limitsLabel.setText (limitsText(), juce::dontSendNotification);
    }

    juce::String guidanceText() const
    {
        const bool stems = stemsSelected();

        if (! stems)
        {
            juce::String s = juce::String::fromUTF8 ("Como usar: 1) posicione o playhead onde a música deve começar. "
                                                     "2) escolha a faixa de destino (ou nova faixa). 3) clique em Importar. "
                                                     "O áudio entra exatamente no playhead — sem dividir e sem região.");
            if (source.kind == AudioImport::Kind::MultiChannel)
                s << juce::String::fromUTF8 (" Atenção: neste modo tocam só os 2 primeiros canais; para separar todos, use \"Dividir em faixas separadas\".");
            return s;
        }

        if (source.kind == AudioImport::Kind::MultiChannel)
            return juce::String::fromUTF8 ("Como usar: 1) renomeie cada canal com o conteúdo (ex.: Bumbo, Caixa). "
                                           "2) confirme o nome da região e o BPM. 3) clique em Importar. Cada canal vira uma faixa mono, a partir do playhead.");

        if (source.kind == AudioImport::Kind::Folder || source.kind == AudioImport::Kind::MultipleFiles)
            return juce::String::fromUTF8 ("Como usar: 1) confira o nome de cada faixa na lista. 2) confirme o nome da região e o BPM. "
                                           "3) clique em Importar. As faixas novas já entram na saída do metrônomo; ajuste no IO se quiser e salve (Cmd+S).");

        // Música mixada: separação local neste Mac, sempre offline.
        return juce::String::fromUTF8 ("Como usar: 1) confira o nome da região e o BPM "
                                       "(se vier metade/dobro, use ÷2 ou ×2). 2) clique em Importar e aguarde a separação neste Mac "
                                       "(pode levar vários minutos no Intel; nada vai para a internet). "
                                       "As faixas novas já entram na saída do metrônomo; ajuste no IO se quiser e salve (Cmd+S).");
    }

    juce::String limitsText() const
    {
        if (! stemsSelected())
            return {};

        if (source.kind == AudioImport::Kind::SingleMix)
        {
            return juce::String::fromUTF8 ("Limitações (separação local): roda só neste Mac, sem internet; no Intel pode levar vários minutos por música. "
                                            "Guitarra e piano são mais fracos em mixes difíceis. O BPM detectado é uma estimativa — confirme e use ÷2/×2 se vier metade/dobro. "
                                            "As faixas novas já entram ligadas na saída do metrônomo (IN OFF).");
        }

        return juce::String::fromUTF8 ("Limitações: o BPM detectado é uma estimativa — confirme e use ÷2/×2 se vier metade/dobro. "
                                       "As faixas novas já entram ligadas na saída do metrônomo (IN OFF). "
                                       "Os nomes das faixas vêm do arquivo/canal; renomeie acima se precisar.");
    }

    void showHelp();   // definido após AudioImportHelpComponent, no fim do arquivo

    void buildStemRows()
    {
        int y = 0;
        auto addRow = [this, &y] (const juce::String& fileLabel, const juce::String& initialName)
        {
            auto* label = new juce::Label();
            label->setText (fileLabel, juce::dontSendNotification);
            label->setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.8f));
            label->setFont (juce::Font (11.0f));
            stemContent.addAndMakeVisible (label);
            label->setBounds (4, y + 3, 220, 20);

            auto* editor = new juce::TextEditor();
            editor->setText (initialName, juce::dontSendNotification);
            stemContent.addAndMakeVisible (editor);
            editor->setBounds (230, y, 200, 24);
            stemNameEditors.push_back (editor);

            y += 28;
        };

        if (source.kind == AudioImport::Kind::Folder || source.kind == AudioImport::Kind::MultipleFiles)
        {
            for (const auto& f : source.files)
                addRow (f.getFileName(), AudioImport::stemTrackNameFromFileName (f.getFileName()));
        }
        else if (source.kind == AudioImport::Kind::MultiChannel)
        {
            for (int ch = 0; ch < source.numChannels; ++ch)
                addRow (juce::String::fromUTF8 ("Canal ") + juce::String (ch + 1),
                        "Canal " + juce::String (ch + 1).paddedLeft ('0', 2));
        }

        stemContent.setSize (444, juce::jmax (28, y));
    }

    void scaleBpm (double factor)
    {
        double v = parseDouble (bpmEditor.getText());
        if (v <= 0.0)
            v = detectedBpm;
        if (v <= 0.0)
            return;
        bpmEditor.setText (juce::String (v * factor, 2), juce::dontSendNotification);
        refreshAverageLabel();
    }

    double estimatedAverageBpm() const
    {
        const auto& vars = originalTempoVariations;

        if (vars.empty())
            return detectedBpm;

        double sum = 0.0;
        double dur = 0.0;
        const int num = juce::jmax (1, rhythmPicker.getNumerator());

        for (size_t i = 0; i < vars.size(); ++i)
        {
            const double t0 = vars[i].timeSec;
            double t1 = t0 + (double) num * 60.0 / juce::jmax (1.0, vars[i].bpm);

            if (i + 1 < vars.size())
                t1 = vars[(size_t) i + 1].timeSec;

            const double d = juce::jmax (0.001, t1 - t0);
            sum += juce::jmax (1.0, vars[i].bpm) * d;
            dur += d;
        }

        return dur > 0.0 ? sum / dur : detectedBpm;
    }

    void refreshAverageLabel()
    {
        if (originalTempoVariations.empty())
        {
            bpmAverage.setText (juce::String::fromUTF8 ("BPM médio se fosse um só: —"),
                                juce::dontSendNotification);
            return;
        }

        const double entered = parseDouble (bpmEditor.getText());
        const double base = (detectedBpm > 0.0 && entered > 0.0)
                                ? entered / detectedBpm : 1.0;
        const double avg = juce::jlimit (1.0, 300.0, estimatedAverageBpm() * base);

        juce::String text = juce::String::fromUTF8 ("BPM médio se fosse um só:\n")
                          + juce::String (avg, 2) + " BPM";

        if (tempoModeBox.getSelectedId() == 2)
            text << juce::String::fromUTF8 ("\n(usado como BPM único)");

        bpmAverage.setText (text, juce::dontSendNotification);
    }

public:
    // Used by Main after Beat This! analysis. `detectedBpm` keeps the original
    // analysis value; user editing is computed relative to it in fillResult().
    void setTempoAnalysis (double bpm,
                           const std::vector<Project::TempoPoint>& variations,
                           double firstDownbeatSecIn)
    {
        detectedBpm = bpm;
        originalTempoVariations = variations;
        firstDownbeatSec = firstDownbeatSecIn;

        if (bpm > 0.0)
            bpmEditor.setText (juce::String (bpm, 3), juce::dontSendNotification);

        const bool hasVariations = ! variations.empty();
        const bool stems = stemsSelected();
        tempoModeBox.setSelectedId (hasVariations ? 1 : 2, juce::dontSendNotification);
        tempoModeBox.setEnabled (stems && hasVariations);
        bpmAverage.setVisible (stems && hasVariations);
        refreshAverageLabel();
        resized();
        repaint();
    }

private:
    static double parseDouble (const juce::String& s)
    {
        return s.trim().replaceCharacter (',', '.').getDoubleValue();
    }

    void fillResult (bool acceptedIn)
    {
        result.accepted = acceptedIn;
        result.splitStems = stemsSelected();
        result.destTrack = destCombo.getSelectedId() >= 100000 ? -1 : destCombo.getSelectedId() - 1;
        result.regionName = regionEditor.getText().trim();
        result.bpm = parseDouble (bpmEditor.getText());
        result.numerator = juce::jlimit (1, 32, rhythmPicker.getNumerator());
        result.denominator = juce::jlimit (1, 32, rhythmPicker.getDenominator());
        if (! std::isfinite (result.bpm) || result.bpm <= 0.0)
            result.bpm = (std::isfinite (detectedBpm) && detectedBpm > 0.0) ? detectedBpm : 120.0;
        result.createRegion = regionToggle.getToggleState();
        result.withBars = barsToggle.getToggleState();
        result.withTempoNode = tempoToggle.getToggleState();
        result.followTempoVariations = result.withTempoNode
                                    && tempoModeBox.getSelectedId() == 1
                                    && ! originalTempoVariations.empty();

        // BPM editing, ÷2/×2, or manual field changes scale EVERY node.
        result.tempoVariations = originalTempoVariations;
        const double originalBpm = detectedBpm;
        const double scale = (originalBpm > 0.0 && result.bpm > 0.0 && std::isfinite (result.bpm))
                                 ? result.bpm / originalBpm : 1.0;
        for (auto& p : result.tempoVariations)
        {
            p.bpm = juce::jlimit (1.0, 300.0, p.bpm * scale);
            p.numerator = result.numerator;
            p.denominator = result.denominator;
        }

        result.averageBpm = originalTempoVariations.empty()
                                ? result.bpm
                                : juce::jlimit (1.0, 300.0, estimatedAverageBpm() * scale);
        result.singleAverageBpm = tempoModeBox.getSelectedId() == 2
                               && ! originalTempoVariations.empty();

        // BPM único pela média: a região e o nó fixo usam a média (já escalada).
        if (result.singleAverageBpm)
            result.bpm = result.averageBpm;

        result.firstDownbeatSec = firstDownbeatSec;
        result.trimSec = juce::jmax (0.0, parseDouble (trimEditor.getText()));

        result.stemNames.clear();
        for (auto* e : stemNameEditors)
            result.stemNames.add (e->getText().trim());
    }

    void closeDialog (int code)
    {
        if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
            dw->exitModalState (code);
    }

    AudioImport::Source source;
    double detectedBpm = 0.0;
    std::vector<Project::TempoPoint> originalTempoVariations;
    double firstDownbeatSec = -1.0;

    juce::Label titleLabel, infoLabel, destLabel;
    juce::Label guidanceLabel, limitsLabel;
    juce::ToggleButton asIsButton, stemsButton;
    juce::ComboBox destCombo;
    juce::Viewport stemViewport;
    juce::Component stemContent;
    std::vector<juce::TextEditor*> stemNameEditors;
    std::vector<std::unique_ptr<juce::Label>> rowLabels; // mantidos vivos pelos filhos de stemContent

    juce::Label regionLabel, bpmLabel, bpmNote, bpmAverage, trimLabel;
    juce::TextEditor regionEditor, bpmEditor, trimEditor;
    juce::TextButton halfButton, doubleButton;
    RhythmPickerComponent rhythmPicker;
    juce::ToggleButton regionToggle, barsToggle, tempoToggle;
    juce::ComboBox tempoModeBox;

    juce::Label localTitle, localNote, localModelStatus;

    juce::TextButton importButton, cancelButton;
    juce::TextButton helpButton;
};

// Janela de progresso (análise/separação local) com Cancelar e barra.
class ImportProgressComponent : public juce::Component
{
public:
    ImportProgressComponent()
    {
        statusLabel.setJustificationType (juce::Justification::topLeft);
        statusLabel.setColour (juce::Label::textColourId, juce::Colours::white);
        statusLabel.setFont (juce::Font (13.0f));
        addAndMakeVisible (statusLabel);

        progressBar.setVisible (false);
        addAndMakeVisible (progressBar);

        cancelButton.setButtonText (juce::String::fromUTF8 ("Cancelar"));
        cancelButton.onClick = [this]
        {
            if (onCancel)
                onCancel();
            if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
                dw->exitModalState (0);
        };
        addAndMakeVisible (cancelButton);
    }

    void setStatus (const juce::String& text)
    {
        statusLabel.setText (text, juce::dontSendNotification);
    }

    // fraction < 0 esconde a barra.
    // (JUCE 7.0: a barra lê a variável ligada no construtor; basta atribuir e repintar.)
    void setFraction (double fraction)
    {
        progressValue = fraction;
        progressBar.setVisible (fraction >= 0.0);
        progressBar.repaint();
        if (fraction >= 0.0)
            resized();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff2a3138));
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        cancelButton.setBounds (r.removeFromBottom (32).removeFromRight (140));
        r.removeFromBottom (8);
        if (progressBar.isVisible())
        {
            progressBar.setBounds (r.removeFromBottom (18));
            r.removeFromBottom (6);
        }
        statusLabel.setBounds (r);
    }

    std::function<void()> onCancel;

private:
    juce::Label statusLabel;
    juce::TextButton cancelButton;
    double progressValue = 0.0;
    juce::ProgressBar progressBar { progressValue };
};

//==============================================================================
// Guia completo do Importar áudio: passo a passo dos 3 jeitos + limitações.
// Aberto pelo botão "Como usar / limitações..." do diálogo de importação.
class AudioImportHelpComponent : public juce::Component
{
public:
    AudioImportHelpComponent()
    {
        editor.setMultiLine (true, false);
        editor.setReadOnly (true);
        editor.setReturnKeyStartsNewLine (false);
        editor.setFont (juce::Font (13.0f));
        editor.setText (helpText(), false);
        addAndMakeVisible (editor);

        closeButton.setButtonText (juce::String::fromUTF8 ("Fechar"));
        closeButton.onClick = [this]
        {
            if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
                dw->exitModalState (0);
        };
        addAndMakeVisible (closeButton);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff2a3138));
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        closeButton.setBounds (r.removeFromBottom (32).removeFromRight (140));
        r.removeFromBottom (8);
        editor.setBounds (r);
    }

private:
    static juce::String helpText()
    {
        return juce::String::fromUTF8 (R"GUIDE(COMO IMPORTAR ÁUDIO E SEPARAR STEMS
====================================

Tudo é processado neste Mac, offline. Nenhum áudio, token ou dado é
enviado para a internet. Há 4 jeitos de usar. Escolha o seu:

----------------------------------------------------
A) SÓ IMPORTAR (sem dividir)
----------------------------------------------------
1. Posicione o playhead onde a música deve começar.
2. Abra Exportação > Importar áudio... (ou arraste o
   arquivo/pasta) e escolha "Só importar (sem dividir)".
3. Escolha a faixa de destino (ou "(nova faixa)").
4. Clique em Importar. O áudio entra exatamente no
   playhead, já copiado para a pasta do projeto.
5. Salve o projeto (Cmd+S).

Limitações deste modo:
- Não separa nada, não cria região nem BPM.
- Se o arquivo tiver mais de 2 canais, só os 2 primeiros
  são tocados. Para separar todos, use o modo B, C ou D.

----------------------------------------------------
B) DIVIDIR EM FAIXAS SEPARADAS NESTE MAC (música mixada)
----------------------------------------------------
A música mixada (MP3/WAV estéreo) é separada pelo modelo
HT-Demucs 6s embutido (136 MB). Gera 6 faixas: bateria,
baixo, outros, voz, guitarra e piano.

1. Posicione o playhead onde a região deve começar.
2. Abra o Importar áudio, escolha "Dividir em faixas
   separadas (stems)".
3. Confira o nome da região (se apagar, vira "Região N").
4. Confira o BPM, fase e variações detectados pelo
   Beat This!. Se o BPM vier metade/dobro, use ÷2 ou ×2;
   editar BPM escala todo o mapa. O primeiro downbeat é
   alinhado ao compasso 3, com 2 compassos de contagem.
5. "Seguir variações de andamento" insere nós nos
   downbeats; desligado, usa um nó fixo.
6. "Início da música (s)": deixe 0.0, a menos que a
   música tenha silêncio/intro antes do primeiro tempo
   forte — aí coloque os segundos que devem ser cortados.
7. Clique em Importar e acompanhe progresso + Cancelar.
   Uma música por vez. Nada é criado se cancelar.
8. Ao terminar, ouça as faixas e salve o projeto (Cmd+S).
   As faixas novas já entram na saída do metrônomo;
   para outra saída, use o IO da faixa.

Limitações:
- A separação roda no processador: no Intel, pode levar
  vários minutos por música.
- A qualidade é boa, mas guitarra e piano são mais
  fracos em mixes difíceis. Ouça e ajuste.
- Músicas muito longas ocupam mais memória. Acima de
  ~15 minutos, divida em partes ou separe externamente.
- BPM/downbeats são estimativas; confira e use
  "deslocar 1 tempo" se necessário quando disponível.
- Se o modelo falhar, nenhuma faixa é importada; o app
  oferece importar a música como está só se você escolher.

----------------------------------------------------
C) DIVIDIR EM FAIXAS JÁ SEPARADAS (sem internet)
----------------------------------------------------
Para pasta com um WAV por instrumento
(ex.: Bumbo_01.wav, Caixa_02.wav) ou para um único
WAV com vários canais dentro dele:

1. Selecione a pasta (ou os arquivos, ou o WAV
   multicanal) no Importar áudio.
2. Confira/renomeie cada faixa na lista. Na pasta, o
   nome vem do arquivo; no multicanal, renomeie cada
   canal com o conteúdo (Bumbo, Caixa, Guitarra...).
3. Confira o nome da região e o BPM (use ÷2/×2 se vier
   metade/dobro; escolha seguir variações).
4. Clique em Importar. Cada arquivo/canal vira uma
   faixa; faixas com o mesmo nome são reaproveitadas.

Limitações deste modo:
- Funciona melhor com 1 arquivo por instrumento e nomes
  claros (Bumbo_01.wav).
- No multicanal, cada canal vira uma faixa mono.
- BPM/andamento continua sendo estimativa: confirme.

----------------------------------------------------
D) FAIXAS SEPARADAS E TEMPO: O QUE O APP FAZ SOZINHO
----------------------------------------------------
Nos modos B, C e D:
- Posiciona tudo a partir do playhead, nunca antes.
- Cria a região começando no playhead, com 2 compassos
  de contagem, o áudio entra no compasso 3 e a região
  termina 2 compassos depois do fim da música.
- Cria nó(s) de tempo no início + nos downbeats quando
  "Seguir variações" está ligado; senão, um nó fixo.
- BPM aceita decimais; editar BPM/÷2/×2 escala o mapa
  inteiro; nós de tempo ficam nos downbeats.
- As faixas novas já entram ligadas na saída do
  metrônomo (IN OFF), então soam assim que você dá
  play. Para outra saída, use o IO da faixa.
- A importação inteira é um único passo de Desfazer.
- Cancelar durante análise/importação não cria faixas
  nem regiões.

Em caso de dúvida, o resumo rápido está sempre na
tela do Importar áudio, logo abaixo das opções.)GUIDE");
    }

    juce::TextEditor editor;
    juce::TextButton closeButton;
};

inline void AudioImportDialog::showHelp()
{
    auto* help = new AudioImportHelpComponent();
    auto* window = new juce::DialogWindow (juce::String::fromUTF8 ("Como usar — Importar áudio"),
                                           juce::Colour (0xff2a3138), true);
    window->setContentOwned (help, false);
    window->setResizable (false, false);
    window->setSize (640, 620);
    {
        auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        const juce::Point<int> centre = display != nullptr ? display->userArea.getCentre()
                                                           : juce::Point<int> (640, 400);
        window->setCentrePosition (centre.x, centre.y);
    }
    window->setAlwaysOnTop (true);
    window->enterModalState (true,
                             juce::ModalCallbackFunction::create ([window] (int) { delete window; }),
                             false);
}
