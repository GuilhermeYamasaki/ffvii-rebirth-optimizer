# FF7 Rebirth Optimizer (8GB VRAM / RX 7600)

Otimizador nativo para **FINAL FANTASY VII REBIRTH** no PC, focado em eliminar *stutters* de VRAM, crashes (`DXGI_ERROR_DEVICE_HUNG`) e gargalos pesados de GPU em placas de **8 GB de VRAM** (ex.: AMD Radeon RX 7600).

---

## Como Instalar (Pronto para Uso)

1. Abra a pasta **`release/`** deste repositório.
2. Copie apenas os **2 arquivos** (`dwmapi.dll` e `RebirthOptimizer.ini`) para a pasta `Win64` do jogo na Steam:

```text
C:\Program Files (x86)\Steam\steamapps\common\FINAL FANTASY VII REBIRTH\End\Binaries\Win64\
```

3. Abra o jogo normalmente pela Steam. Tudo funciona automaticamente ao iniciar (um arquivo `RebirthOptimizer.log` será criado na mesma pasta mostrando as otimizações aplicadas e o consumo de VRAM).

**Para desinstalar:** basta apagar `dwmapi.dll`, `RebirthOptimizer.ini` e `RebirthOptimizer.log` da pasta `Win64`. Nenhum arquivo original do jogo é modificado.

---

## O que cada arquivo faz?

### Arquivos usados pelo jogo (`release/`)
- **`dwmapi.dll`** — É o núcleo do otimizador. O Windows carrega essa DLL automaticamente quando o `ff7rebirth_.exe` abre (ela repassa todas as chamadas normais para a `dwmapi.dll` original do Windows). Em segundo plano, ela acessa o `FConsoleManager` interno da Unreal Engine 4.26 diretamente na `GameThread` e aplica os ajustes na memória com prioridade máxima (`ECVF_SetByConsole`), impedindo que o código C++ da Square Enix ignore ou sobrescreva as otimizações, além de monitorar o uso real de VRAM via DXGI.
- **`RebirthOptimizer.ini`** — É o arquivo de ajustes lido pela `dwmapi.dll` (pode ser aberto e editado no Bloco de Notas). Contém os valores calibrados de pools de VRAM para placas de 8 GB, desativação de telemetria de debug do DirectX 12 (`D3D12.EnableGapRecorder=0`), otimização de *Wave* para meshlets RDNA 3 e redução de custo de Fog Volumétrico, volume 3D de partículas em combate, sombras, reflexos (SSR) e LODs do mundo aberto.

### Arquivos de código-fonte (`src/` e `build.bat`) — *Opcionais*
- **`src/`** e **`build.bat` / `build.ps1`** — **Não precisam ser copiados para o jogo.** São apenas o código-fonte aberto em C++17/Assembly que gerou a `dwmapi.dll` e o script para recompilá-la do zero (usando MinGW-w64 `g++`), caso você queira auditar o código ou modificar a lógica da DLL no futuro.

---

## English Summary

### Quick Install
Copy **`dwmapi.dll`** and **`RebirthOptimizer.ini`** from **`release/`** into:
`C:\Program Files (x86)\Steam\steamapps\common\FINAL FANTASY VII REBIRTH\End\Binaries\Win64\`

### What the files do
- **`dwmapi.dll`**: Transparent Windows `dwmapi` proxy loaded automatically by `ff7rebirth_.exe`. Resolves Unreal Engine 4.26's internal `IConsoleManager` singleton and dispatches CVar overrides directly on the `GameThread` with `ECVF_SetByConsole` priority (preventing the game's hardcoded `ECVF_SetByCode` routines from resetting them), while logging DXGI VRAM usage to `RebirthOptimizer.log`.
- **`RebirthOptimizer.ini`**: Plain-text configuration read by `dwmapi.dll` containing tuned 8 GB VRAM streaming budgets, D3D12 debug overhead removal, RDNA 3 meshlet wave culling, and GPU optimizations for Volumetric Fog, 3D translucency lighting volumes, shadows, SSR, and open-world LODs.
- **`src/` & `build.bat` *(Optional)***: Full open-source C++17/x64 assembly source code and build scripts to recompile `dwmapi.dll` (not needed to run the mod).
