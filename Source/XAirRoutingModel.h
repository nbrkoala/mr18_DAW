#pragma once

#include <juce_core/juce_core.h>
#include <array>
#include <utility>
#include <vector>

// ============================================================================
// Modelo de dados do roteamento In/Out (inspirado na tela In/Out do X AIR
// Edit), para Midas MR18 / Behringer XR18 / X18.
//
// CAMADA PURA (sem GUI, sem socket): tudo aqui é determinístico e testável.
// A UI (XAirRoutingPanel.h) e o transporte OSC (MR18Osc.h) consome este modelo.
//
// ENDEREÇOS OSC — apenas os REAIS e documentados para a linha X-Air/MR18
// (espaço /routing/... e /ch/NN/config/...; nada foi inventado):
//
//   Aba            Origem (src)                    Tap (pos)
//   -------------  ------------------------------  ---------------------------
//   Input          /ch/NN/config/insrc   (enum)    — (não existe pos)
//   USB Returns    /ch/NN/config/rtnsrc  (enum)    — (não existe pos)
//   USB Sends      /routing/usb/NN/src   (enum)    /routing/usb/NN/pos
//   Ultranet       /routing/p16/NN/src   (enum)    /routing/p16/NN/pos
//   Aux Out        /routing/aux/NN/src   (enum)    /routing/aux/NN/pos
//   Main Out       /routing/main/NN/src  (enum)    — (não existe pos)
//
//   NN = índice da linha + 1, com dois dígitos (%02d). Todos os caminhos são
//   `access: rw` no protocolo X-Air. Abas sem `pos` rodam em MODO LOCAL /
//   REFERÊNCIA para o Tap (a UI avisa e NÃO envia mensagem inválida).
//
// ENUMS (ordem = índice OSC enviado à mesa):
//   insrc     : In01..In16, L(Aux L), R(Aux R), OFF            (19)
//   usbmono   : U01..U18                                       (18)
//   routingsrc: Ch01..Ch16, AuxL, AuxR, Fx1L..Fx4R, Bus1..6,
//               Send1..4, L, R                                 (38)
//   p16src    : routingsrc + U01..U18                          (56)
//   mainsrc   : LR, MON, U0102..U1718                          (11)
//   routetap  : AIN, AIN+M, IN, IN+M, PREEQ, PREEQ+M,
//               POSTEQ, POSTEQ+M, PRE, PRE+M, POST             (11)
// ============================================================================

namespace XAirRouting
{
    //--------------------------------------------------------------------------
    // Signal Tap (enum `routetap` da X Air, na ordem do catálogo, 0..10).
    // Cada tap base tem uma variante "+ Mute" (ímpar), exceto Post Fader.
    //--------------------------------------------------------------------------
    enum RoutingTap
    {
        TapAnalog       = 0,    // AIN
        TapAnalogMute   = 1,    // AIN+M
        TapInput        = 2,    // IN
        TapInputMute    = 3,    // IN+M
        TapPreEq        = 4,    // PREEQ
        TapPreEqMute    = 5,    // PREEQ+M
        TapPostEq       = 6,    // POSTEQ
        TapPostEqMute   = 7,    // POSTEQ+M
        TapPreFader     = 8,    // PRE
        TapPreFaderMute = 9,    // PRE+M
        TapPostFader    = 10,   // POST
        kNumRoutingTaps = 11
    };

    inline bool isValidTap (int tap) { return tap >= 0 && tap < kNumRoutingTaps; }

    // Tap base (sem mute) de um tap: pares são base, ímpares são a variante +M.
    inline int baseTapOf (int tap)
    {
        return isValidTap (tap) ? (tap % 2 == 0 ? tap : tap - 1) : -1;
    }

    inline bool isMuteVariant (int tap) { return isValidTap (tap) && (tap % 2 == 1); }

    inline const char* tapLabel (int tap)
    {
        switch (tap)
        {
            case TapAnalog:     return "Analog";
            case TapAnalogMute: return "Analog + Mute";
            case TapInput:      return "Input";
            case TapInputMute:  return "Input + Mute";
            case TapPreEq:      return "Pre EQ";
            case TapPreEqMute:  return "Pre EQ + Mute";
            case TapPostEq:     return "Post EQ";
            case TapPostEqMute: return "Post EQ + Mute";
            case TapPreFader:   return "Pre Fader";
            case TapPreFaderMute: return "Pre Fader + Mute";
            case TapPostFader:  return "Post Fader";
            default:            return "";
        }
    }

    // Os 6 taps base exibidos na legenda / seletor "Default Signal Tap".
    constexpr int kBaseTaps[] = { TapAnalog, TapInput, TapPreEq, TapPostEq, TapPreFader, TapPostFader };
    constexpr int kNumBaseTaps = 6;

    // IDs estáveis do ComboBox "Default Signal Tap". O JUCE rejeita item ID 0
    // (reservado para "sem seleção"), então "keep active tap" usa 1 e os taps
    // base usam 2..kNumBaseTaps+1. A conversão é SEMPRE por ID (nunca por
    // getSelectedItemIndex(), que depende dos itens efetivamente montados).
    constexpr int kDefaultTapKeepId = 1;

    inline int defaultTapComboId (int tap)
    {
        if (tap < 0)
            return kDefaultTapKeepId;

        for (int i = 0; i < kNumBaseTaps; ++i)
            if (kBaseTaps[i] == tap)
                return i + 2;

        return kDefaultTapKeepId;
    }

    inline int defaultTapFromComboId (int itemId)
    {
        const int i = itemId - 2;
        return (i >= 0 && i < kNumBaseTaps) ? kBaseTaps[i] : -1;
    }

    //--------------------------------------------------------------------------
    // Abas da tela In/Out (ordem = barra de abas do X AIR Edit).
    //--------------------------------------------------------------------------
    enum RoutingTab
    {
        TabInput      = 0,
        TabUsbReturns = 1,
        TabUsbSends   = 2,
        TabUltranet   = 3,
        TabAuxOut     = 4,
        TabMainOut    = 5,
        kNumTabs      = 6
    };

    inline bool isValidTab (int t) { return t >= 0 && t < kNumTabs; }

    inline const char* tabTitle (int t)
    {
        switch (t)
        {
            case TabInput:      return "Input";
            case TabUsbReturns: return "USB Returns";
            case TabUsbSends:   return "USB Sends";
            case TabUltranet:   return "Ultranet";
            case TabAuxOut:     return "Aux Out";
            case TabMainOut:    return "Main Out";
            default:            return "";
        }
    }

    //--------------------------------------------------------------------------
    // Coluna (fonte) de uma aba: rótulo, grupo e valor OSC enviado à mesa.
    //--------------------------------------------------------------------------
    struct Column
    {
        juce::String label;    // ex.: "Ch 01", "Bus 3", "U 07"
        juce::String group;    // ex.: "Channel", "Bus", "USB"
        int oscValue;          // índice do enum enviado por OSC
    };

    inline const std::vector<Column>& columnsForTab (int tab)
    {
        static const std::vector<Column> empty;

        // Construídos uma única vez (thread-safe em C++11).
        static const std::vector<std::vector<Column>> tables = []
        {
            std::vector<std::vector<Column>> t (kNumTabs);

            auto pad = [] (int n) { return juce::String (n).paddedLeft ('0', 2); };

            // ---- Input (enum insrc): In01..16, Aux L, Aux R, OFF ----
            {
                auto& c = t[TabInput];
                for (int i = 0; i < 16; ++i)
                    c.push_back ({ "In " + pad (i + 1), "Input", i });
                c.push_back ({ "L", "Aux In", 16 });
                c.push_back ({ "R", "Aux In", 17 });
                c.push_back ({ "Off", "Off", 18 });
            }

            // ---- USB Returns (enum usbmono): U01..U18 ----
            {
                auto& c = t[TabUsbReturns];
                for (int i = 0; i < 18; ++i)
                    c.push_back ({ "U " + pad (i + 1), "USB Return", i });
            }

            // ---- Núcleo comum routingsrc (Ch01..16, Aux L/R, FX, Bus, Effect, Main)
            auto fillRoutingsrc = [&] (std::vector<Column>& c)
            {
                for (int i = 0; i < 16; ++i)
                    c.push_back ({ "Ch " + pad (i + 1), "Channel", i });
                c.push_back ({ "Aux L", "Aux In", 16 });
                c.push_back ({ "Aux R", "Aux In", 17 });
                const char* fx[] = { "1L", "1R", "2L", "2R", "3L", "3R", "4L", "4R" };
                for (int i = 0; i < 8; ++i)
                    c.push_back ({ juce::String (fx[i]), "FX", 18 + i });
                for (int i = 0; i < 6; ++i)
                    c.push_back ({ "Bus " + juce::String (i + 1), "Bus", 26 + i });
                for (int i = 0; i < 4; ++i)
                    c.push_back ({ "Effect " + juce::String (i + 1), "Effect", 32 + i });
                c.push_back ({ "Main L", "Main", 36 });
                c.push_back ({ "Main R", "Main", 37 });
            };

            // ---- USB Sends (enum routingsrc) ----
            fillRoutingsrc (t[TabUsbSends]);

            // ---- Ultranet e Aux Out (enum p16src = routingsrc + U01..18) ----
            for (int outTab : { TabUltranet, TabAuxOut })
            {
                auto& c = t[(size_t) outTab];
                fillRoutingsrc (c);
                for (int i = 0; i < 18; ++i)
                    c.push_back ({ "U " + pad (i + 1), "USB", 38 + i });
            }

            // ---- Main Out (enum mainsrc): LR, MON, U0102..U1718 ----
            {
                auto& c = t[TabMainOut];
                c.push_back ({ "LR", "Main", 0 });
                c.push_back ({ "MON", "Monitor", 1 });
                const char* pairs[] = { "U 0102", "U 0304", "U 0506", "U 0708", "U 0910",
                                        "U 1112", "U 1314", "U 1516", "U 1718" };
                for (int i = 0; i < 9; ++i)
                    c.push_back ({ juce::String (pairs[i]), "USB", 2 + i });
            }

            return t;
        }();

        return isValidTab (tab) ? tables[(size_t) tab] : empty;
    }

    inline int columnCountForTab (int tab) { return (int) columnsForTab (tab).size(); }

    inline int rowCountForTab (int tab)
    {
        switch (tab)
        {
            case TabInput:      return 16;
            case TabUsbReturns: return 16;
            case TabUsbSends:   return 18;
            case TabUltranet:   return 16;
            case TabAuxOut:     return 6;
            case TabMainOut:    return 2;
            default:            return 0;
        }
    }

    // Tap existe via OSC (`pos`) apenas nestas abas. Nas demais o Tap é
    // local/referência (a UI avisa e não envia).
    inline bool tabHasTap (int tab)
    {
        return tab == TabUsbSends || tab == TabUltranet || tab == TabAuxOut;
    }

    // Fonte sempre tem escrita OSC confirmada nas 6 abas.
    inline bool tabHasSource (int) { return true; }

    inline juce::String rowLabel (int tab, int row)
    {
        const auto pad = [] (int n) { return juce::String (n).paddedLeft ('0', 2); };

        switch (tab)
        {
            case TabInput:      return "Ch " + pad (row + 1);
            case TabUsbReturns: return "Ch " + pad (row + 1);
            case TabUsbSends:   return "USB " + pad (row + 1);
            case TabUltranet:   return "P16 " + pad (row + 1);
            case TabAuxOut:     return "Aux " + juce::String (row + 1);
            case TabMainOut:    return row == 0 ? "Main L/R" : "Phones";
            default:            return {};
        }
    }

    // Tap de fábrica (enum routetap) por aba; -1 quando a aba não tem pos.
    inline int factoryTapForTab (int tab)
    {
        switch (tab)
        {
            case TabUsbSends: return TapAnalog;      // /routing/usb/NN/pos default 0
            case TabUltranet: return TapInputMute;   // /routing/p16/NN/pos default 3
            case TabAuxOut:   return TapPostFader;   // /routing/aux/NN/pos default 10
            default:          return -1;
        }
    }

    // Fonte de fábrica (valor OSC) por linha; -1 se inválido.
    inline int factorySourceOsc (int tab, int row)
    {
        if (row < 0 || row >= rowCountForTab (tab))
            return -1;

        switch (tab)
        {
            case TabInput:      return row;                       // In 01..16
            case TabUsbReturns: return row;                       // U 01..16
            case TabUsbSends:   return juce::jmin (row, 17);      // Ch.., Aux L/R
            case TabUltranet:   return row;                       // Ch 01..16
            case TabAuxOut:     return 26 + row;                  // Bus 1..6
            case TabMainOut:    return row == 0 ? 0 : 1;          // LR, MON
            default:            return -1;
        }
    }

    // Índice da coluna (em columnsForTab) que tem certo valor OSC; -1 se não há.
    inline int columnIndexForOsc (int tab, int oscValue)
    {
        const auto& cols = columnsForTab (tab);
        for (int i = 0; i < (int) cols.size(); ++i)
            if (cols[(size_t) i].oscValue == oscValue)
                return i;
        return -1;
    }

    // Rótulo curto para o cabeçalho da matriz (a parte após o último espaço):
    // "Ch 01"->"01", "Bus 3"->"3", "Aux L"->"L", "1L"->"1L", "U 0102"->"0102".
    inline juce::String columnShortLabel (int tab, int colIndex)
    {
        const auto& cols = columnsForTab (tab);

        if (colIndex < 0 || colIndex >= (int) cols.size())
            return {};

        const auto label = cols[(size_t) colIndex].label;
        const int sp = label.lastIndexOfChar (' ');
        return sp >= 0 ? label.substring (sp + 1) : label;
    }

    // Grupos (na ordem) presentes numa aba, para o cabeçalho da matriz.
    inline juce::StringArray columnGroups (int tab)
    {
        juce::StringArray groups;
        for (const auto& c : columnsForTab (tab))
            if (! groups.contains (c.group))
                groups.add (c.group);
        return groups;
    }

    //--------------------------------------------------------------------------
    // Endereços OSC (apenas os reais; ver cabeçalho do arquivo).
    //--------------------------------------------------------------------------
    inline juce::String sourceAddress (int tab, int row)
    {
        if (! isValidTab (tab) || row < 0 || row >= rowCountForTab (tab))
            return {};

        const auto nn = juce::String (row + 1).paddedLeft ('0', 2);

        switch (tab)
        {
            case TabInput:      return "/ch/" + nn + "/config/insrc";
            case TabUsbReturns: return "/ch/" + nn + "/config/rtnsrc";
            case TabUsbSends:   return "/routing/usb/" + nn + "/src";
            case TabUltranet:   return "/routing/p16/" + nn + "/src";
            case TabAuxOut:     return "/routing/aux/" + nn + "/src";
            case TabMainOut:    return "/routing/main/" + nn + "/src";
            default:            return {};
        }
    }

    inline juce::String tapAddress (int tab, int row)
    {
        if (! tabHasTap (tab) || row < 0 || row >= rowCountForTab (tab))
            return {};

        const auto nn = juce::String (row + 1).paddedLeft ('0', 2);

        switch (tab)
        {
            case TabUsbSends: return "/routing/usb/" + nn + "/pos";
            case TabUltranet: return "/routing/p16/" + nn + "/pos";
            case TabAuxOut:   return "/routing/aux/" + nn + "/pos";
            default:          return {};
        }
    }

    //--------------------------------------------------------------------------
    // Estado: UMA coluna (destino) por linha + Tap da célula + Default Tap.
    //--------------------------------------------------------------------------
    struct Cell
    {
        int column = -1;   // índice em columnsForTab(tab); -1 = sem atribuição
        int tap = -1;      // RoutingTap; -1 = usar o tap de fábrica / manter
    };

    struct TabState
    {
        std::vector<Cell> rows;
    };

    struct RoutingState
    {
        std::array<TabState, kNumTabs> tabs;
        int defaultTap = TapPostFader;   // "Default Signal Tap"; -1 = keep active tap
    };

    inline RoutingState makeDefaultState ()
    {
        RoutingState s;

        for (int tab = 0; tab < kNumTabs; ++tab)
        {
            auto& ts = s.tabs[(size_t) tab];
            ts.rows.resize ((size_t) rowCountForTab (tab));

            for (int row = 0; row < rowCountForTab (tab); ++row)
            {
                ts.rows[(size_t) row].column = columnIndexForOsc (tab, factorySourceOsc (tab, row));
                ts.rows[(size_t) row].tap = factoryTapForTab (tab);
            }
        }

        return s;
    }

    inline bool isValidCell (const RoutingState& s, int tab, int row)
    {
        return isValidTab (tab) && row >= 0
               && row < (int) s.tabs[(size_t) tab].rows.size();
    }

    // Atribui uma coluna (destino) à linha. Um destino por linha (substitui).
    // Com applyDefaultTap = true: se defaultTap != keep, vira o tap da célula;
    // senão mantém o tap atual (ou o de fábrica quando ainda não há tap).
    // Com applyDefaultTap = false: o tap NUNCA é tocado — usado quando o pos
    // veio da mesa (readback), para o Default Signal Tap não sobrescrever
    // silenciosamente um pos lido com conexão ativa.
    inline void assignSource (RoutingState& s, int tab, int row, int column,
                              bool applyDefaultTap = true)
    {
        if (! isValidCell (s, tab, row))
            return;

        if (column < 0 || column >= columnCountForTab (tab))
            return;

        auto& cell = s.tabs[(size_t) tab].rows[(size_t) row];
        cell.column = column;

        // Abas sem escrita OSC de Tap (Input, USB Returns, Main Out) ficam em
        // modo local/referência: o campo tap nunca recebe o Default Signal Tap.
        if (! tabHasTap (tab))
        {
            cell.tap = -1;
            return;
        }

        if (applyDefaultTap && isValidTap (s.defaultTap))
            cell.tap = s.defaultTap;
        else if (! isValidTap (cell.tap))
            cell.tap = factoryTapForTab (tab);
    }

    // Troca o Tap de uma célula (apenas se a aba tem tap OSC; caso contrário a
    // UI marca como local/referência — aqui gravamos mesmo assim para o preset).
    inline void setCellTap (RoutingState& s, int tab, int row, int tap)
    {
        if (! isValidCell (s, tab, row) || ! isValidTap (tap))
            return;

        s.tabs[(size_t) tab].rows[(size_t) row].tap = tap;
    }

    // Valor OSC a enviar para a fonte da célula (-1 = sem atribuição).
    inline int sourceOscForCell (const RoutingState& s, int tab, int row)
    {
        if (! isValidCell (s, tab, row))
            return -1;

        const auto& cell = s.tabs[(size_t) tab].rows[(size_t) row];
        const auto& cols = columnsForTab (tab);

        if (cell.column < 0 || cell.column >= (int) cols.size())
            return -1;

        return cols[(size_t) cell.column].oscValue;
    }

    // Valor OSC a enviar para o tap da célula (-1 = sem tap / aba sem pos).
    inline int tapOscForCell (const RoutingState& s, int tab, int row)
    {
        if (! tabHasTap (tab) || ! isValidCell (s, tab, row))
            return -1;

        const auto tap = s.tabs[(size_t) tab].rows[(size_t) row].tap;
        return isValidTap (tap) ? tap : -1;
    }

    // Tap da célula é só local/referência (aba sem escrita OSC de pos)?
    inline bool cellTapIsLocalOnly (int tab) { return ! tabHasTap (tab); }

    //--------------------------------------------------------------------------
    // Serialização (XML) — preset de UMA tabela (todas as abas) + Default
    // Signal Tap. Usa juce::XmlElement (mesmo formato do settings.xml; sem
    // var/ownership). roundtrip fiel + saneamento de valores fora da faixa.
    //--------------------------------------------------------------------------
    inline juce::String stateToXml (const RoutingState& s)
    {
        juce::XmlElement root ("routingState");
        root.setAttribute ("v", 1);
        root.setAttribute ("defaultTap", s.defaultTap);

        for (int tab = 0; tab < kNumTabs; ++tab)
        {
            auto* tabEl = new juce::XmlElement ("tab");
            tabEl->setAttribute ("id", tab);

            for (const auto& cell : s.tabs[(size_t) tab].rows)
            {
                auto* rowEl = new juce::XmlElement ("row");
                rowEl->setAttribute ("c", cell.column);
                rowEl->setAttribute ("t", cell.tap);
                tabEl->addChildElement (rowEl);
            }

            root.addChildElement (tabEl);
        }

        return root.toString();
    }

    inline bool stateFromXml (const juce::String& xml, RoutingState& out)
    {
        auto root = juce::XmlDocument::parse (xml);   // std::unique_ptr<XmlElement>

        if (root == nullptr || root->getTagName() != "routingState")
            return false;

        auto next = makeDefaultState();

        // Default Signal Tap do XML: -1 = keep active tap; taps base (pares)
        // são mantidos; variantes +Mute legadas normalizam para a base; valor
        // corrompido volta ao padrão Post Fader.
        const int rawDefaultTap = root->getIntAttribute ("defaultTap", TapPostFader);

        if (rawDefaultTap == -1)
            next.defaultTap = -1;
        else if (isValidTap (rawDefaultTap))
            next.defaultTap = baseTapOf (rawDefaultTap);
        else
            next.defaultTap = TapPostFader;

        for (auto* tabEl : root->getChildIterator())
        {
            if (tabEl->getTagName() != "tab")
                continue;

            const int tab = tabEl->getIntAttribute ("id", -1);
            if (! isValidTab (tab))
                continue;

            auto& ts = next.tabs[(size_t) tab];
            int rowIndex = 0;

            for (auto* rowEl : tabEl->getChildIterator())
            {
                if (rowEl->getTagName() != "row")
                    continue;

                if (rowIndex < (int) ts.rows.size())
                {
                    ts.rows[(size_t) rowIndex].column = rowEl->getIntAttribute ("c", -1);
                    ts.rows[(size_t) rowIndex].tap = rowEl->getIntAttribute ("t", -1);
                }

                ++rowIndex;
            }
        }

        // Sanidade: coluna/tap fora da faixa voltam ao padrão da linha.
        for (int tab = 0; tab < kNumTabs; ++tab)
        {
            for (int row = 0; row < rowCountForTab (tab); ++row)
            {
                auto& cell = next.tabs[(size_t) tab].rows[(size_t) row];

                if (cell.column < 0 || cell.column >= columnCountForTab (tab))
                    cell.column = columnIndexForOsc (tab, factorySourceOsc (tab, row));

                if (! isValidTap (cell.tap))
                    cell.tap = factoryTapForTab (tab);

                // Abas sem pos não guardam Tap (modo local/referência).
                if (! tabHasTap (tab))
                    cell.tap = -1;
            }
        }

        out = next;
        return true;
    }

    //--------------------------------------------------------------------------
    // Book de presets: nome -> RoutingState, serializado como um documento XML
    // <presetBook><preset name=".."><routingState>..</routingState></preset>..
    //--------------------------------------------------------------------------
    struct PresetBook
    {
        std::vector<std::pair<juce::String, RoutingState>> presets;   // ordenado

        static PresetBook fromXml (const juce::String& xml)
        {
            PresetBook book;
            auto root = juce::XmlDocument::parse (xml);

            if (root == nullptr || root->getTagName() != "presetBook")
                return book;

            for (auto* presetEl : root->getChildIterator())
            {
                if (presetEl->getTagName() != "preset")
                    continue;

                const auto name = presetEl->getStringAttribute ("name");
                auto* stateEl = presetEl->getChildByName ("routingState");

                if (stateEl == nullptr)
                    continue;

                RoutingState st;

                if (stateFromXml (stateEl->toString(), st))
                    book.presets.emplace_back (name, st);
            }

            return book;
        }

        juce::String toXml() const
        {
            juce::XmlElement root ("presetBook");

            for (const auto& [name, state] : presets)
            {
                auto* presetEl = new juce::XmlElement ("preset");
                presetEl->setAttribute ("name", name);

                auto stateEl = juce::XmlDocument::parse (stateToXml (state));

                if (stateEl != nullptr)
                    presetEl->addChildElement (stateEl.release());   // o pai assume a posse

                root.addChildElement (presetEl);
            }

            return root.toString();
        }

        std::vector<juce::String> names() const
        {
            std::vector<juce::String> out;
            out.reserve (presets.size());
            for (const auto& [name, _] : presets)
                out.push_back (name);
            return out;
        }

        void upsert (const juce::String& name, const RoutingState& state)
        {
            if (name.trim().isEmpty())
                return;

            for (auto& [n, s] : presets)
            {
                if (n == name)
                {
                    s = state;
                    return;
                }
            }

            presets.emplace_back (name, state);
        }

        bool get (const juce::String& name, RoutingState& out) const
        {
            for (const auto& [n, s] : presets)
                if (n == name) { out = s; return true; }
            return false;
        }

        void remove (const juce::String& name)
        {
            juce::Array<std::pair<juce::String, RoutingState>> keep;
            for (auto& p : presets)
                if (p.first != name)
                    keep.add (p);
            presets.assign (keep.begin(), keep.end());
        }

        bool empty() const { return presets.empty(); }
        int size() const   { return (int) presets.size(); }
    };

    //--------------------------------------------------------------------------
    // Ponte com o LoopbackDialog: resumo da rota ativa + aviso de
    // inconsistência. Codificação de destino físico (mesma do
    // AppSettings::loopbackDestination): 0 = Main LR, 1..6 = Bus 1..6,
    // 7..12 = Aux 1..6, 13 = Ch Direct.
    // Camada pura: quem chama (LoopbackDialog) só lê o estado persistido em
    // settings.xml — nenhum OSC é escrito aqui.
    //--------------------------------------------------------------------------

    // Rótulo curto de uma célula: coluna + Tap (quando a aba tem tap),
    // ex.: "Ch 11 · Post Fader" ou "(sem atribuição)".
    inline juce::String cellSummary (const RoutingState& s, int tab, int row)
    {
        if (! isValidCell (s, tab, row))
            return {};

        const auto& cell = s.tabs[(size_t) tab].rows[(size_t) row];
        const auto& cols = columnsForTab (tab);

        if (cell.column < 0 || cell.column >= (int) cols.size())
            return juce::String::fromUTF8 ("(sem atribuição)");

        juce::String out = cols[(size_t) cell.column].label;

        if (tabHasTap (tab))
        {
            const int tap = isValidTap (cell.tap) ? cell.tap : factoryTapForTab (tab);

            if (tap >= 0)
                out << " · " << juce::String::fromUTF8 (tapLabel (tap));
        }

        return out;
    }

    // Resumo da rota ativa para um destino físico do LoopbackDialog.
    inline juce::String routeSummaryForDestination (const RoutingState& s, int physicalDestination)
    {
        const auto u = [] (const char* t) { return juce::String::fromUTF8 (t); };

        if (physicalDestination >= 7 && physicalDestination <= 12)
        {
            const int aux0 = physicalDestination - 7;
            return u ("Aux ") + juce::String (aux0 + 1) + u (" ← ")
                   + cellSummary (s, TabAuxOut, aux0);
        }

        if (physicalDestination >= 1 && physicalDestination <= 6)
            return u ("Bus ") + juce::String (physicalDestination)
                   + u (" ← envios dos canais (/ch/NN/mix/0") + juce::String (physicalDestination)
                   + u (") — alimentado pelos SENDS, fora da matriz In/Out");

        if (physicalDestination == 0)
            return u ("Main LR ← mix principal (faders dos canais + /ch/NN/mix/lr)");

        if (physicalDestination == 13)
            return u ("Ch Direct ← direct out do canal (fora da matriz In/Out)");

        return {};
    }

    // Resumo da aba USB Sends para a saída USB selecionada (out0):
    // ex.: "USB Out 11 ← Bus 2". Vazio quando a linha não existe.
    inline juce::String usbSendSummary (const RoutingState& s, int out0Based)
    {
        if (out0Based < 0 || out0Based >= rowCountForTab (TabUsbSends))
            return {};

        return juce::String::fromUTF8 ("USB Out ") + juce::String (out0Based + 1).paddedLeft ('0', 2)
               + juce::String::fromUTF8 (" ← ") + cellSummary (s, TabUsbSends, out0Based);
    }

    // Aviso discreto da aba USB Sends para o IO de Saída selecionado (out0):
    // no patch de fábrica USB Out NN ← Ch NN (Aux L/R nas linhas 17/18). Se a
    // linha foi trocada para outra origem, o retorno capturado pela DAW pode
    // não corresponder ao canal medido. Retorna "" no padrão ou sem linha.
    inline juce::String usbSendConsistencyWarning (const RoutingState& s, int out0Based)
    {
        const auto u = [] (const char* t) { return juce::String::fromUTF8 (t); };

        if (out0Based < 0 || out0Based >= rowCountForTab (TabUsbSends))
            return {};

        const int factoryCol = columnIndexForOsc (TabUsbSends, factorySourceOsc (TabUsbSends, out0Based));
        const auto& cell = s.tabs[(size_t) TabUsbSends].rows[(size_t) out0Based];

        if (cell.column == factoryCol)
            return {};   // padrão de fábrica: nada a avisar

        const auto& cols = columnsForTab (TabUsbSends);

        if (cell.column < 0 || cell.column >= (int) cols.size())
            return {};

        const auto expected = factoryCol >= 0 && factoryCol < (int) cols.size()
                                  ? cols[(size_t) factoryCol].label : juce::String();

        return u ("Aviso: USB Sends define USB Out ")
               + juce::String (out0Based + 1).paddedLeft ('0', 2)
               + u (" ← ") + cols[(size_t) cell.column].label
               + (expected.isNotEmpty() ? u (" (padrão ") + expected + u (")") : juce::String())
               + u (" — confira o retorno capturado antes de medir.");
    }

    // Aviso discreto quando a rota In/Out não bate com a medição de loopback
    // (evita medir o caminho errado com o cabo XLR):
    //  - Destino Aux N alimentado por "Ch K": a cadeia do loopback exige que o
    //    IO de Saída seja Out K (o retorno USB K cai no canal K) e que o canal
    //    K receba U K na aba USB Returns;
    //  - USB Sends: a linha do IO de Saída selecionado deve estar no patch de
    //    fábrica (Ch NN; Aux L/R em Out 17/18), senão o retorno capturado pode
    //    não bater com o canal medido.
    // Retorna "" quando não há aviso.
    inline juce::String routeConsistencyWarning (const RoutingState& s,
                                                 int physicalDestination,
                                                 int outIdx0Based)
    {
        const auto u = [] (const char* t) { return juce::String::fromUTF8 (t); };

        // Destinos Aux têm linha na matriz In/Out (prioridade sobre USB Sends).
        if (physicalDestination >= 7 && physicalDestination <= 12)
        {
            const int aux0 = physicalDestination - 7;

            if (isValidCell (s, TabAuxOut, aux0))
            {
                const auto& cell = s.tabs[(size_t) TabAuxOut].rows[(size_t) aux0];
                const auto& cols = columnsForTab (TabAuxOut);

                if (cell.column >= 0 && cell.column < (int) cols.size())
                {
                    const auto label = cols[(size_t) cell.column].label;

                    // Somente quando a origem é um canal ("Ch K"): a cadeia do
                    // loopback depende de Out (outIdx + 1) == K.
                    if (label.startsWith ("Ch "))
                    {
                        const int k = label.substring (3).getIntValue();

                        if (k >= 1 && k <= 16)
                        {
                            if (outIdx0Based >= 0 && outIdx0Based + 1 != k)
                                return u ("Aviso: a rota In/Out define Aux ") + juce::String (aux0 + 1)
                                       + u (" ← Ch ") + juce::String (k)
                                       + u (", mas o IO de Saída selecionado é Out ") + juce::String (outIdx0Based + 1)
                                       + u (" — a medição pode não refletir o cabo XLR.");

                            // O canal K precisa receber o retorno USB K (aba USB Returns).
                            if (isValidCell (s, TabUsbReturns, k - 1))
                            {
                                const auto& rtn = s.tabs[(size_t) TabUsbReturns].rows[(size_t) (k - 1)];

                                if (rtn.column != k - 1)   // coluna k-1 = U K
                                    return u ("Aviso: o canal ") + juce::String (k)
                                           + u (" não recebe o retorno USB ") + juce::String (k)
                                           + u (" na aba USB Returns — verifique antes de medir.");
                            }
                        }
                    }
                }
            }
        }

        // Sem divergência na rota Aux: confere o patch da saída USB escolhida.
        return usbSendConsistencyWarning (s, outIdx0Based);
    }
}