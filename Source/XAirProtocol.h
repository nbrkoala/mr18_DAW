#pragma once

#include "Utf8Trans.h"
#include <juce_core/juce_core.h>
#include <atomic>
#include <vector>
#include <string>
#include <optional>
#include <cmath>
#include <cstring>
#include <cstdint>

// Camada pura de protocolo X Air / X32 / M32 OSC (sem socket I/O), portada de Python.
// PROBLEMA HONESTO: endianness de /meters (little neste código vs big-endian no PDF X Air)
// e /meters ,s vs ,si NÃO foram verificados na mesa. 
namespace XAirProtocol
{
    // ---------- helpers OSC ----------
    inline void pad4 (std::vector<uint8_t>& v) { while (v.size() % 4 != 0) v.push_back (0); }

    inline void addOscString (std::vector<uint8_t>& v, const std::string& s)
    {
        v.insert (v.end(), s.begin(), s.end());
        v.push_back (0);
        pad4 (v);
    }

    inline void addOscInt32BE (std::vector<uint8_t>& v, int32_t x)
    {
        uint8_t b[4] = { (uint8_t) ((x >> 24) & 0xff), (uint8_t) ((x >> 16) & 0xff),
                         (uint8_t) ((x >> 8) & 0xff),  (uint8_t) (x & 0xff) };
        v.insert (v.end(), b, b + 4);
    }

    // ---------- build_xinfo ----------
    inline std::vector<uint8_t> buildXinfo()
    {
        std::vector<uint8_t> v;
        addOscString (v, "/xinfo");
        addOscString (v, ",");
        return v;
    }

    // ---------- build_subscribe (Python: /meters ,s stream) ----------
    inline std::vector<uint8_t> buildSubscribe (const std::string& streamPath)
    {
        std::vector<uint8_t> v;
        addOscString (v, "/meters");
        addOscString (v, ",s");
        addOscString (v, streamPath);
        return v;
    }

    // X Air fw1.11 PDF: /meters ,si id int   (subscription id string + chnmeterid)
    inline std::vector<uint8_t> buildSubscribeXAir (const std::string& subscriptionId,
                                                    const std::string& meterPath,
                                                    int32_t chnmeterid = 0)
    {
        std::vector<uint8_t> v;
        addOscString (v, "/meters");
        addOscString (v, ",si");
        addOscString (v, subscriptionId);   // resulta no OSC address `id`
        addOscInt32BE (v, chnmeterid);
        (void) meterPath;
        return v;
    }

    // ---------- parse_xinfo ----------
    struct XInfo { std::string ip, name, model, firmware; };

    inline std::optional<XInfo> parseXinfo (const uint8_t* data, size_t len)
    {
        if (data == nullptr) return std::nullopt;
        const std::string packet ((const char*) data, len);
        if (packet.rfind ("/xinfo", 0) != 0) return std::nullopt;

        const size_t i = packet.find (",ssss");
        if (i == std::string::npos) return std::nullopt;

        size_t cursor = i + 8;   // ",ssss" pad4
        std::string fields[4];
        for (int k = 0; k < 4; ++k)
        {
            const size_t end = packet.find ('\x00', cursor);
            if (end == std::string::npos) return std::nullopt;
            fields[k] = packet.substr (cursor, end - cursor);
            cursor = (end + 4) & ~size_t (3);
            if (cursor > packet.size()) cursor = packet.size();
        }

        XInfo info { fields[0], fields[1], fields[2], fields[3] };

        // valida IPv4
        int parts = 0; std::string cur;
        for (size_t p = 0; p <= info.ip.size(); ++p)
        {
            const char c = p < info.ip.size() ? info.ip[p] : '.';
            if (c == '.')
            {
                if (cur.empty()) return std::nullopt;
                for (char d : cur) if (d < '0' || d > '9') return std::nullopt;
                const int v = std::stoi (cur);
                if (v < 0 || v > 255) return std::nullopt;
                ++parts; cur.clear();
            }
            else cur.push_back (c);
        }
        if (parts != 4) return std::nullopt;
        return info;
    }

    // ---------- parse_meters_blob ----------
    // Layout Python código usuário:
    //   '/meters/N' pad + ',b' pad + BE uint32 blob_size + LE uint32 N + N x LE int16 (dB*256)
    // int16 -> db=raw/256 clamp [-80,0] -> linear=10^(db/20).
    inline std::optional<std::vector<float>> parseMetersBlob (const uint8_t* data, size_t len, int maxChannels = 32)
    {
        if (data == nullptr) return std::nullopt;
        const std::string packet ((const char*) data, len);

        const size_t idx = packet.find (std::string (",b\x00", 3));
        if (idx == std::string::npos) return std::nullopt;

        const size_t sizeOff = idx + 4;
        if (sizeOff + 4 > len) return std::nullopt;

        auto rdBE32 = [&] (size_t o) -> uint32_t
        {
            return ((uint32_t) data[o] << 24) | ((uint32_t) data[o + 1] << 16)
                 | ((uint32_t) data[o + 2] << 8) | (uint32_t) data[o + 3];
        };
        auto rdLE32 = [&] (size_t o) -> uint32_t
        {
            return (uint32_t) data[o] | ((uint32_t) data[o + 1] << 8)
                 | ((uint32_t) data[o + 2] << 16) | ((uint32_t) data[o + 3] << 24);
        };
        auto rdLE16 = [&] (size_t o) -> int16_t
        {
            return (int16_t) ((uint16_t) data[o] | ((uint16_t) data[o + 1] << 8));
        };

        const uint32_t blobSize = rdBE32 (sizeOff);
        const size_t blobOff = sizeOff + 4;
        if (blobOff + blobSize > len) return std::nullopt;
        if (blobSize < 4) return std::nullopt;

        uint32_t nMeters = rdLE32 (blobOff);
        if (nMeters > (uint32_t) maxChannels) nMeters = (uint32_t) maxChannels;
        if (4 + 2 * (size_t) nMeters > blobSize) return std::nullopt;

        std::vector<float> levels;
        levels.reserve (nMeters);
        for (uint32_t i = 0; i < nMeters; ++i)
        {
            const int16_t raw = rdLE16 (blobOff + 4 + 2 * i);
            float db = (float) raw / 256.0f;
            if (db < -80.0f) db = -80.0f;
            else if (db > 0.0f) db = 0.0f;
            levels.push_back (std::pow (10.0f, db / 20.0f));
        }
        return levels;
    }
}

// ---------- MeterSubscriber (peak-hold, history) ----------
class MeterSubscriber
{
public:
    static constexpr float kDefaultPeakDecay = 0.85f;   // ~30 dB/s @20 Hz
    static constexpr int   kDefaultHistoryLen = 100;    // ~5 s @20 Hz

    MeterSubscriber (int maxChannels = 16, float peakDecay = kDefaultPeakDecay, int historyLen = kDefaultHistoryLen)
        : maxCh (juce::jmax (1, maxChannels)), decay (peakDecay), histLen (juce::jmax (1, historyLen))
    {
        peaks.assign ((size_t) maxCh, 0.0f);
        history.assign ((size_t) maxCh, std::vector<float> ((size_t) histLen, 0.0f));
        historyPos.assign ((size_t) maxCh, 0);
    }

    void onPacket (const std::vector<float>& levelsIn)
    {
        std::vector<float> levels = levelsIn;
        levels.resize ((size_t) maxCh, 0.0f);
        if (levels.size() > (size_t) maxCh) levels.resize ((size_t) maxCh);

        const juce::SpinLock::ScopedLockType sl (lock);
        for (int i = 0; i < maxCh; ++i)
        {
            const size_t u = (size_t) i;
            peaks[u] = juce::jmax (peaks[u] * decay, levels[u]);
            history[u][(size_t) historyPos[u]] = peaks[u];
            historyPos[u] = (historyPos[u] + 1) % histLen;
        }
        lastPacketMs = juce::Time::getMillisecondCounter();
        gotPacket = true;
    }

    std::vector<float> getLevels() const
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        return peaks;
    }

    std::vector<float> getHistory (int channel) const
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        if (channel < 0 || channel >= maxCh) return {};
        // devolve em ordem temporal (mais antigo->novo)
        std::vector<float> out; out.reserve ((size_t) histLen);
        const auto& h = history[(size_t) channel];
        const int start = historyPos[(size_t) channel];
        for (int i = 0; i < histLen; ++i) out.push_back (h[(size_t) ((start + i) % histLen)]);
        return out;
    }

    int getLastPacketAgeMs() const
    {
        if (! gotPacket.load()) return -1;
        return (int) (juce::Time::getMillisecondCounter() - lastPacketMs.load());
    }

    bool isConnected() const { return gotPacket.load() && getLastPacketAgeMs() >= 0; }

private:
    int maxCh, histLen;
    float decay;
    mutable juce::SpinLock lock;
    std::vector<float> peaks;
    std::vector<std::vector<float>> history;
    std::vector<int> historyPos;
    std::atomic<uint32_t> lastPacketMs { 0 };
    std::atomic<bool> gotPacket { false };
};
