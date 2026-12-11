#pragma once

// Separação local de stems neste Mac (offline, sem nuvem e sem token).
// Motor: ONNX Runtime (CPU) + modelo HT-Demucs 6s em ONNX (fp16 weights)
// embutido no pacote do app (Contents/Resources/Models/).
// Contrato do modelo: entrada "mix" float32 [1,2,343980] @44,1 kHz;
// saída "stems" float32 [1,6,2,343980] na ordem drums, bass, other,
// vocals, guitar, piano. Sobreposição de 25% com janela triangular e
// divisão pela soma dos pesos (mesmo esquema do Demucs de referência).
// A implementação (LocalStems.cpp) roda em thread separada; os callbacks
// de progresso são chamados a partir da thread trabalhadora.

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <vector>

namespace LocalStems
{
    struct StemResult
    {
        juce::File file;
        juce::String trackName;   // "Bateria", "Baixo", "Outros", "Voz", "Guitarra", "Piano"
        juce::String stemKey;     // "drums", "bass", "other", "vocals", "guitar", "piano"
    };

    struct Progress
    {
        juce::String phase;       // "Carregando o modelo..." | "Separando..." | "Gravando..."
        int chunk = 0;            // bloco atual (1-based); 0 = fora da separação
        int totalChunks = 0;
        double elapsedSec = 0.0;
        double fraction = -1.0;   // 0..1; -1 = indeterminado
    };

    using ProgressFn = std::function<void (const Progress&)>;

    // Caminho do modelo embutido (procura no bundle e, em desenvolvimento,
    // nas pastas usuais do projeto). Devolve o caminho do bundle se nada for achado.
    juce::File bundledModelPath();

    // true se o modelo embutido existe e tem tamanho plausível.
    bool modelAvailable (juce::String& errorOut);

    juce::String modelDisplayName();   // "HT-Demucs 6s"

    // Separa `input` (qualquer formato legível) em WAVs float em `outDir`.
    // Bloqueante: chamar numa thread trabalhadora. `cancelled` (pode ser
    // nulo) é consultado entre blocos. Em sucesso, `out` tem 6 itens na
    // ordem drums, bass, other, vocals, guitar, piano.
    bool separate (const juce::File& input, const juce::File& outDir,
                   ProgressFn onProgress, std::atomic<bool>* cancelled,
                   std::vector<StemResult>& out, juce::String& errorOut);
} // namespace LocalStems
