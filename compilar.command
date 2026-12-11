#!/bin/bash
# Compila o MR18 DAW e abre o app. Pode dar duplo clique neste arquivo.

cd "$(dirname "$0")" || exit 1

pausar() { echo; read -r -p "Pressione Enter para fechar esta janela."; }

echo "=== 1/4 Verificando as ferramentas da Apple ==="
if ! xcode-select -p >/dev/null 2>&1; then
  echo "As Ferramentas de Linha de Comando da Apple não estão instaladas."
  echo "Vai abrir uma janela do macOS pedindo para instalar. Clique em Instalar,"
  echo "espere terminar e depois dê duplo clique neste arquivo de novo."
  xcode-select --install
  pausar; exit 1
fi
echo "OK"

echo
echo "=== 2/4 Verificando o CMake ==="
if ! command -v cmake >/dev/null 2>&1; then
  if [ -x "/Applications/CMake.app/Contents/bin/cmake" ]; then
    export PATH="/Applications/CMake.app/Contents/bin:$PATH"
  else
    echo "O CMake não foi encontrado."
    echo "Baixe o arquivo .dmg em https://cmake.org/download/ (macOS), abra,"
    echo "arraste o CMake para a pasta Aplicativos, abra o CMake uma vez"
    echo "e depois dê duplo clique neste arquivo de novo."
    pausar; exit 1
  fi
fi
cmake --version | head -n 1

echo
echo "=== 3/4 Preparando e compilando (na primeira vez baixa o JUCE e demora alguns minutos) ==="
cmake -B build -DCMAKE_BUILD_TYPE=Release || { echo; echo "ERRO na preparação. Copie as linhas acima e me envie."; pausar; exit 1; }
cmake --build build -j4 || { echo; echo "ERRO na compilação. Copie as linhas com 'error:' acima e me envie."; pausar; exit 1; }

echo
echo "=== 4/4 Abrindo o app ==="
APP=$(find build -maxdepth 4 -name "MR18 DAW.app" | head -n 1)
if [ -z "$APP" ]; then
  echo "Compilou, mas não achei o app. Procure por 'MR18 DAW.app' dentro da pasta build."
  pausar; exit 1
fi
echo "App em: $APP"
open "$APP"
pausar
