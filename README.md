# Convolver Tuber

Plugin CLAP (Windows, x64) que convolve com um impulso (`.wav` ou `.irs`) e tem um estágio de válvula opcional depois da convolução. O motor de convolução é o TwoStage do James DSP.

Status: **v0.1.0, primeira versão.** Compila no Linux (teste de DSP) e faz cross-compilação para Windows com a interface. Ainda não foi testado dentro do FL Studio.

## O que tem

- Convolver estéreo (mono somado para o IR estéreo, igual ao módulo do render).
- Carregamento de IR pela interface (botão **Carregar IR**, aceita `.wav` e `.irs` em PCM ou float).
- Parâmetros do host: Dry/Wet, Ganho (dB), Delay L/R (ms), Bypass.
- Estágio de válvula pós-convolver: On/Off, Drive (dB), Fatness (0 a 100%). Começa desligado.
- Estado salvo no projeto: parâmetros e caminho do IR. Ao reabrir o projeto, o IR é carregado de novo pelo caminho salvo.

## Limitações conhecidas

- **Sem reamostragem.** O IR é usado na taxa em que foi gravado. Se a taxa do IR for diferente da taxa do host, a interface mostra um aviso. Use IRs na mesma taxa do projeto.
- **Só IR estéreo ou mono.** Em arquivos com mais de dois canais, usa os dois primeiros.
- **Sem modo True Stereo.** O convolver 2x2 do render não foi portado.
- **Interface mínima.** Só mostra o nome do IR e o botão. Os controles ficam na tela genérica do host.
- **Estágio de válvula não é byte a byte o do James.** O arquivo `src/james/JamesVacuumTube.c` vem do render e tem diferenças em relação ao `vacuumTube.c` original.
- **MSVC não testado.** O CI compila com MSVC, mas o build foi validado só com MinGW e GCC.

## Compilar

Windows (MSVC, com o CMake e o Visual Studio):

```
cmake -S . -B build -A x64 -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

O arquivo sai em `build/Release/convolver_tuber.clap`. Também sai pelo GitHub Actions, na aba Actions, em **Artifacts**.

Linux (só o DSP, sem interface):

```
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux
```

## Instalar no FL Studio

Copie `convolver_tuber.clap` para `C:\Program Files\Common Files\CLAP\` e rescaneie os plugins no FL Studio.

## Licença

GPL v2 ou posterior. Veja `LICENSE`.

O motor de convolução e o estágio de válvula vêm do James DSP (GPL v2 ou posterior). O carregador de WAV usa o `dr_wav` (domínio público ou MIT-0). Os headers do CLAP são MIT (`third_party/clap/LICENSE.clap`).
