# ForgeCAD — CAD parametrico 3D per Linux, macOS e Windows

[English](README.md) · Italiano

[![CI Linux / macOS](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/actions/workflows/ci.yml/badge.svg)](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/actions/workflows/ci.yml)

ForgeCAD è un CAD parametrico 3D libero e open source con un proprio kernel B-rep. Puoi creare solidi e superfici da schizzi vincolati, modificare la storia del modello, generare mesh e produrre tavole 2D e rendering. Supporta lo scambio di geometrie STEP e IGES e l’esportazione STL e OBJ.

**[Scarica ForgeCAD 0.2.0 Alpha](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/releases/tag/v0.2.0-alpha)** · **[Wiki](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/wiki)** · [Segnala un problema](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/issues)

**Compilazione** · [Linux](#installazione-su-linux) · [macOS](#installazione-su-macos) · [Windows](#compilazione-su-windows)

[![Modello di un mouse in ForgeCAD, con superfici, storyboard parametrico e pannello revisioni](docs/images/forgecad-3d.png)](docs/images/forgecad-3d.png)

Il progetto è in sviluppo attivo con il supporto dell’intelligenza artificiale. L’interfaccia è in italiano.

## Requisiti

| Componente | Requisito |
|---|---|
| Sistema | Linux con sessione grafica, macOS o Windows x64 |
| Compilatore | C++17, GCC o Clang (ClangCL su Windows), C++20 per bgfx; su macOS anche Objective-C++ e AppKit |
| CMake | 3.21 o successivo |
| Qt | Qt 6 con Widgets, OpenGL e OpenGLWidgets, inclusi i file di sviluppo |
| Grafica | Driver e contesto desktop OpenGL 3.3 Core |
| OpenCASCADE / OCCT | Facoltativo: serve solo a compilare `forgekernel_tests`, che confronta il kernel con OCCT; non serve all'applicazione |
| CUDA | Facoltativa, per la tassellazione su GPU NVIDIA |

L'applicazione e il kernel proprio non usano mai OpenCASCADE: l'eseguibile `forgecad` non lo collega e OCCT non viene distribuito con ForgeCAD. Serve solo come riferimento indipendente nei test di confronto del kernel (`kernel/occt_tests`). Se OCCT non è installato, CMake salta questi test con un avviso; per escluderli esplicitamente configurare con `-DFORGECAD_BUILD_OCCT_TESTS=OFF`.

Le istruzioni seguenti descrivono una compilazione dai sorgenti. Usare una cartella di build nuova su ogni macchina, evitando cache CMake e binari provenienti da un altro sistema.

## Scaricare i sorgenti

Da GitHub usare **Code → Download ZIP** ed estrarre il progetto, oppure clonare il repository. I comandi seguenti creano una directory locale chiamata `Linux_CAD_forFree`:

```sh
git clone https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree.git Linux_CAD_forFree
cd Linux_CAD_forFree
```

## Installazione su Linux

<details>
<summary>Ubuntu, Debian e Arch Linux</summary>

### 1. Dipendenze

**Ubuntu / Debian**, con Qt 6 disponibile nei repository:

```sh
sudo apt update
sudo apt install build-essential cmake git qt6-base-dev libqt6opengl6-dev zlib1g-dev libzstd-dev \
  libgl1-mesa-dev libwayland-dev libegl-dev libvulkan-dev
# Facoltativo, solo per i test di confronto con OCCT (forgekernel_tests):
sudo apt install libocct-foundation-dev libocct-modeling-data-dev \
  libocct-modeling-algorithms-dev libocct-data-exchange-dev \
  libocct-visualization-dev
```

Su Ubuntu alcuni pacchetti si trovano nel repository **Universe**. Su Wayland aggiungere `qt6-wayland`, se disponibile per la distribuzione.

**Arch Linux / distribuzioni compatibili con pacman:**

```sh
sudo pacman -S --needed base-devel cmake git qt6-base mesa zlib zstd
# Facoltativo, solo per i test di confronto con OCCT:
sudo pacman -S --needed opencascade
```

Su Wayland aggiungere `qt6-wayland`. Per altre distribuzioni installare gli equivalenti di compilatore C++, CMake, Qt 6, OpenGL, zlib, Zstandard con i file di sviluppo (OCCT solo per i test di confronto). zlib serve alla decompressione incrementale dei documenti con controlli sui limiti di memoria.

Riferimenti: [Qt/OpenGL su Ubuntu](https://packages.ubuntu.com/jammy/libqt6opengl6-dev), [OCCT su Ubuntu](https://packages.ubuntu.com/search?keywords=libocct-data-exchange-dev&suite=noble), [Qt su Arch](https://archlinux.org/packages/extra/x86_64/qt6-base/) e [OCCT su Arch](https://archlinux.org/packages/extra/x86_64/opencascade/).

### 2. Compilazione e avvio

Dalla directory dei sorgenti:

```sh
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux --target forgecad --parallel 2
./build-linux/forgecad
```

`--parallel 2` limita il consumo di memoria; aumentare il numero su macchine con risorse sufficienti.

</details>

<details>
<summary>Vulkan, bgfx e integrazione desktop</summary>

#### bgfx e Vulkan su Linux

Oltre alle dipendenze di base installa un compilatore C++20, il driver
Vulkan della GPU e i file di sviluppo di Vulkan, EGL e OpenGL. Servono
anche il plugin Qt della sessione grafica e le dipendenze di X11 o Wayland.

Estrai lo SDK Linux di **bgfx.cmake v1.173.9671-623** per la tua
architettura, con Vulkan abilitato e `bin/shaderc`. bgfx gestisce il
dispositivo Vulkan. Qt compone il fotogramma nei widget dopo la lettura
della texture. [Release di bgfx.cmake](https://github.com/bkaradzic/bgfx.cmake/releases/tag/v1.173.9671-623).

Dalla directory dei sorgenti di ForgeCAD, indica i percorsi dello SDK
e di Qt. Puoi omettere il prefisso se CMake trova già Qt.

```sh
BGFX_SDK="/percorso/sdk-bgfx-estratto"
QT_PREFIX="/percorso/di/qt"

cmake -S . -B build-linux-vulkan -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$QT_PREFIX" -DFORGECAD_ENABLE_BGFX=ON \
  -Dbgfx_DIR="$BGFX_SDK/lib/cmake/bgfx"
cmake --build build-linux-vulkan --target forgecad --parallel 2
```

Avvia `./build-linux-vulkan/forgecad` e cerca **bgfx Vulkan** nella barra
di stato. L’avvio automatico richiede un adattatore Vulkan NVIDIA funzionante.
Sui sistemi ibridi, ForgeCAD rispetta la selezione dei driver già impostata
nell’ambiente. L’integrazione desktop può usare `build-linux-vulkan/forgecad`.

Per richiedere Vulkan esplicitamente, usa il comando per la tua sessione.
Su un desktop Wayland, `xcb` passa da XWayland.

```sh
QT_QPA_PLATFORM=wayland FORGECAD_RENDERER=bgfx-vulkan ./build-linux-vulkan/forgecad
QT_QPA_PLATFORM=xcb FORGECAD_RENDERER=bgfx-vulkan ./build-linux-vulkan/forgecad
```

Per verificare il backend, esegui il comando seguente nella sessione grafica.
Se la prova riesce, stampa il backend e la GPU. Puoi usare `QT_QPA_PLATFORM=xcb`
anche per provare X11/XWayland. La sonda usa la selezione dei driver
dell’ambiente corrente. Per avviare l’applicazione con OpenGL usa
`FORGECAD_RENDERER=opengl ./build-linux-vulkan/forgecad`.

```sh
./build-linux-vulkan/forgecad --probe-bgfx-renderer bgfx-vulkan
```

### 3. Integrazione desktop o installazione di sistema

Lo script incluso aggiunge per l'utente corrente la voce del menu, le icone e l'associazione dei documenti ForgeCAD `.prt`, senza root:

```sh
sh packaging/linux/install-desktop-integration.sh "$PWD/build-linux/forgecad"
```

Il collegamento punta al binario compilato: dopo aver spostato la cartella ripetere l'integrazione con il nuovo percorso. Le utility `xdg-mime`, `update-mime-database` e `update-desktop-database` aggiornano le associazioni; installare i pacchetti corrispondenti della distribuzione se necessario.

In alternativa, installare binario e integrazione desktop a livello di sistema:

```sh
sudo cmake --install build-linux --prefix /usr/local
forgecad
```

Disinstallazione dell'integrazione dell'utente:

```sh
sh packaging/linux/uninstall-desktop-integration.sh
```

Disinstallazione dell'installazione di sistema con il prefisso precedente:

```sh
sudo sh packaging/linux/uninstall-desktop-integration.sh --system /usr/local
```

Ulteriori dettagli in [packaging/linux/README.md](packaging/linux/README.md).

</details>

## Installazione su macOS

<details>
<summary>Xcode e Homebrew</summary>

### 1. Strumenti e dipendenze

Installare gli strumenti da riga di comando Apple:

```sh
xcode-select --install
```

Installare [Homebrew](https://brew.sh/) seguendo le istruzioni ufficiali, quindi:

```sh
brew install cmake qt zstd
# Facoltativo, solo per i test di confronto con OCCT:
brew install opencascade
```

Le formule ufficiali sono [Qt](https://formulae.brew.sh/formula/qt) e [OpenCASCADE](https://formulae.brew.sh/formula/opencascade). Usare compilatore e librerie della stessa architettura: arm64 su Apple Silicon oppure x86_64 su Intel.

CMake richiede anche zlib, disponibile nell'SDK installato con i Command Line Tools di Xcode.

### 2. Compilazione e avvio

Dalla directory dei sorgenti:

```sh
cmake -S . -B build-macos \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix qt);$(brew --prefix zstd)"
cmake --build build-macos --target forgecad --parallel 2
./build-macos/forgecad
```

Mantieni installate le librerie Homebrew per eseguire il programma da Terminale.

Se hai installato OpenCASCADE per i test di confronto, puoi aggiungere il
suo prefisso Homebrew a `CMAKE_PREFIX_PATH` oppure impostare `OpenCASCADE_DIR`.

</details>

<details>
<summary>Metal e bgfx</summary>

#### bgfx e Metal su macOS

Usa Apple Clang con supporto C++20 e Qt 6. Estrai l’SDK macOS di
**bgfx.cmake v1.173.9671-623**
con la stessa architettura di Qt, del compilatore e delle librerie Homebrew.
Per Metal usa lo SDK ufficiale. ForgeCAD copia `shaderc` nella directory di
build, rende la copia eseguibile e incorpora gli shader Metal compilati.
[Release di bgfx.cmake](https://github.com/bkaradzic/bgfx.cmake/releases/tag/v1.173.9671-623).

Dalla directory dei sorgenti, imposta `BGFX_SDK` al percorso dello SDK
estratto contenente `lib/cmake/bgfx` e `bin/shaderc`.

```sh
BGFX_SDK="/percorso/sdk-bgfx-estratto"

cmake -S . -B build-macos-metal -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix qt);$(brew --prefix zstd)" \
  -DFORGECAD_ENABLE_BGFX=ON -Dbgfx_DIR="$BGFX_SDK/lib/cmake/bgfx"
cmake --build build-macos-metal --target forgecad --parallel 2
./build-macos-metal/forgecad
```

Cerca **bgfx Metal** nella barra di stato. Usa la sonda per verificare
che il backend disegni un fotogramma. Imposta `FORGECAD_RENDERER=bgfx-metal`
per richiederlo esplicitamente oppure `FORGECAD_RENDERER=opengl` per usare
OpenGL.

```sh
./build-macos-metal/forgecad --probe-bgfx-renderer bgfx-metal
```

Se il Dock punta a un bundle `MacOsCad.app` esistente, avvia l’eseguibile
contenuto nel bundle. Prova la nuova build dal terminale prima di
aggiornare la copia nel bundle. Su quel Mac devono rimanere disponibili
le librerie Qt e quelle opzionali di OIDN.
[Prove su Apple Silicon e avvio dal Dock](docs/viewport-performance.md#avvio-di-macoscad-dal-dock).

</details>

## Compilazione su Windows

<details>
<summary>Compilazione x64 con PowerShell e ClangCL</summary>

I comandi seguenti compilano la versione base senza CUDA. Per riprodurre i pacchetti con CUDA e OIDN, usa il [workflow di distribuzione](.github/workflows/packages.yml) e le [versioni degli SDK](.github/package_sdks.py).

Installa Visual Studio 2022 con **Sviluppo di applicazioni desktop con C++**, Windows SDK, strumenti Clang per Windows e supporto MSBuild per LLVM (ClangCL). Servono anche CMake 3.21 o successivo, Qt 6.8.3 **MSVC 2022 x64** e [vcpkg](https://github.com/microsoft/vcpkg). Per inizializzare vcpkg esegui `bootstrap-vcpkg.bat` nella sua cartella.

Apri PowerShell nella radice di ForgeCAD. Adatta i primi due percorsi. I comandi scaricano e verificano l’SDK bgfx e compilano l’applicazione x64 con Direct3D 11 e OpenGL.

```powershell
$qt = 'C:\Qt\6.8.3\msvc2022_64'
$vcpkg = 'C:\src\vcpkg'
$env:Path = "$qt\bin;$vcpkg\installed\x64-windows\bin;$env:Path"
& "$vcpkg\vcpkg.exe" install zlib:x64-windows zstd:x64-windows
$version = 'v1.173.9671-623'
$url = "https://github.com/bkaradzic/bgfx.cmake/releases/download/$version"
New-Item -ItemType Directory -Force build-windows | Out-Null
Invoke-WebRequest "$url/bgfx.cmake.binary.windows.$version.tar.gz" -OutFile build-windows\sdk.tar.gz
if ((Get-FileHash build-windows\sdk.tar.gz).Hash -ne '1ea6fe848be2abb10f67b1010b54e5e05c57d20328902be676233af2acd960a5') {
    throw 'bgfx SHA-256'
}
tar -xzf build-windows\sdk.tar.gz -C build-windows
cmake -S . -B build-windows -G "Visual Studio 17 2022" -A x64 -T ClangCL `
  "-DCMAKE_TOOLCHAIN_FILE=$vcpkg/scripts/buildsystems/vcpkg.cmake" `
  "-DCMAKE_PREFIX_PATH=$qt" "-Dbgfx_DIR=$PWD/build-windows/bgfx.cmake/lib/cmake/bgfx" `
  -DFORGECAD_ENABLE_BGFX=ON -DFORGECAD_ENABLE_CUDA=OFF -DFORGECAD_BUILD_OCCT_TESTS=OFF
cmake --build build-windows --config Release --target forgecad --parallel 3
.\build-windows\Release\forgecad.exe
```

Per usare OpenGL esegui `$env:FORGECAD_RENDERER = 'opengl'` prima di riavviare l’applicazione. Le modifiche a `Path` valgono per la sessione corrente. Per avviare l’eseguibile fuori da PowerShell usa `windeployqt --release build-windows\Release\forgecad.exe` e verifica che le DLL di zlib e zstd siano accanto all’eseguibile.

</details>

## Renderer del viewport

Con `-DFORGECAD_ENABLE_BGFX=AUTO` (predefinito) CMake abilita bgfx quando
trova l’SDK **1.173.9671**, il compilatore di shader **shaderc** e i moduli Qt
richiesti. `ON` richiede quelle dipendenze e `OFF` compila senza bgfx.
[Compilazione su Linux](#bgfx-e-vulkan-su-linux) · [Compilazione su macOS](#bgfx-e-metal-su-macos).

### Installare Open Image Denoise

Installa o estrai un **SDK Open Image Denoise 2.x** per il sistema e
l’architettura in uso. Con bgfx attivo, CMake cerca OIDN automaticamente.
Se l’SDK è fuori dai percorsi di ricerca predefiniti, aggiungi
`-DOpenImageDenoise_DIR="/percorso/della/cartella/con/OpenImageDenoiseConfig.cmake"`
al comando di configurazione della piattaforma e ricompila il target `forgecad`.
[Pacchetti SDK di OIDN](https://github.com/RenderKit/oidn/releases).

Verifica che CMake riporti `Open Image Denoise: enabled for the bgfx final render`.
Se la build usa librerie OIDN condivise, mantieni disponibili le librerie
dell’SDK anche all’avvio. In assenza dell’SDK o con
`-DFORGECAD_ENABLE_OIDN=OFF`, rimane disponibile **bgfx (GPU)**.
[Licenze e note di distribuzione](LICENSES/README.md#open-image-denoise).

## CUDA facoltativa

Su Linux CMake cerca automaticamente un compilatore CUDA e controlla anche `/opt/cuda/bin/nvcc`. Se lo trova compila il supporto CUDA, altrimenti usa il percorso CPU.

Servono un toolkit compatibile con il compilatore C++, il driver NVIDIA e una GPU supportata. L'opzione è in **Opzioni → Tassellazione con CUDA**. CUDA accelera la valutazione/tassellazione delle superfici, senza sostituire l'intera modellazione geometrica sulla CPU.

Su una macchina senza compilatore CUDA, i normali comandi producono una build CPU. Per escludere esplicitamente CUDA anche quando il toolkit è installato, configurare con `-DFORGECAD_ENABLE_CUDA=OFF`. Il valore predefinito `ON` rileva automaticamente il toolkit; disattivare CUDA nell’interfaccia cambia solo il percorso a runtime. Su macOS il backend Metal rimane disponibile indipendentemente da CUDA.

## Limiti e licenza

Le operazioni geometriche e lo scambio STEP/IGES dipendono dalle entità supportate dal kernel proprio; non è garantita la compatibilità con ogni file o configurazione geometrica. Le istruzioni di installazione sono ricavate dalla configurazione del progetto e non certificano il funzionamento su tutte le versioni di Linux e macOS.

Il progetto è distribuito con licenza **GNU General Public License v3 (GPLv3)**. Il testo completo è nel file [LICENSE](LICENSE), identico a quello del branch `main`. Le dipendenze mantengono le rispettive licenze. OpenCASCADE Technology (OCCT), usato solo dai test di confronto del kernel e non collegato né distribuito con l'applicazione, è rilasciato con licenza GNU LGPL 2.1 con la Open CASCADE Exception.

Il viewport e il path tracing usano **bgfx (BSD-2-Clause)**. Il filtro opzionale
del render finale usa **Intel Open Image Denoise (Apache-2.0)**. L’indice raccoglie
i testi delle licenze e gli avvisi da includere nella distribuzione dei binari.
[Licenza bgfx](LICENSES/README.md#bgfx) · [Licenza OIDN](LICENSES/README.md#open-image-denoise).
