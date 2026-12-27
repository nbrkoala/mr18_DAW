// Testes do modelo de roteamento In/Out (XAirRoutingModel.h): abas/colunas/
// rótulos, mapeamento nome<->índice<->valor OSC, endereços OSC reais, um
// destino por linha, troca de Tap, Default Signal Tap, serialização de estado
// e do book de presets. Camada pura (sem GUI/OSC/socket).
#include "XAirRoutingModel.h"

#include <iostream>

namespace ar = XAirRouting;

static int failures = 0;

static void check (bool cond, const char* what)
{
    if (! cond)
    {
        ++failures;
        std::cerr << "FAIL: " << what << std::endl;
    }
}

static bool statesEqual (const ar::RoutingState& a, const ar::RoutingState& b)
{
    if (a.defaultTap != b.defaultTap)
        return false;

    for (int tab = 0; tab < ar::kNumTabs; ++tab)
    {
        const auto& ra = a.tabs[(size_t) tab].rows;
        const auto& rb = b.tabs[(size_t) tab].rows;

        if (ra.size() != rb.size())
            return false;

        for (size_t i = 0; i < ra.size(); ++i)
            if (ra[i].column != rb[i].column || ra[i].tap != rb[i].tap)
                return false;
    }

    return true;
}

static void testTabsAndColumns()
{
    check (ar::kNumTabs == 6, "6 abas");
    check (juce::String::fromUTF8 (ar::tabTitle (ar::TabInput))      == "Input",       "aba Input");
    check (juce::String::fromUTF8 (ar::tabTitle (ar::TabUsbReturns)) == "USB Returns", "aba USB Returns");
    check (juce::String::fromUTF8 (ar::tabTitle (ar::TabUsbSends))   == "USB Sends",   "aba USB Sends");
    check (juce::String::fromUTF8 (ar::tabTitle (ar::TabUltranet))   == "Ultranet",    "aba Ultranet");
    check (juce::String::fromUTF8 (ar::tabTitle (ar::TabAuxOut))     == "Aux Out",     "aba Aux Out");
    check (juce::String::fromUTF8 (ar::tabTitle (ar::TabMainOut))    == "Main Out",    "aba Main Out");

    check (ar::rowCountForTab (ar::TabInput)      == 16, "Input 16 linhas");
    check (ar::rowCountForTab (ar::TabUsbReturns) == 16, "USB Returns 16 linhas");
    check (ar::rowCountForTab (ar::TabUsbSends)   == 18, "USB Sends 18 linhas");
    check (ar::rowCountForTab (ar::TabUltranet)   == 16, "Ultranet 16 linhas");
    check (ar::rowCountForTab (ar::TabAuxOut)     == 6,  "Aux Out 6 linhas");
    check (ar::rowCountForTab (ar::TabMainOut)    == 2,  "Main Out 2 linhas");

    check (ar::columnCountForTab (ar::TabInput)      == 19, "Input 19 colunas (insrc)");
    check (ar::columnCountForTab (ar::TabUsbReturns) == 18, "USB Returns 18 colunas (usbmono)");
    check (ar::columnCountForTab (ar::TabUsbSends)   == 38, "USB Sends 38 colunas (routingsrc)");
    check (ar::columnCountForTab (ar::TabUltranet)   == 56, "Ultranet 56 colunas (p16src)");
    check (ar::columnCountForTab (ar::TabAuxOut)     == 56, "Aux Out 56 colunas (p16src)");
    check (ar::columnCountForTab (ar::TabMainOut)    == 11, "Main Out 11 colunas (mainsrc)");

    check (ar::tabHasTap (ar::TabUsbSends)   && ar::tabHasTap (ar::TabUltranet)
            && ar::tabHasTap (ar::TabAuxOut), "tap OSC em USB Sends/Ultranet/Aux Out");
    check (! ar::tabHasTap (ar::TabInput) && ! ar::tabHasTap (ar::TabUsbReturns)
            && ! ar::tabHasTap (ar::TabMainOut), "sem tap OSC em Input/USB Returns/Main Out");
}

static void testColumnMapping()
{
    // Aux Out (p16src): Channel 01..16, Aux In L/R, FX 1L..4R, Bus 1..6,
    // Effect 1..4, Main L/R, USB U01..18.
    const auto& aux = ar::columnsForTab (ar::TabAuxOut);
    check (aux[0].label == "Ch 01" && aux[0].oscValue == 0,  "AuxOut col0 = Ch 01 (osc 0)");
    check (aux[15].label == "Ch 16" && aux[15].oscValue == 15, "AuxOut col15 = Ch 16 (osc 15)");
    check (aux[16].label == "Aux L" && aux[16].oscValue == 16, "AuxOut Aux L = osc 16");
    check (aux[25].label == "4R" && aux[25].oscValue == 25,  "AuxOut FX 4R = osc 25");
    check (aux[26].label == "Bus 1" && aux[26].oscValue == 26, "AuxOut Bus 1 = osc 26");
    check (aux[31].label == "Bus 6" && aux[31].oscValue == 31, "AuxOut Bus 6 = osc 31");
    check (aux[32].label == "Effect 1" && aux[32].oscValue == 32, "AuxOut Effect 1 = osc 32");
    check (aux[35].label == "Effect 4" && aux[35].oscValue == 35, "AuxOut Effect 4 = osc 35");
    check (aux[36].label == "Main L" && aux[36].oscValue == 36, "AuxOut Main L = osc 36");
    check (aux[37].label == "Main R" && aux[37].oscValue == 37, "AuxOut Main R = osc 37");
    check (aux[38].label == "U 01" && aux[38].oscValue == 38, "AuxOut U 01 = osc 38");
    check (aux[55].label == "U 18" && aux[55].oscValue == 55, "AuxOut U 18 = osc 55");

    // Rótulos curtos (cabeçalho da matriz).
    check (ar::columnShortLabel (ar::TabAuxOut, 0)  == "01",   "short Ch 01 -> 01");
    check (ar::columnShortLabel (ar::TabAuxOut, 26) == "1",    "short Bus 1 -> 1");
    check (ar::columnShortLabel (ar::TabAuxOut, 16) == "L",    "short Aux L -> L");
    check (ar::columnShortLabel (ar::TabAuxOut, 24) == "4L"
            && ar::columnShortLabel (ar::TabAuxOut, 25) == "4R", "short FX 4L/4R");
    check (ar::columnShortLabel (ar::TabMainOut, 2) == "0102", "short U 0102 -> 0102");

    // Input (insrc).
    const auto& in = ar::columnsForTab (ar::TabInput);
    check (in[0].label == "In 01" && in[0].oscValue == 0,  "Input In 01 = osc 0");
    check (in[16].label == "L" && in[16].oscValue == 16,   "Input Aux L = osc 16");
    check (in[18].label == "Off" && in[18].oscValue == 18, "Input Off = osc 18");

    // Main Out (mainsrc).
    const auto& mn = ar::columnsForTab (ar::TabMainOut);
    check (mn[0].label == "LR" && mn[0].oscValue == 0,  "MainOut LR = osc 0");
    check (mn[1].label == "MON" && mn[1].oscValue == 1, "MainOut MON = osc 1");
    check (mn[10].label == "U 1718" && mn[10].oscValue == 10, "MainOut U 1718 = osc 10");

    // columnIndexForOsc (roundtrip).
    check (ar::columnIndexForOsc (ar::TabAuxOut, 28) == 28, "AuxOut Bus 3 idx 28");
    check (ar::columnsForTab (ar::TabAuxOut)[28].label == "Bus 3", "idx 28 = Bus 3");
    check (ar::columnIndexForOsc (ar::TabAuxOut, 999) == -1, "osc inexistente = -1");

    // Grupos.
    const auto groups = ar::columnGroups (ar::TabAuxOut);
    check (groups.contains ("Channel") && groups.contains ("Aux In") && groups.contains ("FX")
            && groups.contains ("Bus") && groups.contains ("Effect") && groups.contains ("Main")
            && groups.contains ("USB"), "grupos da aba Aux Out");
}

static void testRowLabels()
{
    check (ar::rowLabel (ar::TabInput, 0)  == "Ch 01",  "Input row0");
    check (ar::rowLabel (ar::TabInput, 15) == "Ch 16",  "Input row15");
    check (ar::rowLabel (ar::TabUsbSends, 0)  == "USB 01", "UsbSends row0");
    check (ar::rowLabel (ar::TabUsbSends, 17) == "USB 18", "UsbSends row17");
    check (ar::rowLabel (ar::TabUltranet, 0) == "P16 01", "Ultranet row0");
    check (ar::rowLabel (ar::TabAuxOut, 0) == "Aux 1", "AuxOut row0");
    check (ar::rowLabel (ar::TabAuxOut, 5) == "Aux 6", "AuxOut row5");
    check (ar::rowLabel (ar::TabMainOut, 0) == "Main L/R", "MainOut row0");
    check (ar::rowLabel (ar::TabMainOut, 1) == "Phones", "MainOut row1");
}

static void testOscAddresses()
{
    // Somente endereços reais/documentados.
    check (ar::sourceAddress (ar::TabInput, 0)      == "/ch/01/config/insrc",   "Input src ch01");
    check (ar::sourceAddress (ar::TabInput, 15)     == "/ch/16/config/insrc",   "Input src ch16");
    check (ar::sourceAddress (ar::TabUsbReturns, 0) == "/ch/01/config/rtnsrc",  "UsbReturns src ch01");
    check (ar::sourceAddress (ar::TabUsbSends, 0)   == "/routing/usb/01/src",   "UsbSends src 01");
    check (ar::sourceAddress (ar::TabUsbSends, 17)  == "/routing/usb/18/src",   "UsbSends src 18");
    check (ar::sourceAddress (ar::TabUltranet, 0)   == "/routing/p16/01/src",   "Ultranet src 01");
    check (ar::sourceAddress (ar::TabUltranet, 15)  == "/routing/p16/16/src",   "Ultranet src 16");
    check (ar::sourceAddress (ar::TabAuxOut, 0)     == "/routing/aux/01/src",   "AuxOut src 01");
    check (ar::sourceAddress (ar::TabAuxOut, 5)     == "/routing/aux/06/src",   "AuxOut src 06");
    check (ar::sourceAddress (ar::TabMainOut, 0)    == "/routing/main/01/src",  "MainOut src 01");
    check (ar::sourceAddress (ar::TabMainOut, 1)    == "/routing/main/02/src",  "MainOut src 02");

    check (ar::tapAddress (ar::TabUsbSends, 0) == "/routing/usb/01/pos", "UsbSends tap 01");
    check (ar::tapAddress (ar::TabUltranet, 0) == "/routing/p16/01/pos", "Ultranet tap 01");
    check (ar::tapAddress (ar::TabAuxOut, 0)   == "/routing/aux/01/pos", "AuxOut tap 01");
    check (ar::tapAddress (ar::TabAuxOut, 5)   == "/routing/aux/06/pos", "AuxOut tap 06");

    // Abas sem pos: endereço vazio (nada enviado).
    check (ar::tapAddress (ar::TabInput, 0).isEmpty(),      "Input sem tap");
    check (ar::tapAddress (ar::TabUsbReturns, 0).isEmpty(), "UsbReturns sem tap");
    check (ar::tapAddress (ar::TabMainOut, 0).isEmpty(),    "MainOut sem tap");

    // Linha inválida -> vazio.
    check (ar::sourceAddress (ar::TabInput, 16).isEmpty(), "Input row16 invalido");
    check (ar::sourceAddress (ar::TabAuxOut, 6).isEmpty(), "AuxOut row6 invalido");
}

static void testFactoryDefaults()
{
    check (ar::factoryTapForTab (ar::TabUsbSends) == ar::TapAnalog,     "UsbSends tap fab = Analog");
    check (ar::factoryTapForTab (ar::TabUltranet) == ar::TapInputMute,  "Ultranet tap fab = Input+Mute");
    check (ar::factoryTapForTab (ar::TabAuxOut)   == ar::TapPostFader,  "AuxOut tap fab = Post Fader");
    check (ar::factoryTapForTab (ar::TabInput)    == -1, "Input sem tap fab");

    const auto s = ar::makeDefaultState();

    check (s.defaultTap == ar::TapPostFader, "defaultTap inicial = Post Fader");

    // Input row0 -> In 01 (osc 0); AuxOut row0 -> Bus 1 (osc 26).
    check (ar::sourceOscForCell (s, ar::TabInput, 0) == 0,  "Input row0 default In 01");
    check (ar::sourceOscForCell (s, ar::TabAuxOut, 0) == 26, "AuxOut row0 default Bus 1");
    check (ar::sourceOscForCell (s, ar::TabUsbSends, 0) == 0, "UsbSends row0 default Ch 01");
    check (ar::sourceOscForCell (s, ar::TabMainOut, 0) == 0,  "MainOut row0 default LR");
    check (ar::sourceOscForCell (s, ar::TabMainOut, 1) == 1,  "MainOut row1 default MON");

    check (s.tabs[ar::TabUsbSends].rows[0].tap == ar::TapAnalog,   "UsbSends tap default analog");
    check (s.tabs[ar::TabUltranet].rows[0].tap == ar::TapInputMute, "Ultranet tap default input+mute");
    check (s.tabs[ar::TabAuxOut].rows[0].tap == ar::TapPostFader, "AuxOut tap default post fader");
    check (s.tabs[ar::TabInput].rows[0].tap == -1, "Input sem tap de fabrica (-1)");
}

static void testOneDestinationPerRow()
{
    auto s = ar::makeDefaultState();

    // Atribuir duas vezes -> apenas a última vale (um destino por linha).
    ar::assignSource (s, ar::TabAuxOut, 0, 5);
    ar::assignSource (s, ar::TabAuxOut, 0, 7);
    check (s.tabs[ar::TabAuxOut].rows[0].column == 7, "um destino por linha (substitui)");

    // sourceOscForCell reflete a coluna escolhida.
    const int osc = ar::columnsForTab (ar::TabAuxOut)[7].oscValue;
    check (ar::sourceOscForCell (s, ar::TabAuxOut, 0) == osc, "sourceOscForCell = osc da coluna");

    // Coluna inválida não altera.
    const int before = s.tabs[ar::TabAuxOut].rows[1].column;
    ar::assignSource (s, ar::TabAuxOut, 1, -1);
    ar::assignSource (s, ar::TabAuxOut, 1, 9999);
    check (s.tabs[ar::TabAuxOut].rows[1].column == before, "coluna invalida ignorada");

    // Linha/aba inválida não crash.
    ar::assignSource (s, ar::TabAuxOut, 99, 0);
    ar::assignSource (s, 42, 0, 0);
    check (true, "atribuir em linha/aba invalida nao crasha");
}

static void testTapSwitching()
{
    auto s = ar::makeDefaultState();

    ar::setCellTap (s, ar::TabAuxOut, 0, ar::TapPreEq);
    check (s.tabs[ar::TabAuxOut].rows[0].tap == ar::TapPreEq, "troca de tap");
    check (ar::tapOscForCell (s, ar::TabAuxOut, 0) == ar::TapPreEq, "tapOscForCell = tap");

    // Tap inválido ignorado.
    ar::setCellTap (s, ar::TabAuxOut, 0, 99);
    ar::setCellTap (s, ar::TabAuxOut, 0, -1);
    check (s.tabs[ar::TabAuxOut].rows[0].tap == ar::TapPreEq, "tap invalido ignorado");

    // Aba sem tap: tapOscForCell sempre -1 (local/referência).
    ar::setCellTap (s, ar::TabInput, 0, ar::TapPostEq);
    check (ar::tapOscForCell (s, ar::TabInput, 0) == -1, "aba sem tap: tapOscForCell -1");
    check (ar::cellTapIsLocalOnly (ar::TabInput), "Input tap = local/referencia");
    check (! ar::cellTapIsLocalOnly (ar::TabAuxOut), "AuxOut tap = OSC");

    // baseTapOf / isMuteVariant.
    check (ar::baseTapOf (ar::TapAnalogMute)   == ar::TapAnalog,   "base de Analog+Mute");
    check (ar::baseTapOf (ar::TapPreFaderMute) == ar::TapPreFader, "base de Pre Fader+Mute");
    check (ar::baseTapOf (ar::TapPostFader)    == ar::TapPostFader, "base de Post Fader");
    check (ar::isMuteVariant (ar::TapPostEqMute) && ! ar::isMuteVariant (ar::TapPostEq), "isMuteVariant");
    check (ar::isValidTap (10) && ! ar::isValidTap (11) && ! ar::isValidTap (-1), "isValidTap");
}

static void testDefaultTapAppliedOnAssign()
{
    // defaultTap definido -> vira o tap da célula ao atribuir.
    auto s = ar::makeDefaultState();
    s.defaultTap = ar::TapPreEq;
    ar::assignSource (s, ar::TabAuxOut, 2, 10);
    check (s.tabs[ar::TabAuxOut].rows[2].tap == ar::TapPreEq, "defaultTap aplicado ao atribuir");

    // keep active (-1) + célula sem tap -> usa o tap de fábrica.
    auto s2 = ar::makeDefaultState();
    s2.defaultTap = -1;
    s2.tabs[ar::TabAuxOut].rows[0].tap = -1;
    ar::assignSource (s2, ar::TabAuxOut, 0, 3);
    check (s2.tabs[ar::TabAuxOut].rows[0].tap == ar::TapPostFader, "keep+sem tap -> fabrica");

    // keep active (-1) + célula com tap -> mantém o tap ativo.
    auto s3 = ar::makeDefaultState();
    s3.defaultTap = -1;
    s3.tabs[ar::TabAuxOut].rows[0].tap = ar::TapInput;
    ar::assignSource (s3, ar::TabAuxOut, 0, 4);
    check (s3.tabs[ar::TabAuxOut].rows[0].tap == ar::TapInput, "keep+com tap -> mantem ativo");

    // Abas sem escrita OSC de Tap (Input, USB Returns, Main Out): o campo tap
    // fica em modo local/referência (-1) e NUNCA recebe o Default Signal Tap.
    auto s4 = ar::makeDefaultState();
    s4.defaultTap = ar::TapPreEq;
    ar::assignSource (s4, ar::TabInput, 0, 3);
    check (s4.tabs[ar::TabInput].rows[0].column == 3, "Input: coluna atribuida sem tap");
    check (s4.tabs[ar::TabInput].rows[0].tap == -1, "Input: Default Signal Tap nao grava tap");
    ar::assignSource (s4, ar::TabUsbReturns, 2, 4);
    check (s4.tabs[ar::TabUsbReturns].rows[2].tap == -1, "USB Returns: tap permanece -1");
    ar::assignSource (s4, ar::TabMainOut, 0, 1);
    check (s4.tabs[ar::TabMainOut].rows[0].tap == -1, "Main Out: tap permanece -1");
}

static void testSerialization()
{
    auto s = ar::makeDefaultState();
    s.defaultTap = ar::TapPreFader;
    ar::assignSource (s, ar::TabAuxOut, 0, 20);
    ar::setCellTap (s, ar::TabAuxOut, 0, ar::TapPostEq);
    ar::assignSource (s, ar::TabUsbSends, 5, 30);
    ar::setCellTap (s, ar::TabUsbSends, 5, ar::TapAnalogMute);
    ar::assignSource (s, ar::TabMainOut, 1, 5);

    const auto xml = ar::stateToXml (s);
    check (xml.isNotEmpty() && xml.contains ("routingState"), "stateToXml nao vazio");

    ar::RoutingState back;
    check (ar::stateFromXml (xml, back), "stateFromXml ok");
    check (statesEqual (s, back), "roundtrip de estado (celulas + defaultTap)");

    // XML inválido -> false.
    ar::RoutingState bad;
    check (! ar::stateFromXml ("isso nao é xml <<<", bad), "xml invalido = false");

    // Sanidade: coluna/tap fora da faixa são corrigidos para o padrão.
    juce::XmlElement manual ("routingState");
    manual.setAttribute ("defaultTap", ar::TapPostFader);

    for (int t = 0; t < ar::kNumTabs; ++t)
    {
        auto* tabEl = new juce::XmlElement ("tab");
        tabEl->setAttribute ("id", t);

        for (int r = 0; r < ar::rowCountForTab (t); ++r)
        {
            auto* rowEl = new juce::XmlElement ("row");
            rowEl->setAttribute ("c", 99999);   // fora de faixa
            rowEl->setAttribute ("t", 99999);   // inválido
            tabEl->addChildElement (rowEl);
        }

        manual.addChildElement (tabEl);
    }

    ar::RoutingState fixed;
    check (ar::stateFromXml (manual.toString(), fixed), "estado fora de faixa carrega");
    check (fixed.tabs[ar::TabAuxOut].rows[0].column == ar::columnIndexForOsc (ar::TabAuxOut, 26),
           "coluna fora de faixa -> padrão (Bus 1)");
    check (fixed.tabs[ar::TabAuxOut].rows[0].tap == ar::TapPostFader, "tap inválido -> fábrica");

    // XML legado com tap gravado em aba sem pos: normaliza para -1 (local/ref).
    juce::XmlElement legacy ("routingState");
    legacy.setAttribute ("defaultTap", ar::TapPostFader);

    for (int t = 0; t < ar::kNumTabs; ++t)
    {
        auto* tabEl = new juce::XmlElement ("tab");
        tabEl->setAttribute ("id", t);

        for (int r = 0; r < ar::rowCountForTab (t); ++r)
        {
            auto* rowEl = new juce::XmlElement ("row");
            rowEl->setAttribute ("c", 0);
            rowEl->setAttribute ("t", ar::TapPreEq);
            tabEl->addChildElement (rowEl);
        }

        legacy.addChildElement (tabEl);
    }

    ar::RoutingState legacyBack;
    check (ar::stateFromXml (legacy.toString(), legacyBack), "xml legado carrega");
    check (legacyBack.tabs[ar::TabInput].rows[0].tap == -1
               && legacyBack.tabs[ar::TabUsbReturns].rows[0].tap == -1
               && legacyBack.tabs[ar::TabMainOut].rows[0].tap == -1,
           "xml legado: abas sem pos normalizam tap para -1");
    check (legacyBack.tabs[ar::TabAuxOut].rows[0].tap == ar::TapPreEq,
           "xml legado: aba com pos preserva tap");
}

static void testPresetBook()
{
    ar::PresetBook book;
    check (book.empty() && book.size() == 0, "book vazio");

    auto a = ar::makeDefaultState();
    ar::assignSource (a, ar::TabAuxOut, 0, 10);
    auto b = ar::makeDefaultState();
    ar::assignSource (b, ar::TabAuxOut, 1, 20);

    book.upsert ("A", a);
    book.upsert ("B", b);
    check (book.size() == 2, "book com 2 presets");
    check (book.names()[0] == "A" && book.names()[1] == "B", "nomes preservados");

    // upsert do mesmo nome substitui.
    auto a2 = ar::makeDefaultState();
    ar::assignSource (a2, ar::TabAuxOut, 0, 33);
    book.upsert ("A", a2);
    check (book.size() == 2, "upsert nao duplica");
    ar::RoutingState got;
    check (book.get ("A", got) && got.tabs[ar::TabAuxOut].rows[0].column == 33, "upsert substitui");

    // Nome vazio ignorado.
    book.upsert ("   ", a);
    check (book.size() == 2, "nome vazio ignorado");

    // Roundtrip XML.
    const auto xml = book.toXml();
    auto back = ar::PresetBook::fromXml (xml);
    check (back.size() == 2, "roundtrip book (2 presets)");
    ar::RoutingState ba, bb;
    check (back.get ("A", ba) && statesEqual (ba, a2), "roundtrip preset A");
    check (back.get ("B", bb) && statesEqual (bb, b), "roundtrip preset B");

    // inexistente / remoção.
    check (! book.get ("Z", got), "get inexistente = false");
    book.remove ("A");
    check (book.size() == 1 && ! book.get ("A", got), "remove funciona");

    // XML inválido -> book vazio (sem crash).
    auto junk = ar::PresetBook::fromXml ("{{{ nao é xml");
    check (junk.empty(), "xml invalido -> book vazio");
}

// Política do Default Signal Tap: com applyDefaultTap=false (pos lido da mesa
// sincronizado), a atribuição da fonte NÃO toca no tap da célula.
static void testApplyDefaultTapPolicy()
{
    auto s = ar::makeDefaultState();
    check (s.defaultTap == ar::TapPostFader, "default tap inicial = Post Fader");

    // Célula com tap próprio (simulando pos lido da mesa).
    ar::setCellTap (s, ar::TabAuxOut, 0, ar::TapPreEq);
    check (s.tabs[ar::TabAuxOut].rows[0].tap == ar::TapPreEq, "tap pré-definido");

    // applyDefaultTap=false: coluna muda, tap é PRESERVADO (não sobrescreve).
    ar::assignSource (s, ar::TabAuxOut, 0, 10, false);
    check (s.tabs[ar::TabAuxOut].rows[0].column == 10, "coluna alterada (applyDefaultTap=false)");
    check (s.tabs[ar::TabAuxOut].rows[0].tap == ar::TapPreEq, "tap preservado (não sobrescreve pos da mesa)");

    // applyDefaultTap=true (padrão): o defaultTap vira o tap da célula.
    ar::assignSource (s, ar::TabAuxOut, 1, 10);
    check (s.tabs[ar::TabAuxOut].rows[1].column == 10, "coluna alterada (padrão)");
    check (s.tabs[ar::TabAuxOut].rows[1].tap == ar::TapPostFader, "tap = defaultTap (padrão)");

    // Assinatura de 4 argumentos continua equivalente a applyDefaultTap=true.
    auto s2 = ar::makeDefaultState();
    ar::setCellTap (s2, ar::TabAuxOut, 2, ar::TapInput);
    ar::assignSource (s2, ar::TabAuxOut, 2, 5);   // 4 args
    check (s2.tabs[ar::TabAuxOut].rows[2].tap == ar::TapPostFader, "4 args = applyDefaultTap=true");
}

// Ponte com o LoopbackDialog: resumo da rota + aviso de inconsistência.
static void testLoopbackBridge()
{
    auto s = ar::makeDefaultState();

    // --- cellSummary ---
    // Aux Out padrão row0 = Bus 1 (col 26), tap Post Fader.
    check (ar::cellSummary (s, ar::TabAuxOut, 0) == juce::String::fromUTF8 ("Bus 1 · Post Fader"),
           "cellSummary Bus 1 · Post Fader");

    // Atribuir Ch 11 (col 10) -> "Ch 11 · Post Fader".
    ar::assignSource (s, ar::TabAuxOut, 0, 10);
    check (ar::cellSummary (s, ar::TabAuxOut, 0) == juce::String::fromUTF8 ("Ch 11 · Post Fader"),
           "cellSummary Ch 11 · Post Fader");

    // Aba sem tap (USB Returns): só o rótulo da coluna, sem "· tap".
    check (ar::cellSummary (s, ar::TabUsbReturns, 0) == juce::String::fromUTF8 ("U 01"),
           "cellSummary USB Returns sem tap");

    // Célula sem atribuição.
    s.tabs[(size_t) ar::TabAuxOut].rows[3].column = -1;
    check (ar::cellSummary (s, ar::TabAuxOut, 3) == juce::String::fromUTF8 ("(sem atribuição)"),
           "cellSummary sem atribuição");

    // --- routeSummaryForDestination ---
    // dest 12 = Aux 6 (aux0 = 5).
    const auto auxSum = ar::routeSummaryForDestination (s, 12);
    check (auxSum.startsWith (juce::String::fromUTF8 ("Aux 6 ← ")), "routeSummary Aux 6 prefixo");
    check (auxSum.contains (juce::String::fromUTF8 ("Bus 6")), "routeSummary Aux 6 <- Bus 6 (padrão)");

    // dest 3 = Bus 3 (fora da matriz).
    const auto busSum = ar::routeSummaryForDestination (s, 3);
    check (busSum.contains (juce::String::fromUTF8 ("Bus 3")), "routeSummary Bus 3");
    check (busSum.contains (juce::String::fromUTF8 ("SENDS")), "routeSummary Bus menciona SENDS");

    // dest 0 = Main LR; dest 13 = Ch Direct.
    check (ar::routeSummaryForDestination (s, 0).contains (juce::String::fromUTF8 ("Main LR")), "routeSummary Main LR");
    check (ar::routeSummaryForDestination (s, 13).contains (juce::String::fromUTF8 ("Ch Direct")), "routeSummary Ch Direct");
    check (ar::routeSummaryForDestination (s, 99).isEmpty(), "routeSummary dest inválido vazio");

    // --- usbSendSummary ---
    // USB Sends row 10 (Out 11), padrão Ch 11 (col 10), tap Analog.
    check (ar::usbSendSummary (s, 10) == juce::String::fromUTF8 ("USB Out 11 ← Ch 11 · Analog"),
           "usbSendSummary Out 11");
    check (ar::usbSendSummary (s, 99).isEmpty(), "usbSendSummary linha inválida vazia");

    // --- routeConsistencyWarning ---
    // Aux 6 (dest 12) <- Ch 11 (col 10). outIdx deve ser 10 (Out 11).
    ar::assignSource (s, ar::TabAuxOut, 5, 10);   // Aux 6 <- Ch 11

    // IO de Saída = Out 11 (outIdx 10) e USB Returns do canal 11 = U 11 (padrão): sem aviso.
    check (ar::routeConsistencyWarning (s, 12, 10).isEmpty(), "sem aviso quando coerente (Out 11 / Ch 11)");

    // IO de Saída = Out 3 (outIdx 2): diverge de Ch 11 -> aviso.
    const auto w1 = ar::routeConsistencyWarning (s, 12, 2);
    check (w1.contains (juce::String::fromUTF8 ("Ch 11")), "aviso menciona Ch 11");
    check (w1.contains (juce::String::fromUTF8 ("Out 3")), "aviso menciona Out 3");

    // Origem não-canal (Bus) -> sem aviso (a cadeia do loopback não depende de Out==K).
    ar::assignSource (s, ar::TabAuxOut, 5, 26);   // Aux 6 <- Bus 1
    check (ar::routeConsistencyWarning (s, 12, 2).isEmpty(), "sem aviso quando origem é Bus");

    // Canal 11 não recebe U 11 na USB Returns -> aviso.
    ar::assignSource (s, ar::TabAuxOut, 5, 10);           // Aux 6 <- Ch 11
    ar::assignSource (s, ar::TabUsbReturns, 10, 0);       // Ch 11 <- U 01 (errado)
    const auto w2 = ar::routeConsistencyWarning (s, 12, 10);
    check (w2.contains (juce::String::fromUTF8 ("USB Returns")), "aviso menciona USB Returns");
    check (w2.contains (juce::String::fromUTF8 ("canal 11")), "aviso menciona canal 11");

    // Destino Main LR (0) -> nunca há aviso (fora da matriz Aux).
    check (ar::routeConsistencyWarning (s, 0, 2).isEmpty(), "Main LR sem aviso");

    // --- USB Sends: aviso quando a linha do IO de Saída diverge do padrão ---
    ar::RoutingState us = ar::makeDefaultState();

    // Patch de fábrica: Out 11 -> linha 11 = Ch 11; Out 18 -> linha 18 = Aux R.
    check (ar::usbSendConsistencyWarning (us, 10).isEmpty(), "USB Sends padrão Out 11 sem aviso");
    check (ar::usbSendConsistencyWarning (us, 17).isEmpty(), "USB Sends padrão Out 18 (Aux R) sem aviso");
    check (ar::usbSendConsistencyWarning (us, -1).isEmpty()
               && ar::usbSendConsistencyWarning (us, 99).isEmpty(),
           "USB Sends linha inválida sem aviso");

    // Linha 11 trocada para Bus 2 -> aviso menciona USB Out 11, origem e padrão Ch 11.
    ar::assignSource (us, ar::TabUsbSends, 10, 26 + 1);   // Bus 2
    const auto wUsb = ar::usbSendConsistencyWarning (us, 10);
    check (wUsb.contains (juce::String::fromUTF8 ("USB Out 11")), "aviso USB Sends menciona USB Out 11");
    check (wUsb.contains (juce::String::fromUTF8 ("Bus 2")), "aviso USB Sends menciona origem Bus 2");
    check (wUsb.contains (juce::String::fromUTF8 ("padrão Ch 11")), "aviso USB Sends menciona padrão Ch 11");

    // O aviso da USB Sends também aparece via routeConsistencyWarning (Main LR).
    const auto wUsbMain = ar::routeConsistencyWarning (us, 0, 10);
    check (wUsbMain.contains (juce::String::fromUTF8 ("USB Sends")), "routeConsistencyWarning inclui USB Sends");

    // Divergência na rota Aux tem prioridade sobre o aviso de USB Sends.
    ar::assignSource (us, ar::TabAuxOut, 5, 10);   // Aux 6 <- Ch 11
    const auto wAuxFirst = ar::routeConsistencyWarning (us, 12, 2);   // Out 3 != Ch 11
    check (wAuxFirst.contains (juce::String::fromUTF8 ("IO de Saída selecionado é Out 3")),
           "aviso da rota Aux tem prioridade");
}

static void testTapLabels()
{
    check (ar::kNumBaseTaps == 6, "6 taps base");
    check (ar::kBaseTaps[0] == ar::TapAnalog   && ar::kBaseTaps[1] == ar::TapInput
            && ar::kBaseTaps[2] == ar::TapPreEq && ar::kBaseTaps[3] == ar::TapPostEq
            && ar::kBaseTaps[4] == ar::TapPreFader && ar::kBaseTaps[5] == ar::TapPostFader,
           "taps base = Analog/Input/PreEQ/PostEQ/PreFader/PostFader");

    check (juce::String::fromUTF8 (ar::tapLabel (ar::TapAnalog))       == "Analog",          "label Analog");
    check (juce::String::fromUTF8 (ar::tapLabel (ar::TapAnalogMute))   == "Analog + Mute",   "label Analog + Mute");
    check (juce::String::fromUTF8 (ar::tapLabel (ar::TapPostEq))       == "Post EQ",         "label Post EQ");
    check (juce::String::fromUTF8 (ar::tapLabel (ar::TapPostFader))    == "Post Fader",      "label Post Fader");
    check (juce::String::fromUTF8 (ar::tapLabel (ar::TapPreFaderMute)) == "Pre Fader + Mute", "label Pre Fader + Mute");
}

// Regressão do seletor "Default Signal Tap": o ComboBox do JUCE rejeita item
// ID 0, então a conversão precisa ser por ID estável (keep = 1; bases 2..7) e
// nunca por getSelectedItemIndex(). Post Fader (10) tem de continuar 10.
static void testDefaultTapComboMapping()
{
    check (ar::kDefaultTapKeepId != 0, "combo: ID de keep nunca é 0 (JUCE rejeita)");
    check (ar::defaultTapComboId (-1) == ar::kDefaultTapKeepId, "combo: keep -> ID de keep");
    check (ar::defaultTapComboId (ar::TapAnalog) == 2, "combo: Analog -> ID 2");
    check (ar::defaultTapComboId (ar::TapPreFader) == 6, "combo: Pre Fader -> ID 6");
    check (ar::defaultTapComboId (ar::TapPostFader) == 7, "combo: Post Fader -> ID 7");

    for (int i = 0; i < ar::kNumBaseTaps; ++i)
    {
        const int tap = ar::kBaseTaps[i];
        const int id = ar::defaultTapComboId (tap);
        check (id != 0, "combo: ID de tap base é não-zero");
        check (ar::defaultTapFromComboId (id) == tap, "combo: ID -> tap base roundtrip");
    }

    check (ar::defaultTapFromComboId (ar::defaultTapComboId (ar::TapPostFader)) == ar::TapPostFader,
           "combo: Post Fader -> Post Fader (não Pre Fader)");
    check (ar::defaultTapFromComboId (ar::defaultTapComboId (ar::TapPreFader)) == ar::TapPreFader,
           "combo: Pre Fader -> Pre Fader");
    check (ar::defaultTapFromComboId (ar::defaultTapComboId (-1)) == -1, "combo: keep -> -1");
    check (ar::defaultTapFromComboId (0) == -1 && ar::defaultTapFromComboId (99) == -1,
           "combo: ID inválido -> keep (-1)");
    check (ar::defaultTapComboId (ar::TapAnalogMute) == ar::kDefaultTapKeepId,
           "combo: variante +Mute não tem item próprio (cai em keep)");
}

// Regressão do clique esquerdo: com Default Signal Tap = Post Fader, clicar em
// Aux Out (Aux 1 -> 2R) aplica Post Fader (10), gera pos OSC 10 e mantém abas
// sem pos com tap = -1. Antes, o off-by-one do ComboBox aplicava Pre Fader (8).
static void testLeftClickDefaultPostFader()
{
    auto s = ar::makeDefaultState();

    // Simula a seleção de "Post Fader" no ComboBox pelo ID (não pelo índice).
    const int selectedId = ar::defaultTapComboId (ar::TapPostFader);
    s.defaultTap = ar::defaultTapFromComboId (selectedId);
    check (s.defaultTap == ar::TapPostFader, "clique: seleção Post Fader no combo -> defaultTap 10");

    // Aux Out: "2R" é a coluna 21 (FX 2R, p16src = 21).
    const auto& auxCols = ar::columnsForTab (ar::TabAuxOut);
    const int col2R = ar::columnIndexForOsc (ar::TabAuxOut, 21);
    check (col2R == 21 && col2R < (int) auxCols.size() && auxCols[(size_t) col2R].label == "2R",
           "clique: Aux Out coluna 2R = índice/OSC 21");

    ar::assignSource (s, ar::TabAuxOut, 0, col2R);   // onCellLeftClick (applyDefaultTap=true)

    const auto& cell = s.tabs[ar::TabAuxOut].rows[0];
    check (cell.column == col2R, "clique: Aux 1 -> 2R");
    check (cell.tap == ar::TapPostFader, "clique: tap = Post Fader (10), não Pre Fader (8)");
    check (! ar::isMuteVariant (cell.tap) && ar::baseTapOf (cell.tap) == ar::TapPostFader,
           "clique: render = contorno ciano (Post Fader sem +Mute)");
    check (ar::tapOscForCell (s, ar::TabAuxOut, 0) == ar::TapPostFader,
           "clique: pos OSC = 10 (POST)");
    check (ar::tapAddress (ar::TabAuxOut, 0) == "/routing/aux/01/pos", "clique: endereço pos aux 01");
    check (ar::sourceOscForCell (s, ar::TabAuxOut, 0) == 21, "clique: src OSC = 21 (2R)");
    check (ar::sourceAddress (ar::TabAuxOut, 0) == "/routing/aux/01/src", "clique: endereço src aux 01");
    check (juce::String::fromUTF8 (ar::tapLabel (cell.tap)) == "Post Fader",
           "clique: rótulo = Post Fader (legenda)");

    // Mesmo com o mixer tendo lido Pre Fader antes (Synced), o clique com o
    // Default Post Fader aplica Post Fader — não preserva o pos antigo.
    s.tabs[ar::TabAuxOut].rows[0].tap = ar::TapPreFader;
    ar::assignSource (s, ar::TabAuxOut, 0, col2R);
    check (s.tabs[ar::TabAuxOut].rows[0].tap == ar::TapPostFader,
           "clique: Default Post Fader prevalece sobre pos antigo (Synced/Stale/Local-only)");

    // Abas sem pos continuam em modo local/referência (tap = -1, sem OSC pos).
    ar::assignSource (s, ar::TabInput, 0, 1);
    ar::assignSource (s, ar::TabUsbReturns, 0, 1);
    ar::assignSource (s, ar::TabMainOut, 0, 1);
    check (s.tabs[ar::TabInput].rows[0].tap == -1
               && s.tabs[ar::TabUsbReturns].rows[0].tap == -1
               && s.tabs[ar::TabMainOut].rows[0].tap == -1,
           "clique: abas sem pos mantêm tap -1");
    check (ar::tapOscForCell (s, ar::TabInput, 0) == -1
               && ar::tapOscForCell (s, ar::TabUsbReturns, 0) == -1
               && ar::tapOscForCell (s, ar::TabMainOut, 0) == -1,
           "clique: abas sem pos não geram pos OSC");
}

// Clique direito (troca de pos por célula) + round-trip XML/OSC do pos.
static void testRightClickTapRoundtripXmlOsc()
{
    auto s = ar::makeDefaultState();
    const int col2R = ar::columnIndexForOsc (ar::TabAuxOut, 21);
    ar::assignSource (s, ar::TabAuxOut, 0, col2R);   // tap Post Fader pelo default
    check (s.tabs[ar::TabAuxOut].rows[0].tap == ar::TapPostFader, "roundtrip: tap inicial Post Fader");

    // Clique direito escolhe "Pre Fader + Mute" (OSC pos = 9, base magenta).
    ar::setCellTap (s, ar::TabAuxOut, 0, ar::TapPreFaderMute);
    check (s.tabs[ar::TabAuxOut].rows[0].tap == ar::TapPreFaderMute,
           "clique direito: tap = Pre Fader + Mute (9)");
    check (ar::tapOscForCell (s, ar::TabAuxOut, 0) == 9, "clique direito: pos OSC = 9");
    check (ar::baseTapOf (ar::tapOscForCell (s, ar::TabAuxOut, 0)) == ar::TapPreFader
               && ar::isMuteVariant (ar::tapOscForCell (s, ar::TabAuxOut, 0)),
           "clique direito: render = Pre Fader +Mute (magenta cheio)");

    // Round-trip XML: pos, coluna e defaultTap preservados.
    ar::RoutingState back;
    check (ar::stateFromXml (ar::stateToXml (s), back), "roundtrip XML: carrega estado");
    check (back.tabs[ar::TabAuxOut].rows[0].column == col2R
               && back.tabs[ar::TabAuxOut].rows[0].tap == ar::TapPreFaderMute
               && back.defaultTap == ar::TapPostFader,
           "roundtrip XML: coluna/tap/defaultTap preservados");

    // Round-trip OSC: endereço + valor do pos batem com o enviado à mesa; o
    // valor lido de volta alimenta a mesma célula.
    const auto posAddr = ar::tapAddress (ar::TabAuxOut, 0);
    const int posVal = ar::tapOscForCell (s, ar::TabAuxOut, 0);
    check (posAddr == "/routing/aux/01/pos" && posVal == 9, "roundtrip OSC: /routing/aux/01/pos = 9");

    ar::RoutingState fromMixer = ar::makeDefaultState();
    if (ar::isValidTap (posVal))
        ar::setCellTap (fromMixer, ar::TabAuxOut, 0, posVal);   // readback aplicado à célula
    check (ar::tapOscForCell (fromMixer, ar::TabAuxOut, 0) == 9
               && ar::cellSummary (fromMixer, ar::TabAuxOut, 0).contains ("Pre Fader + Mute"),
           "roundtrip OSC: readback de pos restaura Pre Fader + Mute");

    // Troca de volta para Post Fader pelo clique direito e round-trip.
    ar::setCellTap (s, ar::TabAuxOut, 0, ar::TapPostFader);
    check (ar::stateFromXml (ar::stateToXml (s), back)
               && back.tabs[ar::TabAuxOut].rows[0].tap == ar::TapPostFader
               && ar::tapOscForCell (back, ar::TabAuxOut, 0) == 10,
           "roundtrip: clique direito de volta para Post Fader (10) sobrevive ao XML");
}

// settings.xml legado/corrompido não contamina o Default Signal Tap do clique.
static void testDefaultTapXmlSanitize()
{
    juce::XmlElement root ("routingState");
    ar::RoutingState out;

    root.setAttribute ("defaultTap", ar::TapPreFaderMute);   // variante +Mute legada
    check (ar::stateFromXml (root.toString(), out) && out.defaultTap == ar::TapPreFader,
           "XML legado: defaultTap +Mute normaliza para a base (Pre Fader)");

    root.setAttribute ("defaultTap", 999);
    check (ar::stateFromXml (root.toString(), out) && out.defaultTap == ar::TapPostFader,
           "XML inválido: defaultTap volta para Post Fader");

    root.setAttribute ("defaultTap", -1);
    check (ar::stateFromXml (root.toString(), out) && out.defaultTap == -1,
           "XML: keep active tap (-1) preservado");

    root.setAttribute ("defaultTap", ar::TapPostFader);
    check (ar::stateFromXml (root.toString(), out) && out.defaultTap == ar::TapPostFader,
           "XML: Post Fader preservado");
}

int main()
{
    testTabsAndColumns();
    testColumnMapping();
    testRowLabels();
    testOscAddresses();
    testFactoryDefaults();
    testOneDestinationPerRow();
    testTapSwitching();
    testDefaultTapAppliedOnAssign();
    testApplyDefaultTapPolicy();
    testDefaultTapComboMapping();
    testLeftClickDefaultPostFader();
    testRightClickTapRoundtripXmlOsc();
    testDefaultTapXmlSanitize();
    testLoopbackBridge();
    testSerialization();
    testPresetBook();
    testTapLabels();

    if (failures == 0)
    {
        std::cout << "XAirRoutingTests: OK" << std::endl;
        return 0;
    }

    std::cerr << "XAirRoutingTests: " << failures << " falha(s)" << std::endl;
    return 1;
}