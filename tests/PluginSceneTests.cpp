// Testes das cenas de plugins: ida e volta do scenes.xml (estado + bypass por
// slot), cenas vazias/inválidas e o texto dos vínculos MIDI dos botões.
#include "PluginScenes.h"
#include "Project.h"

#include <iostream>

static int failures = 0;

static void check (bool cond, const char* what)
{
    if (! cond)
    {
        ++failures;
        std::cerr << "FAIL: " << what << std::endl;
    }
}

static juce::MemoryBlock makeState (std::initializer_list<unsigned char> bytes)
{
    juce::MemoryBlock mb (bytes.size());
    size_t i = 0;
    for (auto b : bytes)
        ((unsigned char*) mb.getData())[i++] = b;
    return mb;
}

int main()
{
    // ---- XML: ida e volta ---------------------------------------------------
    std::array<PluginScene, kNumPluginScenes> scenes;

    scenes[0].name = "Refrao";
    {
        PluginSceneStep a;
        a.channel = 10;   // canal 11
        a.slot = 0;
        a.pluginName = "Reverb Live";
        a.bypass = false;
        a.state = makeState ({ 0x00, 0x01, 0x7f, 0xff, 0x42 });
        scenes[0].steps.push_back (a);

        PluginSceneStep b;
        b.channel = 9;    // canal 10
        b.slot = 1;
        b.pluginName = "Delay Grande";
        b.bypass = true;
        scenes[0].steps.push_back (b);   // estado vazio permitido
    }

    scenes[2].name = "Verso";
    {
        PluginSceneStep c;
        c.channel = 10;
        c.slot = 0;
        c.pluginName = "Reverb Live";
        c.bypass = false;
        c.state = makeState ({ 0x10, 0x20, 0x30 });
        scenes[2].steps.push_back (c);
    }

    {
        auto xml = createPluginScenesXml (scenes);
        check (xml != nullptr && xml->hasTagName ("scenes"), "XML criado com tag scenes");
        check (xml->getNumChildElements() == 2, "cenas vazias nao sao escritas");

        const auto tmp = juce::File::createTempFile (".xml");
        check (tmp.replaceWithText (xml->toString()), "salvou XML temporario");
        auto parsed = juce::parseXML (tmp);

        std::array<PluginScene, kNumPluginScenes> back;
        // Sujeira anterior deve ser limpa pelo restore.
        back[1].name = "Lixo";
        back[1].steps.push_back (scenes[2].steps[0]);

        check (parsed != nullptr, "XML temporario parseia");
        restorePluginScenesFromXml (*parsed, back);
        tmp.deleteFile();

        check (back[0].name == "Refrao", "nome da cena 1 volta");
        check (back[0].steps.size() == 2, "cena 1 com 2 passos");
        check (back[0].steps[0].channel == 10 && back[0].steps[0].slot == 0, "canal/slot do passo 0");
        check (back[0].steps[0].pluginName == "Reverb Live", "nome do plugin do passo 0");
        check (! back[0].steps[0].bypass, "bypass false volta");
        check (back[0].steps[0].state == makeState ({ 0x00, 0x01, 0x7f, 0xff, 0x42 }), "estado binario volta igual");
        check (back[0].steps[1].bypass, "bypass true volta");
        check (back[0].steps[1].state.isEmpty(), "estado vazio volta vazio");

        check (back[1].steps.empty() && back[1].name.isEmpty(), "cena limpa antes do restore");
        check (back[2].name == "Verso" && back[2].steps.size() == 1, "cena 3 volta");
        check (back[3].steps.empty() && back[3].name.isEmpty(), "cena 4 continua vazia");
    }

    // Tag errada: não apaga o que já existia? O restore limpa tudo primeiro (projeto novo).
    {
        std::array<PluginScene, kNumPluginScenes> target;
        target[0].name = "Antiga";
        target[0].steps.push_back (scenes[2].steps[0]);

        juce::XmlElement other ("outra");
        restorePluginScenesFromXml (other, target);
        check (target[0].steps.empty() && target[0].name.isEmpty(), "tag errada zera as cenas");
    }

    // Índice inválido e passo sem canal: ignorados, sem crash.
    {
        std::array<PluginScene, kNumPluginScenes> target;
        juce::XmlElement root ("scenes");
        auto* bad = root.createNewChildElement ("scene");
        bad->setAttribute ("index", 9);
        bad->setAttribute ("name", "Fora");
        auto* s = root.createNewChildElement ("scene");
        s->setAttribute ("index", 1);
        s->setAttribute ("name", "Cena 2");
        auto* step = s->createNewChildElement ("step");
        step->setAttribute ("channel", -1);
        step->setAttribute ("slot", 0);

        restorePluginScenesFromXml (root, target);
        check (target[1].steps.empty(), "passo sem canal valido e ignorado");
        check (target[1].name.isEmpty(), "cena que ficou sem passos volta vazia");

        bool anyOutside = false;
        for (int i = 0; i < kNumPluginScenes; ++i)
            if (target[(size_t) i].name == "Fora")
                anyOutside = true;
        check (! anyOutside, "indice fora da faixa e ignorado");
    }

    // ---- Vínculo MIDI por botão --------------------------------------------
    {
        SceneMidiBinding cc;
        cc.type = SceneMidiBinding::Type::Cc;
        cc.channel = 1;
        cc.number = 20;
        check (cc.isValid() && cc.toString() == "cc:1:20", "CC serializa como cc:canal:numero");
        check (cc.describe() == "CC 20 (canal 1)", "CC descreve para o tooltip");

        const auto back = SceneMidiBinding::fromString ("cc:1:20");
        check (back.type == SceneMidiBinding::Type::Cc && back.channel == 1 && back.number == 20, "CC volta igual");

        SceneMidiBinding note;
        note.type = SceneMidiBinding::Type::Note;
        note.channel = 10;
        note.number = 60;
        check (note.toString() == "note:10:60", "nota serializa como note:canal:nota");
        const auto noteBack = SceneMidiBinding::fromString ("note:10:60");
        check (noteBack.type == SceneMidiBinding::Type::Note && noteBack.channel == 10 && noteBack.number == 60,
               "nota volta igual");

        check (! SceneMidiBinding::fromString ("").isValid(), "texto vazio = sem vinculo");
        check (! SceneMidiBinding::fromString ("cc:1").isValid(), "texto incompleto e invalido");
        check (! SceneMidiBinding::fromString ("pc:1:5").isValid(), "tipo desconhecido e invalido");
        check (! SceneMidiBinding::fromString ("cc:1:200").isValid(), "numero > 127 e invalido");
        check (SceneMidiBinding::fromString ("CC:1:20").toString() == "cc:1:20", "aceita maiusculas");
    }

    // ---- Agendador da timeline (cenas na pista MIDI) ------------------------
    {
        const std::vector<PluginSceneTrigger> cues = { { 2.0, 1 }, { 5.0, 2 }, { 5.0, 0 }, { 8.0, 3 } };
        SceneScheduleState st;
        std::vector<int> out;

        // Parado: nada dispara e a posição fica guardada.
        out = advanceSceneSchedule (st, false, 0.0, false, 0.0, 0.0, cues);
        check (out.empty(), "parado nao dispara");

        // Play do ponto armado: cena exatamente no ponto de partida dispara no primeiro tick.
        st.wasActive = false;
        st.lastPos = 2.0;
        out = advanceSceneSchedule (st, true, 2.01, false, 0.0, 0.0, cues);
        check (out.size() == 1 && out[0] == 1, "cena no ponto de partida dispara no primeiro tick");

        // Mesmo ponto repetido não dispara de novo.
        out = advanceSceneSchedule (st, true, 2.01, false, 0.0, 0.0, cues);
        check (out.empty(), "nao dispara duas vezes no mesmo ponto");

        // Passa por 5.0: duas cenas no mesmo instante saem em ordem de tempo/cena.
        st.lastPos = 4.99;   // reprodução avançou até perto do ponto
        out = advanceSceneSchedule (st, true, 5.02, false, 0.0, 0.0, cues);
        check (out.size() == 2 && out[0] == 0 && out[1] == 2, "duas cenas no mesmo instante, em ordem");

        // Duas pistas com a mesma cena no mesmo instante: dispara uma vez.
        {
            SceneScheduleState s2; s2.wasActive = true; s2.lastPos = 4.9;
            const std::vector<PluginSceneTrigger> dup = { { 5.0, 1 }, { 5.0, 1 } };
            out = advanceSceneSchedule (s2, true, 5.1, false, 0.0, 0.0, dup);
            check (out.size() == 1 && out[0] == 1, "cena duplicada no mesmo instante dispara uma vez");
        }

        // Loop da região: volta ao início e dispara a cena do começo de novo.
        {
            SceneScheduleState s2; s2.wasActive = true; s2.lastPos = 9.99;
            const std::vector<PluginSceneTrigger> loopCues = { { 0.0, 2 }, { 3.0, 1 }, { 9.9, 3 } };
            out = advanceSceneSchedule (s2, true, 0.05, true, 0.0, 10.0, loopCues);
            check (out.size() == 1 && out[0] == 2, "loop da regiao dispara a cena do inicio");
        }

        // Seek para trás fora do loop: não dispara.
        {
            SceneScheduleState s2; s2.wasActive = true; s2.lastPos = 9.0;
            out = advanceSceneSchedule (s2, true, 1.0, false, 0.0, 0.0, cues);
            check (out.empty(), "seek para tras nao dispara");
        }

        // Salto grande para frente (seek durante a reprodução): não dispara o pulado.
        {
            SceneScheduleState s2; s2.wasActive = true; s2.lastPos = 1.0;
            out = advanceSceneSchedule (s2, true, 7.0, false, 0.0, 0.0, cues);
            check (out.empty(), "salto para frente nao dispara o intervalo pulado");

            // Ticks seguintes normais: volta a disparar o que vem depois do salto.
            out = advanceSceneSchedule (s2, true, 7.3, false, 0.0, 0.0, cues);
            check (out.empty(), "sem cenas entre 7.0 e 7.3");
            out = advanceSceneSchedule (s2, true, 7.6, false, 0.0, 0.0, cues);
            check (out.empty(), "sem cenas entre 7.3 e 7.6");
            out = advanceSceneSchedule (s2, true, 7.9, false, 0.0, 0.0, cues);
            check (out.empty(), "sem cenas entre 7.6 e 7.9");
            out = advanceSceneSchedule (s2, true, 8.05, false, 0.0, 0.0, cues);
            check (out.size() == 1 && out[0] == 3, "depois do salto volta a disparar normalmente");
        }

        // Parar e armar de novo no mesmo ponto: dispara de novo.
        {
            SceneScheduleState s2; s2.wasActive = true; s2.lastPos = 4.99;
            out = advanceSceneSchedule (s2, true, 5.02, false, 0.0, 0.0, cues);
            check (out.size() == 2, "primeira passada por 5.0");
            out = advanceSceneSchedule (s2, false, 5.02, false, 0.0, 0.0, cues);
            check (out.empty(), "parado");
            s2.wasActive = false;
            s2.lastPos = 4.9;   // armSceneSchedule no ponto de partida
            out = advanceSceneSchedule (s2, true, 5.02, false, 0.0, 0.0, cues);
            check (out.size() == 2, "segunda passada dispara de novo");
        }
    }

    // ---- Projeto: cenas agendadas vão e voltam no .mr18 ---------------------
    {
        Project::Data d;
        d.name = "Cenas";
        Project::Track t;
        t.name = "MIDI";
        t.isMidi = true;
        t.sceneTriggers.push_back ({ 1.5, 0 });
        t.sceneTriggers.push_back ({ 4.25, 3 });
        d.tracks.push_back (t);

        const auto tmp = juce::File::createTempFile (".mr18");
        check (Project::save (d, tmp), "salvou projeto com cenas agendadas");

        Project::Data back;
        check (Project::load (back, tmp, false), "carregou projeto com cenas agendadas");
        tmp.deleteFile();

        check (back.tracks.size() == 1, "uma pista");
        const auto& bt = back.tracks[0];
        check (bt.isMidi, "pista continua MIDI");
        check (bt.sceneTriggers.size() == 2, "duas cenas agendadas");
        if (bt.sceneTriggers.size() == 2)
        {
            check (std::abs (bt.sceneTriggers[0].timeSec - 1.5) < 1e-6 && bt.sceneTriggers[0].scene == 0, "gatilho 0 volta");
            check (std::abs (bt.sceneTriggers[1].timeSec - 4.25) < 1e-6 && bt.sceneTriggers[1].scene == 3, "gatilho 1 volta");
        }
    }

    if (failures == 0)
        std::cout << "PluginSceneTests: OK" << std::endl;

    return failures == 0 ? 0 : 1;
}
