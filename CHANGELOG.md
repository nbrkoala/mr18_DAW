# Changelog — MR18 DAW

Todas as atualizações e melhorias introduzidas nas versões do **MR18 DAW** estão documentadas aqui.

---

## [0.9.10] — 2026-12-29
### Novidades e Recursos
- **Refinamentos desde o 0.9.9:** Fader Flip (apelidos também no nome do mestre/status, readback completo de nome/fader/mute/envios, Inspector com os 10 destinos), playhead suave (~30 fps), telemetria de áudio + snapshots locais XML, perfis de console com capacidades, resiliência do `/show`, Default Signal Tap consistente no clique e ponte In/Out↔Loopback com estado OSC por aba.
- **AutoEQ — aplicação DIRETA no GEQ nativo da mesa (destino primário):** o AutoEQ passa a escrever a correção de 31 bandas **no GEQ nativo das saídas** (Main LR / Bus 1–6), sem gastar slot de FX. Endereços OSC reais **confirmados por sonda em hardware** (Midas MR18V2, fw 1.26):
  - `{out}/eq/on`, `{out}/eq/mode` (0=PEQ, 1=GEQ, 2=TEQ), `{out}/geq/{banda}` (31 bandas, float 0..1 = −15..+15 dB, passo 0,5 dB, 0.5=flat) e `{out}/insert/on`; `{out}` = `lr` ou `bus/1`..`bus/6`.
  - **Sequência obrigatória:** snapshot assíncrono (33 leituras, timeout 3 s, **aborta sem escrever** se o readback falhar) → aviso de insert ativo (não desliga sem confirmação) → **zera o GEQ para flat e confirma por readback** → só então toca o ruído rosa.
  - **Aplicar / Aplicar e fechar:** envia o plano **em lotes pequenos** (via timer, sem `sleep`) e depois **relê e compara** as 33 posições (tolerância **0,25 dB**), **reenviando somente as divergentes (até 2x)**. Status honesto: `Mesa: aplicado` apenas com as 33 confirmadas; caso contrário o badge lista os **endereços exatos** divergentes/sem resposta.
  - **Restore seguro:** Cancelar / Voltar / Zerar / erro / fechar (X) / Quit **antes de aplicar** restaura o snapshot (`eq/mode` + `eq/on` + 31 bandas; religa o insert se foi desligado para medir). Após aplicar, respeita **"Manter correção ao sair"**. Trocar de saída no meio restaura a anterior antes.
  - **Recuperação pós-queda:** o snapshot é persistido em `AppSettings` (`settings.xml`) **antes de zerar**; se o app cair, a próxima abertura **oferece restaurar**; limpo após restaurar ou confirmar a correção.
  - **Seletor de destino (Etapa 1):** **"GEQ da saída"** (nativo, padrão) ou **"Slot FX"** (secundário, explícito — caminho Stereo/Dual Graphic EQ via `/fx/N/{type,par/NN}` + `/lr|/bus/insert/{sel,on}`, mantido de `169cc5d`). **Consoles X32/M32 são BLOQUEADOS** no destino nativo (protocolo OSC diferente). No nativo, **"Dual (L e R separados)" fica desabilitado** (Main LR = 1 GEQ estéreo; Bus 1–6 = mono). O `autoEqModeStore` reflete o `eq/mode` lido da mesa.
  - **Thread-safety:** zero I/O, rede, lock ou alocação na *thread de áudio*; toda escrita OSC + readback + UI na *message thread* (Timer 30 Hz), com `SafePointer` nos callbacks assíncronos. O readback usa fila dedicada no `MR18Osc` **com reenvio** (tolerância a perda UDP — a sonda viu `/bus/1/eq/on` sumir numa janela de 1 s). Motor de áudio, gravação, `Mixer`, `XAirRoutingPanel`, `LoopbackDialog` e `RemoteShowServer` inalterados.
  - **Testes:** `AutoEqTests` cobre endereços nativos (LR + Bus 1–6), 31 sufixos alinhados a `kGeqFreqs`, conversão quantizada (−15→0, 0→0.5, +15→1, passo 0,5 dB), limites nativos −15/+15, planos aplicar/flat/restaurar, snapshot incompleto (não gera escrita), verificação com tolerância 0,25 dB + reenvio, bloqueio de X32/M32, persistência em `AppSettings` e que **nenhum `/fx/` é usado no destino nativo**; o caminho Slot FX continua coberto.
- **AutoEQ — correções da bancada (Midas MR18, hardware real):**
  - **Sinal da correção (Etapa 4):** a curva **"Antes"** agora mostra o **desvio medido** (`capturedShape − targetShape`) e a **"Correção"** é o ganho de GEQ `= alvo − medido` (`correctionDb = targetDb − measuredDb`, clampeado à faixa nativa −15/+15 dB) — **pico vira corte, vale vira reforço** (antes "Antes" copiava a própria correção e "Depois" dobrava o erro). **"Depois" = Antes + Correção** (residual ≈ 0 quando não clampado), batendo com a legenda do gráfico. O ganho escrito na mesa (`correctionDb`) permanece `alvo − medido` (correto); a correção foi na visualização.
  - **Padrões da Etapa 1:** **HPF = 20 Hz** e **LPF = 20000 Hz** por padrão (construtor + `reset()`), coerentes com "Full Range" (sem corte).
  - **VU meter já na Etapa 1:** `onFetchRtaSamples` do `MainComponent` passa a ler o **canal de medição vivo** da janela (`getRtaChannel()`) em vez do `autoEqRtaChannel` defasado (que só era atualizado na transição Etapa 1→2) — ao escolher o canal + ativar `+48V` na Etapa 1, o VU oscila normalmente (ballística/pico/hold/CLIP intactos, sem I/O ou lock na thread de áudio).
  - **Ruído rosa no primeiro clique:** o botão de ruído da Etapa 2 (hoje o toggle único **"Pink noise"**) chama `startPinkNoise()` **direto** — o ruído é injeção local no Player e liga no 1º clique, sem esperar snapshot/readback (que podia atrasar/abortar com console lento e exigir "cliques repetidos"). A preparação do GEQ nativo (snapshot → insert → flat → readback) roda ao **iniciar a medição** (Etapa 3) e gateia **apenas a captura**, nunca o ruído.
  - **Testes:** `AutoEqTests` (Teste 27) cobre o sinal da correção (pico→corte, vale→reforço na faixa nativa, `correctionDb = alvo − medido`, Depois = Antes + Correção), os padrões HPF=20/LPF=20000 (construtor + reset), o VU na Etapa 1 (canal vivo) e o ruído no 1º clique (regressões de fonte).
- **AutoEQ — faixa nativa COMPLETA −15/+15 dB (seletor "Reforço máx." removido):** a correção de 31 bandas usa agora a **faixa física completa do GEQ da mesa** (`−15 dB` de corte a `+15 dB` de reforço), **sem trava artificial em +3 dB** (rectifica o entry anterior: o combo "Reforço máx.:" da Etapa 4 foi **removido** — estados, callbacks e reserva de layout; `maxBoostDb()` fica no teto físico +15 dB por padrão e `setMaxBoostDb` permanece apenas como API de teste/integração).
  - **Testes:** `AutoEqTests` cobre a faixa nativa `[−15, +15]` + quantização `osc01` (padrão +15, limite menor via API, corte fixo −15, `99 dB → 1.0 osc01`), a inversão da correção (pico→corte, vale→reforço, Depois = Antes + Correção, residual ≈ 0), **AutoGain bidirecional** (sinal alto sem clip → diminui; dentro da faixa → converge; sem sinal → sobe a +60; clip → recuo imediato), ausência do seletor "Reforço máx.", `Voltar` fixo `(20, H−56)` nas etapas, restore em `abortNativeFlow`/`startNativeMeasureFlow`/`restoreNativeToDesk` e `nativeDeskModified_` no envio do flat. Defaults HPF=20/LPF=20000, endereços nativos LR/Bus 1–6, snapshot incompleto e fallback Slot FX permanecem cobertos.
  - `correctionDb = targetDb − measuredDb` clampeada a **`[−15, +15]`** (pico → corte, vale → reforço); faders da Etapa 4 em `setRange(−15, +15, 0,5)`; legenda "faixa nativa −15 dB a +15 dB" (textos nunca citam "+3 dB fixo"). `kAutoEqMaxBoostDb`/`kAutoEqBoostDefaultDb` = **15.0**. Planos `autoEqBuildNativeApplySteps`/`autoEqBuildFxApplySteps` clampeiam à faixa nativa antes da escala OSC (`osc01 = round((db + 15) * 2) / 60`).
- **AutoEQ — Auto-Gain BIDIRECIONAL:** o Auto-Gain (Etapa 2) passou a **subir E descer** o ganho do canal de medição convergindo ao alvo **−18 dBFS RMS** com **faixa de histerese ±3 dB** (deadband `[−21, −15]`): sinal **alto** (acima da faixa) → **diminui** o ganho; sinal **baixo/sem sinal** → **aumenta**; **CLIP** → redução imediata + aborta (nunca empurra o pré para o clip); dentro da faixa → converge (ganho intacto). Limites do pré (−12..+60 dB), passos de 3,6 dB com debounce em fatias de 5 ms, **zero I/O/rede/lock/alocação na thread de áudio** (só atomics `rmsDb_`/`clip_`; o ganho alvo é aplicado via OSC pela message thread).
- **AutoEQ — `Voltar` em posição FIXA + restore seguro em erro:** o botão **"Voltar" agora fica em exatamente `(20, H−56)` nas Etapas 2/3/3-result/4** (a Etapa 2 não desloca mais; rodapé da Etapa 4 reorganizado em 3 linhas: badge de status → A/B + auxiliares → Voltar + ações, com "Manter correção ao sair" deslocado à direita). Restore seguro completado: **`abortNativeFlow` restaura o snapshot quando a mesa pode ter sido alterada** (a mesa é marcada `nativeDeskModified_` **já no envio do flat**, não só na confirmação — timeout do readback flat não deixa mais a mesa flat sem restauração); `startNativeMeasureFlow` **restaura antes de fotografar** uma mesa já alterada (snapshot nunca captura o próprio flat); `restoreNativeToDesk` devolve o fluxo a `Idle` (nunca mede sobre desk restaurado com o estado antigo "Ready"). X/Quit/Zerar/Voltar já restauravam e respeitam **"Manter correção ao sair"**.
- **AutoEQ — Etapa 2 simplificada: toggle único "Pink noise", sem "Parar ruído"/"Parar / Cancelar", "Auto-Gain" sempre visível:**
  - **Botão único toggle `Pink noise`** (substitui "Ligar ruído rosa" + "Parar ruído"): 1º clique **lig**a (injeção local no Player, fade-in 0,4 s), 2º clique **para** (kill-switch imediato). Estado ativo **inequívoco**: check na caixinha + texto em verde (`meterGreen`), sincronizado com o lifecycle pelo timer e por start/stop.
  - **`Parar / Cancelar` REMOVIDO** da barra superior: cancelar o Auto-Gain = **clicar no próprio botão "Auto-Gain"** durante o ajuste (toggle); `Voltar` (posição fixa) e o `X` da janela seguem funcionais com restore seguro (`safeShutdown`).
  - **`Auto-Gain (~5 s)` renomeado para `Auto-Gain`** e **permanece visível durante todo o ajuste** com estado "em andamento" inequívoco (fundo **âmbar** + texto escuro + tooltip; clique cancela). O progresso numérico ("ganho do Input: X dB") continua na linha de status.
- **AutoEQ — fallback de CLIP → atenuação gradual do NÍVEL DO RUÍDO ROSA + latch de clip com auto-limpeza:**
  - **Bug corrigido:** o latch `clip_` do motor **nunca limpava** — "Clip: SIM" persistia para sempre após o 1º evento (mesmo com o Auto-Gain já tendo reduzido o ganho), invalidando a medição. Agora o latch **auto-limpa ~1,5 s (72000 amostras @48k) sem clip por bloco** (`noClipSamples_`; zerado em `resetVu`/`beginAutoGain`).
  - **Aviso claro + fallback (Etapa 2, Auto-Gain e monitoramento ao vivo):** se o **CLIP persistir/reaparecer** no Input (microfone) — ou se o ganho já tiver sido **reduzido** pelo Auto-Gain (sinal de sobrecarga prévia) — o label informativo vira **aviso âmbar** ("Sobrecarga/CLIP no Input…") e o nível do ruído rosa é **atenuado gradualmente** (×0,75 a cada ~250 ms) até o **piso seguro 0,05** (`autoEqClipFallbackNextLevel`; `setLevel` atômico — zero I/O/rede/lock/aloc na thread de áudio; o nível atenuado vira o setpoint manual e o slider acompanha ao vivo).
  - **Convergência honesta:** "medição pronta" só é declarada **quando o clip cessa** ("Clip cessado — nível estável em X"); no **piso com clip residual** o estado é informado explicitamente ("afaste o microfone / reduza o ganho / desligue o ruído — medição INVÁLIDA com clip"). O botão **"Medir →" fica bloqueado com clip ativo** (gate `!engine_.clipped()` no timer). Auto-Gain concluído com clip **não** declara convergência ("CLIP RESIDUAL… atenuando até cessar").
  - **Testes:** latch de clip com auto-limpeza (latch → aguenta <1,5 s → limpa ≥72000 amostras), atenuação pura (0,25→0,1875; piso 0,05 nunca atravessado; constantes), botão único toggle `Pink noise` + remoções + renome, Auto-Gain visível em andamento, convergência só sem clip, gate do "Medir →" e regressões de fonte.
- **AutoEQ — Input padrão `Off`, gate de saída no `Pink noise`, botões de estado (`Pink noise`/`48V` no estilo `Auto-Gain`) e bloqueio modal da janela principal por etapa:**
  - **Input (microfone) padrão `Off`:** o seletor inicializa **sempre em `Off`** (abertura, `reset()`/reentrada e após finalizar/reabrir — `rtaChannel_ = -1`, clamp −1..17). Com `Off`, **leitura e medição de microfone ficam bloqueadas** até a escolha explícita de um canal: `onFetchRtaSamples` devolve 0 (nenhuma captura), `startMeasurementForCurrentMode`/`performMeasurement` abortam com dica clara ("volte à Etapa 1"), Auto-Gain/ganho/48V explicam o estado. O combo da Etapa 1 ganha o item **"Off"** (id 0); a Etapa 2 espelha (só leitura).
  - **Botão `Pink noise` no estilo do `Auto-Gain`:** `juce::TextButton` com `clickingTogglesState` (mesma altura/geometria/presença — **sem caixa de seleção**): desligado = tom neutro/discreto; ligado = **fundo verde + texto escuro + indicador "●" no rótulo** (`refreshPinkNoiseToggle` sincroniza com o lifecycle pelo timer e por start/stop). 1º clique liga, 2º para (kill-switch).
  - **Gate de saída selecionada no `Pink noise`:** só liga com **Main LR ou ao menos um Bus ativo** (`autoEqPinkNoiseGateOpen` — pura e testável). Sem saída: botão **bloqueado com dica** no tooltip/status e `startPinkNoise` não liga; se a seleção for **esvaziada com o ruído ativo**, o timer **desliga na hora com `panicStopPinkNoise()`**.
  - **Botão `48V` de estado (Etapa 1 e 2):** substitui a caixa de seleção por `juce::TextButton` toggle — desligado **esmaecido** (texto terciário), ligado **vermelho nítido** (`buttonOnColourId` = `danger` + texto branco). **Readback `/headamp/NN/phantom` preservado** (query nunca SET automático; status honesto confirmado × cacheado) e o botão fica **desabilitado/esmaecido** quando o canal não suportar pré (Aux estéreo) ou com o **Input em `Off`** (nenhuma leitura é pedida).
  - **Bloqueio modal por etapa da janela principal:** Etapas **1–3 bloqueiam** a interação com a janela principal do MR18 DAW (gancho mínimo no `Main.cpp`: overlay transparente que consome cliques e foco — **sem `runModalLoop()` síncrono e sem I/O/lock/aloc na thread de áudio**; faixa âmbar explica o bloqueio). Etapa **4 libera** (play/pause + comparativo **A/B** com o AutoEQ aberto). Ao fechar (**X**, **Aplicar e fechar**, **Quit**, erro ou destrutor) o `safeShutdown` **restaura a interatividade imediatamente** + o snapshot conforme **"Manter correção ao sair"**. Callback `onMainLockChanged` com `SafePointer` na message thread; motor de áudio, gravação, `Mixer`, `XAirRoutingPanel`, `LoopbackDialog` e `RemoteShowServer` inalterados.
  - **Testes:** Input padrão `Off` + clamp + `reset()`; gate puro do `Pink noise` (Main LR/Bus ativo/inativo/inválido); medição bloqueada com `Off` (dispatcher + perform); gate no start + auto-stop `panicStop`; `48V`/`Pink noise` como `TextButton` de estado (vermelho/verde, `clickingTogglesState`, desabilitado sem pré); regra de bloqueio (`stage_ != Stage::Stage4` em `notifyMainLock` nas 4 etapas + `safeShutdown` libera) e overlay sem `runModalLoop` no `Main.cpp`; captura RTA devolve 0 com `Input Off`.

---

## [0.9.9] — 2026-12-26
### Novidades e Recursos
- **Fader Flip / Sends-on-Faders no Mixer:** nova barra de seletor de alvo entre a barra superior e as strips — **Main LR**, **Bus 1–6** e **FX 1–4** — com destaque inequívoco do modo ativo (acento `#38BDF8` + badge `SEND`/alvo no cabeçalho das strips) e retorno rápido para Main LR:
  - Ao selecionar um alvo, os **faders dos canais** passam a refletir e controlar os **envios (sends)** para ele (`/ch/NN/mix/0S/level`: Bus N → `01..06`, FX N → `07..10`), e o **fader mestre** controla o fader do destino (Bus → `/bus/N/mix/fader`, FX → `/fxsend/N/mix/fader`); o **M** do mestre silencia o destino (`/bus/N/mix/on` ou `/fxsend/N/mix/on`).
  - **Apelidos customizados** da mesa (ex.: `Higor`, `Buda`) entram nos rótulos de Bus/FX (e também no nome do mestre e no texto de status do alvo ativo) via `/bus/N/config/name` e `/fxsend/N/config/name`; botões se alargam o necessário para o apelido.
  - **Readback na troca de alvo** por fila dedicada no `MR18Osc` (`requestFaderFlipReadback`: nome, fader, mute e envios `level`+`on`, drenada no timer — message thread, nunca a de áudio). `kMonitorTargets` ampliado de 8 para **10** (FX 1–4 têm escrita OSC confirmada no catálogo X-Air: "Sends 07-10 are the FX buses" + `/fxsend/1..4`). A aba **BUSES** do Inspector acompanha os 10 destinos (Bus 1–6 + FX 1–4).
  - **Cores dos botões acompanham a mesa:** Bus 1–6 em **amarelo** (`#FBBF24`) e FX 1–4 em **azul** (`#3B82F6`) — inativos com fundo escuro tingido + borda/texto na cor do grupo, ativos preenchidos na cor (Main LR segue neutro com acento ciano). O texto de status à direita usa a cor do grupo ativo.
- **Indicador de estado OSC por aba no painel In/Out** (`Synced` verde / `Stale` âmbar / `Local-only` cinza, com tooltip), alimentado pela fila dedicada de readback (`requestRoutingState`/`getRoutingValue`). O **Default Signal Tap não sobrescreve silenciosamente um `pos` lido da mesa** enquanto a aba estiver `Synced` com conexão ativa (a atribuição da fonte preserva o Tap; o status informa "Tap preservado da mesa").
- **Ponte In/Out ↔ Loopback:** o diálogo de medição de latência mostra o **resumo da rota ativa** do estado In/Out persistido (ex.: `Aux 6 ← Ch 11 · Post Fader`, `USB Out 11 ← Bus 2`) e um **aviso âmbar discreto** quando o IO de Saída selecionado não bate com a origem configurada (ex.: rota `Aux 6 ← Ch 11` mas IO de Saída `Out 3`; ou canal sem o retorno USB correspondente na aba USB Returns) — evitando medição falsa com o cabo XLR. Mantém a separação IO USB (`loopbackOutCh`) × referência física (`loopbackDestination`), só leitura (nenhum OSC novo). O estado vivo da matriz é persistido em `settings.xml` (`AppSettings.inOutRoutingState`) a cada alteração (message thread).
- **Painel de roteamento In/Out (inspirado na tela In/Out do X AIR Edit):** nova janela para Midas MR18 / Behringer XR18 / X18, com a mesma estrutura da referência:
  - **Barra de abas:** `Input` · `USB Returns` · `USB Sends` · `Ultranet` · `Aux Out` · `Main Out`, com botões **I/O patching Presets** (**Salvar** / **Carregar**) à direita.
  - **Matriz de patch:** uma coluna (destino) ativa por linha — clique troca o roteamento daquela saída; botão direito troca o **Signal Tap** da célula. A aba **Aux Out** (referência) tem linhas `Aux 1–6` e colunas agrupadas `Channel 01–16`, `Aux In L/R`, `FX 1L–4R`, `Bus 1–6`, `Effect 1–4`, `Main L/R` e `USB U01–18`.
  - **Legenda de Signal Tap** (contorno = tap ativo, cheio = variante `+ Mute`): `Analog` (vermelho), `Input` (verde), `Pre EQ` (amarelo), `Post EQ` (azul), `Pre Fader` (magenta) e `Post Fader` (ciano `#38BDF8`, sem `+ Mute`), sobre a paleta escura unificada do MR18 DAW.
  - **Default Signal Tap:** seletor `keep active tap` / `Analog` / `Input` / `Pre EQ` / `Post EQ` / `Pre Fader` / `Post Fader` aplicado às novas atribuições.
- **OSC — somente endereços reais/documentados (nada inventado):**
  - **Ligado via OSC (escrita confirmada):** origem em todas as abas — `/ch/NN/config/insrc` (Input), `/ch/NN/config/rtnsrc` (USB Returns), `/routing/usb/NN/src` (USB Sends), `/routing/p16/NN/src` (Ultranet), `/routing/aux/NN/src` (Aux Out) e `/routing/main/NN/src` (Main Out); **Tap** via `/routing/{usb,p16,aux}/NN/pos` (USB Sends, Ultranet e Aux Out).
  - **Modo local/referência (aviso discreto, nada enviado):** Tap nas abas `Input`, `USB Returns` e `Main Out` (não existe endereço `pos`); com a mesa desconectada, toda alteração fica apenas no preset.
  - **Leitura da mesa:** botão **Ler da mesa** requisita o estado atual (`/routing/...` + `/ch/NN/config/...`) e preenche a matriz; a leitura usa fila dedicada no `MR18Osc` (sem conflito com a de parâmetros de canal).
- **Presets de I/O patching:** **Salvar**/**Carregar** persistem o estado da matriz (todas as abas + Default Signal Tap) como XML no `AppSettings` (`settings.xml`), somente na *message thread* (nunca na *audio thread*).
- **Ponte com o Loopback / Mixer:** botão **"Abrir In/Out Routing"** dentro do diálogo de medição de latência e botão **"In/Out"** no rodapé (visível no Mixer), para configurar visualmente roteamentos como `Aux 6 ← Ch 11 (Post Fader)` ou `Aux 1–5 ← Bus 1–5`.
- **Thread-safety:** nenhum I/O de disco, rede ou alocação na *callback* de áudio; UI, OSC e presets rodam na *message thread*. Motor de áudio, gravação, timeline, `Mixer`, 4 slots de plugin, `ModoShowComponent` e `RemoteShowServer` inalterados.
- **Testes:** novo `XAirRoutingTests` (camada pura `XAirRoutingModel.h`) cobre abas/colunas/rótulos, mapeamento nome↔índice↔valor OSC, endereços OSC reais, um destino por linha, troca de Tap, Default Signal Tap (incluindo a política `applyDefaultTap` que preserva o `pos` lido da mesa), a ponte com o Loopback (`cellSummary`/`routeSummaryForDestination`/`usbSendSummary`/`routeConsistencyWarning`), serialização de estado e do book de presets, e saneamento de valores fora da faixa. O `MixerMathTests` cobre o mapeamento puro do Fader Flip (faixa de alvos, `oscSendIndex`, rótulos e apelidos).
- **Medição de latência por loopback físico (cabo XLR) ajustada:**
  - **IO de Saída (Output USB)** e **Input (Return)** selecionados entre todos os canais ativos do `AudioDeviceManager` (ex.: `Out 1`..`Out 18`, com o nome real do driver), com persistência da escolha entre aberturas do diálogo — o IO de saída não se limita a canais de gravação/faixa.
  - **Destino / Referência Física (XLR / Aux / Bus):** novo seletor no diálogo com **Main LR**, **Bus 1–6**, **Aux 1–6** e **Ch Direct**, persistido junto ao preset de loopback em `settings.xml` para documentar qual saída XLR da mesa alimenta o cabo de retorno (sem depender de OSC de roteamento).
  - **Incluir plugins na cadeia:** o diálogo mostra explicitamente o modo e o canal da cadeia; o **TOTAL** medido inclui os slots de plugin carregados (com validação para bypass geral ligado, canal sem plugins carregados ou plugins ainda carregando). Com plugins, o canal da cadeia é o próprio canal do IO de Saída.
  - **Orientação de roteamento na mesa** exibida no diálogo e adaptada ao Destino físico escolhido (fonte USB/RTN do canal, destino → saída XLR → cabo → entrada física → Input USB), pois o roteamento físico Aux/Bus/Main LR/Ch Direct não tem escrita garantida via OSC. O botão **USB/RTN canal N (OSC)** reutiliza apenas o comando já existente `/ch/NN/preamp/rtnsw`.
  - Resultado separa o **TOTAL** (com ou sem plugins) da composição do delta de calibração (driver, cadeia declarada e delta), evitando contar os plugins duas vezes no rodapé.
  - Robustez do probe: timeout/cancelamento não deixa mais o estado do loopback preso; transições de estado na thread de áudio seguem sem bloqueio, sem alocação e sem I/O/OSC.
- **Testes:** `LatencyToolsTests` cobre seleção de IO de saída/entrada (todos os canais ativos, mapeamento de id → índice), destinos físicos e persistência, calibração com/sem cadeia, texto do TOTAL, resumo do modo, quebra do delta e orientação de roteamento por destino.

---

## [0.9.8] — 2026-12-26
### Novidades e Recursos
- **Multi-console (Fase 1 — fundação):**
  - Nova camada de descoberta de consoles (`ConsoleProfile` + `ConsoleDiscovery`, substituindo o `MR18Finder`): varredura `/xinfo` nas portas X-Air (10024) **e** X32/M32 (10023).
  - Chip de rede clicável na barra superior: mostra o console conectado, com menu para "Procurar na rede...", "Conectar último IP" e escolha entre múltiplos consoles.
  - Com 1 console encontrado, conecta direto; com ≥2, abre menu para escolher.
  - X32/M32 já são detectados e listados (controle completo na Fase 2).
- **Modo Latência / IEM — loopback aperfeiçoado:**
  - **Medidor de sinal de retorno** ao vivo no diálogo de medição (mostra se o probe volta, com pico em dB).
  - **Modo "Incluir plugins":** o sinal de teste agora atravessa a cadeia de plugins do canal escolhido, medindo a latência real com processamento.
  - **Detecção de primeira chegada (first arrival):** o atraso reportado é a primeira chegada significativa do probe, ignorando ecos posteriores mais fortes.
  - Limiar de confiança ajustado (20%) para confirmar sinal real mesmo com plugins que degradam o teste.
  - **Persistência** da entrada/saída escolhida entre aberturas do diálogo.
  - Diagnóstico claro quando o sinal não é confirmado (melhor pico + atraso).
- **Buffer de áudio:** nova opção **96** no seletor rápido ($32/64/96/128/256/512$).
- **Versão no título da janela:** o número da versão (`v0.9.x`) aparece ao lado do nome do programa na barra de título nativa, em vez de na barra superior.
- **Janela "Atualização disponível" renovada:**
  - **Barra de progresso no download** exibida na própria janela de atualização, ao clicar em Instalar.
  - **Changelog da atualização:** a janela mostra o que muda entre a versão instalada e a nova (seções do `CHANGELOG.md` correspondentes), em área rolável.

### Notas
- Roteamento de bus→saída física via OSC foi investigado e **não é acessível** no protocolo OSC da linha X-Air/MR18 (esse roteamento é só do app de edição). O OSC expõe roteamento de entrada (`insrc`/`rtnsrc`/`rtnsw`), já usado pelo app.

---

## [0.8.8] — 2026-12-25
### Novidades e Recursos
- **Cenas de Plugins:**
  - 4 botões de cena dedicados no topo do Mixer para captura e recall instantâneo de parâmetros e bypass de todos os plugins ativos.
  - Vínculos MIDI configuráveis (CC ou Note On com modo *MIDI Learn*) por botão de cena.
  - Cenas agendadas diretamente na timeline (pista MIDI) com disparo automático em sincronia com o playhead, regiões e gravação.
- **Modo Latência / IEM (In-Ear Monitoring):**
  - Chip de telemetria de latência em tempo real por caminho (Verde $\le 5\text{ ms}$, Âmbar $5\text{–}10\text{ ms}$, Vermelho $> 10\text{ ms}$ — referência profissional Shure/IEM).
  - Contador de *xruns* acumulados desde o último play com botão de reset rápido.
  - Seletor rápido de buffer do driver de áudio ($32$, $64$, $128$, $256$, $512$ amostras) e avisos inteligentes.
  - Badges visuais individuais de latência por slot de plugin na cadeia.
  - Medição real de latência (*Round-Trip*) via loopback com sinal PRBS e correlação cruzada normalizada (calibração salva por dispositivo).
- **Kit de Palco e Controle Remoto (`/show`):**
  - Servidor OSC/HTTP embutido otimizado para controle via navegador mobile (PWA standalone com Manifesto).
  - Botão de **PÂNICO** na interface web (duplo toque em até 3 segundos) para parar o show imediatamente e acionar bypass geral de segurança (sinal seco).
  - Wake Lock integrado para manter a tela do celular acesa durante a apresentação.

---

## [0.8.6] — 2026-12-17
- **Performance e Persistência:**
  - Salvamento de projetos até $5\times$ mais rápido (varredura do XML otimizada e carregamento seletivo de mídia sem reabertura integral desnecessária).
  - Persistência automática da altura das faixas e do nível de zoom da timeline ao reabrir o projeto.
- **Documentação:**
  - Atualização do `README.md` em inglês com capturas de tela reais das abas de Gravação e Mixer.

---

## [0.8.5] — 2026-12-17
- **Medidores e Layout:**
  - VU do Mixer integrado com a saída USB (o click, guia e Virtual Soundcheck gerados no app agora aparecem nos medidores).
  - Persistência inteligente da posição da janela principal e da última aba utilizada.
  - Telemetria de CPU e Memória otimizada com valores inteiros limpos no rodapé e na Barra de Menus do macOS (`NSStatusItem`).
- **Modo Show:**
  - Adicionado painel do Modo Show com indicação da próxima música, cronômetro de show decorrido e faders rápidos para ajuste de volume de Click, Guia e VS em tempo real.
  - Endpoints HTTP leves (`/api/show/quick-volume` e `/api/show/clock-reset`).

---

## [0.8.4] — 2026-12-17
- **Interface e Sistema (macOS):**
  - Organização do menu nativo do macOS, removendo duplicidades e padronizando os menus de acordo com as diretrizes do sistema.
  - Guia detalhado no `README.md` para a primeira abertura no macOS (tratamento de quarentena do Gatekeeper).

---

## [0.8.3] — 2026-12-17
- **CI / GitHub Actions:**
  - Otimização do pipeline de compilação e testes automatizados.
  - Opcionalidade do modelo `beat_this` e refinamento de gates de warnings para compilações limpas no macOS.

---

## [0.8.0] – [0.8.2] — 2026-12-17
- **Arquitetura Base e Recursos Iniciais:**
  - Sistema completo de VSTi offline instrument renderer e suporte a 5 slots de plugins.
  - Roteamento MIDI avançado por trilha, mensagens de envio no playhead e MIDI learn.
  - Motor de áudio robusto com fallback automático de hardware e sistema autônomo de auto-atualização (*updater* via GitHub Releases).
  - Gravação multipista simultânea e exportação de Stems / RPP (REAPER) / Cakewalk.

---

## [0.1.0] – [0.7.x] — 2025 – 2026-12-16
- **Gênese e Consolidação da DAW:**
  - Estruturação do motor de áudio em tempo real com suporte a múltiplos canais e roteamento OSC via porta 10024 para mesas Midas M-Air / Behringer X-Air (`/xremote`).
  - Timeline multipista, gravação de áudio e MIDI, metrônomo integrado e controle de transporte.
  - Interface gráfica baseada em JUCE com paleta de cores escura e profissional (`#12151B`).
  - Implementação inicial de hospedagem de plugins VST3 e AU.
