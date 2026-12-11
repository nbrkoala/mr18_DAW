#pragma once

// Beat This! tempo/downbeat analysis. Native offline inference; no Python/ffmpeg.
// The heavy work is blocking and must run on a worker thread.

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <vector>

namespace BeatThisTempo
{
    struct Analysis
    {
        bool ok = false;
        bool cancelled = false;
        juce::String error;

        double durationSec = 0.0;
        double sampleRate = 0.0;
        double globalBpm = 0.0;
        double firstSustainedAudioSec = -1.0;   // first sustained audible region, if detectable

        // Beat This output: seconds from the start of the original file.
        std::vector<double> beats;
        std::vector<int> beatCounts;      // 1 = downbeat, 2..numerator = other beats
        std::vector<double> downbeats;   // subset of `beats` with count == 1
    };

    using ProgressFn = std::function<void (float fraction, const juce::String& status)>;

    // Finds the embedded Beat This! ONNX model.
    juce::File bundledModelPath();

    bool modelAvailable (juce::String& errorOut);

    // Analyse `file`. `numerator` configures bars per downbeat (usually 4).
    // `cancelled`, when non-null, is checked between inference chunks.
    Analysis analyzeFile (const juce::File& file,
                          std::atomic<bool>* cancelled = nullptr,
                          ProgressFn progress = ProgressFn(),
                          int numerator = 4);
} // namespace BeatThisTempo
