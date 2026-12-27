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

    // ---- Snapshot local: XML cena OSC + plugins + parâmetros do /show ------
    {
        LocalSnapshot snap;
        snap.appVersion = "0.9.9";
        snap.createdMs = 1760000000123LL;
        snap.routingState = "<routingState v=\"1\" defaultTap=\"4\"><tab index=\"0\" src=\"1\"/></routingState>";
        snap.routingPresets = "<presetBook v=\"1\"><preset name=\"Palco\"/></presetBook>";
        snap.sceneMidi[0] = "cc:1:20";
        snap.sceneMidi[3] = "note:10:60";
        snap.scenes[1].name = "Refrao";
        {
            PluginSceneStep st;
            st.channel = 2;
            st.slot = 0;
            st.pluginName = "Comp";
            st.bypass = true;
            st.state = makeState ({ 0xde, 0xad, 0xbe, 0xef });
            snap.scenes[1].steps.push_back (st);
        }

        auto& sh = snap.show;
        sh.showMode = true;
        sh.allowedBusIds = "1,3,7";
        sh.regionEndAction = 2;
        sh.screenMode = "BOTH";
        sh.busSelected = true;
        sh.monitorBus = 5;
        sh.monitorBusVolume = 0.6f;
        sh.quickVolumeDb = { { -3.5, 1.25, -100.0 } };
        sh.checkedRegions = { 0, 2, 5 };
        sh.orderRegionIds = { 10, 20, 30 };
        sh.regionPauses = { { 0, 4 }, { 3, 12 } };
        sh.showElapsedSec = 123.5;
        sh.showClockStarted = true;

        auto xml = createLocalSnapshotXml (snap);
        check (xml != nullptr && xml->hasTagName ("localSnapshot"), "snapshot XML criado");
        check (xml->getIntAttribute ("version") == kLocalSnapshotVersion, "versao do snapshot");
        check (xml->getChildByName ("scenes") != nullptr, "snapshot embute as cenas de plugins");
        check (xml->getChildByName ("show") != nullptr, "snapshot embute os parametros do /show");

        LocalSnapshot back;
        check (restoreLocalSnapshotFromXml (*xml, back), "snapshot XML restaura");
        check (back.appVersion == "0.9.9" && back.createdMs == 1760000000123LL, "metadados voltam");
        check (back.routingState == snap.routingState, "estado OSC/rotas volta (com escaping)");
        check (back.routingPresets == snap.routingPresets, "presets de rotas voltam");
        check (back.sceneMidi[0] == "cc:1:20" && back.sceneMidi[3] == "note:10:60"
                   && back.sceneMidi[1].isEmpty(), "vinculos MIDI das cenas voltam");
        check (back.scenes[1].name == "Refrao" && back.scenes[1].steps.size() == 1
                   && back.scenes[1].steps[0].bypass && back.scenes[1].steps[0].state == snap.scenes[1].steps[0].state,
               "cenas de plugins voltam com estado/bypass");
        check (back.scenes[0].steps.empty() && back.scenes[2].steps.empty(), "cenas vazias continuam vazias");
        check (back.show.showMode && back.show.allowedBusIds == "1,3,7" && back.show.regionEndAction == 2,
               "showMode/buses/acao de fim voltam");
        check (back.show.screenMode == "BOTH" && back.show.busSelected && back.show.monitorBus == 5,
               "layout/bus do monitor voltam");
        check (std::abs (back.show.monitorBusVolume - 0.6f) < 1e-6f, "volume do bus volta");
        check (std::abs (back.show.quickVolumeDb[0] + 3.5) < 1e-9
                   && std::abs (back.show.quickVolumeDb[1] - 1.25) < 1e-9
                   && std::abs (back.show.quickVolumeDb[2] + 100.0) < 1e-9, "volumes rapidos voltam");
        check (back.show.checkedRegions == snap.show.checkedRegions, "regioes vistas voltam");
        check (back.show.orderRegionIds == snap.show.orderRegionIds, "ordem da playlist volta");
        check (back.show.regionPauses == snap.show.regionPauses, "pausas por regiao voltam");
        check (std::abs (back.show.showElapsedSec - 123.5) < 1e-9 && back.show.showClockStarted,
               "cronometro do show volta");

        // Arquivo: escrita atômica (tmp+move) e leitura de volta.
        const auto tmp = juce::File::createTempFile (".xml");
        tmp.deleteFile();
        check (saveLocalSnapshotFile (tmp, snap), "snapshot salvo em arquivo");
        check (tmp.existsAsFile() && ! tmp.getSiblingFile (tmp.getFileName() + ".tmp").existsAsFile(),
               "arquivo final existe e tmp foi movido");
        LocalSnapshot fromFile;
        check (loadLocalSnapshotFile (tmp, fromFile), "snapshot carregado do arquivo");
        check (fromFile.routingState == snap.routingState && fromFile.show.orderRegionIds == snap.show.orderRegionIds
                   && fromFile.scenes[1].steps.size() == 1, "roundtrip por arquivo preserva o conteudo");
        tmp.deleteFile();

        LocalSnapshot ignored;
        juce::XmlElement wrongTag ("outraCoisa");
        check (! restoreLocalSnapshotFromXml (wrongTag, ignored), "tag errada e recusada");
        juce::XmlElement wrongVersion ("localSnapshot");
        wrongVersion.setAttribute ("version", 99);
        check (! restoreLocalSnapshotFromXml (wrongVersion, ignored), "versao futura e recusada");
        juce::XmlElement noVersion ("localSnapshot");
        check (! restoreLocalSnapshotFromXml (noVersion, ignored), "snapshot sem versao e recusado");

        const auto badFile = juce::File::createTempFile (".xml");
        badFile.replaceWithText ("<localSnapshot version=\"1\"><show");
        LocalSnapshot bad;
        check (! loadLocalSnapshotFile (badFile, bad), "XML corrompido nao restaura");
        badFile.deleteFile();
        LocalSnapshot missing;
        check (! loadLocalSnapshotFile (juce::File::getSpecialLocation (juce::File::tempDirectory)
                                            .getChildFile ("mr18-snapshot-inexistente-xyz.xml"), missing),
               "arquivo inexistente nao restaura");
    }

    if (failures == 0)
        std::cout << "PluginSceneTests: OK" << std::endl;

    return failures == 0 ? 0 : 1;
}
