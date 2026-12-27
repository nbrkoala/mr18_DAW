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

> **Proteção do `pos` lido da mesa:** com conexão ativa e a aba **Synced**,
> atribuir uma nova fonte **não sobrescreve** o Signal Tap que veio da mesa — o
> `pos` atual é preservado e o status mostra *"Tap preservado da mesa"*. O
> Default Signal Tap volta a valer quando a mesa está desconectada (edição local)
> ou após uma edição local (aba `Stale`), até a próxima leitura.

## Indicador de estado OSC por aba

Cada aba traz um ponto discreto (com tooltip) indicando o estado do readback:

| Estado | Cor | Significado |
|---|---|---|
| **Synced** | verde `#22C55E` | valores lidos da mesa via OSC e sem edição local posterior |
| **Stale** | âmbar `#FBBF24` | editado localmente; a mesa pode divergir (use **Ler da mesa**) |
| **Local-only** | cinza | sem conexão/leitura OSC; alterações ficam só no preset |

O estado vem da fila dedicada de readback do `MR18Osc`
(`requestRoutingState` / `getRoutingValue`), drenada no timer — *message
thread*, nunca a de áudio. Ao conectar (ou reconectar) com o painel aberto, o
estado `Synced` é invalidado e uma leitura nova é requisitada; se a conexão cair
ou expirar, as abas voltam a `Local-only` em vez de manter leitura antiga.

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
Signal Tap) como XML em `settings.xml` (`AppSettings.inOutPresets`). Além dos
presets nomeados, o **estado vivo** da matriz é persistido a cada alteração em
`AppSettings.inOutRoutingState` (também XML, *message thread* apenas) — é ele
que o LoopbackDialog lê para mostrar a rota ativa. Tudo roda na *message
thread* — nunca na *thread* de áudio.

## Ponte com o Loopback (resumo da rota + aviso)

O diálogo de medição de latência (**"Medir latência (loopback)"**) exibe, numa
caixa própria, o **resumo da rota ativa** lido do estado In/Out persistido — por
exemplo `Aux 6 ← Ch 11 · Post Fader` e `USB Out 11 ← Bus 2` — e um **aviso âmbar
discreto** quando a seleção não bate com a rota configurada, evitando medir o
caminho errado com o cabo XLR:

- a rota `Aux Out` define `Aux N ← Ch K`, mas o **IO de Saída** selecionado não
  é `Out K`;
- o canal `K` não recebe o retorno USB `K` na aba **USB Returns**; ou
- a linha da aba **USB Sends** correspondente ao **IO de Saída** selecionado
  foi trocada em relação ao patch de fábrica (`USB Out NN ← Ch NN`; `Aux L/R`
  em `Out 17/18`), podendo capturar outro sinal no retorno da DAW.

A ponte é **somente leitura**: não envia OSC nem regrava `settings.xml` por
causa dela. A separação entre **IO USB** (`AppSettings.loopbackOutCh`) e
**referência física** (`AppSettings.loopbackDestination`: Main LR, Bus 1–6, Aux
1–6, Ch Direct) permanece intacta — nenhum comando OSC de roteamento é
inventado. Um poller leve (*message thread*) atualiza o resumo se o painel In/Out
salvar um novo estado com o diálogo aberto.

## Modelo e testes

A lógica é uma camada pura (`Source/XAirRoutingModel.h`, sem GUI/OSC), coberta
por `tests/XAirRoutingTests.cpp`: abas/colunas/rótulos, mapeamento
nome↔índice↔valor OSC, endereços OSC, um destino por linha, troca de Tap,
Default Signal Tap (incluindo a política `applyDefaultTap` que preserva o `pos`
lido da mesa), a ponte com o Loopback (`cellSummary`, `routeSummaryForDestination`,
`usbSendSummary`, `routeConsistencyWarning`), serialização de estado e do book de
presets, e saneamento de valores fora da faixa.