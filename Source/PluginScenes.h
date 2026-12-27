#pragma once

// Cenas de plugins: os 4 botões à direita do topo do Mixer guardam o estado
// (parâmetros + bypass) dos plugins carregados e reaplicam tudo num clique ou
// por gatilho MIDI (CC / Note On aprendido por botão).
//
// Persistência: scenes.xml na pasta do projeto (junto do chains.xml) — o estado
// dos plugins pertence ao show/projeto. Os vínculos MIDI ficam nas Configurações
// (AppSettings), porque o controlador é o mesmo para qualquer projeto.

#include <juce_core/juce_core.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <set>
#include <utility>
#include <vector>

inline constexpr int kNumPluginScenes = 4;

struct PluginSceneStep
{
    int channel = 0;             // 0..17 (canal da mesa/DAW)
    int slot = 0;                // índice na cadeia do canal
    juce::String pluginName;     // desc.name: confere se o plugin do slot é o mesmo
    bool bypass = false;
    juce::MemoryBlock state;     // getStateInformation do plugin
};

struct PluginScene
{
    juce::String name;
    std::vector<PluginSceneStep> steps;   // vazio = cena não capturada

    bool isEmpty() const { return steps.empty(); }
};

// XML: <scenes><scene index="0" name="..."><step channel slot plugin bypass state/></scene>...</scenes>
inline std::unique_ptr<juce::XmlElement> createPluginScenesXml (const std::array<PluginScene, kNumPluginScenes>& scenes)
{
    auto root = std::make_unique<juce::XmlElement> ("scenes");

    for (int i = 0; i < kNumPluginScenes; ++i)
    {
        const auto& sc = scenes[(size_t) i];

        if (sc.steps.empty())
            continue;

        auto* sx = root->createNewChildElement ("scene");
        sx->setAttribute ("index", i);
        sx->setAttribute ("name", sc.name);

        for (const auto& st : sc.steps)
        {
            auto* ax = sx->createNewChildElement ("step");
            ax->setAttribute ("channel", st.channel);
            ax->setAttribute ("slot", st.slot);
            ax->setAttribute ("plugin", st.pluginName);
            ax->setAttribute ("bypass", st.bypass ? 1 : 0);
            ax->setAttribute ("state", st.state.toBase64Encoding());
        }
    }

    return root;
}

inline void restorePluginScenesFromXml (const juce::XmlElement& xml, std::array<PluginScene, kNumPluginScenes>& scenes)
{
    for (auto& sc : scenes)
        sc = {};

    if (! xml.hasTagName ("scenes"))
        return;

    for (auto* sx : xml.getChildWithTagNameIterator ("scene"))
    {
        const int index = sx->getIntAttribute ("index", -1);

        if (! juce::isPositiveAndBelow (index, kNumPluginScenes))
            continue;

        auto& sc = scenes[(size_t) index];
        sc = {};
        sc.name = sx->getStringAttribute ("name");

        for (auto* ax : sx->getChildWithTagNameIterator ("step"))
        {
            PluginSceneStep st;
            st.channel = ax->getIntAttribute ("channel", -1);
            st.slot = ax->getIntAttribute ("slot", -1);
            st.pluginName = ax->getStringAttribute ("plugin");
            st.bypass = ax->getBoolAttribute ("bypass", false);

            const juce::String b64 = ax->getStringAttribute ("state");

            if (b64.isNotEmpty())
                st.state.fromBase64Encoding (b64);

            if (st.channel >= 0 && st.slot >= 0)
                sc.steps.push_back (std::move (st));
        }

        if (sc.steps.empty())
            sc.name.clear();   // cena sem passos = vazia
    }
}

// ---- Vínculo MIDI de um botão de cena --------------------------------------
// Texto: "" (nenhum), "cc:<canal>:<número>" ou "note:<canal>:<nota>".
struct SceneMidiBinding
{
    enum class Type { None, Cc, Note };

    Type type = Type::None;
    int channel = 1;   // 1..16
    int number = 0;    // 0..127

    bool isValid() const { return type != Type::None && juce::isPositiveAndBelow (number, 128); }

    juce::String toString() const
    {
        if (! isValid())
            return {};

        return (type == Type::Cc ? "cc:" : "note:")
             + juce::String (juce::jlimit (1, 16, channel)) + ":" + juce::String (number);
    }

    static SceneMidiBinding fromString (const juce::String& text)
    {
        SceneMidiBinding b;
        const auto parts = juce::StringArray::fromTokens (text.trim().toLowerCase(), ":", "");

        if (parts.size() != 3)
            return b;

        if (parts[0] == "cc")
            b.type = Type::Cc;
        else if (parts[0] == "note")
            b.type = Type::Note;
        else
            return b;

        const int num = parts[2].getIntValue();

        if (! juce::isPositiveAndBelow (num, 128))
            return {};

        b.channel = juce::jlimit (1, 16, parts[1].getIntValue());
        b.number = num;
        return b;
    }

    juce::String describe() const
    {
        if (! isValid())
            return {};

        const juce::String ch = juce::String::fromUTF8 (" (canal ") + juce::String (channel) + ")";

        return type == Type::Cc
                 ? "CC " + juce::String (number) + ch
                 : juce::String::fromUTF8 ("Nota ") + juce::String (number) + ch;
    }
};

// ---- Cena agendada na timeline ---------------------------------------------
// Fica na pista MIDI (Project::Track / Session::TrackDef) e dispara quando o
// playhead passa por `timeSec` durante a reprodução/gravação.
struct PluginSceneTrigger
{
    double timeSec = 0.0;
    int scene = 0;   // 0..kNumPluginScenes-1
};

// Estado do agendador no transporte (message thread). O Main "arma" com a
// posição inicial ao começar a tocar e chama advanceSceneSchedule a cada tick.
struct SceneScheduleState
{
    bool wasActive = false;
    double lastPos = 0.0;
};

// Avança um tick do transporte e devolve as cenas que devem disparar agora,
// em ordem de tempo (vazio se nada venceu neste tick).
// - Primeiro tick ativo: dispara as cenas entre a posição armada e o playhead.
// - Ticks seguintes: dispara as cenas no intervalo (posição anterior, playhead].
// - Loop da região: dispara as cenas do início até o playhead.
// - Salto para frente (seek) ou seek para trás fora do loop: não dispara o
//   trecho pulado; só reposiciona.
// - Mesma cena no mesmo instante em duas pistas: dispara uma vez só.
inline std::vector<int> advanceSceneSchedule (SceneScheduleState& st,
                                              bool transportActive, double pos,
                                              bool regionPlaying, double regionStart, double regionEnd,
                                              const std::vector<PluginSceneTrigger>& cues)
{
    std::vector<int> due;

    if (! transportActive)
    {
        st.wasActive = false;
        st.lastPos = pos;
        return due;
    }

    std::vector<PluginSceneTrigger> picks;

    auto collect = [&] (double lo, double hi, bool includeLo)
    {
        if (hi + 1.0e-6 < lo)
            return;

        for (const auto& c : cues)
        {
            if (! juce::isPositiveAndBelow (c.scene, kNumPluginScenes))
                continue;

            const bool aboveLo = includeLo ? (c.timeSec >= lo - 1.0e-6) : (c.timeSec > lo + 1.0e-6);

            if (aboveLo && c.timeSec <= hi + 1.0e-6)
                picks.push_back (c);
        }
    };

    if (! st.wasActive)
    {
        collect (st.lastPos, pos, true);
    }
    else if (pos < st.lastPos - 1.0e-3)
    {
        const bool loopWrap = regionPlaying && regionEnd > regionStart
                              && st.lastPos >= regionEnd - 0.25
                              && pos <= regionStart + 0.75;

        if (loopWrap)
            collect (regionStart, pos, true);
    }
    else if (pos - st.lastPos > 0.5)
    {
        // Salto grande para frente (seek durante a reprodução): ignora o intervalo.
    }
    else
    {
        collect (st.lastPos, pos, false);
    }

    std::stable_sort (picks.begin(), picks.end(),
                      [] (const PluginSceneTrigger& a, const PluginSceneTrigger& b)
                      {
                          if (std::abs (a.timeSec - b.timeSec) > 1.0e-9)
                              return a.timeSec < b.timeSec;

                          return a.scene < b.scene;
                      });

    for (size_t i = 0; i < picks.size(); ++i)
    {
        if (i > 0 && picks[i].scene == picks[i - 1].scene
            && std::abs (picks[i].timeSec - picks[i - 1].timeSec) < 1.0e-6)
            continue;

        due.push_back (picks[i].scene);
    }

    st.lastPos = pos;
    st.wasActive = true;
    return due;
}

// ============================================================================
// Snapshot LOCAL do show (XML, salvo/restaurado na message thread): combina
//  - cena OSC/rotas: estado da matriz In/Out + presets (AppSettings);
//  - cenas de plugins + vínculos MIDI dos 4 botões (PluginScenes);
//  - parâmetros do /show: Modo Show, Buses liberados, ação de fim de região,
//    pausas/ordem das regiões, layout/Bus do monitor, volumes rápidos,
//    regiões vistas e cronômetro.
// Nada aqui roda na thread de áudio; é só (de)serialização pura de XML.
// ============================================================================
inline constexpr int kLocalSnapshotVersion = 1;

struct LocalSnapshotShowState
{
    bool showMode = false;
    juce::String allowedBusIds;                 // CSV "1,2,3"
    int regionEndAction = 0;                    // 0..3
    juce::String screenMode = "MONITOR_ONLY";   // MONITOR_ONLY/BOTH/SHOW_ONLY
    bool busSelected = false;
    int monitorBus = 1;                         // 1..kMonitorTargets (8)
    float monitorBusVolume = 0.75f;
    std::array<double, 3> quickVolumeDb { { 0.0, 0.0, 0.0 } };   // Click, Guia, VS
    std::set<int> checkedRegions;               // índices vistos
    std::vector<int> orderRegionIds;            // ordem da playlist (IDs de região)
    std::vector<std::pair<int, int>> regionPauses;   // índice da região -> pausa (s)
    double showElapsedSec = 0.0;
    bool showClockStarted = false;
};

struct LocalSnapshot
{
    juce::String appVersion;
    juce::int64 createdMs = 0;
    juce::String routingState;                  // XML do estado In/Out (AppSettings::inOutRoutingState)
    juce::String routingPresets;                // XML dos presets In/Out (AppSettings::inOutPresets)
    std::array<juce::String, kNumPluginScenes> sceneMidi;
    std::array<PluginScene, kNumPluginScenes> scenes;
    LocalSnapshotShowState show;
};

namespace LocalSnapshotDetail
{
    inline juce::String joinInts (const std::vector<int>& v)
    {
        juce::StringArray parts;
        for (int x : v)
            parts.add (juce::String (x));
        return parts.joinIntoString (",");
    }

    inline std::vector<int> splitInts (const juce::String& text)
    {
        std::vector<int> out;
        juce::StringArray parts;
        parts.addTokens (text, ",", "");
        for (auto p : parts)
        {
            p = p.trim();
            if (p.isEmpty() || p.length() > 9)
                continue;
            out.push_back (p.getIntValue());
        }
        return out;
    }

    inline juce::String joinPairs (const std::vector<std::pair<int, int>>& v)
    {
        juce::StringArray parts;
        for (const auto& p : v)
            parts.add (juce::String (p.first) + ":" + juce::String (p.second));
        return parts.joinIntoString (",");
    }

    inline std::vector<std::pair<int, int>> splitPairs (const juce::String& text)
    {
        std::vector<std::pair<int, int>> out;
        juce::StringArray parts;
        parts.addTokens (text, ",", "");
        for (auto p : parts)
        {
            p = p.trim();
            if (p.isEmpty())
                continue;
            const auto kv = juce::StringArray::fromTokens (p, ":", "");
            if (kv.size() != 2)
                continue;
            out.push_back ({ kv[0].trim().getIntValue(), kv[1].trim().getIntValue() });
        }
        return out;
    }
}

inline std::unique_ptr<juce::XmlElement> createLocalSnapshotXml (const LocalSnapshot& snap)
{
    auto root = std::make_unique<juce::XmlElement> ("localSnapshot");
    root->setAttribute ("version", kLocalSnapshotVersion);
    root->setAttribute ("appVersion", snap.appVersion);
    root->setAttribute ("createdMs", juce::String ((juce::int64) snap.createdMs));

    auto* routing = root->createNewChildElement ("oscRouting");
    routing->setAttribute ("state", snap.routingState);
    routing->setAttribute ("presets", snap.routingPresets);

    for (int i = 0; i < kNumPluginScenes; ++i)
    {
        auto* m = root->createNewChildElement ("sceneMidi");
        m->setAttribute ("index", i);
        m->setAttribute ("value", snap.sceneMidi[(size_t) i]);
    }

    if (auto scenesXml = createPluginScenesXml (snap.scenes))
        root->addChildElement (scenesXml.release());

    const auto& s = snap.show;
    auto* show = root->createNewChildElement ("show");
    show->setAttribute ("showMode", s.showMode ? 1 : 0);
    show->setAttribute ("allowedBusIds", s.allowedBusIds);
    show->setAttribute ("regionEndAction", s.regionEndAction);
    show->setAttribute ("screenMode", s.screenMode);
    show->setAttribute ("busSelected", s.busSelected ? 1 : 0);
    show->setAttribute ("monitorBus", s.monitorBus);
    show->setAttribute ("monitorBusVolume", (double) s.monitorBusVolume);
    show->setAttribute ("quickClickDb", s.quickVolumeDb[0]);
    show->setAttribute ("quickGuiaDb", s.quickVolumeDb[1]);
    show->setAttribute ("quickVsDb", s.quickVolumeDb[2]);
    show->setAttribute ("checkedRegions", LocalSnapshotDetail::joinInts (
                            std::vector<int> (s.checkedRegions.begin(), s.checkedRegions.end())));
    show->setAttribute ("order", LocalSnapshotDetail::joinInts (s.orderRegionIds));
    show->setAttribute ("regionPauses", LocalSnapshotDetail::joinPairs (s.regionPauses));
    show->setAttribute ("showElapsedSec", s.showElapsedSec);
    show->setAttribute ("showClockStarted", s.showClockStarted ? 1 : 0);

    return root;
}

inline bool restoreLocalSnapshotFromXml (const juce::XmlElement& xml, LocalSnapshot& out)
{
    if (! xml.hasTagName ("localSnapshot"))
        return false;

    const int version = xml.getIntAttribute ("version", 0);
    if (version < 1 || version > kLocalSnapshotVersion)
        return false;

    LocalSnapshot snap;
    snap.appVersion = xml.getStringAttribute ("appVersion");
    snap.createdMs = (juce::int64) xml.getStringAttribute ("createdMs").getLargeIntValue();

    if (auto* routing = xml.getChildByName ("oscRouting"))
    {
        snap.routingState = routing->getStringAttribute ("state");
        snap.routingPresets = routing->getStringAttribute ("presets");
    }

    for (auto* m : xml.getChildWithTagNameIterator ("sceneMidi"))
    {
        const int index = m->getIntAttribute ("index", -1);
        if (juce::isPositiveAndBelow (index, kNumPluginScenes))
            snap.sceneMidi[(size_t) index] = m->getStringAttribute ("value");
    }

    if (auto* scenesXml = xml.getChildByName ("scenes"))
        restorePluginScenesFromXml (*scenesXml, snap.scenes);

    if (auto* show = xml.getChildByName ("show"))
    {
        auto& s = snap.show;
        s.showMode = show->getBoolAttribute ("showMode", false);
        s.allowedBusIds = show->getStringAttribute ("allowedBusIds");
        s.regionEndAction = juce::jlimit (0, 3, show->getIntAttribute ("regionEndAction", 0));
        s.screenMode = show->getStringAttribute ("screenMode", "MONITOR_ONLY");
        if (s.screenMode != "BOTH" && s.screenMode != "SHOW_ONLY" && s.screenMode != "MONITOR_ONLY")
            s.screenMode = "MONITOR_ONLY";
        s.busSelected = show->getBoolAttribute ("busSelected", false);
        s.monitorBus = juce::jlimit (1, 8, show->getIntAttribute ("monitorBus", 1));
        s.monitorBusVolume = (float) juce::jlimit (0.0, 1.0, show->getDoubleAttribute ("monitorBusVolume", 0.75));
        s.quickVolumeDb[0] = juce::jlimit (-100.0, 12.0, show->getDoubleAttribute ("quickClickDb", 0.0));
        s.quickVolumeDb[1] = juce::jlimit (-100.0, 12.0, show->getDoubleAttribute ("quickGuiaDb", 0.0));
        s.quickVolumeDb[2] = juce::jlimit (-100.0, 12.0, show->getDoubleAttribute ("quickVsDb", 0.0));

        for (int idx : LocalSnapshotDetail::splitInts (show->getStringAttribute ("checkedRegions")))
            if (idx >= 0 && idx < 10000)
                s.checkedRegions.insert (idx);

        s.orderRegionIds = LocalSnapshotDetail::splitInts (show->getStringAttribute ("order"));

        for (const auto& p : LocalSnapshotDetail::splitPairs (show->getStringAttribute ("regionPauses")))
            if (p.first >= 0 && p.first < 10000)
                s.regionPauses.push_back ({ p.first, juce::jlimit (0, 999, p.second) });

        s.showElapsedSec = juce::jmax (0.0, show->getDoubleAttribute ("showElapsedSec", 0.0));
        s.showClockStarted = show->getBoolAttribute ("showClockStarted", false);
    }

    out = std::move (snap);
    return true;
}

// Escrita atômica (tmp + move na mesma pasta): crash no meio não corrompe o
// snapshot anterior. Sempre chamada na message thread.
inline bool saveLocalSnapshotFile (const juce::File& dest, const LocalSnapshot& snap)
{
    auto xml = createLocalSnapshotXml (snap);
    if (xml == nullptr)
        return false;

    if (! dest.getParentDirectory().createDirectory())
        return false;

    const juce::File tmp = dest.getSiblingFile (dest.getFileName() + ".tmp");
    if (! xml->writeTo (tmp))
        return false;

    if (tmp.moveFileTo (dest))
        return true;

    tmp.deleteFile();
    return false;
}

inline bool loadLocalSnapshotFile (const juce::File& src, LocalSnapshot& out)
{
    if (! src.existsAsFile())
        return false;

    auto xml = juce::parseXML (src);
    if (xml == nullptr)
        return false;

    return restoreLocalSnapshotFromXml (*xml, out);
}
