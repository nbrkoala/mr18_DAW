# Roteamento In/Out (estilo X AIR Edit)

Painel de roteamento de entradas/saídas inspirado na tela **In/Out** do **X AIR
Edit**, para **Midas MR18 / Behringer XR18 / X18**. Abre pelo botão
**"Abrir In/Out Routing"** no diálogo de medição de latência (loopback) ou pelo
botão **"In/Out"** no rodapé (visível na aba Mixer).

## Abas

`Input` · `USB Returns` · `USB Sends` · `Ultranet` · `Aux Out` · `Main Out`

Cada aba é uma **matriz de patch**: as linhas são as saídas/destinos e as
colunas são as fontes disponíveis. **Uma coluna (destino) ativa por linha** —
clique numa célula troca o roteamento daquela linha; **botão direito** troca o
**Signal Tap** daquela célula.

A aba **Aux Out** (referência do X AIR Edit) tem linhas `Aux 1–6` e colunas
agrupadas: `Channel 01–16`, `Aux In L/R`, `FX 1L–4R`, `Bus 1–6`, `Effect 1–4`,
`Main L/R` e `USB U01–18`.

## Signal Tap

Legenda (contorno = tap ativo; cheio = variante `+ Mute`):

| Tap | Cor | | Tap | Cor |
|---|---|---|---|---|
| Analog | vermelho | | Post EQ | azul |
| Input | verde | | Pre Fader | magenta |
| Pre EQ | amarelo | | Post Fader | ciano `#38BDF8` (sem `+ Mute`) |

O seletor **Default Signal Tap** (`keep active tap`, `Analog`, `Input`,
`Pre EQ`, `Post EQ`, `Pre Fader`, `Post Fader`) define o tap aplicado às novas
atribuições.

## OSC — o que é real e o que é local/referência

O app **não inventa endereços OSC**. Só envia caminhos reais/documentados da
linha X-Air/MR18:

| Aba | Origem (src) | Tap (pos) |
|---|---|---|
| Input | `/ch/NN/config/insrc` | — (local/referência) |
| USB Returns | `/ch/NN/config/rtnsrc` | — (local/referência) |
| USB Sends | `/routing/usb/NN/src` | `/routing/usb/NN/pos` |
| Ultranet | `/routing/p16/NN/src` | `/routing/p16/NN/pos` |
| Aux Out | `/routing/aux/NN/src` | `/routing/aux/NN/pos` |
| Main Out | `/routing/main/NN/src` | — (local/referência) |

- **Ligado via OSC:** a origem em todas as abas e o Tap em `USB Sends`,
  `Ultranet` e `Aux Out`.
- **Modo local/referência:** o Tap em `Input`, `USB Returns` e `Main Out` (não
  existe endereço `pos`); o painel avisa e **não envia** mensagem inválida. Com
  a mesa desconectada, toda alteração fica apenas no preset.
- **Ler da mesa:** o botão **Ler da mesa** requisita o estado atual e preenche
  a matriz (fila dedicada no `MR18Osc`, sem conflito com a de parâmetros de
  canal).

## Presets de I/O patching

**Salvar** / **Carregar** guardam o estado da matriz (todas as abas + Default
Signal Tap) como XML em `settings.xml` (`AppSettings.inOutPresets`). Tudo roda
na *message thread* — nunca na *thread* de áudio.

## Modelo e testes

A lógica é uma camada pura (`Source/XAirRoutingModel.h`, sem GUI/OSC), coberta
por `tests/XAirRoutingTests.cpp`: abas/colunas/rótulos, mapeamento
nome↔índice↔valor OSC, endereços OSC, um destino por linha, troca de Tap,
Default Signal Tap, serialização de estado e do book de presets, e saneamento
de valores fora da faixa.