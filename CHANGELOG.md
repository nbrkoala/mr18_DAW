# Changelog — MR18 DAW

Todas as atualizações e melhorias introduzidas nas versões do **MR18 DAW** estão documentadas aqui.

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

## [0.1.0] – [0.7.x] — 2025 / Início de 2026
- **Gênese e Consolidação da DAW:**
  - Estruturação do motor de áudio em tempo real com suporte a múltiplos canais e roteamento OSC via porta 10024 para mesas Midas M-Air / Behringer X-Air (`/xremote`).
  - Timeline multipista, gravação de áudio e MIDI, metrônomo integrado e controle de transporte.
  - Interface gráfica baseada em JUCE com paleta de cores escura e profissional (`#12151B`).
  - Implementação inicial de hospedagem de plugins VST3 e AU.
