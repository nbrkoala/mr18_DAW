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
