# Roteiro do MR18 DAW (reconstruído do histórico)

O documento original ("Roteiro do MR18 DAW", Claude Docs · Apenas você) abre no Claude e **exige login**; não baixa pelo link compartilhado. Reconstruído aqui a partir do histórico.

## Base e ferramentas
- **Base atual:** 0.3.x (JUCE 7.0.12, C++17, **macOS**; VST3 + AU; OSC na mesa pela UDP 10024; USB 18/18 da MR18).
- **NÃO compila no Windows.** Compilar no Mac Ventura: `xcode-select --install`, CMake (cmake.org), `cmake -B build -DCMAKE_BUILD_TYPE=Release`, `cmake --build build -j4`, ou duplo clique em `compilar.command`. 1ª vez baixa JUCE.
- Plataforma de referência de usabilidade: **Cakewalk/Sonar** (Smart Tool, Seções/Arranger, pistas de takes, Inspetor, Console, réguas/relógio). Visual próprio. (Troca anterior: "projeto Reaper" → **arquivo MIDI com BPMs/compassos/marcadores**; Cakewalk não aceita projeto gerado.)
- Pedido do usuário: **todas** as funções ("Sim todos"); plugins **só para uso ao vivo** (não para edição); estilo/cores parecidos com **X AIR Edit**; **RTA pré-fader sempre ativado** no EQ; plugin **pop-up e/ou espaço encaixado**.

## Versão 0.4 — base do projeto
- Projeto que salva/abre (faixas, clipes, regiões, BPM). Linha do tempo com zoom/rolagem.
- Gravar de qualquer ponto em faixas armadas; **punch in/out**; gravar ao vivo com playback das faixas existentes; só armados gravam; gravação sempre **seca**; **compensação de atraso** da volta USB. Gravação em som seco (crua); reprodução crua por padrão, com checkbox "Processar plugins ao exportar/tocar gravação".
- Importar **faixas externas WAV e MP3** (+M4A); converter sample rate; faixas externas usam saídas USB escolhidas.
- **Regiões** = músicas; nome, cor, **BPM por região**; régua acompanha; pop-up lista com nome/BPM/duração; **reordenar**; setlist; clicar leva a cabeça; regiões sobrepostas; repetições (SWS).
- **Click como 1ª trilha fixa** (não apagável): nasce do mapa de andamento, muda por região, 1º tempo do compasso diferente; saída USB separada (fone do baterista, fora do PA); **Converter em áudio** (WAV) e exportar.
- **Conexão automática** da mesa na rede; sincronizar nomes/faders/parâmetros; reconectar se cair; escolher mesa nas Configurações.
- **Importar projeto do Reaper `.rpp` + SWS**: regiões, BPMs, playlist (`S&M_RGN_PLAYLIST`), faixas, clipes, marcadores; pedir pasta de áudio (caminhos Win/Mac); plugins por nome (ReaPlugs p/ ReaComp/ReaEQ); **time-stretch** (SoundTouch ou Rubber Band) p/ clipes com velocidade alterada; adaptar tudo ao projeto do Reaper.
- **Exportação alinhada no zero:** todas as faixas mesmo tamanho/start/sample rate/bits; **silêncio onde não há som**; numeradas (01 Click, 02 Kick, 03 Snare...); click em 1º; ponto inicial projeto ou música; **WAV ou MP3**; faixa por faixa ou mix; seco ou com plugins; **LAME** p/ MP3.
- **Bounce:** dois modos — **pela mesa** (tempo real, L/R real com EQ/comp/efeitos da mesa) e **interno** (soma faixas+plugins+faders, sem mesa); WAV/MP3.
- **Tempo/projeto:** BPM por região; régua de compassos segue BPM; relógio (região+BPM em cima; tempo na região grande; nome+posição+total pequeno); **mudar BPM não estica áudio** (time-stretch à parte); tempo total; marcadores; **MIDI** com BPMs/compassos/marcadores.
- **Acesso remoto (celular navegador, mesma rede):** página **Músico** (PIN, via/UX bus própria, auxiliares e efeitos por nome, Play) + página **Show** (setlist, tocar/pausar/próxima, armar/gravar canais pré-selecionados); 1ª tela ao digitar IP mostra nomes dos auxiliares e efeitos; só o Mac fala com a mesa.
- **Show:** modo simplificado; fila de músicas; botões grandes; parar no fim ou seguir; **toque duplo/trava** (anti-acidente); **pânico** (muta todos os retornos USB); **bypass geral de plugins**; **carregar próxima música** em memória; transição (crossfade/stop); **letras e cifras sincronizadas** (tela externa + celular); loops/seções ao vivo; pedais/MIDI; **cenas da mesa por música**; **mute groups + DCA**; snapshots da mesa; **trava do modo Show** (+48 V, troca de entrada, reset); **modo paralelo** (som seco sempre na física; plugin num canal à parte) p/ nunca cortar; **sessão em rede / replica** (2º Mac sincronia + assume); **click/contagem**; pausar/armar p/ gravar por celular; **failover**.
- **MIDI (final do roteiro):** trilha MIDI; enviar mensagens a outros dispositivos; **troca de presets de plugins**; **MIDI learn**; ler presets de cada plugin; **trilha de MIDI** p/ pedais/luz; pedais.

## Controle da MR18 (todas as funções X Air; USB-failsafe; estilo X AIR Edit)
- **USB-failsafe:** adicionar plugin troca canal p/ USB automaticamente; se placa desconectar, volta p/ entrada física **mantendo roteamento** (nunca mudo); reconecta após estabilizar; **timeout menor** + **vigia de áudio** (volta < ~0,5 s); tempo de religar **ajustável** (1/2/3/5/10 s, padrão 2 s); **não corta som**; **modo paralelo**; **alertas**.
- **Medidores** (antes/depois): entrada, EQ, gate (redução), compressor (redução), plugins, saída; app mede antes/depois de cada plugin; mesa manda nível + redução gate/comp por OSC; EQ sem barra própria; **RTA pré-fader sempre** no EQ; **clip**; usar sinal p/ ver canais ativos antes de armar. (Confirmar conjuntos OSC da X Air; não inventar números.)
- **Painel do canal:** pré (ganho, fase, +48 V com confirmação, low cut), gate, compressor, EQ 4 bandas; gráficos; RTA; **canais 17/18** linha (sem +48 V/ganho); painel detalhado.
- **Mesa:** buses (6), Sends On Fader, **4 máquinas de efeito** (tipo+parâmetros, retornos; **editar**; ver X AIR Edit), master (L/R EQ+comp), mute groups, DCA, snapshots, roteamento (entrada + envio USB; verificar `/ch/NN/preamp/rtnsw`), monitor/fone, PFL/solo, canal (nome/cor/ícone/link estéreo), controle da mesa completo; **nome via OSC /ch/01/config/name** (12); sincronização `/xremote`.
- **Assistente de gravação seca** (ponto de envio USB antes do fader/processamento); **presets de canal**; **backup completo da mesa**; **automação por música** (faders/mutes/envios); **cenas por música**; **salvar estado de cada música**.
- **Conexão automática** (procurar, conectar, sincronizar; última mesa; reconectar).

## Host de plugins (todas as melhorias; só ao vivo)
- **Estado dos plugins salvo** (mais urgente); plugins por música com **pré-carregamento** + **troca sem falha** (cauda termina); restaurar ajustes.
- **Entrada ao vivo → plugins → USB** ao vivo; som **seco se plugin carregando/falhar**; USB-failsafe; `/ch/NN/preamp/rtnsw`.
- **Compensação de latência** (por plugin + total); alinhamento entre canais; modo ao vivo.
- **Proteção contra travamento** (quarentena; canal volta seco); **varredura isolada + vigia**; **processo separado** (mais difícil).
- **Medidor de CPU por plugin** + **congelar faixa**; **bypass automático** se pesar; **bypass sem estalo**; **bypass geral (pânico)**; **A/B**.
- **Parâmetros favoritos** (4–8 na tela); **lista melhor** (favoritos, categorias, incompatíveis por chip); **presets/modelos de cadeia**; **sidechain**; **plugins no master** (bounce); **plugin original em pop-up e/ou espaço encaixado** (carrega de verdade); **MIDI learn** + presets; **plugins VST3 e AU**; identificar por nome (L1+, Sonic Maximizer; ReaPlugs; Intel vs Apple Silicon).
- Considerado fora por ora: **MIDI/instrumentos virtuais**; esticar áudio por BPM (sem time-stretch); projeto **Cakewalk** gerado; **distribuir** app (licenças de time-stretch); etc.

## Decisões pendentes de confirmar
- Confirmar OSC da X Air (meter, escalas, `/ch/NN/preamp/rtnsw`, sends, efeitos, DCA, mute groups, snapshots); não inventar número se a mesa não expuser.
- Confirmar limites (nome 12; canais 17/18; sample rate MR18 44,1/48; 18 retornos USB).
- Timeout de rede vs USB; religação padrão 2 s; ajuste 1/2/3/5/10 s.
- SWS exato dentro do `.rpp`; `.rpp` de exemplo; Cakewalk como DAW de destino (→ MIDI).
- Plugin pop-up vs encaixado vs ambos; SoundTouch vs Rubber Band; MP3 via LAME; modo paralelo padrão.
