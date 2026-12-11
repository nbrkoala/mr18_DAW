// Separação local (offline) com ONNX Runtime + HT-Demucs 6s embutido.
// Ver LocalStems.h para o contrato. Implementação só no macOS (o app é
// distribuído para macOS); em outras plataformas devolve erro explicativo.

#include "LocalStems.h"

#if defined(__APPLE__)
  #include <onnxruntime_cxx_api.h>
  #include <juce_audio_formats/juce_audio_formats.h>
  #include <algorithm>
  #include <chrono>
  #include <cmath>
  #include <cstddef>
  #include <thread>
  #if JUCE_MAC
    #include <sys/sysctl.h>
  #endif
#endif

namespace LocalStems
{

juce::String modelDisplayName()
{
    return "HT-Demucs 6s";
}

juce::File bundledModelPath()
{
    const juce::String fileName = "htdemucs_6s_fp16weights.onnx";

    std::vector<juce::File> candidates;

    const juce::String envPath = juce::SystemStats::getEnvironmentVariable ("MR18_LOCAL_STEMS_MODEL", juce::String());
    if (envPath.isNotEmpty())
        candidates.push_back (juce::File (envPath));

    const juce::File exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    const juce::File contentsDir = exe.getParentDirectory().getParentDirectory();
    candidates.push_back (contentsDir.getChildFile ("Resources/Models").getChildFile (fileName));
    candidates.push_back (exe.getParentDirectory().getChildFile ("Models").getChildFile (fileName));

    const juce::File cwd = juce::File::getCurrentWorkingDirectory();
    candidates.push_back (cwd.getChildFile ("Models").getChildFile (fileName));
    candidates.push_back (cwd.getChildFile ("Source/Models").getChildFile (fileName));

    for (const auto& c : candidates)
        if (c.existsAsFile())
            return c;

    return candidates.empty() ? juce::File (fileName) : candidates[0];
}

bool modelAvailable (juce::String& errorOut)
{
    const juce::File model = bundledModelPath();
    if (model.existsAsFile() && model.getSize() >= 100000000)
        return true;

    errorOut = juce::String::fromUTF8 ("O modelo de separação local (HT-Demucs 6s, 136 MB) não foi encontrado no pacote do app.\nEsperado em: ")
             + model.getFullPathName()
             + juce::String::fromUTF8 ("\nReinstale o app pelo pacote de campo.");
    return false;
}

#if !defined(__APPLE__)

bool separate (const juce::File&, const juce::File&, ProgressFn, std::atomic<bool>*,
               std::vector<StemResult>&, juce::String& errorOut)
{
    errorOut = juce::String::fromUTF8 ("A separação local está disponível somente no macOS.");
    return false;
}

#else

namespace
{
    constexpr int kSampleRate = 44100;
    constexpr int kSegment = 343980;              // 7,8 s @ 44,1 kHz (contrato do modelo)
    constexpr int kOverlap = kSegment / 4;        // 25% de sobreposição
    constexpr int kStride = kSegment - kOverlap;
    constexpr int kNumStems = 6;

    const char* const kStemKeys[kNumStems] = { "drums", "bass", "other", "vocals", "guitar", "piano" };
    // Nomes de faixa em português (ASCII de propósito: são rótulos internos estáveis).
    const char* const kTrackNames[kNumStems] = { "Bateria", "Baixo", "Outros", "Voz", "Guitarra", "Piano" };

    int physicalCoreCount()
    {
      #if JUCE_MAC
        int n = 0;
        size_t size = sizeof (n);
        if (sysctlbyname ("hw.physicalcpu", &n, &size, nullptr, 0) == 0 && n > 0)
            return juce::jmin (32, juce::jmax (1, n));
      #endif
        const unsigned hc = std::thread::hardware_concurrency();
        const int half = hc > 0 ? (int) (hc / 2) : 2;
        return juce::jmin (32, juce::jmax (1, half));
    }

    // Reamostragem polifásica (seno/sinc com janela de Hann, 1024 fases x 64 taps),
    // normalizada por fase. Só é usada quando o arquivo não está em 44,1 kHz.
    void resampleChannel (const std::vector<float>& in, double inSr, double outSr,
                          std::vector<float>& out)
    {
        out.clear();
        if (in.empty())
            return;
        if (std::abs (inSr - outSr) < 0.25)
        {
            out = in;
            return;
        }

        const double ratio = inSr / outSr;                       // amostras de entrada por saída
        const double cutoff = std::min (1.0, outSr / inSr);      // anti-alias ao reduzir
        const int64_t outLen = (int64_t) std::llround ((double) in.size() / ratio);
        out.assign ((size_t) outLen, 0.0f);

        constexpr int phases = 1024;
        constexpr int half = 32;
        constexpr int taps = half * 2;
        constexpr double span = (double) half;

        static thread_local std::vector<float> table;
        static thread_local double tableCutoff = -1.0;
        if (table.empty() || std::abs (tableCutoff - cutoff) > 1e-9)
        {
            table.assign ((size_t) phases * taps, 0.0f);
            const double pi = 3.141592653589793;
            for (int p = 0; p < phases; ++p)
            {
                const double frac = (double) p / (double) phases;
                double sum = 0.0;
                for (int j = 0; j < taps; ++j)
                {
                    const double d = (double) (j - half) - frac;
                    double kernel = 0.0;
                    if (std::abs (d) < span)
                    {
                        const double hann = 0.5 + 0.5 * std::cos (pi * d / span);
                        kernel = (std::abs (d) < 1e-9)
                                   ? cutoff * hann
                                   : std::sin (pi * cutoff * d) / (pi * d) * hann;
                    }
                    table[(size_t) p * (size_t) taps + (size_t) j] = (float) kernel;
                    sum += kernel;
                }
                if (std::abs (sum) > 1e-12)
                    for (int j = 0; j < taps; ++j)
                        table[(size_t) p * (size_t) taps + (size_t) j] = (float) (table[(size_t) p * (size_t) taps + (size_t) j] / sum);
            }
            tableCutoff = cutoff;
        }

        const int64_t inLen = (int64_t) in.size();
        for (int64_t i = 0; i < outLen; ++i)
        {
            const double x = (double) i * ratio;
            const int64_t base = (int64_t) std::floor (x);
            const double frac = x - (double) base;
            int phase = (int) std::lround (frac * (double) phases) % phases;
            if (phase < 0) phase += phases;
            const float* row = &table[(size_t) phase * taps];
            double acc = 0.0;
            for (int j = 0; j < taps; ++j)
            {
                const int64_t idx = base - half + j;
                if (idx >= 0 && idx < inLen)
                    acc += (double) in[(size_t) idx] * (double) row[j];
            }
            out[(size_t) i] = (float) acc;
        }
    }

    void emit (const ProgressFn& fn, const juce::String& phase, int chunk, int totalChunks,
               double elapsedSec, double fraction)
    {
        if (fn)
            fn (Progress { phase, chunk, totalChunks, elapsedSec, fraction });
    }
} // namespace

bool separate (const juce::File& input, const juce::File& outDir,
               ProgressFn onProgress, std::atomic<bool>* cancelled,
               std::vector<StemResult>& out, juce::String& errorOut)
{
    out.clear();
    errorOut.clear();

    try
    {
        const auto t0 = std::chrono::steady_clock::now();
        auto elapsed = [&t0] { return std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count(); };
        auto isCancelled = [&cancelled] { return cancelled != nullptr && cancelled->load(); };

        juce::String modelError;
        if (! modelAvailable (modelError))
        {
            errorOut = modelError;
            return false;
        }
        const juce::File modelPath = bundledModelPath();

        if (! input.existsAsFile())
        {
            errorOut = juce::String::fromUTF8 ("Não consegui ler o arquivo de áudio: ") + input.getFileName();
            return false;
        }

        //---- Leitura do áudio (2 primeiros canais, taxa nativa) ----
        juce::AudioFormatManager formatManager;
        formatManager.registerBasicFormats();
      #if JUCE_MAC
        formatManager.registerFormat (new juce::CoreAudioFormat(), true);
      #endif

        std::unique_ptr<juce::AudioFormatReader> reader (formatManager.createReaderFor (input));
        if (reader == nullptr || reader->lengthInSamples <= 0)
        {
            errorOut = juce::String::fromUTF8 ("Não consegui ler o arquivo de áudio: ") + input.getFileName();
            return false;
        }

        const double srcSr = reader->sampleRate > 0.0 ? reader->sampleRate : 48000.0;
        const int numCh = juce::jmax (1, (int) reader->numChannels);
        const int64_t totalIn = reader->lengthInSamples;

        std::vector<float> ch0;
        std::vector<float> ch1;
        ch0.resize ((size_t) totalIn);
        ch1.resize ((size_t) totalIn);

        {
            constexpr int block = 65536;
            juce::AudioBuffer<float> buf (numCh, block);
            int64_t pos = 0;
            while (pos < totalIn)
            {
                if (isCancelled())
                {
                    errorOut = juce::String::fromUTF8 ("Cancelado pelo usuário.");
                    return false;
                }
                const int n = (int) std::min<int64_t> (block, totalIn - pos);
                reader->read (&buf, 0, n, pos, true, true);
                const float* r0 = buf.getReadPointer (0);
                const float* r1 = numCh > 1 ? buf.getReadPointer (1) : r0;
                std::copy (r0, r0 + n, ch0.begin() + (std::ptrdiff_t) pos);
                std::copy (r1, r1 + n, ch1.begin() + (std::ptrdiff_t) pos);
                pos += n;
            }
        }
        reader.reset();

        //---- Para 44,1 kHz estéreo ----
        std::vector<float> left, right;
        resampleChannel (ch0, srcSr, (double) kSampleRate, left);
        if (numCh > 1)
            resampleChannel (ch1, srcSr, (double) kSampleRate, right);
        else
            right = left;
        ch0.clear(); ch0.shrink_to_fit();
        ch1.clear(); ch1.shrink_to_fit();

        const int64_t totalLen = (int64_t) left.size();
        if (totalLen <= 0)
        {
            errorOut = juce::String::fromUTF8 ("O arquivo de áudio está vazio.");
            return false;
        }

        //---- Sessão ONNX ----
        emit (onProgress, juce::String::fromUTF8 ("Carregando o modelo de separação..."), 0, 0, elapsed(), -1.0);

        Ort::Env env (ORT_LOGGING_LEVEL_WARNING, "MR18LocalStems");
        Ort::SessionOptions options;
        options.SetGraphOptimizationLevel (GraphOptimizationLevel::ORT_ENABLE_ALL);
        options.SetIntraOpNumThreads (physicalCoreCount());
        options.SetInterOpNumThreads (1);

        Ort::Session session (env, modelPath.getFullPathName().toRawUTF8(), options);

        if (isCancelled())
        {
            errorOut = juce::String::fromUTF8 ("Cancelado pelo usuário.");
            return false;
        }

        std::vector<std::string> inNameStorage, outNameStorage;
        std::vector<const char*> inNames, outNames;
        for (size_t i = 0; i < session.GetInputCount(); ++i)
        {
            auto name = session.GetInputNameAllocated (i, Ort::AllocatorWithDefaultOptions());
            inNameStorage.emplace_back (name.get());
        }
        for (size_t i = 0; i < session.GetOutputCount(); ++i)
        {
            auto name = session.GetOutputNameAllocated (i, Ort::AllocatorWithDefaultOptions());
            outNameStorage.emplace_back (name.get());
        }
        if (inNameStorage.empty() || outNameStorage.empty())
        {
            errorOut = juce::String::fromUTF8 ("O modelo embutido tem entrada/saída inesperada.");
            return false;
        }
        for (const auto& s : inNameStorage) inNames.push_back (s.c_str());
        for (const auto& s : outNameStorage) outNames.push_back (s.c_str());

        //---- Buffers de acumulação (overlap-add com divisão pelos pesos) ----
        const int totalChunks = (int) juce::jmax<int64_t> (1, (totalLen + kStride - 1) / kStride);
        std::vector<float> accum ((size_t) kNumStems * 2 * (size_t) totalLen, 0.0f);
        std::vector<float> weight ((size_t) totalLen, 0.0f);

        std::vector<float> window ((size_t) kSegment, 1.0f);
        {
            const int transition = kOverlap;
            for (int i = 0; i < transition; ++i)
            {
                const float f = transition > 1 ? (float) i / (float) (transition - 1) : 1.0f;
                window[(size_t) i] = f;
                window[(size_t) (kSegment - 1 - i)] = f;
            }
        }

        Ort::MemoryInfo memoryInfo = Ort::MemoryInfo::CreateCpu (OrtArenaAllocator, OrtMemTypeDefault);
        const std::vector<int64_t> inputShape { 1, 2, kSegment };
        std::vector<float> chunkIn ((size_t) 2 * kSegment, 0.0f);

        // Tempo só da separação (sem o carregamento do modelo): a previsão
        // de término fica realista já no primeiro bloco.
        const auto tSep = std::chrono::steady_clock::now();
        auto elapsedSep = [&tSep] { return std::chrono::duration<double> (std::chrono::steady_clock::now() - tSep).count(); };

        emit (onProgress, juce::String::fromUTF8 ("Separando..."), 0, totalChunks, 0.0, 0.0);

        for (int chunk = 0; chunk < totalChunks; ++chunk)
        {
            if (isCancelled())
            {
                errorOut = juce::String::fromUTF8 ("Cancelado pelo usuário.");
                return false;
            }

            const int64_t start = (int64_t) chunk * kStride;
            const int64_t chunkLen = std::min<int64_t> (kSegment, totalLen - start);

            std::fill (chunkIn.begin(), chunkIn.end(), 0.0f);
            std::copy (left.begin() + (std::ptrdiff_t) start, left.begin() + (std::ptrdiff_t) (start + chunkLen),
                       chunkIn.begin());
            std::copy (right.begin() + (std::ptrdiff_t) start, right.begin() + (std::ptrdiff_t) (start + chunkLen),
                       chunkIn.begin() + kSegment);

            Ort::Value inputTensor = Ort::Value::CreateTensor<float> (memoryInfo, chunkIn.data(), chunkIn.size(),
                                                                      inputShape.data(), inputShape.size());
            auto outputs = session.Run (Ort::RunOptions { nullptr }, inNames.data(), &inputTensor, 1,
                                        outNames.data(), 1);

            const auto shape = outputs[0].GetTensorTypeAndShapeInfo().GetShape();
            if (shape.size() != 4 || shape[0] != 1 || shape[1] != kNumStems || shape[2] != 2 || shape[3] != kSegment)
            {
                errorOut = juce::String::fromUTF8 ("Saída inesperada do modelo de separação.");
                return false;
            }
            const float* stems = outputs[0].GetTensorData<float>();

            for (int s = 0; s < kNumStems; ++s)
            {
                for (int c = 0; c < 2; ++c)
                {
                    const float* src = stems + ((size_t) s * 2 + (size_t) c) * (size_t) kSegment;
                    float* dst = accum.data() + ((size_t) s * 2 + (size_t) c) * (size_t) totalLen + (size_t) start;
                    for (int64_t j = 0; j < chunkLen; ++j)
                    {
                        const float v = src[j];
                        if (! std::isfinite (v))
                        {
                            errorOut = juce::String::fromUTF8 ("O modelo de separação devolveu valores inválidos.");
                            return false;
                        }
                        dst[j] += v * window[(size_t) j];
                    }
                }
            }
            for (int64_t j = 0; j < chunkLen; ++j)
                weight[(size_t) (start + j)] += window[(size_t) j];

            emit (onProgress, juce::String::fromUTF8 ("Separando..."), chunk + 1, totalChunks,
                  elapsedSep(), (double) (chunk + 1) / (double) totalChunks);
        }

        left.clear(); left.shrink_to_fit();
        right.clear(); right.shrink_to_fit();

        for (size_t i = 0; i < (size_t) totalLen; ++i)
        {
            const float w = juce::jmax (1e-8f, weight[i]);
            const float inv = 1.0f / w;
            for (int sc = 0; sc < kNumStems * 2; ++sc)
                accum[(size_t) sc * (size_t) totalLen + i] *= inv;
        }
        weight.clear(); weight.shrink_to_fit();

        //---- Gravação dos WAVs (float 32 bits, 44,1 kHz, estéreo) ----
        emit (onProgress, juce::String::fromUTF8 ("Gravando as faixas separadas..."), totalChunks, totalChunks,
              elapsed(), 1.0);

        outDir.createDirectory();
        juce::WavAudioFormat wavFormat;
        juce::AudioBuffer<float> stereo (2, 65536);

        for (int s = 0; s < kNumStems; ++s)
        {
            if (isCancelled())
            {
                errorOut = juce::String::fromUTF8 ("Cancelado pelo usuário.");
                out.clear();
                return false;
            }

            const juce::File dest = outDir.getChildFile (juce::String (kStemKeys[s]) + ".wav");
            std::unique_ptr<juce::OutputStream> stream (dest.createOutputStream());
            if (stream == nullptr)
            {
                errorOut = juce::String::fromUTF8 ("Não consegui salvar a faixa ") + juce::String (kTrackNames[s]) + ".";
                out.clear();
                return false;
            }

            std::unique_ptr<juce::AudioFormatWriter> writer (
                wavFormat.createWriterFor (stream.release(), (double) kSampleRate, 2, 32, juce::StringPairArray(), 0));
            if (writer == nullptr)
            {
                errorOut = juce::String::fromUTF8 ("Não consegui salvar a faixa ") + juce::String (kTrackNames[s]) + ".";
                out.clear();
                return false;
            }

            const float* srcL = accum.data() + ((size_t) s * 2) * (size_t) totalLen;
            const float* srcR = accum.data() + ((size_t) s * 2 + 1) * (size_t) totalLen;
            int64_t pos = 0;
            while (pos < totalLen)
            {
                const int n = (int) std::min<int64_t> (65536, totalLen - pos);
                std::copy (srcL + pos, srcL + pos + n, stereo.getWritePointer (0));
                std::copy (srcR + pos, srcR + pos + n, stereo.getWritePointer (1));
                writer->writeFromAudioSampleBuffer (stereo, 0, n);
                pos += n;
            }
            writer.reset();

            out.push_back ({ dest, juce::String (kTrackNames[s]), juce::String (kStemKeys[s]) });
        }

        emit (onProgress, juce::String::fromUTF8 ("Concluído."), totalChunks, totalChunks, elapsed(), 1.0);
        return true;
    }
    catch (const Ort::Exception& e)
    {
        errorOut = juce::String::fromUTF8 ("Falha no modelo de separação local: ")
                 + juce::String (e.what());
        out.clear();
        return false;
    }
    catch (const std::bad_alloc&)
    {
        errorOut = juce::String::fromUTF8 ("Memória insuficiente para separar este arquivo. "
                                           "Tente uma música mais curta ou feche outros programas.");
        out.clear();
        return false;
    }
    catch (const std::exception& e)
    {
        errorOut = juce::String::fromUTF8 ("Falha na separação local: ") + juce::String (e.what());
        out.clear();
        return false;
    }
}

#endif // defined(__APPLE__)

} // namespace LocalStems
