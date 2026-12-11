#pragma once

// Detecção de BPM local: envelope de ataques (novelty) + autocorrelação.
// Sem dependência de FFT/dsp: o núcleo puro opera sobre amostras mono e pode
// ser testado fora do app (TEMPO_DETECTOR_NO_JUCE). O helper de arquivo usa
// leitores JUCE para medir qualquer formato que o app importe.

#include <algorithm>
#include <cmath>
#include <vector>

namespace TempoDetector
{
    // Envelope de ataques a ~100 fps a partir de áudio mono.
    // Energia por janela (RMS + ataque por diferença) -> fluxo positivo.
    inline std::vector<float> buildOnsetEnvelope (const std::vector<float>& mono, double sampleRate)
    {
        std::vector<float> env;
        if (mono.empty() || sampleRate <= 0.0)
            return env;

        const int hop = std::max (1, (int) std::round (sampleRate / 100.0)); // ~10 ms
        const int win = hop * 2;
        env.reserve (mono.size() / (size_t) hop + 1);

        double prevEnergy = 0.0;
        double smooth = 0.0;

        for (size_t start = 0; start < mono.size(); start += (size_t) hop)
        {
            const size_t end = std::min (mono.size(), start + (size_t) win);
            double sumSq = 0.0, sumDiff = 0.0;
            float prev = 0.0f;
            bool first = true;

            for (size_t i = start; i < end; ++i)
            {
                const float s = mono[i];
                sumSq += (double) s * (double) s;
                if (! first)
                    sumDiff += std::abs ((double) s - (double) prev);
                prev = s;
                first = false;
            }

            const double n = (double) std::max<size_t> (1, end - start);
            const double energy = std::sqrt (sumSq / n) + 0.5 * (sumDiff / n);
            smooth = 0.5 * smooth + 0.5 * energy;

            const double flux = std::max (0.0, smooth - prevEnergy);
            prevEnergy = smooth;
            env.push_back ((float) flux);
        }

        return env;
    }

    // BPM preferido na faixa "musical" 70..180 (dobra/corta oitavas).
    inline double normalizeOctave (double bpm)
    {
        if (! (bpm > 0.0) || ! std::isfinite (bpm))
            return 0.0;

        while (bpm < 70.0)
            bpm *= 2.0;
        while (bpm > 180.0)
            bpm /= 2.0;

        return bpm;
    }

    // Autocorrelação do envelope: pico no período do ataque dominante.
    // Retorna 0 se não houver periodicidade confiável. fps = taxa do envelope.
    inline double detectBpmFromEnvelope (const std::vector<float>& envIn, double fps)
    {
        if (envIn.size() < 200 || fps <= 0.0)
            return 0.0;

        // Limita a análise aos primeiros ~4 min (8000+ frames bastam e é rápido).
        const size_t maxFrames = (size_t) std::round (fps * 240.0);
        const size_t n = std::min (envIn.size(), maxFrames);

        double mean = 0.0;
        for (size_t i = 0; i < n; ++i)
            mean += envIn[i];
        mean /= (double) n;

        std::vector<double> x (n);
        double var = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            x[i] = (double) envIn[i] - mean;
            var += x[i] * x[i];
        }

        if (var <= 1.0e-12)
            return 0.0;

        const int minLag = std::max (2, (int) std::round (fps * 60.0 / 240.0)); // 240 BPM
        const int maxLag = std::min ((int) n - 1, (int) std::round (fps * 60.0 / 40.0)); // 40 BPM
        if (maxLag <= minLag)
            return 0.0;

        int bestLag = -1;
        double bestVal = -1.0e300;
        std::vector<double> scores ((size_t) (maxLag - minLag + 1), 0.0);

        for (int lag = minLag; lag <= maxLag; ++lag)
        {
            double s = 0.0;
            const int count = (int) n - lag;
            for (int i = 0; i < count; ++i)
                s += x[(size_t) i] * x[(size_t) (i + lag)];

            s /= (double) count;
            scores[(size_t) (lag - minLag)] = s;

            if (s > bestVal)
            {
                bestVal = s;
                bestLag = lag;
            }
        }

        if (bestLag < 0 || bestVal <= 0.0)
            return 0.0;

        // O dobro do período tem autocorrelação quase igual (sinal periódico):
        // prefere o MENOR lag forte (>= 92% do pico) para não cair em meio-tempo.
        const double threshold = 0.92 * bestVal;
        for (int lag = minLag; lag <= maxLag; ++lag)
        {
            if (scores[(size_t) (lag - minLag)] >= threshold)
            {
                bestLag = lag;
                break;
            }
        }

        // Refinamento parabólico do pico (precisão sub-frame).
        double lagRefined = (double) bestLag;
        const int bi = bestLag - minLag;
        if (bi > 0 && bi + 1 < (int) scores.size())
        {
            const double a = scores[(size_t) (bi - 1)], b = scores[(size_t) bi], c = scores[(size_t) (bi + 1)];
            const double denom = a - 2.0 * b + c;
            if (std::abs (denom) > 1.0e-18)
            {
                const double shift = 0.5 * (a - c) / denom;
                if (std::abs (shift) <= 1.0)
                    lagRefined += shift;
            }
        }

        if (lagRefined <= 0.0)
            return 0.0;

        return normalizeOctave (fps * 60.0 / lagRefined);
    }

    // Núcleo puro: amostras mono + taxa -> BPM (0 = não detectado).
    inline double detectBpm (const std::vector<float>& mono, double sampleRate)
    {
        auto env = buildOnsetEnvelope (mono, sampleRate);
        const double fps = sampleRate / std::max (1, (int) std::round (sampleRate / 100.0));
        return detectBpmFromEnvelope (env, fps);
    }
} // namespace TempoDetector

#ifndef TEMPO_DETECTOR_NO_JUCE
 #include <juce_audio_formats/juce_audio_formats.h>
 #include <juce_gui_basics/juce_gui_basics.h>

namespace TempoDetector
{
    inline juce::AudioFormatManager& sharedFormatManager()
    {
        static juce::AudioFormatManager fm;
        static bool registered = false;
        if (! registered)
        {
            fm.registerBasicFormats();
           #if JUCE_MAC
            fm.registerFormat (new juce::CoreAudioFormat(), true);
           #endif
            registered = true;
        }
        return fm;
    }

    // Lê o arquivo (até 5 min), mistura para mono e detecta. 0 = falhou.
    inline double detectBpmInFile (const juce::File& file, double maxSeconds = 300.0)
    {
        auto* reader = sharedFormatManager().createReaderFor (file);
        if (reader == nullptr)
            return 0.0;

        std::unique_ptr<juce::AudioFormatReader> scoped (reader);
        const double sr = reader->sampleRate > 0.0 ? reader->sampleRate : 48000.0;
        const int numCh = std::max (1, (int) reader->numChannels);
        const juce::int64 maxSamples = (juce::int64) std::round (sr * std::max (1.0, maxSeconds));
        const juce::int64 total = std::min<juce::int64> (reader->lengthInSamples, maxSamples);

        if (total <= 0)
            return 0.0;

        std::vector<float> mono;
        mono.reserve ((size_t) total);

        juce::AudioBuffer<float> buf (numCh, 65536);
        juce::int64 pos = 0;

        while (pos < total)
        {
            const int n = (int) std::min<juce::int64> (total - pos, 65536);
            reader->read (&buf, 0, n, pos, true, true);

            for (int i = 0; i < n; ++i)
            {
                float s = 0.0f;
                for (int ch = 0; ch < numCh; ++ch)
                    s += buf.getSample (ch, i);
                mono.push_back (s / (float) numCh);
            }

            pos += n;
        }

        return detectBpm (mono, sr);
    }
} // namespace TempoDetector
#endif
