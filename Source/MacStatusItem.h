#pragma once

#include <juce_core/juce_core.h>

// Item na barra de menus do macOS (NSStatusItem) com o resumo de telemetria
// (CPU do processo, memória do app e memória do Mac).
//
// Use SOMENTE na message thread. Atualizar é leve: só troca o título curto do
// item; a amostragem pesada continua no timer existente do MainComponent.
namespace MacStatusItem
{
   #if JUCE_MAC
    void setText (const juce::String& text);   // texto vazio remove o item
    void remove();                            // tira o item da barra (encerramento)
   #else
    inline void setText (const juce::String&) {}
    inline void remove() {}
   #endif
}
