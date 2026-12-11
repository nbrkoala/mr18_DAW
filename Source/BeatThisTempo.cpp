#include "BeatThisTempo.h"

#if defined(__APPLE__)

  #include <onnxruntime_cxx_api.h>
  #include <juce_audio_formats/juce_audio_formats.h>

  #include "MelSpectrogram.h"
  #include "InferenceProcessor.h"
  #include "DBNPostprocessor.h"

  #include <algorithm>
  #include <cmath>
  #include <cstring>
  #include <limits>
  #include <numeric>

#endif

namespace BeatThisTempo
{

juce::File bundledModelPath()
{
    const juce::String fileName = "beat_this.onnx";

    std::vector<juce::File> candidates;

    const juce::String envPath = juce::SystemStats::getEnvironmentVariable ("MR18_BEAT_THIS_MODEL", juce::String());
    if (envPath.isNotEmpty())
        candidates.push_back (juce::File (envPath));

    const juce::File exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    const juce::File contentsDir = exe.getParentDirectory().getParentDirectory();
    candidates.push_back (contentsDir.getChildFile ("Resources/Models").getChildFile (fileName));
    candidates.push_back (exe.getParentDirectory().getChildFile ("Models").getChildFile (fileName));

    const juce::File cwd = juce::File::getCurrentWorkingDirectory();
    candidates.push_back (cwd.getChildFile ("Source/Models").getChildFile (fileName));
    candidates.push_back (cwd.getChildFile ("Models").getChildFile (fileName));
    candidates.push_back (cwd.getChildFile (fileName));

    for (const auto& c : candidates)
        if (c.existsAsFile())
            return c;

    return candidates.empty() ? juce::File (fileName) : candidates[0];
}

bool modelAvailable (juce::String& errorOut)
{
    const juce::File model = bundledModelPath();
    if (model.existsAsFile() && model.getSize() >= 1000000)
        return true;

    errorOut = juce::String::fromUTF8 ("Modelo de andamento Beat This! não encontrado no pacote do app.\nEsperado em: ")
             + model.getFullPathName();
    return false;
}

#if !defined(__APPLE__)

Analysis analyzeFile (const juce::File&, std::atomic<bool>*, ProgressFn, int)
{
    Analysis out;
    out.error = juce::String::fromUTF8 ("Análise de andamento disponível somente no macOS.");
    return out;
}

#else

namespace
{
    constexpr int kTargetSampleRate = 22050;

    bool cancelledFlag (const std::atomic<bool>* cancelled)
    {
        return cancelled != nullptr && cancelled->load();
    }

    void report (const ProgressFn& fn, float fraction, const juce::String& status)
    {
        if (fn)
            fn (juce::jlimit (0.0f, 1.0f, fraction), status);
    }

    template <typename T>
    T medianOf (std::vector<T> v)
    {
        if (v.empty())
            return T {};
        std::sort (v.begin(), v.end());
        const size_t n = v.size();
        return n % 2 == 1 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) * T (0.5);
    }

    bool readMonoAudio (const juce::File& file, std::vector<float>& outMono, double& sourceRate, juce::String& errorOut)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();

        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr)
        {
            errorOut = juce::String::fromUTF8 ("Não consegui ler o áudio: ") + file.getFullPathName();
            return false;
        }

        sourceRate = reader->sampleRate > 0.0 ? reader->sampleRate : 48000.0;
        const int numChannels = (int) std::max<juce::uint32> (1, reader->numChannels);
        const juce::int64 totalFrames = reader->lengthInSamples;
        if (totalFrames <= 0)
        {
            errorOut = juce::String::fromUTF8 ("Arquivo de áudio vazio.");
            return false;
        }

        outMono.assign ((size_t) totalFrames, 0.0f);

        constexpr int chunk = 8192;
        juce::AudioBuffer<float> buf (numChannels, chunk);
        juce::int64 pos = 0;

        while (pos < totalFrames)
        {
            const int n = (int) std::min<juce::int64> (chunk, totalFrames - pos);
            buf.clear (0, n);
            reader->read (&buf, 0, n, pos, true, true);

            for (int i = 0; i < n; ++i)
            {
                float sum = 0.0f;
                for (int ch = 0; ch < numChannels; ++ch)
                    sum += buf.getSample (ch, i);
                outMono[(size_t) (pos + i)] = sum / (float) numChannels;
            }

            pos += n;
        }

        return true;
    }

    bool resampleTo22050 (const std::vector<float>& in, double inRate, std::vector<float>& out)
    {
        out.clear();
        if (in.empty())
            return false;

        if (std::abs (inRate - kTargetSampleRate) < 0.25)
        {
            out = in;
            return true;
        }

        const double speedRatio = inRate / (double) kTargetSampleRate;
        const int outLen = (int) std::max<int64_t> (1, (int64_t) std::llround ((double) in.size() / speedRatio));
        out.assign ((size_t) outLen, 0.0f);

        if (in.size() > (size_t) std::numeric_limits<int>::max())
            return false;

        juce::Interpolators::WindowedSinc interpolator;
        interpolator.reset();
        interpolator.process (speedRatio, in.data(), out.data(), outLen, (int) in.size(), 0);
        return true;
    }

    double detectFirstSustainedAudioSec (const std::vector<float>& in, double rate)
    {
        if (in.empty() || rate <= 0.0)
            return -1.0;

        const int hop = juce::jmax (1, (int) (rate / 100.0));
        const int win = juce::jmin ((int) in.size(), juce::jmax (1, (int) (rate * 0.023)));
        const int nFrames = (int) (in.size() > (size_t) win ? ((int) in.size() - win) / hop : 0);
        if (nFrames <= 0)
            return -1.0;

        std::vector<float> rms ((size_t) nFrames, 0.0f);
        float maxRms = 1.0e-9f;
        for (int i = 0; i < nFrames; ++i)
        {
            double sum = 0.0;
            const float* p = in.data() + (size_t) i * (size_t) hop;
            for (int j = 0; j < win; ++j)
                sum += (double) p[j] * p[j];
            rms[(size_t) i] = (float) std::sqrt (sum / (double) win);
            maxRms = std::max (maxRms, rms[(size_t) i]);
        }

        const int needSustainedFrames = juce::jmax (1, (int) (rate * 0.5 / hop));
        const float threshold = 0.05f * maxRms;
        for (int i = 0; i + needSustainedFrames < nFrames; ++i)
        {
            bool ok = true;
            for (int k = 0; k < needSustainedFrames; ++k)
                if (rms[(size_t) (i + k)] < threshold)
                {
                    ok = false;
                    break;
                }
            if (ok)
                return (double) (i * hop) / rate;
        }

        return -1.0;
    }

    double estimateGlobalBpm (const std::vector<double>& downbeats, int numerator, const std::vector<double>& beats)
    {
        const int n = juce::jmax (1, numerator);

        if (downbeats.size() >= 3)
        {
            std::vector<double> intervals;
            for (size_t i = 1; i < downbeats.size(); ++i)
                if (downbeats[i] > downbeats[i - 1])
                    intervals.push_back (downbeats[i] - downbeats[i - 1]);

            const double barDur = medianOf (intervals);
            if (barDur > 0.05)
                return juce::jlimit (30.0, 300.0, 60.0 * n / barDur);
        }

        if (beats.size() >= 3)
        {
            std::vector<double> intervals;
            for (size_t i = 1; i < beats.size(); ++i)
                if (beats[i] > beats[i - 1])
                    intervals.push_back (beats[i] - beats[i - 1]);

            const double beatDur = medianOf (intervals);
            if (beatDur > 0.02)
                return juce::jlimit (30.0, 300.0, 60.0 / beatDur);
        }

        return 0.0;
    }
} // namespace

Analysis analyzeFile (const juce::File& file, std::atomic<bool>* cancelled, ProgressFn progress, int numerator)
{
    Analysis out;

    if (! file.existsAsFile())
    {
        out.error = juce::String::fromUTF8 ("Arquivo não encontrado: ") + file.getFullPathName();
        return out;
    }

    juce::String modelError;
    if (! modelAvailable (modelError))
    {
        out.error = modelError;
        return out;
    }

    if (cancelledFlag (cancelled))
    {
        out.cancelled = true;
        out.error = juce::String::fromUTF8 ("Cancelado");
        return out;
    }

    try
    {
        report (progress, 0.02f, juce::String::fromUTF8 ("Carregando áudio..."));

        std::vector<float> sourceMono;
        double sourceRate = 48000.0;
        juce::String readError;
        if (! readMonoAudio (file, sourceMono, sourceRate, readError))
        {
            out.error = readError;
            return out;
        }

        out.sampleRate = sourceRate;
        out.durationSec = (double) sourceMono.size() / sourceRate;
        out.firstSustainedAudioSec = detectFirstSustainedAudioSec (sourceMono, sourceRate);

        if (cancelledFlag (cancelled))
        {
            out.cancelled = true;
            out.error = juce::String::fromUTF8 ("Cancelado");
            return out;
        }

        report (progress, 0.08f, juce::String::fromUTF8 ("Preparando espectrograma..."));
        std::vector<float> audio22050;
        if (! resampleTo22050 (sourceMono, sourceRate, audio22050))
        {
            out.error = juce::String::fromUTF8 ("Falha ao reamostrar o áudio.");
            return out;
        }

        MelSpectrogram spectComputer;
        auto spectrogram = spectComputer.compute (audio22050);
        if (spectrogram.empty())
        {
            out.error = juce::String::fromUTF8 ("Música curta demais para analisar.");
            return out;
        }

        if (cancelledFlag (cancelled))
        {
            out.cancelled = true;
            out.error = juce::String::fromUTF8 ("Cancelado");
            return out;
        }

        report (progress, 0.12f, juce::String::fromUTF8 ("Detectando batidas e downbeats...\nModelo Beat This! (offline)"));

        Ort::Env env (ORT_LOGGING_LEVEL_WARNING, "mr18_beat_this");
        Ort::SessionOptions sessionOptions;
        sessionOptions.SetInterOpNumThreads (1);
        sessionOptions.SetIntraOpNumThreads (2);
        sessionOptions.SetGraphOptimizationLevel (ORT_ENABLE_ALL);

        const juce::String modelPath = bundledModelPath().getFullPathName();
       #if defined(_WIN32)
        std::wstring modelPathW (modelPath.toWideCharPointer());
        Ort::Session session (env, modelPathW.c_str(), sessionOptions);
       #else
        Ort::Session session (env, modelPath.toRawUTF8(), sessionOptions);
       #endif

        InferenceProcessor processor (session, env);
        auto progressCallback = [&progress] (float p)
        {
            report (progress, 0.12f + p * 0.80f,
                    juce::String::fromUTF8 ("Detectando batidas e variações...\n") + juce::String ((int) std::round (p * 100.0f)) + "%");
        };

        auto logits = processor.process_spectrogram (spectrogram, cancelled, progressCallback);

        if (cancelledFlag (cancelled))
        {
            out.cancelled = true;
            out.error = juce::String::fromUTF8 ("Cancelado");
            return out;
        }

        report (progress, 0.94f, juce::String::fromUTF8 ("Organizando mapa de tempo..."));

        std::vector<double> beatLogits (logits.first.begin(), logits.first.end());
        std::vector<double> downbeatLogits (logits.second.begin(), logits.second.end());

        auto combined = DBNPostprocessor::logits_to_combined_act (beatLogits, downbeatLogits);

        DBNPostprocessor::Config cfg;
        cfg.beats_per_bar = { juce::jmax (1, numerator) };
        cfg.fps = 50;
        cfg.min_bpm = 55.0;
        cfg.max_bpm = 215.0;
        DBNPostprocessor dbn (cfg);
        auto dbnResult = dbn.process (combined);

        out.beats = dbnResult.times;
        out.beatCounts = dbnResult.beat_numbers;
        out.downbeats.clear();
        for (size_t i = 0; i < out.beats.size(); ++i)
            if (i < out.beatCounts.size() && out.beatCounts[i] == 1)
                out.downbeats.push_back (out.beats[i]);

        out.globalBpm = estimateGlobalBpm (out.downbeats, numerator, out.beats);
        out.ok = ! out.beats.empty() && out.globalBpm > 0.0;
        if (! out.ok)
            out.error = juce::String::fromUTF8 ("Não consegui encontrar um pulso estável.");

        if (cancelledFlag (cancelled))
        {
            out.ok = false;
            out.cancelled = true;
            out.error = juce::String::fromUTF8 ("Cancelado");
            return out;
        }

        report (progress, 1.0f, juce::String::fromUTF8 ("Análise concluída."));
        return out;
    }
    catch (const InferenceCancelled&)
    {
        out.ok = false;
        out.cancelled = true;
        out.error = juce::String::fromUTF8 ("Cancelado");
        return out;
    }
    catch (const Ort::Exception& e)
    {
        out.ok = false;
        out.error = juce::String::fromUTF8 ("Erro no Beat This! (ONNX): ") + e.what();
        return out;
    }
    catch (const std::exception& e)
    {
        out.ok = false;
        out.error = juce::String::fromUTF8 ("Erro ao analisar andamento: ") + e.what();
        return out;
    }
}

#endif
} // namespace BeatThisTempo
