# Guia de latência ao vivo / in-ear (IEM)

**MR18 DAW** — modo "Latência / IEM" (Fase 1 + teste de loopback).  
Público-alvo: vocalistas, instrumentistas e técnicos de som que usam fones de ouvido (in-ear) com a MR18/XR18/X18.

> A latência é cumulativa: cada etapa da cadeia soma. Em in-ear, o ouvido está colado ao transdutor, então qualquer atraso entre o que você canta/toca e o que ouve é sentido imediatamente — diferente de um wedge, onde o som viaja pelo ar.

## 1. Por que a latência importa no IEM

| Latência (ida e volta) | Percepção | Impacto no IEM |
|------------------------|-----------|----------------|
| ≤ 5 ms | impercetível | confortável para cantar/tocar |
| 5 – 10 ms | começa a ser notada | aceitável para wedge; já incomoda alguns cantores em IEM |
| > 10 ms | perceptível | dificuldade de afinação e timing; evite em IEM |

Fonte de referência: [Shure — Digital Wireless Latency Explained](https://www.shure.com/en-US/insights/shure-whiteboard-digital-wireless-latency-explained) e estudo resumido no [Visono — In-ear latency research](https://visono.se/en/news-and-guides/guides/what-does-research-say-about-in-ear-latency.html).

**Regra prática:** tente manter o total do caminho ao vivo (entrada → plugins → saída) em **≤ 5 ms** para IEM, e abaixo de 10 ms para wedge.

## 2. O que o MR18 DAW exibe (rodapé / chip)

Na aba Gravação e na aba Mixer, o rodapé inferior mostra:

```
IEM 3,8 ms | buffer 128 (2,7 ms) | saída +0,9 ms | entrada +1,0 ms | cadeia +0,2 ms (Canal 3) | ao vivo 4,1 ms | reprodução 0,9 ms
```

- **Chip colorido** (à esquerda): verde ≤ 5 ms | âmbar 5–10 ms | vermelho > 10 ms.
- **Caminho ao vivo**: entrada + pior cadeia de plugins + saída (+ calibração de loopback, se houver). É o que o músico ouve no in-ear ao cantar/tocar ao vivo.
- **Caminho de reprodução**: saída (+ cadeia se "Processar plugins ao tocar" estiver ligado). É o que sai nas backing tracks/guia.
- **Pior cadeia**: os canais correm em paralelo, então vale o **máximo** de latência entre todos os canais (nunca a soma). O canal detentor aparece entre parênteses (ex.: Canal 3).
- O buffer do driver **já entra** nas leituras de entrada/saída do JUCE/CoreAudio — não é somado de novo.

### Aviso de xruns

Um contador de xruns (falhas de buffer do dispositivo) é exibido em âmbar quando > 0, com a sugestão "considere buffer 256" (ou o próximo tamanho disponível). O contador é zerado a cada play e com o botão **Zerar xruns**.

## 3. Buffer recomendado para IEM

Abra o seletor rápido de buffer no rodapé (32 / 64 / 128 / 256 / 512 amostras):

| Buffer @ 48 kHz | Estimativa do buffer sozinho | Uso recomendado |
|-----------------|------------------------------|-----------------|
| 32  | 0,67 ms | somente se o dispositivo suportar sem xruns |
| 64  | 1,33 ms | **recomendado para IEM** |
| 128 | 2,67 ms | **recomendado para IEM** (seguro na maioria das USB) |
| 256 | 5,33 ms | só se houver xruns em 64/128 |
| 512 | 10,67 ms | evite para IEM |

**Aviso:** não troque o buffer durante um show — a mudança reinicia o dispositivo de áudio e pode causar falhas de áudio. O app pede confirmação se você estiver reproduzindo ou gravando.

## 4. Latência por plugin

Cada slot de plugin mostra um badge `+X ms` quando declara latência (ler `AudioProcessor::getLatencySamples()`):

- Plugins com latência acima de **2 ms** são sinalizados em **âmbar** (acima do alvo).
- Na lista de plugins (aba Plugins), slots acima do alvo mostram `(!)` ao lado do valor.
- O badge aparece no mixer nos 4 slots de cada canal e na lista de plugins.

## 5. Medir a latência real (loopback físico) — Fase 2

O número acima é uma **estimativa do driver + plugins**. A latência real dos conversores + USB + mesa só é conhecida com um teste físico (cabo XLR):

1. Pare reprodução e gravação.
2. Abra o diálogo **Medir latência (loopback)** (botão "Medir..." no rodapé).
3. Escolha o **IO de Saída (Output USB)**, o **Destino físico (XLR / Aux / Bus)** e o **Input (Return)**:
   - O combo de **IO de Saída** lista **todos** os canais de saída ativos do dispositivo aberto no `AudioDeviceManager` (ex.: `Out 1`..`Out 18`, com o nome real do driver), não só canais de gravação/faixa — o sinal de teste é injetado diretamente nesse IO de saída. Sem seleção salva, o app sugere o último canal.
   - O **Destino físico** documenta qual saída XLR da mesa alimenta o cabo de retorno: **Main LR**, **Bus 1–6**, **Aux 1–6** ou **Ch Direct**. É só referência do preset de loopback (salva junto com a seleção em `settings.xml`) — o app não envia roteamento via OSC. A orientação de roteamento abaixo muda conforme o destino escolhido.
   - O **Input (Return)** continua sendo o canal de entrada ativo (USB Return) onde o cabo XLR retorna.
4. **Roteamento na mesa** (o diálogo mostra a orientação passo a passo; o app **não** escreve Aux/Bus/Main LR/Ch Direct via OSC):
   - No canal `N` da mesa (mesmo número da Output USB), coloque a fonte em **retorno USB (RTN)**, sem mute, fader/envio abertos e sem solo em outro canal. O botão **USB/RTN canal N (OSC)** usa apenas o comando já existente `/ch/NN/preamp/rtnsw`.
   - Envie o canal `N` para o **Destino físico** escolhido (Main LR, Bus 1–6, Aux 1–6 ou Direct Out/Ch Direct) e roteie esse destino para uma **saída XLR** (routing de saída no app da mesa).
   - Ligue o cabo XLR da saída escolhida até uma **entrada física** (não use microfone).
   - Na mesa, envie essa entrada para a **Input USB** escolhida (roteamento de gravação USB).
5. Opcional: marque **Incluir plugins na cadeia**. O probe é injetado antes da cadeia do canal escolhido e atravessa os slots de plugin; o **TOTAL** medido passa a incluir a latência real dos plugins. O canal da cadeia é o próprio canal do **IO de Saída** (o probe sai na Output USB do mesmo número; por isso o modo com plugins usa canais até 16). Se o bypass geral estiver ligado, ou o canal não tiver plugins carregados, o diálogo avisa e não inicia nesse modo.
6. Clique em **Iniciar medição**. O app envia um sinal curto (~32 ms) na saída e captura o retorno na entrada; o medidor mostra na hora se o sinal está chegando.

O diálogo mostra:
- **TOTAL (interface)** ou **TOTAL AO VIVO (com plugins)**: atraso real de ida e volta detectado (correlação cruzada do sinal enviado com o capturado).
- **Driver (in+out)**: o que o JUCE/CoreAudio declara para entrada + saída.
- **Cadeia declarada**: latência declarada pelos plugins do canal (quando "Incluir plugins" está ativo).
- **Delta**: a diferença (conversor/USB/mesa não declarada pelo driver), salva por dispositivo.

A calibração (delta) é salva por dispositivo em `settings.xml` e aplicada ao caminho ao vivo do rodapé sem contar os plugins duas vezes. Repita a medição se mudar de Mac, de porta USB ou de interface.

> Sem o cabo de loopback físico não há como medir a latência real; os números do rodapé seguem sendo estimativas do driver.

## 6. Checklist rápido antes do show

- [ ] Buffer em 64 ou 128 amostras @ 48 kHz.
- [ ] Chip do rodapé verde (≤ 5 ms) no caminho ao vivo.
- [ ] Nenhum xrun desde o último play (ou contador zerado).
- [ ] Plugins com badge acima de 2 ms revisados (substitua por versões de menor latência se necessário).
- [ ] Se precisar de precisão absoluta, rode o teste de loopback e confirme a calibração.
- [ ] Não altere o buffer durante a apresentação.

## 7. Fontes

- [Shure — Digital Wireless Latency Explained](https://www.shure.com/en-US/insights/shure-whiteboard-digital-wireless-latency-explained)
- [Visono — What does research say about in-ear latency?](https://visono.se/en/news-and-guides/guides/what-does-research-say-about-in-ear-latency.html)
- [soundlatencytest.com — USB audio latency](https://soundlatencytest.com/usb-audio-latency/)
- JUCE 7.0.12 — `AudioIODevice::getInputLatencyInSamples()`, `getOutputLatencyInSamples()`, `getXRunCount()`

---

*Este guia acompanha o trabalho acumulado pós-0.9.8 (a numeração será subida quando o release for solicitado).*
