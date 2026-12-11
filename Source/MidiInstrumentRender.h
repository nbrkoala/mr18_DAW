#pragma once

#include "AtomicFile.h"
#include "MidiRender.h"
#include "Project.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_core/juce_core.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cmath>
#include <memory>
#include <mutex>
#include <vector>

// Offline VSTi/AU instrument rendering. Original MIDI/audio/mixer unchanged.
// `instrument` is any JUCE instrument `PluginDescription`; output stereo WAV.
namespace MidiInstrumentRender
{
    inline bool createInstrumentInstance (juce::AudioPluginFormatManager& formats,
                                          const juce::PluginDescription& instrument,
                                          double sampleRate,
                                          int blockSize,
                                          std::unique_ptr<juce::AudioPluginInstance>& instanceOut,
                                          juce::String& errorOut,
                                          int /*timeoutMs*/ = 15000)
    {
        instanceOut = formats.createPluginInstance (instrument, sampleRate, blockSize, errorOut);
        if (instanceOut == nullptr)
        {
            if (errorOut.isEmpty()) errorOut = "Não foi possível abrir instrumento.";
            return false;
        }
        return true;
    }

    inline bool renderToTmpWav (juce::AudioPluginInstance& instance,
                                const Project::Data& data,
                                int trackIndex,
                                double startSec,
                                double endSec,
                                const juce::File& tmp,
                                double sampleRateIn = 0.0,
                                int bits = 24,
                                int blockSize = 512,
                                double tailSec = 1.0,
                                juce::String* errorOut = nullptr)
    {
        startSec = juce::jmax (0.0, startSec);
        endSec = juce::jmax (startSec, endSec);
        if (endSec <= startSec)
        {
            if (errorOut) *errorOut = "Intervalo vazio.";
            return false;
        }

        const double sampleRate = sampleRateIn > 0.0 ? sampleRateIn : (data.sampleRate > 0.0 ? data.sampleRate : 48000.0);
        const int safeBlock = juce::jlimit (64, 32768, blockSize);
        const juce::int64 numSamples = (juce::int64) std::ceil ((endSec - startSec) * sampleRate);
        if (numSamples <= 0 || numSamples > 0x3fffffff)
        {
            if (errorOut) *errorOut = "Intervalo grande demais.";
            return false;
        }

        const juce::int64 processSamples = numSamples + (juce::int64) std::ceil (juce::jmax (0.0, tailSec) * sampleRate);

        instance.setPlayConfigDetails (0, 2, sampleRate, safeBlock);
        instance.prepareToPlay (sampleRate, safeBlock);
        instance.setNonRealtime (true);
        instance.releaseResources();
        instance.prepareToPlay (sampleRate, safeBlock);

        auto events = MidiRender::renderMidiRangeForTrack (data, trackIndex, startSec, endSec, sampleRate, (int) numSamples);
        std::stable_sort (events.begin(), events.end(), MidiRender::eventOrderingBefore);

        const int renderChannels = juce::jmax (2, instance.getTotalNumOutputChannels());
        juce::AudioBuffer<float> block (renderChannels, safeBlock);
        juce::MidiBuffer midi;

        if (tmp.existsAsFile() && ! tmp.deleteFile())
        {
            if (errorOut) *errorOut = "Não foi possível preparar output temporário.";
            instance.releaseResources();
            return false;
        }
        tmp.getParentDirectory().createDirectory();

        std::unique_ptr<juce::FileOutputStream> stream (new juce::FileOutputStream (tmp));
        if (stream->failedToOpen())
        {
            if (errorOut) *errorOut = "Não foi possível criar WAV temporário.";
            tmp.deleteFile();
            instance.releaseResources();
            return false;
        }

        juce::WavAudioFormat wav;
        const int safeBits = (bits == 16 || bits == 32) ? bits : 24;
        std::unique_ptr<juce::AudioFormatWriter> writer (
            wav.createWriterFor (stream.get(), sampleRate, 2, safeBits, {}, 0));
        if (writer == nullptr)
        {
            if (errorOut) *errorOut = "Não foi possível criar WAV writer.";
            tmp.deleteFile();
            instance.releaseResources();
            return false;
        }
        stream.release();

        size_t eventIndex = 0;
        const juce::int64 outputLimit = numSamples;

        for (juce::int64 pos = 0; pos < processSamples; pos += safeBlock)
        {
            const int n = (int) juce::jmin<juce::int64> (safeBlock, processSamples - pos);
            block.setSize (renderChannels, n, false, true, true);
            block.clear();
            midi.clear();

            while (eventIndex < events.size() && events[eventIndex].samplePos < pos + n)
            {
                const auto& ev = events[eventIndex];
                if (ev.samplePos >= pos && ev.samplePos < pos + n && ev.message.getRawDataSize() > 0)
                {
                    const int offset = juce::jlimit (0, n - 1, ev.samplePos - (int) pos);
                    midi.addEvent (ev.message, offset);
                }
                ++eventIndex;
            }

            instance.processBlock (block, midi);

            const int copyN = pos < outputLimit
                                  ? (int) juce::jmin<juce::int64> (n, outputLimit - pos)
                                  : 0;
            if (copyN > 0)
            {
                juce::AudioBuffer<float> writeBlock (2, copyN); writeBlock.clear();
                const float* in0 = block.getReadPointer (0);
                const float* in1 = block.getNumChannels() >= 2 ? block.getReadPointer (1) : in0;

                for (int i = 0; i < copyN; ++i)
                {
                    writeBlock.setSample (0, i, in0[i]);
                    writeBlock.setSample (1, i, in1[i]);
                }

                if (! writer->writeFromAudioSampleBuffer (writeBlock, 0, copyN))
                {
                    if (errorOut) *errorOut = "Falha ao escrever WAV.";
                    writer.reset(); tmp.deleteFile(); instance.releaseResources(); return false;
                }
            }
        }

        // Panic + release resources; no project mutation.
        midi.clear();
        midi.addEvent (juce::MidiMessage::allNotesOff (1), 0);
        midi.addEvent (juce::MidiMessage::allSoundOff (1), 0);
        juce::AudioBuffer<float> silent (renderChannels, safeBlock); silent.clear();
        instance.processBlock (silent, midi);
        instance.releaseResources();
        writer.reset();

        if (! tmp.existsAsFile() || tmp.getSize() <= 44)
        {
            if (errorOut) *errorOut = "Output WAV incompleto.";
            tmp.deleteFile(); return false;
        }

        return true;
    }

    inline bool renderWav (const juce::File& destIn,
                           juce::AudioPluginFormatManager& formats,
                           const juce::PluginDescription& instrument,
                           const Project::Data& data,
                           int trackIndex,
                           double startSec,
                           double endSec,
                           double sampleRate = 0.0,
                           int bits = 24,
                           int blockSize = 512,
                           double tailSec = 1.0,
                           juce::String* errorOut = nullptr)
    {
        juce::File dest = destIn;
        if (! dest.hasFileExtension ("wav")) dest = dest.withFileExtension ("wav");
        const double sr = sampleRate > 0.0 ? sampleRate : (data.sampleRate > 0.0 ? data.sampleRate : 48000.0);

        std::unique_ptr<juce::AudioPluginInstance> instance;
        juce::String error;
        if (! createInstrumentInstance (formats, instrument, sr, blockSize, instance, error))
        {
            if (errorOut) *errorOut = error; return false;
        }

        if (! instrument.isInstrument)
        {
            if (errorOut) *errorOut = "Plugin selecionado não é instrumento/VSTi."; instance->releaseResources(); return false;
        }

        const juce::File tmp = dest.getSiblingFile (dest.getFileName() + ".tmp");
        if (! renderToTmpWav (*instance, data, trackIndex, startSec, endSec, tmp, sr, bits, blockSize, tailSec, &error))
        {
            if (errorOut) *errorOut = error; return false;
        }

        if (! AtomicFile::renameReplace (tmp, dest))
        {
            tmp.deleteFile(); if (errorOut) *errorOut = "Falha ao renomear output WAV."; return false;
        }

        return true;
    }
}
