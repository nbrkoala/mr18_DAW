# OpenCode no Windows — criar versão Windows x64 Full test do MR18 DAW

Você está no **OpenCode rodando no Windows**, dentro da pasta extraída deste kit. O objetivo é transformar este projeto JUCE/CMake em uma **versão Windows x64 testável**, com o maior parque possível de recursos, e gerar um **instalador grande “Full” para teste como administrador**.

**Não responda só com instruções.** Execute no Windows: inspecione, modifique, compile, teste e corrija. Trabalhe somente dentro desta pasta; preserve tudo que funciona no macOS com `if (APPLE)`, `#if JUCE_MAC`, `#if defined(__APPLE__)`, não quebre o build Mac se puder verificar. **Não alegue teste feito sem ter rodado.** Se uma dependência não puder ser incluída, crie/atualize `FULL-PAYLOADS-REQUIRED.txt` explicando exatamente arquivo, versão, URL, hash, licença, comando silent e motivo. Não invente URLs, hashes, switches, APIs ou licenças.

---

## 1. Requisitos desta máquina Windows

Confirme:

- **Windows 10/11 x64**; não usar pacote Mac `.app`, `.dylib`, `.dmg`, ad-hoc `.app` signing.
- **Visual Studio 2022 Build Tools** com workload **Desktop development with C++** + Windows SDK; ou Visual Studio 2022.
- **CMake >= 3.22**, **Git**, acesso a internet para `FetchContent` se não estiverem em `build`; PowerShell.
- **Inno Setup 6** para `.exe`; **WiX Burn** se precisar chaining robusto; `.msi` não basta para bundling `.exe`.
- **Microsoft WebView2 Runtime Full Offline Installer x64** se quiser pacote offline.
- **Microsoft VC++ Redistributable x64 offline** (`vc_redist.x64.exe`) ou app-local runtime.
- **ONNX Runtime Windows x64** versão confirmada, preferencialmente compatível com ONNX Runtime 1.19.2 se disponível. Baixar pacote oficial, verificar hash. Incluir `onnxruntime.dll`, `.lib`, providers/shared, headers.
- **Steinberg ASIO SDK + licença** somente se `MR18_ENABLE_ASIO=ON`; não incluir SDK protegido. **ASIO driver** do MR18/XR18 fornecido pela Behringer, com instalador silent testado, somente com permissão.
- **VST3 plugins x64** somente se licenciados/redistribuíveis. App inclui host; não inclui todos os plugins. **AudioUnit não existe no Windows.**
- Driver **MR18 / XR18** Windows + firmware só com pacote fornecido pelo fabricante e teste em hardware real.
- Certificado **Authenticode** para release público; teste sem assinatura pode ter aviso SmartScreen, mas não alegar signing.

---

## 2. Faça inventário real

Leia `CMakeLists.txt`, `Source`, `third_party`, `Source/THIRD-PARTY-NOTICES.txt`, `Source/AudioImport.h`, `Source/Main.cpp`, `Source/Player.h`, `Source/StemExport.h`, `Source/CakewalkExport.h`, `Source/RppExport.h`, `Source/MetronomeExport.h`, `Source/SettingsPanel.h`, `Source/MixerWebPanel.h`, `Source/LocalStems.*`, `Source/BeatThisTempo.*`, `Source/MacAlias.mm`, `Source/ReaperImport.h`, `Source/Project.h`, `Source/AppSettings.h`.

Registre conflitos atuais. Já identificados na reconstrução original:

- `CMakeLists.txt`: `MacAlias.mm`, `LocalStems.cpp`, ONNX Runtime, modelos, packaging só `if (APPLE)`.
- `JUCE_PLUGINHOST_AU=1` incondicional; Windows precisa `JUCE_PLUGINHOST_AU=0`, `JUCE_PLUGINHOST_VST3=1`; `AudioUnit` só macOS.
- `LocalStems.cpp`, `BeatThisTempo.cpp`: implementação real só `#if defined(__APPLE__)`; resto retorna erro macOS.
- `Source/MacAlias.mm`: só macOS; excluir Windows; `resolveMacAliasPath` já condicionada `JUCE_MAC`.
- `CoreAudioFormat`: só `JUCE_MAC`; Windows precisa formatos JUCE/WMF ou alternativa testada.
- `Mach`, `mach_*`, `sysctl`, `task_info`, `host_statistics`, includes `sys/sysctl` em `Main.cpp`, `LocalStems`: guard `#if JUCE_MAC` / `_WIN32`; implementar equivalente Windows só se necessário.
- `#pragma clang diagnostic` incondicionais: MSVC precisa `#ifdef __clang__`, `#ifdef _MSC_VER`, `#pragma warning`, ou remover warning local.
- `Cmd`, `Finder`, `.app`, `Contents`, `.dylib`, `.icns`, `@loader_path`, `xattr`, `osascript`, `ditto`, `hdiutil`, `codesign`: criar equivalentes Windows ou remover só texto.
- **JUCE 7.0.12**: `WindowsWebView2WebBrowserComponent` **não existe**; não inventar. Verificar `juce::WebBrowserComponent::Options`. JUCE 7.0.12 documenta `withBackend`, `Options::Backend::webview2`, `JUCE_USE_WIN_WEBVIEW2`. Se ativar WebView2, precisa pacote `Microsoft.Web.WebView2`, `WebView2Loader.dll`, `WebView2.h`, `WebView2Loader.lib` conforme build CMake/JUCE real. Confirmar no source `build*/_deps/juce-src`, não assumir API antiga.
- Browser pode cair para `ie` só como teste, **não como versão Full**; `MixerWebPanel` precisa funcionar com WebView2 ou fallback honesto.
- `AppSettings::useAu=true`; no Windows iniciar `useAu=false`, esconder/desativar AudioUnit sem remover opção macOS.
- Pasta `Models` precisa ser copiada ao lado do `.exe`, porque `BeatThisTempo` / `LocalStems` procuram `Models`, `Resources/Models`, `Source/Models`, `MR18_*_MODEL`. Confirmar destino Windows no packaging.
- `Source/Models/beat_this.onnx`, `Source/Models/htdemucs_6s_fp16weights.onnx`, `Source/Icons/MR18Daw.png`, `Source/THIRD-PARTY-NOTICES.txt` existem no kit.

---

## 3. Build limpo mínimo primeiro

Criar `docs/WINDOWS.md`, `scripts/build-windows.ps1`, `scripts/package-windows.ps1`, `.github/workflows/windows-test.yml` se possível.

```powershell
cmake -S . -B build-windows `
  -G "Visual Studio 17 2022" -A x64 `
  -DCMAKE_BUILD_TYPE=Release

cmake --build build-windows --config Release --parallel
```

**Objetivo Fase 1:** `.exe` Release x64, **zero warnings**, **zero errors**; app abre; sem local AI inicialmente se ONNX ainda não estiver portado. Não silenciar warnings com `/wd`, `_CRT_SECURE_NO_WARNINGS`, `-Wno`, `JUCE_IGNORE...` só para buildar; corrija código. `juce_recommended_warning_flags`. No final rodar `/WX`, ou `CMAKE_COMPILE_WARNING_AS_ERROR=ON`, se já houver build limpo.

Corrija portabilidade Windows antes de empacotar:

- `MAX_PATH`, Unicode accents, espaços, `C:\`, UNC, backslash `\`, case-insensitivity, reserved names, CRLF, UTF-8.
- `.wav`, `.WAV`, `.mp3`, `.flac`, `.ogg`, `.m4a`, `.rpp`, `.mr18`, `.vst3`.
- `%APPDATA%`, `%LOCALAPPDATA%`, `%ProgramData%`, `%USERPROFILE%`, `%CommonProgramFiles%`, `Documents`, `GetSpecialLocation`.
- App data `MR18Daw`, `appDataDir`, `recordingsFolder`, `currentProjectDir`, `projectDir`, `resolveMedia`.
- `MICROPHONE_PERMISSION_*`, Windows Privacy microphone, audio device permissions, WASAPI shared/exclusive, DirectSound, `AudioIODeviceSelectorComponent`, 18×18, sample rate matching, MR18/XR18.
- Keyboard `commandModifier` vira Ctrl no Windows, `deleteKey`, `backspace`, shortcuts salvos, `Cmd`→`Ctrl`, `Finder`→Explorer, `Show in folder`.
- RemoteShow firewall Windows `netsh`, TCP `80`,`8080`, UDP `10024`, rede privada, `UAC`, não assumir `socketfilterfw`.
- No Windows `HWOUT`, routing `.rpp`, `CLICK`, plugin scan output deve usar `C:\Program Files\Common Files\VST3`, não caminhos `.app`.

---

## 4. Full supported no Windows

Ativar tudo que JUCE + Windows + licenças permitirem:

### App features já existentes

- Gravação/Mixer, **2 abas**, VU meters.
- Channel Editor **INPUT / GATE / COMP / EQ**.
- EQ **RTA**, drag, Comp **GR**, Auto Time, `Gate`, `Comp`, `EQ`, `CLICK`, `Region`, `Tempo`, `CLICK`, `RPP`, `Cakewalk`, `Stem`, `Render`, `LocalStems`, `BeatThis`.
- Gate / Comp / EQ presets + preset dialogs, plugin presets, plugin menus, plugin scan + add + edit + remove + bypass + panic + copy/paste chain.
- Region dedupe, BPM médio, BPM total, região + `CLICK`, região + tempo variações.
- **CLICK output-only** implementado em `MetronomeExport`, `StemExport`, `CakewalkExport`, `RppExport`: verificar sem quebrar. Nome `CLICK`. Faixa `CLICK` só output. Tamanho exato `[startSec,endSec)`, `numSamples`, output `totalSamples`, **sem `leadIn`, `trailing`, `2*barDur`, `metronomeLengthSec`, pre-roll/post-roll**. Não adicionar track no projeto. **Stem + Cakewalk + RPP**. Output original `CLICK`, se houver, não apagar; apenas mixar/separar conforme regras.
- `CLICK` uses `settings.metronomeSoundPath`, `settings.metronomeVolumeDb`, synthesized click fallback. Stem/Cakewalk custom sound + volume; RPP synth. Testar duplicate `CLICK`, custom click, no custom click, `muted`, `solo`, região, per região, BPM variações, `1..300`, `numerator`, `denominator`.
- Não alterar `Project::Data`, `session`, `Clip`, `Track`, `Region`, `tempoMap`, `positionSec`, `lengthSec`, `offsetSec`, `playRate`, `file`, `sourceFile`, `gain`, `mixed`, waveform, mixer original; verificar serialização antes/depois.
- Export bug original corrigido: `AudioFormatWriter::writeFromAudioSampleBuffer` retorna `bool`; **nunca comparar `!= n`**; check `! writer->writeFromAudioSampleBuffer(...)`. Cakewalk + Stem + rest. Verificar erros disco cheio / permissão e pacote incompleto não marcado sucesso.

### Plugins Windows

```cmake
set(JUCE_PLUGINHOST_VST3 1)
set(JUCE_PLUGINHOST_AU 0)
```

- Ativar **VST3** scan + x64 + `VST3PluginFormat`.
- `C:\Program Files\Common Files\VST3`, `{app}\VST3`, pasta `plugins-vst3`.
- **VST2** só se `JUCE_PLUGINHOST_VST`, Steinberg SDK + licença.
- **AudioUnit** impossível; no Windows ocultar ou desativar. Não fingir AU.
- Se incluir VST3 plugins, instalar `.vst3`, dependências, `Contents\x86_64-win`, recursos, licença; scan pós-instalação como usuário normal.
- VST3 macOS não serve. Plugin 32-bit não serve para host x64.

### Audio Windows

- **WASAPI shared**, **WASAPI exclusive** se estável, **DirectSound** fallback.
- **ASIO** condicional `MR18_ENABLE_ASIO=ON`, SDK + `ASIO_SDK_ROOT`; verificar include `iasiodrv.h`, `asio.h`, `asiodrivers`, `asio`, `asiolist`, `.lib`, driver; testar latency + MR18/XR18.
- **CoreAudioFormat** não existe; verificar `.m4a`, `.aac`, `.wma`, `.mp3`, `.flac`, `.wav`, `.ogg`; WMF/OS codecs; não incluir Mac `.dylib`.
- **MR18 / XR18** OSC UDP `10024`, `/xinfo`, auto discover, audio USB 18×18, `XRemote`, `CLICK`, `MR18Finder`, `MR18Osc`, routing; firewall + driver + hardware teste.

### Local AI full parity

Portar `LocalStems.cpp` + `BeatThisTempo.cpp` para `#if defined(__APPLE__) || defined(_WIN32)`, sem quebrar mac.

```text
ONNX Runtime Windows x64
onnxruntime.dll
onnxruntime.lib
onnxruntime_providers_shared.dll   # se fornecido
Models/beat_this.onnx
Models/htdemucs_6s_fp16weights.onnx
Source/THIRD-PARTY-NOTICES.txt
```

**Beat This!** `MelSpectrogram`, `InferenceProcessor`, `DBNPostprocessor`, PocketFFT, thread cancellation; **HT-Demucs 6s** output 6 stems: `Bateria`, `Baixo`, `Outros`, `Voz`, `Guitarra`, `Piano`. Confirmar FP16 Windows CPU. Confirmar `Ort::Session` **path `std::wstring` sob `_WIN32`**; JUCE `modelPath` convert `toWideCharPointer`. Confirmar ONNX runtime version, `Ort::GetApi`, `Ort::MemoryInfo`, tensor shapes, float32, sample rate `44100`, `kSegment`, `kOverlap`, output shape `[1,6,2,343980]`, input `[1,2,343980]`. Modelos `beat_this.onnx`, `htdemucs` hash. Tempo variações `BPM`, downbeat, `numerator`, `denominator`, `firstDownbeat`, `trimSec`, `averageBpm`, `singleAverageBpm`.

Teste **memory**: current loaders read whole file; músicas >15min dividir. Teste cancellation e exception `Ort::Exception`, `InferenceCancelled`, no files on failure. `modelAvailable()` deve verificar runtime + model + plataforma, não só file exists.

### WebView2 + MixerWebPanel

Se ativar WebView2:

```cmake
target_compile_definitions(MR18Daw PRIVATE JUCE_USE_WIN_WEBVIEW2=1 JUCE_WEB_BROWSER=1)
```

```cpp
auto options = juce::WebBrowserComponent::Options{}
    .withKeepPageLoadedWhenBrowserIsHidden()
    .withBackend (juce::WebBrowserComponent::Options::Backend::webview2);
```

Confirmar enum namespace exato no JUCE incluído. `BridgeBrowser` pode herdar `juce::WebBrowserComponent` normal com options WebView2; não `WindowsWebView2WebBrowserComponent`. `WebView2` runtime + loader. Page `file://`, `mixer.html`, JS `goToURL("javascript:...")`, navigation interception `mr18-bridge.local`, Unicode, relative paths. Se não houver WebView2, fallback honesto ou `ie` só para teste **não conta Full**.

---

## 5. Instalador Full administrativo offline

Criar **`MR18-DAW-0.8.0-windows-x64-full-setup.exe`** + **portable ZIP** + **`SHA256SUMS-WINDOWS-FULL.txt`** + `LEIA-ME-WINDOWS.txt` + `THIRD-PARTY-NOTICES.txt` + `FULL-PAYLOADS-REQUIRED.txt` + `SBOM`.

Recomendado **Inno Setup**:

```ini
[Setup]
AppName=MR18 DAW
AppVersion=0.8.0
AppId=com.meuprojeto.mr18daw   ; GUID fixo pode ser usado se criado, não inventar conflito
DefaultDirName={autopf}\MR18 DAW
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog   ; verificar sintaxe Inno
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputBaseFilename=MR18-DAW-0.8.0-windows-x64-full-setup
Compression=lzma2
SolidCompression=yes
```

- Usuário instala como admin ou recebe UAC e clica **OK/Sim**; se não tiver senha admin, usar variante per-user sem drivers/firewall, não fingir Full.
- **Offline** `.exe`, `.dll`, `Models`, `Resources`, runtime, WebView2 Full Offline, VC Redist, ONNX Runtime, plugins/drivers **licenciados**, licenças. Script de packaging **falha** se componente `checked/full` não tiver payload. Não criar Full incompleto.
- App launch `runasoriginaluser`, não app sempre elevado; elevação só install/driver/firewall.
- `[Components]` Full checked: `core`, `vc`, `webview`, `localai`, `asio`, `vst3`, `plugins`, `driver`, `show`, `shortcuts`, `firewall`. `core` fixed. Variante `full-supported` remove drivers/plugins externos.
- `[Files]` app, `Models`, `Resources`, `*.dll`, `vc_redist`, `MicrosoftEdgeWebView2RuntimeInstallerX64`, `onnxruntime`, `vst3`, vendor driver só se existir.
- `[Run]` `vc_redist.x64.exe /install /quiet /norestart`; `MicrosoftEdgeWebView2RuntimeInstallerX64.exe /silent /install`; checks registry `VCRedistInstalled`, `WebView2Installed`. Driver somente com comando silent documentado; senão `postinstall`, usuário clica OK, `reboot` reportado.
- Firewall `netsh advfirewall firewall add rule name="MR18 DAW Modo Show TCP" dir=in action=allow protocol=TCP localport=80,8080`, TCP `8080`, UDP `10024`, outbound MR18 OSC `10024`, programa `{app}\MR18 DAW.exe`. Não bloquear promessa externa firewall.
- Registrar `.mr18`, atalhos, uninstall, upgrade, permissions, `reboot`, post-install scan VST3, `setup logs`.
- `settings` defaults no app, não escrever `%APPDATA%` de usuário como admin: `useVst3=true`, `useAu=false`, `metronomeOn`, VST3 scan, `autoConnect`, `autoDiscover`, local AI disponível; pedir reboot se driver.
- **Signing**: `signtool sign /fd SHA256 /tr <RFC3161_URL> /td SHA256`, verificar `signtool verify /pa`; não reassinar terceiros indiscriminadamente. Ad-hoc Mac não serve. SmartScreen reputação mesmo com certificado.
- Checksums `Get-FileHash -Algorithm SHA256`, `SHA256SUMS`, artefato ZIP teste.

**Inevitáveis:** sistema OS/drivers/hardware; permissões; rede externa; licenses; AudioUnit; arbitrary VST3/AU; arbitrary drivers; arbitrary FFmpeg; admin rights; reboot; SmartScreen; Windows ARM64 separado; macOS `.dmg`. Não alegar que é possível incluir tudo sem fornecedor + licença + teste.

---

## 6. CI Windows teste

Criar `.github/workflows/windows-test.yml`, `windows-latest`, `windows-11-arm` só ARM64 separado, `windows-2019` só se min Windows testado.

```yaml
name: Windows test
on: [push, pull_request, workflow_dispatch]
jobs:
  windows-x64-full:
    runs-on: windows-latest
    steps:
      - uses: actions/checkout@v4
      - name: Configure + build
        run: |
          cmake -S . -B build-windows -G "Visual Studio 17 2022" -A x64
          cmake --build build-windows --config Release --parallel
      - name: Package
        run: pwsh scripts/package-windows.ps1 -Full
      - uses: actions/upload-artifact@v4
        with:
          name: MR18-DAW-windows-x64-full
          path: dist-test/MR18-DAW-*windows*x64*setup.exe
```

Install Inno (`choco install innosetup`, verificar) ou WiX; `actions/setup-node`, `actions/setup-dotnet`, `microsoft/setup-msbuild`. Baixar payloads verificando SHA256; `FetchContent`. CI **Full** só se licenças + payloads secrets + runners disponíveis. Senão CI `full-supported`. Artifact para teste.

---

## 7. Teste final no Windows

Rodar **Clean VM Windows x64 offline + admin**, sem VC++, WebView2, ONNX, app, modelos, drivers, plugins:

- app + shortcuts + `.mr18` + acentos + `C:\` + UNC + spaces.
- render gravação + playback + `CLICK` + metronome + tempo + região.
- **CLICK output exato em Stem full/per region + Cakewalk full/region + RPP**; original intacto.
- Stems + `CLICK`, processar/seco, latência, disco cheio, permissão, pacote incompleto.
- Cakewalk `CLICK` + MIDI + readme; RPP `Audio/CLICK`; não metrônomo interno duplicado.
- VST3 scan/load/editor/state/presets + licensed plugins incluídos + no incompatible.
- WASAPI + ASIO + MR18/XR18 + mic + routing + firewall + RemoteShow QR + reboot + driver.
- Beat This! + `Variações por downbeat`, `BPM único pela média`, `CLICK`, `renderClickWav`.
- Full checklist original app features. Build warning-free. Checksums + signature. Uninstall + reinstall + upgrade + per-user + no-admin + existing runtime + offline.

---

## 8. Regras de honestidade

- Não diga `.exe` criado se não foi.
- Não diga teste Windows feito se só build mac / code review.
- Não diga Full se local AI / ASIO / WebView2 / driver / VST3 / signing / admin installer não foi testado.
- Se build parar por dependência, listar exatamente e criar `FULL-PAYLOADS-REQUIRED.txt`.
- Não esconda erros com pragma ou testes enfraquecidos. Se teste errado, corrigir teste e explicar.
- Não deletar features mac; `CLICK` implementação recente deve sobreviver.
- Não modificar projetos/áudio/tempo/mixer originais durante testes.
- Responder final em português, listando arquivos alterados, comandos run, outputs generated, testes passados, testes não rodados, bloqueios + payloads/licenses + checksums.

**Objetivo final:** um artefato Windows x64 testável, preferencialmente `.exe` instalador Full admin offline + portable ZIP + checksums; se não puder incluir tudo, entregar **Full supported** + lista precisa do que falta, sem fingir sucesso.
