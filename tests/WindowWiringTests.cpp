// Testes do wiring de janelas fora do Main.cpp: cálculo puro de altura
// adaptativa de diálogos com lista e defaults de DialogSpec. Nenhum display,
// nenhum componente criado.
#include "WindowWiring.h"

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

int main()
{
    using namespace WindowWiring;

    // ---- DialogSpec: padrão do app ---------------------------------------
    {
        DialogSpec spec;
        spec.title = "Teste";
        check (spec.resizable, "diálogo padrão é redimensionável");
        check (! spec.useNativeTitleBar, "padrão usa barra própria (não nativa)");
        check (spec.escapeCloses, "Esc fecha o diálogo por padrão");
        check (spec.background == juce::Colour (0xff2a343a), "fundo padrão do app");
    }

    // ---- adaptiveListDialogHeight ----------------------------------------
    {
        // 3 regiões = mínimo (chrome + 3 linhas).
        const int minH = 100 + 3 * 30;
        check (adaptiveListDialogHeight (100, 30, 3, 0, 900, 90) == minH, "0 itens usa o mínimo");
        check (adaptiveListDialogHeight (100, 30, 3, 3, 900, 90) == minH, "3 itens = mínimo");
        check (adaptiveListDialogHeight (100, 30, 3, 5, 900, 90) == 100 + 5 * 30, "5 itens cresce por linha");

        // Teto: área útil menos o reservado.
        check (adaptiveListDialogHeight (100, 30, 3, 100, 900, 90) == 810, "lista longa limita ao teto");
        check (adaptiveListDialogHeight (100, 30, 3, 50, 500, 90) == 410, "tela menor limita mais cedo");

        // Tela minúscula: nunca fica abaixo do mínimo.
        check (adaptiveListDialogHeight (100, 30, 3, 10, 100, 90) == minH, "tela apertada garante o mínimo");

        // Entradas inválidas não explodem nem invertem limites.
        check (adaptiveListDialogHeight (100, 0, 3, 4, 900, 90) == 100 + 4, "rowHeight 0 vira 1");
        check (adaptiveListDialogHeight (-10, 30, 0, 1, 900, 90) == 30, "chrome negativo vira 0 e minRows 0 vira 1");
        check (adaptiveListDialogHeight (100, 30, 3, 4, 900, -50) == 100 + 4 * 30, "reserva negativa vira 0");
    }

    std::cout << (failures == 0 ? "WindowWiringTests OK" : "WindowWiringTests FALHOU")
              << " (" << failures << " falhas)" << std::endl;

    return failures == 0 ? 0 : 1;
}
