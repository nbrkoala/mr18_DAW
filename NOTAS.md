# MR18 DAW v0.8.0 — reconstrução independente

Esta cópia foi reconstruída **sem o Claude**, a partir de:
- arquivos salvos localmente (`D:\Downloads\CMakeLists.txt`, `D:\Downloads\compilar.command`), e
- o histórico da conversa compartilhada (os arquivos que o Claude criou), lido pela API pública.

## O que é fiel
- `CMakeLists.txt` (MR18Daw 0.8.0, JUCE 7.0.12, C++17, plugins VST3+AU, macOS).
- `compilar.command`.
- `Source/Main.cpp` — versão **0.3.1** real do Claude (cópia integral).
- `Source/MR18Finder.h` — **0.3.1** real do Claude (cópia integral).
- `XAirParams`, `Session`, `AppSettings`, `DryRecorder`, `MR18Osc`, `Player`, `TrackList`, `MixerPanel`, `ChannelPanel`, `PluginsPanel`, `SettingsPanel`, `Translations` — base **0.3** do Claude (texto íntegro).

## Reconstruído / ajustado à mão (não é a 0.3.1 exata do Claude)
O Claude gerou a 0.3.1 com comandos que **não ficaram salvos por completo**. Por isso reconstruí a melhor versão possível:
- `Player.h`: parte da **0.3** + `createChainsXml()` / `restoreChains()`.
- `AppSettings.h`: acrescentados `autoDiscover` e `usbFailsafe` (usados pela 0.3.1).
- `MR18Osc.h`: acrescentado `onConnectionLost` + disparo único por queda.
- `SettingsPanel.h`: acrescentados `onSimulateUsbLoss`, `setFolderText` (já havia), toggles `autoDiscover`/`usbFailsafe`, botão "Simular queda da USB", `simulateUsbLoss`.

## Limitações honestas
- **Não compilei nem testei.** O app é **macOS**; este PC é **Windows**. Precisa rodar no Mac (Xcode + CMake).
- **Estado interno dos plugins**: `createChainsXml` salva o estado em base64, mas `restoreChains` **não reaplica** `setStateInformation` depois do carregamento assíncrono. (A 0.3.1 do Claude dizia salvar ajustes; não é garantido aqui.)
- **Plugin em canal ao vivo**: no código da 0.3, os plugins processam **gravações** (`Player`), não a entrada ao vivo. Pode ser a causa do bug "plugin não recebe sinal / não sai som na mesa". Ver `ROTEIRO`/correções.
- **Português**: reconstruí `Translations.h`, mas os "erros bizarros de português" da 0.3.1 não foram enumerados no histórico; preciso de exemplos.
- `compilar.command` e o `CMakeLists.txt` podem trazer textos acentuados levemente corrompidos na origem.

## Correção aplicada
- Timeout de re-ligação da USB reduzido (5000 ms → **2000 ms**) em `Main.cpp`.

## Correções aplicadas neste Mac (sessão de compilação/teste)
1. **Compilação no Mac:** `build/` antigo (cache de outra máquina apontando pra `~/Downloads/app`) removido; `Translations.h` string bruta `R"(...)"` → `R"JUCE(...)JUCE"` (`)"` interno fechava cedo); build limpo `cmake -B build -DCMAKE_BUILD_TYPE=Release` + `cmake --build build -j4`. **`[100%] Built target MR18Daw`.** Só 3 avisos `-Wswitch-enum`. (Nota: `grep -P` não existe no macOS; varreduras refeitas com Python.)
2. **Português (mojibake):** causa = **JUCE 7 `String(const char*)` usa `CharPointer_ASCII`, não UTF‑8**; `juce::translate(const char*)` usava isso. Criado `Source/Utf8Trans.h` redefinindo `TRANS` → `juce::translate(juce::String::fromUTF8(...))`; incluído antes do JUCE. Corrigidos também `"Português (Brasil)"` (não passava por `TRANS`) e `"·"`. Acentos/`Ç` e `Ø` ok. Fontes UTF‑8 válidas, sem CRLF/mojibake. **Gramática dos textos não foi revisada um a um.**
3. **USB reconectar:** `restaurarDispositivoMr18()` re‑seleciona mesa como dispositivo de áudio (entrada+saída) ao reconectar (mantém `aplicarRegraDaUsb`). **Confirmado pelo usuário.**
4. **Entrada ao vivo → plugins → saída USB:** `Player::audioDeviceIOCallbackWithContext` roteia, quando não toca, canal **com cadeia** live→`processChain`→saída USB. **Confirmado pelo usuário.** (Mono; sem compensação de latência; `restoreChains` não reaplica `setStateInformation`.)
5. **Gravação sempre crua; plugin não é gravado:** `DryRecorder` grava entrada bruta, callback separado. **Não foi verificado no hardware** a separação USB‑send vs USB‑return da mesa.
6. **Reprodução crua por padrão + checkbox:** `Player::processPluginsOnPlayback` (default **false**); checkbox **"Processar plugins ao exportar/tocar gravação"**. **Confirmado pelo usuário.** `ROTEIRO` "reprodução processada" atualizado. **Sem exportação pra arquivo processado; sem export novo.**
7. **Configurações já salvam automático** (`AppSettings::save`, `settings.xml`; `settings.save()` em cada mudança). **Confirmado pelo usuário.** Botão "Salvar" não adicionado (não necessário).
