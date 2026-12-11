#pragma once

#include "Project.h"
#include "MetronomeExport.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <vector>

// Exporta o projeto para abrir no Cakewalk (Sonar): cria uma pasta com
//  - um WAV por faixa, TODOS começando no mesmo ponto (0:00 = início do trecho
//    exportado) e com o mesmo tamanho, com silêncio onde não há áudio;
//  - um arquivo MIDI padrão com o mapa de tempo (BPM e compasso) e os marcadores/regiões;
//  - um LEIA-ME.txt com o passo a passo de importação.
//
// O áudio exportado é o gravado (cru): ganho e fades dos itens são aplicados;
// volume, pan e mute da FAIXA não. A mixagem é feita no Cakewalk.
namespace CakewalkExport
{
    // Retorna false para cancelar. O primeiro valor vai de 0 a 1.
    using ProgressFn = std::function<bool (double, const juce::String&)>;

    struct Result
    {
        bool ok = false;
        juce::String message;
    };

    inline juce::String utf8 (const char* s) { return juce::String::fromUTF8 (s); }

    //==========================================================================
    struct SourceEntry
    {
        std::unique_ptr<juce::AudioFormatReader> reader;
        double rate = 48000.0;
        juce::int64 length = 0;
        int channels = 1;
    };

    struct TrackJob
    {
        juce::String name;
        std::vector<const Project::Clip*> clips;
        int channels = 1;
    };

    //==========================================================================
    // Mapa de tempo em segmentos, com o total de tempos (beats) acumulado no início de cada um.
    struct TempoSeg
    {
        double t = 0.0, bpm = 120.0, beats = 0.0;
        int num = 4, den = 4;
    };

    inline int validDenominator (int den)
    {
        return (den >= 1 && den <= 64 && juce::isPowerOfTwo (den)) ? den : 4;
    }

    inline std::vector<TempoSeg> buildTempoSegments (const Project::Data& d)
    {
        std::vector<TempoSeg> segs;

        if (d.tempoMap.empty())
        {
            TempoSeg s;
            s.bpm = juce::jlimit (1.0, 400.0, d.bpm);
            s.num = juce::jmax (1, d.numerator);
            s.den = validDenominator (d.denominator);
            segs.push_back (s);
        }
        else
        {
            auto pts = d.tempoMap;
            std::stable_sort (pts.begin(), pts.end(),
                              [] (const Project::TempoPoint& a, const Project::TempoPoint& b)
                              { return a.timeSec < b.timeSec; });

            for (auto& p : pts)
            {
                TempoSeg s;
                s.t = juce::jmax (0.0, p.timeSec);
                s.bpm = juce::jlimit (1.0, 400.0, p.bpm);
                s.num = juce::jmax (1, p.numerator);
                s.den = validDenominator (p.denominator);

                if (! segs.empty() && s.t <= segs.back().t)
                {
                    s.t = segs.back().t;
                    segs.back() = s;
                }
                else
                {
                    segs.push_back (s);
                }
            }

            segs.front().t = 0.0;   // antes do primeiro ponto vale o primeiro tempo
        }

        for (size_t i = 1; i < segs.size(); ++i)
            segs[i].beats = segs[i - 1].beats + (segs[i].t - segs[i - 1].t) * segs[i - 1].bpm / 60.0;

        return segs;
    }

    inline size_t segmentAt (const std::vector<TempoSeg>& segs, double sec)
    {
        size_t idx = 0;

        for (size_t k = 0; k < segs.size(); ++k)
        {
            if (segs[k].t <= sec)
                idx = k;
            else
                break;
        }

        return idx;
    }

    inline double beatsAt (const std::vector<TempoSeg>& segs, double sec)
    {
        sec = juce::jmax (0.0, sec);
        const auto& s = segs[segmentAt (segs, sec)];
        return s.beats + (sec - s.t) * s.bpm / 60.0;
    }

    //==========================================================================
    // Evento de texto do MIDI em Latin-1 (o Cakewalk no Windows lê acentos assim).
    inline juce::MidiMessage makeMeta (int type, const juce::String& text, double timeStamp)
    {
        std::vector<juce::uint8> txt;

        for (auto p = text.getCharPointer(); ! p.isEmpty();)
        {
            const juce::juce_wchar ch = p.getAndAdvance();
            txt.push_back (ch < 256 ? (juce::uint8) ch : (juce::uint8) '?');

            if (txt.size() >= 100)
                break;
        }

        std::vector<juce::uint8> bytes;
        bytes.push_back (0xff);
        bytes.push_back ((juce::uint8) type);
        bytes.push_back ((juce::uint8) txt.size());
        bytes.insert (bytes.end(), txt.begin(), txt.end());

        return juce::MidiMessage (bytes.data(), (int) bytes.size(), timeStamp);
    }

    inline bool writeMidi (const Project::Data& d, const juce::File& file, double startSec, double endSec)
    {
        constexpr int ppq = 960;

        const auto segs = buildTempoSegments (d);
        const double beatOffset = beatsAt (segs, startSec);

        auto toTicks = [&] (double sec)
        {
            return juce::jmax (0.0, std::round ((beatsAt (segs, sec) - beatOffset) * ppq));
        };

        juce::MidiMessageSequence seq;
        seq.addEvent (makeMeta (3, "Mapa de tempo", 0.0));

        auto addTempo = [&] (const TempoSeg& s, double ticks)
        {
            seq.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::round (60000000.0 / s.bpm))
                              .withTimeStamp (ticks));
        };

        auto addSignature = [&] (const TempoSeg& s, double ticks)
        {
            seq.addEvent (juce::MidiMessage::timeSignatureMetaEvent (s.num, s.den).withTimeStamp (ticks));
        };

        // Tempo e compasso em vigor no início do trecho.
        const size_t first = segmentAt (segs, startSec);
        addTempo (segs[first], 0.0);
        addSignature (segs[first], 0.0);

        for (size_t k = first + 1; k < segs.size(); ++k)
        {
            if (segs[k].t >= endSec)
                break;

            const double ticks = toTicks (segs[k].t);
            addTempo (segs[k], ticks);

            if (segs[k].num != segs[k - 1].num || segs[k].den != segs[k - 1].den)
                addSignature (segs[k], ticks);
        }

        // Marcadores (evento "Marker" do MIDI) e regiões (marcador no início de cada uma).
        for (auto& m : d.markers)
        {
            if (m.isRegion || m.timeSec < startSec || m.timeSec > endSec)
                continue;

            seq.addEvent (makeMeta (6, m.name, toTicks (m.timeSec)));
        }

        for (auto& r : d.regions)
        {
            if (r.endSec <= startSec || r.startSec >= endSec)
                continue;

            seq.addEvent (makeMeta (6, r.name, toTicks (juce::jmax (startSec, r.startSec))));
        }

        seq.updateMatchedPairs();

        juce::MidiFile midi;
        midi.setTicksPerQuarterNote (ppq);
        midi.addTrack (seq);

        file.deleteFile();
        juce::FileOutputStream out (file);

        if (! out.openedOk())
            return false;

        out.setPosition (0);
        out.truncate();
        return midi.writeTo (out, 1);
    }

    //==========================================================================
    // Renderiza um trecho de um clipe sobre o buffer (substitui o que havia: "o último vence").
    // Mesma lógica de leitura do TimelineSource, sem volume/pan da faixa nem pan do clipe.
    inline void renderClip (juce::AudioBuffer<float>& buf, const Project::Clip& clip, SourceEntry& entry,
                            double startSec, int count, int bufferOffset, double sr,
                            juce::AudioBuffer<float>& scratch)
    {
        const double inc = clip.playRate * entry.rate / sr;
        const double sourceDuration = (double) entry.length / entry.rate;
        const double loopLength = juce::jmax (0.0, sourceDuration - clip.offsetSec);

        int done = 0;

        while (done < count)
        {
            const double firstSec = startSec + (double) done / sr;
            const double rel = firstSec - clip.positionSec;
            double sourceSec = clip.offsetSec + rel * clip.playRate;

            if (clip.loop && loopLength > 0.0)
                sourceSec = clip.offsetSec + std::fmod (juce::jmax (0.0, sourceSec - clip.offsetSec), loopLength);

            const juce::int64 sourceStart = (juce::int64) (sourceSec * entry.rate);
            const double frac = sourceSec * entry.rate - (double) sourceStart;

            int maxOut = count - done;
            const int scratchSamples = scratch.getNumSamples();

            if (inc > 1.0e-9)
                maxOut = juce::jmin (maxOut, (int) ((scratchSamples - 2) / inc));

            maxOut = juce::jmax (1, maxOut);

            const int needed = juce::jmax (2, (int) std::ceil (maxOut * inc) + 2);
            scratch.clear();

            if (sourceStart >= 0 && sourceStart < entry.length)
                entry.reader->read (&scratch, 0, juce::jmin (needed, scratchSamples), sourceStart,
                                    true, entry.channels > 1);

            for (int i = 0; i < maxOut; ++i)
            {
                const double p = frac + i * inc;
                const int idx = (int) p;
                const float f = (float) (p - idx);

                if (idx < 0 || idx + 1 >= scratch.getNumSamples())
                    continue;

                float l = scratch.getSample (0, idx) * (1.0f - f) + scratch.getSample (0, idx + 1) * f;
                float r = entry.channels > 1
                              ? scratch.getSample (1, idx) * (1.0f - f) + scratch.getSample (1, idx + 1) * f
                              : l;

                const double relSample = rel + (double) i / sr;
                float gain = (float) clip.gain;

                if (clip.fadeInSec > 0.0 && relSample < clip.fadeInSec)
                    gain *= (float) juce::jlimit (0.0, 1.0, relSample / clip.fadeInSec);

                const double fadeOutStart = clip.lengthSec - clip.fadeOutSec;

                if (clip.fadeOutSec > 0.0 && relSample > fadeOutStart)
                    gain *= (float) juce::jlimit (0.0, 1.0, (clip.lengthSec - relSample) / clip.fadeOutSec);

                if (gain < 0.0f)
                    gain = 0.0f;

                const int dest = bufferOffset + done + i;

                if (dest < 0 || dest >= buf.getNumSamples())
                    continue;

                buf.setSample (0, dest, l * gain);

                if (buf.getNumChannels() > 1)
                    buf.setSample (1, dest, r * gain);
            }

            done += maxOut;
        }
    }

    //==========================================================================
    inline void writeReadme (const juce::File& file, const juce::String& projectName, const juce::String& label,
                             double sampleRate, int bits, const juce::StringArray& wavNames)
    {
        juce::String t;
        t << "Pacote para o Cakewalk - " << projectName;

        if (label.isNotEmpty())
            t << " (" << label << ")";

        t << "\n\n";
        t << utf8 ("Conteúdo\n--------\n");
        t << utf8 ("- Um arquivo WAV por faixa. Todos começam no mesmo ponto (0:00) e têm o mesmo tamanho,\n"
                "  com silêncio onde a faixa não tem áudio. Assim, ao importar todos de uma vez,\n"
                "  cada um já fica no lugar certo.\n");
        t << utf8 ("- \"Mapa de tempo e marcadores.mid\": BPM, compasso e marcadores/regiões em MIDI padrão.\n");
        t << utf8 ("- \"CLICK\": metrônomo renderizado em áudio. Tem exatamente o mesmo tamanho e intervalo\n"
                "  das outras faixas; não tem contagem antes, acréscimo depois, pre-roll ou post-roll.\n\n");

        t << utf8 ("Formato dos WAVs: ") << juce::String ((int) std::round (sampleRate)) << " Hz, "
          << juce::String (bits) << utf8 (" bits.\n");
        t << utf8 ("O áudio é o gravado (cru). Ganho e fades dos itens foram aplicados;\n"
                "volume, pan e mute das faixas NÃO (a mixagem é feita no Cakewalk).\n"
                "A faixa CLICK já contém metrônomo. Se usar também o metrônomo interno\n"
                "do Cakewalk, desligue um deles para evitar clique em duplicidade.\n\n");

        t << utf8 ("Como abrir no Cakewalk\n----------------------\n");
        t << utf8 ("1. Crie um projeto novo com a mesma taxa de amostragem dos WAVs (") << juce::String ((int) std::round (sampleRate))
          << utf8 (" Hz).\n");
        t << utf8 ("2. Arquivo > Importar > Áudio... Selecione TODOS os WAVs desta pasta e confirme.\n"
                "   Cada arquivo vira uma faixa, todas alinhadas em 0:00.\n");
        t << utf8 ("3. Para o tempo e os marcadores: Arquivo > Importar > Arquivo MIDI... e escolha o .mid.\n"
                "   Se o Cakewalk perguntar sobre o mapa de tempo, aceite. O comportamento pode variar\n"
                "   por versão: confira o BPM, o compasso e os marcadores depois de importar\n"
                "   e ajuste à mão se algo não vier.\n\n");

        t << utf8 ("Arquivos de áudio\n-----------------\n");

        for (auto& n : wavNames)
            t << "- " << n << "\n";

        t << "\n";

        juce::FileOutputStream out (file);

        if (! out.openedOk())
            return;

        out.setPosition (0);
        out.truncate();

        const unsigned char bom[] = { 0xEF, 0xBB, 0xBF };   // Bloco de Notas do Windows abre acentos certos
        out.write (bom, 3);
        out.writeText (t, false, false, "\r\n");
    }

    //==========================================================================
    inline Result exportPackage (const Project::Data& d, const juce::File& parentFolder,
                                 double startSec, double endSec, const juce::String& label,
                                 const ProgressFn& progress,
                                 const juce::File& metronomeSound = juce::File(),
                                 float metronomeVolumeDb = 0.0f)
    {
        Result res;

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
       #if JUCE_MAC
        formats.registerFormat (new juce::CoreAudioFormat(), true);
       #endif

        startSec = juce::jmax (0.0, startSec);

        if (endSec <= startSec)
            endSec = d.lengthSeconds();

        if (endSec <= startSec)
        {
            res.message = utf8 ("O projeto não tem conteúdo para exportar.");
            return res;
        }

        // Faixas com áudio no trecho escolhido.
        std::map<juce::String, SourceEntry> sources;
        std::map<const Project::Clip*, juce::String> clipSourceKey;   // clipe -> chave em sources (arquivo resolvido)
        int unreadableClips = 0;
        std::vector<TrackJob> jobs;

        for (size_t ti = 0; ti < d.tracks.size(); ++ti)
        {
            const auto& track = d.tracks[ti];

            if (track.isMidi || track.isMetronome)
                continue;

            TrackJob job;
            job.name = track.name;

            for (auto& c : d.clips)
            {
                if (c.track != (int) ti || c.isClick || c.isMidi || c.muted || c.missing)
                    continue;

                if (c.positionSec + c.lengthSec <= startSec || c.positionSec >= endSec)
                    continue;

                // Resolve pelo arquivo ativo; se estiver obsoleto, cai p/ o
                // sourceFile resolvido no projeto (como Stem/RPP já fazem).
                juce::File f (c.file);

                if (! f.existsAsFile() && c.sourceFile.isNotEmpty())
                    f = d.resolveMedia (c.sourceFile);

                if (! f.existsAsFile())
                {
                    ++unreadableClips;
                    continue;
                }

                const juce::String key = f.getFullPathName();
                auto it = sources.find (key);

                if (it == sources.end())
                {
                    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));

                    if (reader == nullptr || reader->lengthInSamples <= 0)
                    {
                        ++unreadableClips;
                        continue;
                    }

                    SourceEntry entry;
                    entry.rate = reader->sampleRate > 0.0 ? reader->sampleRate : 48000.0;
                    entry.length = reader->lengthInSamples;
                    entry.channels = (int) reader->numChannels;
                    entry.reader = std::move (reader);
                    it = sources.emplace (key, std::move (entry)).first;
                }

                clipSourceKey[&c] = key;

                if (it->second.channels > 1)
                    job.channels = 2;

                job.clips.push_back (&c);
            }

            if (! job.clips.empty())
                jobs.push_back (std::move (job));
        }

        // Pasta de destino (nunca sobrescreve uma pasta existente).
        juce::String baseName = juce::File::createLegalFileName (d.name.isEmpty() ? juce::String ("Projeto") : d.name)
                                + " - Cakewalk";

        if (label.isNotEmpty())
            baseName += " - " + juce::File::createLegalFileName (label);

        const juce::File outDir = parentFolder.getNonexistentChildFile (baseName, "", false);

        if (! outDir.createDirectory().wasOk())
        {
            res.message = utf8 ("Não foi possível criar a pasta de destino.");
            return res;
        }

        const double sr = d.sampleRate > 0.0 ? d.sampleRate : 48000.0;
        const int bits = (d.bitDepth == 16 || d.bitDepth == 24 || d.bitDepth == 32) ? d.bitDepth : 24;
        const juce::int64 totalSamples = (juce::int64) std::ceil ((endSec - startSec) * sr);
        constexpr int blockSize = 65536;

        juce::AudioBuffer<float> block (2, blockSize);
        juce::AudioBuffer<float> scratch (2, 32768);
        juce::WavAudioFormat wav;
        juce::StringArray wavNames;
        juce::int64 totalBytes = 0;
        int number = 0;

        for (size_t j = 0; j < jobs.size(); ++j)
        {
            auto& job = jobs[j];
            const juce::String fileName = juce::String::formatted ("%02d - ", ++number)
                                          + juce::File::createLegalFileName (job.name) + ".wav";
            const juce::File outFile = outDir.getChildFile (fileName);

            outFile.deleteFile();
            auto stream = std::make_unique<juce::FileOutputStream> (outFile);

            if (stream->failedToOpen())
            {
                outDir.deleteRecursively();   // não deixa pacote parcial parecendo válido
                res.message = utf8 ("Não foi possível criar o arquivo: ") + fileName;
                return res;
            }

            std::unique_ptr<juce::AudioFormatWriter> writer (
                wav.createWriterFor (stream.get(), sr, (unsigned int) job.channels, bits, {}, 0));

            if (writer == nullptr)
            {
                outDir.deleteRecursively();   // não deixa pacote parcial parecendo válido
                res.message = utf8 ("Não foi possível criar o arquivo WAV: ") + fileName;
                return res;
            }

            stream.release();   // o writer passou a ser o dono do stream

            for (juce::int64 pos = 0; pos < totalSamples; pos += blockSize)
            {
                const double fraction = ((double) j + (double) pos / (double) totalSamples) / (double) jobs.size();

                if (! progress (fraction, utf8 ("Faixa ") + juce::String ((int) j + 1) + " / " + juce::String ((int) jobs.size())
                                              + ": " + job.name))
                {
                    writer.reset();
                    outDir.deleteRecursively();
                    res.message = utf8 ("Exportação cancelada.");
                    return res;
                }

                const int n = (int) juce::jmin<juce::int64> (blockSize, totalSamples - pos);
                const double blockStart = startSec + (double) pos / sr;
                const double blockEnd = blockStart + (double) n / sr;

                block.clear();

                for (auto* c : job.clips)
                {
                    const double clipStart = c->positionSec;
                    const double clipEnd = c->positionSec + c->lengthSec;
                    const double ovStart = juce::jmax (blockStart, clipStart);
                    const double ovEnd = juce::jmin (blockEnd, clipEnd);

                    if (ovEnd <= ovStart)
                        continue;

                    const int outStart = (int) std::floor ((ovStart - blockStart) * sr);
                    const int outCount = juce::jmax (0, (int) std::ceil ((ovEnd - ovStart) * sr));

                    if (outStart >= n || outCount <= 0)
                        continue;

                    const int count = juce::jmin (outCount, n - outStart);

                    // o último clipe vence: limpa o trecho antes de renderizar
                    for (int ch = 0; ch < block.getNumChannels(); ++ch)
                        block.clear (ch, juce::jmax (0, outStart), count);

                    renderClip (block, *c, sources[clipSourceKey[c]], ovStart, count, outStart, sr, scratch);
                }

                if (! writer->writeFromAudioSampleBuffer (block, 0, n))
                {
                    writer.reset();
                    outDir.deleteRecursively();
                    res.message = utf8 ("Falha ao escrever o WAV (disco cheio ou sem permissão): ") + fileName;
                    return res;
                }
            }

            writer.reset();   // fecha o arquivo
            totalBytes += outFile.getSize();
            wavNames.add (fileName);
        }

        // Faixa CLICK só na exportação. Um único tempo constante não é assumido:
        // renderiza exatamente o mapa de tempo do projeto no intervalo pedido.
        // Sem pre-roll/count-in, sem post-roll, sem 2 compassos antes/depois.
        {
            const juce::String fileName = juce::String::formatted ("%02d - ", ++number)
                                          + "CLICK.wav";
            const juce::File outFile = outDir.getChildFile (fileName);
            const float clickGain = juce::Decibels::decibelsToGain (metronomeVolumeDb);

            if (! progress (1.0 - 1.0e-6, utf8 ("Renderizando metrônomo CLICK...")))
            {
                outDir.deleteRecursively();
                res.message = utf8 ("Exportação cancelada.");
                return res;
            }

            if (! MetronomeExport::renderClickWav (outFile, d, startSec, endSec, sr, bits,
                                                   metronomeSound, clickGain, totalSamples))
            {
                outDir.deleteRecursively();
                res.message = utf8 ("Falha ao renderizar a trilha CLICK de metrônomo.");
                return res;
            }

            totalBytes += outFile.getSize();
            wavNames.add (fileName);
        }

        if (! progress (1.0, utf8 ("Gravando mapa de tempo e marcadores...")))
        {
            outDir.deleteRecursively();
            res.message = utf8 ("Exportação cancelada.");
            return res;
        }

        const bool midiOk = writeMidi (d, outDir.getChildFile ("Mapa de tempo e marcadores.mid"), startSec, endSec);
        writeReadme (outDir.getChildFile ("LEIA-ME.txt"), d.name, label, sr, bits, wavNames);

        res.ok = true;
        res.message = utf8 ("Pasta criada em:\n") + outDir.getFullPathName() + "\n\n"
                      + juce::String ((int) wavNames.size()) + utf8 (" faixa(s) exportada(s), ")
                      + juce::String ((double) totalBytes / (1024.0 * 1024.0), 0) + " MB.\n"
                      + (midiOk ? utf8 ("Arquivo MIDI com tempo e marcadores incluído.\n")
                                : utf8 ("Atenção: não foi possível criar o arquivo MIDI.\n"))
                      + (unreadableClips > 0 ? utf8 ("Atenção: ") + juce::String (unreadableClips) + utf8 (" clipe(s) não puderam ser lidos (arquivo ausente ou limite de arquivos abertos) e foram omitidos.\n") : juce::String())
                      + utf8 ("Leia o LEIA-ME.txt dessa pasta para ver como abrir no Cakewalk.");
        return res;
    }

    //==========================================================================
    inline void showMessage (const juce::String& title, const juce::String& text, bool warning)
    {
        auto* aw = new juce::AlertWindow (title, text,
                                          warning ? juce::AlertWindow::WarningIcon : juce::AlertWindow::InfoIcon);
        aw->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        aw->enterModalState (true, nullptr, true);   // apaga a janela sozinha ao fechar
    }

    // Roda a exportação em segundo plano, com janela de progresso e botão Cancelar.
    class ExportTask : public juce::ThreadWithProgressWindow
    {
    public:
        ExportTask (const Project::Data& dataToUse, const juce::File& parent,
                    double startSecToUse, double endSecToUse, const juce::String& labelToUse)
            : juce::ThreadWithProgressWindow (utf8 ("Exportando para o Cakewalk..."), true, true, 10000, utf8 ("Cancelar")),
              data (dataToUse), parentFolder (parent), startSec (startSecToUse), endSec (endSecToUse),
              label (labelToUse)
        {
        }

        void run() override
        {
            result = exportPackage (data, parentFolder, startSec, endSec, label,
                                    [this] (double p, const juce::String& msg)
                                    {
                                        setProgress (juce::jlimit (0.0, 1.0, p));
                                        setStatusMessage (msg);
                                        return ! threadShouldExit();
                                    });
        }

        void threadComplete (bool userPressedCancel) override
        {
            if (userPressedCancel)
            {
                showMessage (utf8 ("Exportar para o Cakewalk"), utf8 ("Exportação cancelada."), false);
                return;
            }

            showMessage (utf8 ("Exportar para o Cakewalk"), result.message, ! result.ok);
        }

    private:
        Project::Data data;   // cópia: a exportação não depende de a tela mudar
        juce::File parentFolder;
        double startSec = 0.0, endSec = 0.0;
        juce::String label;
        Result result;
    };
}
