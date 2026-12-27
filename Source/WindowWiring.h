#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>

// ============================================================================
// Wiring de janelas/diálogos do app, fora do Main.cpp (extração incremental).
//
// Aqui ficam só os padrões comuns de abertura/rastreamento de janelas e
// cálculos puros de layout (testáveis sem display nem message manager):
//  - todo diálogo "owned" fecha com Esc, usa o fundo do app e fica centrado
//    na janela principal;
//  - diálogos avulsos entram em `extraDialogs` (fechados no destrutor do
//    MainComponent) via `launchTracked`;
//  - painéis NON-OWNED (ex.: Configurações) usam `configureNonOwnedDialog`.
//
// Os componentes de janela já extraídos vivem nos headers próprios
// (ShortcutsWindow.h, RemoteConnectWindow.h, CleanFolderWindow.h); o restante
// do Main.cpp migra aos poucos para os mesmos helpers, sem mudar o wiring.
// ============================================================================
namespace WindowWiring
{
    struct DialogSpec
    {
        juce::String title;
        juce::Colour background = juce::Colour (0xff2a343a);
        bool resizable = true;
        bool useNativeTitleBar = false;
        bool escapeCloses = true;
    };

    // Preenche as opções de um diálogo cujo conteúdo passa a ser owned pelo
    // DialogWindow (o JUCE deleta o conteúdo ao fechar).
    inline void configureOwnedDialog (juce::DialogWindow::LaunchOptions& opts,
                                      const DialogSpec& spec,
                                      juce::Component* content,
                                      juce::Component* centreAround)
    {
        opts.dialogTitle = spec.title;
        opts.content.setOwned (content);
        opts.componentToCentreAround = centreAround;
        opts.dialogBackgroundColour = spec.background;
        opts.escapeKeyTriggersCloseButton = spec.escapeCloses;
        opts.useNativeTitleBar = spec.useNativeTitleBar;
        opts.resizable = spec.resizable;
    }

    // Preenche as opções de um diálogo NON-OWNED (o painel sobrevive ao
    // fechamento da janela; um timer/flag o devolve à janela principal).
    inline void configureNonOwnedDialog (juce::DialogWindow::LaunchOptions& opts,
                                         const DialogSpec& spec,
                                         juce::Component* content,
                                         juce::Component* centreAround)
    {
        opts.dialogTitle = spec.title;
        opts.content.setNonOwned (content);
        opts.componentToCentreAround = centreAround;
        opts.dialogBackgroundColour = spec.background;
        opts.escapeKeyTriggersCloseButton = spec.escapeCloses;
        opts.useNativeTitleBar = spec.useNativeTitleBar;
        opts.resizable = spec.resizable;
    }

    // Abre um diálogo avulso e registra a janela na lista para fechamento no
    // destrutor do dono. Devolve a janela criada (ou nullptr).
    inline juce::DialogWindow* launchTracked (
        std::vector<juce::Component::SafePointer<juce::DialogWindow>>& tracked,
        juce::DialogWindow::LaunchOptions& opts)
    {
        auto* window = opts.launchAsync();

        if (window != nullptr)
            tracked.push_back (window);

        return window;
    }

    // Fecha todas as janelas rastreadas (o DialogWindow apaga a si mesmo em
    // closeButtonPressed; aqui só saem da tela). Usado no destrutor.
    inline void closeTracked (
        std::vector<juce::Component::SafePointer<juce::DialogWindow>>& tracked)
    {
        for (auto& w : tracked)
            if (w != nullptr)
                w->setVisible (false);

        tracked.clear();
    }

    // Altura adaptativa de diálogos com lista (Modo Show): chrome + 1 linha
    // por item, mínimo de `minRows` linhas, teto = área útil da tela menos o
    // espaço reservado para barra de título/margens. Puro: testável sem GUI.
    inline int adaptiveListDialogHeight (int chromeHeight, int rowHeight, int minRows,
                                         int itemCount, int availableHeight,
                                         int reservedForChrome)
    {
        const int row = juce::jmax (1, rowHeight);
        const int chrome = juce::jmax (0, chromeHeight);
        const int minH = chrome + juce::jmax (1, minRows) * row;
        const int desiredH = chrome + juce::jmax (1, itemCount) * row;
        const int maxH = juce::jmax (minH, availableHeight - juce::jmax (0, reservedForChrome));

        return juce::jlimit (minH, maxH, desiredH);
    }
}
